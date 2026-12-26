#ifndef CGE_FORWARD_RENDERING
#define CGE_FORWARD_RENDERING

#include <cge_export.h>

#include "Technique.h"
#include "EnvironmentPass.h"
#include "ShadowMaps.h"
#include "mesh/mesh.h"

namespace CGE{

//! Draws the models lit by up to 8 of the scene's lights (the nearest ones to the camera)
/*! With its resources created, the lights that cast shadows (Light::setCastShadows) get them (ShadowMaps).
    The scene's environment (Scene::setEnvironment) is drawn around it: its sky, fog and tone mapping (EnvironmentPass).
    The scene's sky light, its environment's sky and light probes light the models that aren't lightmapped. The mixed lights'
    shadows of what doesn't move come from the shadow masks and the probes' occlusion, so their shadow maps
    hold only what moves (ShadowMaps::setUseShadowMasks). */
class CGE_API ForwardRenderer : public RenderTechnique{
public:
  //! the shaders of the shadow maps and the environment
  virtual bool createResources(Gfx::DrawContext& ctx);
  virtual void releaseResources(Gfx::DrawContext& ctx);
  //! draws the shadow maps, then the scene into output
  virtual void render(Gfx::DrawContext& ctx, const Gfx::PassDesc& output);
  //! draws a part of the scene into the current pass with depth testing
  /*! Leaves the blend mode as it is. Without the scene's background and tone mapping. */
  void render(Gfx::DrawContext& ctx, Mesh::DrawPart part);
  //! whether render(ctx, output) draws shadows; on by default
  void setShadowsEnabled(bool enabled) { mShadowsEnabled = enabled; }
  bool getShadowsEnabled() const { return mShadowsEnabled; }
  //! the shadow maps and their settings
  ShadowMaps& getShadowMaps() { return mShadows; }
  EnvironmentPass& getEnvironmentPass() { return mEnvironment; }
private:
  ShadowMaps mShadows;
  EnvironmentPass mEnvironment;
  bool mShadowsEnabled = true;
  bool mShadowResources = false;
};

}

#endif
