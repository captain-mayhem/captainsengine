#include "EnvironmentPass.h"

#include <algorithm>
#include <cmath>

#include <renderer/camera.h>
#include <renderer/drawcontext.h>
#include <renderer/environment.h>
#include <renderer/renderdevice.h>
#include <renderer/scene.h>
#include <renderer/shaderlibrary.h>
#include <system/engine.h>

using namespace CGE;

TR_CHANNEL(CGE_EnvironmentPass);

namespace{

void copyColor(float* dest, const Vec3f& c){
  dest[0] = c.x;
  dest[1] = c.y;
  dest[2] = c.z;
}

}

struct EnvironmentPass::DeviceResources{
  std::unique_ptr<Gfx::Shader> skyShader;
  std::unique_ptr<Gfx::Shader> toneShader;
  std::unique_ptr<Gfx::Pipeline> tonePipeline;
  std::unique_ptr<Gfx::Sampler> nearest;
  std::unique_ptr<Gfx::Sampler> panorama;
  //! drawn into with multisampling, then resolved into picture
  std::unique_ptr<Gfx::RenderTarget> multisampled;
  std::unique_ptr<Gfx::RenderTarget> picture;
  //! the window's samples the targets were made for
  int samples = 0;
  //! the size that couldn't be made, not tried again
  int failedWidth = 0;
  int failedHeight = 0;
};

EnvironmentPass::EnvironmentPass(){
}

EnvironmentPass::~EnvironmentPass(){
}

bool EnvironmentPass::createResources(Gfx::DrawContext& ctx){
  using namespace Gfx;
  RenderDevice& device = ctx.getDevice();
  mDevice = std::make_unique<DeviceResources>();
  ShaderDesc desc;
  desc.name = "engine/sky";
  if (ShaderLibrary::loadDesc("engine/fullscreen.vert", "engine/sky.frag", desc))
    mDevice->skyShader = device.createShader(desc);
  desc = ShaderDesc();
  desc.name = "engine/tonemap";
  if (ShaderLibrary::loadDesc("engine/fullscreen.vert", "engine/tonemap.frag", desc)){
    desc.textures = {{"cge_picture", 0}, {"cge_pictureDepth", 1}};
    mDevice->toneShader = device.createShader(desc);
  }
  if (mDevice->toneShader){
    PipelineDesc pipeline;
    pipeline.shader = mDevice->toneShader.get();
    pipeline.depth.test = true;
    pipeline.depth.write = true;
    pipeline.depth.compare = CompareFunc::AlwaysPass;
    pipeline.name = "tone mapping";
    mDevice->tonePipeline = device.createPipeline(pipeline);
  }
  SamplerDesc sampler;
  sampler.addressV = AddressMode::ClampToEdge;
  mDevice->panorama = device.createSampler(sampler);
  sampler.minFilter = sampler.magFilter = Filter::Nearest;
  sampler.addressU = AddressMode::ClampToEdge;
  mDevice->nearest = device.createSampler(sampler);
  if (!mDevice->skyShader || !mDevice->tonePipeline || !mDevice->panorama || !mDevice->nearest){
    mDevice.reset();
    return false;
  }
  return true;
}

void EnvironmentPass::releaseResources(Gfx::DrawContext& ctx){
  if (mDevice)
    ctx.forgetShader(mDevice->skyShader.get());
  mDevice.reset();
}

bool EnvironmentPass::createTargets(Gfx::DrawContext& ctx, int width, int height){
  using namespace Gfx;
  TR_USE(CGE_EnvironmentPass);
  RenderDevice& device = ctx.getDevice();
  DeviceResources& d = *mDevice;
  if (d.picture && d.samples == device.getSamples() && d.picture->getDesc().width == width && d.picture->getDesc().height == height)
    return true;
  if (d.failedWidth == width && d.failedHeight == height)
    return false;
  d.picture.reset();
  d.multisampled.reset();
  d.samples = device.getSamples();
  RenderTargetDesc desc;
  desc.width = width;
  desc.height = height;
  desc.colorFormats = {Format::RGBA16F};
  d.picture = device.createRenderTarget(desc);
  if (d.picture && d.samples > 1){
    desc.samples = d.samples;
    desc.sampled = false;
    d.multisampled = device.createRenderTarget(desc);
    if (!d.multisampled)
      TR_WARN("No floating-point target with %d samples: drawing without multisampling", d.samples);
  }
  if (!d.picture){
    d.failedWidth = width;
    d.failedHeight = height;
    return false;
  }
  return true;
}

Gfx::PassDesc EnvironmentPass::begin(Gfx::DrawContext& ctx, Scene& scene, const Gfx::PassDesc& output){
  using namespace Gfx;
  mActive = mPicture = false;
  const Environment& env = scene.getEnvironment();
  RenderDevice& device = ctx.getDevice();
  const int width = output.target ? output.target->getDesc().width : device.getWidth();
  const int height = output.target ? output.target->getDesc().height : device.getHeight();
  //the views of a bake show its light as it is
  if (!mDevice || !env.enabled || width <= 0 || height <= 0 || ctx.getLightingView() != DrawContext::LightingView::Lit)
    return output;
  mActive = true;
  mPicture = mUseFloatTargets && device.getCaps().floatTargets && createTargets(ctx, width, height);

  EnvironmentUniforms u;
  u.flags[0] = mPicture ? EnvironmentUniforms::LinearLight : EnvironmentUniforms::ToneMapped;
  u.flags[1] = (int)env.toneMapping;
  u.flags[2] = env.fog ? 1 : 0;
  u.flags[3] = device.getClipSpace().depthZeroToOne ? 1 : 0;
  u.tone[0] = env.exposure;
  u.tone[1] = env.white;
  copyColor(u.fog, linearColor(env.fogColor)*env.fogEnergy);
  u.fog[3] = env.fogDensity;
  u.fogParams[0] = env.fogSkyAffect;
  u.fogParams[2] = 2.0f/width;
  u.fogParams[3] = 2.0f/height;
  u.clipToView = ctx.getProjection().inverse();
  Vec3f color(0, 0, 0);
  switch (env.background){
    case Environment::Background::Clear:
      color = linearColor(Color(output.clearColor.r, output.clearColor.g, output.clearColor.b, 1));
      break;
    case Environment::Background::Color:
      color = linearColor(env.color)*env.backgroundEnergy;
      break;
    case Environment::Background::Sky:{
      u.skyFlags[0] = 1;
      const float energy = env.sky.energy*env.backgroundEnergy;
      const float groundEnergy = env.sky.groundEnergy*env.backgroundEnergy;
      copyColor(u.skyTop, linearColor(env.sky.top)*energy);
      copyColor(u.skyHorizon, linearColor(env.sky.horizon)*energy);
      copyColor(u.skyGroundBottom, linearColor(env.sky.groundBottom)*groundEnergy);
      copyColor(u.skyGroundHorizon, linearColor(env.sky.groundHorizon)*groundEnergy);
      //as in proceduralSkyLight
      u.skyCurves[0] = 0.6f/(std::max)(env.sky.curve, 1e-4f);
      u.skyCurves[1] = 0.6f/(std::max)(env.sky.groundCurve, 1e-4f);
      u.skyCurves[2] = std::cos(env.sky.sunAngle/180*3.14159265f);
      u.skyCurves[3] = 1.6f/std::pow((std::max)(env.sky.sunCurve, 1e-4f), 1.4f);
      for (const SkySun& sun : skySuns(scene.getLights())){
        int i = u.skyFlags[1]++;
        copyColor(u.sunDirection[i], sun.direction);
        u.sunDirection[i][3] = std::cos(sun.size);
        copyColor(u.sunColor[i], sun.color*env.backgroundEnergy);
      }
      break;
    }
    case Environment::Background::Panorama:
      //black if the image is missing
      if (scene.getPanorama() && scene.getPanorama()->getTexture(device)){
        u.skyFlags[0] = 2;
        color = Vec3f(1, 1, 1)*env.backgroundEnergy;
      }
      break;
  }
  copyColor(u.skyColor, color);
  ctx.setEnvironment(u);

  PassDesc pass = output;
  if (mPicture){
    pass = PassDesc();
    pass.target = mDevice->multisampled ? mDevice->multisampled.get() : mDevice->picture.get();
    pass.clearDepth = output.clearDepth;
  }
  return pass;
}

void EnvironmentPass::drawBackground(Gfx::DrawContext& ctx, Scene& scene){
  using namespace Gfx;
  if (!mActive)
    return;
  const BlendMode blend = ctx.getBlend();
  const CullMode cull = ctx.getCull();
  const bool test = ctx.getDepthTest(), write = ctx.getDepthWrite();
  const CompareFunc compare = ctx.getDepthCompare();
  ctx.setBlend(BlendMode::Opaque);
  ctx.setCull(CullMode::Off);
  ctx.setDepth(false, false);
  RenderDevice& device = ctx.getDevice();
  if (ctx.prepare(mDevice->skyShader.get(), VertexLayout(), PrimitiveType::Triangles)){
    if (ctx.getEnvironment().skyFlags[0] == 2)
      device.setTexture(SLOT_TEXTURE, scene.getPanorama()->getTexture(device), mDevice->panorama.get());
    device.draw(3);
  }
  ctx.setBlend(blend);
  ctx.setCull(cull);
  ctx.setDepth(test, write, compare);
}

bool EnvironmentPass::end(Gfx::DrawContext& ctx, const Gfx::PassDesc& output){
  using namespace Gfx;
  if (!mActive)
    return true;
  bool drawn = true;
  if (mPicture){
    RenderDevice& device = ctx.getDevice();
    drawn = !mDevice->multisampled || device.resolve(mDevice->multisampled.get(), mDevice->picture.get());
    if (drawn && (drawn = device.beginPass(output))){
      device.setPipeline(mDevice->tonePipeline.get());
      device.setTexture(0, mDevice->picture->getColorTexture(0), mDevice->nearest.get());
      device.setTexture(1, mDevice->picture->getDepthTexture(), mDevice->nearest.get());
      if (ctx.bindEnvironment())
        device.draw(3);
      device.endPass();
    }
  }
  ctx.clearEnvironment();
  mActive = mPicture = false;
  return drawn;
}
