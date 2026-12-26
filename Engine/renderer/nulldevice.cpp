#include "nulldevice.h"

#include <cstring>
#include <vector>

using namespace CGE::Gfx;

namespace{

class NullBuffer : public Buffer{
public:
  explicit NullBuffer(const BufferDesc& desc) : Buffer(desc) {}
};

class NullTexture : public Texture{
public:
  explicit NullTexture(const TextureDesc& desc) : Texture(desc) {}
};

class NullSampler : public Sampler{
public:
  explicit NullSampler(const SamplerDesc& desc) : Sampler(desc) {}
};

class NullShader : public Shader{
public:
  NullShader(const std::string& name, bool compute) : Shader(name, compute) {}
};

class NullPipeline : public Pipeline{
public:
  explicit NullPipeline(const PipelineDesc& desc) : Pipeline(desc) {}
};

class NullComputePipeline : public ComputePipeline{
public:
  explicit NullComputePipeline(const ComputePipelineDesc& desc) : ComputePipeline(desc) {}
};

class NullTimer : public Timer{
public:
  //! a measurement ended (it took no time)
  bool measured = false;
};

class NullRenderTarget : public RenderTarget{
public:
  explicit NullRenderTarget(const RenderTargetDesc& desc) : RenderTarget(desc){
    //a multisampled target's attachments aren't textures
    if (desc.samples > 1)
      return;
    TextureDesc tex;
    tex.width = desc.width;
    tex.height = desc.height;
    tex.sampled = desc.sampled;
    tex.renderTarget = true;
    for (Format fmt : desc.colorFormats){
      tex.format = fmt;
      colors_.push_back(std::make_unique<NullTexture>(tex));
    }
    if (desc.depthFormat != Format::Undefined){
      tex.format = desc.depthFormat;
      depth_ = std::make_unique<NullTexture>(tex);
    }
  }
  Texture* getColorTexture(int idx) const override{
    return idx >= 0 && idx < (int)colors_.size() ? colors_[idx].get() : nullptr;
  }
  Texture* getDepthTexture() const override {return depth_.get();}
private:
  std::vector<std::unique_ptr<NullTexture> > colors_;
  std::unique_ptr<NullTexture> depth_;
};

}

NullDevice::NullDevice(){
  frames_ = 0;
  draws_ = 0;
  instances_ = 0;
  dispatches_ = 0;
}

bool NullDevice::doInit(const NativeWindow& window, const DeviceDesc& desc){
  caps_.maxTextureSize = 16384;
  caps_.maxTextureLayers = 2048;
  caps_.maxColorAttachments = MAX_COLOR_ATTACHMENTS;
  caps_.maxVertexAttributes = MAX_VERTEX_ATTRIBUTES;
  caps_.maxUniformBufferSize = 65536;
  caps_.uniformBufferOffsetAlignment = 256;
  caps_.maxAnisotropy = 16;
  caps_.maxSamples = 8;
  caps_.wireframe = true;
  //like OpenGL 4.3's minimums, so code that dispatches can be tested without a GPU
  caps_.compute = true;
  for (int i = 0; i < 3; i++)
    caps_.maxComputeWorkGroupCount[i] = 65535;
  caps_.maxComputeWorkGroupSize[0] = caps_.maxComputeWorkGroupSize[1] = 1024;
  caps_.maxComputeWorkGroupSize[2] = 64;
  caps_.maxComputeWorkGroupInvocations = 1024;
  caps_.maxComputeSharedMemorySize = 32768;
  caps_.maxStorageBufferSize = 1 << 27;
  caps_.storageBufferOffsetAlignment = 256;
  caps_.maxVertexStorageBuffers = MAX_STORAGE_BUFFERS;
  caps_.timers = true;
  caps_.floatTargets = true;
  samples_ = desc.samples < 1 ? 1 : desc.samples > caps_.maxSamples ? caps_.maxSamples : desc.samples;
  return true;
}

std::unique_ptr<Timer> NullDevice::createTimer(){
  return std::make_unique<NullTimer>();
}

void NullDevice::doEndTimer(Timer* timer){
  ((NullTimer*)timer)->measured = true;
}

bool NullDevice::doGetTimerResult(Timer* timer, double& milliseconds, bool wait){
  if (!((NullTimer*)timer)->measured)
    return false;
  milliseconds = 0;
  return true;
}

std::unique_ptr<Buffer> NullDevice::createBuffer(const BufferDesc& desc, const void* data){
  return std::make_unique<NullBuffer>(desc);
}

std::unique_ptr<Texture> NullDevice::createTexture(const TextureDesc& desc, const void* data){
  return std::make_unique<NullTexture>(desc);
}

std::unique_ptr<Sampler> NullDevice::createSampler(const SamplerDesc& desc){
  return std::make_unique<NullSampler>(desc);
}

std::unique_ptr<RenderTarget> NullDevice::createRenderTarget(const RenderTargetDesc& desc){
  RenderTargetDesc clamped = desc;
  clamped.samples = desc.samples < 1 ? 1 : desc.samples > caps_.maxSamples ? caps_.maxSamples : desc.samples;
  return std::make_unique<NullRenderTarget>(clamped);
}

std::unique_ptr<Shader> NullDevice::createShader(const ShaderDesc& desc){
  return std::make_unique<NullShader>(desc.name, !desc.computeSource.empty());
}

std::unique_ptr<Pipeline> NullDevice::createPipeline(const PipelineDesc& desc){
  return std::make_unique<NullPipeline>(desc);
}

std::unique_ptr<ComputePipeline> NullDevice::createComputePipeline(const ComputePipelineDesc& desc){
  if (!desc.shader || !desc.shader->isCompute())
    return nullptr;
  return std::make_unique<NullComputePipeline>(desc);
}

bool NullDevice::readBuffer(Buffer* buffer, size_t offset, size_t size, void* data){
  if (!buffer || !buffer->getDesc().isStorage() || offset+size > buffer->getDesc().size)
    return false;
  memset(data, 0, size);
  return true;
}

bool NullDevice::doReadPixels(RenderTarget* target, int attachment, const Rect& rect, void* data){
  memset(data, 0, (size_t)rect.width*rect.height*4);
  return true;
}

bool NullDevice::doResolve(RenderTarget* source, RenderTarget* destination){
  return true;
}
