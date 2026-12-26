#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <vector>

#include <image/image.h>
#include <io/json.h>
#include <mesh/mesh.h>
#include <mesh/model.h>
#include <mesh/modelfile.h>
#include <renderer/level.h>
#include <renderer/light.h>
#include <renderer/lightmap.h>
#include <renderer/material.h>

using namespace CGE;

// Lightmaps without a render device: RGBM, the meshes' lightmap
// coordinates (glTF's TEXCOORD_1) and the level's lightmaps in its file.
// Drawing with them is tested in test_drawing.cpp.

namespace{

std::string tempFile(const std::string& name){
  return testing::TempDir()+name;
}

//! writes a 2x2 lightmap file
std::string writeLightmap(const std::string& name){
  std::vector<Vec3f> light = {Vec3f(1, 0, 0), Vec3f(0, 1, 0), Vec3f(0, 0, 1), Vec3f(1, 1, 1)};
  std::unique_ptr<Image> image = encodeRgbmImage(light, 2, 2);
  std::string path = tempFile(name);
  EXPECT_TRUE(image->savePng(path));
  return path;
}

}

TEST(Lightmaps, RgbmKeepsTheLightWithinItsError){
  //the error: half a step of the colour at the multiplier, which is at most one step above the brightest channel
  for (float bright : {0.0f, 0.001f, 0.01f, 0.1f, 0.5f, 1.0f, 2.5f, 7.9f}){
    for (const Vec3f& tint : {Vec3f(1, 1, 1), Vec3f(1, 0.5f, 0.25f), Vec3f(0.1f, 1, 0), Vec3f(0, 0, 1)}){
      Vec3f light = tint*bright;
      uint8_t rgbm[4];
      encodeRgbm(light, rgbm);
      Vec3f back = decodeRgbm(rgbm);
      float brightest = (std::max)(light.x, (std::max)(light.y, light.z));
      float tolerance = (brightest+LIGHTMAP_RANGE/255)/255*0.5f+1e-6f;
      EXPECT_NEAR(back.x, light.x, tolerance) << bright;
      EXPECT_NEAR(back.y, light.y, tolerance) << bright;
      EXPECT_NEAR(back.z, light.z, tolerance) << bright;
    }
  }
  //no light is black; more than the range is the range; less than none is none
  uint8_t rgbm[4];
  encodeRgbm(Vec3f(0, 0, 0), rgbm);
  EXPECT_EQ(decodeRgbm(rgbm).length(), 0.0f);
  encodeRgbm(Vec3f(20, 4, -1), rgbm);
  Vec3f back = decodeRgbm(rgbm);
  EXPECT_FLOAT_EQ(back.x, LIGHTMAP_RANGE);
  EXPECT_NEAR(back.y, 4.0f, 0.02f);
  EXPECT_EQ(back.z, 0.0f);
}

TEST(Lightmaps, RgbmImagesAreRowByRowFromTheTop){
  std::vector<Vec3f> light = {Vec3f(1, 0, 0), Vec3f(0, 2, 0), Vec3f(0, 0, 3)};
  std::unique_ptr<Image> image = encodeRgbmImage(light, 3, 1);
  ASSERT_EQ(image->getNumChannels(), 4u);
  ASSERT_EQ(image->getWidth(), 3u);
  for (int i = 0; i < 3; ++i){
    Vec3f back = decodeRgbm(image->getData()+4*i);
    EXPECT_NEAR((back-light[i]).length(), 0.0f, 0.02f) << i;
  }
}

TEST(Lightmaps, MeshesKeepGltfsSecondUvSet){
  std::string error;
  std::unique_ptr<ModelFile> model = ModelFile::load("gltf/quad_lightmap.gltf", &error);
  ASSERT_NE(model, nullptr) << error;
  ASSERT_EQ(model->getMeshes().size(), 1u);
  const Mesh& mesh = *model->getMeshes()[0];
  ASSERT_EQ(mesh.getNumLightmapCoords(), 4);
  //per vertex, v from the top as glTF has them: the quad's lower left corner is at (0, 1)
  EXPECT_EQ(mesh.getLightmapCoord(0).x, 0.0f);
  EXPECT_EQ(mesh.getLightmapCoord(0).y, 1.0f);
  EXPECT_EQ(mesh.getLightmapCoord(2).x, 1.0f);
  EXPECT_EQ(mesh.getLightmapCoord(2).y, 0.0f);
  //a model without them has none
  std::unique_ptr<ModelFile> plain = ModelFile::load("gltf/quad_metal.gltf", &error);
  ASSERT_NE(plain, nullptr) << error;
  EXPECT_FALSE(plain->getMeshes()[0]->hasLightmapCoords());

  //written and read back
  std::string path = tempFile("cge_lightmap_quad.gltf");
  ASSERT_TRUE(model->save(path, &error)) << error;
  std::unique_ptr<ModelFile> back = ModelFile::load(path, &error);
  ASSERT_NE(back, nullptr) << error;
  const Mesh& written = *back->getMeshes()[0];
  ASSERT_EQ(written.getNumLightmapCoords(), 4);
  //the writer may order the vertices differently: each corner keeps its coordinates
  for (int i = 0; i < 4; ++i){
    Vec3f p = written.getVertex(i);
    Vec2f uv = written.getLightmapCoord(i);
    EXPECT_EQ(uv.x, p.x/2) << i;
    EXPECT_EQ(uv.y, 1-p.y) << i;
  }
}

TEST(Lightmaps, AMeshWithoutTextureCoordinatesWritesTheLightmapsAsTheFirstSet){
  //glTF numbers the sets from 0 without gaps
  std::unique_ptr<ModelFile> model = ModelFile::create();
  std::unique_ptr<Mesh> mesh(new Mesh());
  mesh->addVertex(0, 0, 0);
  mesh->addVertex(1, 0, 0);
  mesh->addVertex(0, 1, 0);
  mesh->addLightmapCoord(0.25f, 0.75f);
  mesh->addLightmapCoord(0.5f, 0.75f);
  mesh->addLightmapCoord(0.25f, 0.5f);
  for (int k = 0; k < 3; ++k)
    mesh->addNormal(0, 0, 1);
  mesh->addTriangle(0, 1, 2, -1, -1, -1, 0, 1, 2);
  std::unique_ptr<Material> material(new Material("white"));
  int index = mesh->addMaterial(model->addMaterial(std::move(material)), false);
  mesh->addSubMesh(0, 1, index);
  model->getRoot()->addChild(new Model(model->addMesh(std::move(mesh))));
  std::string error;
  std::string path = tempFile("cge_lightmap_only.gltf");
  ASSERT_TRUE(model->save(path, &error)) << error;
  JsonValue json;
  std::string text;
  {
    FILE* f = fopen(path.c_str(), "rb");
    ASSERT_NE(f, nullptr);
    char buffer[4096];
    size_t n;
    while ((n = fread(buffer, 1, sizeof(buffer), f)) > 0)
      text.append(buffer, n);
    fclose(f);
  }
  ASSERT_TRUE(JsonValue::parse(text, json));
  const JsonValue& attributes = json["meshes"][0]["primitives"][0]["attributes"];
  EXPECT_TRUE(attributes.has("TEXCOORD_0"));
  EXPECT_TRUE(attributes.has("TEXCOORD_1"));
  std::unique_ptr<ModelFile> back = ModelFile::load(path, &error);
  ASSERT_NE(back, nullptr) << error;
  ASSERT_EQ(back->getMeshes()[0]->getNumLightmapCoords(), 3);
  EXPECT_EQ(back->getMeshes()[0]->getLightmapCoord(1).x, 0.5f);
}

TEST(Lightmaps, LevelsKeepTheirLightmapsThroughAFile){
  Level level;
  std::string error;
  SceneNode* copy = level.addModel("gltf/quad_lightmap.gltf", nullptr, &error);
  ASSERT_NE(copy, nullptr) << error;
  copy->setName("placed");
  SceneNode* other = level.addModel("gltf/quad_lightmap.gltf", nullptr, &error);
  ASSERT_NE(other, nullptr) << error;
  other->setName("other");
  SceneNode* lightNode = level.addLight(Light::Point);
  lightNode->setName("static");
  level.getInfo(lightNode)->light->setMobility(Light::Static);
  SceneNode* mixedNode = level.addLight(Light::Spot);
  mixedNode->setName("mixed");
  level.getInfo(mixedNode)->light->setMobility(Light::Mixed);
  //without lightmaps, the file has none
  EXPECT_FALSE(level.toJson().has("lightmaps"));
  EXPECT_EQ(level.toJson()["version"].getInt(), Level::FILE_VERSION);

  std::string first = writeLightmap("cge_lightmap_0.png");
  std::string second = writeLightmap("cge_lightmap_1.png");
  EXPECT_TRUE(level.setLightmaps({first, second}));
  std::vector<Model*> models = level.getLightmapModels(copy);
  ASSERT_EQ(models.size(), 1u);
  EXPECT_TRUE(level.setLightmap(models[0], 1, Vec2f(0.5f, 0.25f), Vec2f(0.5f, 0.125f)));
  EXPECT_EQ(level.getLightmapIndex(models[0]), 1);
  EXPECT_EQ(models[0]->getLightmap(), level.getLightmap(1));
  //a node that isn't a model copy's has no place
  Model loose;
  EXPECT_FALSE(level.setLightmap(&loose, 0));
  //a copy of the node is elsewhere: it has no place in the lightmap
  SceneNode* duplicate = level.duplicate(copy);
  duplicate->setName("duplicate");
  EXPECT_EQ(level.getLightmapIndex(level.getLightmapModels(duplicate)[0]), -1);

  std::string path = tempFile("cge_lightmap_level.json");
  ASSERT_TRUE(level.save(path, &error)) << error;
  Level loaded;
  ASSERT_TRUE(loaded.load(path, &error)) << error;
  EXPECT_TRUE(loaded.getWarnings().empty()) << loaded.getWarnings()[0];
  ASSERT_EQ(loaded.getLightmapFiles().size(), 2u);
  std::vector<Model*> placed = loaded.getLightmapModels(loaded.findNode("placed"));
  ASSERT_EQ(placed.size(), 1u);
  EXPECT_EQ(loaded.getLightmapIndex(placed[0]), 1);
  EXPECT_EQ(placed[0]->getLightmapScale().x, 0.5f);
  EXPECT_EQ(placed[0]->getLightmapScale().y, 0.25f);
  EXPECT_EQ(placed[0]->getLightmapOffset().x, 0.5f);
  EXPECT_EQ(placed[0]->getLightmapOffset().y, 0.125f);
  EXPECT_EQ(loaded.getLightmapIndex(loaded.getLightmapModels(loaded.findNode("other"))[0]), -1);
  EXPECT_EQ(loaded.getLightmapIndex(loaded.getLightmapModels(loaded.findNode("duplicate"))[0]), -1);
  EXPECT_EQ(loaded.getInfo(loaded.findNode("static"))->light->getMobility(), Light::Static);
  EXPECT_EQ(loaded.getInfo(loaded.findNode("mixed"))->light->getMobility(), Light::Mixed);
  //written as it was read
  EXPECT_EQ(loaded.toJson().write(2), level.toJson().write(2));

  //new lightmaps keep the places by their index; without them the models have none
  EXPECT_TRUE(loaded.setLightmaps({second, first}));
  EXPECT_EQ(loaded.getLightmapIndex(placed[0]), 1);
  EXPECT_EQ(placed[0]->getLightmap(), loaded.getLightmap(1));
  loaded.clearLightmaps();
  EXPECT_EQ(placed[0]->getLightmap(), nullptr);
  EXPECT_FALSE(loaded.toJson().has("lightmaps"));
  for (const JsonValue& node : loaded.toJson()["nodes"].getElements())
    EXPECT_FALSE(node.has("lightmap"));
}

TEST(Lightmaps, LevelsKeepThePlacesOfLightmapsTheyCannotRead){
  Level level;
  std::string error;
  SceneNode* copy = level.addModel("gltf/quad_lightmap.gltf", nullptr, &error);
  ASSERT_NE(copy, nullptr) << error;
  EXPECT_FALSE(level.setLightmaps({tempFile("cge_no_such_lightmap.png")}));
  EXPECT_EQ(level.getWarnings().size(), 1u);
  Model* model = level.getLightmapModels(copy)[0];
  EXPECT_TRUE(level.setLightmap(model, 0, Vec2f(0.5f, 0.5f)));
  //the place is saved; the model draws without a lightmap
  EXPECT_EQ(level.getLightmapIndex(model), 0);
  EXPECT_EQ(level.toJson()["nodes"][0]["lightmap"][0]["atlas"].getInt(), 0);
  EXPECT_EQ(level.getLightmap(0)->getImage(), nullptr);
}
