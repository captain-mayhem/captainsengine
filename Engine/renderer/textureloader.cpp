#include "textureloader.h"

#include <atomic>
#include <vector>

#include "renderdevice.h"
#include "../image/image.h"
#include "../image/loader.h"
#include "../io/Tracing.h"

TR_CHANNEL(CGE_TextureLoader);

namespace CGE{
namespace Gfx{

namespace{

std::atomic<int> materialTextureLimit{0};

}

void setMaterialTextureLimit(int size){
  materialTextureLimit = size > 0 ? size : 0;
}

int getMaterialTextureLimit(){
  return materialTextureLimit;
}

std::unique_ptr<Texture> loadTexture(RenderDevice& device, const std::string& file, bool opacity, int maxSize){
  TR_USE(CGE_TextureLoader);
  std::unique_ptr<Image> image(ImageLoader::load(file.c_str()));
  if (!image){
    TR_ERROR("cannot load texture %s", file.c_str());
    return nullptr;
  }
  return createTexture(device, *image, opacity, file, maxSize);
}

std::unique_ptr<Texture> createTexture(RenderDevice& device, Image& source, bool opacity, const std::string& name, int maxSize){
  TR_USE(CGE_TextureLoader);
  std::unique_ptr<Image> fitted = source.fittedTo(maxSize);
  Image& image = fitted ? *fitted : source;
  TextureDesc desc;
  desc.width = (int)image.getWidth();
  desc.height = (int)image.getHeight();
  desc.mipLevels = 0;
  std::vector<unsigned char> rgba;
  if (opacity){
    unsigned channels = image.getNumChannels();
    unsigned pixels = image.getWidth()*image.getHeight();
    rgba.resize(pixels*4);
    for (unsigned i = 0; i < pixels; ++i){
      rgba[4*i] = rgba[4*i+1] = rgba[4*i+2] = 255;
      rgba[4*i+3] = image.getData()[channels*i];
    }
  }
  else{
    image.convertFormat(4);
    rgba.assign(image.getData(), image.getData()+image.getWidth()*image.getHeight()*4);
  }
  std::unique_ptr<Texture> texture = device.createTexture(desc, rgba.data());
  if (texture)
    device.generateMipmaps(texture.get());
  else
    TR_ERROR("cannot create texture %s", name.c_str());
  return texture;
}

}
}
