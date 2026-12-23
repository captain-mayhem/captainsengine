#include <gtest/gtest.h>

#include <cmath>
#include <fstream>
#include <iterator>
#include <string>

#include <io/json.h>
#include <renderer/level.h>
#include <renderer/lightprobes.h>
#include <renderer/material.h>

using namespace CGE;

// Light probes and the sky light without a render device: the spherical
// harmonics, the grid between its probes and beside walls, its file, and
// the level's sky light. Baking them is tested in test_lightbaker.cpp,
// drawing with them in test_drawing.cpp.

namespace{

std::string tempFile(const std::string& name){
  return testing::TempDir()+name;
}

std::string readFile(const std::string& path){
  std::ifstream in(path, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), {});
}

void writeFile(const std::string& path, const std::string& data){
  std::ofstream(path, std::ios::binary) << data;
}

}

TEST(LightProbes, SphericalLightIsTheCosineOfALight){
  //the clamped cosine's first three bands, by hand: 1/4 + c/2 + 5/32 (3c^2-1)
  //for the cosine c between the normal and the light
  SphericalLight light;
  Vec3f from = Vec3f(1, 2, -2).normalized();
  light.addLight(from, Vec3f(1, 0.5f, 0));
  for (Vec3f n : {from, from*-1.0f, Vec3f(1, 0, 0), Vec3f(0, 1, 0), Vec3f(0, 0, 1), Vec3f(0.6f, -0.8f, 0), Vec3f(0, 0.6f, 0.8f)}){
    float c = n.dot(from);
    float expected = (std::max)(0.0f, 0.25f+c/2+5.0f/32*(3*c*c-1));
    Vec3f got = light.evaluate(n);
    EXPECT_NEAR(got.x, expected, 1e-5f) << c;
    EXPECT_NEAR(got.y, expected/2, 1e-5f) << c;
    EXPECT_EQ(got.z, 0.0f);
  }
  //even light is the same on every side, also when it is put together from directions
  SphericalLight even(Vec3f(0.2f, 0.3f, 0.4f));
  EXPECT_FLOAT_EQ(even.evaluate(from).y, 0.3f);
  SphericalLight sum;
  for (int axis = 0; axis < 3; ++axis){
    for (float side : {-1.0f, 1.0f}){
      Vec3f d(0, 0, 0);
      d[axis] = side;
      //six directions, a sixth of the sphere each: 4 pi/6 of the solid angle over pi
      sum.addLight(d, Vec3f(1, 1, 1)*(4.0f/6));
    }
  }
  EXPECT_NEAR(sum.evaluate(from).x, 1, 1e-5f);
}

TEST(LightProbes, TheLightIsBetweenTheProbesAroundAPoint){
  //a light that grows linearly with the place comes out exactly
  LightProbeGrid grid(Vec3f(1, 2, 3), Vec3f(1, 2, 0.5f), 3, 4, 2);
  ASSERT_EQ(grid.getNumProbes(), 24);
  for (int i = 0; i < 24; ++i){
    Vec3f p = grid.getPosition(i);
    grid.getProbe(i).light = SphericalLight(p);
    //the occlusion goes from 0 at x 1 to 1 at x 3
    grid.getProbe(i).occlusion[2] = (p.x-1)/2;
  }
  EXPECT_EQ(grid.getPosition(grid.getIndex(2, 3, 1)).y, 8.0f);
  auto at = [&](const Vec3f& p){ return grid.sample(p).evaluate(Vec3f(0, 1, 0)); };
  for (Vec3f p : {Vec3f(1.3f, 2.5f, 3.1f), Vec3f(2, 4, 3.5f), Vec3f(2.9f, 7.9f, 3.25f), Vec3f(3, 8, 3.5f)}){
    Vec3f got = at(p);
    for (int a = 0; a < 3; ++a)
      EXPECT_NEAR(got[a], p[a], 1e-5f);
    //the occlusion as the light
    float occlusion[LightProbeGrid::OCCLUSION_CHANNELS];
    grid.sample(p, occlusion);
    EXPECT_NEAR(occlusion[2], (p.x-1)/2, 1e-5f);
    EXPECT_EQ(occlusion[0], 1.0f);
  }
  //outside: the border's
  Vec3f out = at(Vec3f(-5, 100, 3.2f));
  EXPECT_NEAR(out.x, 1, 1e-5f);
  EXPECT_NEAR(out.y, 8, 1e-5f);
  EXPECT_NEAR(out.z, 3.2f, 1e-5f);
  //no probes: no light
  EXPECT_TRUE(LightProbeGrid().isEmpty());
  EXPECT_EQ(LightProbeGrid().sample(Vec3f(0, 0, 0)).evaluate(Vec3f(0, 1, 0)).x, 0.0f);
}

TEST(LightProbes, LightDoesNotLeakThroughAWall){
  //a bright and a dark probe with a wall between them at 0.6 of the way
  LightProbeGrid grid(Vec3f(0, 0, 0), Vec3f(1, 1, 1), 2, 1, 1);
  grid.getProbe(0).light = SphericalLight(Vec3f(1, 1, 1));
  grid.getProbe(0).reach[0] = 0.6f;
  grid.getProbe(1).reach[1] = 0.4f;
  auto at = [&](float x){ return grid.sample(Vec3f(x, 0, 0)).evaluate(Vec3f(0, 1, 0)).x; };
  EXPECT_GT(at(0.45f), 0.99f);
  EXPECT_LT(at(0.75f), 0.01f);
  //without the wall, the mean
  grid.getProbe(0).reach[0] = grid.getProbe(1).reach[1] = 2;
  EXPECT_NEAR(at(0.45f), 0.55f, 1e-5f);
  //a point that no probe sees still gets the mean of them
  grid.getProbe(0).reach[0] = grid.getProbe(1).reach[1] = 0;
  EXPECT_NEAR(at(0.45f), 0.55f, 1e-5f);
}

TEST(LightProbes, FilesKeepTheProbesAndDamagedOnesAreRefused){
  LightProbeGrid grid(Vec3f(1, -2, 3), Vec3f(0.5f, 1, 2), 2, 3, 1);
  for (int i = 0; i < 6; ++i){
    grid.getProbe(i).light.addLight(Vec3f(0, 1, 0), Vec3f(i+0.1f, 1, 0));
    grid.getProbe(i).reach[i] = 0.25f*i;
    grid.getProbe(i).occlusion[i%4] = 0.1f*i;
  }
  std::string path = tempFile("cge_test_probes.bin");
  ASSERT_TRUE(grid.save(path));
  std::string bytes = readFile(path);
  //version 2: the light, the reach and the occlusion
  EXPECT_EQ(bytes.size(), 44u+6*37*4);
  LightProbeGrid read;
  std::string error;
  ASSERT_TRUE(read.load(path, &error)) << error;
  ASSERT_EQ(read.getNumProbes(), 6);
  EXPECT_EQ(read.getCount(1), 3);
  EXPECT_EQ(read.getOrigin().y, -2.0f);
  EXPECT_EQ(read.getSpacing().z, 2.0f);
  EXPECT_EQ(read.getProbe(4).reach[4], 1.0f);
  EXPECT_FLOAT_EQ(read.getProbe(5).occlusion[1], 0.5f);
  EXPECT_EQ(read.getProbe(5).occlusion[0], 1.0f);
  std::string copy = tempFile("cge_test_probes_copy.bin");
  ASSERT_TRUE(read.save(copy));
  EXPECT_EQ(readFile(copy), bytes);

  //a file of version 1, without the occlusion: read with the occlusion 1
  std::string older = bytes.substr(0, 44);
  older[4] = 1;
  for (int p = 0; p < 6; ++p)
    older += bytes.substr(44+p*37*4, 33*4);
  std::string olderPath = tempFile("cge_test_probes_1.bin");
  writeFile(olderPath, older);
  LightProbeGrid first;
  ASSERT_TRUE(first.load(olderPath, &error)) << error;
  ASSERT_EQ(first.getNumProbes(), 6);
  EXPECT_EQ(first.getProbe(4).reach[4], 1.0f);
  EXPECT_EQ(first.getProbe(5).occlusion[1], 1.0f);

  std::string damaged = tempFile("cge_test_probes_damaged.bin");
  std::string huge = bytes;
  for (int i = 8; i < 20; ++i)
    huge[i] = (char)0xff;
  std::string newer = bytes;
  newer[4] = 3;
  for (const std::string& data : {bytes.substr(0, 20), bytes.substr(0, bytes.size()-1), bytes+"x", huge, newer, std::string("{}")}){
    writeFile(damaged, data);
    error.clear();
    EXPECT_FALSE(read.load(damaged, &error));
    EXPECT_FALSE(error.empty());
  }
  EXPECT_FALSE(read.load(tempFile("cge_no_such_probes.bin")));
  //the probes stay
  EXPECT_EQ(read.getNumProbes(), 6);
}

TEST(LightProbes, LevelsKeepTheirSkyLightAndProbes){
  Level level;
  EXPECT_FALSE(level.toJson().has("sky"));
  EXPECT_FALSE(level.toJson().has("lightProbes"));
  EXPECT_EQ(level.getScene().getSkyLight().x, 0.0f);
  level.setSkyLight(Color(1, 0.5f, 0, 1), 2);
  //linear: 0.5 is 0.21404
  EXPECT_NEAR(level.getScene().getSkyLight().x, 2, 1e-5f);
  EXPECT_NEAR(level.getScene().getSkyLight().y, 0.42808f, 1e-4f);
  std::string probes = tempFile("cge_test_level_probes.bin");
  ASSERT_TRUE(LightProbeGrid(Vec3f(0, 0, 0), Vec3f(1, 1, 1), 2, 2, 2).save(probes));
  ASSERT_TRUE(level.setLightProbes(probes));
  std::string path = tempFile("cge_test_sky_level.json"), error;
  ASSERT_TRUE(level.save(path, &error)) << error;
  Level loaded;
  ASSERT_TRUE(loaded.load(path, &error)) << error;
  EXPECT_TRUE(loaded.getWarnings().empty());
  EXPECT_EQ(loaded.getSkyStrength(), 2.0f);
  EXPECT_EQ(loaded.getSkyColor().g, 0.5f);
  ASSERT_NE(loaded.getScene().getLightProbes(), nullptr);
  EXPECT_EQ(loaded.getScene().getLightProbes()->getNumProbes(), 8);
  EXPECT_EQ(loaded.toJson().write(2), level.toJson().write(2));
  //a file that isn't there: a warning, and the name stays
  EXPECT_FALSE(loaded.setLightProbes("no/such_probes.bin"));
  EXPECT_EQ(loaded.getWarnings().size(), 1u);
  EXPECT_EQ(loaded.getScene().getLightProbes(), nullptr);
  EXPECT_EQ(loaded.toJson()["lightProbes"].getString(), "no/such_probes.bin");
  loaded.clear();
  EXPECT_EQ(loaded.getSkyStrength(), 0.0f);
  EXPECT_TRUE(loaded.getLightProbesFile().empty());
}
