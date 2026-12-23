#ifndef CGE_SHADOW_MAPS_H
#define CGE_SHADOW_MAPS_H

#include <cge_export.h>

#include <functional>
#include <memory>
#include <vector>

#include <renderer/shadows.h>

namespace CGE{

class Camera;
class Light;
class Scene;

namespace Gfx{
class DrawContext;
}

//! Real-time shadows: the depth from the lights that cast shadows, in one shared atlas
/*! Each frame, before the lit pass: render draws the maps of the lights
    that cast shadows (Light::setCastShadows; which ones, and their tiles,
    by planShadows in renderer/shadows.h) and gives them to the context
    (DrawContext::setShadows), whose lit draws then look them up. Spot
    lights get one perspective view, directional lights cascades fitted to
    the camera's view, point lights (and spot lights wider than
    ShadowSettings::maxSpotCutoff) six cube faces. createResources first,
    releaseResources before the device goes. */
class CGE_API ShadowMaps{
public:
  ShadowMaps();
  ~ShadowMaps();
  ShadowMaps(const ShadowMaps&) = delete;
  ShadowMaps& operator=(const ShadowMaps&) = delete;
  //! the settings; changes take effect at the next render
  ShadowSettings& getSettings() {return mSettings;}
  const ShadowSettings& getSettings() const {return mSettings;}
  //! creates the shaders and the sampler on the context's device
  bool createResources(Gfx::DrawContext& ctx);
  //! deletes them and the atlas; before the context and its device go
  void releaseResources(Gfx::DrawContext& ctx);
  //! draws the shadow maps of lights for camera's view and gives them to the context
  /*! In a frame, outside a pass. drawCasters draws what casts shadows,
      once per view, with the context's projection, view and lit shaders
      set for the shadow map (DrawContext::isDrawingShadows is true, so
      scene nodes that don't cast leave themselves out). The context's
      projection, view, blend, depth, cull and colour-write state are kept;
      its lit shaders are reset (setLitShader(nullptr)). Without lights
      that cast shadows, the context gets none (clearShadows). */
  void render(Gfx::DrawContext& ctx, const std::vector<Light*>& lights, const Camera& camera,
    const std::function<void(Gfx::DrawContext&)>& drawCasters);
  //! the same with the scene's lights, its active camera and its opaque parts as casters
  void render(Gfx::DrawContext& ctx, Scene& scene);
  //! the shadows of the last render
  const ShadowData& getData() const {return mData;}
  //! whether the lit draws take the shadows of what doesn't move from the shadow masks (DrawContext::setShadowMask); off by default
  /*! On, the views of a light with a baked shadow (Light::hasBakedShadow)
      leave out the casters in the shadow masks
      (DrawContext::setLeaveOutBakedCasters): only what moves is drawn.
      ForwardRenderer turns it on; the light prepass, which draws without
      lightmaps, leaves it off. */
  void setUseShadowMasks(bool use) {mUseShadowMasks = use;}
  bool getUseShadowMasks() const {return mUseShadowMasks;}
private:
  struct DeviceResources;
  std::unique_ptr<DeviceResources> mDevice;
  ShadowSettings mSettings;
  ShadowAtlas mAtlas;
  ShadowData mData;
  bool mUseShadowMasks = false;
};

}

#endif
