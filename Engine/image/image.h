#ifndef CGE_IMAGE_H
#define CGE_IMAGE_H

#include <cge_export.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace CGE{
  class CGE_API Image{
  public:
    Image();
    Image(int channels, int width, int height);
    Image(int channels, int width, int height, unsigned char* data);
    Image(int channels, int width, int height, unsigned char* rgbdata, unsigned alphachannels, unsigned char* alphadata);
    Image(int channels, int width, int height, unsigned char* palette, unsigned char* indices);
    ~Image();
    void setFormat(int channels, int width, int height);
    void setData(unsigned char* data);
    void allocateData();
    unsigned getWidth() const {return mWidth;}
    unsigned getHeight() const {return mHeight;}
    unsigned getRowSpan() const {return mWidth*mChannels;}
    unsigned getImageSize() const {return mWidth*mChannels*mHeight;}
    unsigned char* getData() const {return mData;}
    unsigned char getPixelChannel(int x, int y, int channel) const;
    bool hasAlpha() const {return mChannels == 4;}
    unsigned getNumChannels() const {return mChannels;}
    void debugWrite(const std::string& filename);
    //! the image as PNG (8 bits per channel: grey, grey and alpha, RGB, RGBA by the channels); false if it has no pixels
    /*! level is zlib's compression level (0 to 9). The same image gives the same bytes. */
    bool encodePng(std::vector<uint8_t>& png, int level = 6) const;
    //! writes the image as a PNG file (a path in the file system, UTF-8); false if it can't
    bool savePng(const std::string& path, int level = 6) const;
    void flipHorizontally();
		void crop(int x, int y, int width, int height);
    void convertFormat(int numChannels);
    CGE::Image* convertImage(int numChannels) const;
    //! the image at half its width and height (at least 1), each pixel the mean of the 2x2 it covers
    /*! An odd last row or column is left out; a side of 1 stays 1. */
    std::unique_ptr<Image> halved() const;
    //! the image halved until neither side is larger than maxSize; nullptr if it fits already or maxSize is 0 or less
    std::unique_ptr<Image> fittedTo(int maxSize) const;
  protected:
    //! Number of channels
    //! 3 means RGB, 4 is RGBA
    int mChannels;
    //! image width
    int mWidth;
    //! image height
    int mHeight;
    //! pixel data
    unsigned char* mData;
  };
}

#endif
