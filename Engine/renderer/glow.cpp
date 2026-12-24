#include "glow.h"

#include <algorithm>

#include "drawcontext.h"
#include "renderdevice.h"
#include "shaderlibrary.h"
#include "uniformstream.h"
#include "../io/Tracing.h"

TR_CHANNEL(CGE_Glow);

using namespace CGE;
using namespace CGE::Gfx;

namespace{

//! the CGE_Glow block's uniform buffer slot (glow.glsl)
const int SLOT_GLOW = 5;

//! the CGE_Glow block (std140)
struct GlowUniforms{
  float texel[4] = {0, 0, 0, 0};
  float params[4] = {0, 0, 0, 0};
};

const int MAX_LEVELS = 8;

std::unique_ptr<Shader> makeShader(RenderDevice& device, const char* fragment){
  ShaderDesc desc;
  desc.name = std::string("engine/") + fragment;
  if (!ShaderLibrary::loadDesc("engine/fullscreen.vert", std::string("engine/") + fragment, desc))
    return nullptr;
  desc.uniformBlocks.push_back({"CGE_Glow", SLOT_GLOW});
  desc.textures = {{"cge_glowSource", 0}, {"cge_glowPicture", 1}};
  return device.createShader(desc);
}

std::unique_ptr<Pipeline> makePipeline(RenderDevice& device, Shader* shader, const char* name, bool add = false){
  if (!shader)
    return nullptr;
  PipelineDesc desc;
  desc.shader = shader;
  desc.name = name;
  if (add){
    desc.blend.enabled = true;
    desc.blend.srcColor = desc.blend.dstColor = BlendFactor::One;
    desc.blend.srcAlpha = desc.blend.dstAlpha = BlendFactor::One;
  }
  return device.createPipeline(desc);
}

}

Glow::Glow(RenderDevice& device) : device_(device){
  TR_USE(CGE_Glow);
  prefilterShader_ = makeShader(device, "glow_prefilter.frag");
  downShader_ = makeShader(device, "glow_down.frag");
  upShader_ = makeShader(device, "glow_up.frag");
  composeShader_ = makeShader(device, "glow_compose.frag");
  prefilter_ = makePipeline(device, prefilterShader_.get(), "glow prefilter");
  down_ = makePipeline(device, downShader_.get(), "glow down");
  //the levels add up: the glow has every level's width
  up_ = makePipeline(device, upShader_.get(), "glow up", true);
  compose_ = makePipeline(device, composeShader_.get(), "glow compose");
  SamplerDesc sampler;
  sampler.addressU = sampler.addressV = AddressMode::ClampToEdge;
  linear_ = device.createSampler(sampler);
  sampler.minFilter = sampler.magFilter = Filter::Nearest;
  nearest_ = device.createSampler(sampler);
  if (!isValid())
    TR_ERROR("The glow's shaders or pipelines could not be made");
}

Glow::~Glow(){
}

bool Glow::isValid() const{
  return prefilter_ && down_ && up_ && compose_ && linear_ && nearest_;
}

RenderTarget* Glow::getPictureTarget(int width, int height){
  if (width <= 0 || height <= 0)
    return nullptr;
  const int samples = device_.getSamples();
  //made again when the size or the window's multisampling changed
  if (picture_ && (samples > 1) == (multisampled_ != nullptr) && picture_->getDesc().width == width &&
    picture_->getDesc().height == height)
    return samples > 1 ? multisampled_.get() : picture_.get();
  picture_.reset();
  multisampled_.reset();
  RenderTargetDesc desc;
  desc.width = width;
  desc.height = height;
  if (samples > 1){
    //depth for 3D drawing, as the window has it
    desc.depthFormat = Format::Depth24;
    desc.samples = samples;
    desc.sampled = false;
    multisampled_ = device_.createRenderTarget(desc);
    if (!multisampled_)
      return nullptr;
    //the resolved picture needs no depth
    desc.depthFormat = Format::Undefined;
    desc.samples = 1;
    desc.sampled = true;
  }
  else
    desc.depthFormat = Format::Depth24;
  picture_ = device_.createRenderTarget(desc);
  if (!picture_){
    multisampled_.reset();
    return nullptr;
  }
  return samples > 1 ? multisampled_.get() : picture_.get();
}

bool Glow::makeLevels(int width, int height){
  int wanted = (std::max)(1, (std::min)(MAX_LEVELS, settings_.levels));
  if (levelsWidth_ == width && levelsHeight_ == height && (int)levels_.size() == wanted)
    return true;
  levels_.clear();
  levelsWidth_ = width;
  levelsHeight_ = height;
  int w = width;
  int h = height;
  for (int i = 0; i < wanted; ++i){
    w = (std::max)(1, (w+1)/2);
    h = (std::max)(1, (h+1)/2);
    RenderTargetDesc desc;
    desc.width = w;
    desc.height = h;
    desc.depthFormat = Format::Undefined;
    std::unique_ptr<RenderTarget> level = device_.createRenderTarget(desc);
    if (!level){
      levels_.clear();
      levelsWidth_ = levelsHeight_ = 0;
      return false;
    }
    levels_.push_back(std::move(level));
    //a level of a single pixel is as small as it gets
    if (w == 1 && h == 1)
      break;
  }
  return true;
}

bool Glow::pass(DrawContext& ctx, Pipeline* pipeline, RenderTarget* source, RenderTarget* target, float spread,
  bool keep){
  PassDesc desc;
  desc.target = target;
  desc.colorLoad = keep ? LoadAction::Load : LoadAction::DontCare;
  desc.depthLoad = LoadAction::DontCare;
  if (!device_.beginPass(desc))
    return false;
  GlowUniforms u;
  const RenderTargetDesc& from = source->getDesc();
  const RenderTargetDesc& to = target->getDesc();
  u.texel[0] = 0.5f/from.width*spread;
  u.texel[1] = 0.5f/from.height*spread;
  u.texel[2] = 1.0f/to.width;
  u.texel[3] = 1.0f/to.height;
  u.params[0] = settings_.threshold;
  u.params[1] = settings_.knee;
  u.params[2] = settings_.strength;
  device_.setPipeline(pipeline);
  device_.setTexture(0, source->getColorTexture(0), linear_.get());
  if (ctx.getUniformStream().bind(SLOT_GLOW, u))
    device_.draw(3);
  device_.endPass();
  return true;
}

bool Glow::apply(DrawContext& ctx, const PassDesc& output){
  if (multisampled_ && picture_)
    device_.resolve(multisampled_.get(), picture_.get());
  RenderTarget* glow = nullptr;
  if (isValid() && picture_ && settings_.strength > 0){
    const RenderTargetDesc& desc = picture_->getDesc();
    if (makeLevels(desc.width, desc.height)){
      //the bright parts at half the size, then down the levels, and back
      //up, each level's blur added to the one above
      const float spread = (std::max)(0.0f, settings_.radius);
      bool ok = pass(ctx, prefilter_.get(), picture_.get(), levels_[0].get(), 1);
      for (size_t i = 1; ok && i < levels_.size(); ++i)
        ok = pass(ctx, down_.get(), levels_[i-1].get(), levels_[i].get(), spread);
      for (size_t i = levels_.size()-1; ok && i > 0; --i)
        ok = pass(ctx, up_.get(), levels_[i].get(), levels_[i-1].get(), spread, true);
      if (ok)
        glow = levels_[0].get();
    }
  }

  if (!device_.beginPass(output))
    return false;
  if (!isValid() || !picture_)
    return true;
  const int width = output.target ? output.target->getDesc().width : device_.getWidth();
  const int height = output.target ? output.target->getDesc().height : device_.getHeight();
  GlowUniforms u;
  u.texel[2] = 1.0f/(std::max)(1, width);
  u.texel[3] = 1.0f/(std::max)(1, height);
  u.params[2] = glow ? settings_.strength : 0;
  device_.setPipeline(compose_.get());
  device_.setTexture(0, (glow ? glow : picture_.get())->getColorTexture(0), linear_.get());
  device_.setTexture(1, picture_->getColorTexture(0), nearest_.get());
  if (ctx.getUniformStream().bind(SLOT_GLOW, u))
    device_.draw(3);
  return true;
}
