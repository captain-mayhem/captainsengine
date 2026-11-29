#include "material.h"
#include <system/file.h>
#include <system/engine.h>
#include <image/image.h>
#include "renderdevice.h"
#include "textureloader.h"

using namespace CGE;

MaterialTexture::MaterialTexture(std::unique_ptr<Image> image, std::string const& name) :
  mName(name), mImage(std::move(image)), mDevice(nullptr){
}

MaterialTexture::~MaterialTexture(){
}

Gfx::Texture* MaterialTexture::getTexture(Gfx::RenderDevice& device){
  if (mDevice)
    return mDevice == &device ? mTexture.get() : nullptr;
  mDevice = &device;
  if (mImage)
    mTexture = Gfx::createTexture(device, *mImage, false, mName);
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
