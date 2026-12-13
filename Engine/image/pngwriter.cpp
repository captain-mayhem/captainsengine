// Image::encodePng and savePng: PNG files written with the vendored libpng.

#include "image.h"

#include <filesystem>
#include <fstream>

#include <png.h>

namespace CGE{

namespace{

void pngWrite(png_structp png, png_bytep data, png_size_t length){
  std::vector<uint8_t>* out = (std::vector<uint8_t>*)png_get_io_ptr(png);
  out->insert(out->end(), data, data + length);
}

void pngFlush(png_structp){
}

//! an error: back to encodePng
void pngError(png_structp png, png_const_charp){
  png_longjmp(png, 1);
}

void pngWarning(png_structp, png_const_charp){
}

}

bool Image::encodePng(std::vector<uint8_t>& out, int level) const{
  out.clear();
  if (!mData || mWidth <= 0 || mHeight <= 0 || mChannels < 1 || mChannels > 4)
    return false;
  png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, pngError, pngWarning);
  if (!png)
    return false;
  png_infop info = png_create_info_struct(png);
  if (!info){
    png_destroy_write_struct(&png, nullptr);
    return false;
  }
  // the rows' pointers outlive a longjmp out of libpng
  std::vector<png_bytep> rows(mHeight);
  for (int y = 0; y < mHeight; ++y)
    rows[y] = (png_bytep)mData + (size_t)y*mWidth*mChannels;
  if (setjmp(png_jmpbuf(png))){
    png_destroy_write_struct(&png, &info);
    out.clear();
    return false;
  }
  static const int types[] = {PNG_COLOR_TYPE_GRAY, PNG_COLOR_TYPE_GRAY_ALPHA, PNG_COLOR_TYPE_RGB, PNG_COLOR_TYPE_RGBA};
  png_set_write_fn(png, &out, pngWrite, pngFlush);
  png_set_compression_level(png, level < 0 ? 0 : (level > 9 ? 9 : level));
  png_set_IHDR(png, info, mWidth, mHeight, 8, types[mChannels - 1], PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
  png_write_info(png, info);
  png_write_image(png, rows.data());
  png_write_end(png, nullptr);
  png_destroy_write_struct(&png, &info);
  return true;
}

bool Image::savePng(const std::string& path, int level) const{
  std::vector<uint8_t> png;
  if (!encodePng(png, level))
    return false;
  std::ofstream out(std::filesystem::path((const char8_t*)path.c_str()), std::ios::binary);
  if (!out)
    return false;
  out.write((const char*)png.data(), (std::streamsize)png.size());
  return (bool)out;
}

}
