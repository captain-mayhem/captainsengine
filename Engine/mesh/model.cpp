
#include "model.h"
#include "../math/matrix.h"
#include "../math/bsphere.h"
#include "../system/engine.h"
#include "../mesh/mesh.h"
#include "../math/matrixstack.h"
#include "../renderer/drawcontext.h"
#include "../renderer/material.h"

#include <cassert>

using namespace CGE;

Model::Model() : SceneNode(MESH), mSkin(nullptr), mLightmapScale(1, 1), mLightmapOffset(0, 0){
  trafo_ = Matrix(Matrix::Identity);
  mesh_ = NULL;
  boundingObj_ = NULL;
  for (int i = 0; i < MAX_TEXTURES; i++){
    deviceTextures_[i] = nullptr;
  }
}

Model::Model(Mesh* mesh) : SceneNode(MESH), mSkin(nullptr), mLightmapScale(1, 1), mLightmapOffset(0, 0){
  trafo_ = Matrix(Matrix::Identity);
  mesh_ = mesh;
  BBox box = mesh_->getExtents();
  Vector3D center = (box.getMin()+box.getMax())/2.0f;
  float radius = (box.getMax()-box.getMin()).length()/2.0f;
  boundingObj_ = new BSphere(center, radius);
  for (int i = 0; i < MAX_TEXTURES; i++){
    deviceTextures_[i] = nullptr;
  }
}

//! Copy constructor
Model::Model(const Model& m) : SceneNode(m), mSkin(m.mSkin), mJoints(m.mJoints), mMaterials(m.mMaterials),
  mLightmapScale(1, 1), mLightmapOffset(0, 0){
  //trafo_ = m.trafo_;
  mesh_ = m.mesh_;
  boundingObj_ = m.boundingObj_ ? m.boundingObj_->copy() : nullptr;
  for (int i = 0; i < MAX_TEXTURES; i++){
    deviceTextures_[i] = m.deviceTextures_[i];
  }
}

Model::~Model(){
  SAFE_DELETE(boundingObj_);
}

Model* Model::clone() const{
  return new Model(*this);
}

void Model::setSkin(const Skin* skin, const std::vector<SceneNode*>& joints){
  mSkin = nullptr;
  mJoints.clear();
  if (!skin || (int)joints.size() != skin->getNumJoints() || joints.size() > (size_t)MAX_JOINTS)
    return;
  for (SceneNode* joint : joints){
    NodePath path = NodePath::between(this, joint);
    if (!path.isValid()){
      mJoints.clear();
      return;
    }
    mJoints.push_back(path);
  }
  mSkin = skin;
  //a skinned mesh's vertices move away from the bind pose; picking tests the
  //triangles in their pose after the sphere, so the sphere is generous
  if (boundingObj_ && mesh_){
    BBox box = mesh_->getExtents();
    Vector3D center = (box.getMin()+box.getMax())/2.0f;
    float radius = (box.getMax()-box.getMin()).length();
    delete boundingObj_;
    boundingObj_ = new BSphere(center, radius);
  }
}

bool Model::getJointNodes(std::vector<SceneNode*>& joints) const{
  joints.clear();
  if (!mSkin)
    return false;
  for (const NodePath& path : mJoints){
    SceneNode* joint = path.resolve(this);
    if (!joint){
      joints.clear();
      return false;
    }
    joints.push_back(joint);
  }
  return true;
}

bool Model::computeJointMatrices(std::vector<Matrix>& joints) const{
  std::vector<SceneNode*> nodes;
  if (!getJointNodes(nodes) || !mesh_ || !mesh_->isSkinned()){
    joints.clear();
    return false;
  }
  //in the space of the hierarchy's top; the part above it cancels out
  std::vector<Matrix> world(nodes.size());
  for (size_t i = 0; i < nodes.size(); ++i)
    world[i] = nodes[i]->getWorldTrafo();
  mSkin->computeJointMatrices(getWorldTrafo(), world, joints);
  return true;
}

BBox Model::getExtents() const{
  std::vector<Matrix> joints;
  if (mesh_ && computeJointMatrices(joints))
    return mesh_->getSkinnedExtents(joints);
  return mesh_ ? mesh_->getExtents() : BBox();
}

void Model::renderSelf(Gfx::DrawContext& ctx, Mesh::DrawPart part){
  assert(mesh_ && "A mesh needs to be assigned to the model");
  //its shadow of a light with a baked shadow is in its shadow mask
  if (ctx.isDrawingShadows() && ctx.isLeavingOutBakedCasters() && mShadowMask && mLightmap)
    return;
  std::vector<Matrix> joints;
  bool skinned = computeJointMatrices(joints);
  if (skinned)
    ctx.setJointMatrices(joints.data(), (int)joints.size());
  const std::vector<Material*>* materials = mMaterials.empty() ? nullptr : &mMaterials;
  //the bounds in world space choose the lights when there are more than a draw takes, and their middle the light probes
  bool bounded = ctx.getNumLights() > Gfx::MAX_LIGHTS || ctx.getLightProbes();
  if (bounded){
    BBox local = skinned ? mesh_->getSkinnedExtents(joints) : mesh_->getExtents();
    const Matrix& world = ctx.model().top();
    Vec3f lo = local.getMin(), hi = local.getMax();
    BBox bounds;
    for (int i = 0; i < 8; ++i){
      Vec3f corner((i & 1) ? hi.x : lo.x, (i & 2) ? hi.y : lo.y, (i & 4) ? hi.z : lo.z);
      Vec4f p = world*Vec4f(corner.x, corner.y, corner.z, 1);
      if (i == 0)
        bounds = BBox(Vec3f(p.x, p.y, p.z), Vec3f(p.x, p.y, p.z));
      else
        bounds.addPoint(Vec3f(p.x, p.y, p.z));
    }
    ctx.setDrawBounds(bounds.getCenter(), bounds.getSpan().length());
  }
  //a skinned model moves, so its light isn't in the lightmap
  Gfx::Texture* lightmap = mLightmap && !skinned ? mLightmap->getTexture(ctx.getDevice()) : nullptr;
  Gfx::Texture* mask = lightmap && mShadowMask ? mShadowMask->getTexture(ctx.getDevice()) : nullptr;
  if (lightmap){
    ctx.setLightmap(lightmap, mLightmapScale, mLightmapOffset);
    ctx.setShadowMask(mask);
  }
  if (deviceTextures_[0]){
    Gfx::Texture* texture = ctx.getTexture();
    Gfx::Sampler* sampler = ctx.getSampler();
    ctx.setTexture(deviceTextures_[0]);
    mesh_->draw(ctx, part, materials);
    ctx.setTexture(texture, sampler);
  }
  else
    mesh_->draw(ctx, part, materials);
  if (lightmap){
    ctx.clearLightmap();
    ctx.setShadowMask(nullptr);
  }
  if (bounded)
    ctx.clearDrawBounds();
  if (skinned)
    ctx.setJointMatrices(nullptr, 0);
}

void Model::setLightmap(const std::shared_ptr<MaterialTexture>& lightmap, const Vec2f& scale, const Vec2f& offset){
  mLightmap = lightmap;
  mLightmapScale = scale;
  mLightmapOffset = offset;
}

void Model::setMaterial(int index, Material* material){
  if (index < 0)
    return;
  if (index >= (int)mMaterials.size()){
    if (!material)
      return;
    mMaterials.resize(index+1, nullptr);
  }
  mMaterials[index] = material;
  //none left: the mesh's materials, as without
  while (!mMaterials.empty() && !mMaterials.back())
    mMaterials.pop_back();
}

Material* Model::getMaterial(int index) const{
  if (index >= 0 && index < (int)mMaterials.size() && mMaterials[index])
    return mMaterials[index];
  if (!mesh_ || index < 0 || index >= (int)mesh_->getMaterials().size())
    return nullptr;
  return mesh_->getMaterials()[index];
}
