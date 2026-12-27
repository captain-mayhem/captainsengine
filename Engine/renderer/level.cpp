#include "level.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <fstream>

#include "camera.h"
#include "material.h"
#include "../io/json.h"
#include "../image/image.h"
#include "../image/loader.h"
#include "../math/ray.h"
#include "../mesh/animation.h"
#include "../mesh/model.h"
#include "../mesh/modelfile.h"
#include "../platform/assets.h"
#include "../renderer/scenenode.h"
#include "lightmap.h"
#include "lightprobes.h"

using namespace CGE;

namespace{

const char* FORMAT = "CGE level";

const char* TEXTURE_KINDS[] = {"baseColor", "metallicRoughness", "normal", "occlusion", "emissive"};
const int NUM_TEXTURE_KINDS = 5;

std::shared_ptr<MaterialTexture> getTexture(const Material& material, int kind){
  switch (kind){
    case 0: return material.getDiffuseTexture();
    case 1: return material.getMetallicRoughnessTexture();
    case 2: return material.getNormalTexture();
    case 3: return material.getOcclusionTexture();
    default: return material.getEmissiveTexture();
  }
}

void setTexture(Material& material, int kind, const std::shared_ptr<MaterialTexture>& texture){
  switch (kind){
    case 0: material.setDiffuseTexture(texture); break;
    case 1: material.setMetallicRoughnessTexture(texture); break;
    case 2: material.setNormalTexture(texture); break;
    case 3: material.setOcclusionTexture(texture); break;
    default: material.setEmissiveTexture(texture); break;
  }
}

std::string slashes(std::string path){
  std::replace(path.begin(), path.end(), '\\', '/');
  return path;
}

//! a level's node as Level::addScene puts it into another level: its materials by their names there, and nothing of the bake
JsonValue sceneNodeJson(const JsonValue& node, const std::map<std::string, std::string>& materials){
  JsonValue json = JsonValue::object();
  for (const auto& member : node.getMembers()){
    if (member.first == "lightmap")
      continue;
    JsonValue& value = json.set(member.first, member.second);
    if (member.first == "children"){
      value = JsonValue::array();
      for (const JsonValue& child : member.second.getElements())
        value.append(sceneNodeJson(child, materials));
    }
    else if (member.first == "materials"){
      value = JsonValue::array();
      for (JsonValue slot : member.second.getElements()){
        auto found = materials.find(slot["material"].getString());
        if (found != materials.end())
          slot.set("material", found->second);
        value.append(slot);
      }
    }
    else if (member.first == "camera")
      value.set("start", false);
    else if (member.first == "light"){
      value = JsonValue::object();
      for (const auto& setting : member.second.getMembers()){
        if (setting.first != "mobility" && setting.first != "shadowMask")
          value.set(setting.first, setting.second);
      }
    }
  }
  return json;
}

//! a transformation's number to 6 digits, so that reading and writing a file again keeps it as it is
/*! (A pose made from a matrix differs from the one the matrix was made of
    in the last bits.) */
float tidy(float value){
  if (std::fabs(value) < 1e-6f)
    return 0;
  char text[32];
  snprintf(text, sizeof(text), "%.6g", value);
  //the C locale's decimal separator may not be a point
  JsonValue number;
  for (char* c = text; *c; ++c){
    if (*c == ',')
      *c = '.';
  }
  JsonValue::parse(text, number);
  return number.getFloat(value);
}

JsonValue vec3(const Vec3f& v){
  JsonValue json = JsonValue::array();
  json.append(tidy(v.x));
  json.append(tidy(v.y));
  json.append(tidy(v.z));
  return json;
}

JsonValue color(const Color& c, bool alpha){
  JsonValue json = JsonValue::array();
  json.append(c.r);
  json.append(c.g);
  json.append(c.b);
  if (alpha)
    json.append(c.a);
  return json;
}

Vec3f readVec3(const JsonValue& json, const Vec3f& def){
  if (!json.isArray() || json.size() < 3)
    return def;
  return Vec3f(json[0].getFloat(def.x), json[1].getFloat(def.y), json[2].getFloat(def.z));
}

Color readColor(const JsonValue& json, const Color& def){
  if (!json.isArray() || json.size() < 3)
    return def;
  return Color(json[0].getFloat(def.r), json[1].getFloat(def.g), json[2].getFloat(def.b), json[3].getFloat(def.a));
}

const char* lightType(Light::Type type){
  switch (type){
    case Light::Directional: return "directional";
    case Light::Spot: return "spot";
    default: return "point";
  }
}

Light::Type readLightType(const std::string& name){
  if (name == "directional")
    return Light::Directional;
  if (name == "spot")
    return Light::Spot;
  return Light::Point;
}

const char* alphaMode(Material::AlphaMode mode){
  switch (mode){
    case Material::AlphaMode::Opaque: return "opaque";
    case Material::AlphaMode::Mask: return "mask";
    case Material::AlphaMode::Blend: return "blend";
    default: return "default";
  }
}

Material::AlphaMode readAlphaMode(const std::string& name, Material::AlphaMode def){
  if (name == "opaque")
    return Material::AlphaMode::Opaque;
  if (name == "mask")
    return Material::AlphaMode::Mask;
  if (name == "blend")
    return Material::AlphaMode::Blend;
  if (name == "default")
    return Material::AlphaMode::Default;
  return def;
}

struct BodyName{
  PhysicsBody::Type type;
  const char* name;
};

const BodyName BODIES[] = {
  {PhysicsBody::Type::Static, "static"},
  {PhysicsBody::Type::Kinematic, "kinematic"},
  {PhysicsBody::Type::Character, "character"},
  {PhysicsBody::Type::Rigid, "rigid"},
  {PhysicsBody::Type::Area, "area"},
};

struct ShapeName{
  Collider::Shape shape;
  const char* name;
};

const ShapeName SHAPES[] = {
  {Collider::Shape::Box, "box"},
  {Collider::Shape::Sphere, "sphere"},
  {Collider::Shape::Capsule, "capsule"},
  {Collider::Shape::Cylinder, "cylinder"},
  {Collider::Shape::Hull, "hull"},
  {Collider::Shape::Mesh, "mesh"},
};

struct FalloffName{
  SoundSource::Falloff falloff;
  const char* name;
};

const FalloffName FALLOFFS[] = {
  {SoundSource::Falloff::Inverse, "inverse"},
  {SoundSource::Falloff::InverseSquare, "inverseSquare"},
  {SoundSource::Falloff::Logarithmic, "logarithmic"},
  {SoundSource::Falloff::None, "none"},
};

//! the triangles of the meshes at and below a node, three points each; level nodes below don't count
void addTriangles(const Level* level, const SceneNode* node, const Matrix& place, std::vector<Vec3f>& points){
  if (node->getType() == SceneNode::MESH){
    if (const Mesh* mesh = static_cast<const Model*>(node)->getMesh()){
      for (int i = 0; i < mesh->getNumTriangles(); ++i){
        const Triangle* triangle = mesh->getTriangleIndices(i);
        for (int corner : {triangle->v0, triangle->v1, triangle->v2})
          points.push_back(place*mesh->getVertex(corner));
      }
    }
  }
  for (const SceneNode* child : node->getChildren()){
    if (!level || !level->isLevelNode(child))
      addTriangles(level, child, place*child->getTrafo(), points);
  }
}

//! the Model nodes at and below a node that aren't level nodes of their own (a model's nodes)
template<typename F>
void forModels(const Level& level, SceneNode* node, bool top, F f){
  if (!top && level.isLevelNode(node))
    return;
  if (node->getType() == SceneNode::MESH)
    f((Model*)node);
  for (SceneNode* child : node->getChildren())
    forModels(level, child, false, f);
}

}

Level::Level(){
}

Level::~Level(){
  clear();
  //the scene's nodes refer to the model files' meshes: they go first
  mScene.clear();
}

// --- the file ---

bool Level::load(const std::string& path, std::string* error){
  std::string text;
  if (!Assets::loadText(path, text)){
    if (error)
      *error = "cannot read "+path;
    return false;
  }
  JsonValue json;
  std::string parseError;
  if (!JsonValue::parse(text, json, &parseError)){
    if (error)
      *error = path+": "+parseError;
    return false;
  }
  return fromJson(json, error);
}

bool Level::save(const std::string& path, std::string* error) const{
  std::ofstream out(path.c_str(), std::ios::binary);
  if (!out){
    if (error)
      *error = "cannot write "+path;
    return false;
  }
  out << toJson().write(2);
  out.close();
  if (!out){
    if (error)
      *error = "cannot write "+path;
    return false;
  }
  return true;
}

bool Level::setEnvironment(const Environment& environment){
  std::string error;
  if (mScene.setEnvironment(environment, &error))
    return true;
  mWarnings.push_back(error);
  return false;
}

JsonValue Level::toJson() const{
  JsonValue json = JsonValue::object();
  json.set("format", FORMAT);
  json.set("version", FILE_VERSION);
  if (!mScript.empty())
    json.set("script", mScript);
  if (!mTypesFile.empty())
    json.set("objectTypes", mTypesFile);
  JsonValue& materials = json.set("materials", JsonValue::array());
  for (const std::unique_ptr<Material>& material : mMaterials)
    materials.append(materialToJson(*material, nullptr));
  //the models' materials that the level changed
  JsonValue& models = json.set("models", JsonValue::array());
  for (const auto& entry : mModelFiles){
    JsonValue changed = JsonValue::array();
    std::vector<Material*> slots = getMaterialSlots(*entry.second);
    for (size_t i = 0; i < slots.size(); ++i){
      const Material* original = getOriginal(slots[i]);
      if (!original)
        continue;
      JsonValue now = materialToJson(*slots[i], original);
      if (now.write(0) == materialToJson(*original, original).write(0))
        continue;
      JsonValue slot = JsonValue::object();
      slot.set("slot", (int)i);
      for (const auto& member : now.getMembers())
        slot.set(member.first, member.second);
      changed.append(slot);
    }
    if (changed.size() == 0)
      continue;
    JsonValue model = JsonValue::object();
    model.set("file", entry.first);
    model.set("materials", changed);
    models.append(model);
  }
  if (getSkyStrength() > 0){
    JsonValue& sky = json.set("sky", JsonValue::object());
    sky.set("color", color(getSkyColor(), false));
    sky.set("strength", getSkyStrength());
  }
  if (getEnvironment().enabled)
    json.set("environment", getEnvironment().toJson());
  if (!mLightProbesFile.empty())
    json.set("lightProbes", mLightProbesFile);
  if (!mLightmapFiles.empty()){
    JsonValue& lightmaps = json.set("lightmaps", JsonValue::array());
    for (const std::string& file : mLightmapFiles)
      lightmaps.append(file);
  }
  if (!mShadowMaskFiles.empty()){
    JsonValue& masks = json.set("shadowMasks", JsonValue::array());
    for (const std::string& file : mShadowMaskFiles)
      masks.append(file);
  }
  JsonValue& nodes = json.set("nodes", JsonValue::array());
  for (SceneNode* node : getChildren(nullptr))
    nodes.append(nodeToJson(node));
  return json;
}

bool Level::fromJson(const JsonValue& json, std::string* error){
  if (!json.isObject() || json["format"].getString() != FORMAT){
    if (error)
      *error = "not a level file";
    return false;
  }
  if (json["version"].getInt() > FILE_VERSION){
    if (error)
      *error = "a level file of a newer version ("+std::to_string(json["version"].getInt())+")";
    return false;
  }
  clear();
  mWarnings.clear();
  mScript = json["script"].getString();
  mTypesFile = json["objectTypes"].getString();
  //the level's materials first, so that the nodes find them; their names are unique
  for (const JsonValue& entry : json["materials"].getElements()){
    Material* material = addMaterial(entry["name"].getString());
    std::string name = material->getName();
    materialFromJson(*material, entry);
    //the name stays the one addMaterial made unique
    renameMaterial(material, name);
  }
  for (const JsonValue& entry : json["models"].getElements()){
    std::string file = entry["file"].getString();
    std::string loadError;
    ModelFile* model = loadModelFile(file, &loadError);
    if (!model){
      mWarnings.push_back(loadError);
      continue;
    }
    std::vector<Material*> slots = getMaterialSlots(*model);
    for (const JsonValue& slot : entry["materials"].getElements()){
      int index = slot["slot"].getInt(-1);
      if (index < 0 || index >= (int)slots.size()){
        mWarnings.push_back(file+" has no material "+std::to_string(index));
        continue;
      }
      materialFromJson(*slots[index], slot);
    }
  }
  if (json["sky"].isObject())
    setSkyLight(readColor(json["sky"]["color"], Color(1, 1, 1, 1)), json["sky"]["strength"].getFloat(1));
  setEnvironment(Environment::fromJson(json["environment"]));
  if (!json["lightProbes"].getString().empty())
    setLightProbes(json["lightProbes"].getString());
  //before the nodes, which take their places in them
  std::vector<std::string> lightmaps;
  for (const JsonValue& file : json["lightmaps"].getElements())
    lightmaps.push_back(file.getString());
  if (!lightmaps.empty())
    setLightmaps(lightmaps);
  std::vector<std::string> masks;
  for (const JsonValue& file : json["shadowMasks"].getElements())
    masks.push_back(file.getString());
  if (!masks.empty())
    setShadowMasks(masks);
  for (const JsonValue& entry : json["nodes"].getElements())
    nodeFromJson(entry, nullptr);
  updateLights();
  return true;
}

void Level::clear(){
  for (SceneNode* node : getChildren(nullptr)){
    forget(node);
    mScene.removeNode(node);
    delete node;
  }
  mInfos.clear();
  mScenes.clear();
  mMaterials.clear();
  mScript.clear();
  mTypesFile.clear();
  mLightmapFiles.clear();
  mLightmaps.clear();
  mShadowMaskFiles.clear();
  mShadowMasks.clear();
  setLightProbes("");
  setSkyLight(Color(1, 1, 1, 1), 0);
  setEnvironment(Environment());
  //the models' materials as in their files
  for (const auto& entry : mModelFiles){
    for (Material* material : getMaterialSlots(*entry.second)){
      const Material* original = getOriginal(material);
      if (original)
        *material = *original;
    }
  }
}

JsonValue Level::nodeToJson(const SceneNode* node) const{
  const NodeInfo* info = getInfo(node);
  JsonValue json = JsonValue::object();
  json.set("name", node->getName());
  switch (info->kind){
    case NodeKind::Empty: json.set("type", "empty"); break;
    case NodeKind::Model: json.set("type", "model"); json.set("model", info->model); break;
    case NodeKind::Light: json.set("type", "light"); break;
    case NodeKind::Camera: json.set("type", "camera"); break;
  }
  if (!info->type.empty())
    json.set("objectType", info->type);
  NodePose pose = NodePose::fromMatrix(node->getTrafo());
  json.set("translation", vec3(pose.translation));
  //q and -q are the same rotation: the one with a positive w, or for a half turn (w 0
  //as written) the one whose first part that isn't 0 is positive, so a save keeps it
  Quaternion q = pose.rotation;
  float parts[4] = {tidy(q.w), tidy(q.x), tidy(q.y), tidy(q.z)};
  float first = 0;
  for (float part : parts){
    if (part != 0){
      first = part;
      break;
    }
  }
  if (first < 0)
    q = Quaternion(-q.x, -q.y, -q.z, -q.w);
  JsonValue& rotation = json.set("rotation", JsonValue::array());
  rotation.append(tidy(q.x));
  rotation.append(tidy(q.y));
  rotation.append(tidy(q.z));
  rotation.append(tidy(q.w));
  json.set("scale", vec3(pose.scale));
  if (info->kind == NodeKind::Light && info->light){
    const Light& light = *info->light;
    JsonValue& desc = json.set("light", JsonValue::object());
    desc.set("type", lightType(light.getType()));
    desc.set("color", color(light.getColor(), false));
    if (light.getType() != Light::Directional){
      desc.set("attenuation", light.getAttenuation());
      if (light.getRadius() > 0)
        desc.set("radius", light.getRadius());
    }
    if (light.getType() == Light::Spot)
      desc.set("cutoff", light.getCutoff());
    if (light.getCastShadows())
      desc.set("castShadows", true);
    if (light.getShadowBias() != Light::kDefaultShadowBias)
      desc.set("shadowBias", light.getShadowBias());
    if (light.getShadowNormalOffset() != Light::kDefaultShadowNormalOffset)
      desc.set("shadowNormalOffset", light.getShadowNormalOffset());
    if (light.getMobility() != Light::Movable)
      desc.set("mobility", light.getMobility() == Light::Static ? "static" : "mixed");
    if (light.getSourceRadius() != Light::defaultSourceRadius(light.getType()))
      desc.set("sourceRadius", light.getSourceRadius());
    if (light.getShadowMaskChannel() >= 0)
      desc.set("shadowMask", light.getShadowMaskChannel());
  }
  else if (!node->getCastShadows())
    json.set("castShadows", false);
  if (!node->isStatic())
    json.set("static", false);
  if (info->kind == NodeKind::Camera){
    JsonValue& desc = json.set("camera", JsonValue::object());
    desc.set("fov", tidy(info->camera.fov));
    desc.set("near", tidy(info->camera.nearDist));
    desc.set("far", tidy(info->camera.farDist));
    if (info->camera.start)
      desc.set("start", true);
  }
  if (info->kind == NodeKind::Model){
    //the places of the copy's meshes in the lightmaps, by their order (getLightmapModels)
    JsonValue places = JsonValue::array();
    std::vector<Model*> models = getLightmapModels(node);
    for (size_t i = 0; i < models.size(); ++i){
      int atlas = getLightmapIndex(models[i]);
      if (atlas < 0)
        continue;
      JsonValue place = JsonValue::object();
      place.set("mesh", (int)i);
      place.set("atlas", atlas);
      JsonValue scale = JsonValue::array();
      scale.append(models[i]->getLightmapScale().x);
      scale.append(models[i]->getLightmapScale().y);
      place.set("scale", scale);
      JsonValue offset = JsonValue::array();
      offset.append(models[i]->getLightmapOffset().x);
      offset.append(models[i]->getLightmapOffset().y);
      place.set("offset", offset);
      places.append(place);
    }
    if (places.size() > 0)
      json.set("lightmap", places);
  }
  if (!info->materials.empty()){
    JsonValue& materials = json.set("materials", JsonValue::array());
    for (const auto& entry : info->materials){
      JsonValue slot = JsonValue::object();
      slot.set("slot", entry.first);
      slot.set("material", entry.second->getName());
      materials.append(slot);
    }
  }
  if (!info->properties.empty()){
    JsonValue& properties = json.set("properties", JsonValue::object());
    for (const auto& property : info->properties)
      properties.set(property.first, property.second);
  }
  if (!info->script.empty())
    json.set("script", info->script);
  if (info->body.type != PhysicsBody::Type::None)
    json.set("body", bodyToJson(info->body));
  if (info->collider.shape != Collider::Shape::None)
    json.set("collider", colliderToJson(info->collider));
  //also one whose file isn't chosen yet
  JsonValue sound = soundToJson(info->sound);
  if (!info->sound.file.empty() || sound.getMembers().size() > 1)
    json.set("sound", sound);
  std::vector<SceneNode*> children = getChildren(node);
  if (!children.empty()){
    JsonValue& list = json.set("children", JsonValue::array());
    for (SceneNode* child : children)
      list.append(nodeToJson(child));
  }
  return json;
}

SceneNode* Level::nodeFromJson(const JsonValue& json, SceneNode* parent){
  std::string type = json["type"].getString();
  std::string name = json["name"].getString();
  SceneNode* node = nullptr;
  if (type == "model"){
    std::string error;
    node = addModel(json["model"].getString(), parent, &error);
    if (!node){
      mWarnings.push_back(error);
      //its children stay, below a plain node in its place
      node = addEmpty(name, parent);
    }
  }
  else if (type == "light"){
    const JsonValue& desc = json["light"];
    node = addLight(readLightType(desc["type"].getString()), parent);
    Light* light = getInfo(node)->light;
    light->setColor(readColor(desc["color"], light->getColor()));
    light->setAttenuation(desc["attenuation"].getFloat(light->getAttenuation()));
    light->setRadius(desc["radius"].getFloat(0));
    light->setCutoff(desc["cutoff"].getFloat(light->getCutoff()));
    light->setCastShadows(desc["castShadows"].getBool(false));
    light->setShadowBias(desc["shadowBias"].getFloat(Light::kDefaultShadowBias));
    light->setShadowNormalOffset(desc["shadowNormalOffset"].getFloat(Light::kDefaultShadowNormalOffset));
    std::string mobility = desc["mobility"].getString();
    light->setMobility(mobility == "static" ? Light::Static : mobility == "mixed" ? Light::Mixed : Light::Movable);
    light->setSourceRadius(desc["sourceRadius"].getFloat(Light::defaultSourceRadius(light->getType())));
    light->setShadowMaskChannel(desc["shadowMask"].getInt(-1));
  }
  else if (type == "camera"){
    const JsonValue& desc = json["camera"];
    node = addCamera(parent);
    CameraInfo& camera = getInfo(node)->camera;
    camera.fov = desc["fov"].getFloat(camera.fov);
    camera.nearDist = desc["near"].getFloat(camera.nearDist);
    camera.farDist = desc["far"].getFloat(camera.farDist);
    camera.start = desc["start"].getBool(false);
  }
  else
    node = addEmpty(name, parent);
  node->setName(name);
  if (type != "light")
    node->setCastShadows(json["castShadows"].getBool(true));
  node->setStatic(json["static"].getBool(true));
  getInfo(node)->type = json["objectType"].getString();
  NodePose pose;
  pose.translation = readVec3(json["translation"], pose.translation);
  const JsonValue& rotation = json["rotation"];
  if (rotation.isArray() && rotation.size() == 4)
    pose.rotation = Quaternion(rotation[0].getFloat(), rotation[1].getFloat(), rotation[2].getFloat(), rotation[3].getFloat()).normalized();
  pose.scale = readVec3(json["scale"], pose.scale);
  node->setTrafo(pose.toMatrix());
  if (type == "model" && json["lightmap"].isArray()){
    std::vector<Model*> models = getLightmapModels(node);
    for (const JsonValue& place : json["lightmap"].getElements()){
      int mesh = place["mesh"].getInt(-1);
      if (mesh < 0 || mesh >= (int)models.size()){
        mWarnings.push_back(name+": its model has no mesh "+std::to_string(mesh)+" for the lightmap");
        continue;
      }
      const JsonValue& scale = place["scale"];
      const JsonValue& offset = place["offset"];
      setLightmap(models[mesh], place["atlas"].getInt(-1), Vec2f(scale[0].getFloat(1), scale[1].getFloat(1)),
        Vec2f(offset[0].getFloat(0), offset[1].getFloat(0)));
    }
  }
  for (const JsonValue& slot : json["materials"].getElements()){
    Material* material = findMaterial(slot["material"].getString());
    if (!material){
      mWarnings.push_back(name+": the level has no material "+slot["material"].getString());
      continue;
    }
    assignMaterial(node, slot["slot"].getInt(-1), material);
  }
  for (const auto& property : json["properties"].getMembers()){
    //numbers and the like as their text
    std::string value = property.second.isString() ? property.second.getString() : property.second.write(0);
    setProperty(node, property.first, value);
  }
  getInfo(node)->script = json["script"].getString();
  getInfo(node)->body = bodyFromJson(json["body"]);
  getInfo(node)->collider = colliderFromJson(json["collider"]);
  getInfo(node)->sound = soundFromJson(json["sound"]);
  for (const JsonValue& child : json["children"].getElements())
    nodeFromJson(child, node);
  return node;
}

// --- physics ---

JsonValue Level::bodyToJson(const PhysicsBody& body){
  JsonValue json = JsonValue::object();
  for (const BodyName& entry : BODIES){
    if (entry.type == body.type)
      json.set("type", entry.name);
  }
  const PhysicsBody def;
  auto number = [&](const char* key, float value, float standard){
    if (value != standard)
      json.set(key, tidy(value));
  };
  //all of the bits: more than an int's
  if (body.layer != def.layer)
    json.set("layer", (double)body.layer);
  if (body.mask != def.mask)
    json.set("mask", (double)body.mask);
  number("friction", body.friction, def.friction);
  number("bounce", body.bounce, def.bounce);
  number("mass", body.mass, def.mass);
  number("gravityScale", body.gravityScale, def.gravityScale);
  number("linearDamp", body.linearDamp, def.linearDamp);
  number("angularDamp", body.angularDamp, def.angularDamp);
  if (body.lockRotation)
    json.set("lockRotation", true);
  if (body.continuous)
    json.set("continuous", true);
  if (body.ownCentre)
    json.set("centre", vec3(body.centre));
  number("maxSlope", body.maxSlope, def.maxSlope);
  number("snap", body.snap, def.snap);
  number("stepHeight", body.stepHeight, def.stepHeight);
  return json;
}

PhysicsBody Level::bodyFromJson(const JsonValue& json){
  PhysicsBody body;
  for (const BodyName& entry : BODIES){
    if (json["type"].getString() == entry.name)
      body.type = entry.type;
  }
  body.layer = (unsigned)json["layer"].getNumber(body.layer);
  body.mask = (unsigned)json["mask"].getNumber(body.mask);
  body.friction = json["friction"].getFloat(body.friction);
  body.bounce = json["bounce"].getFloat(body.bounce);
  body.mass = json["mass"].getFloat(body.mass);
  body.gravityScale = json["gravityScale"].getFloat(body.gravityScale);
  body.linearDamp = json["linearDamp"].getFloat(body.linearDamp);
  body.angularDamp = json["angularDamp"].getFloat(body.angularDamp);
  body.lockRotation = json["lockRotation"].getBool(false);
  body.continuous = json["continuous"].getBool(false);
  body.ownCentre = json["centre"].isArray();
  body.centre = readVec3(json["centre"], body.centre);
  body.maxSlope = json["maxSlope"].getFloat(body.maxSlope);
  body.snap = json["snap"].getFloat(body.snap);
  body.stepHeight = json["stepHeight"].getFloat(body.stepHeight);
  return body;
}

JsonValue Level::colliderToJson(const Collider& collider){
  JsonValue json = JsonValue::object();
  for (const ShapeName& entry : SHAPES){
    if (entry.shape == collider.shape)
      json.set("shape", entry.name);
  }
  switch (collider.shape){
    case Collider::Shape::Box:
      json.set("size", vec3(collider.size));
      break;
    case Collider::Shape::Sphere:
      json.set("radius", tidy(collider.radius));
      break;
    case Collider::Shape::Capsule:
    case Collider::Shape::Cylinder:
      json.set("radius", tidy(collider.radius));
      json.set("height", tidy(collider.height));
      break;
    case Collider::Shape::Hull:
    case Collider::Shape::Mesh:
      if (!collider.model.empty())
        json.set("model", collider.model);
      if (!collider.points.empty()){
        JsonValue& points = json.set("points", JsonValue::array());
        for (const Vec3f& point : collider.points)
          points.append(vec3(point));
      }
      break;
    default:
      break;
  }
  return json;
}

Collider Level::colliderFromJson(const JsonValue& json){
  Collider collider;
  for (const ShapeName& entry : SHAPES){
    if (json["shape"].getString() == entry.name)
      collider.shape = entry.shape;
  }
  collider.size = readVec3(json["size"], collider.size);
  collider.radius = json["radius"].getFloat(collider.radius);
  collider.height = json["height"].getFloat(collider.height);
  collider.model = json["model"].getString();
  for (const JsonValue& point : json["points"].getElements())
    collider.points.push_back(readVec3(point, Vec3f()));
  return collider;
}

// --- sounds ---

JsonValue Level::soundToJson(const SoundSource& sound){
  JsonValue json = JsonValue::object();
  json.set("file", sound.file);
  const SoundSource def;
  auto number = [&](const char* key, float value, float standard){
    if (value != standard)
      json.set(key, tidy(value));
  };
  if (sound.spatial)
    json.set("spatial", true);
  if (sound.group == AudioGroup::Music)
    json.set("group", "music");
  number("volumeDb", sound.volumeDb, def.volumeDb);
  number("pitch", sound.pitch, def.pitch);
  if (sound.loop)
    json.set("loop", true);
  if (sound.autoplay)
    json.set("autoplay", true);
  if (!sound.spatial)
    return json;
  for (const FalloffName& entry : FALLOFFS){
    if (entry.falloff == sound.falloff && sound.falloff != def.falloff)
      json.set("falloff", entry.name);
  }
  number("unitSize", sound.unitSize, def.unitSize);
  number("maxDb", sound.maxDb, def.maxDb);
  number("maxDistance", sound.maxDistance, def.maxDistance);
  number("panning", sound.panning, def.panning);
  number("filterDb", sound.filterDb, def.filterDb);
  number("filterCutoff", sound.filterCutoff, def.filterCutoff);
  return json;
}

SoundSource Level::soundFromJson(const JsonValue& json){
  SoundSource sound;
  sound.file = json["file"].getString();
  sound.spatial = json["spatial"].getBool(false);
  if (json["group"].getString() == "music")
    sound.group = AudioGroup::Music;
  sound.volumeDb = json["volumeDb"].getFloat(sound.volumeDb);
  sound.pitch = json["pitch"].getFloat(sound.pitch);
  sound.loop = json["loop"].getBool(false);
  sound.autoplay = json["autoplay"].getBool(false);
  for (const FalloffName& entry : FALLOFFS){
    if (json["falloff"].getString() == entry.name)
      sound.falloff = entry.falloff;
  }
  sound.unitSize = json["unitSize"].getFloat(sound.unitSize);
  sound.maxDb = json["maxDb"].getFloat(sound.maxDb);
  sound.maxDistance = json["maxDistance"].getFloat(sound.maxDistance);
  sound.panning = json["panning"].getFloat(sound.panning);
  sound.filterDb = json["filterDb"].getFloat(sound.filterDb);
  sound.filterCutoff = json["filterCutoff"].getFloat(sound.filterCutoff);
  return sound;
}

bool Level::getColliderPoints(const SceneNode* node, std::vector<Vec3f>& points, std::string* error){
  points.clear();
  const NodeInfo* info = getInfo(node);
  if (!info || (info->collider.shape != Collider::Shape::Hull && info->collider.shape != Collider::Shape::Mesh))
    return true;
  if (!info->collider.points.empty()){
    points = info->collider.points;
    return true;
  }
  const Matrix place(Matrix::Identity);
  if (!info->collider.model.empty()){
    ModelFile* model = loadModelFile(info->collider.model, error);
    if (!model)
      return false;
    addTriangles(nullptr, model->getRoot(), place, points);
  }
  else if (info->kind == NodeKind::Model)
    addTriangles(this, node, place, points);
  if (points.empty()){
    if (error)
      *error = "its collider has neither points nor a model with triangles";
    return false;
  }
  return true;
}

// --- lightmaps ---

bool Level::setLightmaps(const std::vector<std::string>& files){
  //the models keep their indices
  std::vector<std::pair<Model*, int>> places;
  for (SceneNode* node : getNodes()){
    for (Model* model : getLightmapModels(node)){
      int atlas = getLightmapIndex(model);
      if (atlas >= 0)
        places.emplace_back(model, atlas);
    }
  }
  mLightmapFiles.clear();
  mLightmaps.clear();
  bool all = true;
  for (const std::string& file : files){
    std::string name = slashes(file);
    mLightmapFiles.push_back(name);
    //read again, not shared: a new bake writes the same file
    std::unique_ptr<Image> image(ImageLoader::load(name.c_str()));
    if (!image){
      mWarnings.push_back("cannot load the lightmap "+name);
      all = false;
    }
    mLightmaps.push_back(std::make_shared<MaterialTexture>(std::move(image), name));
  }
  for (const auto& place : places){
    Model* model = place.first;
    model->setLightmap(getLightmap(place.second), model->getLightmapScale(), model->getLightmapOffset());
  }
  return all;
}

std::shared_ptr<MaterialTexture> Level::getLightmap(int index) const{
  if (index < 0 || index >= (int)mLightmaps.size())
    return nullptr;
  return mLightmaps[index];
}

void Level::clearLightmaps(){
  for (SceneNode* node : getNodes()){
    for (Model* model : getLightmapModels(node)){
      model->setLightmap(nullptr);
      model->setShadowMask(nullptr);
    }
  }
  mLightmapFiles.clear();
  mLightmaps.clear();
  mShadowMaskFiles.clear();
  mShadowMasks.clear();
}

bool Level::setShadowMasks(const std::vector<std::string>& files){
  mShadowMaskFiles.clear();
  mShadowMasks.clear();
  bool all = true;
  for (const std::string& file : files){
    std::string name = slashes(file);
    mShadowMaskFiles.push_back(name);
    //read again, not shared: a new bake writes the same file
    std::unique_ptr<Image> image(ImageLoader::load(name.c_str()));
    if (!image){
      mWarnings.push_back("cannot load the shadow mask "+name);
      all = false;
      mShadowMasks.push_back(nullptr);
      continue;
    }
    mShadowMasks.push_back(std::make_shared<MaterialTexture>(std::move(image), name));
  }
  for (SceneNode* node : getNodes()){
    for (Model* model : getLightmapModels(node))
      model->setShadowMask(getShadowMask(getLightmapIndex(model)));
  }
  return all;
}

std::shared_ptr<MaterialTexture> Level::getShadowMask(int index) const{
  if (index < 0 || index >= (int)mShadowMasks.size())
    return nullptr;
  return mShadowMasks[index];
}

bool Level::setLightmap(Model* model, int atlas, const Vec2f& scale, const Vec2f& offset){
  //the model copy it belongs to: the first level node above (or the node itself)
  const SceneNode* copy = model;
  while (copy && !isLevelNode(copy))
    copy = copy->getParent();
  const NodeInfo* info = copy ? getInfo(copy) : nullptr;
  if (!info || info->kind != NodeKind::Model)
    return false;
  if (atlas < 0 || atlas >= (int)mLightmaps.size()){
    model->setLightmap(nullptr);
    model->setShadowMask(nullptr);
    return atlas < 0;
  }
  model->setLightmap(mLightmaps[atlas], scale, offset);
  model->setShadowMask(getShadowMask(atlas));
  return true;
}

int Level::getLightmapIndex(const Model* model) const{
  if (!model || !model->getLightmap())
    return -1;
  for (size_t i = 0; i < mLightmaps.size(); ++i){
    if (mLightmaps[i] == model->getLightmap())
      return (int)i;
  }
  return -1;
}

bool Level::setLightProbes(const std::string& file){
  mLightProbesFile = slashes(file);
  mScene.setLightProbes(nullptr);
  if (mLightProbesFile.empty())
    return true;
  std::shared_ptr<LightProbeGrid> probes = std::make_shared<LightProbeGrid>();
  std::string error;
  if (!probes->load(mLightProbesFile, &error)){
    mWarnings.push_back("cannot load the light probes "+error);
    return false;
  }
  mScene.setLightProbes(probes);
  return true;
}

std::vector<Model*> Level::getLightmapModels(const SceneNode* copy) const{
  std::vector<Model*> models;
  const NodeInfo* info = getInfo(copy);
  if (!info || info->kind != NodeKind::Model)
    return models;
  std::vector<const SceneNode*> stack(1, copy);
  while (!stack.empty()){
    const SceneNode* node = stack.back();
    stack.pop_back();
    if (node->getType() == SceneNode::MESH)
      models.push_back(const_cast<Model*>(static_cast<const Model*>(node)));
    const std::vector<SceneNode*>& children = node->getChildren();
    for (auto it = children.rbegin(); it != children.rend(); ++it){
      if (!isLevelNode(*it))
        stack.push_back(*it);
    }
  }
  return models;
}

// --- nodes ---

void Level::addInfo(SceneNode* node, const NodeInfo& info){
  mInfos[node] = info;
}

SceneNode* Level::addModel(const std::string& file, SceneNode* parent, std::string* error){
  if (parent && !isLevelNode(parent))
    parent = nullptr;
  ModelFile* model = loadModelFile(file, error);
  if (!model)
    return nullptr;
  SceneNode* node = model->getRoot()->clone();
  std::string name = slashes(file);
  name = name.substr(name.find_last_of('/')+1);
  name = name.substr(0, name.find_last_of('.'));
  node->setName(name);
  NodeInfo info;
  info.kind = NodeKind::Model;
  info.model = slashes(file);
  addInfo(node, info);
  if (parent)
    parent->addChild(node);
  else
    mScene.addNode(node);
  return node;
}

SceneNode* Level::addScene(const std::string& file, SceneNode* parent, std::string* error){
  std::string path = slashes(file);
  std::unique_ptr<JsonValue>& nodes = mScenes[path];
  if (!nodes){
    std::string text;
    std::string reason;
    JsonValue json;
    if (!Assets::loadText(path, text))
      reason = "cannot read "+path;
    else if (!JsonValue::parse(text, json, &reason))
      reason = path+": "+reason;
    else if (json["format"].getString() != FORMAT || json["version"].getInt() > FILE_VERSION)
      reason = path+": not a level file of this version";
    if (!reason.empty()){
      mScenes.erase(path);
      if (error)
        *error = reason;
      return nullptr;
    }
    //its materials may have names that this level's have, too
    std::map<std::string, std::string> names;
    for (const JsonValue& entry : json["materials"].getElements()){
      Material* material = addMaterial(entry["name"].getString());
      std::string name = material->getName();
      materialFromJson(*material, entry);
      renameMaterial(material, name);
      names[entry["name"].getString()] = name;
    }
    nodes.reset(new JsonValue(JsonValue::array()));
    for (const JsonValue& node : json["nodes"].getElements())
      nodes->append(sceneNodeJson(node, names));
  }
  std::string name = path.substr(path.find_last_of('/')+1);
  SceneNode* root = addEmpty(name.substr(0, name.find_last_of('.')), parent);
  for (const JsonValue& node : nodes->getElements())
    nodeFromJson(node, root);
  updateLights();
  return root;
}

SceneNode* Level::addEmpty(const std::string& name, SceneNode* parent){
  if (parent && !isLevelNode(parent))
    parent = nullptr;
  SceneNode* node = new SceneNode(SceneNode::GROUP);
  node->setName(name);
  addInfo(node, NodeInfo());
  if (parent)
    parent->addChild(node);
  else
    mScene.addNode(node);
  return node;
}

SceneNode* Level::addLight(Light::Type type, SceneNode* parent){
  SceneNode* node = addEmpty(type == Light::Directional ? "Sun" : type == Light::Spot ? "Spot light" : "Light", parent);
  NodeInfo& info = mInfos[node];
  info.kind = NodeKind::Light;
  info.light = new Light(type, Vec3f());
  //a point light reaches about 20 units (a 1/(1+a*d*d) falloff to a twentieth)
  info.light->setAttenuation(type == Light::Directional ? 0.0f : 0.05f);
  info.light->setCutoff(30);
  mScene.addLight(info.light);
  updateLights();
  return node;
}

SceneNode* Level::addCamera(SceneNode* parent){
  SceneNode* node = addEmpty("Camera", parent);
  mInfos[node].kind = NodeKind::Camera;
  return node;
}

void Level::copyInfos(const SceneNode* original, SceneNode* copy){
  const NodeInfo* info = getInfo(original);
  if (!info)
    return;
  NodeInfo copied = *info;
  //the level keeps one start camera
  copied.camera.start = false;
  if (info->light){
    copied.light = new Light(*info->light);
    mScene.addLight(copied.light);
  }
  addInfo(copy, copied);
  //the children were copied in their order
  const std::vector<SceneNode*>& from = original->getChildren();
  const std::vector<SceneNode*>& to = copy->getChildren();
  for (size_t i = 0; i < from.size() && i < to.size(); ++i)
    copyInfos(from[i], to[i]);
}

SceneNode* Level::duplicate(SceneNode* node){
  if (!isLevelNode(node))
    return nullptr;
  SceneNode* copy = node->clone();
  copy->setName(node->getName());
  copyInfos(node, copy);
  //right after the original
  SceneNode* parent = node->getParent();
  SceneNode* next = nullptr;
  std::vector<SceneNode*> siblings = getChildren(parent);
  auto found = std::find(siblings.begin(), siblings.end(), node);
  if (found != siblings.end() && found+1 != siblings.end())
    next = *(found+1);
  if (parent)
    parent->insertChild(copy, next);
  else
    mScene.insertNode(copy, next);
  updateLights();
  return copy;
}

void Level::forget(SceneNode* node){
  auto found = mInfos.find(node);
  if (found == mInfos.end())
    return;
  if (found->second.light){
    std::vector<Light*>& lights = mScene.getLights();
    lights.erase(std::remove(lights.begin(), lights.end(), found->second.light), lights.end());
    delete found->second.light;
  }
  mInfos.erase(found);
  for (SceneNode* child : node->getChildren())
    forget(child);
}

void Level::remove(SceneNode* node){
  if (!isLevelNode(node))
    return;
  forget(node);
  if (node->getParent())
    node->getParent()->removeChild(node);
  else
    mScene.removeNode(node);
  delete node;
}

bool Level::setParent(SceneNode* node, SceneNode* parent){
  if (!isLevelNode(node) || (parent && !isLevelNode(parent)))
    return false;
  for (SceneNode* p = parent; p; p = p->getParent()){
    if (p == node)
      return false;
  }
  if (node->getParent() == parent)
    return true;
  //it stays where it is
  Matrix world = node->getWorldTrafo();
  Matrix parentWorld = parent ? parent->getWorldTrafo() : Matrix(Matrix::Identity);
  if (node->getParent())
    node->getParent()->removeChild(node);
  else
    mScene.removeNode(node);
  if (parent)
    parent->addChild(node);
  else
    mScene.addNode(node);
  node->setTrafo(parentWorld.inverse()*world);
  return true;
}

bool Level::moveBefore(SceneNode* node, SceneNode* sibling){
  if (!isLevelNode(node) || node == sibling)
    return false;
  if (sibling && sibling->getParent() != node->getParent())
    return false;
  SceneNode* parent = node->getParent();
  if (parent){
    parent->removeChild(node);
    parent->insertChild(node, sibling);
  }
  else{
    mScene.removeNode(node);
    mScene.insertNode(node, sibling);
  }
  return true;
}

Level::NodeInfo* Level::getInfo(const SceneNode* node){
  auto found = mInfos.find(node);
  return found == mInfos.end() ? nullptr : &found->second;
}

const Level::NodeInfo* Level::getInfo(const SceneNode* node) const{
  auto found = mInfos.find(node);
  return found == mInfos.end() ? nullptr : &found->second;
}

std::vector<SceneNode*> Level::getChildren(const SceneNode* node) const{
  std::vector<SceneNode*> children;
  if (node){
    for (SceneNode* child : node->getChildren()){
      if (isLevelNode(child))
        children.push_back(child);
    }
  }
  else{
    for (SceneNode* child : mScene.getNodes()){
      if (isLevelNode(child))
        children.push_back(child);
    }
  }
  return children;
}

SceneNode* Level::pick(const Ray& ray) const{
  SceneNode* node = mScene.pickNodeModel(ray);
  while (node && !isLevelNode(node))
    node = node->getParent();
  return node;
}

void Level::updateLights(){
  for (const auto& entry : mInfos){
    Light* light = entry.second.light;
    if (!light)
      continue;
    Matrix world = entry.first->getWorldTrafo();
    Vec3f position = world.getTranslation();
    Vec4f back = world*Vec4f(0, 0, 1, 0);
    Vec3f toLight = Vec3f(back.x, back.y, back.z);
    if (toLight.length() > 0)
      toLight = toLight.normalized();
    else
      toLight = Vec3f(0, 0, 1);
    if (light->getType() == Light::Directional)
      light->setPosition(Vec4f(toLight.x, toLight.y, toLight.z, 0));
    else
      light->setPosition(Vec4f(position.x, position.y, position.z, 1));
    light->setDirection(toLight*-1);
  }
}

std::string Level::getProperty(const SceneNode* node, const std::string& key, const std::string& def) const{
  const NodeInfo* info = getInfo(node);
  if (info){
    for (const auto& property : info->properties){
      if (property.first == key)
        return property.second;
    }
  }
  return def;
}

void Level::setProperty(SceneNode* node, const std::string& key, const std::string& value){
  NodeInfo* info = getInfo(node);
  if (!info)
    return;
  for (auto& property : info->properties){
    if (property.first == key){
      property.second = value;
      return;
    }
  }
  info->properties.emplace_back(key, value);
}

SceneNode* Level::findNode(const std::string& name) const{
  std::vector<SceneNode*> open = getChildren(nullptr);
  //depth first, in their order
  std::reverse(open.begin(), open.end());
  while (!open.empty()){
    SceneNode* node = open.back();
    open.pop_back();
    if (node->getName() == name)
      return node;
    std::vector<SceneNode*> children = getChildren(node);
    open.insert(open.end(), children.rbegin(), children.rend());
  }
  return nullptr;
}

std::vector<SceneNode*> Level::getNodes() const{
  std::vector<SceneNode*> nodes;
  std::vector<SceneNode*> open = getChildren(nullptr);
  //depth first, in their order
  std::reverse(open.begin(), open.end());
  while (!open.empty()){
    SceneNode* node = open.back();
    open.pop_back();
    nodes.push_back(node);
    std::vector<SceneNode*> children = getChildren(node);
    open.insert(open.end(), children.rbegin(), children.rend());
  }
  return nodes;
}

// --- cameras ---

std::vector<SceneNode*> Level::getCameras() const{
  std::vector<SceneNode*> cameras;
  for (SceneNode* node : getNodes()){
    if (getInfo(node)->kind == NodeKind::Camera)
      cameras.push_back(node);
  }
  return cameras;
}

SceneNode* Level::getStartCamera() const{
  std::vector<SceneNode*> cameras = getCameras();
  for (SceneNode* node : cameras){
    if (getInfo(node)->camera.start)
      return node;
  }
  return cameras.empty() ? nullptr : cameras.front();
}

void Level::setStartCamera(SceneNode* node){
  for (auto& entry : mInfos)
    entry.second.camera.start = entry.first == node && entry.second.kind == NodeKind::Camera;
}

bool Level::applyCamera(const SceneNode* node, Camera& camera, float aspect) const{
  const NodeInfo* info = getInfo(node);
  if (!info || info->kind != NodeKind::Camera)
    return false;
  Matrix world = node->getWorldTrafo();
  Vec3f eye = world.getTranslation();
  Vec4f forward = world*Vec4f(0, 0, -1, 0);
  Vec4f up = world*Vec4f(0, 1, 0, 0);
  Vec3f look(forward.x, forward.y, forward.z);
  Vec3f upDir(up.x, up.y, up.z);
  //a node scaled to nothing still looks somewhere
  if (look.length() < 1e-6f)
    look = Vec3f(0, 0, -1);
  if (upDir.length() < 1e-6f)
    upDir = Vec3f(0, 1, 0);
  camera.project(info->camera.fov, aspect > 0 ? aspect : 1, info->camera.nearDist, info->camera.farDist);
  camera.lookAt(eye, eye+look.normalized(), upDir.normalized());
  return true;
}

// --- game objects ---

void Level::setObjectType(SceneNode* node, const std::string& type){
  NodeInfo* info = getInfo(node);
  if (info)
    info->type = type;
}

std::string Level::getObjectType(const SceneNode* node) const{
  const NodeInfo* info = getInfo(node);
  return info ? info->type : std::string();
}

std::vector<SceneNode*> Level::findObjects(const std::string& type) const{
  std::vector<SceneNode*> objects;
  if (type.empty())
    return objects;
  for (SceneNode* node : getNodes()){
    if (getInfo(node)->type == type)
      objects.push_back(node);
  }
  return objects;
}

// --- models ---

ModelFile* Level::loadModelFile(const std::string& file, std::string* error){
  std::string name = slashes(file);
  auto found = mModelFiles.find(name);
  if (found != mModelFiles.end())
    return found->second.get();
  std::string loadError;
  std::unique_ptr<ModelFile> model = ModelFile::load(name, &loadError);
  if (!model){
    if (error)
      *error = "cannot load "+name+": "+loadError;
    return nullptr;
  }
  //the materials as in the file, and their textures under their names
  std::vector<Material*> slots = getMaterialSlots(*model);
  for (size_t i = 0; i < slots.size(); ++i){
    mOriginals[slots[i]].reset(new Material(*slots[i]));
    for (int kind = 0; kind < NUM_TEXTURE_KINDS; ++kind){
      std::shared_ptr<MaterialTexture> texture = getTexture(*slots[i], kind);
      if (texture && getTextureName(texture.get()).empty())
        mTextures.emplace_back(name+"#"+std::to_string(i)+"."+TEXTURE_KINDS[kind], texture);
    }
  }
  ModelFile* result = model.get();
  mModelFiles[name] = std::move(model);
  return result;
}

ModelFile* Level::getModelFile(const SceneNode* node) const{
  const NodeInfo* info = getInfo(node);
  if (!info || info->kind != NodeKind::Model)
    return nullptr;
  auto found = mModelFiles.find(info->model);
  return found == mModelFiles.end() ? nullptr : found->second.get();
}

std::vector<Material*> Level::getMaterialSlots(const ModelFile& file){
  std::vector<Material*> slots;
  for (const std::unique_ptr<Mesh>& mesh : file.getMeshes()){
    for (Material* material : mesh->getMaterials()){
      if (material && std::find(slots.begin(), slots.end(), material) == slots.end())
        slots.push_back(material);
    }
  }
  return slots;
}

const Material* Level::getOriginal(const Material* material) const{
  auto found = mOriginals.find(material);
  return found == mOriginals.end() ? nullptr : found->second.get();
}

// --- materials ---

Material* Level::addMaterial(const std::string& name, const Material* copyOf){
  Material* material = copyOf ? new Material(*copyOf) : new Material(name);
  if (!copyOf)
    material->setShading(Material::Shading::MetallicRoughness);
  mMaterials.emplace_back(material);
  renameMaterial(material, name);
  return material;
}

std::string Level::renameMaterial(Material* material, const std::string& name){
  std::string base = name.empty() ? "Material" : name;
  std::string unique = base;
  for (int n = 2; ; ++n){
    Material* other = findMaterial(unique);
    if (!other || other == material)
      break;
    unique = base+" "+std::to_string(n);
  }
  material->setName(unique);
  return unique;
}

void Level::removeMaterial(Material* material){
  for (auto& entry : mInfos){
    NodeInfo& info = entry.second;
    for (auto it = info.materials.begin(); it != info.materials.end();){
      if (it->second == material){
        int slot = it->first;
        ++it;
        assignMaterial(const_cast<SceneNode*>(entry.first), slot, nullptr);
      }
      else
        ++it;
    }
  }
  mMaterials.erase(std::remove_if(mMaterials.begin(), mMaterials.end(),
    [material](const std::unique_ptr<Material>& m){return m.get() == material;}), mMaterials.end());
}

Material* Level::findMaterial(const std::string& name) const{
  for (const std::unique_ptr<Material>& material : mMaterials){
    if (material->getName() == name)
      return material.get();
  }
  return nullptr;
}

void Level::applyMaterials(SceneNode* node, const NodeInfo& info){
  ModelFile* file = getModelFile(node);
  if (!file)
    return;
  std::vector<Material*> slots = getMaterialSlots(*file);
  forModels(*this, node, true, [&](Model* model){
    if (!model->getMesh())
      return;
    const std::vector<Material*>& own = model->getMesh()->getMaterials();
    for (size_t i = 0; i < own.size(); ++i){
      Material* replacement = nullptr;
      auto slot = std::find(slots.begin(), slots.end(), own[i]);
      if (slot != slots.end()){
        auto assigned = info.materials.find((int)(slot-slots.begin()));
        if (assigned != info.materials.end())
          replacement = assigned->second;
      }
      model->setMaterial((int)i, replacement);
    }
  });
}

void Level::assignMaterial(SceneNode* node, int slot, Material* material){
  NodeInfo* info = getInfo(node);
  ModelFile* file = getModelFile(node);
  if (!info || !file || slot < 0 || slot >= (int)getMaterialSlots(*file).size())
    return;
  if (material)
    info->materials[slot] = material;
  else
    info->materials.erase(slot);
  applyMaterials(node, *info);
}

Material* Level::getMaterial(const SceneNode* node, int slot) const{
  const NodeInfo* info = getInfo(node);
  ModelFile* file = getModelFile(node);
  if (!info || !file)
    return nullptr;
  std::vector<Material*> slots = getMaterialSlots(*file);
  if (slot < 0 || slot >= (int)slots.size())
    return nullptr;
  auto assigned = info->materials.find(slot);
  return assigned != info->materials.end() ? assigned->second : slots[slot];
}

// --- textures ---

std::shared_ptr<MaterialTexture> Level::loadTexture(const std::string& file, std::string* error){
  std::string name = slashes(file);
  for (const auto& entry : mTextures){
    if (entry.first == name)
      return entry.second;
  }
  //a model's texture: loading the model registers it
  size_t hash = name.find('#');
  if (hash != std::string::npos){
    if (!loadModelFile(name.substr(0, hash), error))
      return nullptr;
    for (const auto& entry : mTextures){
      if (entry.first == name)
        return entry.second;
    }
    if (error)
      *error = name.substr(0, hash)+" has no texture "+name.substr(hash+1);
    return nullptr;
  }
  //shared with model files and other levels that use the image
  std::shared_ptr<MaterialTexture> texture = MaterialTexture::findShared(name);
  if (!texture){
    std::unique_ptr<Image> image(ImageLoader::load(name.c_str()));
    if (!image){
      if (error)
        *error = "cannot load the image "+name;
      return nullptr;
    }
    texture = MaterialTexture::addShared(name, std::move(image));
  }
  mTextures.emplace_back(name, texture);
  return texture;
}

std::string Level::getTextureName(const MaterialTexture* texture) const{
  for (const auto& entry : mTextures){
    if (entry.second.get() == texture)
      return entry.first;
  }
  return "";
}

JsonValue Level::materialToJson(const Material& material, const Material* base) const{
  JsonValue json = JsonValue::object();
  json.set("name", material.getName());
  bool pbr = material.isMetallicRoughness();
  json.set("shading", pbr ? "metallicRoughness" : "phong");
  Color diffuse = material.getDiffuse();
  diffuse.a = material.getOpacity();
  json.set(pbr ? "baseColor" : "diffuse", color(diffuse, true));
  //both shadings light with it (the light from everywhere)
  json.set("ambient", color(material.getAmbient(), false));
  if (pbr){
    json.set("metallic", material.getMetallic());
    json.set("roughness", material.getRoughness());
    if (material.getDiffuseModel() != Material::DiffuseModel::Lambert || (base && base->getDiffuseModel() != material.getDiffuseModel()))
      json.set("diffuseModel", material.getDiffuseModel() == Material::DiffuseModel::Burley ? "burley" : "lambert");
    json.set("emissive", color(material.getEmissive(), false));
    json.set("emissiveStrength", material.getEmissiveStrength());
    json.set("normalScale", material.getNormalScale());
    json.set("occlusionStrength", material.getOcclusionStrength());
  }
  else{
    json.set("specular", color(material.getSpecular(), false));
    json.set("shininess", material.getPower());
  }
  json.set("alphaMode", alphaMode(material.getAlphaMode()));
  if (material.getAlphaMode() == Material::AlphaMode::Mask)
    json.set("alphaCutoff", material.getAlphaCutoff());
  json.set("doubleSided", material.isDoubleSided());
  JsonValue textures = JsonValue::object();
  for (int kind = 0; kind < NUM_TEXTURE_KINDS; ++kind){
    std::shared_ptr<MaterialTexture> texture = getTexture(material, kind);
    if (base && texture == getTexture(*base, kind))
      continue;
    if (!texture){
      //taken away: none
      if (base)
        textures.set(TEXTURE_KINDS[kind], "");
      continue;
    }
    std::string name = getTextureName(texture.get());
    if (!name.empty())
      textures.set(TEXTURE_KINDS[kind], name);
  }
  if (textures.size() > 0)
    json.set("textures", textures);
  return json;
}

void Level::materialFromJson(Material& material, const JsonValue& json){
  if (json.has("shading"))
    material.setShading(json["shading"].getString() == "phong" ? Material::Shading::Phong : Material::Shading::MetallicRoughness);
  const JsonValue& diffuse = json.has("baseColor") ? json["baseColor"] : json["diffuse"];
  if (diffuse.isArray()){
    Color c = material.getDiffuse();
    c.a = material.getOpacity();
    c = readColor(diffuse, c);
    material.setOpacity(c.a);
    c.a = 1;
    material.setDiffuse(c);
  }
  material.setMetallic(json["metallic"].getFloat(material.getMetallic()));
  material.setRoughness(json["roughness"].getFloat(material.getRoughness()));
  if (json.has("diffuseModel"))
    material.setDiffuseModel(json["diffuseModel"].getString() == "burley" ? Material::DiffuseModel::Burley : Material::DiffuseModel::Lambert);
  material.setEmissive(readColor(json["emissive"], material.getEmissive()));
  material.setEmissiveStrength(json["emissiveStrength"].getFloat(material.getEmissiveStrength()));
  material.setNormalScale(json["normalScale"].getFloat(material.getNormalScale()));
  material.setOcclusionStrength(json["occlusionStrength"].getFloat(material.getOcclusionStrength()));
  material.setAmbient(readColor(json["ambient"], material.getAmbient()));
  material.setSpecular(readColor(json["specular"], material.getSpecular()));
  material.setPower(json["shininess"].getFloat(material.getPower()));
  if (json.has("alphaMode"))
    material.setAlphaMode(readAlphaMode(json["alphaMode"].getString(), material.getAlphaMode()));
  material.setAlphaCutoff(json["alphaCutoff"].getFloat(material.getAlphaCutoff()));
  material.setDoubleSided(json["doubleSided"].getBool(material.isDoubleSided()));
  const JsonValue& textures = json["textures"];
  for (int kind = 0; kind < NUM_TEXTURE_KINDS; ++kind){
    if (!textures.has(TEXTURE_KINDS[kind]))
      continue;
    std::string name = textures[TEXTURE_KINDS[kind]].getString();
    if (name.empty()){
      setTexture(material, kind, nullptr);
      continue;
    }
    std::string error;
    std::shared_ptr<MaterialTexture> texture = loadTexture(name, &error);
    if (!texture)
      mWarnings.push_back(material.getName()+": "+error);
    else
      setTexture(material, kind, texture);
  }
}
