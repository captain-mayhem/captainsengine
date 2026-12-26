#ifndef CGE_LIGHT_PREPASS_H
#define CGE_LIGHT_PREPASS_H

#include <cge_export.h>

#include <memory>

#include "Technique.h"
#include "Forward.h"

namespace CGE{

//! Deferred lighting: the opaque surfaces' normals, colours and depth go
//! into a G-buffer, every light is added up in a light buffer, and the two
//! are composed into the output; transparent surfaces are drawn forward on top
/*! The lights that cast shadows get them as in ForwardRenderer (ShadowMaps),
    and the scene's environment is drawn around it (EnvironmentPass). */
class CGE_API LightPrepassRenderer : public RenderTechnique{
public:
  LightPrepassRenderer();
  virtual ~LightPrepassRenderer();
  virtual void setScene(Scene& scene) { mTransRend.setScene(scene); RenderTechnique::setScene(scene); }
  virtual bool createResources(Gfx::DrawContext& ctx);
  virtual void releaseResources(Gfx::DrawContext& ctx);
  //! the output target needs a depth buffer
  virtual void render(Gfx::DrawContext& ctx, const Gfx::PassDesc& output);
  //! whether it draws shadows; on by default
  void setShadowsEnabled(bool enabled) { mShadowsEnabled = enabled; }
  bool getShadowsEnabled() const { return mShadowsEnabled; }
  //! the shadow maps and their settings
  ShadowMaps& getShadowMaps() { return mShadows; }
  EnvironmentPass& getEnvironmentPass() { return mEnvironment; }
private:
  //! the render device's shaders, pipelines and buffers
  struct DeviceResources;
  //! (re)creates the G-buffer and the light buffer at the output's size; bright: for light above white
  bool createTargets(Gfx::RenderDevice& device, int width, int height, bool bright);
  std::unique_ptr<DeviceResources> mDevice;
  //! the forward renderer for transparent parts
  ForwardRenderer mTransRend;
  ShadowMaps mShadows;
  EnvironmentPass mEnvironment;
  bool mShadowsEnabled = true;
};

}

#endif
