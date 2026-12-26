
#include "scene.h"
#include "../system/engine.h"
#include "../system/utilities.h"
#include "../system/file.h"
#include "../mesh/model.h"
#include "../mesh/mesh.h"
#include "../math/ray.h"
#include "../renderer/light.h"
#include "../renderer/camera.h"
#include "../renderer/renderdevice.h"
#include "../renderer/textureloader.h"
#include "../image/image.h"
#include "../image/loader.h"

#include <iostream>
#include <fstream>
#include <float.h>
#include <limits.h>
#include <algorithm>
#include <cmath>

using std::string;

using namespace CGE;
using std::list;
using std::ofstream;
using std::ifstream;
using std::ios;
using std::max;
using CGE::Model;
using CGE::Mesh;
using CGE::BoundingObject;
using CGE::Matrix;
using CGE::Ray;
using CGE::Utilities;

TR_CHANNEL(CGE_Scene);

Scene::Scene() : mActiveCam(nullptr){
}

Scene::~Scene(){
  clear();
}

void Scene::clear(){
  list<SceneNode*>::iterator iter;
  for (iter = mNodes.begin(); iter != mNodes.end(); iter++){
    SAFE_DELETE(*iter);
  };
  mNodes.clear();
  for (unsigned i = 0; i < meshes_.size(); i++){
    SAFE_DELETE(meshes_[i]);
  }
  meshes_.clear();
  for (unsigned i = 0; i < mLights.size(); ++i){
    SAFE_DELETE(mLights[i]);
  }
  mLights.clear();
  mSkyColor = Color(1, 1, 1, 1);
  mSkyStrength = 0;
  mLightProbes.reset();
  setEnvironment(Environment());
}

bool Scene::setEnvironment(const Environment& environment, std::string* error){
  const bool wanted = environment.enabled && environment.background == Environment::Background::Panorama;
  const bool had = mPanoramaMap && mEnvironment.panorama == environment.panorama;
  mEnvironment = environment;
  if (wanted && had)
    return true;
  mPanorama.reset();
  mPanoramaMap.reset();
  mSkyMap.reset();
  if (!wanted)
    return true;
  //its own copy: a shared texture's image is gone once it was drawn
  std::unique_ptr<Image> image;
  if (!environment.panorama.empty())
    image.reset(ImageLoader::load(environment.panorama.c_str()));
  if (!image){
    if (error)
      *error = environment.panorama.empty() ? std::string("the environment's panorama has no image") :
        "cannot load the environment's panorama "+environment.panorama;
    return false;
  }
  mPanoramaMap = std::make_shared<const SkyMap>(*image);
  mPanorama = std::make_shared<MaterialTexture>(std::move(image), environment.panorama);
  return true;
}

std::shared_ptr<const SkyMap> Scene::getSkyMap() const{
  if (!getReflectedLight() || mEnvironment.skyShare <= 0)
    return nullptr;
  return mSkyMap;
}

const SphericalLight* Scene::getReflectedLight() const{
  if (!mEnvironment.hasSky() ||
    (mEnvironment.background == Environment::Background::Panorama && !mPanoramaMap))
    return nullptr;
  std::vector<SkySun> suns = skySuns(mLights);
  if (mSkyMap && mSkyMapEnvironment == mEnvironment && mSkyMapSuns == suns)
    return &mSkyMapLight;
  std::shared_ptr<SkyMap> map = mEnvironment.background == Environment::Background::Panorama ?
    std::make_shared<SkyMap>(*mPanoramaMap) : std::make_shared<SkyMap>(mEnvironment.sky, suns);
  map->scale(mEnvironment.backgroundEnergy);
  mSkyMapLight = map->getLight();
  map->scale(mEnvironment.skyShare);
  mSkyMap = map;
  mSkyMapEnvironment = mEnvironment;
  mSkyMapSuns = suns;
  return &mSkyMapLight;
}

Vec3f Scene::getPlainSkyLight() const{
  return mEnvironment.hasSky() ? getSkyLight()*(1-mEnvironment.skyShare) : getSkyLight();
}

bool Scene::hasAmbientLight() const{
  return mSkyStrength > 0 || mEnvironment.hasSky();
}

const SphericalLight& Scene::getAmbientLight() const{
  mAmbientLight = SphericalLight(getPlainSkyLight());
  if (getSkyMap())
    mAmbientLight.add(mSkyMapLight, mEnvironment.skyShare);
  return mAmbientLight;
}

Vec3f Scene::getSkyLight() const{
  if (mSkyStrength <= 0)
    return Vec3f(0, 0, 0);
  auto linear = [](float c){
    return c <= 0.04045f ? c/12.92f : std::pow((c+0.055f)/1.055f, 2.4f);
  };
  return Vec3f(linear(mSkyColor.r), linear(mSkyColor.g), linear(mSkyColor.b))*mSkyStrength;
}

void Scene::render(Gfx::DrawContext& ctx, Mesh::DrawPart part){
  for (SceneNode* node : mNodes)
    node->render(ctx, part);
}

//! Get the model that is the nearest one on the ray
Model* Scene::pickModel(const Ray& ray) const {
  list<SceneNode*>::const_iterator iter;
  //std::cerr << ray.getOrigin() << " " << ray.getDirection() << "\n";
  Model* nearest = nullptr;
  float nearDistance = FLT_MAX;
  for (iter = mNodes.begin(); iter != mNodes.end(); iter++){
    if ((*iter)->getType() != SceneNode::MESH)
      continue;
    Model* mdl = (Model*)*iter;
    BoundingObject* bound = mdl->getBoundingObject();
    BoundingObject* tmp = bound->copy();
    tmp->transform(mdl->getTrafo());
    float currDistance = tmp->hit(ray);
    //Bounding object was hit
    if (currDistance < FLT_MAX){
      //determine real intersection point
      Ray r(ray);
      r.transform(mdl->getTrafo().inverse());
      currDistance = mdl->getMesh()->intersect(r);
    }
    if (currDistance < nearDistance){
      nearDistance = currDistance;
      nearest = mdl;
      //delete tmp;
      //return mdl;
    }
    delete tmp;
  }
  return nearest;
}

namespace{

//! the distance of the nearest of the models on the ray at and below node, in trafo (FLT_MAX: none), and that model
float nearestHit(const SceneNode* node, const Matrix& parent, const Ray& ray, const Model** hitModel = nullptr){
  Matrix trafo = parent*node->getTrafo();
  float nearest = FLT_MAX;
  if (node->getType() == SceneNode::MESH){
    const Model* mdl = (const Model*)node;
    BoundingObject* bound = mdl->getBoundingObject();
    if (mdl->getMesh() && bound){
      BoundingObject* tmp = bound->copy();
      tmp->transform(trafo);
      if (tmp->hit(ray) < FLT_MAX){
        //the real intersection, in the model's space; its distances are along the transformed ray
        Ray r(ray);
        r.transform(trafo.inverse());
        //a skinned model in its pose
        std::vector<Matrix> joints;
        bool skinned = mdl->computeJointMatrices(joints);
        float hit = mdl->getMesh()->intersect(r, skinned ? &joints : nullptr);
        if (hit < FLT_MAX){
          Vec3f point = trafo*(r.getOrigin()+r.getDirection()*hit);
          nearest = (point-ray.getOrigin()).length();
          if (hitModel)
            *hitModel = mdl;
        }
      }
      delete tmp;
    }
  }
  for (const SceneNode* child : node->getChildren()){
    const Model* childModel = nullptr;
    float distance = nearestHit(child, trafo, ray, &childModel);
    if (distance < nearest){
      nearest = distance;
      if (hitModel)
        *hitModel = childModel;
    }
  }
  return nearest;
}

}

SceneNode* Scene::pickNode(const Ray& ray) const{
  SceneNode* nearest = nullptr;
  float nearDistance = FLT_MAX;
  for (SceneNode* node : mNodes){
    float distance = nearestHit(node, Matrix(Matrix::Identity), ray);
    if (distance < nearDistance){
      nearDistance = distance;
      nearest = node;
    }
  }
  return nearest;
}

Model* Scene::pickNodeModel(const Ray& ray, float* distance) const{
  const Model* nearest = nullptr;
  float nearDistance = FLT_MAX;
  for (SceneNode* node : mNodes){
    const Model* model = nullptr;
    float hit = nearestHit(node, Matrix(Matrix::Identity), ray, &model);
    if (hit < nearDistance){
      nearDistance = hit;
      nearest = model;
    }
  }
  if (distance)
    *distance = nearDistance;
  return const_cast<Model*>(nearest);
}

bool Scene::removeNode(SceneNode* node){
  auto found = std::find(mNodes.begin(), mNodes.end(), node);
  if (found == mNodes.end())
    return false;
  mNodes.erase(found);
  return true;
}

void Scene::insertNode(SceneNode* node, SceneNode* before){
  if (node == before)
    return;
  mNodes.insert(std::find(mNodes.begin(), mNodes.end(), before), node);
}


