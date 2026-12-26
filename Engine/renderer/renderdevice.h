#ifndef CGE_RENDER_DEVICE_H
#define CGE_RENDER_DEVICE_H

#include <cge_export.h>

#include <memory>
#include <string>

#include "gfxtypes.h"

namespace CGE{

class Matrix;

//! The backend-neutral render device interface
/*! A RenderDevice is implemented once per graphics API (renderer/GL/ for
    OpenGL 4.6 down to 3.3 core, OpenGL ES 3.2 down to 3.0, and WebGL 2). Backends are chosen by name
    with RenderDevice::create; on desktop they are plugin libraries next to
    the engine library (CGE_GL.dll / libCGE_GL.so).
    The device owns the graphics context of the window: the window backends
    only provide native handles (NativeWindow).
    Drawing follows the model of Vulkan and Direct3D 12: immutable resources,
    pipeline state objects instead of state toggles, resources bound to
    numbered slots, and draw calls inside passes inside frames. Compute
    shaders (where Caps::compute says so) are dispatched outside passes, in
    or outside frames, with explicit barriers between a dispatch and what
    reads its results. */
namespace Gfx{

//! base of all device resources; destroyed by deleting them
class CGE_API Resource{
public:
  virtual ~Resource();
  Resource(const Resource&) = delete;
  Resource& operator=(const Resource&) = delete;
protected:
  Resource() = default;
};

class CGE_API Buffer : public Resource{
public:
  const BufferDesc& getDesc() const {return desc_;}
protected:
  explicit Buffer(const BufferDesc& desc) : desc_(desc) {}
  BufferDesc desc_;
};

class CGE_API Texture : public Resource{
public:
  const TextureDesc& getDesc() const {return desc_;}
protected:
  explicit Texture(const TextureDesc& desc) : desc_(desc) {}
  TextureDesc desc_;
};

class CGE_API Sampler : public Resource{
public:
  const SamplerDesc& getDesc() const {return desc_;}
protected:
  explicit Sampler(const SamplerDesc& desc) : desc_(desc) {}
  SamplerDesc desc_;
};

class CGE_API Shader : public Resource{
public:
  const std::string& getName() const {return name_;}
  //! made from a compute source (ComputePipelineDesc), not for drawing
  bool isCompute() const {return compute_;}
protected:
  Shader(const std::string& name, bool compute) : name_(name), compute_(compute) {}
  std::string name_;
  bool compute_;
};

class CGE_API Pipeline : public Resource{
public:
  const PipelineDesc& getDesc() const {return desc_;}
protected:
  explicit Pipeline(const PipelineDesc& desc) : desc_(desc) {}
  PipelineDesc desc_;
};

class CGE_API ComputePipeline : public Resource{
public:
  const ComputePipelineDesc& getDesc() const {return desc_;}
protected:
  explicit ComputePipeline(const ComputePipelineDesc& desc) : desc_(desc) {}
  ComputePipelineDesc desc_;
};

//! measures the GPU's time between RenderDevice::beginTimer and endTimer
/*! A timer keeps a few measurements in flight and gives the newest finished
    one, so reading it doesn't wait for the GPU: the time read is from one
    to a few frames ago. */
class CGE_API Timer : public Resource{
protected:
  Timer() = default;
};

class CGE_API RenderTarget : public Resource{
public:
  const RenderTargetDesc& getDesc() const {return desc_;}
  //! colour attachment idx, owned by the render target
  virtual Texture* getColorTexture(int idx) const = 0;
  //! the depth attachment, or nullptr
  virtual Texture* getDepthTexture() const = 0;
protected:
  explicit RenderTarget(const RenderTargetDesc& desc) : desc_(desc) {}
  RenderTargetDesc desc_;
};

class CGE_API RenderDevice{
public:
  //! creates the device of a backend
  /*! "OpenGL" (a plugin library on desktop) or "Null" (draws nothing, for
      headless use and tests). Returns nullptr if the backend is unknown or
      its library can't be loaded. The device still has to be initialised. */
  static std::unique_ptr<RenderDevice> create(const std::string& backend);

  virtual ~RenderDevice();
  RenderDevice(const RenderDevice&) = delete;
  RenderDevice& operator=(const RenderDevice&) = delete;

  //! the backend's name as given to create
  virtual const char* getName() const = 0;

  //! X11 only: the id of the visual the window has to be created with
  /*! Called before init, before the window exists, with the desc that init
      gets. 0 means the screen's default visual. */
  virtual unsigned long chooseX11Visual(void* display, int screen, const DeviceDesc& desc) {return 0;}

  //! creates the graphics context or surface for the window
  bool init(const NativeWindow& window, const DeviceDesc& desc);
  //! destroys the context; all resources must be deleted before
  void shutdown();
  bool isInitialized() const {return state_ != State::Uninitialized;}

  //! the window was resized to width x height pixels
  void resize(int width, int height);
  //! the size of the window's drawable area in pixels
  int getWidth() const {return width_;}
  int getHeight() const {return height_;}
  //! turns waiting for the vertical blank on or off
  virtual void setVsync(bool vsync) = 0;

  //! the window goes away, but the context and the resources stay (Android,
  //! when the application goes into the background)
  /*! beginFrame returns false until attachWindow. */
  void releaseWindow();
  //! renders into a window again after releaseWindow
  /*! False if that isn't possible, e.g. because the context was lost: then
      the device has to be shut down and initialised again. */
  bool attachWindow(const NativeWindow& window);
  //! has the window been released?
  bool isWindowReleased() const {return windowReleased_;}
  //! were the context and all resources lost? (Android, EGL_CONTEXT_LOST)
  /*! Then the resources have to be deleted, and the device shut down and
      initialised again (Engine::restartRenderDevice). */
  virtual bool isLost() const {return false;}

  const Caps& getCaps() const {return caps_;}
  const ClipSpace& getClipSpace() const {return clipSpace_;}
  //! converts a projection matrix made for OpenGL's clip space to this device's
  Matrix adjustProjection(const Matrix& glProjection) const;
  //! an orthographic projection for this device's clip space
  Matrix ortho(float left, float right, float bottom, float top, float nearPlane, float farPlane) const;
  //! a perspective projection for this device's clip space
  /*! fovy is the vertical field of view in degrees */
  Matrix perspective(float fovy, float aspect, float nearPlane, float farPlane) const;

  // --- resources, created and updated outside or inside frames ---

  //! a buffer of desc.size bytes, filled with data if it isn't nullptr
  virtual std::unique_ptr<Buffer> createBuffer(const BufferDesc& desc, const void* data = nullptr) = 0;
  //! a texture whose mip level 0 is filled with data (tightly packed, all layers) if it isn't nullptr
  virtual std::unique_ptr<Texture> createTexture(const TextureDesc& desc, const void* data = nullptr) = 0;
  virtual std::unique_ptr<Sampler> createSampler(const SamplerDesc& desc) = 0;
  virtual std::unique_ptr<RenderTarget> createRenderTarget(const RenderTargetDesc& desc) = 0;
  //! compiles and links a shader; nullptr (and an error message) if that fails
  virtual std::unique_ptr<Shader> createShader(const ShaderDesc& desc) = 0;
  virtual std::unique_ptr<Pipeline> createPipeline(const PipelineDesc& desc) = 0;
  //! a compute pipeline; nullptr without Caps::compute
  virtual std::unique_ptr<ComputePipeline> createComputePipeline(const ComputePipelineDesc& desc) = 0;
  //! writes size bytes at offset; not for Immutable buffers
  virtual void updateBuffer(Buffer* buffer, size_t offset, size_t size, const void* data) = 0;
  //! writes a region of a texture (tightly packed)
  virtual void updateTexture(Texture* texture, const TextureRegion& region, const void* data) = 0;
  //! fills mip levels 1 and up from level 0
  virtual void generateMipmaps(Texture* texture) = 0;
  //! reads size bytes at offset of a storage buffer, after the commands so
  //! far have written it (it waits for them; slow: for tests and tools)
  virtual bool readBuffer(Buffer* buffer, size_t offset, size_t size, void* data) = 0;

  // --- frames and passes ---

  //! starts a frame; false if the device can't render now
  bool beginFrame();
  //! ends the frame and presents it in the window
  void endFrame();
  //! the number of frames begun so far; changes when a new frame begins
  uint64_t getFrameCount() const {return frameCount_;}
  //! what a frame asked the device to do
  struct FrameStats{
    //! draw and drawIndexed calls that drew something
    int draws = 0;
    //! the instances of those calls together
    int instances = 0;
    //! the vertices or indices of one instance of each call, together
    int vertices = 0;
    int passes = 0;
    //! indirect draws (counted in draws, but their instances and vertices aren't known)
    int indirectDraws = 0;
    //! dispatch and dispatchIndirect calls
    int dispatches = 0;
  };
  //! the frame being drawn so far (since beginFrame)
  const FrameStats& getFrameStats() const {return frameStats_;}
  //! the last frame that ended (for overlays drawn before the frame ends)
  const FrameStats& getLastFrameStats() const {return lastFrameStats_;}
  //! starts a pass into the window (desc.target == nullptr) or a render target
  /*! Sets the viewport and the scissor rectangle to the whole target. */
  bool beginPass(const PassDesc& desc);
  void endPass();
  bool isInPass() const {return state_ == State::InPass;}
  //! the viewport of the current or last pass, in pixels
  const Viewport& getViewport() const {return viewport_;}
  //! samples per pixel of the window's passes (DeviceDesc::samples as the
  //! device could make it; 1 without multisampling)
  /*! Render targets that stand in for the window (e.g. a picture drawn for
      a post pass) use it, so they look the same. */
  int getSamples() const {return samples_;}
  //! resolves the multisampled source's colour attachments into those of
  //! destination, which has one sample and the same size and number of
  //! attachments, and its depth, if both have the same depth format; in a
  //! frame, outside passes
  bool resolve(RenderTarget* source, RenderTarget* destination);

  // --- bindings: in a pass for draws, outside passes for dispatches ---

  //! binds size bytes from offset (0: the rest of the buffer) to a uniform slot
  void setUniformBuffer(int slot, Buffer* buffer, size_t offset = 0, size_t size = 0);
  void setTexture(int slot, Texture* texture, Sampler* sampler);
  //! binds size bytes from offset (0: the rest of the buffer) to a storage slot
  /*! The slot is the block's layout(binding = n). Needs Caps::compute. */
  void setStorageBuffer(int slot, Buffer* buffer, size_t offset = 0, size_t size = 0);

  // --- inside a pass ---

  void setPipeline(Pipeline* pipeline);
  void setVertexBuffer(int slot, Buffer* buffer, size_t offset = 0);
  void setIndexBuffer(Buffer* buffer, IndexType type, size_t offset = 0);
  void setViewport(const Viewport& viewport);
  void setScissor(const Rect& rect);
  void draw(int vertexCount, int instanceCount = 1, int firstVertex = 0);
  void drawIndexed(int indexCount, int instanceCount = 1, int firstIndex = 0);
  //! draws with the DrawIndirectArgs at offset in a storage buffer (needs Caps::compute)
  void drawIndirect(Buffer* args, size_t offset = 0);
  //! draws with the DrawIndexedIndirectArgs at offset in a storage buffer (needs
  //! Caps::compute); the index buffer must be set with offset 0
  void drawIndexedIndirect(Buffer* args, size_t offset = 0);

  // --- compute, outside passes (needs Caps::compute) ---

  //! the pipeline of the following dispatches; beginFrame, endFrame and
  //! beginPass forget it
  void setComputePipeline(ComputePipeline* pipeline);
  //! runs the compute pipeline's shader on x*y*z work groups
  void dispatch(int x, int y = 1, int z = 1);
  //! dispatches the DispatchIndirectArgs at offset in a storage buffer
  void dispatchIndirect(Buffer* args, size_t offset = 0);
  //! makes the later commands see what compute shaders wrote before, in the
  //! ways the BarrierBits say (in or outside passes)
  void barrier(int bits);

  // --- GPU timers (needs Caps::timers) ---

  //! a timer; nullptr without Caps::timers
  virtual std::unique_ptr<Timer> createTimer() = 0;
  //! starts measuring the GPU's time for the commands that follow (in or
  //! outside frames and passes)
  /*! One timer runs at a time; end it before deleting it. When all the
      measurements the timer keeps are still in flight, this one is skipped. */
  void beginTimer(Timer* timer);
  //! stops measuring; the result comes when the GPU has done the commands
  void endTimer(Timer* timer);
  //! the GPU's time in milliseconds of the timer's newest finished measurement
  /*! False if none has finished yet. Measurements during which the GPU's
      timing was disturbed (OpenGL ES' "disjoint", e.g. a power state change)
      are dropped. With wait, it first waits until the GPU has finished the
      last measurement (slow: for tests). */
  bool getTimerResult(Timer* timer, double& milliseconds, bool wait = false);

  // --- reading back ---

  //! reads pixels of the window (target == nullptr) or of a render target's colour attachment
  /*! data gets rect.width*rect.height RGBA8 pixels, rows from the bottom up
      like rect. The attachment's format must be RGBA8 or SRGBA8. The window
      is read from the frame being drawn, so call it before endFrame.
      Slow: for tests and screenshots. */
  bool readPixels(RenderTarget* target, int attachment, const Rect& rect, void* data);

protected:
  RenderDevice();

  // implemented by the backends; the public functions check the state first

  //! creates the context and fills in caps_, clipSpace_, width_ and height_
  virtual bool doInit(const NativeWindow& window, const DeviceDesc& desc) = 0;
  virtual void doShutdown() = 0;
  virtual void doResize(int width, int height) {}
  virtual void doReleaseWindow() {}
  //! makes the context current on the new window and sets width_ and height_
  virtual bool doAttachWindow(const NativeWindow& window) {return false;}
  virtual bool doBeginFrame() {return true;}
  virtual void doEndFrame() = 0;
  //! the pass's width and height are passed in
  virtual void doBeginPass(const PassDesc& desc, int width, int height) = 0;
  virtual void doEndPass() {}
  virtual void doSetPipeline(Pipeline* pipeline) = 0;
  virtual void doSetVertexBuffer(int slot, Buffer* buffer, size_t offset) = 0;
  virtual void doSetIndexBuffer(Buffer* buffer, IndexType type, size_t offset) = 0;
  virtual void doSetUniformBuffer(int slot, Buffer* buffer, size_t offset, size_t size) = 0;
  virtual void doSetTexture(int slot, Texture* texture, Sampler* sampler) = 0;
  virtual void doSetViewport(const Viewport& viewport) = 0;
  virtual void doSetScissor(const Rect& rect) = 0;
  virtual void doDraw(int vertexCount, int instanceCount, int firstVertex) = 0;
  virtual void doDrawIndexed(int indexCount, int instanceCount, int firstIndex) = 0;
  virtual void doSetStorageBuffer(int slot, Buffer* buffer, size_t offset, size_t size) = 0;
  virtual void doDrawIndirect(Buffer* args, size_t offset, bool indexed) = 0;
  virtual void doSetComputePipeline(ComputePipeline* pipeline) = 0;
  virtual void doDispatch(int x, int y, int z) = 0;
  virtual void doDispatchIndirect(Buffer* args, size_t offset) = 0;
  virtual void doBarrier(int bits) = 0;
  virtual void doBeginTimer(Timer* timer) = 0;
  virtual void doEndTimer(Timer* timer) = 0;
  virtual bool doGetTimerResult(Timer* timer, double& milliseconds, bool wait) = 0;
  virtual bool doReadPixels(RenderTarget* target, int attachment, const Rect& rect, void* data) = 0;
  //! the arguments are checked
  virtual bool doResolve(RenderTarget* source, RenderTarget* destination) = 0;

  Caps caps_;
  ClipSpace clipSpace_;
  int width_;
  int height_;
  //! the window's samples per pixel, set by doInit
  int samples_;

private:
  enum class State{
    Uninitialized,
    Idle,
    InFrame,
    InPass,
  };
  //! reports an error unless the device is in the state expected
  bool checkState(State expected, const char* call) const;
  //! a draw call into the frame's statistics
  void count(int vertexCount, int instanceCount);
  //! false (and an error) without Caps::compute
  bool checkCompute(const char* call) const;
  //! false (and an error) if args isn't a storage buffer with size bytes at offset
  bool checkArgs(const char* call, Buffer* args, size_t offset, size_t size) const;
  //! false (and an error) without Caps::timers, a timer or a device
  bool checkTimer(const char* call, Timer* timer) const;
  State state_;
  //! the timer between beginTimer and endTimer, or nullptr
  Timer* runningTimer_;
  Pipeline* pipeline_;
  ComputePipeline* computePipeline_;
  bool indexBufferSet_;
  uint64_t frameCount_;
  FrameStats frameStats_;
  FrameStats lastFrameStats_;
  bool windowReleased_;
  Viewport viewport_;
};

}
}

#endif
