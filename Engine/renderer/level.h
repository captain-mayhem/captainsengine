#ifndef CGE_LEVEL_H
#define CGE_LEVEL_H

#include <cge_export.h>

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "light.h"
#include "scene.h"
#include "../audio/soundsource.h"
#include "../physics/bodies.h"

namespace CGE{

class Camera;
class JsonValue;
class Material;
class MaterialTexture;
class Model;
class ModelFile;
class Ray;
class SceneNode;

//! A level: copies of models placed in a scene, with lights, marker nodes, materials and the game's data
/*! Kept as a JSON file (see save) that the editor writes and a game loads
    on any platform (the file and the models and textures it names are
    assets, see Assets; their paths are relative to the assets' root, as a
    game loads them).

    The level's nodes are nodes of its scene (getScene): the top ones are
    the scene's nodes, the others children of level nodes. There are three
    kinds (NodeKind): copies of a model file's root (ModelFile, .gltf, .glb, .fbx,
    .obj), plain nodes that group others or mark places, and lights, whose
    lights are the scene's (placed by updateLights). Every level node has
    its name, its transformation and the game's properties (keys and
    values) and a script (the path of a .lua file, an asset, that Game runs;
    the level has one too). A model's own nodes below its copy aren't level nodes; level
    nodes added below a model come after them.

    Shadows: a light may cast them (Light::setCastShadows, with its bias
    and normal offset), and a node may leave itself and its children out of
    them (SceneNode::setCastShadows); both are saved.

    Lightmaps: the level may have lightmaps (RGBM images, renderer/lightmap.h,
    setLightmaps), and the meshes of its model copies a place in one of them
    (setLightmap; the copy's Model nodes, Model::setLightmap). A light's
    mobility (Light::setMobility) says whether it is in them. All three are
    saved. A level without lightmaps draws as before.

    The sky light (setSkyLight): the light from everywhere, in place of the
    materials' ambient colours. The light baker takes it as the light of
    the sky. Light probes (setLightProbes), baked with the lightmaps, light
    the models that aren't lightmapped (what moves), in place of the sky
    light and the static lights. Both are the scene's, and saved.

    The environment (setEnvironment): the background (a colour, a sky or a
    panorama), the sky's share of the light from everywhere, tone mapping
    and fog. It is the scene's, and saved. A level without one is drawn as
    it is, or by Game with the project's (ProjectSettings::environment).

    Materials: the materials of a model file are shared by its copies;
    changes to them are saved as the model's materials. The level also has
    materials of its own (addMaterial), which a model's copy draws in place
    of one of the file's (assignMaterial, Model::setMaterial). Textures are
    image files (loadTexture), or the textures of a model file's materials,
    named "<model file>#<material slot>.<kind>" (kind: baseColor,
    metallicRoughness, normal, occlusion, emissive).

    The scene may hold other nodes too (e.g. an old scene file's models);
    the level leaves them alone.

    Cameras are level nodes too (NodeKind::Camera): the node's place and
    turn (looking along its -z axis, up along its y axis) with a field of
    view and the near and far planes; applyCamera sets a Camera from one,
    and getStartCamera is the one a game starts with.

    Game objects: a level node (a plain node or a copy of a model) may be an
    object of a type the game defines (setObjectType, ObjectTypes), e.g. a
    player's start, a trigger or a door, with the type's properties among
    its properties. The level keeps the type's name; the types themselves
    are in a file the level names (getTypesFile), which the editor reads.

    Physics: a level node may be a body (NodeInfo::body) and may have a
    collider (NodeInfo::collider), a shape around the node's origin that
    moves and is scaled with it. A collider belongs to the nearest node at
    or above it that is a body; without one it stands still by itself, like
    a static body. The level only keeps them; Game simulates them.

    Sounds: a level node may have a sound (NodeInfo::sound), at the node's
    place or without one (music). Game plays them. */
class CGE_API Level{
public:
  enum class NodeKind{
    //! a plain node: a group or a marker
    Empty,
    //! a copy of a model file's root
    Model,
    //! a light, at the node's place, shining along the node's -z axis
    Light,
    //! a camera, at the node's place, looking along the node's -z axis
    Camera,
  };
  //! a camera node's projection
  struct CameraInfo{
    //! the vertical field of view in degrees
    float fov = 60;
    float nearDist = 0.1f;
    float farDist = 1000;
    //! the camera a game starts with (getStartCamera)
    bool start = false;
  };
  //! what the level keeps of one of its nodes
  struct NodeInfo{
    NodeKind kind = NodeKind::Empty;
    //! Model: the model file, as given to addModel
    std::string model;
    //! Light: the light, one of the scene's lights
    CGE::Light* light = nullptr;
    //! Camera: its projection
    CameraInfo camera;
    //! the game object type (see ObjectTypes); empty for none
    std::string type;
    //! Model: the level's materials it draws in place of the file's, by material slot (getMaterialSlots)
    std::map<int, Material*> materials;
    //! the game's data, in their order
    std::vector<std::pair<std::string, std::string>> properties;
    //! the node's logic: the path of its .lua file (an asset), which Game runs; empty for none
    std::string script;
    //! how the node takes part in the physics
    PhysicsBody body;
    //! what bodies collide with there
    Collider collider;
    //! what is heard there; without a file: nothing
    SoundSource sound;
  };
  //! the version save writes; load reads it and the ones before
  /*! 3: lightmaps (2026-12-20); 4: bodies and colliders (2026-12-26);
      5: the environment (2026-12-26); 6: sounds (2026-12-27). */
  static constexpr int FILE_VERSION = 6;

  Level();
  ~Level();
  Level(const Level&) = delete;
  Level& operator=(const Level&) = delete;

  //! the scene with the level's nodes and lights, drawn e.g. with ForwardRenderer
  Scene& getScene() {return mScene;}

  //! reads a level file (an asset) in place of the level's nodes and materials
  /*! False if the file can't be read or isn't a level. Models and textures
      that can't be loaded are left out, each with a warning (getWarnings). */
  bool load(const std::string& path, std::string* error = nullptr);
  //! writes the level as JSON into a file; false (with the reason) if it can't
  bool save(const std::string& path, std::string* error = nullptr) const;
  //! the level as a JSON document, as save writes it
  JsonValue toJson() const;
  //! the level from a JSON document, in place of its nodes and materials; false if it isn't a level
  bool fromJson(const JsonValue& json, std::string* error = nullptr);
  //! the level's own logic: the path of its .lua file (see NodeInfo::script)
  const std::string& getScript() const {return mScript;}
  void setScript(const std::string& script) {mScript = script;}
  //! what the last load or fromJson left out
  const std::vector<std::string>& getWarnings() const {return mWarnings;}
  //! removes the level's nodes, lights and materials, and undoes the changes to the models' materials
  /*! The model files and textures stay loaded for the next level. */
  void clear();

  //! adds a copy of a model file's root (loaded once, loadModelFile) below parent (nullptr: at the top)
  /*! Named after the file; nullptr if it can't be loaded. */
  SceneNode* addModel(const std::string& file, SceneNode* parent = nullptr, std::string* error = nullptr);
  //! adds the nodes of another level file (an asset, read once) below a new plain node named after the file
  /*! With the materials of its own that they draw; their scripts and
      properties stay. What belongs to the whole level isn't taken over: its
      script, sky light, environment, lightmaps and probes, and its changes to the models'
      materials. No camera of it is the start camera, and its lights are
      real-time ones. nullptr if it can't be read. */
  SceneNode* addScene(const std::string& file, SceneNode* parent = nullptr, std::string* error = nullptr);
  //! adds a plain node
  SceneNode* addEmpty(const std::string& name, SceneNode* parent = nullptr);
  //! adds a light (white; a point light reaching about 20 units, a spot light of 30 degrees)
  SceneNode* addLight(Light::Type type, SceneNode* parent = nullptr);
  //! adds a camera (60 degrees, from 0.1 to 1000 units); the level's first one is its start camera
  SceneNode* addCamera(SceneNode* parent = nullptr);
  //! a copy of a level node with its level nodes below it, next to it (with the same parent)
  SceneNode* duplicate(SceneNode* node);
  //! removes a level node with the nodes below it, and deletes them
  void remove(SceneNode* node);
  //! moves a level node below another (nullptr: to the top); it stays where it is in the world
  /*! False if parent isn't a level node or is the node or below it. */
  bool setParent(SceneNode* node, SceneNode* parent);
  //! moves a level node in its parent's order (or the top's) before another of its siblings (nullptr: to the end)
  bool moveBefore(SceneNode* node, SceneNode* sibling);
  bool isLevelNode(const SceneNode* node) const {return mInfos.find(node) != mInfos.end();}
  //! nullptr for nodes that aren't the level's
  NodeInfo* getInfo(const SceneNode* node);
  const NodeInfo* getInfo(const SceneNode* node) const;
  //! the level nodes right below a node in their order; nullptr: the top ones
  std::vector<SceneNode*> getChildren(const SceneNode* node) const;
  //! the level node nearest the camera on a ray (in the scene's space): the one whose model is hit, or above it
  SceneNode* pick(const Ray& ray) const;
  //! moves the scene's lights to their nodes, after the nodes moved
  void updateLights();
  //! a key's value of a level node's properties; def if it hasn't the key
  std::string getProperty(const SceneNode* node, const std::string& key, const std::string& def = "") const;
  //! sets a key's value of a level node's properties, after the others if it is new
  void setProperty(SceneNode* node, const std::string& key, const std::string& value);
  //! the level node of that name (the first one, depth first); nullptr if none
  SceneNode* findNode(const std::string& name) const;
  //! all level nodes, depth first, in their order
  std::vector<SceneNode*> getNodes() const;

  // --- lightmaps ---
  //! the level's lightmaps: RGBM image files (assets), read now, in place of the ones before
  /*! The Model nodes keep their places (setLightmap) by the index of their
      lightmap. Files that can't be read are left out (a warning, getWarnings);
      their models draw without. False if one couldn't be read. */
  bool setLightmaps(const std::vector<std::string>& files);
  //! the lightmaps' files, as setLightmaps was given them
  const std::vector<std::string>& getLightmapFiles() const {return mLightmapFiles;}
  //! the lightmap of an index (without an image if its file couldn't be read); nullptr if there's none
  std::shared_ptr<MaterialTexture> getLightmap(int index) const;
  //! the level has no lightmaps (nor shadow masks) any more, and its models no places in them
  void clearLightmaps();
  //! a Model node of a model copy (the copy or a node of its model below it) draws its light from a lightmap
  /*! atlas: the lightmap's index (setLightmaps); -1: none. scale and
      offset: the place of the mesh's lightmap coordinates in it. False if
      model isn't in a model copy of the level. */
  bool setLightmap(Model* model, int atlas, const Vec2f& scale = Vec2f(1, 1), const Vec2f& offset = Vec2f(0, 0));
  //! the index of the lightmap a Model node draws its light from; -1 for none
  int getLightmapIndex(const Model* model) const;
  //! the Model nodes of a model copy that may have a place in a lightmap: the copy's own nodes, depth first, without level nodes below
  std::vector<Model*> getLightmapModels(const SceneNode* copy) const;
  //! the level's shadow masks: RGBA image files (assets), one per lightmap by its index, read now, in place of the ones before
  /*! The mixed lights' baked shadows (Light::setShadowMaskChannel). A
      Model node with a place in lightmap i draws with shadow mask i
      (Model::setShadowMask). Files that can't be read are left out (a
      warning); their models draw without. Empty: none. False if one
      couldn't be read. */
  bool setShadowMasks(const std::vector<std::string>& files);
  //! the shadow masks' files, as setShadowMasks was given them
  const std::vector<std::string>& getShadowMaskFiles() const {return mShadowMaskFiles;}
  //! the shadow mask of a lightmap's index; nullptr if there's none
  std::shared_ptr<MaterialTexture> getShadowMask(int index) const;

  // --- the sky light and light probes ---
  //! the light from everywhere (Scene::setSkyLight): an sRGB colour times a strength; 0 (the default): none
  void setSkyLight(const Color& color, float strength) {mScene.setSkyLight(color, strength);}
  const Color& getSkyColor() const {return mScene.getSkyColor();}
  float getSkyStrength() const {return mScene.getSkyStrength();}
  //! the level's light probes: a file (an asset, LightProbeGrid), read now, in place of the ones before; empty: none
  /*! False if it can't be read: a warning (getWarnings), and the level
      draws without but keeps the name. */
  bool setLightProbes(const std::string& file);
  //! the light probes' file, as setLightProbes was given it
  const std::string& getLightProbesFile() const {return mLightProbesFile;}

  //! the look around the level (Scene::setEnvironment); false if its panorama can't be read: a warning (getWarnings)
  bool setEnvironment(const Environment& environment);
  const Environment& getEnvironment() const {return mScene.getEnvironment();}

  // --- cameras ---
  //! the camera nodes, depth first
  std::vector<SceneNode*> getCameras() const;
  //! the camera a game starts with: the one marked so, else the first; nullptr if there's none
  SceneNode* getStartCamera() const;
  //! marks a camera node as the start camera (and no other); nullptr: none is marked
  void setStartCamera(SceneNode* node);
  //! sets a camera to a camera node's place, turn and projection (for a view of width/height aspect); false if it isn't a camera node
  bool applyCamera(const SceneNode* node, Camera& camera, float aspect) const;

  // --- game objects ---
  //! makes a level node an object of a game's type (empty: of none); see ObjectTypes::apply for the defaults
  void setObjectType(SceneNode* node, const std::string& type);
  //! a level node's object type; empty for none
  std::string getObjectType(const SceneNode* node) const;
  //! the level nodes of an object type, depth first
  std::vector<SceneNode*> findObjects(const std::string& type) const;
  //! the object types file (an asset, see ObjectTypes::load) that the level's objects are of; empty for none
  const std::string& getTypesFile() const {return mTypesFile;}
  void setTypesFile(const std::string& file) {mTypesFile = file;}

  // --- physics ---
  //! the points of a level node's Hull or Mesh collider, in the node's space: its own, or its model's triangles (three points each)
  /*! The model is Collider::model, or the node's own (without the level
      nodes below it). Empty for the other shapes. False (with the reason)
      if there are none. */
  bool getColliderPoints(const SceneNode* node, std::vector<Vec3f>& points, std::string* error = nullptr);
  //! a node's "body" in a level file: its type, and what differs from a new one's
  static JsonValue bodyToJson(const PhysicsBody& body);
  //! a node's "collider" in a level file: its shape, and what belongs to it
  static JsonValue colliderToJson(const Collider& collider);
  static PhysicsBody bodyFromJson(const JsonValue& json);
  static Collider colliderFromJson(const JsonValue& json);
  //! a node's "sound" in a level file: its file, and what differs from a new one's
  static JsonValue soundToJson(const SoundSource& sound);
  static SoundSource soundFromJson(const JsonValue& json);

  //! loads a model file once (an asset); nullptr if it can't
  ModelFile* loadModelFile(const std::string& file, std::string* error = nullptr);
  //! the model file of a Model node; nullptr for others
  ModelFile* getModelFile(const SceneNode* node) const;
  //! the model files loaded, by their names
  const std::map<std::string, std::unique_ptr<ModelFile>>& getModelFiles() const {return mModelFiles;}
  //! a model file's materials, each once, in the order of its meshes: the material slots of its copies
  static std::vector<Material*> getMaterialSlots(const ModelFile& file);
  //! a model file's material as the file has it, before the level's changes; nullptr if it isn't one
  const Material* getOriginal(const Material* material) const;

  //! the level's own materials, in their order
  const std::vector<std::unique_ptr<Material>>& getMaterials() const {return mMaterials;}
  //! adds a material of the level: a copy of another (e.g. a model's), or metallic-roughness and white
  /*! The name is made unique among the level's materials. */
  Material* addMaterial(const std::string& name, const Material* copyOf = nullptr);
  //! removes one of the level's materials; the nodes drawing it draw their model's again
  void removeMaterial(Material* material);
  //! renames one of the level's materials, unique among them; returns the name it got
  std::string renameMaterial(Material* material, const std::string& name);
  //! the level's material of that name; nullptr if none
  Material* findMaterial(const std::string& name) const;
  //! a Model node draws a material of the level in place of its model's material at slot; nullptr: the model's again
  void assignMaterial(SceneNode* node, int slot, Material* material);
  //! the material a Model node draws at slot: the level's assigned one, or else the model's; nullptr if there's no such slot
  Material* getMaterial(const SceneNode* node, int slot) const;

  //! loads an image file (an asset) as a texture once, or a model file's texture by its name; nullptr if it can't
  std::shared_ptr<MaterialTexture> loadTexture(const std::string& file, std::string* error = nullptr);
  //! the name a texture is saved as (an image file or a model's texture); empty for others
  std::string getTextureName(const MaterialTexture* texture) const;
  //! the textures loaded and the model files' textures, with their names, in their order
  const std::vector<std::pair<std::string, std::shared_ptr<MaterialTexture>>>& getTextures() const {return mTextures;}

  //! the material as JSON: its name, its settings and textures by name (only those different from base, if given)
  JsonValue materialToJson(const Material& material, const Material* base) const;
  //! sets what the JSON has of a material (as materialToJson writes it); the rest stays
  void materialFromJson(Material& material, const JsonValue& json);
private:
  void addInfo(SceneNode* node, const NodeInfo& info);
  //! the infos of a node and its level nodes below go, and their lights from the scene
  void forget(SceneNode* node);
  //! the level children of a copy get their own infos and lights, as the original's
  void copyInfos(const SceneNode* original, SceneNode* copy);
  void applyMaterials(SceneNode* node, const NodeInfo& info);
  JsonValue nodeToJson(const SceneNode* node) const;
  SceneNode* nodeFromJson(const JsonValue& json, SceneNode* parent);
  Scene mScene;
  //! the nodes of the level files added by addScene, drawing this level's copies of their materials
  std::map<std::string, std::unique_ptr<JsonValue>> mScenes;
  std::map<const SceneNode*, NodeInfo> mInfos;
  std::map<std::string, std::unique_ptr<ModelFile>> mModelFiles;
  //! the model files' materials as the files have them
  std::map<const Material*, std::unique_ptr<Material>> mOriginals;
  std::vector<std::unique_ptr<Material>> mMaterials;
  std::vector<std::pair<std::string, std::shared_ptr<MaterialTexture>>> mTextures;
  std::vector<std::string> mWarnings;
  std::string mScript;
  std::string mTypesFile;
  std::string mLightProbesFile;
  std::vector<std::string> mLightmapFiles;
  //! one per file; one that couldn't be read has no image, so its models keep their places and draw without
  std::vector<std::shared_ptr<MaterialTexture>> mLightmaps;
  std::vector<std::string> mShadowMaskFiles;
  std::vector<std::shared_ptr<MaterialTexture>> mShadowMasks;
};

}

#endif
