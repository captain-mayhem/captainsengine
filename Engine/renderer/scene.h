
#ifndef SCENE_H
#define SCENE_H

#include <cge_export.h>

#include <vector>
#include <list>
#include <memory>
#include <string>
#include <mesh/model.h>
#include <renderer/material.h>

namespace CGE{
class Ray;
class Mesh;
class Light;
class Camera;
class LightProbeGrid;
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
  //! takes a node out of the scene without deleting it; false if it isn't one of the scene's nodes
  bool removeNode(SceneNode* node);
  //! adds a node (taken over) before another of the scene's nodes; nullptr or not one: at the end
  void insertNode(SceneNode* node, SceneNode* before);
  //! Add a light
  unsigned addLight(Light* light) { mLights.push_back(light); return (unsigned)mLights.size(); }
  //! Get the lights
  std::vector<Light*>& getLights() { return mLights; }
  //! the sky's light: from everywhere, in place of the materials' ambient colours; a strength of 0 (the default): none
  /*! color is sRGB; the strength multiplies the linear colour. */
  void setSkyLight(const Color& color, float strength) {mSkyColor = color; mSkyStrength = strength;}
  const Color& getSkyColor() const {return mSkyColor;}
  float getSkyStrength() const {return mSkyStrength;}
  //! the sky's light, linear; black without one
  Vec3f getSkyLight() const;
  //! the baked light for the models that aren't lightmapped, in place of the sky's (renderer/lightprobes.h); nullptr for none
  void setLightProbes(const std::shared_ptr<const LightProbeGrid>& probes) {mLightProbes = probes;}
  const std::shared_ptr<const LightProbeGrid>& getLightProbes() const {return mLightProbes;}
  //! renders the models through a render device (in a pass)
  /*! The context's projection, view, lights and light from everywhere stay
      as they are; see ForwardRenderer for a pass with the scene's camera
      and lights. */
  void render(Gfx::DrawContext& ctx, Mesh::DrawPart part=Mesh::DRAW_ALL);
  //! deletes the models, meshes and lights; the sky light and the light probes go too
  /*! Also what is on a render device, so call it before the device goes
      when the scene lives longer. */
  void clear();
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
  //! The nodes (components the scene consists of)
  std::list<SceneNode*> mNodes;
  //! The meshes
  std::vector<Mesh*> meshes_;
  //! The lights
  std::vector<Light*> mLights;
  //! active camera
  Camera* mActiveCam;
  Color mSkyColor = Color(1, 1, 1, 1);
  float mSkyStrength = 0;
  std::shared_ptr<const LightProbeGrid> mLightProbes;
};

}

#endif

