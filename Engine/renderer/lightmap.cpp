#include "lightmap.h"

#include <algorithm>
#include <cmath>

#include "../image/image.h"

using namespace CGE;

void CGE::encodeRgbm(const Vec3f& light, uint8_t rgbm[4]){
  float r = std::min(std::max(light.x, 0.0f), LIGHTMAP_RANGE);
  float g = std::min(std::max(light.y, 0.0f), LIGHTMAP_RANGE);
  float b = std::min(std::max(light.z, 0.0f), LIGHTMAP_RANGE);
  //the smallest multiplier that holds the brightest channel, so the colour keeps the most bits
  float m = std::max(std::max(r, g), b)/LIGHTMAP_RANGE;
  int mi = std::max(1, std::min(255, (int)std::ceil(m*255.0f)));
  float scale = 255.0f/(mi/255.0f*LIGHTMAP_RANGE);
  rgbm[0] = (uint8_t)std::min(255.0f, std::floor(r*scale+0.5f));
  rgbm[1] = (uint8_t)std::min(255.0f, std::floor(g*scale+0.5f));
  rgbm[2] = (uint8_t)std::min(255.0f, std::floor(b*scale+0.5f));
  rgbm[3] = (uint8_t)mi;
}

Vec3f CGE::decodeRgbm(const uint8_t rgbm[4]){
  float m = rgbm[3]/255.0f*LIGHTMAP_RANGE;
  return Vec3f(rgbm[0]/255.0f*m, rgbm[1]/255.0f*m, rgbm[2]/255.0f*m);
}

std::unique_ptr<Image> CGE::encodeRgbmImage(const std::vector<Vec3f>& light, int width, int height){
  std::unique_ptr<Image> image(new Image(4, width, height));
  uint8_t* data = image->getData();
  for (int i = 0; i < width*height; ++i)
    encodeRgbm(i < (int)light.size() ? light[i] : Vec3f(0, 0, 0), data+4*i);
  return image;
}
