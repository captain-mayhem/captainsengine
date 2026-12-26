
#ifndef SCENE_H
#define SCENE_H

#include <cge_export.h>

#include <vector>
#include <list>
#include <memory>
#include <string>
#include <mesh/model.h>
#include <renderer/material.h>
#include <renderer/environment.h>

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
  //! the look around the scene: its background, tone mapping and fog; not enabled by default
  /*! The panorama's image is read here (an asset); false (with the reason)
      if it can't be: the background is black then. */
  bool setEnvironment(const Environment& environment, std::string* error = nullptr);
  const Environment& getEnvironment() const {return mEnvironment;}
  //! the environment's panorama; nullptr without
  const std::shared_ptr<MaterialTexture>& getPanorama() const {return mPanorama;}
  //! whether the scene has a light from everywhere besides the light probes: the sky light's or the environment's sky's
  bool hasAmbientLight() const;
  //! that light by the surfaces' normals: the sky light and the sky of the environment by its share (Environment::skyShare)
  /*! The sky is worked out again when it or the directional lights changed. */
  const SphericalLight& getAmbientLight() const;
  //! what surfaces reflect of the environment's sky, whatever its share; nullptr without a sky
  const SphericalLight* getReflectedLight() const;
  //! the part of it that comes from the environment's sky, by direction; nullptr without a sky
  std::shared_ptr<const SkyMap> getSkyMap() const;
  //! the part of the sky light that is left beside the environment's sky, linear
  Vec3f getPlainSkyLight() const;
  //! the baked light for the models that aren't lightmapped, in place of the sky's (renderer/lightprobes.h); nullptr for none
  void setLightProbes(const std::shared_ptr<const LightProbeGrid>& probes) {mLightProbes = probes;}
  const std::shared_ptr<const LightProbeGrid>& getLightProbes() const {return mLightProbes;}
  //! renders the models through a render device (in a pass)
  /*! The context's projection, view, lights and light from everywhere stay
      as they are; see ForwardRenderer for a pass with the scene's camera
      and lights. */
  void render(Gfx::DrawContext& ctx, Mesh::DrawPart part=Mesh::DRAW_ALL);
  //! deletes the models, meshes and lights; the sky light, the light probes and the environment go too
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
  Environment mEnvironment;
  std::shared_ptr<MaterialTexture> mPanorama;
  //! the panorama's light, without the environment's energy and share
  std::shared_ptr<const SkyMap> mPanoramaMap;
  //! getSkyMap's and getAmbientLight's results, and what they were made of
  mutable std::shared_ptr<const SkyMap> mSkyMap;
  mutable Environment mSkyMapEnvironment;
  mutable std::vector<SkySun> mSkyMapSuns;
  //! the whole sky's, without the share
  mutable SphericalLight mSkyMapLight;
  mutable SphericalLight mAmbientLight;
};

}

#endif

