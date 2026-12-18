#ifndef CGE_TEXTURE_LOADER_H
#define CGE_TEXTURE_LOADER_H

#include <cge_export.h>

#include <memory>
#include <string>

namespace CGE{
class Image;
namespace Gfx{

class RenderDevice;
class Texture;

//! loads an image file (an asset) as an RGBA8 texture with a full mip chain; nullptr if it can't
/*! With opacity, the texture is white with the image's first channel as
    alpha, as a material's opacity texture needs. With maxSize above 0, a
    larger image is halved until neither side is larger (Image::fittedTo). */
CGE_API std::unique_ptr<Texture> loadTexture(RenderDevice& device, const std::string& file, bool opacity = false, int maxSize = 0);
//! an image as an RGBA8 texture with a full mip chain, as loadTexture makes it; nullptr if it can't
/*! The image is converted to RGBA (and halved to fit maxSize, as in
    loadTexture). name: for the message if it fails. */
CGE_API std::unique_ptr<Texture> createTexture(RenderDevice& device, Image& image, bool opacity, const std::string& name, int maxSize = 0);

//! sets the largest width or height of the textures of models and levels (materials); 0 for no limit
/*! A larger image is halved when it is loaded until it fits, so a platform
    with less memory (the web) can draw smaller textures from the same files.
    The engine sets it at startup from engine.ini's maxMaterialTextureSize.
    Textures loaded before keep their size. Other textures (loadTexture's
    sprites, atlases and pictures) are not limited. */
CGE_API void setMaterialTextureLimit(int size);
//! the largest width or height of materials' textures (setMaterialTextureLimit); 0 for no limit
CGE_API int getMaterialTextureLimit();

}
}

#endif
