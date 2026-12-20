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

//! what the rays need of a triangle besides its corners
struct TriInfo{
  //! the AlphaTest; -1: opaque
  int alpha = -1;
  bool doubleSided = false;
  //! the base texture's coordinates at the corners (for the alpha test)
  Vec2f uv[3];
};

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
  std::map<const MaterialTexture*, std::unique_ptr<Image>> loaded;
  std::map<const Material*, int> alphaOf;
  float sceneSize = 0;
  for (const LightBakeInstance& instance : instances){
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
      TriInfo info;
      if (material){
        info.doubleSided = material->isDoubleSided();
        Material::AlphaMode mode = material->getAlphaMode();
        bool masked = mode == Material::AlphaMode::Mask || mode == Material::AlphaMode::Blend ||
          (mode == Material::AlphaMode::Default && material->isTransparent());
        if (masked){
          auto found = alphaOf.find(material);
          if (found == alphaOf.end()){
            AlphaTest test;
            test.factor = material->getDiffuse().a*material->getOpacity();
            test.cutoff = mode == Material::AlphaMode::Mask ? material->getAlphaCutoff() : 0.5f;
            const std::shared_ptr<MaterialTexture>& texture = material->getDiffuseTexture();
            if (texture){
              test.image = texture->getImage();
              if (!test.image && !texture->getPath().empty()){
                std::unique_ptr<Image>& image = loaded[texture.get()];
                if (!image){
                  std::vector<uint8> bytes;
                  if (Assets::load(texture->getPath(), bytes) && !bytes.empty())
                    image.reset(ImageLoader::load(bytes.data(), (unsigned)bytes.size(), ImageLoader::determineType(texture->getPath())));
                }
                test.image = image.get();
              }
              if (!test.image)
                result.warnings.push_back(material->getName()+": its texture can't be read for its alpha; it blocks light as its colour's alpha says");
              else if (!test.image->hasAlpha() && test.image->getNumChannels() != 2)
                test.image = nullptr;
            }
            found = alphaOf.emplace(material, (int)alphas.size()).first;
            alphas.push_back(test);
          }
          const AlphaTest& test = alphas[found->second];
          //a surface that lets all light through blocks none
          if (!test.image && test.factor < test.cutoff)
            continue;
          if (test.image){
            info.alpha = found->second;
            const Triangle* tri = mesh->getTriangleIndices(t);
            for (int k = 0; k < 3; ++k){
              int ti = tri->texdata[k];
              if (mesh->getNumTexCoords() > 0 && ti >= 0 && ti < mesh->getNumTexCoords()){
                Vec3f uv = mesh->getTexCoord(ti);
                info.uv[k] = Vec2f(uv.x, uv.y);
              }
            }
          }
        }
      }
      const Triangle* tri = mesh->getTriangleIndices(t);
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
  };
  std::vector<BakeLight> bakeLights;
  for (const Light* light : lights){
    if (!light)
      continue;
    BakeLight bake;
    bake.light = light;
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
  }
  int samples = (std::max)(settings.shadowSamples, 1);
  float sceneEps = 1e-5f*(1+sceneSize);

  //the light at a texel
  auto shade = [&](const Texel& texel, uint32_t seed, bool& valid){
    Vec3f light(0, 0, 0);
    float offset = texel.size*0.05f+sceneEps;
    Vec3f origin = texel.position+texel.away*offset;
    //inside other geometry: rays along the surface, or the one straight off it, see back faces
    Vec3f t, b;
    frame(texel.away, t, b);
    valid = true;
    TriangleBvh::Hit above;
    if (bvh.intersect(origin, texel.away, kFar, above, filter) && !above.front && !infos[above.triangle].doubleSided)
      valid = false;
    for (int k = 0; k < 8 && valid; ++k){
      float angle = k*kPi/4;
      Vec3f dir = t*std::cos(angle)+b*std::sin(angle);
      TriangleBvh::Hit hit;
      if (bvh.intersect(origin, dir, texel.size, hit, filter) && !hit.front && !infos[hit.triangle].doubleSided)
        valid = false;
    }
    if (!valid)
      return light;
    Rng rng(seed);
    for (const BakeLight& bake : bakeLights){
      Vec3f toLight;
      float distance = kFar;
      float att = 1;
      if (bake.directional)
        toLight = bake.position;
      else{
        Vec3f delta = bake.position-texel.position;
        distance = delta.length();
        if (distance <= 0)
          continue;
        toLight = delta/distance;
        float cosine = (std::max)(-1.0f, (std::min)(1.0f, (toLight*-1.0f).dot(bake.spot)));
        if (std::acos(cosine) > bake.cutoff)
          continue;
        att = bake.light->falloff(distance);
      }
      float cosine = texel.normal.dot(toLight);
      //a double-sided surface is lit on the side that faces the light (the rays leave from there)
      Vec3f from = origin;
      if (cosine < 0 && texel.twoSided){
        cosine = -cosine;
        from = texel.position-texel.away*offset;
      }
      if (cosine <= 0 || att <= 0)
        continue;
      //the share of the light's source that is seen
      int count = bake.source > 0 ? samples : 1;
      int seen = 0;
      Vec3f lt, lb;
      frame(toLight, lt, lb);
      for (int s = 0; s < count; ++s){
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
      float visibility = (float)seen/count;
      light = light+bake.color*(cosine*att*visibility);
    }
    return light;
  };

  //row by row, in threads
  std::vector<int> rowAtlas, rowY;
  for (int a = 0; a < atlases; ++a){
    for (int y = 0; y < result.heights[a]; ++y){
      rowAtlas.push_back(a);
      rowY.push_back(y);
    }
  }
  result.light.resize(atlases);
  std::vector<std::vector<uint8_t>> validity(atlases);
  for (int a = 0; a < atlases; ++a){
    result.light[a].assign((size_t)result.widths[a]*result.heights[a], Vec3f(0, 0, 0));
    validity[a].assign((size_t)result.widths[a]*result.heights[a], 0);
  }
  std::atomic<int> nextRow(0), doneRows(0);
  std::atomic<bool> cancelled(false);
  uint32_t baseSeed = hashInt(settings.seed+0x9e3779b9u);
  auto bakeRow = [&](int row){
    int a = rowAtlas[row];
    int y = rowY[row];
    int width = result.widths[a];
    for (int x = 0; x < width; ++x){
      size_t index = (size_t)y*width+x;
      const Texel& texel = texels[a][index];
      if (texel.instance < 0)
        continue;
      uint32_t seed = hashInt(baseSeed ^ hashInt((uint32_t)a*0x632be5abu ^ hashInt((uint32_t)x ^ ((uint32_t)y << 16))));
      bool valid;
      Vec3f light = shade(texel, seed, valid);
      result.light[a][index] = light;
      validity[a][index] = valid ? 1 : 0;
    }
  };
  auto work = [&](){
    while (!cancelled){
      int row = nextRow++;
      if (row >= (int)rowAtlas.size())
        break;
      bakeRow(row);
      ++doneRows;
    }
  };
  int threads = settings.threads > 0 ? settings.threads : (int)std::thread::hardware_concurrency();
#if defined(__EMSCRIPTEN__) && !defined(__EMSCRIPTEN_PTHREADS__)
  threads = 1;
#endif
  threads = (std::max)(threads, 1);
  int totalRows = (int)rowAtlas.size();
  const float kBakeShare = 0.9f;
  if (threads == 1){
    for (int row = 0; row < totalRows && !cancelled; ++row){
      bakeRow(row);
      if ((row & 15) == 15 && !report(0.05f+kBakeShare*(row+1)/(float)totalRows, "Baking direct light"))
        cancelled = true;
    }
  }
  else{
    std::vector<std::thread> pool;
    for (int i = 0; i < threads; ++i)
      pool.emplace_back(work);
    while (doneRows < totalRows && !cancelled){
      std::this_thread::sleep_for(std::chrono::milliseconds(50));
      if (!report(0.05f+kBakeShare*doneRows/(float)totalRows, "Baking direct light"))
        cancelled = true;
    }
    for (std::thread& thread : pool)
      thread.join();
  }
  if (cancelled || !report(0.95f, "Filling the gaps"))
    return fail("cancelled");

  //texels inside geometry and those no triangle covers take their valid neighbours' light
  result.inside.resize(atlases);
  for (int a = 0; a < atlases; ++a){
    result.inside[a].assign(validity[a].size(), 0);
    for (size_t i = 0; i < validity[a].size(); ++i){
      result.inside[a][i] = texels[a][i].instance >= 0 && !validity[a][i] ? 1 : 0;
      if (texels[a][i].instance >= 0)
        ++result.texels;
    }
  }
  for (int a = 0; a < atlases; ++a){
    int width = result.widths[a];
    int height = result.heights[a];
    std::vector<Vec3f>& light = result.light[a];
    std::vector<uint8_t>& valid = validity[a];
    for (int pass = 0; pass < padding+2; ++pass){
      std::vector<uint8_t> next = valid;
      for (int y = 0; y < height; ++y){
        for (int x = 0; x < width; ++x){
          size_t index = (size_t)y*width+x;
          if (valid[index])
            continue;
          Vec3f sum(0, 0, 0);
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
    result.images.push_back(encodeRgbmImage(light, width, height));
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
  auto fail = [&](const std::string& why){
    if (error)
      *error = why;
    return false;
  };
  report = LevelBakeReport();
  level.updateLights();
  std::vector<SceneNode*> nodes = level.getNodes();
  //the static models, and the lights
  std::vector<Model*> models;
  std::vector<const Light*> lights;
  for (SceneNode* node : nodes){
    const Level::NodeInfo* info = level.getInfo(node);
    if (!info)
      continue;
    if (info->kind == Level::NodeKind::Light && info->light && info->light->getMobility() == Light::Static)
      lights.push_back(info->light);
    if (info->kind != Level::NodeKind::Model)
      continue;
    for (Model* model : level.getLightmapModels(node)){
      Mesh* mesh = model->getMesh();
      if (!mesh || mesh->getNumTriangles() == 0 || !staticAll(model))
        continue;
      if (mesh->isSkinned() || model->getSkin()){
        report.warnings.push_back(node->getName()+": its skinned mesh "+mesh->getName()+" isn't baked");
        continue;
      }
      models.push_back(model);
    }
  }
  if (models.empty())
    return fail("the level has no static model copies to bake");
  if (lights.empty())
    report.warnings.push_back("the level has no static lights: the lightmaps are black");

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
        report.warnings.push_back((file.empty() ? std::string("a mesh") : file)+": "+mesh->getName()+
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
        report.warnings.push_back(file+": "+why);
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
      report.warnings.push_back(file+": cannot be loaded again to be written with lightmap coordinates"+
        (loadError.empty() ? std::string() : ": "+loadError));
      continue;
    }
    bool applied = true;
    for (const auto& unwrap : unwraps)
      applied = applied && fresh->getMeshes()[unwrap.first]->applyLightmapUnwrap(unwrap.second);
    if (!applied){
      report.warnings.push_back(file+": changed since it was loaded; not given lightmap coordinates");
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
      report.warnings.push_back(file+": not written again, it would lose what the writer leaves out ("+lost+
        "); its meshes without lightmap coordinates only block light");
      continue;
    }
    if (!fresh->save(path, options, &saveError, &saveWarnings))
      return fail("cannot write "+file+": "+saveError);
    const ModelFile* own = fileOf[entry.second.front()].model;
    for (const auto& unwrap : unwraps)
      own->getMeshes()[unwrap.first]->applyLightmapUnwrap(unwrap.second);
    report.rewritten.push_back(file);
  }

  std::vector<LightBakeInstance> instances;
  for (Model* model : models){
    LightBakeInstance instance;
    instance.mesh = model->getMesh();
    instance.world = model->getWorldTrafo();
    for (size_t i = 0; i < instance.mesh->getMaterials().size(); ++i)
      instance.materials.push_back(model->getMaterial((int)i));
    instance.receives = instance.mesh->hasLightmapCoords();
    instances.push_back(instance);
  }
  LightBakeResult result;
  std::string bakeError;
  if (!bakeLightmaps(instances, lights, settings, result, progress, &bakeError))
    return fail(bakeError);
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
  level.clearLightmaps();
  if (!level.setLightmaps(report.files))
    report.warnings.push_back("a lightmap written can't be read again");
  for (size_t i = 0; i < models.size(); ++i){
    const LightBakeResult::Place& place = result.places[i];
    if (place.atlas < 0)
      continue;
    level.setLightmap(models[i], place.atlas, place.scale, place.offset);
    ++report.meshes;
  }
  report.lights = (int)lights.size();
  return true;
}
