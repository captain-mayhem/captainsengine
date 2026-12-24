#ifndef CGE_GL_DEVICE_H
#define CGE_GL_DEVICE_H

#include "../renderdevice.h"
#include "GLContext.h"

namespace CGE{
namespace Gfx{

class GLBuffer;
class GLComputePipeline;
class GLTexture;
class GLPipeline;
class GLRenderTarget;
class GLShader;
class GLTimer;

//! The OpenGL render device
/*! Owns the window's GL context (WGL, EGL on X11, or EGL with OpenGL ES on
    Android) and loads the plugin's GL functions with glad. On desktop the
    context is the newest core profile from OpenGL 4.6 down to 3.3, on
    Android OpenGL ES 3.2 down to 3.0, on the web WebGL 2. Compute shaders
    need OpenGL 4.3 or OpenGL ES 3.1 (Caps::compute).
    The resources are GL objects (buffers, textures, sampler objects,
    programs, a vertex array object per pipeline, framebuffers, time-elapsed
    queries for the timers, renderbuffers for multisampled targets). A state
    cache skips GL calls that wouldn't change anything.
    With DeviceDesc::samples, the window's passes draw into a multisampled
    framebuffer of the device's (in the window's colour format and the size
    of the window, made again when that changes), which endFrame resolves
    into the window with glBlitFramebuffer before it swaps. */
class GLDevice : public RenderDevice{
public:
  GLDevice();
  ~GLDevice();
  const char* getName() const override {return "OpenGL";}
  unsigned long chooseX11Visual(void* display, int screen, const DeviceDesc& desc) override;
  void setVsync(bool vsync) override;
  bool isLost() const override {return context_->isLost();}

  std::unique_ptr<Buffer> createBuffer(const BufferDesc& desc, const void* data) override;
  std::unique_ptr<Texture> createTexture(const TextureDesc& desc, const void* data) override;
  std::unique_ptr<Sampler> createSampler(const SamplerDesc& desc) override;
  std::unique_ptr<RenderTarget> createRenderTarget(const RenderTargetDesc& desc) override;
  std::unique_ptr<Shader> createShader(const ShaderDesc& desc) override;
  std::unique_ptr<Pipeline> createPipeline(const PipelineDesc& desc) override;
  std::unique_ptr<ComputePipeline> createComputePipeline(const ComputePipelineDesc& desc) override;
  void updateBuffer(Buffer* buffer, size_t offset, size_t size, const void* data) override;
  void updateTexture(Texture* texture, const TextureRegion& region, const void* data) override;
  void generateMipmaps(Texture* texture) override;
  bool readBuffer(Buffer* buffer, size_t offset, size_t size, void* data) override;
  std::unique_ptr<Timer> createTimer() override;

protected:
  bool doInit(const NativeWindow& window, const DeviceDesc& desc) override;
  void doShutdown() override;
  void doReleaseWindow() override;
  bool doAttachWindow(const NativeWindow& window) override;
  bool doBeginFrame() override;
  void doEndFrame() override;
  void doBeginPass(const PassDesc& desc, int width, int height) override;
  void doEndPass() override;
  void doSetPipeline(Pipeline* pipeline) override;
  void doSetVertexBuffer(int slot, Buffer* buffer, size_t offset) override;
  void doSetIndexBuffer(Buffer* buffer, IndexType type, size_t offset) override;
  void doSetUniformBuffer(int slot, Buffer* buffer, size_t offset, size_t size) override;
  void doSetTexture(int slot, Texture* texture, Sampler* sampler) override;
  void doSetViewport(const Viewport& viewport) override;
  void doSetScissor(const Rect& rect) override;
  void doDraw(int vertexCount, int instanceCount, int firstVertex) override;
  void doDrawIndexed(int indexCount, int instanceCount, int firstIndex) override;
  void doSetStorageBuffer(int slot, Buffer* buffer, size_t offset, size_t size) override;
  void doDrawIndirect(Buffer* args, size_t offset, bool indexed) override;
  void doSetComputePipeline(ComputePipeline* pipeline) override;
  void doDispatch(int x, int y, int z) override;
  void doDispatchIndirect(Buffer* args, size_t offset) override;
  void doBarrier(int bits) override;
  void doBeginTimer(Timer* timer) override;
  void doEndTimer(Timer* timer) override;
  bool doGetTimerResult(Timer* timer, double& milliseconds, bool wait) override;
  bool doReadPixels(RenderTarget* target, int attachment, const Rect& rect, void* data) override;
  bool doResolve(RenderTarget* source, RenderTarget* destination) override;

private:
  //! a render target of multisampled renderbuffers
  std::unique_ptr<RenderTarget> createMultisampledTarget(const RenderTargetDesc& desc);
  //! makes the window's multisampled framebuffer for the window's size; false if it can't be made
  bool makeWindowBuffer();
  void deleteWindowBuffer();
  //! blits the colour attachments of the framebuffer from into those of to
  //! (0: the window), and binds the pass's framebuffer again
  void blit(unsigned from, unsigned to, int width, int height, int colors, bool srgb);
  //! false (and an error) if the context can't do what the resources need
  bool checkResources(const char* call);
  //! reads the compute limits into caps_ (OpenGL 4.3, OpenGL ES 3.1)
  void readComputeCaps();
  //! compiles the stages and links them into a program; 0 if that fails
  unsigned linkProgram(const ShaderDesc& desc);
  std::unique_ptr<GLTexture> makeTexture(const TextureDesc& desc, const void* data);
  //! binds a texture to the unit used for uploads (not one of the slots)
  void bindUploadTexture(GLTexture* texture);
  void setActiveUnit(int unit);
  void bindProgram(GLShader* shader);
  void bindVao(GLPipeline* pipeline);
  //! binds the GL buffer id to the target its data is written through and returns the target
  unsigned bindForWrite(BufferType type, unsigned id);
  //! applies the pipeline's blend, depth and raster state
  void applyRenderState(const PipelineDesc& desc);
  //! sets the attribute pointers and the index buffer of the current pipeline
  bool prepareDraw(bool indexed);
  //! binds zeros to the slots of the shader's uniform blocks that have no buffer
  void bindMissingUniforms(GLShader* shader);
  //! forgets the cached GL state
  void invalidateState();
  //! counts it if the GPU's timing was disturbed (OpenGL ES' GPU_DISJOINT)
  void checkDisjoint();
  //! reads the timer's finished measurements (all of them with wait)
  void collectTimer(GLTimer* timer, bool wait);

  std::unique_ptr<GLContext> context_;
  bool hasStencil_;
  //! OpenGL 3.3 or OpenGL ES 3.0, so resources and draws work
  bool resourcesSupported_;
  //! the swap interval, set again on a new window
  int vsyncInterval_;
  //! how often the GPU's timing was disturbed; measurements across a change are dropped
  uint64_t disjointCount_;
  //! the window's multisampled framebuffer and its renderbuffers (0 without),
  //! and the size they were made for
  unsigned windowFbo_;
  unsigned windowColor_;
  unsigned windowDepth_;
  int windowFboWidth_;
  int windowFboHeight_;
  //! the internal format of the window's colour (as the window's, which a
  //! resolve into it needs on OpenGL ES) and depth
  unsigned windowColorFormat_;
  unsigned windowDepthFormat_;

  // the cached GL state (serials, see GLResources.h)
  struct TextureUnit{
    uint64_t texture;
    unsigned target;
    uint64_t sampler;
  };
  struct UniformBinding{
    uint64_t buffer;
    size_t offset;
    size_t size;
  };
  int activeUnit_;
  uint64_t program_;
  uint64_t vao_;
  uint64_t arrayBuffer_;
  TextureUnit units_[MAX_TEXTURE_SLOTS+1];
  UniformBinding uniformBuffers_[MAX_UNIFORM_BUFFERS];
  UniformBinding storageBuffers_[MAX_STORAGE_BUFFERS];
  //! zeros for uniform blocks without a buffer (bindMissingUniforms)
  std::unique_ptr<Buffer> fallbackUniforms_;
  bool renderStateKnown_;
  BlendState blend_;
  DepthState depth_;
  RasterState raster_;

  // the pass's bindings
  struct VertexBinding{
    GLBuffer* buffer;
    size_t offset;
  };
  unsigned fbo_;
  GLPipeline* pipeline_;
  GLComputePipeline* computePipeline_;
  VertexBinding vertexBuffers_[MAX_VERTEX_BUFFERS];
  GLBuffer* indexBuffer_;
  IndexType indexType_;
  size_t indexOffset_;
};

//! the OpenGL backend's factory (exported by the plugin, or built into the engine)
RenderDevice* createGLRenderDevice();

}
}

#endif
