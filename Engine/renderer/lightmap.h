#ifndef CGE_LIGHTMAP_H
#define CGE_LIGHTMAP_H

#include <cge_export.h>

#include <cstdint>
#include <memory>
#include <vector>

#include "../math/vector.h"

namespace CGE{

class Image;

//! Lightmaps: the light baked onto static surfaces, kept as RGBM images
/*! A lightmap's texel holds the light that reaches the surface there,
    linear, in the units of the lights' colours: a white light (in linear
    colours) shining straight onto a surface gives 1. The lit shaders' lightmap
    variants take it as the light from everywhere (in place of the
    ambient light) and as the static lights' diffuse light
    (BuiltinShader::LitLightmap, Light::Static).

    The images are RGBM, which every platform reads in 8 bits per channel:
    the light is rgb*a*LIGHTMAP_RANGE, the colour and its multiplier from
    0 to 1. Light above LIGHTMAP_RANGE is clamped to it. */

//! the largest light a lightmap's texel holds (CGE_LIGHTMAP_RANGE in lighting.glsl)
const float LIGHTMAP_RANGE = 8.0f;

//! a light (linear, at least 0) as RGBM
CGE_API void encodeRgbm(const Vec3f& light, uint8_t rgbm[4]);
//! the light of an RGBM texel
CGE_API Vec3f decodeRgbm(const uint8_t rgbm[4]);
//! an image of lights (width*height of them, row by row from the top) as an RGBA image in RGBM
CGE_API std::unique_ptr<Image> encodeRgbmImage(const std::vector<Vec3f>& light, int width, int height);

}

#endif
