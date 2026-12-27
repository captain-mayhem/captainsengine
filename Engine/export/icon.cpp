#include "icon.h"

#include <algorithm>
#include <cstring>
#include <fstream>
#include <iterator>

#ifdef WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif

#include "../image/image.h"
#include "../image/loader.h"

namespace CGE{

std::unique_ptr<Image> ExportIcon::load(const std::filesystem::path& file){
  std::ifstream in(file, std::ios::binary);
  std::vector<char> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  ImageLoader::Type type = ImageLoader::UNKNOWN;
  if (data.size() > 8 && memcmp(data.data(), "\x89PNG", 4) == 0)
    type = ImageLoader::PNG;
  else if (data.size() > 8 && memcmp(data.data(), "\xff\xd8", 2) == 0)
    type = ImageLoader::JPG;
  if (type == ImageLoader::UNKNOWN)
    return nullptr;
  std::unique_ptr<Image> image(ImageLoader::load(data.data(), (unsigned)data.size(), type));
  if (!image || !image->getData() || image->getWidth() == 0 || image->getHeight() == 0)
    return nullptr;
  const int width = (int)image->getWidth();
  const int height = (int)image->getHeight();
  const int channels = (int)image->getNumChannels();
  const int size = (std::max)(width, height);
  std::unique_ptr<Image> icon(new Image(4, size, size));
  icon->allocateData();
  memset(icon->getData(), 0, icon->getImageSize());
  for (int y = 0; y < height; ++y){
    const unsigned char* from = image->getData()+(size_t)y*width*channels;
    unsigned char* to = icon->getData()+((size_t)(y+(size-height)/2)*size+(size-width)/2)*4;
    for (int x = 0; x < width; ++x, from += channels, to += 4){
      //grey, grey and alpha, RGB or RGBA
      for (int c = 0; c < 3; ++c)
        to[c] = from[channels >= 3 ? c : 0];
      to[3] = channels == 4 ? from[3] : channels == 2 ? from[1] : 255;
    }
  }
  return icon;
}

std::unique_ptr<Image> ExportIcon::resized(const Image& icon, int size){
  const int from = (int)icon.getWidth();
  std::unique_ptr<Image> ret(new Image(4, size, size));
  ret->allocateData();
  const double scale = (double)from/size;
  for (int y = 0; y < size; ++y){
    for (int x = 0; x < size; ++x){
      //the mean of what the pixel covers, each by its area and its alpha
      const double x0 = x*scale, x1 = (x+1)*scale, y0 = y*scale, y1 = (y+1)*scale;
      double sum[4] = {0, 0, 0, 0};
      double area = 0;
      for (int v = (int)y0; v < from && v < y1; ++v){
        const double high = (std::min)(y1, v+1.0)-(std::max)(y0, (double)v);
        for (int u = (int)x0; u < from && u < x1; ++u){
          const double part = high*((std::min)(x1, u+1.0)-(std::max)(x0, (double)u));
          const unsigned char* pixel = icon.getData()+((size_t)v*from+u)*4;
          area += part;
          sum[3] += part*pixel[3];
          for (int c = 0; c < 3; ++c)
            sum[c] += part*pixel[3]*pixel[c];
        }
      }
      unsigned char* to = ret->getData()+((size_t)y*size+x)*4;
      for (int c = 0; c < 3; ++c)
        to[c] = (unsigned char)(sum[3] > 0 ? sum[c]/sum[3]+0.5 : 0);
      to[3] = (unsigned char)(area > 0 ? sum[3]/area+0.5 : 0);
    }
  }
  return ret;
}

#ifdef WIN32
namespace{

void add16(std::vector<uint8_t>& data, unsigned value){
  data.push_back((uint8_t)value);
  data.push_back((uint8_t)(value >> 8));
}

void add32(std::vector<uint8_t>& data, unsigned value){
  add16(data, value & 0xffff);
  add16(data, value >> 16);
}

//! an icon's picture as a bitmap: its header, the rows from the bottom as BGRA, and an empty mask (the alpha counts)
std::vector<uint8_t> toBitmap(const Image& image){
  const unsigned size = image.getWidth();
  std::vector<uint8_t> data;
  add32(data, 40);
  add32(data, size);
  add32(data, size*2);
  add16(data, 1);
  add16(data, 32);
  for (int i = 0; i < 6; ++i)
    add32(data, 0);
  for (unsigned y = size; y-- > 0;){
    const unsigned char* row = image.getData()+(size_t)y*size*4;
    for (unsigned x = 0; x < size; ++x, row += 4)
      data.insert(data.end(), {row[2], row[1], row[0], row[3]});
  }
  data.resize(data.size()+(size_t)((size+31)/32*4)*size, 0);
  return data;
}

}

bool ExportIcon::setProgramIcon(const std::filesystem::path& program, const Image& icon){
  HANDLE update = BeginUpdateResourceW(program.c_str(), FALSE);
  if (!update)
    return false;
  const WORD language = MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL);
  const int sizes[] = {16, 24, 32, 48, 64, 128, 256};
  std::vector<uint8_t> group;
  add16(group, 0);
  add16(group, 1);
  add16(group, (unsigned)std::size(sizes));
  bool good = true;
  WORD id = 0;
  for (int size : sizes){
    std::unique_ptr<Image> image = resized(icon, size);
    std::vector<uint8_t> data;
    //the largest as PNG, as Windows' own icons have it
    if (size < 256)
      data = toBitmap(*image);
    else
      good = image->encodePng(data) && good;
    good = good && UpdateResourceW(update, MAKEINTRESOURCEW(3) /*RT_ICON*/, MAKEINTRESOURCEW(++id), language, data.data(), (DWORD)data.size());
    //0 is 256
    group.push_back((uint8_t)size);
    group.push_back((uint8_t)size);
    group.push_back(0);
    group.push_back(0);
    add16(group, 1);
    add16(group, 32);
    add32(group, (unsigned)data.size());
    add16(group, id);
  }
  good = good && UpdateResourceW(update, MAKEINTRESOURCEW(14) /*RT_GROUP_ICON*/, MAKEINTRESOURCEW(1), language, group.data(), (DWORD)group.size());
  return EndUpdateResourceW(update, !good) && good;
}
#else
bool ExportIcon::setProgramIcon(const std::filesystem::path&, const Image&){
  return false;
}
#endif

}
