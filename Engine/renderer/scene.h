
#ifndef SCENE_H
#define SCENE_H

#include <cge_export.h>

#include <vector>
#include <list>
#include <memory>
#include <string>
#include <mesh/model.h>

namespace CGE{
class Ray;
class Mesh;
class Light;
class Camera;
namespace Gfx{
class DrawContext;
class RenderDevice;
class Texture;
}
}

namespace CGE{

class CGE_API Scene{
public:
  Scene();
  //! owns its models, meshes and textures
  Scene(const Scene&) = delete;
  Scene& operator=(const Scene&) = delete;
  virtual ~Scene();
  //! Add a mesh
  unsigned addMesh(Mesh* mesh) {meshes_.push_back(mesh); return (unsigned)meshes_.size();}
  //! Get all meshes
  std::vector<Mesh*> const& getMeshes() const {return meshes_;}
  //! Add a model
  void addModel(Model* model) {mNodes.push_back(model);}
  //! adds a node with its children (e.g. a copy of a ModelFile's root) and takes it over
  /*! Only models (SceneNode::MESH) are saved. */
  void addNode(SceneNode* node) {mNodes.push_back(node);}
  //! Delete a model
  void deleteModel(const unsigned id);
  //! takes a node out of the scene without deleting it; false if it isn't one of the scene's nodes
  bool removeNode(SceneNode* node);
  //! adds a node (taken over) before another of the scene's nodes; nullptr or not one: at the end
  void insertNode(SceneNode* node, SceneNode* before);
  //! Get a model
  Model* getModel(const unsigned id);
  //! a texture the scene loaded onto a render device, by its file name in the scene file
  /*! E.g. "textures/world/door.jpg"; nullptr if the scene has none of that name. */
  Gfx::Texture* getDeviceTexture(const std::string& name) const;
  //! Add a texture on a render device under its file name, which save() writes
  unsigned addDeviceTexture(std::unique_ptr<Gfx::Texture> tex, const std::string& name);
  //! the file names of the textures on a render device, in the order they were added
  std::vector<std::string> const& getDeviceTextureNames() const {return mDeviceTextureNames;}
  //! the texture on a render device at index (getDeviceTextureNames)
  Gfx::Texture* getDeviceTextureAt(unsigned index) const;
  //! Add a light
  unsigned addLight(Light* light) { mLights.push_back(light); return (unsigned)mLights.size(); }
  //! Get the lights
  std::vector<Light*>& getLights() { return mLights; }
  //! renders the models through a render device (in a pass)
  /*! The context's projection, view and lights stay as they are; see
      ForwardRenderer for a pass with the scene's camera and lights. */
  void render(Gfx::DrawContext& ctx, Mesh::DrawPart part=Mesh::DRAW_ALL);
  //! save the scene
  void save(const std::string& filename) const;
  //! deletes the models, meshes, textures and lights
  /*! Also what is on a render device, so call it before the device goes
      when the scene lives longer. */
  void clear();
  //! load the scene
  /*! The meshes get their buffers on the device, and the textures are
      loaded onto it and assigned to the models as device textures. */
  void load(const std::string& filename, Gfx::RenderDevice& device);
  //! Get the model that is the nearest one on the ray
  /*! Only the scene's own models, not the models below its nodes. */
  Model* pickModel(const CGE::Ray& ray) const;
  //! the scene's node with the nearest model on the ray, itself or below it; nullptr if none is hit
  SceneNode* pickNode(const CGE::Ray& ray) const;
  //! the nearest model on the ray, one of the scene's nodes or below one; nullptr if none is hit
  /*! distance: the distance along the ray to the hit. */
  Model* pickNodeModel(const CGE::Ray& ray, float* distance = nullptr) const;
  //! get the models
  const std::list<SceneNode*>& getNodes() const {return mNodes;}
  //! set active camera
  void setActiveCam(Camera* cam) { mActiveCam = cam; }
  //! get active camera
  Camera* getActiveCam() { return mActiveCam; }
protected:
  //! The scene version number
  int version_;
  //! The nodes (components the scene consists of)
  std::list<SceneNode*> mNodes;
  //! The meshes
  std::vector<Mesh*> meshes_;
  //! The textures on a render device, and their file names in the scene file
  std::vector<std::unique_ptr<Gfx::Texture>> mDeviceTextures;
  std::vector<std::string> mDeviceTextureNames;
  //! The lights
  std::vector<Light*> mLights;
  //! active camera
  Camera* mActiveCam;
};

}

#endif

