#include <gtest/gtest.h>

#include <cmath>
#include <vector>

#include <renderer/camera.h>
#include <renderer/light.h>
#include <renderer/shadows.h>

using namespace CGE;

// The planning of the shadow maps without a render device: the atlas'
// tiles, the cascades, the spot and cube views and the budget. Drawing
// with them is tested in test_drawing.cpp.

namespace{

bool overlap(const Gfx::Rect& a, const Gfx::Rect& b){
  return a.x < b.x+b.width && b.x < a.x+a.width && a.y < b.y+b.height && b.y < a.y+a.height;
}

//! a point through a view's projection, in normalised device coordinates
Vec3f project(const ShadowView& view, const Vec3f& p){
  Vec4f c = view.projection*(view.view*Vec4f(p.x, p.y, p.z, 1));
  return Vec3f(c.x/c.w, c.y/c.w, c.z/c.w);
}

bool inside(const Vec3f& ndc, float margin = 1e-4f){
  return std::fabs(ndc.x) <= 1+margin && std::fabs(ndc.y) <= 1+margin && std::fabs(ndc.z) <= 1+margin;
}

//! the left edge of an orthographic projection
float orthoLeft(const Matrix& m){
  float width = 2.0f/m.at(0);
  float sum = -m.at(12)*width;
  return (sum - width)/2.0f;
}

//! the corners of the slice of a camera's view between two distances, in world space
std::vector<Vec3f> sliceCorners(const Camera& cam, float nearDist, float farDist){
  const Frustum& f = cam.getFrustum();
  float tanY = std::tan(f.getAngle()*3.14159265f/360.0f);
  float tanX = tanY*f.getRatio();
  Matrix toWorld = cam.getViewMatrix().inverse();
  std::vector<Vec3f> corners;
  for (float d : {nearDist, farDist}){
    for (int i = 0; i < 4; ++i){
      Vec4f p = toWorld*Vec4f((i & 1 ? 1 : -1)*tanX*d, (i & 2 ? 1 : -1)*tanY*d, -d, 1);
      corners.push_back(Vec3f(p.x, p.y, p.z));
    }
  }
  return corners;
}

}

TEST(ShadowAtlas, TilesStayInsideAndDontOverlap){
  ShadowAtlas atlas(1024);
  std::vector<Gfx::Rect> all, tiles;
  for (const std::vector<int>& sizes : std::vector<std::vector<int>>{{512}, {256, 256, 256}, {128, 128, 128, 128}, {256}}){
    ASSERT_TRUE(atlas.allocate(sizes, tiles));
    ASSERT_EQ(tiles.size(), sizes.size());
    for (size_t i = 0; i < tiles.size(); ++i){
      EXPECT_EQ(tiles[i].width, sizes[i]);
      EXPECT_EQ(tiles[i].height, sizes[i]);
      all.push_back(tiles[i]);
    }
  }
  for (size_t i = 0; i < all.size(); ++i){
    EXPECT_GE(all[i].x, 0);
    EXPECT_GE(all[i].y, 0);
    EXPECT_LE(all[i].x+all[i].width, 1024);
    EXPECT_LE(all[i].y+all[i].height, 1024);
    for (size_t j = i+1; j < all.size(); ++j)
      EXPECT_FALSE(overlap(all[i], all[j])) << "tiles " << i << " and " << j;
  }
}

TEST(ShadowAtlas, TakesAllTilesOrNone){
  ShadowAtlas atlas(512);
  std::vector<Gfx::Rect> tiles;
  ASSERT_TRUE(atlas.allocate({256, 256, 256}, tiles));
  //a quarter is left: 256 and 128 don't fit together, and nothing is taken
  tiles.clear();
  EXPECT_FALSE(atlas.allocate({256, 128}, tiles));
  EXPECT_TRUE(tiles.empty());
  ASSERT_TRUE(atlas.allocate({128, 128, 128, 128}, tiles));
  EXPECT_FALSE(atlas.allocate({1}, tiles));
  atlas.clear();
  EXPECT_TRUE(atlas.allocate({512}, tiles));
}

TEST(ShadowAtlas, RoundsSizesDownToPowersOfTwo){
  ShadowAtlas atlas(1000);
  EXPECT_EQ(atlas.getSize(), 512);
  std::vector<Gfx::Rect> tiles;
  ASSERT_TRUE(atlas.allocate({300}, tiles));
  EXPECT_EQ(tiles[0].width, 256);
  atlas.clear();
  ASSERT_TRUE(atlas.allocate({5000}, tiles));
  EXPECT_EQ(tiles[0].width, 512);
}

TEST(Shadows, CascadeSplitsGrowToTheFarEnd){
  std::vector<float> even = cascadeSplits(0.1f, 100, 4, 0);
  ASSERT_EQ(even.size(), 4u);
  EXPECT_NEAR(even[0], 25.075f, 1e-3);
  EXPECT_NEAR(even[1], 50.05f, 1e-3);
  EXPECT_FLOAT_EQ(even[3], 100);
  std::vector<float> logarithmic = cascadeSplits(0.1f, 100, 3, 1);
  EXPECT_NEAR(logarithmic[0], 1, 1e-4);
  EXPECT_NEAR(logarithmic[1], 10, 1e-3);
  EXPECT_FLOAT_EQ(logarithmic[2], 100);
  std::vector<float> blend = cascadeSplits(0.1f, 100, 3, 0.5f);
  EXPECT_NEAR(blend[0], 0.5f*(1+33.4f), 1e-3);
  EXPECT_LT(blend[0], blend[1]);
}

TEST(Shadows, CascadesHoldTheirSliceOfTheView){
  Camera cam;
  cam.project(60, 16.0f/9.0f, 0.1f, 200);
  cam.lookAt(Vec3f(3, 2, 7), Vec3f(-1, 0.5f, -2), Vec3f(0, 1, 0));
  Vec3f toLight = Vec3f(0.3f, 1, 0.2f).normalized();
  std::vector<float> splits = cascadeSplits(0.1f, 40, 3, 0.75f);
  float sliceNear = 0.1f;
  for (float sliceFar : splits){
    ShadowView view = fitCascade(cam.getViewMatrix(), 60, 16.0f/9.0f, sliceNear, sliceFar, toLight, 1024, 30);
    EXPECT_FALSE(view.perspective);
    for (const Vec3f& corner : sliceCorners(cam, sliceNear, sliceFar))
      EXPECT_TRUE(inside(project(view, corner))) << "slice to " << sliceFar;
    //a caster 25 units towards the light from the slice is still in the depth range
    Vec3f caster = sliceCorners(cam, sliceNear, sliceFar)[0] + toLight*25;
    EXPECT_TRUE(inside(project(view, caster)));
    EXPECT_NEAR(view.texelSize, 2.0f/view.projection.at(0)/1024, 1e-5);
    sliceNear = sliceFar;
  }
}

TEST(Shadows, CascadesStayWhenTheCameraTurnsAndMoveByWholeTexels){
  Vec3f toLight = Vec3f(-0.4f, 1, 0.3f).normalized();
  Camera cam;
  cam.project(50, 1.5f, 0.1f, 100);
  cam.lookAt(Vec3f(0, 2, 0), Vec3f(0, 1, -5), Vec3f(0, 1, 0));
  ShadowView first = fitCascade(cam.getViewMatrix(), 50, 1.5f, 0.1f, 10, toLight, 512, 20);
  //turned: the same size
  cam.lookAt(Vec3f(0, 2, 0), Vec3f(4, 0.5f, 3), Vec3f(0, 1, 0));
  ShadowView turned = fitCascade(cam.getViewMatrix(), 50, 1.5f, 0.1f, 10, toLight, 512, 20);
  EXPECT_FLOAT_EQ(turned.projection.at(0), first.projection.at(0));
  EXPECT_FLOAT_EQ(turned.texelSize, first.texelSize);
  //moved a little: the edges keep to the texel grid
  for (float dx : {0.013f, 0.37f, 1.91f}){
    cam.lookAt(Vec3f(dx, 2, 0), Vec3f(dx, 1, -5), Vec3f(0, 1, 0));
    ShadowView moved = fitCascade(cam.getViewMatrix(), 50, 1.5f, 0.1f, 10, toLight, 512, 20);
    float shift = (orthoLeft(moved.projection) - orthoLeft(first.projection))/first.texelSize;
    EXPECT_NEAR(shift, std::round(shift), 1e-2) << "moved by " << dx;
  }
}

TEST(Shadows, SpotViewsHoldTheirCone){
  Light spot(Vec3f(0, 5, 0), Vec3f(0, -1, 0), 30);
  ShadowView view = spotShadowView(spot, 10, 512, 2);
  EXPECT_TRUE(view.perspective);
  const float rad = 3.14159265f/180;
  //29 degrees from the axis, 4 units away: inside; 35 degrees: outside
  Vec3f in(4*std::sin(29*rad), 5-4*std::cos(29*rad), 0);
  Vec3f out(4*std::sin(35*rad), 5-4*std::cos(35*rad), 0);
  EXPECT_TRUE(inside(project(view, in)));
  EXPECT_FALSE(inside(project(view, out)));
  //beyond the range: behind the far plane
  EXPECT_GT(project(view, Vec3f(0, -6, 0)).z, 1);
  EXPECT_FLOAT_EQ(shadowRange(spot, 7), std::sqrt(255.0f/spot.getAttenuation()));
  spot.setRadius(12);
  EXPECT_FLOAT_EQ(shadowRange(spot, 7), 12);
  spot.setAttenuation(0);
  spot.setRadius(0);
  EXPECT_FLOAT_EQ(shadowRange(spot, 7), 7);
}

TEST(Shadows, CubeFacesHoldTheDirectionsOfTheirAxis){
  Vec3f light(1, 2, 3);
  std::vector<ShadowView> views;
  cubeShadowViews(light, 20, 256, 2, views);
  ASSERT_EQ(views.size(), 6u);
  const Vec3f dirs[] = {Vec3f(1, 0.9f, -0.95f), Vec3f(-1, 0.2f, 0.99f), Vec3f(0.5f, 1, 0.99f), Vec3f(-0.99f, -1, 0.3f),
    Vec3f(0.98f, -0.97f, 1), Vec3f(0.1f, 0.2f, -1)};
  for (int i = 0; i < 6; ++i){
    //the face the shader takes: the axis the direction is longest along
    Vec3f d = dirs[i];
    Vec3f a(std::fabs(d.x), std::fabs(d.y), std::fabs(d.z));
    int face = a.x >= a.y && a.x >= a.z ? (d.x >= 0 ? 0 : 1) : a.y >= a.z ? (d.y >= 0 ? 2 : 3) : (d.z >= 0 ? 4 : 5);
    ASSERT_EQ(face, i);
    EXPECT_TRUE(inside(project(views[face], light + d*3))) << "face " << face;
  }
}

TEST(Shadows, AtlasMatricesMapIntoTheTile){
  ShadowView view;
  view.projection = Matrix(Matrix::Ortho, -1, 1, -1, 1, 1, 3);
  view.tile.x = 256;
  view.tile.y = 512;
  view.tile.width = view.tile.height = 256;
  Matrix toAtlas = shadowAtlasMatrix(view, 1024);
  //the view's centre is the tile's, its corner the tile's corner; depth from 0 to 1
  Vec4f centre = toAtlas*Vec4f(0, 0, -2, 1);
  EXPECT_FLOAT_EQ(centre.x, 384.0f/1024);
  EXPECT_FLOAT_EQ(centre.y, 640.0f/1024);
  EXPECT_NEAR(centre.z, 0.5f, 1e-6);
  Vec4f corner = toAtlas*Vec4f(-1, -1, -1, 1);
  EXPECT_FLOAT_EQ(corner.x, 0.25f);
  EXPECT_FLOAT_EQ(corner.y, 0.5f);
  EXPECT_NEAR(corner.z, 0, 1e-6);
}

TEST(Shadows, OnlyLightsThatCastAndReachAreChosen){
  Light sun(Light::Directional, Vec3f(0, 1, 0));
  Light near(Light::Point, Vec3f(1, 0, 0));
  Light far(Light::Point, Vec3f(100, 0, 0));
  far.setRadius(10);
  Light off(Light::Point, Vec3f(0, 1, 0));
  for (Light* light : {&sun, &near, &far})
    light->setCastShadows(true);
  std::vector<Light*> lights = {&near, &far, &off, &sun};
  //the directional light first, the one beyond its radius and the one that doesn't cast not at all
  EXPECT_EQ(chooseShadowLights(lights, Vec3f(), 20, 8), (std::vector<int>{3, 0}));
  EXPECT_EQ(chooseShadowLights(lights, Vec3f(), 20, 1), (std::vector<int>{3}));
}

TEST(Shadows, TheBudgetHalvesTilesThenLeavesLightsOut){
  ShadowSettings settings;
  settings.atlasSize = 1024;
  settings.spotSize = 512;
  settings.pointSize = 512;
  settings.minSize = 256;
  settings.distance = 20;
  std::vector<Light> spots;
  for (int i = 0; i < 5; ++i)
    spots.push_back(Light(Vec3f((float)i, 3, 0), Vec3f(0, -1, 0), 30));
  Light point(Light::Point, Vec3f(0, 3, 0));
  Light wide(Vec3f(0, 3, 0), Vec3f(0, -1, 0), 80);
  //in their order (all as bright and near): the point light, then the spots
  std::vector<Light*> lights = {&point, &spots[0], &spots[1], &spots[2], &spots[3], &spots[4]};
  for (Light* light : lights)
    light->setCastShadows(true);
  Camera cam;
  cam.project(60, 1, 0.1f, 100);
  cam.lookAt(Vec3f(0, 2, 5), Vec3f(0, 0, 0), Vec3f(0, 1, 0));
  ShadowAtlas atlas(settings.atlasSize);
  ShadowData data;
  planShadows(lights, cam.getViewMatrix(), 60, 1, 0.1f, 100, settings, atlas, data);
  //the point light's six tiles don't fit at 512, but at 256 (in two
  //quarters); two spots get the other quarters, two more halve to 256, the
  //last one doesn't fit even at the smallest size
  ASSERT_EQ(data.lights.size(), 5u);
  EXPECT_EQ(data.views.size(), 10u);
  EXPECT_EQ(data.lights[0].light, &point);
  EXPECT_EQ(data.lights[0].kind, LightShadow::Cube);
  EXPECT_EQ(data.lights[0].viewCount, 6);
  EXPECT_EQ(data.views[0].tile.width, 256);
  const int sizes[] = {512, 512, 256, 256};
  for (int i = 0; i < 4; ++i){
    const LightShadow& shadow = data.lights[i+1];
    EXPECT_EQ(shadow.light, &spots[i]);
    EXPECT_EQ(shadow.kind, LightShadow::Single);
    EXPECT_EQ(data.views[shadow.firstView].tile.width, sizes[i]);
  }
  EXPECT_EQ(data.find(&spots[4]), nullptr);
  EXPECT_EQ(data.atlasSize, 1024);

  //a wide spot light and a point light get six views, a directional light its cascades
  Light sun(Light::Directional, Vec3f(0.2f, 1, 0.1f));
  sun.setCastShadows(true);
  wide.setCastShadows(true);
  settings.cascades = 3;
  settings.directionalSize = 256;
  settings.pointSize = 128;
  settings.minSize = 64;
  lights = {&wide, &sun};
  planShadows(lights, cam.getViewMatrix(), 60, 1, 0.1f, 100, settings, atlas, data);
  ASSERT_EQ(data.lights.size(), 2u);
  EXPECT_EQ(data.lights[0].light, &sun);
  EXPECT_EQ(data.lights[0].kind, LightShadow::Cascades);
  EXPECT_EQ(data.lights[0].viewCount, 3);
  EXPECT_FLOAT_EQ(data.lights[0].splits[2], 20);
  EXPECT_EQ(data.lights[1].kind, LightShadow::Cube);
  EXPECT_EQ(data.lights[1].viewCount, 6);
  EXPECT_EQ(data.views.size(), 9u);
}
