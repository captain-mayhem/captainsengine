#include "material.h"
#include <system/file.h>
#include <system/engine.h>
#include <image/image.h>
#include <image/loader.h>
#include <platform/assets.h>
#include "renderdevice.h"
#include "textureloader.h"

#include <map>
#include <mutex>

using namespace CGE;

MaterialTexture::MaterialTexture(std::unique_ptr<Image> image, std::string const& name) :
  mName(name), mImage(std::move(image)), mDevice(nullptr){
}

MaterialTexture::~MaterialTexture(){
}

namespace{

//! the shared textures by normalised path; an entry whose texture is gone is replaced or removed later
std::mutex sharedMutex;
std::map<std::string, std::weak_ptr<MaterialTexture>> sharedTextures;

}

std::string MaterialTexture::normalizePath(std::string const& path){
  std::string slashed = path;
  for (char& c : slashed){
    if (c == '\\')
      c = '/';
  }
  bool absolute = !slashed.empty() && slashed[0] == '/';
  std::vector<std::string> parts;
  size_t start = 0;
  while (start <= slashed.size()){
    size_t end = slashed.find('/', start);
    if (end == std::string::npos)
      end = slashed.size();
    std::string part = slashed.substr(start, end - start);
    if (part == ".." && !parts.empty() && parts.back() != "..")
      parts.pop_back();
    else if (!part.empty() && part != ".")
      parts.push_back(part);
    start = end + 1;
  }
  std::string result = absolute ? "/" : "";
  for (size_t i = 0; i < parts.size(); ++i){
    if (i > 0)
      result += '/';
    result += parts[i];
  }
  return result;
}

std::shared_ptr<MaterialTexture> MaterialTexture::findShared(std::string const& path){
  std::string key = normalizePath(path);
  std::lock_guard<std::mutex> lock(sharedMutex);
  auto found = sharedTextures.find(key);
  if (found == sharedTextures.end())
    return nullptr;
  std::shared_ptr<MaterialTexture> texture = found->second.lock();
  if (!texture)
    sharedTextures.erase(found);
  return texture;
}

std::shared_ptr<MaterialTexture> MaterialTexture::addShared(std::string const& path, std::unique_ptr<Image> image){
  std::string key = normalizePath(path);
  std::lock_guard<std::mutex> lock(sharedMutex);
  std::weak_ptr<MaterialTexture>& entry = sharedTextures[key];
  if (std::shared_ptr<MaterialTexture> existing = entry.lock())
    return existing;
  std::shared_ptr<MaterialTexture> texture = std::make_shared<MaterialTexture>(std::move(image), key);
  texture->mPath = key;
  entry = texture;
  // the entries of textures no longer in use go, so the map doesn't grow with every image ever loaded
  for (auto it = sharedTextures.begin(); it != sharedTextures.end();){
    if (it->second.expired())
      it = sharedTextures.erase(it);
    else
      ++it;
  }
  return texture;
}

std::shared_ptr<MaterialTexture> MaterialTexture::fromFile(std::string const& path){
  std::string normalized = normalizePath(path);
  // named after the file, so the name doesn't carry the machine's folders
  size_t slash = normalized.find_last_of('/');
  std::string name = slash == std::string::npos ? normalized : normalized.substr(slash + 1);
  size_t dot = name.find_last_of('.');
  if (dot != std::string::npos && dot > 0)
    name.erase(dot);
  std::shared_ptr<MaterialTexture> texture = std::make_shared<MaterialTexture>(nullptr, name);
  texture->mPath = normalized;
  return texture;
}

Gfx::Texture* MaterialTexture::getTexture(Gfx::RenderDevice& device){
  if (mDevice)
    return mDevice == &device ? mTexture.get() : nullptr;
  mDevice = &device;
  // a texture of a file (fromFile) reads its image now
  if (!mImage && !mPath.empty()){
    std::vector<uint8> bytes;
    if (Assets::load(mPath, bytes) && !bytes.empty())
      mImage.reset(ImageLoader::load(bytes.data(), (unsigned)bytes.size(), ImageLoader::determineType(mPath)));
  }
  if (mImage)
    mTexture = Gfx::createTexture(device, *mImage, false, mName, Gfx::getMaterialTextureLimit());
  mImage.reset();
  return mTexture.get();
}

Material::Material(std::string const& name) : mName(name), mAlphaMode(AlphaMode::Default), mAlphaCutoff(0.5f), mDoubleSided(false),
  mShading(Shading::Phong), mMetallic(0.0f), mRoughness(1.0f), mEmissive(0, 0, 0, 1), mEmissiveStrength(1.0f), mNormalScale(1.0f), mOcclusionStrength(1.0f){
  mAmbient = Color(0.0f,0.0f,0.0f,1.0f);
  mDiffuse = Color(1.0f,1.0f,1.0f,1.0f);
  mSpecular = Color(0.0f,0.0f,0.0f,1.0f);
  mSpecPower = 10.0f;
  mOpacity = 1.0f;
}

Material::~Material(){
}

namespace{

//! the text from a place of a line on, without the spaces and line end after it (\r\n too: files from Windows)
std::string restOfLine(const char* from){
  while (*from == ' ' || *from == '\t')
    ++from;
  std::string text(from);
  while (!text.empty() && isspace((unsigned char)text.back()))
    text.pop_back();
  return text;
}

}

bool Material::loadFromMTL(std::string const& filename, std::vector<Material*>& materials){
  FILE* f = fopen(filename.c_str(), "r");
  if (!f)
    return false;

  char line[2000];
  char* pos;
  
  Material* currMat = NULL;
  Color col;

  while (fgets(line, 2000, f)){
    switch (line[0]){
    case 'd':
      {
        float opacity = strtof(line + 2, NULL);
        currMat->setOpacity(opacity);
      }
      break;
    case 'm':
      if (memcmp(line, "map_Kd", 6) == 0){
        std::string texture = restOfLine(line + 7);
        std::string path = Filesystem::getPathComponent(filename);
        texture = Filesystem::combinePath(path, texture);
        currMat->setDiffuseTexFile(texture);
      }
      else if (memcmp(line, "map_d", 5) == 0){
        std::string texture = restOfLine(line + 6);
        std::string path = Filesystem::getPathComponent(filename);
        texture = Filesystem::combinePath(path, texture);
        currMat->setOpacityTexFile(texture);
      }
      break;
    case 'n':
      if (memcmp(line, "newmtl", 6) == 0){
        std::string mtl = restOfLine(line + 7);
        if (currMat != NULL)
          materials.push_back(currMat);
        currMat = new Material(mtl);
      }
      break;
    case 'N':
      if (line[1] == 's'){
        float exp = strtof(line+3, NULL);
        currMat->setPower(exp);
      }
      break;
    case 'K':
      col.r = strtof(line + 3, &pos);
      col.g = strtof(pos+1, &pos);
      col.b = strtof(pos+1, &pos);
      if (line[1] == 'd')
        currMat->setDiffuse(col);
      else if (line[1] == 'a')
        currMat->setAmbient(col);
      else if (line[1] == 's')
        currMat->setSpecular(col);
      break;
    }
  }
  if (currMat)
    materials.push_back(currMat);

  fclose(f);
  return true;
}
