#ifndef CGE_ENVIRONMENT_PASS_H
#define CGE_ENVIRONMENT_PASS_H

#include <cge_export.h>

#include <memory>

namespace CGE{

class Scene;

namespace Gfx{
class DrawContext;
struct PassDesc;
}

//! Draws a scene's environment (Scene::setEnvironment) around what a render technique draws
/*! begin says where the scene is to be drawn: into a floating-point picture
    of the output's size, with the window's samples, whose colours are linear
    light of any brightness. drawBackground draws the sky or colour behind
    it. end tone-maps the picture into the output, with its depth, so later
    passes that keep the output's depth are hidden behind the scene.

    Where there are no floating-point targets (Caps::floatTargets), the lit
    shaders tone-map their colours themselves, straight into the output;
    only what blends looks a little different.

    A scene without an environment is drawn into the output as before.
    Meanwhile only the lit shaders and the background know what to write:
    others in the scene (BuiltinShader::Color, own ones) have to call
    cge_writeLight (environment.glsl).

    ForwardRenderer and LightPrepassRenderer use it. */
class CGE_API EnvironmentPass{
public:
  EnvironmentPass();
  ~EnvironmentPass();
  EnvironmentPass(const EnvironmentPass&) = delete;
  EnvironmentPass& operator=(const EnvironmentPass&) = delete;
  bool createResources(Gfx::DrawContext& ctx);
  //! before the context and its device go
  void releaseResources(Gfx::DrawContext& ctx);
  //! the pass to draw the scene in; outside passes, with the scene's projection set
  /*! It clears its target. The context has the environment
      (DrawContext::setEnvironment) until end. */
  Gfx::PassDesc begin(Gfx::DrawContext& ctx, Scene& scene, const Gfx::PassDesc& output);
  //! first in the scene's pass; the context's blend, depth and cull state stay
  void drawBackground(Gfx::DrawContext& ctx, Scene& scene);
  //! after the scene's pass; false if the output's pass couldn't begin
  bool end(Gfx::DrawContext& ctx, const Gfx::PassDesc& output);
  //! whether the scene is drawn with an environment (between begin and end)
  bool isActive() const {return mActive;}
  //! draws without floating-point targets, as on devices without them
  void setFloatTargets(bool use) {mUseFloatTargets = use;}
private:
  struct DeviceResources;
  bool createTargets(Gfx::DrawContext& ctx, int width, int height);
  std::unique_ptr<DeviceResources> mDevice;
  bool mUseFloatTargets = true;
  bool mActive = false;
  //! into the floating-point picture
  bool mPicture = false;
};

}

#endif
