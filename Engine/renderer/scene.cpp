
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

#include <iostream>
#include <fstream>
#include <float.h>
#include <limits.h>
#include <algorithm>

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
  version_ = 1;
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
  mDeviceTextures.clear();
  mDeviceTextureNames.clear();
}

void Scene::render(Gfx::DrawContext& ctx, Mesh::DrawPart part){
  for (SceneNode* node : mNodes)
    node->render(ctx, part);
}

//! Get a model
Model* Scene::getModel(const unsigned id){
  list<SceneNode*>::iterator iter;
  //int count = 0;
  for (iter = mNodes.begin(); iter != mNodes.end(); iter++){
    if ((*iter)->getID() == id){
      if ((*iter)->getType() == SceneNode::MESH)
        return (Model*)*iter;
      else
        return nullptr;
    }
    //count++;
  };
  return nullptr;
}

//! save the scene
void Scene::save(const std::string& filename) const{
  ofstream out(filename.c_str(), ios::binary);
  if (!out)
    return;
  //version
  out.write((char*)&version_, sizeof(version_));
  //meshes
  //counts and lengths are 32 bits, which load() reads
  unsigned size = (unsigned)meshes_.size();
  out.write((char*)&size, sizeof(size));
  for (unsigned i = 0; i < size; i++){
    string name = meshes_[i]->getFilename();
#ifdef UNIX
    Utilities::replaceWith(name, '/', '\\');
#endif
    unsigned length = (unsigned)name.size();
    out.write((char*)&length, sizeof(length));
    out.write(name.c_str(), (std::streamsize) sizeof(char)*length);
  }
  //textures
  size = (unsigned)mDeviceTextureNames.size();
  out.write((char*)&size, sizeof(size));
  for (unsigned i = 0; i < size; i++){
    string name = mDeviceTextureNames[i];
#ifdef UNIX
    Utilities::replaceWith(name, '/', '\\');
#endif
    unsigned length = (unsigned)name.size();
    out.write((char*)&length, sizeof(length));
    out.write(name.c_str(), sizeof(char)*length);
  }
  //lights
  size = (unsigned)mLights.size();
  out.write((char*)&size, sizeof(size));
  for (unsigned i = 0; i < size; i++){
    Light* lt = mLights[i];
    char type = (char)lt->getType();
    out.write(&type, 1);
    out.write((const char*)lt->getPosition().data, 4 * sizeof(float));
    out.write((const char*)lt->getDirection().data, 3 * sizeof(float));
    float flt = lt->getCutoff();
    out.write((const char*)&flt, sizeof(float));
    out.write((const char*)lt->getColor().array, 4 * sizeof(float));
    flt = lt->getAttenuation();
    out.write((const char*)&flt, sizeof(float));
  }
  //models; the file has no other nodes
  size = 0;
  for (const SceneNode* node : mNodes){
    if (node->getType() == SceneNode::MESH)
      ++size;
  }
  out.write((char*)&size, sizeof(size));
  list<SceneNode*>::const_iterator iter;
  for (iter = mNodes.begin(); iter != mNodes.end(); iter++){
    if ((*iter)->getType() != SceneNode::MESH)
      continue;
    //model id
    unsigned id = (*iter)->getID();
    out.write((char*)&id, sizeof(id));
    Model* mdl = (Model*)*iter;
    //mesh link
    Mesh* mesh = mdl->getMesh();
    unsigned idx;
    for (idx = 0; idx < meshes_.size(); idx++){
      if (mesh == meshes_[idx])
        break;
    }
    out.write((char*)&idx, sizeof(idx));
    //texture links
    for (int i = 0; i < MAX_TEXTURES; i++){
      Gfx::Texture* deviceTex = mdl->getDeviceTexture(i);
      unsigned idx = UINT_MAX;
      if (deviceTex != nullptr){
        for (unsigned j = 0; j < mDeviceTextures.size(); j++){
          if (deviceTex == mDeviceTextures[j].get()){
            idx = j;
            break;
          }
        }
      }
      out.write((char*)&idx, sizeof(idx));
    }
    //trafo
    const float* mat = (*iter)->getTrafo().getData();
    out.write((char*)mat, 16*sizeof(float));
    //attributes
    for (int i = 0; i < MAX_ATTRIBS; i++){
      int att = mdl->getAttrib(i);
      out.write((char*)&att, sizeof(att));
    }
  }
  out.close();
}

//! load the scene
void Scene::load(const std::string& filename, Gfx::RenderDevice& device){
  TR_USE(CGE_Scene);
  ifstream in(filename.c_str(), ios::binary);
  if (!in)
    return;
  //the files are relative to the working directory
  std::string cwd = CGE::Filesystem::getCwd();
#ifdef WIN32
  cwd += "\\";
#else
  cwd += "/";
#endif
  char buffer[256];
  //version
  in.read((char*)&version_, sizeof(version_));
  //read and rebuild meshes
  unsigned size;
  in.read((char*)&size, sizeof(size));
  for (unsigned i = 0; i < size; i++){
    unsigned length;
    in.read((char*)&length, sizeof(length));
    in.read(buffer, length*sizeof(char));
    buffer[length] = '\0';
    string name = string(buffer);
#ifdef UNIX
    Utilities::replaceWith(name, '\\', '/');
#endif
    Mesh* msh = new Mesh();
    if (!msh->loadFromFile(cwd+name)){
      TR_ERROR("cannot load file %s", filename.c_str());
      return;
    }
    buffer[length] = -52;
    //saved again as in the file, not with the working directory in front
    msh->setFilename(name);
    msh->buildBuffers(device);
    meshes_.push_back(msh);
  }
  //read and rebuild textures
  in.read((char*)&size, sizeof(size));
  for (unsigned i = 0; i < size; i++){
    unsigned length;
    in.read((char*)&length, sizeof(length));
    //CGE::Log << in.bad() << " " << in.eof();
    in.read(buffer, length*sizeof(char));
    buffer[length] = '\0';
    string name = string(buffer);
#ifdef UNIX
    Utilities::replaceWith(name, '\\', '/');
#endif
    mDeviceTextures.push_back(Gfx::loadTexture(device, cwd+name));
    Utilities::replaceWith(name, '\\', '/');
    mDeviceTextureNames.push_back(name);
  }
  //read lights
  in.read((char*)&size, sizeof(size));
  for (unsigned i = 0; i < size; ++i){
    char type;
    in.read(&type, 1);
    Vec4f pos;
    in.read((char*)pos.data, 4 * sizeof(float));
    Light* lt = new Light((Light::Type)type, pos);
    Vec3f dir;
    in.read((char*)dir.data, 3 * sizeof(float));
    lt->setDirection(dir);
    float flt;
    in.read((char*)&flt, sizeof(float));
    lt->setCutoff(flt);
    Color c;
    in.read((char*)c.array, 4 * sizeof(float));
    lt->setColor(c);
    in.read((char*)&flt, sizeof(float));
    lt->setAttenuation(flt);
    mLights.push_back(lt);
  }
  //read models
  in.read((char*)&size, sizeof(size));
  for (unsigned i = 0; i < size; i++){
    //model id
    unsigned id;
    in.read((char*)&id, sizeof(id));
    CGE::SceneNode::setIDCount(max(id+1, CGE::SceneNode::getIDCount()));
    //mesh link
    unsigned idx;
    in.read((char*)&idx, sizeof(idx));
    Mesh* msh = meshes_[idx];
    Model* mdl = new Model(msh);
    mdl->setID(id);
    mNodes.push_back(mdl);
    //texture links
    for (int i = 0; i < MAX_TEXTURES; i++){
      in.read((char*)&idx, sizeof(idx));
      if (idx != UINT_MAX && idx < mDeviceTextures.size())
        mdl->assignDeviceTexture(mDeviceTextures[idx].get(), i);
    }
    //trafo
    float mat[16];
    in.read((char*)mat, 16*sizeof(float));
    mdl->setTrafo(Matrix(mat));
    //attributes
    for (int i = 0; i < MAX_ATTRIBS; i++){
      int attrib;
      in.read((char*)&attrib, sizeof(attrib));
      mdl->setAttrib(i, attrib);
    }
  }
  in.close();
}

Gfx::Texture* Scene::getDeviceTexture(const std::string& name) const{
  std::string wanted = name;
  Utilities::replaceWith(wanted, '\\', '/');
  for (size_t i = 0; i < mDeviceTextureNames.size(); ++i){
    if (mDeviceTextureNames[i] == wanted)
      return mDeviceTextures[i].get();
  }
  return nullptr;
}

unsigned Scene::addDeviceTexture(std::unique_ptr<Gfx::Texture> tex, const std::string& name){
  std::string file = name;
  Utilities::replaceWith(file, '\\', '/');
  mDeviceTextures.push_back(std::move(tex));
  mDeviceTextureNames.push_back(file);
  return (unsigned)mDeviceTextures.size();
}

Gfx::Texture* Scene::getDeviceTextureAt(unsigned index) const{
  if (index >= mDeviceTextures.size())
    return nullptr;
  return mDeviceTextures[index].get();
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

//! Delete a model
void Scene::deleteModel(const unsigned id){
  list<SceneNode*>::iterator iter;
  for (iter = mNodes.begin(); iter != mNodes.end(); iter++){
    if (id == (*iter)->getID()){
      mNodes.erase(iter);
      return;
    }
  }
}

