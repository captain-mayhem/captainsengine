#include <gtest/gtest.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <vector>

#include <io/Tracing.h>
#include <io/TraceManager.h>
#include <renderer/renderdevice.h>
#include <renderer/shaderlibrary.h>

#include "testenv.h"
#include "testwindow.h"
#include "registerTestShaders.h"

using namespace CGE::Gfx;
using TestEnv::TestWindow;

// The shader library and the OpenGL backend's resources and draws. The GL
// tests draw into render targets on a hidden window and read the pixels
// back. They skip themselves where no window can be created or the driver
// has no OpenGL 3.3 core profile; the compute tests (GLCompute) skip
// themselves without OpenGL 4.3 / OpenGL ES 3.1.

TEST(ShaderLibrary, ResolvesIncludes){
  std::string source;
  ASSERT_TRUE(ShaderLibrary::loadSource("engine/color.vert", source));
  EXPECT_NE(source.find("uniform CGE_Frame"), std::string::npos);
  EXPECT_NE(source.find("void main()"), std::string::npos);
  EXPECT_EQ(source.find("#include"), std::string::npos);
}

TEST(ShaderLibrary, IncludesBuiltinFilesFromAssets){
  std::string source;
  ASSERT_TRUE(ShaderLibrary::loadSource(TestEnv::dataFile("shaders/include.vert"), source));
  EXPECT_NE(source.find("uniform CGE_Draw"), std::string::npos);
  EXPECT_NE(source.find("a_test"), std::string::npos);
}

TEST(ShaderLibrary, MissingFilesFail){
  std::string source;
  EXPECT_FALSE(ShaderLibrary::loadSource("engine/missing.vert", source));
  EXPECT_FALSE(ShaderLibrary::loadSource(TestEnv::dataFile("shaders/missing.vert"), source));
  ShaderDesc desc;
  EXPECT_FALSE(ShaderLibrary::loadDesc("engine/color.vert", "engine/missing.frag", desc));
}

TEST(ShaderLibrary, FindsFilesCompiledIntoTheApplication){
  std::string source;
  //cge_embed_shaders in tests/CMakeLists.txt; adding them twice does no harm
  registerTestShaders();
  registerTestShaders();
  ASSERT_TRUE(ShaderLibrary::loadSource("test/embedded.vert", source));
  EXPECT_NE(source.find("a_embedded"), std::string::npos);
  EXPECT_NE(source.find("uniform CGE_Frame"), std::string::npos);
  EXPECT_FALSE(ShaderLibrary::loadSource("test/missing.vert", source));
}

TEST(ShaderLibrary, BuiltinDescriptionsBindTheEngineSlots){
  ShaderDesc desc = ShaderLibrary::getBuiltinDesc(BuiltinShader::Textured);
  EXPECT_EQ(desc.name, "engine/textured");
  EXPECT_FALSE(desc.vertexSource.empty());
  EXPECT_NE(desc.fragmentSource.find("cge_texture"), std::string::npos);
  ASSERT_EQ(desc.uniformBlocks.size(), 8u);
  EXPECT_EQ(desc.uniformBlocks[0].name, "CGE_Frame");
  EXPECT_EQ(desc.uniformBlocks[0].slot, SLOT_FRAME);
  EXPECT_EQ(desc.uniformBlocks[1].name, "CGE_Draw");
  EXPECT_EQ(desc.uniformBlocks[1].slot, SLOT_DRAW);
  EXPECT_EQ(desc.uniformBlocks[2].name, "CGE_Material");
  EXPECT_EQ(desc.uniformBlocks[2].slot, SLOT_MATERIAL);
  EXPECT_EQ(desc.uniformBlocks[3].name, "CGE_Lights");
  EXPECT_EQ(desc.uniformBlocks[3].slot, SLOT_LIGHTS);
  EXPECT_EQ(desc.uniformBlocks[4].name, "CGE_Skin");
  EXPECT_EQ(desc.uniformBlocks[4].slot, SLOT_SKIN);
  EXPECT_EQ(desc.uniformBlocks[5].name, "CGE_Shadows");
  EXPECT_EQ(desc.uniformBlocks[5].slot, SLOT_SHADOWS);
  EXPECT_EQ(desc.uniformBlocks[6].name, "CGE_Ambient");
  EXPECT_EQ(desc.uniformBlocks[6].slot, SLOT_AMBIENT);
  EXPECT_EQ(desc.uniformBlocks[7].name, "CGE_Environment");
  EXPECT_EQ(desc.uniformBlocks[7].slot, SLOT_ENVIRONMENT);
  //cge_texture, the metallic-roughness material's textures (pbr.glsl), the shadow map, the lightmap and its shadow mask
  ASSERT_EQ(desc.textures.size(), 8u);
  EXPECT_EQ(desc.textures[0].name, "cge_texture");
  EXPECT_EQ(desc.textures[0].slot, SLOT_TEXTURE);
  EXPECT_EQ(desc.textures[1].name, "cge_metallicRoughnessTexture");
  EXPECT_EQ(desc.textures[1].slot, SLOT_METALLIC_ROUGHNESS);
  EXPECT_EQ(desc.textures[2].name, "cge_normalTexture");
  EXPECT_EQ(desc.textures[2].slot, SLOT_NORMAL_MAP);
  EXPECT_EQ(desc.textures[3].name, "cge_occlusionTexture");
  EXPECT_EQ(desc.textures[3].slot, SLOT_OCCLUSION);
  EXPECT_EQ(desc.textures[5].name, "cge_shadowMap");
  EXPECT_EQ(desc.textures[5].slot, SLOT_SHADOW_MAP);
  EXPECT_EQ(desc.textures[4].name, "cge_emissiveTexture");
  EXPECT_EQ(desc.textures[4].slot, SLOT_EMISSIVE);
  EXPECT_EQ(desc.textures[6].name, "cge_lightmap");
  EXPECT_EQ(desc.textures[6].slot, SLOT_LIGHTMAP);
  EXPECT_EQ(desc.textures[7].name, "cge_shadowMask");
  EXPECT_EQ(desc.textures[7].slot, SLOT_SHADOW_MASK);
}

#if defined(CGE_TEST_WINDOW)

namespace{

//! the vertex of the built-in shaders' pipelines in these tests
struct Vertex{
  float x, y, z;
  uint8_t color[4];
  float u, v;
};

VertexLayout vertexLayout(){
  VertexLayout layout;
  layout.attributes = {
    {ATTR_POSITION, VertexFormat::Float3, 0, 0},
    {ATTR_COLOR, VertexFormat::UByte4Norm, 0, 12},
    {ATTR_TEXCOORD, VertexFormat::Float2, 0, 16},
  };
  layout.buffers = {{(int)sizeof(Vertex), false}};
  return layout;
}

//! a white quad from (x0, y0) to (x1, y1) at depth z as a triangle strip
std::vector<Vertex> quad(float x0, float y0, float x1, float y1, float z = 0){
  return {
    {x0, y0, z, {255, 255, 255, 255}, 0, 0},
    {x1, y0, z, {255, 255, 255, 255}, 1, 0},
    {x0, y1, z, {255, 255, 255, 255}, 0, 1},
    {x1, y1, z, {255, 255, 255, 255}, 1, 1},
  };
}

struct Pixel{
  uint8_t r, g, b, a;
};

::testing::AssertionResult isNear(const Pixel& p, int r, int g, int b, int a = 255, int tolerance = 2){
  if (abs(p.r-r) <= tolerance && abs(p.g-g) <= tolerance && abs(p.b-b) <= tolerance && abs(p.a-a) <= tolerance)
    return ::testing::AssertionSuccess();
  return ::testing::AssertionFailure() << "pixel (" << (int)p.r << ", " << (int)p.g << ", " << (int)p.b << ", " << (int)p.a
    << ") instead of (" << r << ", " << g << ", " << b << ", " << a << ")";
}

class GLBackend : public ::testing::Test{
protected:
  void SetUp() override{
    device_ = RenderDevice::create("OpenGL");
    ASSERT_NE(device_, nullptr);
    DeviceDesc desc;
    desc.debug = true;
    if (!window_.create(*device_, desc))
      GTEST_SKIP() << "no window";
    if (!device_->init(window_.native(), desc))
      GTEST_SKIP() << "no OpenGL 3.3 core-profile driver";
    sampler_ = device_->createSampler(SamplerDesc());
    ASSERT_NE(sampler_, nullptr);
    FrameUniforms frame;
    frameBuffer_ = device_->createBuffer({BufferType::Uniform, Usage::Dynamic, sizeof(frame)}, &frame);
    ASSERT_NE(frameBuffer_, nullptr);
  }

  void TearDown() override{
    sampler_.reset();
    frameBuffer_.reset();
  }

  std::unique_ptr<RenderTarget> target(int width, int height, Format depth = Format::Undefined){
    RenderTargetDesc desc;
    desc.width = width;
    desc.height = height;
    desc.depthFormat = depth;
    return device_->createRenderTarget(desc);
  }

  std::unique_ptr<Buffer> vertices(const std::vector<Vertex>& data){
    return device_->createBuffer({BufferType::Vertex, Usage::Immutable, data.size()*sizeof(Vertex)}, data.data());
  }

  std::unique_ptr<Buffer> drawUniforms(float r, float g, float b, float a){
    DrawUniforms draw;
    draw.color[0] = r;
    draw.color[1] = g;
    draw.color[2] = b;
    draw.color[3] = a;
    return device_->createBuffer({BufferType::Uniform, Usage::Dynamic, sizeof(draw)}, &draw);
  }

  std::unique_ptr<Pipeline> pipeline(Shader* shader, PrimitiveType primitive = PrimitiveType::TriangleStrip){
    PipelineDesc desc;
    desc.shader = shader;
    desc.vertexLayout = vertexLayout();
    desc.primitive = primitive;
    return device_->createPipeline(desc);
  }

  //! starts a frame and a pass into target, cleared to the colour
  void begin(RenderTarget* target, float r, float g, float b){
    ASSERT_TRUE(device_->beginFrame());
    PassDesc pass;
    pass.target = target;
    pass.clearColor = {r, g, b, 1};
    ASSERT_TRUE(device_->beginPass(pass));
    device_->setUniformBuffer(SLOT_FRAME, frameBuffer_.get());
  }

  void end(){
    device_->endPass();
    device_->endFrame();
  }

  std::vector<Pixel> read(RenderTarget* target, int attachment = 0){
    const RenderTargetDesc& desc = target->getDesc();
    std::vector<Pixel> pixels(desc.width*desc.height);
    EXPECT_TRUE(device_->readPixels(target, attachment, {0, 0, desc.width, desc.height}, pixels.data()));
    return pixels;
  }

  //declared first, so the device goes before the window
  TestWindow window_;
  std::unique_ptr<RenderDevice> device_;
  std::unique_ptr<Sampler> sampler_;
  std::unique_ptr<Buffer> frameBuffer_;
};

}

TEST_F(GLBackend, ClearsRenderTargets){
  auto rt = target(4, 4);
  ASSERT_NE(rt, nullptr);
  begin(rt.get(), 1, 0, 0);
  end();
  for (const Pixel& p : read(rt.get()))
    EXPECT_TRUE(isNear(p, 255, 0, 0));
}

TEST_F(GLBackend, DrawsWithTheColorShader){
  auto rt = target(8, 4);
  auto shader = ShaderLibrary::createBuiltin(*device_, BuiltinShader::Color);
  ASSERT_NE(shader, nullptr);
  auto pipe = pipeline(shader.get());
  ASSERT_NE(pipe, nullptr);
  auto left = vertices(quad(-1, -1, 0, 1));
  auto green = drawUniforms(0, 1, 0, 1);
  begin(rt.get(), 0, 0, 0);
  device_->setPipeline(pipe.get());
  device_->setVertexBuffer(0, left.get());
  device_->setUniformBuffer(SLOT_DRAW, green.get());
  device_->draw(4);
  end();
  std::vector<Pixel> pixels = read(rt.get());
  for (int y = 0; y < 4; y++){
    EXPECT_TRUE(isNear(pixels[y*8+0], 0, 255, 0));
    EXPECT_TRUE(isNear(pixels[y*8+3], 0, 255, 0));
    EXPECT_TRUE(isNear(pixels[y*8+4], 0, 0, 0));
    EXPECT_TRUE(isNear(pixels[y*8+7], 0, 0, 0));
  }
}

TEST_F(GLBackend, BindsUniformBufferRanges){
  auto rt = target(8, 2);
  auto shader = ShaderLibrary::createBuiltin(*device_, BuiltinShader::Color);
  auto pipe = pipeline(shader.get());
  ASSERT_NE(pipe, nullptr);
  //two DrawUniforms in one buffer, at aligned offsets
  size_t align = device_->getCaps().uniformBufferOffsetAlignment;
  size_t stride = (sizeof(DrawUniforms)+align-1)/align*align;
  std::vector<uint8_t> data(stride+sizeof(DrawUniforms));
  DrawUniforms red, blue;
  red.color[1] = red.color[2] = 0;
  blue.color[0] = blue.color[1] = 0;
  memcpy(&data[0], &red, sizeof(red));
  memcpy(&data[stride], &blue, sizeof(blue));
  auto uniforms = device_->createBuffer({BufferType::Uniform, Usage::Immutable, data.size()}, data.data());
  std::vector<Vertex> all = quad(-1, -1, 0, 1);
  std::vector<Vertex> right = quad(0, -1, 1, 1);
  all.insert(all.end(), right.begin(), right.end());
  auto buffer = vertices(all);
  begin(rt.get(), 0, 0, 0);
  device_->setPipeline(pipe.get());
  device_->setVertexBuffer(0, buffer.get());
  device_->setUniformBuffer(SLOT_DRAW, uniforms.get(), 0, sizeof(DrawUniforms));
  device_->draw(4);
  device_->setUniformBuffer(SLOT_DRAW, uniforms.get(), stride, sizeof(DrawUniforms));
  device_->draw(4, 1, 4);
  end();
  std::vector<Pixel> pixels = read(rt.get());
  EXPECT_TRUE(isNear(pixels[1], 255, 0, 0));
  EXPECT_TRUE(isNear(pixels[6], 0, 0, 255));
}

TEST_F(GLBackend, SamplesTextures){
  auto rt = target(4, 4);
  auto shader = ShaderLibrary::createBuiltin(*device_, BuiltinShader::Textured);
  ASSERT_NE(shader, nullptr);
  auto pipe = pipeline(shader.get());
  //row 0 (the bottom): red, green; row 1: blue, white
  const uint8_t texels[] = {255, 0, 0, 255, 0, 255, 0, 255, 0, 0, 255, 255, 255, 255, 255, 255};
  TextureDesc texDesc;
  texDesc.width = 2;
  texDesc.height = 2;
  auto texture = device_->createTexture(texDesc, texels);
  ASSERT_NE(texture, nullptr);
  SamplerDesc nearest;
  nearest.minFilter = nearest.magFilter = Filter::Nearest;
  auto sampler = device_->createSampler(nearest);
  auto full = vertices(quad(-1, -1, 1, 1));
  auto white = drawUniforms(1, 1, 1, 1);
  begin(rt.get(), 0, 0, 0);
  device_->setPipeline(pipe.get());
  device_->setVertexBuffer(0, full.get());
  device_->setUniformBuffer(SLOT_DRAW, white.get());
  device_->setTexture(SLOT_TEXTURE, texture.get(), sampler.get());
  device_->draw(4);
  end();
  std::vector<Pixel> pixels = read(rt.get());
  EXPECT_TRUE(isNear(pixels[0], 255, 0, 0));
  EXPECT_TRUE(isNear(pixels[3], 0, 255, 0));
  EXPECT_TRUE(isNear(pixels[12], 0, 0, 255));
  EXPECT_TRUE(isNear(pixels[15], 255, 255, 255));
}

TEST_F(GLBackend, UpdatesTexturesAndGeneratesMipmaps){
  auto shader = ShaderLibrary::createBuiltin(*device_, BuiltinShader::Textured);
  auto pipe = pipeline(shader.get());
  ASSERT_NE(pipe, nullptr);
  //4x4 black with the full mip chain, then a white checkerboard written into it
  TextureDesc texDesc;
  texDesc.width = 4;
  texDesc.height = 4;
  texDesc.mipLevels = 0;
  std::vector<uint8_t> black(4*4*4, 0);
  auto texture = device_->createTexture(texDesc, black.data());
  ASSERT_NE(texture, nullptr);
  std::vector<uint8_t> checker(4*4*4, 255);
  for (int i = 0; i < 16; i++){
    if ((i%4+i/4)%2)
      memset(&checker[i*4], 0, 3);
  }
  device_->updateTexture(texture.get(), {0, 0, 0, 0, 4, 4}, checker.data());
  device_->generateMipmaps(texture.get());
  SamplerDesc mip;
  mip.mipFilter = MipFilter::Linear;
  auto sampler = device_->createSampler(mip);
  auto full = vertices(quad(-1, -1, 1, 1));
  auto white = drawUniforms(1, 1, 1, 1);
  //drawn into one pixel, the 4x4 texture is sampled from its 1x1 level: grey
  auto rt = target(1, 1);
  begin(rt.get(), 1, 0, 0);
  device_->setPipeline(pipe.get());
  device_->setVertexBuffer(0, full.get());
  device_->setUniformBuffer(SLOT_DRAW, white.get());
  device_->setTexture(SLOT_TEXTURE, texture.get(), sampler.get());
  device_->draw(4);
  end();
  EXPECT_TRUE(isNear(read(rt.get())[0], 128, 128, 128, 255, 3));
}

TEST_F(GLBackend, Blends){
  auto rt = target(2, 2);
  auto shader = ShaderLibrary::createBuiltin(*device_, BuiltinShader::Color);
  PipelineDesc desc;
  desc.shader = shader.get();
  desc.vertexLayout = vertexLayout();
  desc.primitive = PrimitiveType::TriangleStrip;
  desc.blend.enabled = true;
  desc.blend.srcColor = BlendFactor::SrcAlpha;
  desc.blend.dstColor = BlendFactor::OneMinusSrcAlpha;
  auto pipe = device_->createPipeline(desc);
  ASSERT_NE(pipe, nullptr);
  auto full = vertices(quad(-1, -1, 1, 1));
  auto red = drawUniforms(1, 0, 0, 0.5f);
  begin(rt.get(), 0, 0, 1);
  device_->setPipeline(pipe.get());
  device_->setVertexBuffer(0, full.get());
  device_->setUniformBuffer(SLOT_DRAW, red.get());
  device_->draw(4);
  end();
  //alpha: 0.5*1 + 0*1
  EXPECT_TRUE(isNear(read(rt.get())[0], 128, 0, 128, 128));
}

TEST_F(GLBackend, TestsDepth){
  auto rt = target(2, 2, Format::Depth24);
  ASSERT_NE(rt, nullptr);
  auto shader = ShaderLibrary::createBuiltin(*device_, BuiltinShader::Color);
  PipelineDesc desc;
  desc.shader = shader.get();
  desc.vertexLayout = vertexLayout();
  desc.primitive = PrimitiveType::TriangleStrip;
  desc.depth.test = true;
  desc.depth.write = true;
  desc.depth.compare = CompareFunc::Less;
  auto pipe = device_->createPipeline(desc);
  std::vector<Vertex> data = quad(-1, -1, 1, 1, -0.5f);
  std::vector<Vertex> farQuad = quad(-1, -1, 1, 1, 0.5f);
  data.insert(data.end(), farQuad.begin(), farQuad.end());
  auto buffer = vertices(data);
  auto red = drawUniforms(1, 0, 0, 1);
  auto green = drawUniforms(0, 1, 0, 1);
  begin(rt.get(), 0, 0, 0);
  device_->setPipeline(pipe.get());
  device_->setVertexBuffer(0, buffer.get());
  device_->setUniformBuffer(SLOT_DRAW, red.get());
  device_->draw(4);
  device_->setUniformBuffer(SLOT_DRAW, green.get());
  device_->draw(4, 1, 4);
  end();
  EXPECT_TRUE(isNear(read(rt.get())[0], 255, 0, 0));
}

namespace{

//! a strip across the whole width, inside row `row` of `height` pixels, from
//! 0.55 to 0.8 of the row's height: it covers no pixel's centre
std::vector<Vertex> thinStrip(int row, int height){
  const float pixel = 2.0f/height;
  const float bottom = -1+row*pixel;
  return quad(-1, bottom+0.55f*pixel, 1, bottom+0.8f*pixel);
}

//! the lower left half of the target, its edge the diagonal
std::vector<Vertex> lowerLeftTriangle(){
  std::vector<Vertex> strip = quad(-1, -1, 1, 1);
  return {strip[0], strip[1], strip[2]};
}

//! draws the strip and the triangle in green into a pass that has begun
void drawStripAndTriangle(RenderDevice& device, Pipeline* strip, Buffer* stripVertices, Pipeline* triangle,
  Buffer* triangleVertices, Buffer* green){
  device.setUniformBuffer(SLOT_DRAW, green);
  device.setPipeline(strip);
  device.setVertexBuffer(0, stripVertices);
  device.draw(4);
  device.setPipeline(triangle);
  device.setVertexBuffer(0, triangleVertices);
  device.draw(3);
}

}

TEST_F(GLBackend, MultisampledTargetsSmoothEdges){
  if (device_->getCaps().maxSamples < 4)
    GTEST_SKIP() << "the driver has fewer than 4 samples";
  const int size = 8;
  //the strip goes through the upper half, the triangle's edge through the lower left
  auto stripVertices = vertices(thinStrip(6, size));
  auto triangleVertices = vertices(lowerLeftTriangle());
  auto shader = ShaderLibrary::createBuiltin(*device_, BuiltinShader::Color);
  auto strip = pipeline(shader.get());
  auto triangle = pipeline(shader.get(), PrimitiveType::Triangles);
  auto green = drawUniforms(0, 1, 0, 1);
  ASSERT_NE(strip, nullptr);
  ASSERT_NE(triangle, nullptr);

  RenderTargetDesc desc;
  desc.width = size;
  desc.height = size;
  desc.depthFormat = Format::Depth24;
  desc.samples = 4;
  desc.sampled = false;
  auto multisampled = device_->createRenderTarget(desc);
  ASSERT_NE(multisampled, nullptr);
  EXPECT_EQ(multisampled->getDesc().samples, 4);
  EXPECT_EQ(multisampled->getColorTexture(0), nullptr);
  EXPECT_EQ(multisampled->getDepthTexture(), nullptr);
  auto resolved = target(size, size);
  auto single = target(size, size);
  ASSERT_NE(resolved, nullptr);
  ASSERT_NE(single, nullptr);

  begin(multisampled.get(), 0, 0, 0);
  drawStripAndTriangle(*device_, strip.get(), stripVertices.get(), triangle.get(), triangleVertices.get(), green.get());
  //not in a pass, and only into a target with one sample of the same size
  EXPECT_FALSE(device_->resolve(multisampled.get(), resolved.get()));
  device_->endPass();
  EXPECT_FALSE(device_->resolve(multisampled.get(), multisampled.get()));
  EXPECT_FALSE(device_->resolve(multisampled.get(), target(4, 4).get()));
  EXPECT_FALSE(device_->resolve(single.get(), resolved.get()));
  EXPECT_FALSE(device_->resolve(multisampled.get(), nullptr));
  EXPECT_TRUE(device_->resolve(multisampled.get(), resolved.get()));
  device_->endFrame();
  //a multisampled target is read after its resolve
  std::vector<Pixel> unread(size*size);
  EXPECT_FALSE(device_->readPixels(multisampled.get(), 0, {0, 0, size, size}, unread.data()));

  begin(single.get(), 0, 0, 0);
  drawStripAndTriangle(*device_, strip.get(), stripVertices.get(), triangle.get(), triangleVertices.get(), green.get());
  end();

  std::vector<Pixel> smooth = read(resolved.get());
  std::vector<Pixel> sharp = read(single.get());
  //right of the triangle, which reaches rows 5 to 7 in columns 0 to 2
  for (int x = 3; x < size; x++){
    //with one sample the strip covers no pixel's centre and is gone; with
    //four it covers some samples of every pixel of its row
    EXPECT_TRUE(isNear(sharp[6*size+x], 0, 0, 0)) << "x " << x;
    EXPECT_GT(smooth[6*size+x].g, 20) << "x " << x;
    EXPECT_LT(smooth[6*size+x].g, 235) << "x " << x;
    //the rows next to it stay black
    EXPECT_TRUE(isNear(smooth[5*size+x], 0, 0, 0)) << "x " << x;
    EXPECT_TRUE(isNear(smooth[7*size+x], 0, 0, 0)) << "x " << x;
  }
  //the triangle's edge below the strip: the pixels on the diagonal are
  //partly covered, with one sample they are either green or black
  for (int y = 0; y < 5; y++){
    const Pixel& edge = smooth[y*size+(size-1-y)];
    EXPECT_GT(edge.g, 20) << "y " << y;
    EXPECT_LT(edge.g, 235) << "y " << y;
    const Pixel& hard = sharp[y*size+(size-1-y)];
    EXPECT_TRUE(isNear(hard, 0, 255, 0) || isNear(hard, 0, 0, 0)) << "y " << y;
    //inside the triangle it is green as without multisampling
    EXPECT_TRUE(isNear(smooth[y*size], 0, 255, 0)) << "y " << y;
  }
}

namespace{

//! the backend with a multisampled window (DeviceDesc::samples)
class GLMultisampledWindow : public GLBackend{
protected:
  void SetUp() override{
    device_ = RenderDevice::create("OpenGL");
    ASSERT_NE(device_, nullptr);
    DeviceDesc desc;
    desc.debug = true;
    desc.samples = 4;
    if (!window_.create(*device_, desc))
      GTEST_SKIP() << "no window";
    if (!device_->init(window_.native(), desc))
      GTEST_SKIP() << "no OpenGL 3.3 core-profile driver";
    FrameUniforms frame;
    frameBuffer_ = device_->createBuffer({BufferType::Uniform, Usage::Dynamic, sizeof(frame)}, &frame);
    ASSERT_NE(frameBuffer_, nullptr);
  }
};

}

TEST_F(GLMultisampledWindow, SmoothsTheWindowsEdges){
  if (device_->getCaps().maxSamples < 4)
    GTEST_SKIP() << "the driver has fewer than 4 samples";
  EXPECT_EQ(device_->getSamples(), 4);
  const int width = device_->getWidth();
  const int height = device_->getHeight();
  ASSERT_GT(width, 0);
  ASSERT_GT(height, 4);
  const int row = height/2;
  auto stripVertices = vertices(thinStrip(row, height));
  auto shader = ShaderLibrary::createBuiltin(*device_, BuiltinShader::Color);
  auto strip = pipeline(shader.get());
  auto green = drawUniforms(0, 1, 0, 1);
  begin(nullptr, 0, 0, 0);
  device_->setUniformBuffer(SLOT_DRAW, green.get());
  device_->setPipeline(strip.get());
  device_->setVertexBuffer(0, stripVertices.get());
  device_->draw(4);
  //the window is read from the frame being drawn, in the pass or after it
  std::vector<Pixel> inPass(width*height);
  EXPECT_TRUE(device_->readPixels(nullptr, 0, {0, 0, width, height}, inPass.data()));
  device_->endPass();
  std::vector<Pixel> pixels(width*height);
  EXPECT_TRUE(device_->readPixels(nullptr, 0, {0, 0, width, height}, pixels.data()));
  device_->endFrame();
  for (int x = 0; x < width; x++){
    EXPECT_GT(pixels[row*width+x].g, 20) << "x " << x;
    EXPECT_LT(pixels[row*width+x].g, 235) << "x " << x;
    EXPECT_EQ(pixels[row*width+x].g, inPass[row*width+x].g) << "x " << x;
    EXPECT_TRUE(isNear(pixels[(row-1)*width+x], 0, 0, 0)) << "x " << x;
    EXPECT_TRUE(isNear(pixels[(row+1)*width+x], 0, 0, 0)) << "x " << x;
  }
}

TEST_F(GLMultisampledWindow, MakesItsBufferAgainOnAResize){
  if (device_->getCaps().maxSamples < 2)
    GTEST_SKIP() << "the driver has no multisampling";
  //a smaller drawable: the buffer gets the new size, and passes and reads use it
  const int width = (std::max)(1, device_->getWidth()/2);
  const int height = (std::max)(1, device_->getHeight()/2);
  device_->resize(width, height);
  begin(nullptr, 1, 0, 0);
  EXPECT_EQ(device_->getViewport().width, (float)width);
  device_->endPass();
  std::vector<Pixel> pixels(width*height);
  EXPECT_TRUE(device_->readPixels(nullptr, 0, {0, 0, width, height}, pixels.data()));
  device_->endFrame();
  EXPECT_TRUE(isNear(pixels[0], 255, 0, 0));
  EXPECT_TRUE(isNear(pixels[width*height-1], 255, 0, 0));
}

TEST_F(GLBackend, DrawsIndexedInstances){
  //the source has no #version line: the backend adds it
  ShaderDesc shaderDesc;
  shaderDesc.name = "instances";
  shaderDesc.vertexSource =
    "layout(location = 0) in vec2 a_position;\n"
    "layout(location = 4) in vec4 a_instance;\n"
    "layout(location = 5) in uvec4 a_id;\n"
    "out vec4 v_color;\n"
    "void main(){\n"
    "  v_color = vec4(a_instance.zw, float(a_id.x)/255.0, 1.0);\n"
    "  gl_Position = vec4(a_position+vec2(a_instance.x, 0.0), 0.0, 1.0);\n"
    "}\n";
  shaderDesc.fragmentSource =
    "in vec4 v_color;\n"
    "out vec4 o_color;\n"
    "void main(){\n"
    "  o_color = v_color;\n"
    "}\n";
  auto shader = device_->createShader(shaderDesc);
  ASSERT_NE(shader, nullptr);
  PipelineDesc desc;
  desc.shader = shader.get();
  desc.vertexLayout.attributes = {
    {0, VertexFormat::Float2, 0, 0},
    {4, VertexFormat::Float4, 1, 0},
    {5, VertexFormat::UByte4, 1, 16},
  };
  desc.vertexLayout.buffers = {{8, false}, {20, true}};
  auto pipe = device_->createPipeline(desc);
  ASSERT_NE(pipe, nullptr);
  const float corners[] = {-1, -1, 0, -1, 0, 1, -1, 1};
  auto vertexBuffer = device_->createBuffer({BufferType::Vertex, Usage::Immutable, sizeof(corners)}, corners);
  const uint16_t indices[] = {0, 1, 2, 0, 2, 3};
  auto indexBuffer = device_->createBuffer({BufferType::Index, Usage::Immutable, sizeof(indices)}, indices);
  //x offset, red, green, and an id in the blue channel
  struct Instance{
    float offset, unused, r, g;
    uint8_t id[4];
  };
  const Instance instances[] = {{0, 0, 1, 0, {0, 0, 0, 0}}, {1, 0, 0, 1, {255, 0, 0, 0}}};
  auto instanceBuffer = device_->createBuffer({BufferType::Vertex, Usage::Immutable, sizeof(instances)}, instances);
  auto rt = target(4, 2);
  begin(rt.get(), 0, 0, 0);
  device_->setPipeline(pipe.get());
  device_->setVertexBuffer(0, vertexBuffer.get());
  device_->setVertexBuffer(1, instanceBuffer.get());
  device_->setIndexBuffer(indexBuffer.get(), IndexType::UInt16);
  device_->drawIndexed(6, 2);
  end();
  std::vector<Pixel> pixels = read(rt.get());
  EXPECT_TRUE(isNear(pixels[0], 255, 0, 0));
  EXPECT_TRUE(isNear(pixels[3], 0, 255, 255));
}

TEST_F(GLBackend, DrawsIntoSeveralAttachments){
  ShaderDesc shaderDesc;
  shaderDesc.name = "two outputs";
  shaderDesc.vertexSource =
    "layout(location = 0) in vec3 a_position;\n"
    "void main(){\n"
    "  gl_Position = vec4(a_position, 1.0);\n"
    "}\n";
  shaderDesc.fragmentSource =
    "layout(location = 0) out vec4 o_first;\n"
    "layout(location = 1) out vec4 o_second;\n"
    "void main(){\n"
    "  o_first = vec4(1.0, 0.0, 0.0, 1.0);\n"
    "  o_second = vec4(0.0, 1.0, 0.0, 1.0);\n"
    "}\n";
  auto shader = device_->createShader(shaderDesc);
  ASSERT_NE(shader, nullptr);
  auto pipe = pipeline(shader.get());
  RenderTargetDesc rtDesc;
  rtDesc.width = 2;
  rtDesc.height = 2;
  rtDesc.colorFormats = {Format::RGBA8, Format::RGBA8};
  auto rt = device_->createRenderTarget(rtDesc);
  ASSERT_NE(rt, nullptr);
  ASSERT_NE(rt->getColorTexture(1), nullptr);
  EXPECT_NE(rt->getDepthTexture(), nullptr);
  auto full = vertices(quad(-1, -1, 1, 1));
  begin(rt.get(), 0, 0, 0);
  device_->setPipeline(pipe.get());
  device_->setVertexBuffer(0, full.get());
  device_->draw(4);
  end();
  EXPECT_TRUE(isNear(read(rt.get(), 0)[0], 255, 0, 0));
  EXPECT_TRUE(isNear(read(rt.get(), 1)[0], 0, 255, 0));
}

TEST_F(GLBackend, UpdatesBuffers){
  auto rt = target(2, 2);
  auto shader = ShaderLibrary::createBuiltin(*device_, BuiltinShader::Color);
  auto pipe = pipeline(shader.get());
  auto full = vertices(quad(-1, -1, 1, 1));
  auto uniforms = drawUniforms(1, 0, 0, 1);
  DrawUniforms blue;
  blue.color[0] = blue.color[1] = 0;
  device_->updateBuffer(uniforms.get(), 0, sizeof(blue), &blue);
  begin(rt.get(), 0, 0, 0);
  device_->setPipeline(pipe.get());
  device_->setVertexBuffer(0, full.get());
  device_->setUniformBuffer(SLOT_DRAW, uniforms.get());
  device_->draw(4);
  end();
  EXPECT_TRUE(isNear(read(rt.get())[0], 0, 0, 255));
  //a part of it: green only
  const float green[] = {0, 1, 0, 1};
  device_->updateBuffer(uniforms.get(), offsetof(DrawUniforms, color), sizeof(green), green);
  begin(rt.get(), 0, 0, 0);
  device_->setPipeline(pipe.get());
  device_->setVertexBuffer(0, full.get());
  device_->setUniformBuffer(SLOT_DRAW, uniforms.get());
  device_->draw(4);
  end();
  EXPECT_TRUE(isNear(read(rt.get())[0], 0, 255, 0));
}

TEST_F(GLBackend, ReusedGLNamesDontFoolTheStateCache){
  auto rt = target(8, 2);
  auto shader = ShaderLibrary::createBuiltin(*device_, BuiltinShader::Color);
  auto pipe = pipeline(shader.get());
  auto white = drawUniforms(1, 1, 1, 1);
  auto left = vertices(quad(-1, -1, 0, 1));
  begin(rt.get(), 0, 0, 0);
  device_->setPipeline(pipe.get());
  device_->setUniformBuffer(SLOT_DRAW, white.get());
  device_->setVertexBuffer(0, left.get());
  device_->draw(4);
  //GL usually gives the new buffer the deleted one's name
  left.reset();
  auto right = vertices(quad(0, -1, 1, 1));
  device_->setVertexBuffer(0, right.get());
  device_->draw(4);
  end();
  std::vector<Pixel> pixels = read(rt.get());
  EXPECT_TRUE(isNear(pixels[1], 255, 255, 255));
  EXPECT_TRUE(isNear(pixels[6], 255, 255, 255));
}

TEST_F(GLBackend, CreatesTextureKinds){
  TextureDesc desc;
  desc.width = 8;
  desc.height = 8;
  desc.type = TextureType::Texture2DArray;
  desc.layers = 3;
  desc.format = Format::R8;
  std::vector<uint8_t> data(8*8*3, 7);
  EXPECT_NE(device_->createTexture(desc, data.data()), nullptr);
  desc.type = TextureType::Cube;
  desc.layers = 6;
  desc.format = Format::RGBA16F;
  EXPECT_NE(device_->createTexture(desc, nullptr), nullptr);
  desc.type = TextureType::Texture2D;
  desc.layers = 1;
  desc.format = Format::SRGBA8;
  desc.mipLevels = 0;
  EXPECT_NE(device_->createTexture(desc, nullptr), nullptr);
  desc.format = Format::Depth24Stencil8;
  desc.mipLevels = 1;
  EXPECT_NE(device_->createTexture(desc, nullptr), nullptr);
  //invalid ones
  desc.type = TextureType::Cube;
  desc.layers = 5;
  EXPECT_EQ(device_->createTexture(desc, nullptr), nullptr);
  desc.type = TextureType::Texture2D;
  desc.width = 0;
  EXPECT_EQ(device_->createTexture(desc, nullptr), nullptr);
}

TEST_F(GLBackend, RejectsBrokenShaders){
  ShaderDesc desc;
  desc.name = "broken";
  desc.vertexSource = "void main(){\n  gl_Position = undefined;\n}\n";
  desc.fragmentSource = "out vec4 o;\nvoid main(){ o = vec4(1.0); }\n";
  EXPECT_EQ(device_->createShader(desc), nullptr);
}

namespace{

//! collects the error messages that are traced
class ErrorCollector : public CGE::TraceOutputter{
public:
  bool init() override {return true;}
  void trace(unsigned channel, int level, const char* function, const char* message) override{
    if (level <= TRACE_ERROR)
      errors.push_back(message);
  }
  std::vector<std::string> errors;
};

}

TEST_F(GLBackend, TracesDriverErrors){
  //desc.debug is set, so KHR_debug reports GL errors into the tracing
  ErrorCollector collector;
  CGE::TraceManager::instance()->setTraceOutputter(&collector);
  //the manager replays what was traced before
  collector.errors.clear();
  auto rt = target(2, 2);
  begin(rt.get(), 0, 0, 0);
  //not checked by the device, but an error for GL
  device_->setViewport({0, 0, -1, -1});
  end();
  CGE::TraceManager::instance()->removeTraceOutputter(&collector);
  bool found = false;
  for (const std::string& error : collector.errors)
    found |= error.find("GL ") != std::string::npos;
  EXPECT_TRUE(found) << "no GL error traced";
}

TEST_F(GLBackend, UnboundUniformBlocksReadZeros){
  //WebGL refuses draws whose shader has a uniform block without a buffer;
  //the device binds zeros there, which draw nothing with the Color shader
  //(model matrix and colour 0), and the application's buffer replaces them
  ErrorCollector collector;
  CGE::TraceManager::instance()->setTraceOutputter(&collector);
  collector.errors.clear();
  auto rt = target(8, 2);
  auto shader = ShaderLibrary::createBuiltin(*device_, BuiltinShader::Color);
  auto pipe = pipeline(shader.get());
  ASSERT_NE(pipe, nullptr);
  auto left = vertices(quad(-1, -1, 0, 1));
  auto right = vertices(quad(0, -1, 1, 1));
  auto green = drawUniforms(0, 1, 0, 1);
  begin(rt.get(), 1, 0, 0);
  device_->setPipeline(pipe.get());
  device_->setVertexBuffer(0, left.get());
  device_->draw(4);
  device_->setVertexBuffer(0, right.get());
  device_->setUniformBuffer(SLOT_DRAW, green.get());
  device_->draw(4);
  end();
  CGE::TraceManager::instance()->removeTraceOutputter(&collector);
  std::vector<Pixel> pixels = read(rt.get());
  EXPECT_TRUE(isNear(pixels[1], 255, 0, 0));
  EXPECT_TRUE(isNear(pixels[6], 0, 255, 0));
  EXPECT_TRUE(collector.errors.empty()) << collector.errors.front();
}

TEST_F(GLBackend, ReportsTheContextVersion){
  const Caps& caps = device_->getCaps();
  //for the test's output: what this machine's driver gave
  std::printf("OpenGL%s %d.%d, compute shaders: %s, GPU timers: %s\n", caps.embedded ? " ES" : "", caps.apiVersion/10, caps.apiVersion%10,
    caps.compute ? "yes" : "no", caps.timers ? "yes" : "no");
#if defined(__EMSCRIPTEN__)
  EXPECT_TRUE(caps.embedded);
  EXPECT_EQ(caps.apiVersion, 30);
  EXPECT_FALSE(caps.compute);
#elif defined(ANDROID)
  EXPECT_TRUE(caps.embedded);
  EXPECT_GE(caps.apiVersion, 30);
  EXPECT_EQ(caps.compute, caps.apiVersion >= 31);
#else
  EXPECT_FALSE(caps.embedded);
  EXPECT_GE(caps.apiVersion, 33);
  EXPECT_EQ(caps.compute, caps.apiVersion >= 43);
  //time-elapsed queries are core in OpenGL 3.3
  EXPECT_TRUE(caps.timers);
#endif
  if (caps.compute){
    EXPECT_GE(caps.maxComputeWorkGroupInvocations, 128);
    EXPECT_GE(caps.maxComputeWorkGroupCount[0], 65535);
    EXPECT_GE(caps.maxComputeSharedMemorySize, 16384);
    EXPECT_GE(caps.storageBufferOffsetAlignment, 1);
  }
}

TEST_F(GLBackend, TimesTheGPU){
  if (!device_->getCaps().timers)
    GTEST_SKIP() << "no GPU timers";
  auto rt = target(256, 256);
  auto shader = ShaderLibrary::createBuiltin(*device_, BuiltinShader::Color);
  ASSERT_NE(shader, nullptr);
  auto pipe = pipeline(shader.get());
  auto full = vertices(quad(-1, -1, 1, 1));
  auto green = drawUniforms(0, 1, 0, 1);
  auto timer = device_->createTimer();
  ASSERT_NE(timer, nullptr);
  double ms = -1;
  EXPECT_FALSE(device_->getTimerResult(timer.get(), ms));
  //more measurements than the timer keeps in flight: the extra ones are
  //skipped or the earlier ones read, and the newest finished one counts
  for (int frame = 0; frame < 6; frame++){
    begin(rt.get(), 0, 0, 0);
    device_->beginTimer(timer.get());
    device_->setPipeline(pipe.get());
    device_->setVertexBuffer(0, full.get());
    device_->setUniformBuffer(SLOT_DRAW, green.get());
    device_->draw(4, 200);
    device_->endTimer(timer.get());
    end();
  }
  ASSERT_TRUE(device_->getTimerResult(timer.get(), ms, true));
  std::printf("200 full quads of 256 x 256: %.3f ms\n", ms);
  EXPECT_GT(ms, 0);
  EXPECT_LT(ms, 1000);
  //a timer that doesn't run can't end, and two can't run at once
  auto other = device_->createTimer();
  device_->endTimer(timer.get());
  device_->beginTimer(timer.get());
  device_->beginTimer(other.get());
  device_->endTimer(other.get());
  device_->endTimer(timer.get());
  double otherMs = -1;
  EXPECT_FALSE(device_->getTimerResult(other.get(), otherMs, true));
  EXPECT_TRUE(device_->getTimerResult(timer.get(), ms, true));
}

namespace{

//! the tests of compute shaders and storage buffers, skipped without them
class GLCompute : public GLBackend{
protected:
  void SetUp() override{
    GLBackend::SetUp();
    if (IsSkipped() || HasFatalFailure())
      return;
    if (!device_->getCaps().compute)
      GTEST_SKIP() << "no compute shaders (OpenGL " << device_->getCaps().apiVersion << ")";
  }

  void TearDown() override{
    computePipeline_.reset();
    computeShader_.reset();
    GLBackend::TearDown();
  }

  //! the compute pipeline of a source; kept until the next call
  ComputePipeline* compute(const std::string& source){
    ShaderDesc desc;
    desc.name = "compute";
    desc.computeSource = source;
    desc.uniformBlocks = {{"CGE_Draw", SLOT_DRAW}};
    computePipeline_.reset();
    computeShader_ = device_->createShader(desc);
    if (!computeShader_)
      return nullptr;
    ComputePipelineDesc pipeDesc;
    pipeDesc.shader = computeShader_.get();
    pipeDesc.name = "compute";
    computePipeline_ = device_->createComputePipeline(pipeDesc);
    return computePipeline_.get();
  }

  std::unique_ptr<Buffer> storage(size_t size, const void* data = nullptr, BufferType type = BufferType::Storage){
    BufferDesc desc;
    desc.type = type;
    desc.usage = Usage::Dynamic;
    desc.size = size;
    desc.storage = true;
    return device_->createBuffer(desc, data);
  }

  //! a pipeline of quads (4 corners, slot 0) with an instance's vec4 in
  //! slot 1: x offset and colour
  std::unique_ptr<Pipeline> instancePipeline(){
    ShaderDesc shaderDesc;
    shaderDesc.name = "compute instances";
    shaderDesc.vertexSource =
      "layout(location = 0) in vec2 a_position;\n"
      "layout(location = 4) in vec4 a_instance;\n"
      "out vec4 v_color;\n"
      "void main(){\n"
      "  v_color = vec4(a_instance.yzw, 1.0);\n"
      "  gl_Position = vec4(a_position+vec2(a_instance.x, 0.0), 0.0, 1.0);\n"
      "}\n";
    shaderDesc.fragmentSource =
      "in vec4 v_color;\n"
      "out vec4 o_color;\n"
      "void main(){\n"
      "  o_color = v_color;\n"
      "}\n";
    instanceShader_ = device_->createShader(shaderDesc);
    if (!instanceShader_)
      return nullptr;
    PipelineDesc desc;
    desc.shader = instanceShader_.get();
    desc.primitive = PrimitiveType::TriangleStrip;
    desc.vertexLayout.attributes = {
      {0, VertexFormat::Float2, 0, 0},
      {4, VertexFormat::Float4, 1, 0},
    };
    desc.vertexLayout.buffers = {{8, false}, {16, true}};
    return device_->createPipeline(desc);
  }

  //! the left half of the clip space as a triangle strip
  std::unique_ptr<Buffer> leftHalf(){
    const float corners[] = {-1, -1, 0, -1, -1, 1, 0, 1};
    return device_->createBuffer({BufferType::Vertex, Usage::Immutable, sizeof(corners)}, corners);
  }

  std::unique_ptr<Shader> computeShader_;
  std::unique_ptr<ComputePipeline> computePipeline_;
  std::unique_ptr<Shader> instanceShader_;
};

//! writes values[i] = i*i + cge_color.x for every invocation
const char* FILL_SOURCE = R"(
layout(local_size_x = 64) in;
layout(std140) uniform CGE_Draw{
  mat4 cge_model;
  vec4 cge_color;
  mat4 cge_normalMatrix;
};
layout(std430, binding = 1) buffer Values{
  uint values[];
};
void main(){
  uint i = gl_GlobalInvocationID.x;
  values[i] = i*i+uint(cge_color.x);
}
)";

}

TEST_F(GLCompute, FillsAStorageBuffer){
  ComputePipeline* fill = compute(FILL_SOURCE);
  ASSERT_NE(fill, nullptr);
  auto values = storage(256*4);
  ASSERT_NE(values, nullptr);
  auto uniforms = drawUniforms(7, 0, 0, 0);
  device_->setComputePipeline(fill);
  device_->setUniformBuffer(SLOT_DRAW, uniforms.get());
  device_->setStorageBuffer(1, values.get());
  device_->dispatch(4);
  std::vector<uint32_t> result(256);
  ASSERT_TRUE(device_->readBuffer(values.get(), 0, 256*4, result.data()));
  for (uint32_t i = 0; i < 256; i++)
    ASSERT_EQ(result[i], i*i+7) << "at " << i;
  //a part of it, at an offset
  uint32_t part[2] = {};
  ASSERT_TRUE(device_->readBuffer(values.get(), 100*4, 8, part));
  EXPECT_EQ(part[0], 100u*100u+7);
  EXPECT_EQ(part[1], 101u*101u+7);
}

TEST_F(GLCompute, SortsInSharedMemory){
  //a bitonic sort of 256 keys in one work group: shared memory and barrier()
  ComputePipeline* sort = compute(R"(
layout(local_size_x = 128) in;
layout(std430, binding = 0) buffer Keys{
  uint keys[];
};
shared uint s[256];
void main(){
  uint t = gl_LocalInvocationID.x;
  s[t] = keys[t];
  s[t+128u] = keys[t+128u];
  memoryBarrierShared();
  barrier();
  for (uint k = 2u; k <= 256u; k <<= 1){
    for (uint j = k >> 1; j > 0u; j >>= 1){
      uint i = 2u*j*(t/j)+t%j;
      uint a = s[i];
      uint b = s[i+j];
      if ((a > b) == ((i & k) == 0u)){
        s[i] = b;
        s[i+j] = a;
      }
      memoryBarrierShared();
      barrier();
    }
  }
  keys[t] = s[t];
  keys[t+128u] = s[t+128u];
}
)");
  ASSERT_NE(sort, nullptr);
  std::vector<uint32_t> keys(256);
  uint32_t seed = 12345;
  for (uint32_t& key : keys){
    seed = seed*1103515245+12345;
    key = seed >> 8;
  }
  auto buffer = storage(keys.size()*4, keys.data());
  device_->setComputePipeline(sort);
  device_->setStorageBuffer(0, buffer.get());
  device_->dispatch(1);
  std::vector<uint32_t> sorted(keys.size());
  ASSERT_TRUE(device_->readBuffer(buffer.get(), 0, sorted.size()*4, sorted.data()));
  std::sort(keys.begin(), keys.end());
  EXPECT_EQ(sorted, keys);
}

TEST_F(GLCompute, DrawsInstancesItWrote){
  //a vertex buffer that is also a storage buffer: the compute shader writes
  //the instances, the draw reads them as attributes (which works without
  //storage blocks in vertex shaders)
  ComputePipeline* write = compute(R"(
layout(local_size_x = 2) in;
layout(std430, binding = 0) buffer Instances{
  vec4 instances[];
};
void main(){
  uint i = gl_GlobalInvocationID.x;
  instances[i] = i == 0u ? vec4(0.0, 1.0, 0.0, 0.0) : vec4(1.0, 0.0, 1.0, 1.0);
}
)");
  ASSERT_NE(write, nullptr);
  auto pipe = instancePipeline();
  ASSERT_NE(pipe, nullptr);
  auto corners = leftHalf();
  auto instances = storage(2*16, nullptr, BufferType::Vertex);
  ASSERT_NE(instances, nullptr);
  auto rt = target(4, 2);
  ASSERT_TRUE(device_->beginFrame());
  device_->setComputePipeline(write);
  device_->setStorageBuffer(0, instances.get());
  device_->dispatch(1);
  device_->barrier(BARRIER_VERTEX);
  PassDesc pass;
  pass.target = rt.get();
  ASSERT_TRUE(device_->beginPass(pass));
  device_->setPipeline(pipe.get());
  device_->setVertexBuffer(0, corners.get());
  device_->setVertexBuffer(1, instances.get());
  device_->draw(4, 2);
  end();
  std::vector<Pixel> pixels = read(rt.get());
  EXPECT_TRUE(isNear(pixels[0], 255, 0, 0));
  EXPECT_TRUE(isNear(pixels[3], 0, 255, 255));
}

TEST_F(GLCompute, DrawsAndDispatchesIndirectly){
  //a compute shader writes the arguments: a draw of 4 vertices and 2
  //instances, and a dispatch of 4 work groups
  ComputePipeline* args = compute(R"(
layout(local_size_x = 1) in;
layout(std430, binding = 0) buffer Args{
  uint args[];
};
void main(){
  args[0] = 4u;
  args[1] = 2u;
  args[2] = 0u;
  args[3] = 0u;
  args[4] = 4u;
  args[5] = 1u;
  args[6] = 1u;
}
)");
  ASSERT_NE(args, nullptr);
  auto argsBuffer = storage(sizeof(DrawIndirectArgs)+sizeof(DispatchIndirectArgs));
  device_->setComputePipeline(args);
  device_->setStorageBuffer(0, argsBuffer.get());
  device_->dispatch(1);
  device_->barrier(BARRIER_INDIRECT);

  ComputePipeline* fill = compute(FILL_SOURCE);
  ASSERT_NE(fill, nullptr);
  auto values = storage(256*4);
  auto uniforms = drawUniforms(1, 0, 0, 0);
  device_->setComputePipeline(fill);
  device_->setUniformBuffer(SLOT_DRAW, uniforms.get());
  device_->setStorageBuffer(1, values.get());
  device_->dispatchIndirect(argsBuffer.get(), sizeof(DrawIndirectArgs));
  std::vector<uint32_t> result(256);
  ASSERT_TRUE(device_->readBuffer(values.get(), 0, 256*4, result.data()));
  EXPECT_EQ(result[0], 1u);
  EXPECT_EQ(result[255], 255u*255u+1);

  auto pipe = instancePipeline();
  ASSERT_NE(pipe, nullptr);
  auto corners = leftHalf();
  const float instanceData[] = {0, 1, 1, 0, 1, 0, 0, 1};
  auto instances = device_->createBuffer({BufferType::Vertex, Usage::Immutable, sizeof(instanceData)}, instanceData);
  auto rt = target(4, 2);
  begin(rt.get(), 0, 0, 0);
  device_->setPipeline(pipe.get());
  device_->setVertexBuffer(0, corners.get());
  device_->setVertexBuffer(1, instances.get());
  device_->drawIndirect(argsBuffer.get());
  end();
  std::vector<Pixel> pixels = read(rt.get());
  EXPECT_TRUE(isNear(pixels[0], 255, 255, 0));
  EXPECT_TRUE(isNear(pixels[3], 0, 0, 255));
}

TEST_F(GLCompute, VertexShadersReadStorageBuffers){
  if (device_->getCaps().maxVertexStorageBuffers < 1)
    GTEST_SKIP() << "no storage blocks in vertex shaders";
  ShaderDesc shaderDesc;
  shaderDesc.name = "storage vertices";
  shaderDesc.level = ShaderLevel::Compute;
  shaderDesc.vertexSource =
    "layout(location = 0) in vec2 a_position;\n"
    "layout(std430, binding = 2) readonly buffer Colors{\n"
    "  vec4 colors[];\n"
    "};\n"
    "out vec4 v_color;\n"
    "void main(){\n"
    "  v_color = colors[gl_InstanceID];\n"
    "  gl_Position = vec4(a_position+vec2(float(gl_InstanceID), 0.0), 0.0, 1.0);\n"
    "}\n";
  shaderDesc.fragmentSource =
    "in vec4 v_color;\n"
    "out vec4 o_color;\n"
    "void main(){\n"
    "  o_color = v_color;\n"
    "}\n";
  auto shader = device_->createShader(shaderDesc);
  ASSERT_NE(shader, nullptr);
  PipelineDesc desc;
  desc.shader = shader.get();
  desc.primitive = PrimitiveType::TriangleStrip;
  desc.vertexLayout.attributes = {{0, VertexFormat::Float2, 0, 0}};
  desc.vertexLayout.buffers = {{8, false}};
  auto pipe = device_->createPipeline(desc);
  ASSERT_NE(pipe, nullptr);
  const float colors[] = {0, 0, 1, 1, 1, 1, 1, 1};
  auto colorBuffer = storage(sizeof(colors), colors);
  auto corners = leftHalf();
  auto rt = target(4, 2);
  begin(rt.get(), 0, 0, 0);
  device_->setPipeline(pipe.get());
  device_->setVertexBuffer(0, corners.get());
  device_->setStorageBuffer(2, colorBuffer.get());
  device_->draw(4, 2);
  end();
  std::vector<Pixel> pixels = read(rt.get());
  EXPECT_TRUE(isNear(pixels[0], 0, 0, 255));
  EXPECT_TRUE(isNear(pixels[3], 255, 255, 255));
}

TEST_F(GLCompute, RefusesMixingComputeAndDrawing){
  ErrorCollector collector;
  CGE::TraceManager::instance()->setTraceOutputter(&collector);
  ComputePipeline* fill = compute(FILL_SOURCE);
  ASSERT_NE(fill, nullptr);
  //a compute shader can't draw
  PipelineDesc desc;
  desc.shader = computeShader_.get();
  EXPECT_EQ(device_->createPipeline(desc), nullptr);
  //no dispatches in passes
  auto values = storage(256*4);
  auto rt = target(4, 2);
  begin(rt.get(), 0, 0, 0);
  device_->setComputePipeline(fill);
  device_->dispatch(4);
  end();
  EXPECT_EQ(device_->getLastFrameStats().dispatches, 0);
  CGE::TraceManager::instance()->removeTraceOutputter(&collector);
  EXPECT_FALSE(collector.errors.empty());
}


#endif
