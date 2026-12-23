#include "ShadowMaps.h"

#include <mesh/mesh.h>
#include <renderer/camera.h>
#include <renderer/drawcontext.h>
#include <renderer/light.h>
#include <renderer/renderdevice.h>
#include <renderer/scene.h>
#include <io/Tracing.h>

using namespace CGE;

TR_CHANNEL(CGE_ShadowMaps);

struct ShadowMaps::DeviceResources{
  //! the depth shaders: plain, with vertex colours, skinned, skinned with vertex colours
  std::unique_ptr<Gfx::Shader> shaders[4];
  std::unique_ptr<Gfx::Sampler> sampler;
  std::unique_ptr<Gfx::RenderTarget> atlas;
};

ShadowMaps::ShadowMaps() : mAtlas(mSettings.atlasSize){
}

ShadowMaps::~ShadowMaps(){
}

bool ShadowMaps::createResources(Gfx::DrawContext& ctx){
  using namespace Gfx;
  RenderDevice& device = ctx.getDevice();
  mDevice = std::make_unique<DeviceResources>();
  const char* names[4] = {"engine/shadow_depth", "engine/shadow_depth_vertex_color", "engine/shadow_depth_skinned",
    "engine/shadow_depth_vertex_color_skinned"};
  const std::vector<std::string> defines[4] = {{}, {"CGE_VERTEX_COLOR"}, {"CGE_SKINNED"}, {"CGE_VERTEX_COLOR", "CGE_SKINNED"}};
  for (int i = 0; i < 4; ++i){
    ShaderDesc desc;
    desc.name = names[i];
    if (ShaderLibrary::loadDesc("engine/lit.vert", "engine/shadow_depth.frag", desc, defines[i]))
      mDevice->shaders[i] = device.createShader(desc);
    if (!mDevice->shaders[i]){
      releaseResources(ctx);
      return false;
    }
  }
  //compared with the depth and filtered: four texels blended per lookup
  SamplerDesc sampler;
  sampler.compare = true;
  sampler.compareFunc = CompareFunc::LessEqual;
  sampler.addressU = sampler.addressV = AddressMode::ClampToEdge;
  mDevice->sampler = device.createSampler(sampler);
  if (!mDevice->sampler){
    releaseResources(ctx);
    return false;
  }
  return true;
}

void ShadowMaps::releaseResources(Gfx::DrawContext& ctx){
  if (!mDevice)
    return;
  //the context mustn't keep the atlas
  if (ctx.hasShadows() && mDevice->atlas && ctx.getShadows().atlas == mDevice->atlas->getDepthTexture())
    ctx.clearShadows();
  for (auto& shader : mDevice->shaders)
    ctx.forgetShader(shader.get());
  mDevice.reset();
  mData = ShadowData();
}

void ShadowMaps::render(Gfx::DrawContext& ctx, const std::vector<Light*>& lights, const Camera& camera,
  const std::function<void(Gfx::DrawContext&)>& drawCasters){
  using namespace Gfx;
  TR_USE(CGE_ShadowMaps);
  //the atlas mustn't be bound while it is drawn into
  ctx.clearShadows();
  if (!mDevice)
    return;
  RenderDevice& device = ctx.getDevice();
  if (mAtlas.getSize() != mSettings.atlasSize || !mDevice->atlas){
    mAtlas = ShadowAtlas(mSettings.atlasSize);
    mDevice->atlas.reset();
    RenderTargetDesc desc;
    desc.width = desc.height = mAtlas.getSize();
    desc.colorFormats.clear();
    desc.depthFormat = Format::Depth24;
    mDevice->atlas = device.createRenderTarget(desc);
    if (!mDevice->atlas){
      TR_ERROR("no shadow atlas of %d x %d texels", desc.width, desc.height);
      return;
    }
  }
  const Frustum& frustum = camera.getFrustum();
  planShadows(lights, camera.getViewMatrix(), frustum.getAngle(), frustum.getRatio(), frustum.getNearDist(),
    frustum.getFarDist(), mSettings, mAtlas, mData);
  mData.atlas = mDevice->atlas->getDepthTexture();
  mData.sampler = mDevice->sampler.get();
  if (mData.lights.empty())
    return;

  PassDesc pass;
  pass.target = mDevice->atlas.get();
  pass.colorLoad = LoadAction::DontCare;
  pass.depthLoad = LoadAction::Clear;
  pass.clearDepth = 1;
  if (!device.beginPass(pass))
    return;
  Matrix projection = ctx.getProjection();
  Matrix view = ctx.getView();
  BlendMode blend = ctx.getBlend();
  bool depthTest = ctx.getDepthTest();
  bool depthWrite = ctx.getDepthWrite();
  CompareFunc depthCompare = ctx.getDepthCompare();
  CullMode cull = ctx.getCull();
  bool colorWrite = ctx.getColorWrite();
  ctx.setLitShader(mDevice->shaders[0].get(), mDevice->shaders[1].get(), mDevice->shaders[2].get(), mDevice->shaders[3].get());
  ctx.setDrawingShadows(true);
  ctx.setBlend(BlendMode::Opaque);
  ctx.setDepth(true, true, CompareFunc::LessEqual);
  //both sides cast: single-sided walls and floors too
  ctx.setCull(CullMode::Off);
  ctx.setColorWrite(false);
  //the light of each view: one with a baked shadow draws only what moves
  std::vector<const Light*> lightOf(mData.views.size(), nullptr);
  for (const LightShadow& shadow : mData.lights){
    for (int v = shadow.firstView; v < shadow.firstView+shadow.viewCount && v < (int)lightOf.size(); ++v)
      lightOf[v] = shadow.light;
  }
  for (size_t v = 0; v < mData.views.size(); ++v){
    const ShadowView& shadowView = mData.views[v];
    ctx.setLeaveOutBakedCasters(mUseShadowMasks && lightOf[v] && lightOf[v]->hasBakedShadow());
    Viewport viewport;
    viewport.x = (float)shadowView.tile.x;
    viewport.y = (float)shadowView.tile.y;
    viewport.width = (float)shadowView.tile.width;
    viewport.height = (float)shadowView.tile.height;
    device.setViewport(viewport);
    device.setScissor(shadowView.tile);
    ctx.setProjection(device.adjustProjection(shadowView.projection));
    ctx.setView(shadowView.view);
    drawCasters(ctx);
  }
  device.endPass();
  ctx.setLeaveOutBakedCasters(false);
  ctx.setLitShader(nullptr);
  ctx.setDrawingShadows(false);
  ctx.setColorWrite(colorWrite);
  ctx.setCull(cull);
  ctx.setDepth(depthTest, depthWrite, depthCompare);
  ctx.setBlend(blend);
  ctx.setProjection(projection);
  ctx.setView(view);
  ctx.setShadows(mData);
}

void ShadowMaps::render(Gfx::DrawContext& ctx, Scene& scene){
  Camera* camera = scene.getActiveCam();
  if (!camera){
    ctx.clearShadows();
    return;
  }
  render(ctx, scene.getLights(), *camera, [&scene](Gfx::DrawContext& context){
    scene.render(context, Mesh::DRAW_OPAQUE);
  });
}
