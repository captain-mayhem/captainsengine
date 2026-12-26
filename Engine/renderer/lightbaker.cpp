#include "lightbaker.h"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <map>
#include <thread>

#include "bvh.h"
#include "level.h"
#include "light.h"
#include "lightmap.h"
#include "material.h"
#include "scenenode.h"
#include "shadows.h"
#include "../image/image.h"
#include "../image/loader.h"
#include "../mesh/mesh.h"
#include "../mesh/model.h"
#include "../mesh/modelfile.h"
#include "../platform/assets.h"

using namespace CGE;

namespace{

const float kPi = 3.14159265358979f;
const float kFar = 1e30f;
//! a probe that sees more than this share of backs is inside geometry
const float kInsideShare = 0.25f;

float srgbToLinear(float c){
  if (c <= 0.04045f)
    return c/12.92f;
  return std::pow((c+0.055f)/1.055f, 2.4f);
}

uint32_t hashInt(uint32_t a){
  a ^= a >> 16;
  a *= 0x7feb352du;
  a ^= a >> 15;
  a *= 0x846ca68bu;
  a ^= a >> 16;
  return a;
}

//! a small random number generator (PCG's output on an LCG), one per texel
struct Rng{
  uint32_t state;
  explicit Rng(uint32_t seed) : state(seed) {}
  //! from 0 to 1, 1 left out
  float next(){
    state = state*747796405u+2891336453u;
    uint32_t word = ((state >> ((state >> 28u)+4u)) ^ state)*277803737u;
    word = (word >> 22u) ^ word;
    return (word >> 8)*(1.0f/16777216.0f);
  }
};

//! two directions at right angles to n (normalised) and to each other
void frame(const Vec3f& n, Vec3f& t, Vec3f& b){
  Vec3f other = std::fabs(n.x) < 0.9f ? Vec3f(1, 0, 0) : Vec3f(0, 1, 0);
  t = n.cross(other).normalized();
  b = n.cross(t);
}

Vec3f transformPoint(const Matrix& m, const Vec3f& p){
  Vec4f r = m*Vec4f(p.x, p.y, p.z, 1);
  return Vec3f(r.x, r.y, r.z);
}

Vec3f transformDirection(const Matrix& m, const Vec3f& d){
  Vec4f r = m*Vec4f(d.x, d.y, d.z, 0);
  return Vec3f(r.x, r.y, r.z);
}

//! how a material lets light through: where alpha*factor (the texture's alpha) is below cutoff
struct AlphaTest{
  const Image* image = nullptr;
  float factor = 1;
  float cutoff = 0.5f;
};

//! how a material reflects light and gives it off, for the bounces
struct SurfaceInfo{
  //! the diffuse colour (sRGB); times the texture's colour, made linear
  Vec3f diffuse = Vec3f(1, 1, 1);
  const Image* texture = nullptr;
  //! the diffuse colour made linear, for surfaces without a texture or vertex colours
  Vec3f linear = Vec3f(1, 1, 1);
  //! the metalness (MetallicRoughness); times the metallic-roughness texture's blue channel
  /*! A metal's base colour isn't reflected diffusely. */
  float metallic = 0;
  const Image* metallicTexture = nullptr;
  //! the emissive light, linear; times the emissive texture's colour, made linear
  Vec3f emissive = Vec3f(0, 0, 0);
  const Image* emissiveTexture = nullptr;
};

//! what the rays need of a triangle besides its corners
struct TriInfo{
  //! the AlphaTest; -1: opaque
  int alpha = -1;
  bool doubleSided = false;
  //! the SurfaceInfo (0: a missing material's)
  int surface = 0;
  //! the corners' colours (sRGB, three in a row from this one in the list); -1: none
  int colors = -1;
  //! the instance and its mesh's triangle
  int instance = -1;
  int meshTriangle = -1;
  //! the atlas of the instance's place; -1: it has none
  int atlas = -1;
  //! the base texture's coordinates at the corners (for the alpha test and the bounces' colours)
  Vec2f uv[3];
  //! the corners in the atlas, in texels
  Vec2f lightmap[3];
};

//! an image's pixel at the texture coordinates s, t (repeated)
void pixelAt(const Image& image, float s, float t, int& x, int& y){
  s -= std::floor(s);
  t -= std::floor(t);
  int width = (int)image.getWidth();
  int height = (int)image.getHeight();
  x = (std::max)(0, (std::min)((int)(s*width), width-1));
  y = (std::max)(0, (std::min)((int)(t*height), height-1));
}

//! an image's colour (0 to 1) at the texture coordinates s, t; grey images give their grey
Vec3f colorAt(const Image& image, float s, float t){
  int x, y;
  pixelAt(image, s, t, x, y);
  if (image.getNumChannels() < 3){
    float grey = image.getPixelChannel(x, y, 0)/255.0f;
    return Vec3f(grey, grey, grey);
  }
  return Vec3f(image.getPixelChannel(x, y, 0)/255.0f, image.getPixelChannel(x, y, 1)/255.0f, image.getPixelChannel(x, y, 2)/255.0f);
}

Vec3f srgbToLinear(const Vec3f& c){
  return Vec3f(srgbToLinear(c.x), srgbToLinear(c.y), srgbToLinear(c.z));
}

//! light at the point x, y of an atlas (in texels), between the four nearest texels' centres
Vec3f sampleAtlas(const std::vector<Vec3f>& light, int width, int height, float x, float y){
  float fx = x-0.5f, fy = y-0.5f;
  int x0 = (int)std::floor(fx), y0 = (int)std::floor(fy);
  float ax = fx-x0, ay = fy-y0;
  int x1 = (std::min)(x0+1, width-1), y1 = (std::min)(y0+1, height-1);
  x0 = (std::max)(0, (std::min)(x0, width-1));
  y0 = (std::max)(0, (std::min)(y0, height-1));
  x1 = (std::max)(x1, 0);
  y1 = (std::max)(y1, 0);
  Vec3f top = light[(size_t)y0*width+x0]*(1-ax)+light[(size_t)y0*width+x1]*ax;
  Vec3f bottom = light[(size_t)y1*width+x0]*(1-ax)+light[(size_t)y1*width+x1]*ax;
  return top*(1-ay)+bottom*ay;
}

//! a shadow mask's texel: how much of each channel's light reaches it
struct MaskTexel{
  float v[SHADOW_MASK_CHANNELS] = {1, 1, 1, 1};
  MaskTexel operator+(const MaskTexel& o) const{
    MaskTexel r;
    for (int c = 0; c < SHADOW_MASK_CHANNELS; ++c)
      r.v[c] = v[c]+o.v[c];
    return r;
  }
  MaskTexel operator*(float f) const{
    MaskTexel r;
    for (int c = 0; c < SHADOW_MASK_CHANNELS; ++c)
      r.v[c] = v[c]*f;
    return r;
  }
  MaskTexel operator/(float f) const {return *this*(1/f);}
};

//! fills the texels that aren't valid with the mean of their valid neighbours', passes times outwards
template<class T>
void dilate(std::vector<T>& light, std::vector<uint8_t> valid, int width, int height, int passes){
  for (int pass = 0; pass < passes; ++pass){
    std::vector<uint8_t> next = valid;
    for (int y = 0; y < height; ++y){
      for (int x = 0; x < width; ++x){
        size_t index = (size_t)y*width+x;
        if (valid[index])
          continue;
        T sum = light[index]*0.0f;
        int count = 0;
        for (int dy = -1; dy <= 1; ++dy){
          for (int dx = -1; dx <= 1; ++dx){
            int nx = x+dx, ny = y+dy;
            if (nx < 0 || ny < 0 || nx >= width || ny >= height)
              continue;
            size_t other = (size_t)ny*width+nx;
            if (valid[other]){
              sum = sum+light[other];
              ++count;
            }
          }
        }
        if (count > 0){
          light[index] = sum/(float)count;
          next[index] = 1;
        }
      }
    }
    valid.swap(next);
  }
}

//! a texel of an atlas that a receiver's triangle covers
struct Texel{
  Vec3f position;
  //! the shading normal
  Vec3f normal;
  //! the triangle's normal, turned to the shading normal's side: the way off the surface
  Vec3f away;
  //! a texel's size in the world
  float size = 0;
  //! the instance; -1: no triangle covers it
  int instance = -1;
  //! whether its material is double-sided: lit from either side
  bool twoSided = false;
  //! 0: a triangle covers its centre; else the squared distance (in texels) to the nearest triangle that touches it
  float distance = 0;
};

//! how far from a texel's centre a triangle may be to touch it, in texels (half the diagonal)
const float kTouch = 0.7072f;

float luminance(const Vec3f& c){
  return 0.2126f*c.x+0.7152f*c.y+0.0722f*c.z;
}

//! how many of the noise's standard deviations a neighbour's brightness may differ by (SVGF's 4)
const float kBrightnessSigma = 4;

//! an edge-aware filter (an "a trous" wavelet's smoothing, Dammertz et al. 2010) over an atlas' valid texels
/*! Each pass averages 5 by 5 texels, step texels apart (1, 2, 4, ...),
    weighted by a B3 spline and by how much a neighbour is like the texel:
    near it in the world (not across a chart's edge), in its plane, facing
    the same way, and as bright, within what the noise explains (variance:
    the variance of each texel's brightness, filtered along as in Schied
    et al. 2017's SVGF). */
void denoise(std::vector<Vec3f>& light, std::vector<float>& variance, const std::vector<Texel>& texels, const std::vector<uint8_t>& valid,
  int width, int height, int passes){
  const float kernel[3] = {3.0f/8, 1.0f/4, 1.0f/16};
  std::vector<Vec3f> out(light.size());
  std::vector<float> outVariance(variance.size());
  //a few rays often agree by chance: at least the variance of the brightness of the texels around
  for (int y = 0; y < height; ++y){
    for (int x = 0; x < width; ++x){
      size_t index = (size_t)y*width+x;
      outVariance[index] = variance[index];
      if (!valid[index])
        continue;
      const Texel& texel = texels[index];
      float sum = 0, squares = 0;
      int count = 0;
      for (int dy = -1; dy <= 1; ++dy){
        for (int dx = -1; dx <= 1; ++dx){
          int nx = x+dx, ny = y+dy;
          if (nx < 0 || ny < 0 || nx >= width || ny >= height)
            continue;
          size_t other = (size_t)ny*width+nx;
          if (!valid[other] || texel.normal.dot(texels[other].normal) < 0.9f ||
            (texels[other].position-texel.position).length() > 4*texel.size)
            continue;
          float brightness = luminance(light[other]);
          sum += brightness;
          squares += brightness*brightness;
          ++count;
        }
      }
      if (count > 1){
        float mean = sum/count;
        outVariance[index] = (std::max)(variance[index], squares/count-mean*mean);
      }
    }
  }
  variance.swap(outVariance);
  for (int pass = 0; pass < passes; ++pass){
    int step = 1 << pass;
    for (int y = 0; y < height; ++y){
      for (int x = 0; x < width; ++x){
        size_t index = (size_t)y*width+x;
        out[index] = light[index];
        outVariance[index] = variance[index];
        if (!valid[index])
          continue;
        const Texel& texel = texels[index];
        float brightness = luminance(light[index]);
        //differences in brightness the noise doesn't explain are kept
        float noise = kBrightnessSigma*std::sqrt((std::max)(variance[index], 0.0f))+1e-6f;
        Vec3f sum(0, 0, 0);
        float weights = 0, spread = 0;
        for (int dy = -2; dy <= 2; ++dy){
          int ny = y+dy*step;
          if (ny < 0 || ny >= height)
            continue;
          for (int dx = -2; dx <= 2; ++dx){
            int nx = x+dx*step;
            if (nx < 0 || nx >= width)
              continue;
            size_t other = (size_t)ny*width+nx;
            if (!valid[other])
              continue;
            const Texel& neighbour = texels[other];
            Vec3f delta = neighbour.position-texel.position;
            float reach = step*std::sqrt((float)(dx*dx+dy*dy));
            //farther in the world than in the atlas: across a chart's edge
            if (delta.length() > (2*reach+1)*texel.size)
              continue;
            float facing = (std::max)(0.0f, texel.normal.dot(neighbour.normal));
            facing *= facing;
            facing *= facing;
            facing *= facing;
            facing *= facing;
            facing *= facing;
            float plane = reach > 0 ? texel.normal.dot(delta)/(reach*texel.size) : 0;
            float weight = kernel[std::abs(dx)]*kernel[std::abs(dy)]*facing*std::exp(-8*plane*plane)*
              std::exp(-std::fabs(luminance(light[other])-brightness)/noise);
            sum = sum+light[other]*weight;
            weights += weight;
            spread += weight*weight*variance[other];
          }
        }
        if (weights > 0){
          out[index] = sum/weights;
          outVariance[index] = spread/(weights*weights);
        }
      }
    }
    light.swap(out);
    variance.swap(outVariance);
  }
}

//! the point of a triangle (corners x, y) nearest to (px, py), outside it: its weights, and the squared distance
float nearestOnTriangle(const float x[3], const float y[3], float px, float py, float w[3]){
  float best = kFar;
  for (int e = 0; e < 3; ++e){
    int i = e, j = (e+1)%3;
    float dx = x[j]-x[i], dy = y[j]-y[i];
    float length = dx*dx+dy*dy;
    float s = length > 0 ? ((px-x[i])*dx+(py-y[i])*dy)/length : 0;
    s = (std::max)(0.0f, (std::min)(1.0f, s));
    float qx = x[i]+s*dx-px, qy = y[i]+s*dy-py;
    float d = qx*qx+qy*qy;
    if (d < best){
      best = d;
      w[0] = w[1] = w[2] = 0;
      w[i] = 1-s;
      w[j] = s;
    }
  }
  return best;
}

//! a receiver's square in an atlas
struct Rect{
  int instance;
  int side;
  int atlas = 0;
  int x = 0;
  int y = 0;
};

//! shelf packing of squares (largest first) into atlases of size: false if one doesn't fit
bool packShelves(std::vector<Rect>& rects, int size, int padding, int& atlases){
  atlases = rects.empty() ? 0 : 1;
  int x = 0, y = 0, shelf = 0, atlas = 0;
  for (Rect& rect : rects){
    int extent = rect.side+padding;
    if (extent+padding > size)
      return false;
    if (x+extent+padding > size){
      x = 0;
      y += shelf;
      shelf = 0;
    }
    if (y+extent+padding > size){
      ++atlas;
      x = 0;
      y = 0;
      shelf = 0;
    }
    rect.atlas = atlas;
    rect.x = x+padding;
    rect.y = y+padding;
    x += extent;
    shelf = (std::max)(shelf, extent);
  }
  atlases = atlas+1;
  return true;
}

//! a grid of probes about spacing apart (at most max of them) in the middle of the cells the triangles' extents are divided into
LightProbeGrid placeProbes(const std::vector<Vec3f>& corners, float spacing, int max){
  if (corners.empty())
    return LightProbeGrid();
  Vec3f lo = corners[0], hi = corners[0];
  for (const Vec3f& corner : corners){
    for (int a = 0; a < 3; ++a){
      lo[a] = (std::min)(lo[a], corner[a]);
      hi[a] = (std::max)(hi[a], corner[a]);
    }
  }
  max = (std::max)(max, 2);
  //a flat floor alone still has probes above it (and below)
  bool flat[3];
  for (int a = 0; a < 3; ++a)
    flat[a] = hi[a]-lo[a] < spacing/2;
  int count[3];
  Vec3f origin, distance;
  while (true){
    double total = 1;
    for (int a = 0; a < 3; ++a){
      float size = flat[a] ? 2*spacing : hi[a]-lo[a];
      double cells = (std::max)(1.0, std::ceil(size/spacing-1e-3));
      total *= cells;
      if (total > max)
        break;
      count[a] = (int)cells;
      distance[a] = size/count[a];
      origin[a] = (lo[a]+hi[a]-size+distance[a])/2;
    }
    if (total <= max)
      break;
    spacing *= 1.05f;
  }
  return LightProbeGrid(origin, distance, count[0], count[1], count[2]);
}

//! the probes inside geometry take the mean light of the probes next to them, from the outside in; false if all are inside
bool fillProbes(LightProbeGrid& probes, std::vector<uint8_t> inside, int& count){
  count = 0;
  for (uint8_t in : inside)
    count += in;
  if (count == probes.getNumProbes())
    return false;
  for (int i = 0; i < probes.getNumProbes(); ++i){
    if (inside[i]){
      for (float& reach : probes.getProbe(i).reach)
        reach = 0;
    }
  }
  int left = count;
  while (left > 0){
    std::vector<uint8_t> next = inside;
    for (int i = 0; i < probes.getNumProbes(); ++i){
      if (!inside[i])
        continue;
      int x[3] = {i%probes.getCount(0), i/probes.getCount(0)%probes.getCount(1), i/probes.getCount(0)/probes.getCount(1)};
      SphericalLight sum;
      float occlusion[LightProbeGrid::OCCLUSION_CHANNELS] = {0, 0, 0, 0};
      int found = 0;
      for (int k = 0; k < 6; ++k){
        int n[3] = {x[0], x[1], x[2]};
        n[k/2] += k%2 ? -1 : 1;
        if (n[k/2] < 0 || n[k/2] >= probes.getCount(k/2))
          continue;
        int other = probes.getIndex(n[0], n[1], n[2]);
        if (!inside[other]){
          sum.add(probes.getProbe(other).light);
          for (int c = 0; c < LightProbeGrid::OCCLUSION_CHANNELS; ++c)
            occlusion[c] += probes.getProbe(other).occlusion[c];
          ++found;
        }
      }
      if (found > 0){
        SphericalLight light;
        light.add(sum, 1.0f/found);
        probes.getProbe(i).light = light;
        for (int c = 0; c < LightProbeGrid::OCCLUSION_CHANNELS; ++c)
          probes.getProbe(i).occlusion[c] = occlusion[c]/found;
        next[i] = 0;
        --left;
      }
    }
    inside.swap(next);
  }
  return true;
}

int nextPowerOfTwo(int value){
  int result = 1;
  while (result < value)
    result *= 2;
  return result;
}

}

bool CGE::bakeLightmaps(const std::vector<LightBakeInstance>& instances, const std::vector<const Light*>& lights,
  const LightBakeSettings& settings, LightBakeResult& result, const LightBakeProgress& progress, std::string* error){
  auto fail = [&](const std::string& why){
    if (error)
      *error = why;
    return false;
  };
  auto report = [&](float done, const std::string& what){
    return !progress || progress(done, what);
  };
  result = LightBakeResult();
  result.places.resize(instances.size());
  if (!report(0, "Preparing"))
    return fail("cancelled");
  int padding = (std::max)(settings.padding, 0);
  float density = settings.texelsPerUnit > 0 ? settings.texelsPerUnit : 10.0f;

  //the triangles in the world, for the rays
  std::vector<Vec3f> corners;
  std::vector<TriInfo> infos;
  std::vector<AlphaTest> alphas;
  std::vector<SurfaceInfo> surfaces(1);
  std::vector<Vec3f> cornerColors;
  std::map<const MaterialTexture*, std::unique_ptr<Image>> loaded;
  std::map<const Material*, int> alphaOf;
  std::map<const Material*, int> surfaceOf;
  bool emissive = false;
  //a texture's image: its own, or read from its file (nullptr if it can't be)
  auto imageOf = [&](const std::shared_ptr<MaterialTexture>& texture) -> const Image*{
    if (!texture)
      return nullptr;
    if (texture->getImage() || texture->getPath().empty())
      return texture->getImage();
    std::unique_ptr<Image>& image = loaded[texture.get()];
    if (!image){
      std::vector<uint8> bytes;
      if (Assets::load(texture->getPath(), bytes) && !bytes.empty())
        image.reset(ImageLoader::load(bytes.data(), (unsigned)bytes.size(), ImageLoader::determineType(texture->getPath())));
    }
    return image.get();
  };
  float sceneSize = 0;
  for (size_t i = 0; i < instances.size(); ++i){
    const LightBakeInstance& instance = instances[i];
    Mesh* mesh = instance.mesh;
    if (!mesh)
      continue;
    std::vector<int> materialOf(mesh->getNumTriangles(), 0);
    for (const Mesh::SubMesh& sub : mesh->getSubMeshes()){
      for (int t = sub.offset/3; t < (sub.offset+sub.count)/3 && t < mesh->getNumTriangles(); ++t)
        materialOf[t] = sub.material;
    }
    for (int t = 0; t < mesh->getNumTriangles(); ++t){
      int index = materialOf[t];
      const Material* material = index >= 0 && index < (int)instance.materials.size() ? instance.materials[index] : nullptr;
      const Triangle* tri = mesh->getTriangleIndices(t);
      TriInfo info;
      info.instance = (int)i;
      info.meshTriangle = t;
      bool textured = false;
      if (material){
        info.doubleSided = material->isDoubleSided();
        //how it reflects light and gives it off
        auto found = surfaceOf.find(material);
        if (found == surfaceOf.end()){
          SurfaceInfo surface;
          const Color& diffuse = material->getDiffuse();
          surface.diffuse = Vec3f(diffuse.r, diffuse.g, diffuse.b);
          surface.linear = srgbToLinear(surface.diffuse);
          surface.texture = imageOf(material->getDiffuseTexture());
          if (material->isMetallicRoughness()){
            surface.metallic = (std::max)(0.0f, (std::min)(1.0f, material->getMetallic()));
            if (surface.metallic > 0)
              surface.metallicTexture = imageOf(material->getMetallicRoughnessTexture());
          }
          const Color& glow = material->getEmissive();
          surface.emissive = srgbToLinear(Vec3f(glow.r, glow.g, glow.b))*material->getEmissiveStrength();
          surface.emissiveTexture = imageOf(material->getEmissiveTexture());
          if (surface.emissive.x > 0 || surface.emissive.y > 0 || surface.emissive.z > 0)
            emissive = true;
          if ((material->getDiffuseTexture() && !surface.texture) || (material->getEmissiveTexture() && !surface.emissiveTexture) ||
            (surface.metallic > 0 && material->getMetallicRoughnessTexture() && !surface.metallicTexture))
            result.warnings.push_back(material->getName()+": a texture can't be read for its colour; its bounces take the colour without it");
          found = surfaceOf.emplace(material, (int)surfaces.size()).first;
          surfaces.push_back(surface);
        }
        info.surface = found->second;
        const SurfaceInfo& surface = surfaces[info.surface];
        textured = surface.texture || surface.emissiveTexture || surface.metallicTexture;
        Material::AlphaMode mode = material->getAlphaMode();
        bool masked = mode == Material::AlphaMode::Mask || mode == Material::AlphaMode::Blend ||
          (mode == Material::AlphaMode::Default && material->isTransparent());
        if (masked){
          auto foundAlpha = alphaOf.find(material);
          if (foundAlpha == alphaOf.end()){
            AlphaTest test;
            test.factor = material->getOpacity();
            test.cutoff = mode == Material::AlphaMode::Mask ? material->getAlphaCutoff() : 0.5f;
            const std::shared_ptr<MaterialTexture>& texture = material->getDiffuseTexture();
            if (texture){
              test.image = imageOf(texture);
              if (!test.image)
                result.warnings.push_back(material->getName()+": its texture can't be read for its alpha; it blocks light as its opacity says");
              else if (!test.image->hasAlpha() && test.image->getNumChannels() != 2)
                test.image = nullptr;
            }
            foundAlpha = alphaOf.emplace(material, (int)alphas.size()).first;
            alphas.push_back(test);
          }
          const AlphaTest& test = alphas[foundAlpha->second];
          //a surface that lets all light through blocks none
          if (!test.image && test.factor < test.cutoff)
            continue;
          if (test.image){
            info.alpha = foundAlpha->second;
            textured = true;
          }
        }
      }
      if (textured){
        for (int k = 0; k < 3; ++k){
          int ti = tri->texdata[k];
          if (mesh->getNumTexCoords() > 0 && ti >= 0 && ti < mesh->getNumTexCoords()){
            Vec3f uv = mesh->getTexCoord(ti);
            info.uv[k] = Vec2f(uv.x, uv.y);
          }
        }
      }
      if (mesh->getNumColors() > 0){
        info.colors = (int)cornerColors.size();
        for (int k = 0; k < 3; ++k){
          int vi = tri->data[k];
          Vec4f color = vi < mesh->getNumColors() ? mesh->getColor(vi) : Vec4f(1, 1, 1, 1);
          cornerColors.push_back(Vec3f(color.x, color.y, color.z));
        }
      }
      for (int k = 0; k < 3; ++k){
        Vec3f p = transformPoint(instance.world, mesh->getVertex(tri->data[k]));
        corners.push_back(p);
        sceneSize = (std::max)(sceneSize, (std::max)(std::fabs(p.x), (std::max)(std::fabs(p.y), std::fabs(p.z))));
      }
      infos.push_back(info);
    }
  }
  TriangleBvh bvh;
  bvh.build(corners);
  //light through masked surfaces where the texture's alpha is below the cutoff
  TriangleBvh::Filter filter;
  if (!alphas.empty()){
    filter = [&](int triangle, float u, float v){
      const TriInfo& info = infos[triangle];
      if (info.alpha < 0)
        return true;
      const AlphaTest& test = alphas[info.alpha];
      float w = 1-u-v;
      float s = w*info.uv[0].x+u*info.uv[1].x+v*info.uv[2].x;
      float t = w*info.uv[0].y+u*info.uv[1].y+v*info.uv[2].y;
      s -= std::floor(s);
      t -= std::floor(t);
      int width = (int)test.image->getWidth();
      int height = (int)test.image->getHeight();
      int x = (std::min)((int)(s*width), width-1);
      int y = (std::min)((int)(t*height), height-1);
      int channel = test.image->getNumChannels() == 2 ? 1 : 3;
      float alpha = test.image->getPixelChannel(x, y, channel)/255.0f;
      return alpha*test.factor >= test.cutoff;
    };
  }

  //each receiver's square: as many texels as its surface takes
  std::vector<Rect> rects;
  std::vector<float> texelSizes(instances.size(), 0);
  for (size_t i = 0; i < instances.size(); ++i){
    const LightBakeInstance& instance = instances[i];
    Mesh* mesh = instance.mesh;
    if (!instance.receives || !mesh || !mesh->hasLightmapCoords() || mesh->isSkinned())
      continue;
    double worldArea = 0, uvArea = 0;
    for (int t = 0; t < mesh->getNumTriangles(); ++t){
      const Triangle* tri = mesh->getTriangleIndices(t);
      Vec3f p[3];
      Vec2f c[3];
      for (int k = 0; k < 3; ++k){
        p[k] = transformPoint(instance.world, mesh->getVertex(tri->data[k]));
        c[k] = tri->data[k] < mesh->getNumLightmapCoords() ? mesh->getLightmapCoord(tri->data[k]) : Vec2f(0, 0);
      }
      worldArea += (p[1]-p[0]).cross(p[2]-p[0]).length()*0.5;
      uvArea += std::fabs((c[1].x-c[0].x)*(c[2].y-c[0].y)-(c[2].x-c[0].x)*(c[1].y-c[0].y))*0.5;
    }
    if (worldArea <= 0 || uvArea <= 0){
      result.warnings.push_back(mesh->getName()+": no surface in the lightmap");
      continue;
    }
    int largest = (std::max)(settings.maxAtlasSize-2*padding, 4);
    int side = (int)std::ceil(density*std::sqrt(worldArea/uvArea));
    if (side > largest){
      result.warnings.push_back(mesh->getName()+": made smaller to fit into an atlas ("+std::to_string(side)+" texels wide)");
      side = largest;
    }
    side = (std::max)(side, 4);
    texelSizes[i] = (float)(std::sqrt(worldArea/uvArea)/side);
    Rect rect;
    rect.instance = (int)i;
    rect.side = side;
    rects.push_back(rect);
  }
  if (rects.empty())
    return fail("nothing receives light: no static mesh with lightmap coordinates");
  std::stable_sort(rects.begin(), rects.end(), [](const Rect& a, const Rect& b){ return a.side > b.side; });
  //the smallest square atlas all fit into, or as many of the largest as needed
  double total = 0;
  for (const Rect& rect : rects)
    total += (double)(rect.side+padding)*(rect.side+padding);
  int maxSize = (std::max)(settings.maxAtlasSize, 8);
  int size = (std::min)(nextPowerOfTwo((int)std::ceil(std::sqrt(total))), maxSize);
  int atlases = 0;
  while (true){
    packShelves(rects, size, padding, atlases);
    if (atlases == 1 || size >= maxSize)
      break;
    size = (std::min)(size*2, maxSize);
  }
  result.widths.assign(atlases, size);
  result.heights.assign(atlases, size);
  if (atlases > 1){
    //the last atlas as small as its squares allow
    std::vector<Rect> last;
    for (const Rect& rect : rects){
      if (rect.atlas == atlases-1)
        last.push_back(rect);
    }
    int lastSize = 8;
    int count = 0;
    while (lastSize < size && !(packShelves(last, lastSize, padding, count) && count == 1))
      lastSize *= 2;
    if (lastSize < size){
      packShelves(last, lastSize, padding, count);
      size_t j = 0;
      for (Rect& rect : rects){
        if (rect.atlas == atlases-1){
          rect.x = last[j].x;
          rect.y = last[j].y;
          ++j;
        }
      }
      result.widths.back() = lastSize;
      result.heights.back() = lastSize;
    }
  }
  for (const Rect& rect : rects){
    LightBakeResult::Place& place = result.places[rect.instance];
    place.atlas = rect.atlas;
    float width = (float)result.widths[rect.atlas];
    float height = (float)result.heights[rect.atlas];
    place.scale = Vec2f(rect.side/width, rect.side/height);
    place.offset = Vec2f(rect.x/width, rect.y/height);
  }
  //where the bounces' rays find the light of the surfaces they hit
  std::vector<const Rect*> rectOf(instances.size(), nullptr);
  for (const Rect& rect : rects)
    rectOf[rect.instance] = &rect;
  for (TriInfo& info : infos){
    const Rect* rect = rectOf[info.instance];
    if (!rect)
      continue;
    Mesh* mesh = instances[info.instance].mesh;
    const Triangle* tri = mesh->getTriangleIndices(info.meshTriangle);
    info.atlas = rect->atlas;
    for (int k = 0; k < 3; ++k){
      int vi = tri->data[k];
      Vec2f c = vi < mesh->getNumLightmapCoords() ? mesh->getLightmapCoord(vi) : Vec2f(0, 0);
      info.lightmap[k] = Vec2f(c.x*rect->side+rect->x, c.y*rect->side+rect->y);
    }
  }

  //the texels the receivers' triangles cover, at the texels' centres
  std::vector<std::vector<Texel>> texels(atlases);
  for (int a = 0; a < atlases; ++a)
    texels[a].resize((size_t)result.widths[a]*result.heights[a]);
  for (const Rect& rect : rects){
    const LightBakeInstance& instance = instances[rect.instance];
    Mesh* mesh = instance.mesh;
    Matrix normalMatrix = instance.world.inverse().transpose();
    std::vector<bool> twoSided(mesh->getNumTriangles(), false);
    for (const Mesh::SubMesh& sub : mesh->getSubMeshes()){
      const Material* material = sub.material >= 0 && sub.material < (int)instance.materials.size() ? instance.materials[sub.material] : nullptr;
      for (int t = sub.offset/3; t < (sub.offset+sub.count)/3 && t < mesh->getNumTriangles(); ++t)
        twoSided[t] = material && material->isDoubleSided();
    }
    int width = result.widths[rect.atlas];
    int height = result.heights[rect.atlas];
    std::vector<Texel>& atlas = texels[rect.atlas];
    //first the texels whose centres the triangles cover; then those they only touch, from the nearest point (small triangles, the charts' edges)
    for (int pass = 0; pass < 2; ++pass){
      for (int t = 0; t < mesh->getNumTriangles(); ++t){
        const Triangle* tri = mesh->getTriangleIndices(t);
        Vec3f p[3], n[3];
        float x[3], y[3];
        for (int k = 0; k < 3; ++k){
          int vi = tri->data[k];
          p[k] = transformPoint(instance.world, mesh->getVertex(vi));
          Vec3f normal = mesh->getNumNormals() > 0 && tri->normdata[k] >= 0 ? mesh->getStoredNormal(tri->normdata[k]) : mesh->getNormal(vi);
          n[k] = transformDirection(normalMatrix, normal);
          Vec2f c = vi < mesh->getNumLightmapCoords() ? mesh->getLightmapCoord(vi) : Vec2f(0, 0);
          x[k] = c.x*rect.side+rect.x;
          y[k] = c.y*rect.side+rect.y;
        }
        float area = (x[1]-x[0])*(y[2]-y[0])-(x[2]-x[0])*(y[1]-y[0]);
        if (std::fabs(area) < 1e-12f)
          continue;
        Vec3f face = (p[1]-p[0]).cross(p[2]-p[0]);
        if (face.length() <= 0)
          continue;
        face.normalize();
        int grow = pass;
        int x0 = (std::max)((int)std::floor((std::min)(x[0], (std::min)(x[1], x[2])))-grow, 0);
        int x1 = (std::min)((int)std::ceil((std::max)(x[0], (std::max)(x[1], x[2])))+grow, width-1);
        int y0 = (std::max)((int)std::floor((std::min)(y[0], (std::min)(y[1], y[2])))-grow, 0);
        int y1 = (std::min)((int)std::ceil((std::max)(y[0], (std::max)(y[1], y[2])))+grow, height-1);
        for (int ty = y0; ty <= y1; ++ty){
          for (int tx = x0; tx <= x1; ++tx){
            Texel& texel = atlas[(size_t)ty*width+tx];
            float cx = tx+0.5f, cy = ty+0.5f;
            float w[3];
            float distance = 0;
            if (pass == 0){
              w[0] = ((x[1]-cx)*(y[2]-cy)-(x[2]-cx)*(y[1]-cy))/area;
              w[1] = ((x[2]-cx)*(y[0]-cy)-(x[0]-cx)*(y[2]-cy))/area;
              w[2] = 1-w[0]-w[1];
              const float eps = -1e-5f;
              if (w[0] < eps || w[1] < eps || w[2] < eps)
                continue;
            }
            else{
              //only a texel no centre was found for, from the nearest triangle that touches it
              if (texel.instance >= 0 && texel.distance <= 0)
                continue;
              distance = nearestOnTriangle(x, y, cx, cy, w);
              if (distance > kTouch*kTouch || (texel.instance >= 0 && distance >= texel.distance))
                continue;
            }
            texel.position = p[0]*w[0]+p[1]*w[1]+p[2]*w[2];
            if (distance > 0){
              //from the triangle's edge a little into it: on the edge, the rays would leave from the plane of the surface next to it
              Vec3f inwards = (p[0]+p[1]+p[2])/3.0f-texel.position;
              float length = inwards.length();
              float step = texelSizes[rect.instance]*0.1f;
              if (length > 0)
                texel.position = texel.position+inwards*((std::min)(step, length*0.5f)/length);
            }
            Vec3f normal = n[0]*w[0]+n[1]*w[1]+n[2]*w[2];
            texel.normal = normal.length() > 0 ? normal.normalized() : face;
            texel.away = face.dot(texel.normal) < 0 ? face*-1.0f : face;
            texel.size = texelSizes[rect.instance];
            texel.instance = rect.instance;
            texel.twoSided = twoSided[t];
            texel.distance = distance;
          }
        }
      }
    }
  }

  //the lights as the shader sees them
  struct BakeLight{
    const Light* light;
    Vec3f color;
    bool directional;
    Vec3f position;
    Vec3f spot;
    float cutoff;
    float source;
    //! drawn in real time: its direct light isn't baked, its shadow is in the shadow masks' channel
    bool mixed = false;
    int channel = -1;
  };
  std::vector<BakeLight> bakeLights;
  result.shadowMaskChannels.assign(lights.size(), -1);
  std::vector<int> lightIndex;
  for (size_t l = 0; l < lights.size(); ++l){
    const Light* light = lights[l];
    if (!light)
      continue;
    BakeLight bake;
    bake.light = light;
    bake.mixed = light->getMobility() == Light::Mixed;
    const Color& color = light->getColor();
    bake.color = Vec3f(srgbToLinear(color.r), srgbToLinear(color.g), srgbToLinear(color.b));
    Vec4f pos = light->getPosition();
    bake.directional = light->getType() == Light::Directional;
    bake.position = Vec3f(pos.x, pos.y, pos.z);
    if (bake.directional){
      if (bake.position.length() <= 0)
        continue;
      bake.position.normalize();
    }
    bake.spot = light->getDirection().length() > 0 ? light->getDirection().normalized() : Vec3f(0, 0, -1);
    //only a spot light has a cone, as the shader takes it (DrawContext)
    bake.cutoff = light->getType() == Light::Spot ? light->getCutoff()/180.0f*kPi : kPi;
    bake.source = bake.directional ? light->getSourceRadius()/180.0f*kPi : light->getSourceRadius();
    bakeLights.push_back(bake);
    lightIndex.push_back((int)l);
  }
  //the mixed lights' channels: the first free one among those of the lights they overlap (a directional light overlaps all)
  int maskedLights = 0;
  for (size_t i = 0; i < bakeLights.size(); ++i){
    BakeLight& bake = bakeLights[i];
    if (!bake.mixed)
      continue;
    bool used[SHADOW_MASK_CHANNELS] = {false, false, false, false};
    float range = bake.directional ? kFar : shadowRange(*bake.light, kFar);
    for (size_t j = 0; j < i; ++j){
      const BakeLight& other = bakeLights[j];
      if (other.channel < 0)
        continue;
      float otherRange = other.directional ? kFar : shadowRange(*other.light, kFar);
      bool overlap = bake.directional || other.directional || range >= kFar || otherRange >= kFar ||
        (bake.position-other.position).length() < range+otherRange;
      if (overlap)
        used[other.channel] = true;
    }
    for (int c = 0; c < SHADOW_MASK_CHANNELS && bake.channel < 0; ++c){
      if (!used[c])
        bake.channel = c;
    }
    if (bake.channel < 0)
      result.warnings.push_back("a mixed light overlaps "+std::to_string(SHADOW_MASK_CHANNELS)+
        " others: its shadows aren't in the shadow masks (they stay real-time, static models casting too)");
    else{
      result.shadowMaskChannels[lightIndex[i]] = bake.channel;
      ++maskedLights;
    }
  }
  int samples = (std::max)(settings.shadowSamples, 1);
  float sceneEps = 1e-5f*(1+sceneSize);

  //the way from position to a light: the direction, the cosine with the shading normal, the falloff, and where the
  //shadow rays leave from (front, or for a double-sided surface lit from behind back); false if the light doesn't reach
  struct LightPath{
    Vec3f toLight;
    float cosine = 0;
    float att = 1;
    Vec3f from;
  };
  auto pathTo = [&](const BakeLight& bake, const Vec3f& position, const Vec3f& normal, const Vec3f& front, const Vec3f* back, LightPath& path){
    if (bake.directional)
      path.toLight = bake.position;
    else{
      Vec3f delta = bake.position-position;
      float distance = delta.length();
      if (distance <= 0)
        return false;
      path.toLight = delta/distance;
      float cosine = (std::max)(-1.0f, (std::min)(1.0f, (path.toLight*-1.0f).dot(bake.spot)));
      if (std::acos(cosine) > bake.cutoff)
        return false;
      path.att = bake.light->falloff(distance);
      if (path.att <= 0)
        return false;
    }
    path.cosine = normal.dot(path.toLight);
    //a double-sided surface is lit on the side that faces the light (the rays leave from there)
    path.from = front;
    if (path.cosine < 0 && back){
      path.cosine = -path.cosine;
      path.from = *back;
    }
    return true;
  };
  //the share of the light's source that is seen from a point; count: the rays to a light with a source of a size
  auto visibility = [&](const BakeLight& bake, const Vec3f& from, const Vec3f& toLight, int count, Rng& rng){
    int rays = bake.source > 0 ? count : 1;
    int seen = 0;
    Vec3f lt, lb;
    frame(toLight, lt, lb);
    for (int s = 0; s < rays; ++s){
      Vec3f dir;
      float reach;
      if (bake.directional){
        dir = toLight;
        if (bake.source > 0){
          //uniformly in the cone of the sun's disc
          float cosMax = std::cos(bake.source);
          float z = 1-rng.next()*(1-cosMax);
          float r = std::sqrt((std::max)(0.0f, 1-z*z));
          float phi = 2*kPi*rng.next();
          dir = toLight*z+lt*(r*std::cos(phi))+lb*(r*std::sin(phi));
        }
        reach = kFar;
      }
      else{
        Vec3f target = bake.position;
        if (bake.source > 0){
          //uniformly on the disc of the bulb that faces the texel
          float r = bake.source*std::sqrt(rng.next());
          float phi = 2*kPi*rng.next();
          target = target+lt*(r*std::cos(phi))+lb*(r*std::sin(phi));
        }
        Vec3f delta = target-from;
        reach = delta.length();
        if (reach <= 0){
          ++seen;
          continue;
        }
        dir = delta/reach;
        reach *= 1-1e-4f;
      }
      if (!bvh.occluded(from, dir, reach, filter))
        ++seen;
    }
    return (float)seen/rays;
  };
  //a light's direct light at position, with the shading normal
  auto lightFrom = [&](const BakeLight& bake, const Vec3f& position, const Vec3f& normal, const Vec3f& front, const Vec3f* back, int count, Rng& rng){
    LightPath path;
    if (!pathTo(bake, position, normal, front, back, path) || path.cosine <= 0)
      return Vec3f(0, 0, 0);
    return bake.color*(path.cosine*path.att*visibility(bake, path.from, path.toLight, count, rng));
  };
  //the lights' direct light there: all of them, or the ones baked (not mixed)
  auto directLight = [&](const Vec3f& position, const Vec3f& normal, const Vec3f& front, const Vec3f* back, int count, Rng& rng,
      bool bakedOnly = false){
    Vec3f light(0, 0, 0);
    for (const BakeLight& bake : bakeLights){
      if (!bakedOnly || !bake.mixed)
        light = light+lightFrom(bake, position, normal, front, back, count, rng);
    }
    return light;
  };

  //whether a point off a surface (origin, away from it) is inside other geometry: rays along the surface, or the one
  //straight off it, see back faces. The nearest back face along the surface: its direction and distance (-1: none)
  auto insideAt = [&](const Vec3f& origin, const Vec3f& away, float reach, Vec3f& toBack, float& backDistance){
    backDistance = -1;
    TriangleBvh::Hit above;
    bool covered = bvh.intersect(origin, away, kFar, above, filter) && !above.front && !infos[above.triangle].doubleSided;
    Vec3f t, b;
    frame(away, t, b);
    for (int k = 0; k < 8; ++k){
      float angle = k*kPi/4;
      Vec3f dir = t*std::cos(angle)+b*std::sin(angle);
      TriangleBvh::Hit hit;
      if (bvh.intersect(origin, dir, reach, hit, filter) && !hit.front && !infos[hit.triangle].doubleSided &&
          (backDistance < 0 || hit.t < backDistance)){
        backDistance = hit.t;
        toBack = dir;
      }
    }
    return covered || backDistance >= 0;
  };

  //the baked lights' direct light at a texel; valid: false if it is inside other geometry. A texel whose surface goes
  //on behind another one (a ceiling's bars above its tiles) moves its point past that one's back, onto the part that
  //is seen. mixed: the mixed lights' direct light (for the bounces); mask: the share of each channel's light that
  //reaches it
  auto shade = [&](Texel& texel, uint32_t seed, bool& valid, Vec3f& mixed, MaskTexel& mask){
    mixed = Vec3f(0, 0, 0);
    mask = MaskTexel();
    float offset = texel.size*0.05f+sceneEps;
    Vec3f origin = texel.position+texel.away*offset;
    Vec3f toBack;
    float backDistance;
    valid = !insideAt(origin, texel.away, texel.size, toBack, backDistance);
    if (!valid && backDistance >= 0){
      //past the back face along the surface, if that is still within the texel (as far as a triangle that touches it
      //reaches) and still on the texel's own surface: the instance's front, as far off as the texel's own point. Past the
      //surface's edge (a tile's rim) the point would take the light of a gap
      float step = backDistance+offset;
      Vec3f moved = texel.position+toBack*step;
      Vec3f movedOrigin = moved+texel.away*offset;
      TriangleBvh::Hit surface;
      bool onSurface = step <= texel.size*kTouch &&
        bvh.intersect(movedOrigin, texel.away*-1.0f, 2*offset, surface, filter) && surface.front &&
        infos[surface.triangle].instance == texel.instance && std::fabs(surface.t-offset) < 0.5f*offset;
      if (onSurface){
        Vec3f unusedDir;
        float unusedDistance;
        if (!insideAt(movedOrigin, texel.away, texel.size, unusedDir, unusedDistance)){
          texel.position = moved;
          origin = moved+texel.away*offset;
          valid = true;
        }
      }
    }
    if (!valid)
      return Vec3f(0, 0, 0);
    Rng rng(seed);
    Vec3f back = texel.position-texel.away*offset;
    const Vec3f* behind = texel.twoSided ? &back : nullptr;
    Vec3f light = directLight(texel.position, texel.normal, origin, behind, samples, rng, true);
    for (const BakeLight& bake : bakeLights){
      if (!bake.mixed)
        continue;
      //the mask also where the surface faces away (its filtering at the terminator), not where the light doesn't reach
      LightPath path;
      if (!pathTo(bake, texel.position, texel.normal, origin, behind, path))
        continue;
      float seen = visibility(bake, path.from, path.toLight, samples, rng);
      if (bake.channel >= 0)
        mask.v[bake.channel] = seen;
      if (path.cosine > 0)
        mixed = mixed+bake.color*(path.cosine*path.att*seen);
    }
    return light;
  };

  //the light a bounce's ray brings from what it hits: its light of the bounce before (before, by atlas) times its colour, and its own
  auto incoming = [&](const Vec3f& origin, const Vec3f& dir, Rng& rng, const std::vector<std::vector<Vec3f>>& before){
    TriangleBvh::Hit hit;
    if (!bvh.intersect(origin, dir, kFar, hit, filter))
      return settings.skyMap ? settings.sky+settings.skyMap->at(dir) : settings.sky;
    const TriInfo& info = infos[hit.triangle];
    if (!hit.front && !info.doubleSided)
      return Vec3f(0, 0, 0);
    const SurfaceInfo& surface = surfaces[info.surface];
    float w = 1-hit.u-hit.v;
    Vec2f uv = info.uv[0]*w+info.uv[1]*hit.u+info.uv[2]*hit.v;
    Vec3f albedo = surface.linear;
    if (surface.texture || info.colors >= 0){
      Vec3f color = surface.diffuse;
      if (surface.texture)
        color = color*colorAt(*surface.texture, uv.x, uv.y);
      if (info.colors >= 0){
        const Vec3f* c = &cornerColors[info.colors];
        color = color*(c[0]*w+c[1]*hit.u+c[2]*hit.v);
      }
      albedo = srgbToLinear(color);
    }
    float metallic = surface.metallic;
    if (surface.metallicTexture && metallic > 0){
      int x, y;
      pixelAt(*surface.metallicTexture, uv.x, uv.y, x, y);
      int channel = surface.metallicTexture->getNumChannels() >= 3 ? 2 : 0;
      metallic *= surface.metallicTexture->getPixelChannel(x, y, channel)/255.0f;
    }
    albedo = albedo*(1-metallic);
    Vec3f glow = surface.emissive;
    if (surface.emissiveTexture && (glow.x > 0 || glow.y > 0 || glow.z > 0))
      glow = glow*srgbToLinear(colorAt(*surface.emissiveTexture, uv.x, uv.y));
    Vec3f light;
    if (info.atlas >= 0){
      Vec2f at = info.lightmap[0]*w+info.lightmap[1]*hit.u+info.lightmap[2]*hit.v;
      light = sampleAtlas(before[info.atlas], result.widths[info.atlas], result.heights[info.atlas], at.x, at.y);
    }
    else{
      //without a place in the lightmaps: its direct light, worked out here
      const Vec3f* c = &corners[(size_t)hit.triangle*3];
      Vec3f normal = (c[1]-c[0]).cross(c[2]-c[0]);
      if (normal.length() <= 0)
        return glow;
      normal.normalize();
      if (!hit.front)
        normal = normal*-1.0f;
      Vec3f position = origin+dir*hit.t;
      Vec3f from = position+normal*(sceneEps*10+hit.t*1e-4f);
      light = directLight(position, normal, from, nullptr, 1, rng);
    }
    return glow+albedo*light;
  };

  //a bounce's light at a texel: the rays' light, cosine-weighted around its normal
  int bounceSamples = (std::max)(settings.bounceSamples, 1);
  auto gather = [&](const Texel& texel, uint32_t seed, const std::vector<std::vector<Vec3f>>& before, float& variance){
    Rng rng(seed);
    float offset = texel.size*0.05f+sceneEps;
    Vec3f origin = texel.position+texel.away*offset;
    Vec3f t, b;
    frame(texel.normal, t, b);
    Vec3f sum(0, 0, 0);
    float squares = 0;
    for (int s = 0; s < bounceSamples; ++s){
      float r1 = rng.next();
      float r = std::sqrt(r1);
      float phi = 2*kPi*rng.next();
      Vec3f dir = t*(r*std::cos(phi))+b*(r*std::sin(phi))+texel.normal*std::sqrt((std::max)(0.0f, 1-r1));
      //a shading normal that leans away from the triangle's: mirrored above the surface
      float side = dir.dot(texel.away);
      if (side <= 0)
        dir = dir-texel.away*(2*side-1e-4f);
      Vec3f light = incoming(origin, dir.normalized(), rng, before);
      sum = sum+light;
      squares += luminance(light)*luminance(light);
    }
    //the variance of the mean's brightness, for the filter
    Vec3f mean = sum/(float)bounceSamples;
    variance = (std::max)(0.0f, squares/bounceSamples-luminance(mean)*luminance(mean))/bounceSamples;
    return mean;
  };

  //runRows: row by row, f(atlas, x, y, index) for each texel a triangle covers
  std::vector<int> rowAtlas, rowY;
  for (int a = 0; a < atlases; ++a){
    for (int y = 0; y < result.heights[a]; ++y){
      rowAtlas.push_back(a);
      rowY.push_back(y);
    }
  }
  int threads = settings.threads > 0 ? settings.threads : (int)std::thread::hardware_concurrency();
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
  threads = 1;
#endif
  threads = (std::max)(threads, 1);
  int totalRows = (int)rowAtlas.size();
  //f(i) for i from 0 to count-1, in threads; false if cancelled
  auto runAll = [&](const std::string& what, float from, float to, int count, const std::function<void(int)>& f){
    std::atomic<int> next(0), done(0);
    std::atomic<bool> cancelled(false);
    if (threads == 1){
      for (int i = 0; i < count && !cancelled; ++i){
        f(i);
        if ((i & 15) == 15 && !report(from+(to-from)*(i+1)/(float)count, what))
          cancelled = true;
      }
    }
    else{
      auto work = [&](){
        while (!cancelled){
          int i = next++;
          if (i >= count)
            break;
          f(i);
          ++done;
        }
      };
      std::vector<std::thread> pool;
      for (int i = 0; i < threads; ++i)
        pool.emplace_back(work);
      while (done < count && !cancelled){
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (!report(from+(to-from)*done/(float)count, what))
          cancelled = true;
      }
      for (std::thread& thread : pool)
        thread.join();
    }
    return !cancelled;
  };
  auto runRows = [&](const std::string& what, float from, float to, const std::function<void(int, int, int, size_t)>& f){
    return runAll(what, from, to, totalRows, [&](int row){
      int a = rowAtlas[row];
      int y = rowY[row];
      int width = result.widths[a];
      for (int x = 0; x < width; ++x){
        size_t index = (size_t)y*width+x;
        if (texels[a][index].instance >= 0)
          f(a, x, y, index);
      }
    });
  };

  //each texel's random numbers: the same with any threads; another stream for each bounce
  uint32_t baseSeed = hashInt(settings.seed+0x9e3779b9u);
  auto seedOf = [&](int a, int x, int y, int pass){
    uint32_t seed = hashInt(baseSeed ^ hashInt((uint32_t)a*0x632be5abu ^ hashInt((uint32_t)x ^ ((uint32_t)y << 16))));
    return pass == 0 ? seed : hashInt(seed+(uint32_t)pass*0x85ebca6bu);
  };

  int bounces = (std::max)(settings.bounces, 0);
  //a light probe's light and how far it sees; false if it is inside geometry
  int probeSamples = (std::max)(settings.probeSamples, 16);
  auto bakeProbe = [&](int index, const std::vector<std::vector<Vec3f>>& before){
    LightProbeGrid::Probe& probe = result.probes.getProbe(index);
    probe.light = SphericalLight();
    Vec3f position = result.probes.getPosition(index);
    Rng rng(hashInt(baseSeed ^ hashInt((uint32_t)index+0x51ed270bu)));
    for (int i = 0; i < 6; ++i){
      Vec3f dir(0, 0, 0);
      dir[i/2] = i%2 ? -1.0f : 1.0f;
      float reach = 2*result.probes.getSpacing()[i/2];
      TriangleBvh::Hit hit;
      probe.reach[i] = bvh.intersect(position, dir, reach, hit, filter) ? hit.t : reach;
    }
    //evenly over the sphere (a spiral), turned at random
    const float kGolden = 2.39996322972865f;
    float turn = 2*kPi*rng.next();
    int backs = 0;
    for (int s = 0; s < probeSamples; ++s){
      float z = 1-(2*s+1)/(float)probeSamples;
      float r = std::sqrt((std::max)(0.0f, 1-z*z));
      float phi = turn+s*kGolden;
      Vec3f dir(r*std::cos(phi), z, r*std::sin(phi));
      TriangleBvh::Hit hit;
      if (bvh.intersect(position, dir, kFar, hit, filter) && !hit.front && !infos[hit.triangle].doubleSided){
        ++backs;
        continue;
      }
      //each ray stands for 4 pi/probeSamples of the sphere
      if (bounces > 0)
        probe.light.addLight(dir, incoming(position, dir, rng, before)*(4.0f/probeSamples));
    }
    if (backs > kInsideShare*probeSamples)
      return false;
    for (const BakeLight& bake : bakeLights){
      //what a surface facing the light takes
      Vec3f toLight = bake.directional ? bake.position : bake.position-position;
      if (toLight.length() <= 0)
        continue;
      toLight.normalize();
      //a mixed light's direct light is drawn in real time; the probe knows its shadow
      if (bake.mixed){
        LightPath path;
        if (bake.channel >= 0 && pathTo(bake, position, toLight, position, nullptr, path))
          probe.occlusion[bake.channel] = visibility(bake, position, path.toLight, samples, rng);
        continue;
      }
      probe.light.addLight(toLight, lightFrom(bake, position, toLight, position, nullptr, samples, rng));
    }
    return true;
  };

  //the direct light
  if (bounces == 0 && emissive)
    result.warnings.push_back("emissive surfaces light nothing without bounces");
  if (bounces == 0 && (settings.skyMap || settings.sky.x > 0 || settings.sky.y > 0 || settings.sky.z > 0))
    result.warnings.push_back("the sky lights nothing without bounces");
  const float kProbeShare = 0.05f;
  const float kBakeShare = 0.9f-kProbeShare;
  float share = kBakeShare/(1+bounces);
  result.light.resize(atlases);
  std::vector<std::vector<uint8_t>> validity(atlases);
  bool anyMixed = false;
  for (const BakeLight& bake : bakeLights)
    anyMixed = anyMixed || bake.mixed;
  std::vector<std::vector<Vec3f>> mixedLight(anyMixed ? atlases : 0);
  std::vector<std::vector<MaskTexel>> masks(maskedLights > 0 ? atlases : 0);
  for (int a = 0; a < atlases; ++a){
    size_t size = (size_t)result.widths[a]*result.heights[a];
    result.light[a].assign(size, Vec3f(0, 0, 0));
    validity[a].assign(size, 0);
    if (anyMixed)
      mixedLight[a].assign(size, Vec3f(0, 0, 0));
    if (maskedLights > 0)
      masks[a].assign(size, MaskTexel());
  }
  bool baked = runRows("Baking direct light", 0.05f, 0.05f+share, [&](int a, int x, int y, size_t index){
    bool valid;
    Vec3f mixed;
    MaskTexel mask;
    result.light[a][index] = shade(texels[a][index], seedOf(a, x, y, 0), valid, mixed, mask);
    validity[a][index] = valid ? 1 : 0;
    if (anyMixed)
      mixedLight[a][index] = mixed;
    if (maskedLights > 0)
      masks[a][index] = mask;
  });
  if (!baked)
    return fail("cancelled");
  result.inside.resize(atlases);
  for (int a = 0; a < atlases; ++a){
    result.inside[a].assign(validity[a].size(), 0);
    for (size_t i = 0; i < validity[a].size(); ++i){
      result.inside[a][i] = texels[a][i].instance >= 0 && !validity[a][i] ? 1 : 0;
      if (texels[a][i].instance >= 0)
        ++result.texels;
    }
  }

  //texels inside geometry and those no triangle covers take their valid neighbours' light; the bounces
  //read the light of the bounce before so, as the lightmaps will have it. What the surfaces reflect has the
  //mixed lights' light too
  std::vector<std::vector<Vec3f>> before = result.light;
  for (int a = 0; a < atlases; ++a){
    if (anyMixed){
      for (size_t i = 0; i < before[a].size(); ++i)
        before[a][i] = before[a][i]+mixedLight[a][i];
    }
    dilate(before[a], validity[a], result.widths[a], result.heights[a], padding+2);
  }
  //the light probes: with the light of the bounce before the last, so that they have as many bounces as the lightmaps
  if (settings.probeSpacing > 0)
    result.probes = placeProbes(corners, settings.probeSpacing, settings.maxProbes);
  std::vector<uint8_t> probeInside(result.probes.getNumProbes(), 0);
  auto bakeProbes = [&](){
    if (result.probes.isEmpty())
      return true;
    float from = 0.05f+kBakeShare;
    return runAll("Baking light probes", from, from+kProbeShare, result.probes.getNumProbes(), [&](int i){
      probeInside[i] = bakeProbe(i, before) ? 0 : 1;
    });
  };
  if (bounces == 0 && !bakeProbes())
    return fail("cancelled");
  std::vector<std::vector<Vec3f>> bounced(atlases);
  std::vector<std::vector<float>> variance(atlases);
  for (int bounce = 1; bounce <= bounces; ++bounce){
    for (int a = 0; a < atlases; ++a){
      bounced[a].assign(result.light[a].size(), Vec3f(0, 0, 0));
      variance[a].assign(result.light[a].size(), 0.0f);
    }
    std::string what = "Bouncing light ("+std::to_string(bounce)+" of "+std::to_string(bounces)+")";
    float from = 0.05f+share*bounce;
    baked = runRows(what, from, from+share, [&](int a, int x, int y, size_t index){
      if (validity[a][index])
        bounced[a][index] = gather(texels[a][index], seedOf(a, x, y, bounce), before, variance[a][index]);
    });
    if (!baked || (bounce == bounces && !bakeProbes()))
      return fail("cancelled");
    for (int a = 0; a < atlases; ++a){
      int width = result.widths[a];
      int height = result.heights[a];
      if (settings.denoise > 0)
        denoise(bounced[a], variance[a], texels[a], validity[a], width, height, settings.denoise);
      for (size_t i = 0; i < before[a].size(); ++i)
        before[a][i] = result.light[a][i]+bounced[a][i]+(anyMixed ? mixedLight[a][i] : Vec3f(0, 0, 0));
      dilate(before[a], validity[a], width, height, padding+2);
    }
  }
  if (!result.probes.isEmpty() && !fillProbes(result.probes, probeInside, result.insideProbes)){
    result.warnings.push_back("no light probes: all of them are inside geometry");
    result.probes = LightProbeGrid();
  }
  if (!report(0.95f, "Writing the atlases"))
    return fail("cancelled");
  //the lightmaps: the baked lights' direct light and all bounced light (not the mixed lights' direct light)
  for (int a = 0; a < atlases; ++a){
    if (bounces > 0){
      for (size_t i = 0; i < result.light[a].size(); ++i)
        result.light[a][i] = result.light[a][i]+bounced[a][i];
    }
    dilate(result.light[a], validity[a], result.widths[a], result.heights[a], padding+2);
    result.images.push_back(encodeRgbmImage(result.light[a], result.widths[a], result.heights[a]));
  }
  //the shadow masks, filled as the lightmaps
  for (size_t a = 0; a < masks.size(); ++a){
    int width = result.widths[a];
    int height = result.heights[a];
    dilate(masks[a], validity[a], width, height, padding+2);
    std::vector<float> values(masks[a].size()*SHADOW_MASK_CHANNELS);
    std::unique_ptr<Image> image(new Image(SHADOW_MASK_CHANNELS, width, height));
    uint8_t* data = image->getData();
    for (size_t i = 0; i < masks[a].size(); ++i){
      for (int c = 0; c < SHADOW_MASK_CHANNELS; ++c){
        float v = (std::max)(0.0f, (std::min)(1.0f, masks[a][i].v[c]));
        values[i*SHADOW_MASK_CHANNELS+c] = v;
        data[i*SHADOW_MASK_CHANNELS+c] = (uint8_t)std::lround(v*255);
      }
    }
    result.shadowMasks.push_back(std::move(values));
    result.shadowMaskImages.push_back(std::move(image));
  }
  report(1, "Done");
  return true;
}

namespace{

std::string lowerExtension(const std::string& path){
  size_t dot = path.find_last_of('.');
  size_t slash = path.find_last_of("/\\");
  if (dot == std::string::npos || (slash != std::string::npos && dot < slash))
    return "";
  std::string ext = path.substr(dot+1);
  for (char& c : ext)
    c = (char)std::tolower((unsigned char)c);
  return ext;
}

//! a path in the file system made absolute, with forward slashes
std::string absolutePath(const std::string& asset){
  //a relative path is an asset's, below the asset root, as the level loaded it
  std::string path = Assets::getFilePath(asset);
  std::error_code ec;
  std::filesystem::path absolute = std::filesystem::absolute(std::filesystem::path((const char8_t*)path.c_str()), ec);
  if (ec)
    return path;
  //normal: absolute keeps the path's ".." on some systems
  std::u8string text = absolute.lexically_normal().generic_u8string();
  return std::string(text.begin(), text.end());
}

bool staticAll(const SceneNode* node){
  for (; node; node = node->getParent()){
    if (!node->isStatic())
      return false;
  }
  return true;
}

}

bool CGE::bakeLevel(Level& level, const std::string& prefix, const LightBakeSettings& settings,
  LevelBakeReport& report, const LightBakeProgress& progress, std::string* error){
  LevelBake bake;
  bool done = prepareLevelBake(level, prefix, settings, bake, progress, error) && runLevelBake(bake, progress, error) &&
    finishLevelBake(level, bake, error);
  report = bake.report;
  return done;
}

namespace{

//! a copy of a texture with an image of its own (read from its file, else a copy of its image); nullptr if it has none
std::shared_ptr<MaterialTexture> ownCopy(const std::shared_ptr<MaterialTexture>& texture,
  std::map<const MaterialTexture*, std::shared_ptr<MaterialTexture>>& copies){
  if (!texture)
    return nullptr;
  auto found = copies.find(texture.get());
  if (found != copies.end())
    return found->second;
  std::unique_ptr<Image> image;
  if (!texture->getPath().empty()){
    std::vector<uint8> bytes;
    if (Assets::load(texture->getPath(), bytes) && !bytes.empty())
      image.reset(ImageLoader::load(bytes.data(), (unsigned)bytes.size(), ImageLoader::determineType(texture->getPath())));
  }
  if (!image && texture->getImage())
    image.reset(texture->getImage()->convertImage(texture->getImage()->getNumChannels()));
  std::shared_ptr<MaterialTexture> copy = image ? std::make_shared<MaterialTexture>(std::move(image), texture->getName()) : nullptr;
  copies[texture.get()] = copy;
  return copy;
}

}

bool CGE::prepareLevelBake(Level& level, const std::string& prefix, const LightBakeSettings& settings, LevelBake& bake,
  const LightBakeProgress& progress, std::string* error){
  auto fail = [&](const std::string& why){
    if (error)
      *error = why;
    return false;
  };
  bake.prefix = prefix;
  bake.settings = settings;
  bake.models.clear();
  bake.instances.clear();
  bake.lights.clear();
  bake.levelLights.clear();
  bake.materials.clear();
  bake.result = LightBakeResult();
  bake.report = LevelBakeReport();
  level.updateLights();
  std::vector<SceneNode*> nodes = level.getNodes();
  //the static models, and the lights baked: copies, since the level's follow their nodes while it is drawn
  std::vector<Model*>& models = bake.models;
  for (SceneNode* node : nodes){
    const Level::NodeInfo* info = level.getInfo(node);
    if (!info)
      continue;
    if (info->kind == Level::NodeKind::Light && info->light && info->light->getMobility() != Light::Movable){
      bake.lights.push_back(std::make_unique<Light>(*info->light));
      bake.levelLights.push_back(info->light);
      if (info->light->getMobility() == Light::Mixed)
        ++bake.report.mixedLights;
    }
    if (info->kind != Level::NodeKind::Model)
      continue;
    for (Model* model : level.getLightmapModels(node)){
      Mesh* mesh = model->getMesh();
      if (!mesh || mesh->getNumTriangles() == 0 || !staticAll(model))
        continue;
      if (mesh->isSkinned() || model->getSkin()){
        bake.report.warnings.push_back(node->getName()+": its skinned mesh "+mesh->getName()+" isn't baked");
        continue;
      }
      models.push_back(model);
    }
  }
  if (models.empty())
    return fail("the level has no static model copies to bake");
  if (bake.lights.empty())
    bake.report.warnings.push_back("the level has no static or mixed lights: only emissive surfaces and the sky light the lightmaps");

  //meshes without lightmap coordinates get them, in their files too
  struct Place{
    std::string file;
    ModelFile* model;
    int index;
  };
  std::map<const Mesh*, Place> fileOf;
  for (const auto& entry : level.getModelFiles()){
    const std::vector<std::unique_ptr<Mesh>>& meshes = entry.second->getMeshes();
    for (size_t i = 0; i < meshes.size(); ++i)
      fileOf[meshes[i].get()] = Place{entry.first, entry.second.get(), (int)i};
  }
  std::map<std::string, std::vector<Mesh*>> lacking;
  for (Model* model : models){
    Mesh* mesh = model->getMesh();
    if (mesh->hasLightmapCoords())
      continue;
    auto found = fileOf.find(mesh);
    std::vector<Mesh*>& list = lacking[found == fileOf.end() ? std::string() : found->second.file];
    if (std::find(list.begin(), list.end(), mesh) == list.end())
      list.push_back(mesh);
  }
  for (const auto& entry : lacking){
    const std::string& file = entry.first;
    std::string ext = lowerExtension(file);
    if (file.empty() || (ext != "gltf" && ext != "glb")){
      for (Mesh* mesh : entry.second)
        bake.report.warnings.push_back((file.empty() ? std::string("a mesh") : file)+": "+mesh->getName()+
          " has no lightmap coordinates and only glTF files get them: it only blocks light");
      continue;
    }
    if (progress && !progress(0, "Unwrapping "+file))
      return fail("cancelled");
    //the layouts, worked out once: for the level's meshes and the file's
    std::vector<std::pair<int, Mesh::LightmapUnwrap>> unwraps;
    for (Mesh* mesh : entry.second){
      Mesh::LightmapUnwrap unwrap;
      std::string why;
      if (!mesh->computeLightmapUnwrap(unwrap, settings.texelsPerUnit, settings.padding, &why)){
        bake.report.warnings.push_back(file+": "+why);
        continue;
      }
      unwraps.emplace_back(fileOf[mesh].index, std::move(unwrap));
    }
    if (unwraps.empty())
      continue;
    //written as loaded: the level's changes to the materials aren't the file's. By its absolute path, so that
    //its textures' paths are absolute too: the file goes on naming them (ModelFile::SaveOptions), not copies
    std::string path = absolutePath(file);
    std::string loadError;
    std::unique_ptr<ModelFile> fresh = ModelFile::load(path, &loadError);
    if (!fresh || fresh->getMeshes().size() != fileOf[entry.second.front()].model->getMeshes().size()){
      bake.report.warnings.push_back(file+": cannot be loaded again to be written with lightmap coordinates"+
        (loadError.empty() ? std::string() : ": "+loadError));
      continue;
    }
    //what reading left out (e.g. a texture whose image is missing) would be lost from the file
    if (!fresh->getWarnings().empty()){
      std::string lost;
      for (const std::string& warning : fresh->getWarnings())
        lost += (lost.empty() ? "" : "; ")+warning;
      bake.report.warnings.push_back(file+": not written again, it would lose what reading leaves out ("+lost+
        "); its meshes without lightmap coordinates only block light");
      continue;
    }
    bool applied = true;
    for (const auto& unwrap : unwraps)
      applied = applied && fresh->getMeshes()[unwrap.first]->applyLightmapUnwrap(unwrap.second);
    if (!applied){
      bake.report.warnings.push_back(file+": changed since it was loaded; not given lightmap coordinates");
      continue;
    }
    ModelFile::SaveOptions options;
    options.referenceImageFiles = true;
    //first under another name: a file the writer can't write whole (e.g. its animations) stays as it is
    std::string stem = path.substr(0, path.size()-ext.size()-1);
    std::string trial = stem+".cge_bake_trial."+ext;
    std::string saveError;
    std::vector<std::string> saveWarnings;
    bool tried = fresh->save(trial, options, &saveError, &saveWarnings);
    std::remove(trial.c_str());
    std::remove((stem+".cge_bake_trial.bin").c_str());
    if (!tried)
      return fail("cannot write "+file+": "+saveError);
    if (!saveWarnings.empty()){
      std::string lost;
      for (const std::string& warning : saveWarnings)
        lost += (lost.empty() ? "" : "; ")+warning;
      bake.report.warnings.push_back(file+": not written again, it would lose what the writer leaves out ("+lost+
        "); its meshes without lightmap coordinates only block light");
      continue;
    }
    if (!fresh->save(path, options, &saveError, &saveWarnings))
      return fail("cannot write "+file+": "+saveError);
    const ModelFile* own = fileOf[entry.second.front()].model;
    for (const auto& unwrap : unwraps)
      own->getMeshes()[unwrap.first]->applyLightmapUnwrap(unwrap.second);
    bake.report.rewritten.push_back(file);
  }

  //the materials as the baker reads them, with images of their own (a level's textures give theirs to the render device)
  std::map<const Material*, const Material*> copyOf;
  std::map<const MaterialTexture*, std::shared_ptr<MaterialTexture>> textures;
  auto materialCopy = [&](const Material* material) -> const Material*{
    if (!material)
      return nullptr;
    auto found = copyOf.find(material);
    if (found != copyOf.end())
      return found->second;
    std::unique_ptr<Material> copy(new Material(*material));
    copy->setDiffuseTexture(ownCopy(material->getDiffuseTexture(), textures));
    copy->setMetallicRoughnessTexture(ownCopy(material->getMetallicRoughnessTexture(), textures));
    copy->setEmissiveTexture(ownCopy(material->getEmissiveTexture(), textures));
    const Material* made = copy.get();
    bake.materials.push_back(std::move(copy));
    copyOf[material] = made;
    return made;
  };
  for (Model* model : models){
    LightBakeInstance instance;
    instance.mesh = model->getMesh();
    instance.world = model->getWorldTrafo();
    for (size_t i = 0; i < instance.mesh->getMaterials().size(); ++i)
      instance.materials.push_back(materialCopy(model->getMaterial((int)i)));
    instance.receives = instance.mesh->hasLightmapCoords();
    bake.instances.push_back(instance);
  }
  if (settings.levelSky){
    bake.settings.sky = level.getScene().getPlainSkyLight();
    bake.settings.skyMap = level.getScene().getSkyMap();
  }
  return true;
}

bool CGE::runLevelBake(LevelBake& bake, const LightBakeProgress& progress, std::string* error){
  std::vector<const Light*> lights;
  for (const auto& light : bake.lights)
    lights.push_back(light.get());
  std::string bakeError;
  if (!bakeLightmaps(bake.instances, lights, bake.settings, bake.result, progress, &bakeError)){
    if (error)
      *error = bakeError;
    return false;
  }
  return true;
}

bool CGE::finishLevelBake(Level& level, LevelBake& bake, std::string* error){
  auto fail = [&](const std::string& why){
    if (error)
      *error = why;
    return false;
  };
  LevelBakeReport& report = bake.report;
  LightBakeResult& result = bake.result;
  const std::string& prefix = bake.prefix;
  for (const std::string& warning : result.warnings)
    report.warnings.push_back(warning);
  for (size_t a = 0; a < result.inside.size(); ++a){
    for (uint8_t inside : result.inside[a])
      report.insideTexels += inside;
  }
  report.texels = result.texels;
  for (size_t i = 0; i < result.images.size(); ++i){
    std::string path = prefix+"_lightmap"+std::to_string(i)+".png";
    if (!result.images[i]->savePng(path))
      return fail("cannot write "+path);
    report.files.push_back(path);
  }
  for (size_t i = 0; i < result.shadowMaskImages.size(); ++i){
    std::string path = prefix+"_shadowmask"+std::to_string(i)+".png";
    if (!result.shadowMaskImages[i]->savePng(path))
      return fail("cannot write "+path);
    report.shadowMaskFiles.push_back(path);
  }
  if (!result.probes.isEmpty()){
    report.probesFile = prefix+"_probes.bin";
    if (!result.probes.save(report.probesFile))
      return fail("cannot write "+report.probesFile);
    report.probes = result.probes.getNumProbes();
    report.insideProbes = result.insideProbes;
  }
  if (!level.setLightProbes(report.probesFile))
    report.warnings.push_back("the light probes written can't be read again");
  level.clearLightmaps();
  if (!level.setLightmaps(report.files))
    report.warnings.push_back("a lightmap written can't be read again");
  if (!level.setShadowMasks(report.shadowMaskFiles))
    report.warnings.push_back("a shadow mask written can't be read again");
  for (size_t i = 0; i < bake.models.size(); ++i){
    const LightBakeResult::Place& place = result.places[i];
    if (place.atlas < 0)
      continue;
    level.setLightmap(bake.models[i], place.atlas, place.scale, place.offset);
    ++report.meshes;
  }
  //the mixed lights' channels; the level's other lights have none (any from a bake before is gone)
  for (SceneNode* node : level.getNodes()){
    const Level::NodeInfo* info = level.getInfo(node);
    if (info && info->kind == Level::NodeKind::Light && info->light)
      info->light->setShadowMaskChannel(-1);
  }
  for (size_t i = 0; i < bake.levelLights.size(); ++i){
    int channel = i < result.shadowMaskChannels.size() ? result.shadowMaskChannels[i] : -1;
    if (channel >= 0 && !report.shadowMaskFiles.empty()){
      bake.levelLights[i]->setShadowMaskChannel(channel);
      ++report.maskedLights;
    }
  }
  report.lights = (int)bake.lights.size();
  return true;
}
