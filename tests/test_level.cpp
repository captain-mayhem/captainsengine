// Level: levels of model copies, lights and plain nodes, kept as JSON (the editor's files)

#include <cstdio>
#include <fstream>
#include <string>

#include <gtest/gtest.h>

#include <io/json.h>
#include <math/ray.h>
#include <mesh/animation.h>
#include <mesh/model.h>
#include <mesh/modelfile.h>
#include <renderer/camera.h>
#include <renderer/level.h>
#include <renderer/objecttypes.h>
#include <renderer/material.h>
#include <renderer/scenenode.h>

#include "testenv.h"

using namespace CGE;

namespace{

//! the Model nodes at and below a node
void collectModels(SceneNode* node, std::vector<Model*>& models){
  if (node->getType() == SceneNode::MESH)
    models.push_back((Model*)node);
  for (SceneNode* child : node->getChildren())
    collectModels(child, models);
}

void expectNear(const Vec3f& a, const Vec3f& b){
  EXPECT_NEAR(a.x, b.x, 1e-4f);
  EXPECT_NEAR(a.y, b.y, 1e-4f);
  EXPECT_NEAR(a.z, b.z, 1e-4f);
}

std::string tempFile(const std::string& name){
  return testing::TempDir()+name;
}

}

TEST(Level, KeepsItsNodesThroughAFile){
  Level level;
  SceneNode* group = level.addEmpty("Room");
  group->setTrafo(Matrix(Matrix::Translation, Vec3f(10, 0, 0)));
  std::string error;
  SceneNode* model = level.addModel("gltf/parts.gltf", group, &error);
  ASSERT_TRUE(model) << error;
  EXPECT_EQ(model->getName(), "parts");
  NodePose pose;
  pose.translation = Vec3f(1, 2, 3);
  pose.rotation = Quaternion::fromAxisAngle(0, 1, 0, 0.5f);
  pose.scale = Vec3f(2, 2, 2);
  model->setTrafo(pose.toMatrix());
  level.setProperty(model, "kind", "door");
  level.setProperty(model, "locked", "yes");
  level.getInfo(model)->script = "function onUse(node)\n  open(node)\nend\n";
  level.setScript("print(\"level loaded\")");
  SceneNode* lamp = level.addLight(Light::Point);
  level.getInfo(lamp)->light->setColor(Color(1, 0.5f, 0, 1));
  level.getInfo(lamp)->light->setRadius(7.5f);
  //the lamp casts shadows, the model doesn't
  level.getInfo(lamp)->light->setCastShadows(true);
  level.getInfo(lamp)->light->setShadowBias(2);
  level.getInfo(lamp)->light->setShadowNormalOffset(0.5f);
  model->setCastShadows(false);
  lamp->setTrafo(Matrix(Matrix::Translation, Vec3f(0, 4, 0)));
  SceneNode* sun = level.addLight(Light::Directional);
  //turned to shine straight down
  sun->setTrafo(Matrix(Quaternion::fromAxisAngle(1, 0, 0, -1.5707963f)));
  level.updateLights();
  ASSERT_EQ(level.getScene().getLights().size(), 2u);
  //a light at its node; a directional one towards the light, shining along -z
  Vec4f lampPos = level.getInfo(lamp)->light->getPosition();
  expectNear(Vec3f(lampPos.x, lampPos.y, lampPos.z), Vec3f(0, 4, 0));
  EXPECT_EQ(lampPos.w, 1);
  Vec4f sunPos = level.getInfo(sun)->light->getPosition();
  expectNear(Vec3f(sunPos.x, sunPos.y, sunPos.z), Vec3f(0, 1, 0));
  EXPECT_EQ(sunPos.w, 0);

  std::string file = tempFile("level_nodes.json");
  ASSERT_TRUE(level.save(file, &error)) << error;
  std::string written = level.toJson().write(2);

  Level loaded;
  //an asset path: the file is outside the assets, so it's read as an absolute path
  ASSERT_TRUE(loaded.load(file, &error)) << error;
  EXPECT_TRUE(loaded.getWarnings().empty());
  EXPECT_EQ(loaded.toJson().write(2), written);
  std::vector<SceneNode*> top = loaded.getChildren(nullptr);
  ASSERT_EQ(top.size(), 3u);
  EXPECT_EQ(top[0]->getName(), "Room");
  EXPECT_EQ(loaded.getInfo(top[0])->kind, Level::NodeKind::Empty);
  std::vector<SceneNode*> inRoom = loaded.getChildren(top[0]);
  ASSERT_EQ(inRoom.size(), 1u);
  SceneNode* copy = inRoom[0];
  EXPECT_EQ(loaded.getInfo(copy)->kind, Level::NodeKind::Model);
  EXPECT_EQ(loaded.getInfo(copy)->model, "gltf/parts.gltf");
  //the model's own nodes came along, and aren't level nodes
  EXPECT_TRUE(copy->findNode("socket_left"));
  EXPECT_FALSE(loaded.isLevelNode(copy->findNode("socket_left")));
  EXPECT_EQ(loaded.getChildren(copy).size(), 0u);
  NodePose back = NodePose::fromMatrix(copy->getTrafo());
  expectNear(back.translation, pose.translation);
  expectNear(back.scale, pose.scale);
  EXPECT_NEAR(back.rotation.dot(pose.rotation), 1, 1e-5f);
  EXPECT_EQ(loaded.getProperty(copy, "kind"), "door");
  EXPECT_EQ(loaded.getProperty(copy, "missing", "-"), "-");
  EXPECT_EQ(loaded.getInfo(copy)->properties[1].first, "locked");
  EXPECT_EQ(loaded.findNode("parts"), copy);
  EXPECT_EQ(loaded.getInfo(copy)->script, "function onUse(node)\n  open(node)\nend\n");
  EXPECT_EQ(loaded.getScript(), "print(\"level loaded\")");
  const Light* light = loaded.getInfo(top[1])->light;
  ASSERT_TRUE(light);
  EXPECT_EQ(light->getType(), Light::Point);
  EXPECT_FLOAT_EQ(light->getColor().g, 0.5f);
  EXPECT_FLOAT_EQ(light->getRadius(), 7.5f);
  EXPECT_TRUE(light->getCastShadows());
  EXPECT_FLOAT_EQ(light->getShadowBias(), 2);
  EXPECT_FLOAT_EQ(light->getShadowNormalOffset(), 0.5f);
  EXPECT_FALSE(loaded.getInfo(top[2])->light->getCastShadows());
  EXPECT_FLOAT_EQ(loaded.getInfo(top[2])->light->getShadowBias(), Light::kDefaultShadowBias);
  EXPECT_FALSE(copy->getCastShadows());
  EXPECT_TRUE(top[0]->getCastShadows());
  EXPECT_FLOAT_EQ(loaded.getInfo(top[2])->light->getRadius(), 0);
  EXPECT_EQ(loaded.getInfo(top[2])->light->getType(), Light::Directional);
  Vec4f loadedSun = loaded.getInfo(top[2])->light->getPosition();
  expectNear(Vec3f(loadedSun.x, loadedSun.y, loadedSun.z), Vec3f(0, 1, 0));
  std::remove(file.c_str());
}

TEST(Level, KeepsItsEnvironmentThroughAFile){
  Level level;
  EXPECT_FALSE(level.getEnvironment().enabled);
  EXPECT_FALSE(level.toJson().has("environment"));
  Environment env;
  env.enabled = true;
  env.background = Environment::Background::Sky;
  env.backgroundEnergy = 1.5f;
  env.sky.top = Color(0.1f, 0.2f, 0.3f, 1);
  env.sky.groundHorizon = Color(0.4f, 0.5f, 0.6f, 1);
  env.sky.curve = 0.25f;
  env.sky.sunAngle = 12;
  env.skyShare = 0.75f;
  env.toneMapping = Environment::ToneMapping::Aces;
  env.exposure = 1.25f;
  env.white = 6;
  env.fog = true;
  env.fogColor = Color(0.7f, 0.8f, 0.9f, 1);
  env.fogDensity = 0.02f;
  env.fogSkyAffect = 0.5f;
  ASSERT_TRUE(level.setEnvironment(env));
  JsonValue json = level.toJson();
  EXPECT_EQ("sky", json["environment"]["background"].getString());
  Level loaded;
  std::string error;
  ASSERT_TRUE(loaded.fromJson(json, &error)) << error;
  EXPECT_TRUE(loaded.getEnvironment() == env);
  EXPECT_TRUE(loaded.getScene().getEnvironment() == env);
  EXPECT_EQ(json.write(2), loaded.toJson().write(2));
  //a panorama that isn't there is told and kept
  env.background = Environment::Background::Panorama;
  env.panorama = "gone/sky.png";
  EXPECT_FALSE(level.setEnvironment(env));
  ASSERT_TRUE(loaded.fromJson(level.toJson(), &error)) << error;
  EXPECT_EQ(loaded.getWarnings().size(), 1u);
  EXPECT_EQ("gone/sky.png", loaded.getEnvironment().panorama);
  loaded.clear();
  EXPECT_FALSE(loaded.getEnvironment().enabled);
  //what is missing or unknown gets its default
  ASSERT_TRUE(JsonValue::parse("{\"background\": \"nebula\", \"fog\": {\"density\": 0.5}}", json));
  Environment few = Environment::fromJson(json);
  EXPECT_TRUE(few.enabled);
  EXPECT_EQ(Environment::Background::Clear, few.background);
  EXPECT_TRUE(few.fog);
  EXPECT_FLOAT_EQ(0.5f, few.fogDensity);
  EXPECT_EQ(Environment::ToneMapping::Linear, few.toneMapping);
}

TEST(Level, MovesDuplicatesAndRemovesNodes){
  Level level;
  SceneNode* a = level.addEmpty("a");
  SceneNode* b = level.addEmpty("b");
  a->setTrafo(Matrix(Matrix::Translation, Vec3f(5, 0, 0)));
  b->setTrafo(Matrix(Matrix::Translation, Vec3f(0, 1, 0)));
  //it stays where it is in the world
  ASSERT_TRUE(level.setParent(b, a));
  expectNear(b->getWorldTrafo().getTranslation(), Vec3f(0, 1, 0));
  expectNear(b->getTrafo().getTranslation(), Vec3f(-5, 1, 0));
  //not below itself
  EXPECT_FALSE(level.setParent(a, b));
  SceneNode* lamp = level.addLight(Light::Spot, b);
  ASSERT_EQ(level.getScene().getLights().size(), 1u);
  //a copy with its level nodes and its own light, right after it
  SceneNode* c = level.addEmpty("c");
  SceneNode* copy = level.duplicate(a);
  ASSERT_TRUE(copy);
  std::vector<SceneNode*> top = level.getChildren(nullptr);
  ASSERT_EQ(top.size(), 3u);
  EXPECT_EQ(top[1], copy);
  EXPECT_EQ(top[2], c);
  ASSERT_EQ(level.getChildren(copy).size(), 1u);
  SceneNode* copiedB = level.getChildren(copy)[0];
  ASSERT_EQ(level.getChildren(copiedB).size(), 1u);
  SceneNode* copiedLamp = level.getChildren(copiedB)[0];
  EXPECT_NE(level.getInfo(copiedLamp)->light, level.getInfo(lamp)->light);
  EXPECT_EQ(level.getScene().getLights().size(), 2u);
  EXPECT_TRUE(level.moveBefore(c, a));
  EXPECT_EQ(level.getChildren(nullptr)[0], c);
  //removing takes the light along
  level.remove(copy);
  EXPECT_EQ(level.getChildren(nullptr).size(), 2u);
  EXPECT_EQ(level.getScene().getLights().size(), 1u);
  EXPECT_FALSE(level.isLevelNode(copiedLamp));
  level.clear();
  EXPECT_TRUE(level.getChildren(nullptr).empty());
  EXPECT_TRUE(level.getScene().getLights().empty());
  EXPECT_TRUE(level.getScene().getNodes().empty());
}

TEST(Level, MaterialsOfTheLevelAndOfTheModels){
  Level level;
  std::string error;
  SceneNode* first = level.addModel("gltf/parts.gltf", nullptr, &error);
  ASSERT_TRUE(first) << error;
  SceneNode* second = level.addModel("gltf/parts.gltf");
  ModelFile* file = level.getModelFile(first);
  ASSERT_TRUE(file);
  std::vector<Material*> slots = Level::getMaterialSlots(*file);
  //the two meshes without a material share glTF's default one
  ASSERT_EQ(slots.size(), 3u);
  EXPECT_EQ(slots[0]->getName(), "picture");
  EXPECT_EQ(slots[1]->getName(), "metal");
  EXPECT_EQ(slots[2]->getName(), "default");
  EXPECT_EQ(file->getMaterials().size(), 3u);
  //the model's texture has a name
  ASSERT_TRUE(slots[0]->getDiffuseTexture());
  EXPECT_EQ(level.getTextureName(slots[0]->getDiffuseTexture().get()), "gltf/parts.gltf#0.baseColor");

  //a material of the level on one copy only
  Material* red = level.addMaterial("Red metal", slots[1]);
  EXPECT_EQ(red->getName(), "Red metal");
  EXPECT_EQ(level.addMaterial("Red metal")->getName(), "Red metal 2");
  red->setDiffuse(Color(1, 0, 0, 1));
  red->setRoughness(0.2f);
  red->setDiffuseModel(Material::DiffuseModel::Burley);
  std::shared_ptr<MaterialTexture> image = level.loadTexture("image.png", &error);
  ASSERT_TRUE(image) << error;
  EXPECT_EQ(level.loadTexture("image.png"), image);
  red->setDiffuseTexture(image);
  //a texture of the model on another material
  red->setNormalTexture(level.loadTexture("gltf/parts.gltf#0.baseColor"));
  EXPECT_TRUE(red->getNormalTexture());
  EXPECT_FALSE(level.loadTexture("gltf/parts.gltf#5.normal"));
  level.assignMaterial(first, 1, red);
  EXPECT_EQ(level.getMaterial(first, 1), red);
  EXPECT_EQ(level.getMaterial(second, 1), slots[1]);
  std::vector<Model*> models;
  collectModels(first, models);
  bool drawsRed = false;
  for (Model* model : models){
    const std::vector<Material*>& own = model->getMesh()->getMaterials();
    for (size_t i = 0; i < own.size(); ++i){
      if (own[i] == slots[1]){
        EXPECT_EQ(model->getMaterial((int)i), red);
        drawsRed = true;
      }
      else
        EXPECT_EQ(model->getMaterial((int)i), own[i]);
    }
  }
  EXPECT_TRUE(drawsRed);
  models.clear();
  collectModels(second, models);
  for (Model* model : models)
    EXPECT_TRUE(model->getOwnMaterials().empty());

  //a change of the model's material, for all copies
  slots[0]->setMetallic(0.75f);
  slots[0]->setDiffuseTexture(nullptr);
  JsonValue json = level.toJson();
  EXPECT_EQ(json["models"].size(), 1u);
  EXPECT_EQ(json["models"][0]["materials"].size(), 1u);
  EXPECT_EQ(json["models"][0]["materials"][0]["slot"].getInt(), 0);
  EXPECT_EQ(json["models"][0]["materials"][0]["textures"]["baseColor"].getString(), "");
  EXPECT_EQ(json["materials"][0]["textures"]["baseColor"].getString(), "image.png");

  //clear undoes the models' changes; fromJson does them again
  std::string written = json.write(2);
  level.clear();
  EXPECT_FLOAT_EQ(slots[0]->getMetallic(), 0);
  EXPECT_TRUE(slots[0]->getDiffuseTexture());
  ASSERT_TRUE(level.fromJson(json, &error)) << error;
  EXPECT_TRUE(level.getWarnings().empty());
  EXPECT_FLOAT_EQ(slots[0]->getMetallic(), 0.75f);
  EXPECT_FALSE(slots[0]->getDiffuseTexture());
  EXPECT_EQ(level.toJson().write(2), written);
  Material* loadedRed = level.findMaterial("Red metal");
  ASSERT_TRUE(loadedRed);
  EXPECT_FLOAT_EQ(loadedRed->getRoughness(), 0.2f);
  EXPECT_EQ(loadedRed->getDiffuseModel(), Material::DiffuseModel::Burley);
  EXPECT_FALSE(json["models"][0]["materials"][0].has("diffuseModel"));
  EXPECT_EQ(loadedRed->getDiffuseTexture(), image);
  SceneNode* loadedFirst = level.getChildren(nullptr)[0];
  EXPECT_EQ(level.getMaterial(loadedFirst, 1), loadedRed);
  //a removed material is drawn as the model's again
  level.removeMaterial(loadedRed);
  EXPECT_EQ(level.getMaterial(loadedFirst, 1), slots[1]);
  EXPECT_TRUE(level.getInfo(loadedFirst)->materials.empty());
}

TEST(Level, LeavesOutWhatItCannotLoad){
  Level level;
  std::string error;
  EXPECT_FALSE(level.load("no such level.json", &error));
  EXPECT_FALSE(error.empty());
  JsonValue other = JsonValue::object();
  other.set("format", "something else");
  EXPECT_FALSE(level.fromJson(other, &error));
  JsonValue json;
  ASSERT_TRUE(JsonValue::parse(R"({"format": "CGE level", "version": 1,
    "nodes": [{"name": "lost", "type": "model", "model": "gltf/missing.gltf",
      "children": [{"name": "kept", "type": "empty", "translation": [1, 2, 3]}]},
      {"name": "odd", "type": "model", "model": "gltf/quad_dielectric.gltf", "materials": [{"slot": 0, "material": "nothing"}]}]})", json));
  ASSERT_TRUE(level.fromJson(json, &error)) << error;
  EXPECT_EQ(level.getWarnings().size(), 2u);
  //the node of the missing model is a plain node, with its children
  SceneNode* lost = level.findNode("lost");
  ASSERT_TRUE(lost);
  EXPECT_EQ(level.getInfo(lost)->kind, Level::NodeKind::Empty);
  ASSERT_TRUE(level.findNode("kept"));
  expectNear(level.findNode("kept")->getTrafo().getTranslation(), Vec3f(1, 2, 3));
  JsonValue newer;
  ASSERT_TRUE(JsonValue::parse(R"({"format": "CGE level", "version": 99})", newer));
  EXPECT_FALSE(level.fromJson(newer, &error));
}

TEST(Level, PicksTheLevelNodeOfTheModelHit){
  Level level;
  SceneNode* group = level.addEmpty("group");
  group->setTrafo(Matrix(Matrix::Translation, Vec3f(0, 0, -5)));
  //a quad from (1, 0) to (2, 1) at z = 0
  SceneNode* quad = level.addModel("gltf/quad_dielectric.gltf", group);
  ASSERT_TRUE(quad);
  EXPECT_EQ(level.pick(Ray(Vec3f(1.5f, 0.5f, 10), Vec3f(0, 0, -1))), quad);
  EXPECT_EQ(level.pick(Ray(Vec3f(5, 0.5f, 10), Vec3f(0, 0, -1))), nullptr);
  //the scene's other nodes aren't the level's
  EXPECT_FALSE(level.isLevelNode(quad->getChildren()[0]));
}

TEST(Level, PicksAScaledModelAtItsEdge){
  Level level;
  SceneNode* group = level.addEmpty("group");
  //four times as big: the quad is from (4, 0) to (8, 4)
  group->setTrafo(Matrix(Matrix::Scale, Vec3f(4, 4, 4)));
  SceneNode* quad = level.addModel("gltf/quad_dielectric.gltf", group);
  ASSERT_TRUE(quad);
  //near a corner, outside the sphere of the unscaled quad
  EXPECT_EQ(level.pick(Ray(Vec3f(7.5f, 3.5f, 10), Vec3f(0, 0, -1))), quad);
  EXPECT_EQ(level.pick(Ray(Vec3f(4.2f, 0.2f, 10), Vec3f(0, 0, -1))), quad);
  EXPECT_EQ(level.pick(Ray(Vec3f(9, 2, 10), Vec3f(0, 0, -1))), nullptr);
}

TEST(Level, KeepsItsCamerasThroughAFile){
  Level level;
  EXPECT_EQ(level.getStartCamera(), nullptr);
  SceneNode* rig = level.addEmpty("rig");
  rig->setTrafo(Matrix(Matrix::Translation, Vec3f(0, 2, 0)));
  SceneNode* first = level.addCamera(rig);
  //turned a quarter to the left: it looks along -x
  NodePose pose;
  pose.translation = Vec3f(0, 0, 5);
  pose.rotation = Quaternion::fromAxisAngle(0, 1, 0, 1.5707963f);
  first->setTrafo(pose.toMatrix());
  SceneNode* second = level.addCamera();
  second->setName("Overview");
  Level::CameraInfo& info = level.getInfo(second)->camera;
  info.fov = 45;
  info.nearDist = 0.5f;
  info.farDist = 200;
  //the first one, until another is marked
  EXPECT_EQ(level.getStartCamera(), first);
  level.setStartCamera(second);
  EXPECT_EQ(level.getStartCamera(), second);
  EXPECT_FALSE(level.getInfo(first)->camera.start);
  //a copy isn't a start camera too
  SceneNode* copy = level.duplicate(second);
  ASSERT_TRUE(copy);
  EXPECT_FALSE(level.getInfo(copy)->camera.start);
  EXPECT_FLOAT_EQ(level.getInfo(copy)->camera.fov, 45);
  ASSERT_EQ(level.getCameras().size(), 3u);
  EXPECT_EQ(level.getCameras()[0], first);
  level.remove(copy);

  Camera camera;
  EXPECT_FALSE(level.applyCamera(rig, camera, 1.5f));
  ASSERT_TRUE(level.applyCamera(first, camera, 1.5f));
  expectNear(camera.getPosition(), Vec3f(0, 2, 5));
  //the view takes the point one ahead to the centre, in front of the camera
  Vec4f ahead = camera.getViewMatrix()*Vec4f(-1, 2, 5, 1);
  expectNear(Vec3f(ahead.x, ahead.y, ahead.z), Vec3f(0, 0, -1));
  EXPECT_FLOAT_EQ(camera.getFrustum().getAngle(), 60);
  EXPECT_FLOAT_EQ(camera.getFrustum().getRatio(), 1.5f);

  std::string error;
  std::string file = tempFile("level_cameras.json");
  ASSERT_TRUE(level.save(file, &error)) << error;
  std::string written = level.toJson().write(2);
  EXPECT_NE(written.find("\"type\": \"camera\""), std::string::npos);
  Level loaded;
  ASSERT_TRUE(loaded.load(file, &error)) << error;
  EXPECT_EQ(loaded.toJson().write(2), written);
  ASSERT_EQ(loaded.getCameras().size(), 2u);
  SceneNode* overview = loaded.findNode("Overview");
  ASSERT_TRUE(overview);
  EXPECT_EQ(loaded.getInfo(overview)->kind, Level::NodeKind::Camera);
  EXPECT_EQ(loaded.getStartCamera(), overview);
  EXPECT_FLOAT_EQ(loaded.getInfo(overview)->camera.fov, 45);
  EXPECT_FLOAT_EQ(loaded.getInfo(overview)->camera.nearDist, 0.5f);
  EXPECT_FLOAT_EQ(loaded.getInfo(overview)->camera.farDist, 200);
  ASSERT_TRUE(loaded.applyCamera(loaded.getCameras()[0], camera, 1));
  expectNear(camera.getPosition(), Vec3f(0, 2, 5));
  std::remove(file.c_str());
}

namespace{

const char* TYPES = R"({"format": "CGE object types", "version": 1, "types": [
  {"name": "Usable", "category": "World", "properties": [
    {"name": "prompt", "kind": "text", "default": "Use"},
    {"name": "sound", "kind": "asset"}]},
  {"name": "Door", "category": "World", "extends": "Usable", "model": "gltf/parts.gltf", "shape": "box", "size": [1, 2, 0.2],
    "color": [0.6, 0.4, 0.2], "properties": [
    {"name": "prompt", "kind": "text", "default": "Open"},
    {"name": "locked", "kind": "bool", "default": false},
    {"name": "opens", "kind": "choice", "choices": ["inwards", "outwards"]}]},
  {"name": "Trigger", "category": "Logic", "shape": "box", "size": 2, "properties": [
    {"name": "target", "kind": "node"},
    {"name": "delay", "kind": "number", "default": 0.5, "min": 0, "max": 10},
    {"name": "times", "kind": "integer", "default": 1},
    {"name": "tint", "kind": "color", "default": "1 0 0"},
    {"name": "odd", "kind": "vector"}]}
]})";

}

TEST(ObjectTypes, ReadsAndWritesTypesFiles){
  JsonValue json;
  ASSERT_TRUE(JsonValue::parse(TYPES, json));
  ObjectTypes types;
  std::string error;
  ASSERT_TRUE(types.fromJson(json, &error)) << error;
  //the unknown kind
  ASSERT_EQ(types.getWarnings().size(), 1u);
  EXPECT_NE(types.getWarnings()[0].find("vector"), std::string::npos);
  ASSERT_EQ(types.getTypes().size(), 3u);
  const ObjectType* door = types.find("Door");
  ASSERT_TRUE(door);
  EXPECT_EQ(door->shape, ObjectType::Shape::Box);
  expectNear(door->size, Vec3f(1, 2, 0.2f));
  EXPECT_FLOAT_EQ(door->color.g, 0.4f);
  EXPECT_EQ(door->model, "gltf/parts.gltf");
  expectNear(types.find("Trigger")->size, Vec3f(2, 2, 2));
  //the ones it extends first; its own prompt replaces Usable's
  std::vector<ObjectType::Property> properties = types.getProperties("Door");
  ASSERT_EQ(properties.size(), 4u);
  EXPECT_EQ(properties[0].name, "prompt");
  EXPECT_EQ(properties[0].def, "Open");
  EXPECT_EQ(properties[1].name, "sound");
  EXPECT_EQ(properties[1].kind, ObjectType::Kind::Asset);
  EXPECT_EQ(properties[2].def, "false");
  //a choice's default is its first
  EXPECT_EQ(properties[3].def, "inwards");
  EXPECT_TRUE(types.isA("Door", "Usable"));
  EXPECT_FALSE(types.isA("Usable", "Door"));
  EXPECT_EQ(types.findProperty("Door", "sound")->kind, ObjectType::Kind::Asset);
  EXPECT_EQ(types.findProperty("Door", "nothing"), nullptr);
  std::vector<std::string> categories = types.getCategories();
  ASSERT_EQ(categories.size(), 2u);
  EXPECT_EQ(categories[1], "Logic");
  //what it writes reads back the same
  ObjectTypes again;
  ASSERT_TRUE(again.fromJson(types.toJson(), &error)) << error;
  EXPECT_EQ(again.toJson().write(2), types.toJson().write(2));
  EXPECT_EQ(again.find("Trigger")->properties[1].def, "0.5");
  EXPECT_FLOAT_EQ(again.find("Trigger")->properties[1].max, 10);
  //a level isn't a types file
  JsonValue levelJson;
  ASSERT_TRUE(JsonValue::parse(R"({"format": "CGE level", "version": 2})", levelJson));
  EXPECT_FALSE(ObjectTypes::isTypesJson(levelJson));
  EXPECT_FALSE(types.fromJson(levelJson, &error));
  //the editor's example
  ObjectTypes example;
  ASSERT_TRUE(example.load(std::string(CGE_TEST_ENGINE_DIR)+"/../editor/objecttypes.json", &error)) << error;
  EXPECT_TRUE(example.getWarnings().empty()) << example.getWarnings()[0];
  EXPECT_TRUE(example.find("PlayerStart"));
  EXPECT_TRUE(example.isA("Door", "Usable"));
}

TEST(ObjectTypes, MakesObjectsOfALevelAndChecksThem){
  JsonValue json;
  ASSERT_TRUE(JsonValue::parse(TYPES, json));
  ObjectTypes types;
  ASSERT_TRUE(types.fromJson(json));
  Level level;
  level.setTypesFile("levels/types.json");
  SceneNode* door = level.addModel(types.find("Door")->model);
  ASSERT_TRUE(door);
  door->setName("front door");
  level.setProperty(door, "locked", "true");
  ASSERT_TRUE(types.apply(level, door, "Door"));
  EXPECT_EQ(level.getObjectType(door), "Door");
  //the defaults of the properties it hadn't, in the type's order
  const Level::NodeInfo* info = level.getInfo(door);
  ASSERT_EQ(info->properties.size(), 4u);
  EXPECT_EQ(info->properties[0].first, "locked");
  EXPECT_EQ(info->properties[0].second, "true");
  EXPECT_EQ(info->properties[1].first, "prompt");
  EXPECT_EQ(info->properties[1].second, "Open");
  SceneNode* trigger = level.addEmpty("Trigger");
  ASSERT_TRUE(types.apply(level, trigger, "Trigger"));
  EXPECT_FALSE(types.apply(level, trigger, "Nothing"));
  EXPECT_EQ(level.getObjectType(trigger), "Trigger");
  level.setProperty(trigger, "target", "front door");
  EXPECT_TRUE(types.check(level).empty()) << types.check(level)[0];
  ASSERT_EQ(level.findObjects("Door").size(), 1u);
  EXPECT_EQ(level.findObjects("Door")[0], door);
  EXPECT_TRUE(level.findObjects("").empty());

  //through the file
  std::string text = level.toJson().write(2);
  JsonValue written;
  ASSERT_TRUE(JsonValue::parse(text, written));
  Level loaded;
  std::string error;
  ASSERT_TRUE(loaded.fromJson(written, &error)) << error;
  EXPECT_EQ(loaded.getTypesFile(), "levels/types.json");
  EXPECT_EQ(loaded.getObjectType(loaded.findNode("Trigger")), "Trigger");
  EXPECT_EQ(loaded.getProperty(loaded.findNode("Trigger"), "delay"), "0.5");
  EXPECT_EQ(loaded.toJson().write(2), text);

  //what doesn't fit
  level.setProperty(trigger, "target", "back door");
  level.setProperty(trigger, "delay", "11");
  level.setProperty(trigger, "times", "1.5");
  level.setProperty(trigger, "tint", "red");
  level.setProperty(door, "locked", "yes");
  level.setProperty(door, "opens", "up");
  SceneNode* unknown = level.addEmpty("thing");
  level.setObjectType(unknown, "Lamp");
  std::vector<std::string> problems = types.check(level);
  ASSERT_EQ(problems.size(), 7u);
  EXPECT_NE(problems[0].find("front door.locked"), std::string::npos);
  EXPECT_NE(problems.back().find("no object type Lamp"), std::string::npos);
  //no type again; the properties stay
  ASSERT_TRUE(types.apply(level, door, ""));
  EXPECT_EQ(level.getObjectType(door), "");
  EXPECT_EQ(level.getProperty(door, "prompt"), "Open");
}

// --- bodies and colliders ---

TEST(Level, BodiesAndCollidersAreKept){
  Level level;
  SceneNode* player = level.addEmpty("Player");
  Level::NodeInfo* info = level.getInfo(player);
  info->body.type = PhysicsBody::Type::Character;
  info->body.mask = 0x80000001u;
  info->body.maxSlope = 50;
  info->body.stepHeight = 0.3f;
  SceneNode* shape = level.addEmpty("Shape", player);
  Collider& capsule = level.getInfo(shape)->collider;
  capsule.shape = Collider::Shape::Capsule;
  capsule.radius = 0.25f;
  capsule.height = 1.8f;
  SceneNode* crate = level.addEmpty("Crate");
  PhysicsBody& body = level.getInfo(crate)->body;
  body.type = PhysicsBody::Type::Rigid;
  body.mass = 12.5f;
  body.bounce = 0.25f;
  body.lockRotation = true;
  body.ownCentre = true;
  body.centre = Vec3f(0, -0.5f, 0);
  Collider& hull = level.getInfo(crate)->collider;
  hull.shape = Collider::Shape::Hull;
  hull.points = {Vec3f(0, 0, 0), Vec3f(1, 0, 0), Vec3f(0, 1, 0), Vec3f(0, 0, 1)};

  JsonValue json = level.toJson();
  //only what differs from a new one
  EXPECT_EQ(json["nodes"][1]["body"].getMembers().size(), 5u);
  EXPECT_FALSE(json["nodes"][0].has("collider"));
  Level read;
  ASSERT_TRUE(read.fromJson(json));
  EXPECT_EQ(read.toJson().write(), json.write());
  const Level::NodeInfo* other = read.getInfo(read.findNode("Player"));
  EXPECT_EQ(other->body.type, PhysicsBody::Type::Character);
  EXPECT_EQ(other->body.mask, 0x80000001u);
  EXPECT_EQ(other->body.layer, 1u);
  EXPECT_FLOAT_EQ(other->body.stepHeight, 0.3f);
  other = read.getInfo(read.findNode("Shape"));
  EXPECT_EQ(other->collider.shape, Collider::Shape::Capsule);
  EXPECT_FLOAT_EQ(other->collider.height, 1.8f);
  //a copy has them too
  SceneNode* copy = read.duplicate(read.findNode("Crate"));
  EXPECT_FLOAT_EQ(read.getInfo(copy)->body.mass, 12.5f);
  EXPECT_FLOAT_EQ(read.getInfo(copy)->body.centre.y, -0.5f);
  std::vector<Vec3f> points;
  ASSERT_TRUE(read.getColliderPoints(copy, points));
  EXPECT_EQ(points.size(), 4u);
}

TEST(Level, ColliderOfAModel){
  Level level;
  std::string file = std::string(CGE_TEST_DATA_DIR)+"/gltf/parts.gltf";
  std::string error;
  SceneNode* node = level.addModel(file, nullptr, &error);
  ASSERT_TRUE(node) << error;
  //its place in the level isn't part of them
  node->setTrafo(Matrix(Matrix::Translation, Vector3D(100, 0, 0)));
  level.addModel(file, node);
  level.getInfo(node)->collider.shape = Collider::Shape::Mesh;
  std::vector<Vec3f> own, named;
  ASSERT_TRUE(level.getColliderPoints(node, own, &error)) << error;
  ASSERT_FALSE(own.empty());
  EXPECT_EQ(own.size()%3, 0u);
  BBox bounds = level.getModelFile(node)->getBounds();
  for (const Vec3f& p : own){
    EXPECT_GE(p.x, bounds.getMin().x-1e-3f);
    EXPECT_LE(p.x, bounds.getMax().x+1e-3f);
  }
  SceneNode* plain = level.addEmpty("Plain");
  level.getInfo(plain)->collider.shape = Collider::Shape::Mesh;
  EXPECT_FALSE(level.getColliderPoints(plain, named, &error));
  level.getInfo(plain)->collider.model = file;
  ASSERT_TRUE(level.getColliderPoints(plain, named, &error)) << error;
  EXPECT_EQ(named.size(), own.size());
}

TEST(Level, SoundsAreKept){
  Level level;
  SceneNode* music = level.addEmpty("Music");
  SoundSource& tune = level.getInfo(music)->sound;
  tune.file = "music/tune.ogg";
  tune.group = AudioGroup::Music;
  tune.loop = true;
  tune.autoplay = true;
  tune.volumeDb = -4.5f;
  SceneNode* fire = level.addEmpty("Fire", music);
  SoundSource& source = level.getInfo(fire)->sound;
  source.file = "sounds/fire.wav";
  source.spatial = true;
  source.pitch = 0.75f;
  source.falloff = SoundSource::Falloff::InverseSquare;
  source.unitSize = 3;
  source.maxDb = 0;
  source.maxDistance = 25;
  source.panning = 0.5f;
  source.filterDb = -12;
  source.filterCutoff = 4000;
  //one whose file isn't chosen yet, and a node without
  level.getInfo(level.addEmpty("Later"))->sound.spatial = true;
  level.addEmpty("Silent");
  JsonValue json = level.toJson();
  EXPECT_EQ("{\"file\":\"music/tune.ogg\",\"group\":\"music\",\"volumeDb\":-4.5,\"loop\":true,\"autoplay\":true}", json["nodes"][0]["sound"].write(0));
  EXPECT_TRUE(json["nodes"][1].has("sound"));
  EXPECT_FALSE(json["nodes"][2].has("sound"));
  Level read;
  std::string error;
  ASSERT_TRUE(read.fromJson(json, &error)) << error;
  EXPECT_EQ(json.write(), read.toJson().write());
  const SoundSource& kept = read.getInfo(read.findNode("Fire"))->sound;
  EXPECT_TRUE(kept.spatial);
  EXPECT_EQ(SoundSource::Falloff::InverseSquare, kept.falloff);
  EXPECT_EQ(25, kept.maxDistance);
  EXPECT_EQ(4000, kept.filterCutoff);
  EXPECT_FALSE(kept.autoplay);
  EXPECT_EQ(AudioGroup::Music, read.getInfo(read.findNode("Music"))->sound.group);
  //a copy has it, too
  SceneNode* copy = read.duplicate(read.findNode("Music"));
  EXPECT_EQ("sounds/fire.wav", read.getInfo(read.getChildren(copy)[0])->sound.file);
}
