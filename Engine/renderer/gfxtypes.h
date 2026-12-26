#ifndef CGE_GFX_TYPES_H
#define CGE_GFX_TYPES_H

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

//! Types of the backend-neutral render device interface (renderdevice.h).
/*! No graphics API appears here: the same descriptions work for the OpenGL
    backend and for later Vulkan or Direct3D 12 backends.
    The names avoid X11's macros (None, Always), because the engine's
    headers include Xlib on Linux. */
namespace CGE{
namespace Gfx{

//! binding slots per kind; a backend may support more (see Caps)
const int MAX_VERTEX_BUFFERS = 8;
const int MAX_VERTEX_ATTRIBUTES = 16;
const int MAX_UNIFORM_BUFFERS = 12;
const int MAX_TEXTURE_SLOTS = 16;
const int MAX_COLOR_ATTACHMENTS = 4;
//! storage buffer slots (setStorageBuffer); OpenGL ES 3.1 guarantees 4 in compute shaders
const int MAX_STORAGE_BUFFERS = 8;

//! the window a device renders into, as native handles
/*! The window backends fill this in; the render backend creates its context
    or surface from it. */
struct NativeWindow{
  enum Kind{
    Headless, //!< no window
    Win32, //!< window: HWND
    X11, //!< display: Display*, window: Window, screen: the screen number
    Android, //!< window: ANativeWindow*
    Emscripten, //!< canvas: CSS selector of the canvas element
  };
  Kind kind = Headless;
  void* display = nullptr;
  uintptr_t window = 0;
  int screen = 0;
  const char* canvas = nullptr;
};

//! settings for creating a device
struct DeviceDesc{
  //! wait for the display's vertical blank when presenting
  bool vsync = true;
  //! backend debug output (e.g. KHR_debug) into the engine's tracing
  bool debug = false;
  //! bits per pixel of the window's colour buffer
  int colorBits = 32;
  //! bits of the window's depth buffer
  int depthBits = 16;
  //! bits of the window's stencil buffer
  int stencilBits = 0;
  //! samples per pixel of what is drawn into the window (multisampling,
  //! MSAA); 1 or less draws without; clamped to Caps::maxSamples
  /*! The device draws the window's passes into a multisampled buffer of its
      own and resolves it into the window when the frame ends, so the window
      itself is made without multisampling on every platform. */
  int samples = 1;
};

//! what a device can do
struct Caps{
  int maxTextureSize = 0;
  int maxTextureLayers = 0;
  int maxColorAttachments = 0;
  int maxVertexAttributes = 0;
  int maxUniformBufferSize = 0;
  //! uniform buffer offsets in setUniformBuffer must be multiples of this
  int uniformBufferOffsetAlignment = 1;
  float maxAnisotropy = 1;
  //! the most samples of a multisampled render target or window (1: none)
  int maxSamples = 1;
  //! FillMode::Wireframe works (not on OpenGL ES / WebGL)
  bool wireframe = false;
  //! the backend's API version, major*10+minor (e.g. 46 for OpenGL 4.6, 32
  //! for OpenGL ES 3.2, 30 for WebGL 2)
  int apiVersion = 0;
  //! the API is OpenGL ES or WebGL
  bool embedded = false;
  //! compute shaders, storage buffers, indirect draws and dispatches
  //! (OpenGL 4.3, OpenGL ES 3.1; not WebGL 2)
  /*! Code that uses them needs another path where this is false, since
      the web never has them. */
  bool compute = false;
  //! the most work groups of a dispatch in x, y and z
  int maxComputeWorkGroupCount[3] = {0, 0, 0};
  //! the largest work group in x, y and z, and its most invocations
  int maxComputeWorkGroupSize[3] = {0, 0, 0};
  int maxComputeWorkGroupInvocations = 0;
  //! bytes of shared memory in a work group
  int maxComputeSharedMemorySize = 0;
  //! the largest storage block in bytes
  int maxStorageBufferSize = 0;
  //! storage buffer offsets in setStorageBuffer must be multiples of this
  int storageBufferOffsetAlignment = 1;
  //! storage blocks a vertex shader may use (0 on many OpenGL ES GPUs: read
  //! the data as vertex attributes there instead)
  int maxVertexStorageBuffers = 0;
  //! GPU timers (RenderDevice::createTimer): OpenGL 3.3, and OpenGL ES or
  //! WebGL 2 with EXT_disjoint_timer_query (browsers often leave it out)
  bool timers = false;
  //! render targets may have the format RGBA16F: OpenGL, OpenGL ES 3.2, and
  //! OpenGL ES 3.0 and WebGL 2 with EXT_color_buffer_float or _half_float
  bool floatTargets = false;
};

//! how the backend's clip space differs from OpenGL's
/*! RenderDevice::adjustProjection uses this, so engine code never hard-codes
    either convention. */
struct ClipSpace{
  //! depth runs from 0 to 1 (Vulkan, Direct3D) instead of -1 to 1 (OpenGL)
  bool depthZeroToOne = false;
  //! clip-space y points down (Vulkan) instead of up
  bool yDown = false;
  //! row 0 of textures and render targets is the top (Vulkan, Direct3D)
  /*! instead of the bottom (OpenGL) */
  bool originTopLeft = false;
};

//! a rectangle in pixels, from the target's bottom left corner (OpenGL's convention)
/*! Backends whose origin is the top left convert it. */
struct Rect{
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
};

//! a viewport in pixels, from the target's bottom left corner like Rect
struct Viewport{
  float x = 0;
  float y = 0;
  float width = 0;
  float height = 0;
  float minDepth = 0;
  float maxDepth = 1;
};

struct ClearColor{
  float r = 0;
  float g = 0;
  float b = 0;
  float a = 1;
};

// --- buffers ---

enum class BufferType{
  Vertex,
  Index,
  Uniform,
  //! only a storage buffer (BufferDesc::storage is implied)
  Storage,
};

enum class Usage{
  //! written once at creation
  Immutable,
  //! updated now and then
  Dynamic,
  //! rewritten every frame
  Stream,
};

enum class IndexType{
  UInt16,
  UInt32,
};

struct BufferDesc{
  BufferType type = BufferType::Vertex;
  Usage usage = Usage::Immutable;
  //! size in bytes; uniform buffers use the std140 layout
  size_t size = 0;
  //! can also be a storage buffer (setStorageBuffer), e.g. a vertex buffer
  //! that a compute shader writes; needs Caps::compute
  /*! Only storage buffers can hold the arguments of indirect draws and
      dispatches. */
  bool storage = false;

  //! is it a storage buffer, by its type or the flag?
  bool isStorage() const {return storage || type == BufferType::Storage;}
};

//! the arguments of RenderDevice::drawIndirect in a storage buffer
/*! firstInstance must be 0 on OpenGL ES. */
struct DrawIndirectArgs{
  uint32_t vertexCount = 0;
  uint32_t instanceCount = 0;
  uint32_t firstVertex = 0;
  uint32_t firstInstance = 0;
};

//! the arguments of RenderDevice::drawIndexedIndirect in a storage buffer
/*! firstInstance must be 0 on OpenGL ES. */
struct DrawIndexedIndirectArgs{
  uint32_t indexCount = 0;
  uint32_t instanceCount = 0;
  uint32_t firstIndex = 0;
  int32_t baseVertex = 0;
  uint32_t firstInstance = 0;
};

//! the arguments of RenderDevice::dispatchIndirect in a storage buffer: the work groups
struct DispatchIndirectArgs{
  uint32_t x = 1;
  uint32_t y = 1;
  uint32_t z = 1;
};

//! what a barrier (RenderDevice::barrier) makes later commands see of the
//! storage buffers that compute shaders wrote before
enum BarrierBit{
  //! shaders reading or writing storage buffers
  BARRIER_STORAGE = 1,
  //! vertex and index buffers
  BARRIER_VERTEX = 2,
  //! the arguments of indirect draws and dispatches
  BARRIER_INDIRECT = 4,
  //! uniform buffers
  BARRIER_UNIFORM = 8,
  //! updateBuffer (readBuffer waits by itself)
  BARRIER_UPDATE = 16,
  BARRIER_ALL = 31,
};

// --- textures and samplers ---

enum class TextureType{
  Texture2D,
  Texture2DArray,
  Cube,
};

enum class Format{
  Undefined,
  R8,
  RG8,
  RGB8,
  RGBA8,
  //! RGBA8 with sRGB-encoded colour channels
  SRGBA8,
  R16F,
  RG16F,
  RGBA16F,
  R32F,
  RG32F,
  RGBA32F,
  Depth16,
  Depth24,
  Depth32F,
  Depth24Stencil8,
};

//! bytes per pixel of a colour or depth format (0 for Undefined)
inline int formatSize(Format fmt){
  switch (fmt){
    case Format::R8: return 1;
    case Format::RG8: return 2;
    case Format::RGB8: return 3;
    case Format::RGBA8: return 4;
    case Format::SRGBA8: return 4;
    case Format::R16F: return 2;
    case Format::RG16F: return 4;
    case Format::RGBA16F: return 8;
    case Format::R32F: return 4;
    case Format::RG32F: return 8;
    case Format::RGBA32F: return 16;
    case Format::Depth16: return 2;
    case Format::Depth24: return 4;
    case Format::Depth32F: return 4;
    case Format::Depth24Stencil8: return 4;
    default: return 0;
  }
}

inline bool isDepthFormat(Format fmt){
  return fmt == Format::Depth16 || fmt == Format::Depth24 || fmt == Format::Depth32F || fmt == Format::Depth24Stencil8;
}

struct TextureDesc{
  TextureType type = TextureType::Texture2D;
  Format format = Format::RGBA8;
  int width = 0;
  int height = 0;
  //! array layers (Texture2DArray); 6 for Cube
  int layers = 1;
  //! 0 means the full mip chain
  int mipLevels = 1;
  //! can be sampled in shaders
  bool sampled = true;
  //! can be attached to a render target
  bool renderTarget = false;
};

//! a part of a texture to update
struct TextureRegion{
  int mipLevel = 0;
  int layer = 0;
  int x = 0;
  int y = 0;
  int width = 0;
  int height = 0;
};

enum class Filter{
  Nearest,
  Linear,
};

enum class MipFilter{
  //! only mip level 0
  Off,
  Nearest,
  Linear,
};

enum class AddressMode{
  Repeat,
  MirroredRepeat,
  ClampToEdge,
};

enum class CompareFunc{
  NeverPass,
  Less,
  Equal,
  LessEqual,
  Greater,
  NotEqual,
  GreaterEqual,
  AlwaysPass,
};

struct SamplerDesc{
  Filter minFilter = Filter::Linear;
  Filter magFilter = Filter::Linear;
  MipFilter mipFilter = MipFilter::Off;
  AddressMode addressU = AddressMode::Repeat;
  AddressMode addressV = AddressMode::Repeat;
  AddressMode addressW = AddressMode::Repeat;
  float maxAnisotropy = 1;
  //! compares a reference with the depth texture's values instead of
  //! reading them (sampler2DShadow): 1 where compareFunc(reference, value)
  //! holds, 0 where not, and with Filter::Linear the four nearest results
  //! blended (percentage-closer filtering in hardware)
  bool compare = false;
  CompareFunc compareFunc = CompareFunc::LessEqual;
};

// --- render targets ---

struct RenderTargetDesc{
  int width = 0;
  int height = 0;
  //! the colour attachments' formats, at most MAX_COLOR_ATTACHMENTS
  std::vector<Format> colorFormats = {Format::RGBA8};
  //! Undefined for no depth attachment
  Format depthFormat = Format::Depth24;
  //! the attachments can be sampled afterwards
  bool sampled = true;
  //! samples per pixel; more than 1 makes a multisampled target, whose
  //! attachments can't be sampled or read (no textures: getColorTexture and
  //! getDepthTexture give nullptr) but are resolved into a target with one
  //! sample (RenderDevice::resolve); clamped to Caps::maxSamples
  int samples = 1;
};

// --- shaders ---

//! a name in the shader source and the slot it is bound to
/*! GLSL 3.30 and GLSL ES 3.00 can't declare bindings in the source, so the
    backend binds uniform blocks and samplers by name. Vertex inputs use
    layout(location = n), which both support. */
struct SlotBinding{
  std::string name;
  int slot = 0;
};

//! the GLSL a shader is written in
enum class ShaderLevel{
  //! the common subset of GLSL 3.30 and GLSL ES 3.00 (WebGL 2)
  Base,
  //! GLSL 4.30 / GLSL ES 3.10: storage blocks, compute shaders, binding
  //! qualifiers; needs Caps::compute
  Compute,
};

//! a shader: a vertex and a fragment shader, or a compute shader
/*! Storage blocks name their slot in the source, with
    layout(std430, binding = n), since OpenGL ES can't bind them by name. */
struct ShaderDesc{
  //! the source without a #version line (the backend adds it)
  std::string vertexSource;
  std::string fragmentSource;
  //! a compute shader instead of the vertex and fragment shaders (the level is Compute)
  std::string computeSource;
  //! the level of the vertex and fragment shaders (e.g. Compute to read
  //! storage buffers, see Caps::maxVertexStorageBuffers)
  ShaderLevel level = ShaderLevel::Base;
  //! uniform blocks to uniform buffer slots (setUniformBuffer)
  std::vector<SlotBinding> uniformBlocks;
  //! samplers to texture slots (setTexture)
  std::vector<SlotBinding> textures;
  //! for messages
  std::string name;
};

// --- pipelines ---

//! the format of a vertex attribute
/*! The float and normalised formats feed float inputs (float, vec2, ...),
    the other integer formats integer inputs (uvec4, ivec2, int). */
enum class VertexFormat{
  Float,
  Float2,
  Float3,
  Float4,
  //! four bytes, normalised to 0..1
  UByte4Norm,
  //! four bytes for a uvec4
  UByte4,
  //! two shorts for an ivec2
  Short2,
  //! two shorts, normalised to -1..1
  Short2Norm,
  //! an int
  Int,
};

struct VertexAttribute{
  //! the shader's layout(location = n)
  int location = 0;
  VertexFormat format = VertexFormat::Float3;
  //! the vertex buffer slot it is read from
  int bufferSlot = 0;
  //! byte offset in the vertex
  int offset = 0;
};

struct VertexBufferLayout{
  //! bytes per vertex (or instance)
  int stride = 0;
  //! advance per instance instead of per vertex
  bool perInstance = false;
};

struct VertexLayout{
  std::vector<VertexAttribute> attributes;
  //! indexed by buffer slot
  std::vector<VertexBufferLayout> buffers;
};

enum class PrimitiveType{
  Points,
  Lines,
  LineStrip,
  Triangles,
  TriangleStrip,
};

enum class BlendFactor{
  Zero,
  One,
  SrcColor,
  OneMinusSrcColor,
  DstColor,
  OneMinusDstColor,
  SrcAlpha,
  OneMinusSrcAlpha,
  DstAlpha,
  OneMinusDstAlpha,
};

enum class BlendOp{
  Add,
  Subtract,
  ReverseSubtract,
  Min,
  Max,
};

enum ColorMask{
  COLOR_R = 1,
  COLOR_G = 2,
  COLOR_B = 4,
  COLOR_A = 8,
  COLOR_ALL = 15,
};

struct BlendState{
  bool enabled = false;
  BlendFactor srcColor = BlendFactor::One;
  BlendFactor dstColor = BlendFactor::Zero;
  BlendOp colorOp = BlendOp::Add;
  BlendFactor srcAlpha = BlendFactor::One;
  BlendFactor dstAlpha = BlendFactor::Zero;
  BlendOp alphaOp = BlendOp::Add;
  //! ColorMask bits
  int writeMask = COLOR_ALL;
};

struct DepthState{
  bool test = false;
  bool write = false;
  CompareFunc compare = CompareFunc::LessEqual;
};

enum class CullMode{
  Off,
  Front,
  Back,
};

enum class FrontFace{
  CounterClockwise,
  Clockwise,
};

enum class FillMode{
  Solid,
  //! needs Caps::wireframe
  Wireframe,
};

struct RasterState{
  CullMode cull = CullMode::Off;
  FrontFace frontFace = FrontFace::CounterClockwise;
  FillMode fill = FillMode::Solid;
};

class Shader;

//! everything about drawing that is fixed up front
struct PipelineDesc{
  Shader* shader = nullptr;
  VertexLayout vertexLayout;
  PrimitiveType primitive = PrimitiveType::Triangles;
  BlendState blend;
  DepthState depth;
  RasterState raster;
  //! for messages
  std::string name;
};

//! a compute shader ready to dispatch (needs Caps::compute)
struct ComputePipelineDesc{
  //! a shader made from ShaderDesc::computeSource
  Shader* shader = nullptr;
  //! for messages
  std::string name;
};

// --- passes ---

enum class LoadAction{
  //! keep the previous contents
  Load,
  //! clear to the pass's clear value
  Clear,
  //! the contents don't matter (every pixel gets drawn)
  DontCare,
};

class RenderTarget;

struct PassDesc{
  //! nullptr for the window
  RenderTarget* target = nullptr;
  LoadAction colorLoad = LoadAction::Clear;
  LoadAction depthLoad = LoadAction::Clear;
  ClearColor clearColor;
  float clearDepth = 1;
  int clearStencil = 0;
};

}
}

#endif
