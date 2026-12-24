#include "renderdevice.h"

#include <cmath>
#include <map>

#include "../math/matrix.h"
#include "../io/Tracing.h"
#include "../system/soloader.h"
#include "renderbackend.h"
#include "nulldevice.h"
#ifdef CGE_GL_BUILTIN
#include "GL/GLDevice.h"
#endif

#ifdef WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#elif defined(UNIX)
#include <dlfcn.h>
#endif

using namespace CGE;
using namespace CGE::Gfx;

TR_CHANNEL(CGE_RenderDevice);

Resource::~Resource(){
}

namespace{

//! the folder of the engine library, where the backend plugins are
std::string engineLibraryDir(){
#ifdef WIN32
  HMODULE module = nullptr;
  if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
    (LPCSTR)&engineLibraryDir, &module))
    return "";
  char path[MAX_PATH];
  DWORD len = GetModuleFileNameA(module, path, MAX_PATH);
  if (len == 0 || len == MAX_PATH)
    return "";
  std::string dir(path, len);
  size_t pos = dir.find_last_of("\\/");
  return pos == std::string::npos ? "" : dir.substr(0, pos);
#elif defined(UNIX)
  Dl_info info;
  if (!dladdr((void*)&engineLibraryDir, &info) || !info.dli_fname)
    return "";
  std::string dir = info.dli_fname;
  size_t pos = dir.find_last_of('/');
  return pos == std::string::npos ? "" : dir.substr(0, pos);
#else
  return "";
#endif
}

//! loads a backend plugin; the libraries stay loaded until the process ends
RenderDevice* createFromPlugin(const std::string& library){
  TR_USE(CGE_RenderDevice);
  static std::map<std::string, std::unique_ptr<SOLoader> > plugins;
  std::unique_ptr<SOLoader>& plugin = plugins[library];
  if (!plugin){
    auto loader = std::make_unique<SOLoader>();
    std::string dir = engineLibraryDir();
    if (!loader->open(dir, library)){
      TR_ERROR("Render backend %s can't be loaded from %s: %s", library.c_str(), dir.c_str(), SOLoader::getLastError().c_str());
      return nullptr;
    }
    CgeRenderBackendVersionFunc version = (CgeRenderBackendVersionFunc)loader->getFunction(CGE_RENDER_BACKEND_VERSION_FUNC);
    if (!version || !loader->getFunction(CGE_RENDER_BACKEND_CREATE_FUNC)){
      TR_ERROR("%s is not a render backend", library.c_str());
      return nullptr;
    }
    if (version() != CGE_RENDER_BACKEND_VERSION){
      TR_ERROR("Render backend %s has version %d, the engine needs %d", library.c_str(), version(), CGE_RENDER_BACKEND_VERSION);
      return nullptr;
    }
    plugin = std::move(loader);
  }
  CgeCreateRenderDeviceFunc create = (CgeCreateRenderDeviceFunc)plugin->getFunction(CGE_RENDER_BACKEND_CREATE_FUNC);
  return create();
}

}

std::unique_ptr<RenderDevice> RenderDevice::create(const std::string& backend){
  TR_USE(CGE_RenderDevice);
  RenderDevice* device = nullptr;
  if (backend == "Null")
    device = new NullDevice();
  else if (backend == "OpenGL"){
#ifdef CGE_GL_BUILTIN
    device = createGLRenderDevice();
#else
    device = createFromPlugin("CGE_GL");
#endif
  }
  else
    TR_ERROR("Unknown render backend %s", backend.c_str());
  if (device)
    TR_INFO("Render backend %s", device->getName());
  return std::unique_ptr<RenderDevice>(device);
}

RenderDevice::RenderDevice(){
  width_ = 0;
  height_ = 0;
  samples_ = 1;
  state_ = State::Uninitialized;
  pipeline_ = nullptr;
  computePipeline_ = nullptr;
  runningTimer_ = nullptr;
  indexBufferSet_ = false;
  frameCount_ = 0;
  windowReleased_ = false;
}

RenderDevice::~RenderDevice(){
}

bool RenderDevice::checkState(State expected, const char* call) const{
  TR_USE(CGE_RenderDevice);
  if (state_ == expected)
    return true;
  static const char* names[] = {"uninitialised", "outside a frame", "in a frame", "in a pass"};
  TR_ERROR("%s called %s, but must be called %s", call, names[(int)state_], names[(int)expected]);
  return false;
}

bool RenderDevice::init(const NativeWindow& window, const DeviceDesc& desc){
  TR_USE(CGE_RenderDevice);
  if (!checkState(State::Uninitialized, "init"))
    return false;
  if (!doInit(window, desc)){
    TR_ERROR("Render device %s could not be initialised", getName());
    return false;
  }
  state_ = State::Idle;
  windowReleased_ = false;
  return true;
}

void RenderDevice::shutdown(){
  if (state_ == State::Uninitialized)
    return;
  if (state_ == State::InPass)
    endPass();
  if (state_ == State::InFrame)
    endFrame();
  doShutdown();
  computePipeline_ = nullptr;
  runningTimer_ = nullptr;
  state_ = State::Uninitialized;
}

void RenderDevice::resize(int width, int height){
  if (state_ == State::Uninitialized)
    return;
  width_ = width;
  height_ = height;
  doResize(width, height);
}

Matrix RenderDevice::adjustProjection(const Matrix& glProjection) const{
  if (!clipSpace_.depthZeroToOne && !clipSpace_.yDown)
    return glProjection;
  //applied after the projection: z' = (z+w)/2, y' = -y
  Matrix conv(Matrix::Identity);
  if (clipSpace_.depthZeroToOne){
    conv.at(10) = 0.5f;
    conv.at(14) = 0.5f;
  }
  if (clipSpace_.yDown)
    conv.at(5) = -1;
  return conv*glProjection;
}

Matrix RenderDevice::ortho(float left, float right, float bottom, float top, float nearPlane, float farPlane) const{
  return adjustProjection(Matrix(Matrix::Ortho, left, right, bottom, top, nearPlane, farPlane));
}

Matrix RenderDevice::perspective(float fovy, float aspect, float nearPlane, float farPlane) const{
  float top = nearPlane*tanf(fovy*3.14159265f/360.0f);
  float right = top*aspect;
  return adjustProjection(Matrix(Matrix::Perspective, -right, right, -top, top, nearPlane, farPlane));
}

void RenderDevice::releaseWindow(){
  if (state_ == State::Uninitialized || windowReleased_)
    return;
  if (state_ == State::InPass)
    endPass();
  if (state_ == State::InFrame)
    endFrame();
  doReleaseWindow();
  windowReleased_ = true;
}

bool RenderDevice::attachWindow(const NativeWindow& window){
  TR_USE(CGE_RenderDevice);
  if (!checkState(State::Idle, "attachWindow"))
    return false;
  if (!doAttachWindow(window)){
    TR_WARN("Render device %s can't render into the new window", getName());
    return false;
  }
  windowReleased_ = false;
  return true;
}

bool RenderDevice::beginFrame(){
  if (!checkState(State::Idle, "beginFrame"))
    return false;
  //nothing to draw into until attachWindow
  if (windowReleased_)
    return false;
  if (!doBeginFrame())
    return false;
  state_ = State::InFrame;
  computePipeline_ = nullptr;
  ++frameCount_;
  frameStats_ = FrameStats();
  return true;
}

void RenderDevice::endFrame(){
  if (state_ == State::InPass){
    TR_USE(CGE_RenderDevice);
    TR_ERROR("endFrame called in a pass");
    endPass();
  }
  if (!checkState(State::InFrame, "endFrame"))
    return;
  doEndFrame();
  computePipeline_ = nullptr;
  lastFrameStats_ = frameStats_;
  state_ = State::Idle;
}

bool RenderDevice::beginPass(const PassDesc& desc){
  if (!checkState(State::InFrame, "beginPass"))
    return false;
  int width = width_;
  int height = height_;
  if (desc.target){
    width = desc.target->getDesc().width;
    height = desc.target->getDesc().height;
  }
  pipeline_ = nullptr;
  //the pass's draws change the program: dispatches after it set it again
  computePipeline_ = nullptr;
  indexBufferSet_ = false;
  viewport_ = Viewport();
  viewport_.width = (float)width;
  viewport_.height = (float)height;
  doBeginPass(desc, width, height);
  ++frameStats_.passes;
  state_ = State::InPass;
  return true;
}

void RenderDevice::endPass(){
  if (!checkState(State::InPass, "endPass"))
    return;
  doEndPass();
  pipeline_ = nullptr;
  state_ = State::InFrame;
}

void RenderDevice::setPipeline(Pipeline* pipeline){
  if (!checkState(State::InPass, "setPipeline") || !pipeline)
    return;
  pipeline_ = pipeline;
  doSetPipeline(pipeline);
}

void RenderDevice::setVertexBuffer(int slot, Buffer* buffer, size_t offset){
  TR_USE(CGE_RenderDevice);
  if (!checkState(State::InPass, "setVertexBuffer"))
    return;
  if (slot < 0 || slot >= MAX_VERTEX_BUFFERS || (buffer && buffer->getDesc().type != BufferType::Vertex)){
    TR_ERROR("setVertexBuffer: slot %d or the buffer is invalid", slot);
    return;
  }
  doSetVertexBuffer(slot, buffer, offset);
}

void RenderDevice::setIndexBuffer(Buffer* buffer, IndexType type, size_t offset){
  TR_USE(CGE_RenderDevice);
  if (!checkState(State::InPass, "setIndexBuffer"))
    return;
  if (buffer && buffer->getDesc().type != BufferType::Index){
    TR_ERROR("setIndexBuffer: not an index buffer");
    return;
  }
  indexBufferSet_ = buffer != nullptr;
  doSetIndexBuffer(buffer, type, offset);
}

void RenderDevice::setUniformBuffer(int slot, Buffer* buffer, size_t offset, size_t size){
  TR_USE(CGE_RenderDevice);
  if (state_ == State::Uninitialized){
    TR_ERROR("setUniformBuffer called uninitialised");
    return;
  }
  if (slot < 0 || slot >= MAX_UNIFORM_BUFFERS || (buffer && buffer->getDesc().type != BufferType::Uniform)){
    TR_ERROR("setUniformBuffer: slot %d or the buffer is invalid", slot);
    return;
  }
  if (buffer){
    if (offset % caps_.uniformBufferOffsetAlignment != 0 || offset+size > buffer->getDesc().size){
      TR_ERROR("setUniformBuffer: offset %d / size %d don't fit the buffer", (int)offset, (int)size);
      return;
    }
    if (size == 0)
      size = buffer->getDesc().size-offset;
  }
  doSetUniformBuffer(slot, buffer, offset, size);
}

void RenderDevice::setTexture(int slot, Texture* texture, Sampler* sampler){
  TR_USE(CGE_RenderDevice);
  if (state_ == State::Uninitialized){
    TR_ERROR("setTexture called uninitialised");
    return;
  }
  if (slot < 0 || slot >= MAX_TEXTURE_SLOTS || (texture && !sampler)){
    TR_ERROR("setTexture: slot %d is invalid or the sampler is missing", slot);
    return;
  }
  doSetTexture(slot, texture, sampler);
}

void RenderDevice::setStorageBuffer(int slot, Buffer* buffer, size_t offset, size_t size){
  TR_USE(CGE_RenderDevice);
  if (state_ == State::Uninitialized){
    TR_ERROR("setStorageBuffer called uninitialised");
    return;
  }
  if (!checkCompute("setStorageBuffer"))
    return;
  if (slot < 0 || slot >= MAX_STORAGE_BUFFERS || (buffer && !buffer->getDesc().isStorage())){
    TR_ERROR("setStorageBuffer: slot %d or the buffer is invalid", slot);
    return;
  }
  if (buffer){
    if (offset % caps_.storageBufferOffsetAlignment != 0 || offset+size > buffer->getDesc().size){
      TR_ERROR("setStorageBuffer: offset %d / size %d don't fit the buffer", (int)offset, (int)size);
      return;
    }
    if (size == 0)
      size = buffer->getDesc().size-offset;
  }
  doSetStorageBuffer(slot, buffer, offset, size);
}

void RenderDevice::setViewport(const Viewport& viewport){
  if (!checkState(State::InPass, "setViewport"))
    return;
  viewport_ = viewport;
  doSetViewport(viewport);
}

void RenderDevice::setScissor(const Rect& rect){
  if (!checkState(State::InPass, "setScissor"))
    return;
  doSetScissor(rect);
}

void RenderDevice::count(int vertexCount, int instanceCount){
  ++frameStats_.draws;
  frameStats_.instances += instanceCount;
  frameStats_.vertices += vertexCount;
}

void RenderDevice::draw(int vertexCount, int instanceCount, int firstVertex){
  TR_USE(CGE_RenderDevice);
  if (!checkState(State::InPass, "draw"))
    return;
  if (!pipeline_){
    TR_ERROR("draw: no pipeline set");
    return;
  }
  if (vertexCount <= 0 || instanceCount <= 0)
    return;
  doDraw(vertexCount, instanceCount, firstVertex);
  count(vertexCount, instanceCount);
}

void RenderDevice::drawIndexed(int indexCount, int instanceCount, int firstIndex){
  TR_USE(CGE_RenderDevice);
  if (!checkState(State::InPass, "drawIndexed"))
    return;
  if (!pipeline_ || !indexBufferSet_){
    TR_ERROR("drawIndexed: no pipeline or no index buffer set");
    return;
  }
  if (indexCount <= 0 || instanceCount <= 0)
    return;
  doDrawIndexed(indexCount, instanceCount, firstIndex);
  count(indexCount, instanceCount);
}

bool RenderDevice::checkCompute(const char* call) const{
  TR_USE(CGE_RenderDevice);
  if (caps_.compute)
    return true;
  TR_ERROR("%s: the device %s has no compute shaders", call, getName());
  return false;
}

bool RenderDevice::checkArgs(const char* call, Buffer* args, size_t offset, size_t size) const{
  TR_USE(CGE_RenderDevice);
  if (!args || !args->getDesc().isStorage()){
    TR_ERROR("%s: the arguments must be in a storage buffer", call);
    return false;
  }
  if (offset % 4 != 0 || offset+size > args->getDesc().size){
    TR_ERROR("%s: the arguments at %d don't fit the buffer", call, (int)offset);
    return false;
  }
  return true;
}

void RenderDevice::drawIndirect(Buffer* args, size_t offset){
  TR_USE(CGE_RenderDevice);
  if (!checkState(State::InPass, "drawIndirect") || !checkCompute("drawIndirect"))
    return;
  if (!pipeline_){
    TR_ERROR("drawIndirect: no pipeline set");
    return;
  }
  if (!checkArgs("drawIndirect", args, offset, sizeof(DrawIndirectArgs)))
    return;
  doDrawIndirect(args, offset, false);
  ++frameStats_.draws;
  ++frameStats_.indirectDraws;
}

void RenderDevice::drawIndexedIndirect(Buffer* args, size_t offset){
  TR_USE(CGE_RenderDevice);
  if (!checkState(State::InPass, "drawIndexedIndirect") || !checkCompute("drawIndexedIndirect"))
    return;
  if (!pipeline_ || !indexBufferSet_){
    TR_ERROR("drawIndexedIndirect: no pipeline or no index buffer set");
    return;
  }
  if (!checkArgs("drawIndexedIndirect", args, offset, sizeof(DrawIndexedIndirectArgs)))
    return;
  doDrawIndirect(args, offset, true);
  ++frameStats_.draws;
  ++frameStats_.indirectDraws;
}

void RenderDevice::setComputePipeline(ComputePipeline* pipeline){
  TR_USE(CGE_RenderDevice);
  if (state_ == State::Uninitialized || state_ == State::InPass){
    TR_ERROR("setComputePipeline must be called outside passes");
    return;
  }
  if (!pipeline || !checkCompute("setComputePipeline"))
    return;
  computePipeline_ = pipeline;
  doSetComputePipeline(pipeline);
}

void RenderDevice::dispatch(int x, int y, int z){
  TR_USE(CGE_RenderDevice);
  if (state_ == State::Uninitialized || state_ == State::InPass){
    TR_ERROR("dispatch must be called outside passes");
    return;
  }
  if (!checkCompute("dispatch"))
    return;
  if (!computePipeline_){
    TR_ERROR("dispatch: no compute pipeline set");
    return;
  }
  if (x <= 0 || y <= 0 || z <= 0)
    return;
  if (x > caps_.maxComputeWorkGroupCount[0] || y > caps_.maxComputeWorkGroupCount[1] || z > caps_.maxComputeWorkGroupCount[2]){
    TR_ERROR("dispatch: %dx%dx%d work groups are more than the device allows (%dx%dx%d)", x, y, z,
      caps_.maxComputeWorkGroupCount[0], caps_.maxComputeWorkGroupCount[1], caps_.maxComputeWorkGroupCount[2]);
    return;
  }
  doDispatch(x, y, z);
  ++frameStats_.dispatches;
}

void RenderDevice::dispatchIndirect(Buffer* args, size_t offset){
  TR_USE(CGE_RenderDevice);
  if (state_ == State::Uninitialized || state_ == State::InPass){
    TR_ERROR("dispatchIndirect must be called outside passes");
    return;
  }
  if (!checkCompute("dispatchIndirect"))
    return;
  if (!computePipeline_){
    TR_ERROR("dispatchIndirect: no compute pipeline set");
    return;
  }
  if (!checkArgs("dispatchIndirect", args, offset, sizeof(DispatchIndirectArgs)))
    return;
  doDispatchIndirect(args, offset);
  ++frameStats_.dispatches;
}

void RenderDevice::barrier(int bits){
  TR_USE(CGE_RenderDevice);
  if (state_ == State::Uninitialized){
    TR_ERROR("barrier called uninitialised");
    return;
  }
  if (!caps_.compute || (bits & BARRIER_ALL) == 0)
    return;
  doBarrier(bits & BARRIER_ALL);
}

bool RenderDevice::checkTimer(const char* call, Timer* timer) const{
  TR_USE(CGE_RenderDevice);
  if (state_ == State::Uninitialized){
    TR_ERROR("%s called uninitialised", call);
    return false;
  }
  if (!caps_.timers){
    TR_ERROR("%s: the device %s has no GPU timers", call, getName());
    return false;
  }
  if (!timer){
    TR_ERROR("%s: no timer", call);
    return false;
  }
  return true;
}

void RenderDevice::beginTimer(Timer* timer){
  TR_USE(CGE_RenderDevice);
  if (!checkTimer("beginTimer", timer))
    return;
  if (runningTimer_){
    //GL's time queries can't overlap
    TR_ERROR("beginTimer: another timer runs; one runs at a time");
    return;
  }
  runningTimer_ = timer;
  doBeginTimer(timer);
}

void RenderDevice::endTimer(Timer* timer){
  TR_USE(CGE_RenderDevice);
  if (!checkTimer("endTimer", timer))
    return;
  if (runningTimer_ != timer){
    TR_ERROR("endTimer: the timer doesn't run");
    return;
  }
  runningTimer_ = nullptr;
  doEndTimer(timer);
}

bool RenderDevice::getTimerResult(Timer* timer, double& milliseconds, bool wait){
  if (!checkTimer("getTimerResult", timer))
    return false;
  return doGetTimerResult(timer, milliseconds, wait);
}

bool RenderDevice::readPixels(RenderTarget* target, int attachment, const Rect& rect, void* data){
  TR_USE(CGE_RenderDevice);
  if (state_ == State::Uninitialized){
    TR_ERROR("readPixels called uninitialised");
    return false;
  }
  int width = width_;
  int height = height_;
  Format format = Format::RGBA8;
  if (target){
    const RenderTargetDesc& desc = target->getDesc();
    if (attachment < 0 || attachment >= (int)desc.colorFormats.size()){
      TR_ERROR("readPixels: the render target has no colour attachment %d", attachment);
      return false;
    }
    if (desc.samples > 1){
      TR_ERROR("readPixels: a multisampled render target is read after resolve");
      return false;
    }
    width = desc.width;
    height = desc.height;
    format = desc.colorFormats[attachment];
  }
  else if (attachment != 0){
    TR_ERROR("readPixels: the window only has colour attachment 0");
    return false;
  }
  if (format != Format::RGBA8 && format != Format::SRGBA8){
    TR_ERROR("readPixels: only RGBA8 attachments can be read");
    return false;
  }
  if (rect.x < 0 || rect.y < 0 || rect.width <= 0 || rect.height <= 0 || rect.x+rect.width > width || rect.y+rect.height > height){
    TR_ERROR("readPixels: the rectangle is outside the target");
    return false;
  }
  return doReadPixels(target, attachment, rect, data);
}

bool RenderDevice::resolve(RenderTarget* source, RenderTarget* destination){
  TR_USE(CGE_RenderDevice);
  if (!checkState(State::InFrame, "resolve"))
    return false;
  if (!source || source->getDesc().samples <= 1){
    TR_ERROR("resolve: the source must be a multisampled render target");
    return false;
  }
  if (!destination || destination->getDesc().samples > 1){
    TR_ERROR("resolve: the destination must be a render target with one sample");
    return false;
  }
  const RenderTargetDesc& from = source->getDesc();
  const RenderTargetDesc& to = destination->getDesc();
  if (from.width != to.width || from.height != to.height || from.colorFormats.size() != to.colorFormats.size()){
    TR_ERROR("resolve: the source (%dx%d, %d colours) doesn't match the destination (%dx%d, %d colours)",
      from.width, from.height, (int)from.colorFormats.size(), to.width, to.height, (int)to.colorFormats.size());
    return false;
  }
  return doResolve(source, destination);
}
