#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <random>
#include <vector>

#include <image/image.h>
#include <image/loader.h>
#include <io/json.h>
#include <mesh/mesh.h>
#include <mesh/model.h>
#include <mesh/modelfile.h>
#include <platform/assets.h>
#include <renderer/bvh.h>
#include <renderer/level.h>
#include <renderer/light.h>
#include <renderer/lightbaker.h>
#include <renderer/lightmap.h>
#include <renderer/lightprobes.h>
#include <renderer/material.h>
#include <renderer/objecttypes.h>

using namespace CGE;

// The lightmap baker without a render device: the rays' BVH, the lightmap
// coordinates' unwrapping, the direct light and its shadows, the atlases,
// and a level's bake with its files.

namespace{

const float kPi = 3.14159265358979f;

std::string tempFile(const std::string& name){
  return testing::TempDir()+name;
}

//! adds a quad a, b, c, d facing along normal (the corners in either order), with lightmap coordinates (0,0), (1,0), (1,1), (0,1) at them, or those given
void addQuad(Mesh& mesh, Vec3f a, Vec3f b, Vec3f c, Vec3f d, const Vec3f& normal, bool lightmap = true, const Vec2f* given = nullptr){
  int first = mesh.getNumVertices();
  Vec3f corners[4] = {a, b, c, d};
  Vec2f coords[4] = {Vec2f(0, 0), Vec2f(1, 0), Vec2f(1, 1), Vec2f(0, 1)};
  if (given){
    for (int k = 0; k < 4; ++k)
      coords[k] = given[k];
  }
  for (int k = 0; k < 4; ++k){
    mesh.addVertex(corners[k]);
    mesh.addNormal(normal.x, normal.y, normal.z);
    if (lightmap)
      mesh.addLightmapCoord(coords[k].x, coords[k].y);
  }
  bool along = (b-a).cross(c-a).dot(normal) > 0;
  int i[4] = {first, first+1, first+2, first+3};
  if (!along)
    std::swap(i[1], i[3]);
  mesh.addTriangle(i[0], i[1], i[2], -1, -1, -1, i[0], i[1], i[2]);
  mesh.addTriangle(i[0], i[2], i[3], -1, -1, -1, i[0], i[2], i[3]);
}

void finish(Mesh& mesh){
  mesh.addSubMesh(0, mesh.getNumTriangles(), 0);
}

//! a quad at height y from (x0, z0) to (x1, z1), facing up or down; its lightmap's u along x, v along z
std::unique_ptr<Mesh> flat(float x0, float z0, float x1, float z1, float y, bool up = true, bool lightmap = true){
  std::unique_ptr<Mesh> mesh(new Mesh());
  addQuad(*mesh, Vec3f(x0, y, z0), Vec3f(x1, y, z0), Vec3f(x1, y, z1), Vec3f(x0, y, z1), Vec3f(0, up ? 1.0f : -1.0f, 0), lightmap);
  finish(*mesh);
  return mesh;
}

//! a closed box facing outwards, without lightmap coordinates
std::unique_ptr<Mesh> box(Vec3f lo, Vec3f hi){
  std::unique_ptr<Mesh> mesh(new Mesh());
  for (int axis = 0; axis < 3; ++axis){
    for (int side = 0; side < 2; ++side){
      float at = side ? hi[axis] : lo[axis];
      int u = (axis+1)%3, v = (axis+2)%3;
      Vec3f p[4];
      float us[4] = {lo[u], hi[u], hi[u], lo[u]};
      float vs[4] = {lo[v], lo[v], hi[v], hi[v]};
      for (int k = 0; k < 4; ++k){
        p[k][axis] = at;
        p[k][u] = us[k];
        p[k][v] = vs[k];
      }
      Vec3f normal(0, 0, 0);
      normal[axis] = side ? 1.0f : -1.0f;
      addQuad(*mesh, p[0], p[1], p[2], p[3], normal, false);
    }
  }
  finish(*mesh);
  return mesh;
}

LightBakeInstance instance(Mesh* mesh, bool receives = true, const Matrix& world = Matrix(Matrix::Identity)){
  LightBakeInstance result;
  result.mesh = mesh;
  result.receives = receives;
  result.world = world;
  return result;
}

//! where a floor's texel (from flat(-1, -1, 1, 1, 0)) is in the world; false if the texel isn't the floor's
bool floorTexel(const LightBakeResult& result, int instance, int x, int y, Vec3f& position){
  const LightBakeResult::Place& place = result.places[instance];
  float width = (float)result.widths[place.atlas];
  float height = (float)result.heights[place.atlas];
  float u = (x+0.5f-place.offset.x*width)/(place.scale.x*width);
  float v = (y+0.5f-place.offset.y*height)/(place.scale.y*height);
  if (u <= 0 || u >= 1 || v <= 0 || v >= 1)
    return false;
  position = Vec3f(2*u-1, 0, 2*v-1);
  return true;
}

//! calls f(x, y, position, light) for each texel of the floor (instance 0)
template<typename F>
int forFloor(const LightBakeResult& result, F f){
  int atlas = result.places[0].atlas;
  int count = 0;
  for (int y = 0; y < result.heights[atlas]; ++y){
    for (int x = 0; x < result.widths[atlas]; ++x){
      Vec3f position;
      if (!floorTexel(result, 0, x, y, position))
        continue;
      f(x, y, position, result.light[atlas][(size_t)y*result.widths[atlas]+x]);
      ++count;
    }
  }
  return count;
}

//! calls f(light) for each texel whose centre is inside an instance's place
template<typename F>
int forPlace(const LightBakeResult& result, int instance, F f){
  const LightBakeResult::Place& place = result.places[instance];
  int width = result.widths[place.atlas];
  int height = result.heights[place.atlas];
  int count = 0;
  for (int y = 0; y < height; ++y){
    for (int x = 0; x < width; ++x){
      float u = (x+0.5f-place.offset.x*width)/(place.scale.x*width);
      float v = (y+0.5f-place.offset.y*height)/(place.scale.y*height);
      if (u <= 0 || u >= 1 || v <= 0 || v >= 1)
        continue;
      f(result.light[place.atlas][(size_t)y*width+x]);
      ++count;
    }
  }
  return count;
}

//! the mean light over an instance's place
Vec3f meanLight(const LightBakeResult& result, int instance){
  Vec3f sum(0, 0, 0);
  int count = forPlace(result, instance, [&](const Vec3f& light){ sum = sum+light; });
  return count > 0 ? sum/(float)count : sum;
}

//! a closed room from lo to hi: six walls facing inwards, a mesh each with lightmap coordinates (floor, ceiling, then the sides)
std::vector<std::unique_ptr<Mesh>> room(Vec3f lo, Vec3f hi){
  std::vector<std::unique_ptr<Mesh>> walls;
  for (int axis : {1, 0, 2}){
    for (int side = 0; side < 2; ++side){
      float at = side ? hi[axis] : lo[axis];
      int u = (axis+1)%3, v = (axis+2)%3;
      Vec3f p[4];
      float us[4] = {lo[u], hi[u], hi[u], lo[u]};
      float vs[4] = {lo[v], lo[v], hi[v], hi[v]};
      for (int k = 0; k < 4; ++k){
        p[k][axis] = at;
        p[k][u] = us[k];
        p[k][v] = vs[k];
      }
      Vec3f normal(0, 0, 0);
      normal[axis] = side ? -1.0f : 1.0f;
      std::unique_ptr<Mesh> wall(new Mesh());
      addQuad(*wall, p[0], p[1], p[2], p[3], normal);
      finish(*wall);
      walls.push_back(std::move(wall));
    }
  }
  return walls;
}

//! the walls as instances, with a material (nullptr: none)
std::vector<LightBakeInstance> roomInstances(const std::vector<std::unique_ptr<Mesh>>& walls, const Material* material){
  std::vector<LightBakeInstance> instances;
  for (const std::unique_ptr<Mesh>& wall : walls){
    instances.push_back(instance(wall.get()));
    if (material)
      instances.back().materials.push_back(material);
  }
  return instances;
}

//! whether two bakes' light is the same to the bit (Vec3f's == allows for an error)
bool sameLight(const LightBakeResult& a, const LightBakeResult& b){
  if (a.light.size() != b.light.size())
    return false;
  for (size_t i = 0; i < a.light.size(); ++i){
    if (a.light[i].size() != b.light[i].size())
      return false;
    for (size_t j = 0; j < a.light[i].size(); ++j){
      if (a.light[i][j].x != b.light[i][j].x || a.light[i][j].y != b.light[i][j].y || a.light[i][j].z != b.light[i][j].z)
        return false;
    }
  }
  return true;
}

float srgbToLinear(float c){
  return c <= 0.04045f ? c/12.92f : std::pow((c+0.055f)/1.055f, 2.4f);
}

//! Moeller and Trumbore, both sides: the distance or -1
float bruteHit(const Vec3f& o, const Vec3f& d, const Vec3f& a, const Vec3f& b, const Vec3f& c){
  Vec3f e1 = b-a, e2 = c-a;
  Vec3f p = d.cross(e2);
  float det = e1.dot(p);
  if (std::fabs(det) < 1e-20f)
    return -1;
  Vec3f s = o-a;
  float u = s.dot(p)/det;
  if (u < 0 || u > 1)
    return -1;
  Vec3f q = s.cross(e1);
  float v = d.dot(q)/det;
  if (v < 0 || u+v > 1)
    return -1;
  float t = e2.dot(q)/det;
  return t > 0 ? t : -1;
}

}

TEST(TriangleBvh, FindsTheHitsThatTryingEveryTriangleFinds){
  std::mt19937 random(7);
  std::uniform_real_distribution<float> place(-5, 5), size(-0.8f, 0.8f), unit(-1, 1);
  std::vector<Vec3f> corners;
  for (int i = 0; i < 400; ++i){
    Vec3f center(place(random), place(random), place(random));
    for (int k = 0; k < 3; ++k)
      corners.push_back(center+Vec3f(size(random), size(random), size(random)));
  }
  TriangleBvh bvh;
  bvh.build(corners);
  EXPECT_EQ(bvh.getNumTriangles(), 400);
  int hits = 0;
  for (int r = 0; r < 2000; ++r){
    Vec3f origin(place(random), place(random), place(random));
    Vec3f dir = Vec3f(unit(random), unit(random), unit(random)).normalized();
    float tMax = r % 2 ? 3.0f : 100.0f;
    float best = tMax;
    int bestTriangle = -1;
    for (int i = 0; i < 400; ++i){
      float t = bruteHit(origin, dir, corners[3*i], corners[3*i+1], corners[3*i+2]);
      if (t > 0 && t < best){
        best = t;
        bestTriangle = i;
      }
    }
    TriangleBvh::Hit hit;
    bool found = bvh.intersect(origin, dir, tMax, hit);
    ASSERT_EQ(found, bestTriangle >= 0) << r;
    EXPECT_EQ(bvh.occluded(origin, dir, tMax), found) << r;
    if (found){
      ++hits;
      EXPECT_EQ(hit.triangle, bestTriangle) << r;
      EXPECT_NEAR(hit.t, best, 1e-4f) << r;
    }
  }
  //the rays meet triangles often enough to say something
  EXPECT_GT(hits, 200);
}

TEST(TriangleBvh, TellsTheFrontFromTheBackAndFiltersHits){
  //counter-clockwise seen from +z: its front faces +z
  std::vector<Vec3f> corners = {Vec3f(-1, -1, 0), Vec3f(1, -1, 0), Vec3f(0, 1, 0), Vec3f(-1, -1, -1), Vec3f(1, -1, -1), Vec3f(0, 1, -1)};
  TriangleBvh bvh;
  bvh.build(corners);
  TriangleBvh::Hit hit;
  ASSERT_TRUE(bvh.intersect(Vec3f(0, 0, 1), Vec3f(0, 0, -1), 10, hit));
  EXPECT_TRUE(hit.front);
  EXPECT_EQ(hit.triangle, 0);
  EXPECT_NEAR(hit.t, 1, 1e-6f);
  ASSERT_TRUE(bvh.intersect(Vec3f(0, 0, -0.5f), Vec3f(0, 0, 1), 10, hit));
  EXPECT_FALSE(hit.front);
  //the barycentric coordinates are of the second and third corners
  ASSERT_TRUE(bvh.intersect(Vec3f(0, 0.9f, 1), Vec3f(0, 0, -1), 10, hit));
  EXPECT_NEAR(hit.u, 0.025f, 1e-5f);
  EXPECT_NEAR(hit.v, 0.95f, 1e-5f);
  //a filter that refuses the first triangle: the ray goes on to the second
  auto skipFirst = [](int triangle, float, float){ return triangle != 0; };
  ASSERT_TRUE(bvh.intersect(Vec3f(0, 0, 1), Vec3f(0, 0, -1), 10, hit, skipFirst));
  EXPECT_EQ(hit.triangle, 1);
  EXPECT_FALSE(bvh.occluded(Vec3f(0, 0, 1), Vec3f(0, 0, -1), 1.5f, skipFirst));
  EXPECT_FALSE(bvh.occluded(Vec3f(0, 0, 1), Vec3f(0, 0, -1), 0.5f));
  //nothing to hit
  TriangleBvh empty;
  empty.build({});
  EXPECT_FALSE(empty.occluded(Vec3f(0, 0, 0), Vec3f(1, 0, 0), 10));
}

TEST(LightBaker, UnwrapsMeshesIntoChartsThatDoNotOverlap){
  std::unique_ptr<Mesh> mesh = box(Vec3f(-1, -0.5f, -2), Vec3f(1, 0.5f, 2));
  Vec3f before[12][3];
  for (int t = 0; t < 12; ++t){
    for (int k = 0; k < 3; ++k)
      before[t][k] = mesh->getVertex(mesh->getTriangleIndices(t)->data[k]);
  }
  std::string error;
  ASSERT_TRUE(mesh->unwrapLightmapCoords(10, 2, &error)) << error;
  ASSERT_TRUE(mesh->hasLightmapCoords());
  EXPECT_EQ(mesh->getNumLightmapCoords(), mesh->getNumVertices());
  //the triangles are where they were
  for (int t = 0; t < 12; ++t){
    for (int k = 0; k < 3; ++k)
      EXPECT_EQ(mesh->getVertex(mesh->getTriangleIndices(t)->data[k]), before[t][k]);
  }
  //in the unit square, without overlaps: no point of the square is in two triangles
  for (int i = 0; i < mesh->getNumLightmapCoords(); ++i){
    Vec2f c = mesh->getLightmapCoord(i);
    EXPECT_GE(c.x, 0.0f);
    EXPECT_LE(c.x, 1.0f);
    EXPECT_GE(c.y, 0.0f);
    EXPECT_LE(c.y, 1.0f);
  }
  const int kGrid = 200;
  int covered = 0;
  for (int gy = 0; gy < kGrid; ++gy){
    for (int gx = 0; gx < kGrid; ++gx){
      float px = (gx+0.5f)/kGrid, py = (gy+0.5f)/kGrid;
      int inside = 0;
      for (int t = 0; t < 12; ++t){
        const Triangle* tri = mesh->getTriangleIndices(t);
        Vec2f a = mesh->getLightmapCoord(tri->data[0]);
        Vec2f b = mesh->getLightmapCoord(tri->data[1]);
        Vec2f c = mesh->getLightmapCoord(tri->data[2]);
        float area = (b.x-a.x)*(c.y-a.y)-(c.x-a.x)*(b.y-a.y);
        float w0 = ((b.x-px)*(c.y-py)-(c.x-px)*(b.y-py))/area;
        float w1 = ((c.x-px)*(a.y-py)-(a.x-px)*(c.y-py))/area;
        if (w0 > 1e-4f && w1 > 1e-4f && 1-w0-w1 > 1e-4f)
          ++inside;
      }
      EXPECT_LE(inside, 1) << gx << " " << gy;
      covered += inside;
    }
  }
  //and they fill a good part of it
  EXPECT_GT(covered, kGrid*kGrid/4);
}

TEST(LightBaker, BakesTheDirectLightOfAPointLight){
  std::unique_ptr<Mesh> floor = flat(-1, -1, 1, 1, 0);
  Light light(Light::Point, Vec3f(0.3f, 1, 0.2f));
  light.setAttenuation(0.5f);
  light.setColor(Color(1, 0.5f, 0.25f, 1));
  light.setSourceRadius(0);
  LightBakeSettings settings;
  LightBakeResult result;
  std::string error;
  ASSERT_TRUE(bakeLightmaps({instance(floor.get())}, {&light}, settings, result, LightBakeProgress(), &error)) << error;
  ASSERT_EQ(result.images.size(), 1u);
  ASSERT_EQ(result.places[0].atlas, 0);
  //2 by 2 units at 10 texels a unit: 20 texels wide, with the padding in a 32 wide atlas
  EXPECT_EQ(result.widths[0], 32);
  EXPECT_NEAR(result.places[0].scale.x*result.widths[0], 20, 1e-4f);
  Vec3f tint(srgbToLinear(1), srgbToLinear(0.5f), srgbToLinear(0.25f));
  int count = forFloor(result, [&](int x, int y, const Vec3f& p, const Vec3f& baked){
    Vec3f toLight = Vec3f(0.3f, 1, 0.2f)-p;
    float d = toLight.length();
    float expected = toLight.y/d/(1+0.5f*d*d);
    EXPECT_NEAR(baked.x, tint.x*expected, 1e-4f) << x << " " << y;
    EXPECT_NEAR(baked.y, tint.y*expected, 1e-4f) << x << " " << y;
    EXPECT_NEAR(baked.z, tint.z*expected, 1e-4f) << x << " " << y;
  });
  EXPECT_EQ(count, 400);
  //the RGBM image holds the same light
  const Image& image = *result.images[0];
  const LightBakeResult::Place& place = result.places[0];
  int x = (int)(place.offset.x*32)+10, y = (int)(place.offset.y*32)+5;
  uint8_t rgbm[4];
  for (int c = 0; c < 4; ++c)
    rgbm[c] = image.getPixelChannel(x, y, c);
  Vec3f decoded = decodeRgbm(rgbm);
  Vec3f exact = result.light[0][(size_t)y*32+x];
  EXPECT_NEAR(decoded.x, exact.x, 0.02f);
  EXPECT_NEAR(decoded.z, exact.z, 0.02f);
}

TEST(LightBaker, SpotLightsLightOnlyTheirConeAndLightsBelowASurfaceNone){
  std::unique_ptr<Mesh> floor = flat(-1, -1, 1, 1, 0);
  //straight down from 1 above: a cone of 30 degrees reaches out to tan(30) = 0.577
  Light spot(Vec3f(0, 1, 0), Vec3f(0, -1, 0), 30);
  spot.setAttenuation(0);
  Light below(Light::Point, Vec3f(0, -1, 0));
  //a point light keeps a cutoff it was given (Level::addLight's 30), but has no cone
  below.setCutoff(30);
  LightBakeResult result;
  ASSERT_TRUE(bakeLightmaps({instance(floor.get())}, {&spot, &below}, LightBakeSettings(), result));
  forFloor(result, [&](int x, int y, const Vec3f& p, const Vec3f& baked){
    float r = std::sqrt(p.x*p.x+p.z*p.z);
    if (r < 0.5f)
      EXPECT_NEAR(baked.x, 1/std::sqrt(1+r*r), 1e-4f) << x << " " << y;
    else if (r > 0.65f)
      EXPECT_EQ(baked.x, 0.0f) << x << " " << y;
  });
}

TEST(LightBaker, PointLightsHaveNoCone){
  std::unique_ptr<Mesh> floor = flat(-1, -1, 1, 1, 0);
  Light light(Light::Point, Vec3f(0, 1, 0));
  light.setAttenuation(0);
  light.setCutoff(30);
  light.setDirection(Vec3f(0, 0, -1));
  LightBakeResult result;
  ASSERT_TRUE(bakeLightmaps({instance(floor.get())}, {&light}, LightBakeSettings(), result));
  forFloor(result, [&](int x, int y, const Vec3f& p, const Vec3f& baked){
    EXPECT_NEAR(baked.x, 1/(Vec3f(0, 1, 0)-p).length(), 1e-4f) << x << " " << y;
  });
}

TEST(LightBaker, DoubleSidedSurfacesAreLitFromEitherSide){
  //floors facing down, under a sun straight above: only the double-sided one is lit
  std::unique_ptr<Mesh> floor = flat(-1, -1, 1, 1, 0, false);
  Material leaf("leaf");
  leaf.setDoubleSided(true);
  int index = floor->addMaterial(&leaf, false);
  floor->addSubMesh(0, floor->getNumTriangles(), index);
  Light sun(Light::Directional, Vec3f(0, 1, 0));
  sun.setSourceRadius(0);
  LightBakeInstance twoSided = instance(floor.get());
  twoSided.materials.assign(index+1, nullptr);
  twoSided.materials[index] = &leaf;
  LightBakeResult result;
  ASSERT_TRUE(bakeLightmaps({twoSided}, {&sun}, LightBakeSettings(), result));
  EXPECT_EQ(forFloor(result, [&](int x, int y, const Vec3f&, const Vec3f& baked){
    EXPECT_NEAR(baked.x, 1.0f, 1e-5f) << x << " " << y;
  }), 400);
  ASSERT_TRUE(bakeLightmaps({instance(floor.get())}, {&sun}, LightBakeSettings(), result));
  forFloor(result, [&](int x, int y, const Vec3f&, const Vec3f& baked){
    EXPECT_EQ(baked.x, 0.0f) << x << " " << y;
  });
}

TEST(LightBaker, BlockersCastShadows){
  std::unique_ptr<Mesh> floor = flat(-1, -1, 1, 1, 0);
  std::unique_ptr<Mesh> blocker = flat(-0.5f, -0.5f, 0.5f, 0.5f, 0.5f, false, false);
  Light sun(Light::Directional, Vec3f(0, 1, 0));
  sun.setSourceRadius(0);
  LightBakeResult result;
  ASSERT_TRUE(bakeLightmaps({instance(floor.get()), instance(blocker.get(), false)}, {&sun}, LightBakeSettings(), result));
  EXPECT_EQ(result.places[1].atlas, -1);
  int dark = 0, lit = 0;
  forFloor(result, [&](int x, int y, const Vec3f& p, const Vec3f& baked){
    float edge = (std::max)(std::fabs(p.x), std::fabs(p.z));
    if (edge < 0.45f){
      EXPECT_EQ(baked.x, 0.0f) << x << " " << y;
      ++dark;
    }
    else if (edge > 0.55f){
      EXPECT_NEAR(baked.x, 1.0f, 1e-5f) << x << " " << y;
      ++lit;
    }
  });
  EXPECT_EQ(dark, 64);
  EXPECT_GT(lit, 200);
}

TEST(LightBaker, LargerSourcesCastSofterShadowsTheSameWayEachTime){
  std::unique_ptr<Mesh> floor = flat(-1, -1, 1, 1, 0);
  //half of the floor under a blocker halfway up to the light
  std::unique_ptr<Mesh> blocker = flat(-3, -3, 0, 3, 1, false, false);
  Light light(Light::Point, Vec3f(0, 2, 0));
  light.setAttenuation(0);
  std::vector<LightBakeInstance> instances = {instance(floor.get()), instance(blocker.get(), false)};
  auto penumbra = [&](const LightBakeResult& result){
    int between = 0;
    forFloor(result, [&](int, int, const Vec3f& p, const Vec3f& baked){
      float full = 2/(Vec3f(0, 2, 0)-p).length();
      float share = baked.x/full;
      if (share > 0.02f && share < 0.98f)
        ++between;
    });
    return between;
  };
  LightBakeSettings settings;
  LightBakeResult hard;
  light.setSourceRadius(0);
  ASSERT_TRUE(bakeLightmaps(instances, {&light}, settings, hard));
  EXPECT_EQ(penumbra(hard), 0);
  //a bulb of radius 0.3 at twice the blocker's height: a penumbra about 0.6 wide, 6 texels
  light.setSourceRadius(0.3f);
  settings.shadowSamples = 64;
  settings.threads = 1;
  LightBakeResult soft;
  ASSERT_TRUE(bakeLightmaps(instances, {&light}, settings, soft));
  EXPECT_GE(penumbra(soft), 20*4);
  EXPECT_LE(penumbra(soft), 20*8);
  //the same seed: the same light, on any number of threads
  settings.threads = 4;
  LightBakeResult threaded;
  ASSERT_TRUE(bakeLightmaps(instances, {&light}, settings, threaded));
  EXPECT_TRUE(sameLight(soft, threaded));
  //another seed: other samples
  settings.seed = 2;
  LightBakeResult reseeded;
  ASSERT_TRUE(bakeLightmaps(instances, {&light}, settings, reseeded));
  EXPECT_FALSE(sameLight(soft, reseeded));
  //the sun's size too
  Light sun(Light::Directional, Vec3f(0, 1, 0));
  EXPECT_EQ(sun.getSourceRadius(), Light::kDefaultSunRadius);
  sun.setSourceRadius(10);
  LightBakeResult sunny;
  ASSERT_TRUE(bakeLightmaps(instances, {&sun}, settings, sunny));
  EXPECT_GT(penumbra(sunny), 0);
}

TEST(LightBaker, TexelsInsideOtherGeometryTakeTheirNeighboursLight){
  std::unique_ptr<Mesh> floor = flat(-1, -1, 1, 1, 0);
  //a box standing in the floor, through it
  std::unique_ptr<Mesh> pillar = box(Vec3f(-0.32f, -0.2f, -0.32f), Vec3f(0.32f, 0.5f, 0.32f));
  //lit from the side, low: without the test, the texels inside would be dark
  Light sun(Light::Directional, Vec3f(1, 0.2f, 0));
  sun.setSourceRadius(0);
  //the direct light only: the pillar's lit side would light the floor beside it too
  LightBakeSettings settings;
  settings.bounces = 0;
  LightBakeResult result;
  ASSERT_TRUE(bakeLightmaps({instance(floor.get()), instance(pillar.get(), false)}, {&sun}, settings, result));
  int atlas = result.places[0].atlas;
  int inside = 0;
  forFloor(result, [&](int x, int y, const Vec3f& p, const Vec3f&){
    bool marked = result.inside[atlas][(size_t)y*result.widths[atlas]+x] != 0;
    float edge = (std::max)(std::fabs(p.x), std::fabs(p.z));
    if (edge < 0.3f){
      EXPECT_TRUE(marked) << x << " " << y;
      ++inside;
    }
    else if (edge > 0.34f)
      EXPECT_FALSE(marked) << x << " " << y;
  });
  EXPECT_EQ(inside, 36);
  //the texels just inside the pillar's lit side (+x) take the light from beyond it
  float cosine = Vec3f(1, 0.2f, 0).normalized().y;
  int width = result.widths[atlas];
  forFloor(result, [&](int x, int y, const Vec3f& p, const Vec3f& baked){
    if (p.x > 0.2f && p.x < 0.3f && std::fabs(p.z) < 0.2f)
      EXPECT_NEAR(baked.x, cosine, 1e-4f) << x << " " << y;
  });
  (void)width;
}

TEST(LightBaker, SurfacesThatGoOnBehindAnotherTakeTheLightOfTheirSeenPart){
  //a ceiling's bar: its side (facing +x) is 5 cm high, half a texel, from 3 cm below the ceiling's tiles to 2 cm
  //above them, where the space is dark. The tiles face down and don't receive. The mesh has a second quad far below,
  //facing down and unlit, that fills its place in the lightmap: 2 by 2 units, so 10 texels a unit as in the level
  std::unique_ptr<Mesh> bar(new Mesh());
  const float bottom = -0.03f, top = 0.02f;
  Vec2f sideCoords[4] = {Vec2f(0, 0), Vec2f(1, 0), Vec2f(1, 0.024f), Vec2f(0, 0.024f)};
  addQuad(*bar, Vec3f(0, bottom, -1), Vec3f(0, bottom, 1), Vec3f(0, top, 1), Vec3f(0, top, -1), Vec3f(1, 0, 0), true, sideCoords);
  Vec2f fillCoords[4] = {Vec2f(0, 0.1f), Vec2f(1, 0.1f), Vec2f(1, 1), Vec2f(0, 1)};
  addQuad(*bar, Vec3f(-1, -5, -1), Vec3f(-1, -5, 1), Vec3f(1, -5, 1), Vec3f(1, -5, -1), Vec3f(0, -1, 0), true, fillCoords);
  finish(*bar);
  //the tiles reach a little into the bar. They are a tray, as the hospital's are: a rim at their far edge goes up, so
  //from above the tiles the side's normal sees the rim's back, as from inside geometry
  std::unique_ptr<Mesh> tiles(new Mesh());
  addQuad(*tiles, Vec3f(-0.01f, 0, -1.5f), Vec3f(1, 0, -1.5f), Vec3f(1, 0, 1.5f), Vec3f(-0.01f, 0, 1.5f), Vec3f(0, -1, 0), false);
  addQuad(*tiles, Vec3f(1, 0, -1.5f), Vec3f(1, 0, 1.5f), Vec3f(1, top, 1.5f), Vec3f(1, top, -1.5f), Vec3f(1, 0, 0), false);
  finish(*tiles);
  Light light(Light::Point, Vec3f(1, -1, 0));
  light.setAttenuation(0.5f);
  light.setSourceRadius(0);
  LightBakeSettings settings;
  settings.bounces = 0;
  LightBakeResult result;
  std::string error;
  ASSERT_TRUE(bakeLightmaps({instance(bar.get()), instance(tiles.get(), false)}, {&light}, settings, result, LightBakeProgress(), &error)) << error;
  const LightBakeResult::Place& place = result.places[0];
  int width = result.widths[place.atlas];
  float side = place.scale.x*width;
  EXPECT_NEAR(side/2, 10, 1);
  //the side's texels: the first row of its place. Without moving their points below the tiles, they were inside
  //geometry and took the unlit quad's light
  int row = (int)std::floor(place.offset.y*result.heights[place.atlas]);
  int checked = 0;
  for (int x = 0; x < width; ++x){
    float u = (x+0.5f-place.offset.x*width)/side;
    if (u < 0.05f || u > 0.95f)
      continue;
    size_t index = (size_t)row*width+x;
    EXPECT_EQ(result.inside[place.atlas][index], 0) << x;
    //the light at the side's seen part, just below the tiles
    Vec3f p(0, -0.005f, 2*u-1);
    Vec3f toLight = Vec3f(1, -1, 0)-p;
    float d = toLight.length();
    float expected = toLight.x/d/(1+0.5f*d*d);
    EXPECT_NEAR(result.light[place.atlas][index].x, expected, 0.03f*expected) << x;
    ++checked;
  }
  EXPECT_GE(checked, 16);
}

TEST(LightBaker, MasksLetLightThroughWhereTheirTextureIsClear){
  std::unique_ptr<Mesh> floor = flat(-1, -1, 1, 1, 0);
  //a blocker whose texture is clear on its half at x < 0
  std::unique_ptr<Mesh> blocker(new Mesh());
  Vec3f corners[4] = {Vec3f(-1, 0.5f, -1), Vec3f(1, 0.5f, -1), Vec3f(1, 0.5f, 1), Vec3f(-1, 0.5f, 1)};
  float us[4] = {0, 1, 1, 0}, vs[4] = {0, 0, 1, 1};
  for (int k = 0; k < 4; ++k){
    blocker->addVertex(corners[k]);
    blocker->addTexCoord(us[k], 1-vs[k]);
    blocker->addNormal(0, -1, 0);
  }
  blocker->addTriangle(0, 1, 2, 0, 1, 2, 0, 1, 2);
  blocker->addTriangle(0, 2, 3, 0, 2, 3, 0, 2, 3);
  std::unique_ptr<Image> texture(new Image(4, 4, 4));
  texture->allocateData();
  for (int y = 0; y < 4; ++y){
    for (int x = 0; x < 4; ++x){
      unsigned char* pixel = texture->getData()+(y*4+x)*4;
      pixel[0] = pixel[1] = pixel[2] = 255;
      pixel[3] = x < 2 ? 0 : 255;
    }
  }
  Material mask("mask");
  mask.setAlphaMode(Material::AlphaMode::Mask);
  mask.setDiffuseTexture(std::make_shared<MaterialTexture>(std::move(texture), "mask"));
  int index = blocker->addMaterial(&mask, false);
  blocker->addSubMesh(0, 2, index);
  LightBakeInstance masked = instance(blocker.get(), false);
  masked.materials.assign(index+1, nullptr);
  masked.materials[index] = &mask;
  Light sun(Light::Directional, Vec3f(0, 1, 0));
  sun.setSourceRadius(0);
  LightBakeResult result;
  ASSERT_TRUE(bakeLightmaps({instance(floor.get()), masked}, {&sun}, LightBakeSettings(), result));
  EXPECT_TRUE(result.warnings.empty());
  forFloor(result, [&](int x, int y, const Vec3f& p, const Vec3f& baked){
    if (p.x < -0.05f)
      EXPECT_NEAR(baked.x, 1.0f, 1e-5f) << x << " " << y;
    else if (p.x > 0.05f)
      EXPECT_EQ(baked.x, 0.0f) << x << " " << y;
  });
}

TEST(LightBaker, PacksMeshesIntoAtlasesApart){
  std::vector<std::unique_ptr<Mesh>> meshes;
  std::vector<LightBakeInstance> instances;
  std::mt19937 random(3);
  std::uniform_real_distribution<float> size(0.2f, 2.5f);
  for (int i = 0; i < 30; ++i){
    float s = size(random);
    meshes.push_back(flat(0, 0, s, s, (float)i));
    instances.push_back(instance(meshes.back().get()));
  }
  LightBakeSettings settings;
  settings.maxAtlasSize = 64;
  LightBakeResult result;
  ASSERT_TRUE(bakeLightmaps(instances, {}, settings, result));
  EXPECT_GT(result.images.size(), 1u);
  struct Box{ int atlas; float x0, y0, x1, y1; };
  std::vector<Box> boxes;
  for (size_t i = 0; i < instances.size(); ++i){
    const LightBakeResult::Place& place = result.places[i];
    ASSERT_GE(place.atlas, 0);
    float w = (float)result.widths[place.atlas], h = (float)result.heights[place.atlas];
    EXPECT_LE(w, 64.0f);
    Box b{place.atlas, place.offset.x*w, place.offset.y*h, (place.offset.x+place.scale.x)*w, (place.offset.y+place.scale.y)*h};
    EXPECT_GE(b.x0, settings.padding-1e-3f);
    EXPECT_GE(b.y0, settings.padding-1e-3f);
    EXPECT_LE(b.x1, w+1e-3f);
    EXPECT_LE(b.y1, h+1e-3f);
    boxes.push_back(b);
  }
  for (size_t i = 0; i < boxes.size(); ++i){
    for (size_t j = i+1; j < boxes.size(); ++j){
      if (boxes[i].atlas != boxes[j].atlas)
        continue;
      //at least the padding between them
      bool apart = boxes[i].x1+settings.padding <= boxes[j].x0+1e-3f || boxes[j].x1+settings.padding <= boxes[i].x0+1e-3f ||
        boxes[i].y1+settings.padding <= boxes[j].y0+1e-3f || boxes[j].y1+settings.padding <= boxes[i].y0+1e-3f;
      EXPECT_TRUE(apart) << i << " " << j;
    }
  }
  //nothing to receive light: no bake
  std::string error;
  std::unique_ptr<Mesh> plain = flat(0, 0, 1, 1, 0, true, false);
  EXPECT_FALSE(bakeLightmaps({instance(plain.get())}, {}, settings, result, LightBakeProgress(), &error));
  EXPECT_FALSE(error.empty());
  //a cancelled bake
  EXPECT_FALSE(bakeLightmaps(instances, {}, settings, result, [](float, const std::string&){ return false; }, &error));
  EXPECT_EQ(error, "cancelled");
}

TEST(LightBaker, MixedLightsBakeTheirShadowsAndBouncesButNotTheirDirectLight){
  //a floor 1 below and a ceiling 1 above, a spot light at 0.9 straight down, and a box above the floor that blocks
  //its light: its shadow on the floor reaches out to 0.2*1.9/1.1 = 0.345
  std::unique_ptr<Mesh> floor = flat(-1, -1, 1, 1, -1);
  std::unique_ptr<Mesh> ceiling = flat(-1, -1, 1, 1, 1, false);
  std::unique_ptr<Mesh> blocker = box(Vec3f(-0.2f, -0.6f, -0.2f), Vec3f(0.2f, -0.2f, 0.2f));
  std::vector<LightBakeInstance> instances = {instance(floor.get()), instance(ceiling.get()), instance(blocker.get(), false)};
  Light spot(Vec3f(0, 0.9f, 0), Vec3f(0, -1, 0), 30);
  spot.setAttenuation(0);
  spot.setSourceRadius(0);
  LightBakeSettings settings;
  settings.bounces = 1;
  settings.bounceSamples = 16;
  settings.denoise = 0;
  settings.probeSpacing = 0.25f;
  settings.probeSamples = 64;
  LightBakeResult baked, mixed;
  std::string error;
  spot.setMobility(Light::Static);
  ASSERT_TRUE(bakeLightmaps(instances, {&spot}, settings, baked, LightBakeProgress(), &error)) << error;
  EXPECT_TRUE(baked.shadowMasks.empty());
  EXPECT_TRUE(baked.shadowMaskImages.empty());
  EXPECT_EQ(baked.shadowMaskChannels, std::vector<int>{-1});
  spot.setMobility(Light::Mixed);
  ASSERT_TRUE(bakeLightmaps(instances, {&spot}, settings, mixed, LightBakeProgress(), &error)) << error;
  EXPECT_TRUE(mixed.warnings.empty());
  ASSERT_EQ(mixed.shadowMaskChannels, std::vector<int>{0});
  ASSERT_EQ(mixed.shadowMasks.size(), mixed.light.size());
  ASSERT_EQ(mixed.shadowMaskImages.size(), mixed.images.size());
  //the ceiling's light is the floor's bounced light, the same in both
  Vec3f ceilingLight = meanLight(baked, 1);
  EXPECT_GT(ceilingLight.x, 0.05f);
  EXPECT_NEAR(meanLight(mixed, 1).x, ceilingLight.x, 0.01f*ceilingLight.x);
  //the floor's lacks the direct light; the mask holds where the spot's light reaches it
  int atlas = mixed.places[0].atlas;
  int width = mixed.widths[atlas];
  const Image& image = *mixed.shadowMaskImages[atlas];
  int shadowed = 0, lit = 0;
  forFloor(mixed, [&](int x, int y, const Vec3f& p, const Vec3f& light){
    size_t texel = (size_t)y*width+x;
    Vec3f direct = baked.light[atlas][texel]-light;
    const float* mask = &mixed.shadowMasks[atlas][texel*SHADOW_MASK_CHANNELS];
    float edge = (std::max)(std::fabs(p.x), std::fabs(p.z));
    float r = std::sqrt(p.x*p.x+p.z*p.z);
    if (edge < 0.3f){
      EXPECT_NEAR(direct.x, 0.0f, 1e-4f) << x << " " << y;
      EXPECT_EQ(mask[0], 0.0f) << x << " " << y;
      EXPECT_EQ(image.getPixelChannel(x, y, 0), 0) << x << " " << y;
      ++shadowed;
    }
    else if (edge > 0.4f && r < 1.0f){
      EXPECT_NEAR(direct.x, 1.9f/std::sqrt(1.9f*1.9f+r*r), 1e-3f) << x << " " << y;
      EXPECT_EQ(mask[0], 1.0f) << x << " " << y;
      EXPECT_EQ(image.getPixelChannel(x, y, 0), 255) << x << " " << y;
      ++lit;
    }
    //the channels without a light are 1
    for (int c = 1; c < SHADOW_MASK_CHANNELS; ++c){
      EXPECT_EQ(mask[c], 1.0f) << x << " " << y;
      EXPECT_EQ(image.getPixelChannel(x, y, c), 255) << x << " " << y;
    }
  });
  EXPECT_GT(shadowed, 25);
  EXPECT_GT(lit, 100);
  //the probes: occlusion in the spot's channel, without the spot's direct light. Under the box at y -0.875 the shadow
  //reaches out to 0.2*1.775/1.5 = 0.237; at x 0.625 the light passes the box at 0.39
  ASSERT_EQ(mixed.probes.getNumProbes(), baked.probes.getNumProbes());
  ASSERT_GT(mixed.probes.getNumProbes(), 0);
  auto probeAt = [&](const LightProbeGrid& probes, const Vec3f& at) -> const LightProbeGrid::Probe&{
    int nearest = 0;
    for (int i = 0; i < probes.getNumProbes(); ++i){
      if ((probes.getPosition(i)-at).length() < (probes.getPosition(nearest)-at).length())
        nearest = i;
    }
    EXPECT_LT((probes.getPosition(nearest)-at).length(), 1e-4f);
    return probes.getProbe(nearest);
  };
  Vec3f under(0.125f, -0.875f, 0.125f), beside(0.625f, -0.875f, 0.125f);
  EXPECT_EQ(probeAt(mixed.probes, under).occlusion[0], 0.0f);
  EXPECT_EQ(probeAt(mixed.probes, beside).occlusion[0], 1.0f);
  EXPECT_EQ(probeAt(mixed.probes, beside).occlusion[1], 1.0f);
  EXPECT_EQ(probeAt(baked.probes, under).occlusion[0], 1.0f);
  //from above only the spot (the ceiling has no light of its own); from below the floor's light, bounced, in both
  EXPECT_GT(probeAt(baked.probes, beside).light.evaluate(Vec3f(0, 1, 0)).x, 0.5f);
  EXPECT_NEAR(probeAt(mixed.probes, beside).light.evaluate(Vec3f(0, 1, 0)).x, 0.0f, 0.02f);
  float bounced = probeAt(baked.probes, beside).light.evaluate(Vec3f(0, -1, 0)).x;
  EXPECT_GT(bounced, 0.1f);
  EXPECT_NEAR(probeAt(mixed.probes, beside).light.evaluate(Vec3f(0, -1, 0)).x, bounced, 0.05f*bounced);
}

TEST(LightBaker, MixedLightsThatReachEachOtherGetDifferentChannels){
  std::unique_ptr<Mesh> floor = flat(-1, -1, 1, 1, 0);
  LightBakeSettings settings;
  settings.texelsPerUnit = 2;
  settings.bounces = 0;
  settings.probeSpacing = 0;
  //five lights that reach everywhere: the fifth finds no channel free
  std::vector<std::unique_ptr<Light>> owned;
  std::vector<const Light*> lights;
  for (int i = 0; i < 5; ++i){
    owned.emplace_back(new Light(Light::Point, Vec3f(0.1f*i, 1, 0)));
    owned.back()->setAttenuation(0);
    owned.back()->setMobility(Light::Mixed);
    lights.push_back(owned.back().get());
  }
  LightBakeResult result;
  std::string error;
  ASSERT_TRUE(bakeLightmaps({instance(floor.get())}, lights, settings, result, LightBakeProgress(), &error)) << error;
  EXPECT_EQ(result.shadowMaskChannels, (std::vector<int>{0, 1, 2, 3, -1}));
  ASSERT_EQ(result.warnings.size(), 1u);
  EXPECT_NE(result.warnings[0].find("shadow masks"), std::string::npos) << result.warnings[0];
  //lights with radii that don't reach each other share a channel; a static light has none, a directional one reaches all
  Light still(Light::Point, Vec3f(0, 1, 0));
  Light left(Light::Point, Vec3f(-10, 1, 0)), right(Light::Point, Vec3f(10, 1, 0));
  Light sun(Light::Directional, Vec3f(0, 1, 0));
  for (Light* light : {&left, &right, &sun})
    light->setMobility(Light::Mixed);
  left.setRadius(5);
  right.setRadius(5);
  still.setMobility(Light::Static);
  ASSERT_TRUE(bakeLightmaps({instance(floor.get())}, {&still, &left, &right, &sun}, settings, result, LightBakeProgress(), &error)) << error;
  EXPECT_EQ(result.shadowMaskChannels, (std::vector<int>{-1, 0, 0, 1}));
  EXPECT_TRUE(result.warnings.empty());
  //nearer, they overlap
  right.setPosition(Vec4f(-4, 1, 0, 1));
  ASSERT_TRUE(bakeLightmaps({instance(floor.get())}, {&left, &right}, settings, result, LightBakeProgress(), &error)) << error;
  EXPECT_EQ(result.shadowMaskChannels, (std::vector<int>{0, 1}));
}

TEST(LightBaker, LevelsKeepTheirShadowMasksAndTheMixedLightsChannels){
  std::string file = tempFile("cge_bake_masked_floor.gltf");
  {
    std::unique_ptr<ModelFile> model = ModelFile::create();
    std::unique_ptr<Mesh> mesh = flat(-1, -1, 1, 1, 0, true, false);
    mesh->setName("floor");
    model->getRoot()->addChild(new Model(model->addMesh(std::move(mesh))));
    std::string error;
    ASSERT_TRUE(model->save(file, &error)) << error;
  }
  Level level;
  std::string error;
  SceneNode* floorNode = level.addModel(file, nullptr, &error);
  ASSERT_NE(floorNode, nullptr) << error;
  floorNode->setName("floor");
  SceneNode* sunNode = level.addLight(Light::Directional);
  sunNode->setName("sun");
  sunNode->setTrafo(Matrix(Matrix::Rotation, Vec3f(1, 0, 0), -kPi/2));
  Light* sun = level.getInfo(sunNode)->light;
  sun->setMobility(Light::Mixed);
  level.updateLights();
  LightBakeSettings settings;
  settings.bounces = 0;
  settings.probeSpacing = 0;
  LevelBakeReport report;
  std::string prefix = tempFile("cge_bake_masked");
  ASSERT_TRUE(bakeLevel(level, prefix, settings, report, LightBakeProgress(), &error)) << error;
  EXPECT_EQ(report.mixedLights, 1);
  EXPECT_EQ(report.maskedLights, 1);
  ASSERT_EQ(report.shadowMaskFiles.size(), 1u);
  EXPECT_EQ(report.shadowMaskFiles[0], prefix+"_shadowmask0.png");
  EXPECT_TRUE(std::filesystem::exists(report.shadowMaskFiles[0]));
  EXPECT_EQ(sun->getShadowMaskChannel(), 0);
  EXPECT_TRUE(sun->hasBakedShadow());
  Model* placed = level.getLightmapModels(floorNode)[0];
  EXPECT_NE(placed->getShadowMask(), nullptr);
  EXPECT_EQ(placed->getShadowMask(), level.getShadowMask(0));
  //through the level's file
  std::string path = tempFile("cge_bake_masked.json");
  ASSERT_TRUE(level.save(path, &error)) << error;
  Level loaded;
  ASSERT_TRUE(loaded.load(path, &error)) << error;
  ASSERT_EQ(loaded.getShadowMaskFiles().size(), 1u);
  EXPECT_EQ(loaded.getShadowMaskFiles()[0], std::filesystem::path(report.shadowMaskFiles[0]).generic_string());
  SceneNode* loadedSun = loaded.findNode("sun");
  ASSERT_NE(loadedSun, nullptr);
  EXPECT_EQ(loaded.getInfo(loadedSun)->light->getShadowMaskChannel(), 0);
  EXPECT_NE(loaded.getLightmapModels(loaded.findNode("floor"))[0]->getShadowMask(), nullptr);
  //baked again as a static light: the masks and the channel are gone
  Light* loadedLight = loaded.getInfo(loadedSun)->light;
  loadedLight->setMobility(Light::Static);
  ASSERT_TRUE(bakeLevel(loaded, prefix, settings, report, LightBakeProgress(), &error)) << error;
  EXPECT_EQ(report.mixedLights, 0);
  EXPECT_TRUE(report.shadowMaskFiles.empty());
  EXPECT_TRUE(loaded.getShadowMaskFiles().empty());
  EXPECT_EQ(loadedLight->getShadowMaskChannel(), -1);
  EXPECT_EQ(loaded.getLightmapModels(loaded.findNode("floor"))[0]->getShadowMask(), nullptr);
}

TEST(LightBaker, BakesALevelAndGivesItsModelFilesLightmapCoordinates){
  //a floor model without lightmap coordinates
  std::string file = tempFile("cge_bake_floor.gltf");
  {
    std::unique_ptr<ModelFile> model = ModelFile::create();
    std::unique_ptr<Mesh> mesh = flat(-1, -1, 1, 1, 0, true, false);
    mesh->setName("floor");
    model->getRoot()->addChild(new Model(model->addMesh(std::move(mesh))));
    std::string error;
    ASSERT_TRUE(model->save(file, &error)) << error;
  }
  Level level;
  std::string error;
  SceneNode* still = level.addModel(file, nullptr, &error);
  ASSERT_NE(still, nullptr) << error;
  still->setName("still");
  SceneNode* moving = level.addModel(file, nullptr, &error);
  ASSERT_NE(moving, nullptr) << error;
  moving->setName("moving");
  moving->setStatic(false);
  moving->setTrafo(Matrix(Matrix::Translation, Vec3f(5, 0, 0)));
  //a static sun straight down, and a movable light that isn't baked
  SceneNode* sunNode = level.addLight(Light::Directional);
  sunNode->setName("sun");
  sunNode->setTrafo(Matrix(Matrix::Rotation, Vec3f(1, 0, 0), -kPi/2));
  Light* sun = level.getInfo(sunNode)->light;
  sun->setMobility(Light::Static);
  sun->setSourceRadius(0);
  SceneNode* lampNode = level.addLight(Light::Point);
  lampNode->setTrafo(Matrix(Matrix::Translation, Vec3f(0, 0.5f, 0)));
  level.updateLights();
  level.setSkyLight(Color(0, 0, 1, 1), 0.25f);
  ASSERT_GT(sun->getPosition().y, 0.99f);

  LightBakeSettings settings;
  LevelBakeReport report;
  std::string prefix = tempFile("cge_bake_level");
  ASSERT_TRUE(bakeLevel(level, prefix, settings, report, LightBakeProgress(), &error)) << error;
  ASSERT_EQ(report.rewritten.size(), 1u);
  EXPECT_EQ(report.meshes, 1);
  EXPECT_EQ(report.lights, 1);
  ASSERT_EQ(report.files.size(), 1u);
  EXPECT_EQ(report.files[0], prefix+"_lightmap0.png");
  //the static copy has its place, the other none
  Model* placed = level.getLightmapModels(still)[0];
  EXPECT_EQ(level.getLightmapIndex(placed), 0);
  EXPECT_EQ(level.getLightmapIndex(level.getLightmapModels(moving)[0]), -1);
  ASSERT_TRUE(placed->getMesh()->hasLightmapCoords());
  //the file has the coordinates now
  std::unique_ptr<ModelFile> written = ModelFile::load(file, &error);
  ASSERT_NE(written, nullptr) << error;
  EXPECT_TRUE(written->getMeshes()[0]->hasLightmapCoords());
  //the lightmap file holds the sun's light: white straight down is 1
  std::unique_ptr<Image> image(ImageLoader::load(report.files[0].c_str()));
  ASSERT_NE(image, nullptr);
  int lit = 0;
  for (unsigned y = 0; y < image->getHeight(); ++y){
    for (unsigned x = 0; x < image->getWidth(); ++x){
      uint8_t rgbm[4];
      for (int c = 0; c < 4; ++c)
        rgbm[c] = image->getPixelChannel(x, y, c);
      if (std::fabs(decodeRgbm(rgbm).x-1) < 0.02f)
        ++lit;
    }
  }
  EXPECT_GT(lit, 100);

  //the light probes: the sun from above, and the level's sky light
  EXPECT_EQ(report.probesFile, prefix+"_probes.bin");
  //levels keep paths with slashes, also on Windows
  std::string probesFile = std::filesystem::path(report.probesFile).generic_string();
  EXPECT_EQ(level.getLightProbesFile(), probesFile);
  ASSERT_NE(level.getScene().getLightProbes(), nullptr);
  EXPECT_EQ(report.probes, level.getScene().getLightProbes()->getNumProbes());
  SphericalLight above = level.getScene().getLightProbes()->sample(Vec3f(0, 0.5f, 0));
  EXPECT_NEAR(above.evaluate(Vec3f(0, 1, 0)).x, 17.0f/16, 0.35f);
  EXPECT_GT(above.evaluate(Vec3f(0, 1, 0)).z, above.evaluate(Vec3f(0, 1, 0)).x+0.2f);

  //the level keeps it all through its file, and a second bake keeps the coordinates
  std::string path = tempFile("cge_bake_level.json");
  ASSERT_TRUE(level.save(path, &error)) << error;
  Level loaded;
  ASSERT_TRUE(loaded.load(path, &error)) << error;
  EXPECT_EQ(loaded.getLightmapIndex(loaded.getLightmapModels(loaded.findNode("still"))[0]), 0);
  EXPECT_FALSE(loaded.findNode("moving")->isStatic());
  EXPECT_TRUE(loaded.findNode("still")->isStatic());
  EXPECT_EQ(loaded.getLightProbesFile(), probesFile);
  EXPECT_NE(loaded.getScene().getLightProbes(), nullptr);
  EXPECT_EQ(loaded.getSkyStrength(), 0.25f);
  ASSERT_TRUE(bakeLevel(loaded, prefix, settings, report, LightBakeProgress(), &error)) << error;
  EXPECT_TRUE(report.rewritten.empty());
  //without probes, the level has none any more
  settings.probeSpacing = 0;
  ASSERT_TRUE(bakeLevel(loaded, prefix, settings, report, LightBakeProgress(), &error)) << error;
  EXPECT_TRUE(loaded.getLightProbesFile().empty());
  EXPECT_EQ(loaded.getScene().getLightProbes(), nullptr);
}

TEST(LightBaker, RewrittenModelFilesGoOnNamingTheirTextures){
  namespace fs = std::filesystem;
  //a model in a folder of its own, its texture in another one next to it; the level names the model by a relative path
  fs::path root = fs::path(tempFile("cge_bake_textures"));
  fs::remove_all(root);
  fs::create_directories(root/"Meshes");
  fs::create_directories(root/"Textures");
  Image pixels(3, 2, 2);
  pixels.allocateData();
  for (int i = 0; i < 12; ++i)
    pixels.getData()[i] = 200;
  ASSERT_TRUE(pixels.savePng((root/"Textures"/"wall.png").string()));
  std::string file = (root/"Meshes"/"wall.gltf").generic_string();
  {
    std::unique_ptr<ModelFile> model = ModelFile::create();
    std::unique_ptr<Mesh> mesh = flat(-1, -1, 1, 1, 0, true, false);
    std::unique_ptr<Material> material(new Material("wall"));
    material->setDiffuseTexture(MaterialTexture::fromFile((root/"Textures"/"wall.png").generic_string()));
    int index = mesh->addMaterial(model->addMaterial(std::move(material)), false);
    mesh->addSubMesh(0, mesh->getNumTriangles(), index);
    model->getRoot()->addChild(new Model(model->addMesh(std::move(mesh))));
    ModelFile::SaveOptions options;
    options.referenceImageFiles = true;
    std::string error;
    ASSERT_TRUE(model->save(file, options, &error)) << error;
  }
  //relative to an asset root in the test's folder (the temporary folder can be on another drive than the
  //working directory): the level loads the model below the root, and the baker rewrites the same file
  struct AssetRoot{
    std::string before = Assets::getRoot();
    ~AssetRoot(){ Assets::setRoot(before); }
  } restore;
  Assets::setRoot(root.generic_string());
  std::string relative = "Meshes/wall.gltf";
  ASSERT_NE(fs::current_path(), root);
  Level level;
  std::string error;
  ASSERT_NE(level.addModel(relative, nullptr, &error), nullptr) << error;
  SceneNode* sun = level.addLight(Light::Directional);
  level.getInfo(sun)->light->setMobility(Light::Static);
  LevelBakeReport report;
  ASSERT_TRUE(bakeLevel(level, (root/"level").generic_string(), LightBakeSettings(), report, LightBakeProgress(), &error)) << error;
  ASSERT_EQ(report.rewritten.size(), 1u);
  //the file names the texture where it is, and no copy is next to it
  std::ifstream in(file, std::ios::binary);
  std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  EXPECT_NE(text.find("../Textures/wall.png"), std::string::npos) << text;
  EXPECT_FALSE(fs::exists(root/"Meshes"/"wall.png"));
  std::unique_ptr<ModelFile> back = ModelFile::load(file, &error);
  ASSERT_NE(back, nullptr) << error;
  EXPECT_TRUE(back->getMeshes()[0]->hasLightmapCoords());
  //the writer's references are the shortest way, also from a path that takes a detour
  ModelFile::SaveOptions options;
  options.referenceImageFiles = true;
  std::string detour = (root/"Textures"/".."/"Meshes"/"again.gltf").generic_string();
  ASSERT_TRUE(back->save(detour, options, &error)) << error;
  std::ifstream again((root/"Meshes"/"again.gltf").string(), std::ios::binary);
  std::string againText((std::istreambuf_iterator<char>(again)), std::istreambuf_iterator<char>());
  EXPECT_NE(againText.find("\"../Textures/wall.png\""), std::string::npos) << againText;
}

TEST(LightBaker, LeavesModelFilesAsTheyAreIfWritingThemWouldLoseSomething){
  //a quad whose texture file is missing (the writer would leave the texture out), and a floor with lightmap coordinates
  auto read = [](const std::string& path){
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  };
  std::string pictured = tempFile("cge_bake_pictured.gltf");
  std::vector<uint8> bytes;
  ASSERT_TRUE(Assets::load("gltf/quad_picture_file.gltf", bytes));
  std::string original(bytes.begin(), bytes.end());
  {
    std::ofstream out(pictured, std::ios::binary);
    out << original;
  }
  std::vector<uint8> buffer;
  ASSERT_TRUE(Assets::load("gltf/quad_picture_file.bin", buffer));
  {
    std::ofstream out(tempFile("quad_picture_file.bin"), std::ios::binary);
    out.write((const char*)buffer.data(), (std::streamsize)buffer.size());
  }
  std::remove(tempFile("picture.png").c_str());
  std::string floorFile = tempFile("cge_bake_lit_floor.gltf");
  {
    std::unique_ptr<ModelFile> model = ModelFile::create();
    model->getRoot()->addChild(new Model(model->addMesh(flat(-1, -1, 1, 1, 0))));
    std::string error;
    ASSERT_TRUE(model->save(floorFile, &error)) << error;
  }
  Level level;
  std::string error;
  ASSERT_NE(level.addModel(pictured, nullptr, &error), nullptr) << error;
  ASSERT_NE(level.addModel(floorFile, nullptr, &error), nullptr) << error;
  SceneNode* sun = level.addLight(Light::Directional);
  level.getInfo(sun)->light->setMobility(Light::Static);
  LevelBakeReport report;
  ASSERT_TRUE(bakeLevel(level, tempFile("cge_bake_pictured_level"), LightBakeSettings(), report, LightBakeProgress(), &error)) << error;
  EXPECT_TRUE(report.rewritten.empty());
  EXPECT_EQ(report.meshes, 1);
  bool said = false;
  for (const std::string& warning : report.warnings)
    said = said || (warning.find("cge_bake_pictured.gltf: not written again") != std::string::npos && warning.find("picture.png") != std::string::npos);
  EXPECT_TRUE(said);
  EXPECT_EQ(read(pictured), original);
  //nor is the trial left behind
  EXPECT_TRUE(read(tempFile("cge_bake_pictured.cge_bake_trial.gltf")).empty());
}

TEST(LightBaker, AnimatedModelFilesGetLightmapCoordinatesAndKeepTheirAnimations){
  //a rigid part that an animation turns (as a robot's head), without lightmap coordinates
  std::string animated = tempFile("cge_bake_animated.gltf");
  std::string error;
  {
    std::unique_ptr<ModelFile> model = ModelFile::create();
    Model* head = new Model(model->addMesh(flat(-0.5f, -0.5f, 0.5f, 0.5f, 1, true, false)));
    head->setName("head");
    model->getRoot()->addChild(head);
    AnimationClip scan("scan");
    ASSERT_TRUE(scan.addRotation("head", {0, 1, 2}, {Quaternion::identity(), Quaternion(0, 0.7071068f, 0, 0.7071068f),
      Quaternion::identity()}));
    model->addAnimation(scan);
    ASSERT_TRUE(model->save(animated, &error)) << error;
  }
  std::unique_ptr<ModelFile> before = ModelFile::load(animated, &error);
  ASSERT_NE(before, nullptr) << error;
  ASSERT_FALSE(before->getAnimations().empty());
  std::string floorFile = tempFile("cge_bake_lit_floor.gltf");
  {
    std::unique_ptr<ModelFile> model = ModelFile::create();
    model->getRoot()->addChild(new Model(model->addMesh(flat(-1, -1, 1, 1, 0))));
    ASSERT_TRUE(model->save(floorFile, &error)) << error;
  }
  Level level;
  ASSERT_NE(level.addModel(animated, nullptr, &error), nullptr) << error;
  ASSERT_NE(level.addModel(floorFile, nullptr, &error), nullptr) << error;
  SceneNode* sun = level.addLight(Light::Directional);
  level.getInfo(sun)->light->setMobility(Light::Static);
  LevelBakeReport report;
  LightBakeSettings settings;
  settings.bounces = 0;
  settings.probeSpacing = 0;
  ASSERT_TRUE(bakeLevel(level, tempFile("cge_bake_animated_level"), settings, report, LightBakeProgress(), &error)) << error;
  std::string warnings;
  for (const std::string& warning : report.warnings)
    warnings += warning+"\n";
  ASSERT_EQ(report.rewritten.size(), 1u) << warnings;
  EXPECT_NE(report.rewritten[0].find("cge_bake_animated.gltf"), std::string::npos);
  std::unique_ptr<ModelFile> after = ModelFile::load(animated, &error);
  ASSERT_NE(after, nullptr) << error;
  EXPECT_TRUE(after->getWarnings().empty()) << after->getWarnings()[0];
  for (const auto& mesh : after->getMeshes())
    EXPECT_TRUE(mesh->hasLightmapCoords()) << mesh->getName();
  ASSERT_EQ(after->getAnimations().size(), before->getAnimations().size());
  for (size_t i = 0; i < after->getAnimations().size(); ++i){
    const AnimationClip& a = before->getAnimations()[i];
    const AnimationClip& b = after->getAnimations()[i];
    EXPECT_EQ(a.getName(), b.getName());
    EXPECT_FLOAT_EQ(a.getDuration(), b.getDuration());
    ASSERT_EQ(a.getChannels().size(), b.getChannels().size());
    for (size_t c = 0; c < a.getChannels().size(); ++c){
      EXPECT_EQ(a.getChannels()[c].targetName, b.getChannels()[c].targetName);
      EXPECT_EQ(a.getChannels()[c].values, b.getChannels()[c].values);
    }
  }
}

TEST(LightBaker, LevelsAndObjectTypesKeepTheStaticFlagAndTheSourceSize){
  Level level;
  SceneNode* node = level.addEmpty("door");
  EXPECT_TRUE(node->isStatic());
  node->setStatic(false);
  SceneNode* sunNode = level.addLight(Light::Directional);
  sunNode->setName("sun");
  SceneNode* bulbNode = level.addLight(Light::Point);
  bulbNode->setName("bulb");
  level.getInfo(bulbNode)->light->setSourceRadius(0.05f);
  JsonValue json = level.toJson();
  Level loaded;
  ASSERT_TRUE(loaded.fromJson(json));
  EXPECT_FALSE(loaded.findNode("door")->isStatic());
  EXPECT_EQ(loaded.getInfo(loaded.findNode("sun"))->light->getSourceRadius(), Light::kDefaultSunRadius);
  EXPECT_FLOAT_EQ(loaded.getInfo(loaded.findNode("bulb"))->light->getSourceRadius(), 0.05f);
  //defaults aren't written
  for (const JsonValue& entry : json["nodes"].getElements()){
    if (entry["name"].getString() == "sun")
      EXPECT_FALSE(entry["light"].has("sourceRadius"));
    if (entry["name"].getString() == "door")
      EXPECT_FALSE(entry["static"].getBool(true));
  }

  ObjectTypes types;
  ObjectType door;
  door.name = "door";
  door.isStatic = false;
  types.add(door);
  ObjectType crate;
  crate.name = "crate";
  types.add(crate);
  ObjectTypes back;
  ASSERT_TRUE(back.fromJson(types.toJson()));
  EXPECT_FALSE(back.find("door")->isStatic);
  EXPECT_TRUE(back.find("crate")->isStatic);
  SceneNode* placed = level.addEmpty("placed");
  EXPECT_TRUE(back.apply(level, placed, "crate"));
  EXPECT_TRUE(placed->isStatic());
  EXPECT_TRUE(back.apply(level, placed, "door"));
  EXPECT_FALSE(placed->isStatic());
}

TEST(LightBaker, BouncesInAClosedRoomAddUpAsWorkedOutByHand){
  //walls that give off the light e and reflect the share a: every texel sees walls only, all as bright as
  //it is, so after n bounces each has e (1 + a + ... + a^(n-1)), without noise
  std::vector<std::unique_ptr<Mesh>> walls = room(Vec3f(-1, -1, -1), Vec3f(1, 1, 1));
  Material glowing("glowing");
  glowing.setDiffuse(Color(0.6f, 0.7f, 0.8f, 1));
  glowing.setEmissive(Color(0.5f, 0.5f, 0.5f, 1));
  glowing.setEmissiveStrength(2);
  std::vector<LightBakeInstance> instances = roomInstances(walls, &glowing);
  LightBakeSettings settings;
  settings.texelsPerUnit = 5;
  settings.bounceSamples = 16;
  float e = 2*srgbToLinear(0.5f);
  Vec3f a(srgbToLinear(0.6f), srgbToLinear(0.7f), srgbToLinear(0.8f));
  auto check = [&](int bounces, const Vec3f& albedo, float glow){
    settings.bounces = bounces;
    LightBakeResult result;
    std::string error;
    ASSERT_TRUE(bakeLightmaps(instances, {}, settings, result, LightBakeProgress(), &error)) << error;
    Vec3f expected(0, 0, 0), power(1, 1, 1);
    for (int n = 0; n < bounces; ++n){
      expected = expected+power*glow;
      power = power*albedo;
    }
    for (int i = 0; i < 6; ++i){
      int count = forPlace(result, i, [&](const Vec3f& light){
        EXPECT_NEAR(light.x, expected.x, 1e-3f*(1+expected.x)) << bounces << " " << i;
        EXPECT_NEAR(light.y, expected.y, 1e-3f*(1+expected.y)) << bounces << " " << i;
        EXPECT_NEAR(light.z, expected.z, 1e-3f*(1+expected.z)) << bounces << " " << i;
      });
      EXPECT_EQ(count, 100);
    }
  };
  check(0, a, e);
  check(1, a, e);
  check(3, a, e);
  //the colour from the texture and the vertices' colours too, a metal's share left out (the metalness from the
  //metallic-roughness texture's blue channel, as glTF files have it), and the emissive texture
  std::unique_ptr<Image> base(new Image(3, 2, 2));
  base->allocateData();
  std::unique_ptr<Image> glowMap(new Image(1, 2, 2));
  glowMap->allocateData();
  std::unique_ptr<Image> metalMap(new Image(3, 2, 2));
  metalMap->allocateData();
  for (int k = 0; k < 4; ++k){
    base->getData()[k*3] = 255;
    base->getData()[k*3+1] = 204;
    base->getData()[k*3+2] = 102;
    glowMap->getData()[k] = 128;
    metalMap->getData()[k*3] = 0;
    metalMap->getData()[k*3+1] = 200;
    metalMap->getData()[k*3+2] = 64;
  }
  Material textured("textured");
  textured.setShading(Material::Shading::MetallicRoughness);
  textured.setMetallic(1);
  textured.setMetallicRoughnessTexture(std::make_shared<MaterialTexture>(std::move(metalMap), "metal"));
  textured.setDiffuseTexture(std::make_shared<MaterialTexture>(std::move(base), "base"));
  textured.setEmissive(Color(1, 1, 1, 1));
  textured.setEmissiveStrength(3);
  textured.setEmissiveTexture(std::make_shared<MaterialTexture>(std::move(glowMap), "glow"));
  for (std::unique_ptr<Mesh>& wall : walls){
    for (int v = 0; v < wall->getNumVertices(); ++v)
      wall->addColor(1, 0.5f, 1);
  }
  instances = roomInstances(walls, &textured);
  float dielectric = 1-64/255.0f;
  Vec3f colored(srgbToLinear(1)*dielectric, srgbToLinear(0.8f*0.5f)*dielectric, srgbToLinear(0.4f)*dielectric);
  check(2, colored, 3*srgbToLinear(128/255.0f));
}

TEST(LightBaker, BouncedLightReachesWhatTheLightsDoNot){
  //a white room with a spot light under its ceiling, pointing down: the ceiling has light only from the bounces
  std::vector<std::unique_ptr<Mesh>> walls = room(Vec3f(-1, -1, -1), Vec3f(1, 1, 1));
  std::vector<LightBakeInstance> instances = roomInstances(walls, nullptr);
  Light spot(Vec3f(0, 0.9f, 0), Vec3f(0, -1, 0), 30);
  spot.setAttenuation(0);
  spot.setSourceRadius(0);
  LightBakeSettings settings;
  settings.texelsPerUnit = 5;
  settings.bounceSamples = 32;
  std::vector<LightBakeResult> results(3);
  for (int bounces = 0; bounces < 3; ++bounces){
    settings.bounces = bounces;
    ASSERT_TRUE(bakeLightmaps(instances, {&spot}, settings, results[bounces]));
  }
  //the ceiling is instance 1, the floor 0
  EXPECT_EQ(meanLight(results[0], 1).x, 0.0f);
  EXPECT_GT(meanLight(results[1], 1).x, 0.01f);
  EXPECT_GT(meanLight(results[2], 1).x, meanLight(results[1], 1).x*1.1f);
  EXPECT_GT(meanLight(results[1], 0).x, meanLight(results[0], 0).x);
  //the same seed: the same light, on any number of threads
  settings.threads = 1;
  LightBakeResult single;
  ASSERT_TRUE(bakeLightmaps(instances, {&spot}, settings, single));
  settings.threads = 4;
  LightBakeResult threaded;
  ASSERT_TRUE(bakeLightmaps(instances, {&spot}, settings, threaded));
  EXPECT_TRUE(sameLight(single, threaded));
  EXPECT_TRUE(sameLight(single, results[2]));
  settings.seed = 2;
  LightBakeResult reseeded;
  ASSERT_TRUE(bakeLightmaps(instances, {&spot}, settings, reseeded));
  EXPECT_FALSE(sameLight(single, reseeded));
}

TEST(LightBaker, TheSkyLightsWhatSeesIt){
  std::unique_ptr<Mesh> floor = flat(-1, -1, 1, 1, 0);
  LightBakeSettings settings;
  settings.sky = Vec3f(0.2f, 0.3f, 0.4f);
  settings.bounces = 1;
  LightBakeResult result;
  ASSERT_TRUE(bakeLightmaps({instance(floor.get())}, {}, settings, result));
  EXPECT_EQ(forFloor(result, [&](int x, int y, const Vec3f&, const Vec3f& baked){
    EXPECT_NEAR(baked.x, 0.2f, 1e-6f) << x << " " << y;
    EXPECT_NEAR(baked.z, 0.4f, 1e-6f) << x << " " << y;
  }), 400);
  //light by direction: a red sky over a blue ground, on a floor facing up; added to the even one
  ProceduralSky sky;
  sky.top = sky.horizon = Color(1, 0, 0, 1);
  sky.groundBottom = sky.groundHorizon = Color(0, 0, 1, 1);
  settings.skyMap = std::make_shared<SkyMap>(sky, std::vector<SkySun>());
  ASSERT_TRUE(bakeLightmaps({instance(floor.get())}, {}, settings, result));
  forFloor(result, [&](int x, int y, const Vec3f&, const Vec3f& baked){
    EXPECT_NEAR(baked.x, 1.2f, 1e-4f) << x << " " << y;
    EXPECT_NEAR(baked.z, 0.4f, 1e-4f) << x << " " << y;
  });
  settings.skyMap.reset();
  //under a roof (that has no light of its own), less of it
  std::unique_ptr<Mesh> roof = flat(-0.5f, -0.5f, 0.5f, 0.5f, 0.3f, false, false);
  ASSERT_TRUE(bakeLightmaps({instance(floor.get()), instance(roof.get(), false)}, {}, settings, result));
  Vec3f middle, edge;
  forFloor(result, [&](int, int, const Vec3f& p, const Vec3f& baked){
    if (std::fabs(p.x) < 0.1f && std::fabs(p.z) < 0.1f)
      middle = baked;
    if (p.x > 0.9f && p.z > 0.9f)
      edge = baked;
  });
  EXPECT_LT(middle.x, 0.1f);
  EXPECT_GT(edge.x, 0.15f);
  //without bounces, none
  settings.bounces = 0;
  ASSERT_TRUE(bakeLightmaps({instance(floor.get())}, {}, settings, result));
  forFloor(result, [&](int x, int y, const Vec3f&, const Vec3f& baked){
    EXPECT_EQ(baked.x, 0.0f) << x << " " << y;
  });
  EXPECT_EQ(result.warnings.size(), 1u);
}

TEST(LightBaker, ProbesInAClosedRoomTakeTheLightTheWallsTake){
  //as in BouncesInAClosedRoomAddUpAsWorkedOutByHand: walls that give off
  //0.4 and reflect half take 0.4 (1+1/2+1/4) after 3 bounces, and so does a
  //probe, from every side. The room is 4 by 3 by 2: 24 probes 1 apart
  std::vector<std::unique_ptr<Mesh>> walls = room(Vec3f(0, 0, 0), Vec3f(4, 3, 2));
  Material material("walls");
  float grey = 0.735357f;  //0.5 linear
  material.setDiffuse(Color(grey, grey, grey, 1));
  material.setEmissive(Color(1, 1, 1, 1));
  material.setEmissiveStrength(0.4f);
  LightBakeSettings settings;
  settings.texelsPerUnit = 4;
  settings.denoise = 0;
  LightBakeResult result;
  ASSERT_TRUE(bakeLightmaps(roomInstances(walls, &material), {}, settings, result));
  ASSERT_EQ(result.probes.getNumProbes(), 24);
  EXPECT_EQ(result.probes.getCount(0), 4);
  EXPECT_EQ(result.probes.getCount(1), 3);
  EXPECT_EQ(result.probes.getCount(2), 2);
  EXPECT_NEAR(result.probes.getOrigin().x, 0.5f, 1e-5f);
  EXPECT_EQ(result.insideProbes, 0);
  for (int i = 0; i < 24; ++i){
    for (Vec3f normal : {Vec3f(0, 1, 0), Vec3f(0, -1, 0), Vec3f(0.6f, 0, 0.8f)})
      EXPECT_NEAR(result.probes.getProbe(i).light.evaluate(normal).x, 0.7f, 0.005f) << i;
  }
  //how far a corner's probe sees: to the walls half a unit away, or at most past the next probe
  const float* reach = result.probes.getProbe(0).reach;
  EXPECT_NEAR(reach[0], 2, 1e-4f);
  EXPECT_NEAR(reach[1], 0.5f, 1e-4f);
  EXPECT_NEAR(reach[3], 0.5f, 1e-4f);
  EXPECT_NEAR(reach[4], 1.5f, 1e-4f);
  //wider apart when there may be fewer; none when switched off
  settings.maxProbes = 8;
  ASSERT_TRUE(bakeLightmaps(roomInstances(walls, &material), {}, settings, result));
  EXPECT_LE(result.probes.getNumProbes(), 8);
  EXPECT_GT(result.probes.getNumProbes(), 0);
  settings.probeSpacing = 0;
  ASSERT_TRUE(bakeLightmaps(roomInstances(walls, &material), {}, settings, result));
  EXPECT_TRUE(result.probes.isEmpty());
}

TEST(LightBaker, ProbesTakeTheLightsAndKnowWhereGeometryIs){
  //a floor of 8 by 8 with a pillar of 2 by 2, 3 high, in its middle, and a
  //static lamp beside it; the lamp's direct light alone
  std::unique_ptr<Mesh> floor = flat(-4, -4, 4, 4, 0);
  std::unique_ptr<Mesh> pillar = box(Vec3f(-1, 0, -1), Vec3f(1, 3, 1));
  Light lamp(Light::Point, Vec3f(3, 1.5f, 0.5f));
  LightBakeSettings settings;
  settings.texelsPerUnit = 2;
  settings.bounces = 0;
  LightBakeResult result;
  ASSERT_TRUE(bakeLightmaps({instance(floor.get()), instance(pillar.get(), false)}, {&lamp}, settings, result));
  const LightProbeGrid& probes = result.probes;
  ASSERT_EQ(probes.getNumProbes(), 8*3*8);
  //the probes in the pillar: 2 by 3 by 2
  EXPECT_EQ(result.insideProbes, 12);
  //between the lamp and the pillar, at (1.5, 1.5, 0.5): the falloff's share, from +x
  int beside = probes.getIndex(5, 1, 4);
  EXPECT_NEAR(probes.getPosition(beside).x, 1.5f, 1e-5f);
  EXPECT_NEAR(probes.getPosition(beside).z, 0.5f, 1e-5f);
  float att = lamp.falloff(1.5f);
  EXPECT_NEAR(probes.getProbe(beside).light.evaluate(Vec3f(1, 0, 0)).x, att*17/16, 1e-4f);
  EXPECT_NEAR(probes.getProbe(beside).light.evaluate(Vec3f(-1, 0, 0)).x, att/16, 1e-4f);
  //behind the pillar nothing, also next to it, where the pillar's own probes are between
  EXPECT_EQ(probes.getProbe(probes.getIndex(2, 1, 4)).light.evaluate(Vec3f(1, 0, 0)).x, 0.0f);
  EXPECT_LT(probes.sample(Vec3f(-1.1f, 1.5f, 0.5f)).evaluate(Vec3f(1, 0, 0)).x, 0.01f);
}

TEST(LightBaker, ProbesOverAFloorTakeTheSkyTheSameWayEachTime){
  std::unique_ptr<Mesh> floor = flat(-4, -4, 4, 4, 0);
  LightBakeSettings settings;
  settings.texelsPerUnit = 2;
  settings.bounces = 1;
  settings.sky = Vec3f(0.2f, 0.3f, 0.4f);
  settings.threads = 1;
  LightBakeResult result;
  ASSERT_TRUE(bakeLightmaps({instance(floor.get())}, {}, settings, result));
  //a layer above the floor, and one below, which is behind its back
  ASSERT_EQ(result.probes.getCount(1), 2);
  EXPECT_EQ(result.insideProbes, 64);
  //all of the sky from above, and little from below (the floor is black before the first bounce)
  SphericalLight above = result.probes.sample(Vec3f(0, 1, 0));
  EXPECT_NEAR(above.evaluate(Vec3f(0, 1, 0)).y, 0.3f, 0.02f);
  EXPECT_LT(above.evaluate(Vec3f(0, -1, 0)).y, 0.06f);
  settings.threads = 4;
  LightBakeResult again;
  ASSERT_TRUE(bakeLightmaps({instance(floor.get())}, {}, settings, again));
  std::string one = tempFile("cge_probes_1.bin"), four = tempFile("cge_probes_4.bin");
  ASSERT_TRUE(result.probes.save(one));
  ASSERT_TRUE(again.probes.save(four));
  std::ifstream a(one, std::ios::binary), b(four, std::ios::binary);
  EXPECT_EQ(std::string(std::istreambuf_iterator<char>(a), {}), std::string(std::istreambuf_iterator<char>(b), {}));
}

TEST(LightBaker, SurfacesWithoutAPlaceInTheLightmapsReflectTheirDirectLight){
  //a spot light between a floor and a ceiling, pointing up: it lights the ceiling only, and the floor gets the ceiling's light
  std::unique_ptr<Mesh> floor = flat(-1, -1, 1, 1, 0);
  std::unique_ptr<Mesh> ceiling = flat(-1, -1, 1, 1, 1, false);
  Light spot(Vec3f(0, 0.5f, 0), Vec3f(0, 1, 0), 70);
  spot.setAttenuation(0);
  spot.setSourceRadius(0);
  LightBakeSettings settings;
  settings.bounces = 0;
  LightBakeResult result;
  ASSERT_TRUE(bakeLightmaps({instance(floor.get()), instance(ceiling.get(), false)}, {&spot}, settings, result));
  EXPECT_EQ(meanLight(result, 0).x, 0.0f);
  //the ceiling's light worked out where the rays hit it, or read from its lightmap: about the same
  settings.bounces = 1;
  ASSERT_TRUE(bakeLightmaps({instance(floor.get()), instance(ceiling.get(), false)}, {&spot}, settings, result));
  float unplaced = meanLight(result, 0).x;
  ASSERT_TRUE(bakeLightmaps({instance(floor.get()), instance(ceiling.get())}, {&spot}, settings, result));
  float placed = meanLight(result, 0).x;
  EXPECT_GT(unplaced, 0.1f);
  EXPECT_NEAR(unplaced, placed, placed*0.05f);
}

TEST(LightBaker, TheFilterSmoothsTheBouncesNoise){
  std::unique_ptr<Mesh> floor = flat(-1, -1, 1, 1, 0);
  std::unique_ptr<Mesh> ceiling = flat(-1, -1, 1, 1, 1, false, false);
  Light spot(Vec3f(0, 0.5f, 0), Vec3f(0, 1, 0), 70);
  spot.setAttenuation(0);
  spot.setSourceRadius(0);
  std::vector<LightBakeInstance> instances = {instance(floor.get()), instance(ceiling.get(), false)};
  LightBakeSettings settings;
  settings.bounces = 1;
  settings.bounceSamples = 4;
  //the mean change from a texel to the next, and the mean light
  auto roughness = [&](const LightBakeResult& result, float& mean){
    float change = 0, sum = 0;
    int count = 0;
    std::map<std::pair<int, int>, float> at;
    forFloor(result, [&](int x, int y, const Vec3f&, const Vec3f& baked){
      at[{x, y}] = baked.x;
      sum += baked.x;
    });
    for (const auto& entry : at){
      auto right = at.find({entry.first.first+1, entry.first.second});
      if (right != at.end()){
        change += std::fabs(right->second-entry.second);
        ++count;
      }
    }
    mean = sum/at.size();
    return change/count;
  };
  settings.denoise = 0;
  LightBakeResult noisy;
  ASSERT_TRUE(bakeLightmaps(instances, {&spot}, settings, noisy));
  settings.denoise = 3;
  LightBakeResult smooth;
  ASSERT_TRUE(bakeLightmaps(instances, {&spot}, settings, smooth));
  float noisyMean, smoothMean;
  float noisyChange = roughness(noisy, noisyMean);
  float smoothChange = roughness(smooth, smoothMean);
  EXPECT_LT(smoothChange, noisyChange*0.3f);
  //a little darker: the filter trusts bright outliers less (1 to 3 % with 4 rays)
  EXPECT_NEAR(smoothMean, noisyMean, noisyMean*0.05f);
}
