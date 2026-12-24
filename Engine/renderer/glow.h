#ifndef CGE_GLOW_H
#define CGE_GLOW_H

#include <cge_export.h>

#include <memory>
#include <vector>

namespace CGE{
namespace Gfx{

class DrawContext;
class Pipeline;
class RenderDevice;
class RenderTarget;
class Sampler;
class Shader;
struct PassDesc;

//! how the picture glows
struct GlowSettings{
  //! what is brighter than this (its luminance, 0 to 1) glows
  float threshold = 0.75f;
  //! the soft knee below the threshold, where the glow fades in
  float knee = 0.25f;
  //! how much of the glow is added to the picture
  float strength = 0.6f;
  //! the levels of the blur (each half the size of the one before, the
  //! first half the picture's): more levels reach farther; 1 to 8
  int levels = 5;
  //! the blur's spread at each level, in texels of that level (1 is the
  //! filter's own)
  float radius = 1;
};

//! A post-processing glow (bloom): the bright parts of a picture shine out
/*! The picture is drawn into getPictureTarget() instead of the output.
    apply() then takes its bright parts at half the size, blurs them down
    a chain of smaller targets and back up (the dual filter), adding each
    level's blur to the one above, so that the glow is bright near what
    shines and reaches far, and draws the picture with the glow added into
    the output pass. Everything is drawn
    with fullscreen.vert and the shaders glow*.frag; the targets are RGBA8,
    so it works on WebGL 2 and OpenGL ES 3.0 without float targets.

    The device's resources go with the object: delete it before the device,
    and make a new one after the device was made again. */
class CGE_API Glow{
public:
  explicit Glow(RenderDevice& device);
  ~Glow();
  Glow(const Glow&) = delete;
  Glow& operator=(const Glow&) = delete;

  //! whether the shaders and pipelines were made
  bool isValid() const;

  GlowSettings& getSettings() {return settings_;}
  const GlowSettings& getSettings() const {return settings_;}

  //! the target to draw the picture into, of the output's size in pixels
  /*! It is made again when the size changes; nullptr if it can't be made.
      It has the window's samples (RenderDevice::getSamples), so the picture
      is smoothed as the window would be; apply resolves it. */
  RenderTarget* getPictureTarget(int width, int height);

  //! the glow of the picture target, and the picture with it drawn over
  //! the whole output
  /*! Call it outside of a pass, after drawing the picture. It runs its own
      passes and then begins the output pass, which it leaves open for more
      drawing (e.g. a user interface without glow); the caller ends it.
      False (and no pass open) if the output pass can't begin. Without a
      picture target or with a strength of 0, the picture is drawn as it
      is. */
  bool apply(DrawContext& ctx, const PassDesc& output);

private:
  //! the blur's levels for a picture of the size
  bool makeLevels(int width, int height);
  //! one fullscreen pass from the source into the target (keep: onto
  //! what the target holds)
  bool pass(DrawContext& ctx, Pipeline* pipeline, RenderTarget* source, RenderTarget* target, float spread,
    bool keep = false);

  RenderDevice& device_;
  GlowSettings settings_;
  std::unique_ptr<Shader> prefilterShader_;
  std::unique_ptr<Shader> downShader_;
  std::unique_ptr<Shader> upShader_;
  std::unique_ptr<Shader> composeShader_;
  std::unique_ptr<Pipeline> prefilter_;
  std::unique_ptr<Pipeline> down_;
  std::unique_ptr<Pipeline> up_;
  std::unique_ptr<Pipeline> compose_;
  //! linear filtering for the blur, nearest for the picture
  std::unique_ptr<Sampler> linear_;
  std::unique_ptr<Sampler> nearest_;
  std::unique_ptr<RenderTarget> picture_;
  //! the multisampled target drawn into, resolved into picture_ (none without multisampling)
  std::unique_ptr<RenderTarget> multisampled_;
  //! the blur's levels, each half the size of the one before
  std::vector<std::unique_ptr<RenderTarget>> levels_;
  int levelsWidth_ = 0;
  int levelsHeight_ = 0;
};

}
}

#endif
