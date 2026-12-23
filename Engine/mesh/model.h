
#ifndef MODEL_H
#define MODEL_H

#include <cge_export.h>

#include <memory>
#include <vector>

#include "../renderer/scenenode.h"
#include "../mesh/mesh.h"
#include "../mesh/skin.h"

namespace CGE{
class BoundingObject;
class MaterialTexture;
namespace Gfx{
class DrawContext;
class Texture;
}
}

namespace CGE{

#define MAX_TEXTURES 8

class CGE_API Model : public CGE::SceneNode{
public:
  //! Default constructor
  Model();
  //! Copy constructor
  Model(const Model& m);
  //! Initializes model with a mesh
  Model(Mesh* mesh);
  //! Destructor
  virtual ~Model();
  //! a copy of the model and its children; the mesh is shared
  Model* clone() const override;
  //! Get the model
  Mesh* getMesh() const {return mesh_;}
  //! Set a bounding object
  inline void setBoundingObject(CGE::BoundingObject* obj) {boundingObj_ = obj;}
  //! Get the bounding object
  inline CGE::BoundingObject* getBoundingObject() const {return boundingObj_;}
  //! Assign a texture on the render device; it isn't owned by the model
  void assignDeviceTexture(Gfx::Texture* tex, int stage) {deviceTextures_[stage] = tex;}
  //! Get a texture on the render device
  Gfx::Texture* getDeviceTexture(int stage) const {return deviceTextures_[stage];}
  //! skins the mesh with a skin and its joint nodes (one per joint of the skin, in its order)
  /*! The joints are nodes of the same hierarchy; they're kept as the ways
      from the model to them (NodePath), so a copy of a node above the
      model and its joints is skinned by the copies of the joints. Joints
      not in the model's hierarchy, or more joints than MAX_JOINTS, leave
      the model unskinned. nullptr: no skin. The skin isn't owned. */
  void setSkin(const Skin* skin, const std::vector<SceneNode*>& joints);
  //! the skin; nullptr for none
  const Skin* getSkin() const {return mSkin;}
  //! the joint nodes, found from the model; false if one of them isn't there (or there's no skin)
  bool getJointNodes(std::vector<SceneNode*>& joints) const;
  //! the joint matrices of the current pose (Skin::computeJointMatrices); false if the model isn't skinned now
  bool computeJointMatrices(std::vector<Matrix>& joints) const;
  //! the box around the mesh in the model's space: skinned in the current pose, if it is skinned
  BBox getExtents() const;
  //! draws the model with another material in place of the mesh's material at index (Mesh::getMaterials)
  /*! E.g. a level's material for one copy of a model, while the other
      copies keep the mesh's. nullptr: the mesh's again. The material isn't
      owned; copies of the model share it. See Mesh::draw for its textures. */
  void setMaterial(int index, Material* material);
  //! the material the model draws at index: its own, or else the mesh's
  Material* getMaterial(int index) const;
  //! the model's own materials by index; nullptr where it draws the mesh's
  const std::vector<Material*>& getOwnMaterials() const {return mMaterials;}
  //! the model's light from a lightmap (RGBM, renderer/lightmap.h): the mesh's lightmap coordinates scaled and moved into it
  /*! Drawn so when the mesh has lightmap coordinates and isn't skinned
      (DrawContext::setLightmap). nullptr: none. Copies of the model
      (clone) have none, since they are elsewhere. */
  void setLightmap(const std::shared_ptr<MaterialTexture>& lightmap, const Vec2f& scale = Vec2f(1, 1), const Vec2f& offset = Vec2f(0, 0));
  const std::shared_ptr<MaterialTexture>& getLightmap() const {return mLightmap;}
  const Vec2f& getLightmapScale() const {return mLightmapScale;}
  const Vec2f& getLightmapOffset() const {return mLightmapOffset;}
  //! the mixed lights' baked shadows at the lightmap's coordinates (DrawContext::setShadowMask); nullptr: none
  /*! With one, the model draws the shadows of the lights with a baked
      shadow (Light::hasBakedShadow) from it, and isn't drawn into their
      shadow maps (DrawContext::setLeaveOutBakedCasters). Copies have none. */
  void setShadowMask(const std::shared_ptr<MaterialTexture>& mask) {mShadowMask = mask;}
  const std::shared_ptr<MaterialTexture>& getShadowMask() const {return mShadowMask;}
protected:
  //! draws the mesh
  /*! The mesh's materials decide the textures. Submeshes without a
      material get the model's device texture (stage 0, assignDeviceTexture)
      or, without one, the context's texture. */
  void renderSelf(Gfx::DrawContext& ctx, Mesh::DrawPart part) override;
  //! The mesh
  Mesh* mesh_;
  //! The corresponding bounding object
  CGE::BoundingObject* boundingObj_;
  //! Assigned textures on the render device
  Gfx::Texture* deviceTextures_[MAX_TEXTURES];
  //! the skin and the ways to its joints
  const Skin* mSkin;
  std::vector<NodePath> mJoints;
  //! the materials in place of the mesh's, by index, not owned
  std::vector<Material*> mMaterials;
  //! the lightmap and the place of the mesh's lightmap coordinates in it
  std::shared_ptr<MaterialTexture> mLightmap;
  std::shared_ptr<MaterialTexture> mShadowMask;
  Vec2f mLightmapScale;
  Vec2f mLightmapOffset;
};

};

#endif

