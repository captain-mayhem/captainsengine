#include <gtest/gtest.h>

#include <climits>
#include <cmath>
#include <functional>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <vector>

#include <image/image.h>
#include <io/Tracing.h>
#include <io/TraceManager.h>
#include <image/loader.h>
#include <math/matrixstack.h>
#include <mesh/mesh.h>
#include <mesh/model.h>
#include <mesh/modelfile.h>
#include <platform/assets.h>
#include <renderer/camera.h>
#include <renderer/drawcontext.h>
#include <renderer/environment.h>
#include <renderer/screentext.h>
#include <renderer/spritebatch.h>
#include <renderer/forms.h>
#include <renderer/light.h>
#include <renderer/lightmap.h>
#include <renderer/lightprobes.h>
#include <renderer/material.h>
#include <renderer/renderdevice.h>
#include <renderer/scene.h>
#include <renderer/uniformstream.h>
#include <renderpass/Forward.h>
#include <renderpass/LightPrepass.h>
#include <renderpass/ShadowMaps.h>

#include "testenv.h"
#include "testwindow.h"

using namespace CGE;
using namespace CGE::Gfx;

// The engine's drawing code on a render device: the matrix stack, the
// uniform stream, the draw context, Forms, ScreenText, Mesh, Scene and the render
// techniques. The GL tests draw into render targets on a hidden window and
// read the pixels back.

TEST(MatrixStack, MultipliesFromTheRight){
  MatrixStack stack;
  EXPECT_EQ(stack.depth(), 1);
  stack.translate(10, 0, 0);
  stack.scale(2, 2, 1);
  Vec3f p = stack.top()*Vec3f(1, 1, 0);
  EXPECT_FLOAT_EQ(p.x, 12);
  EXPECT_FLOAT_EQ(p.y, 2);
  EXPECT_FLOAT_EQ(p.z, 0);
}

TEST(MatrixStack, RotatesInDegrees){
  MatrixStack stack;
  stack.rotate(90, 0, 0, 1);
  Vec3f p = stack.top()*Vec3f(1, 0, 0);
  EXPECT_NEAR(p.x, 0, 1e-6);
  EXPECT_NEAR(p.y, 1, 1e-6);
}

TEST(MatrixStack, PopRestoresThePushedMatrix){
  MatrixStack stack;
  stack.translate(1, 2, 3);
  stack.push();
  EXPECT_EQ(stack.depth(), 2);
  stack.loadIdentity();
  stack.multiply(Matrix(Matrix::Scale, Vec3f(5, 5, 5)));
  stack.pop();
  EXPECT_EQ(stack.depth(), 1);
  Vec3f p = stack.top()*Vec3f(0, 0, 0);
  EXPECT_FLOAT_EQ(p.x, 1);
  EXPECT_FLOAT_EQ(p.y, 2);
  EXPECT_FLOAT_EQ(p.z, 3);
  //a pop without a push keeps the last matrix
  stack.pop();
  EXPECT_EQ(stack.depth(), 1);
  EXPECT_FLOAT_EQ(stack.top().getTranslation().z, 3);
}

namespace{

//! a headless Null device in a frame
class NullDeviceTest : public ::testing::Test{
protected:
  void SetUp() override{
    device_ = RenderDevice::create("Null");
    ASSERT_TRUE(device_->init(NativeWindow(), DeviceDesc()));
  }
  std::unique_ptr<RenderDevice> device_;
};

}

TEST_F(NullDeviceTest, UniformStreamGivesEveryPushItsOwnRange){
  //the Null device has an offset alignment of 256 bytes, like many GPUs
  const size_t align = device_->getCaps().uniformBufferOffsetAlignment;
  ASSERT_EQ(align, 256u);
  UniformStream stream(*device_, 4*align);
  ASSERT_TRUE(device_->beginFrame());
  float a[16] = {1};
  float b[16] = {2};
  UniformRange first = stream.push(a, sizeof(a));
  UniformRange second = stream.push(b, sizeof(b));
  ASSERT_NE(first.buffer, nullptr);
  ASSERT_NE(second.buffer, nullptr);
  EXPECT_EQ(first.buffer, second.buffer);
  EXPECT_EQ(first.offset, 0u);
  EXPECT_EQ(second.offset, align);
  EXPECT_EQ(second.size, sizeof(b));
  device_->endFrame();
}

TEST_F(NullDeviceTest, UniformStreamGrowsByBlocksAndStartsOverEachFrame){
  const size_t align = device_->getCaps().uniformBufferOffsetAlignment;
  UniformStream stream(*device_, 2*align);
  float data[32] = {};
  ASSERT_TRUE(device_->beginFrame());
  //two aligned pushes fill a block, the third needs another one
  stream.push(data, sizeof(data));
  uint64_t generation = stream.getGeneration();
  stream.push(data, sizeof(data));
  UniformRange third = stream.push(data, sizeof(data));
  EXPECT_EQ(stream.getBlockCount(), 2);
  EXPECT_EQ(third.offset, 0u);
  EXPECT_EQ(stream.getGeneration(), generation);
  device_->endFrame();

  ASSERT_TRUE(device_->beginFrame());
  UniformRange next = stream.push(data, sizeof(data));
  EXPECT_NE(stream.getGeneration(), generation);
  EXPECT_EQ(next.offset, 0u);
  EXPECT_EQ(stream.getBlockCount(), 2);
  //more than a block doesn't fit
  std::vector<uint8_t> big(2*align+1);
  EXPECT_EQ(stream.push(big.data(), big.size()).buffer, nullptr);
  device_->endFrame();
}

TEST_F(NullDeviceTest, DrawContextNeedsAPass){
  DrawContext ctx(*device_);
  Forms forms(*device_);
  ASSERT_TRUE(device_->beginFrame());
  EXPECT_FALSE(ctx.prepare(BuiltinShader::Color, Forms::getVertexLayout(), PrimitiveType::TriangleStrip));
  ASSERT_TRUE(device_->beginPass(PassDesc()));
  EXPECT_TRUE(ctx.prepare(BuiltinShader::Color, Forms::getVertexLayout(), PrimitiveType::TriangleStrip));
  //the pipeline is made once per state
  Pipeline* pipeline = ctx.getPipeline(ctx.getShader(BuiltinShader::Color), Forms::getVertexLayout(), PrimitiveType::TriangleStrip);
  EXPECT_EQ(ctx.getPipeline(ctx.getShader(BuiltinShader::Color), Forms::getVertexLayout(), PrimitiveType::TriangleStrip), pipeline);
  ctx.setBlend(BlendMode::Alpha);
  EXPECT_NE(ctx.getPipeline(ctx.getShader(BuiltinShader::Color), Forms::getVertexLayout(), PrimitiveType::TriangleStrip), pipeline);
  forms.drawQuad(ctx, Vec2f(0, 0), Vec2f(1, 1));
  device_->endPass();
  device_->endFrame();
}

TEST_F(NullDeviceTest, CountsTheFramesDrawCalls){
  DrawContext ctx(*device_);
  ASSERT_TRUE(device_->beginFrame());
  ASSERT_TRUE(device_->beginPass(PassDesc()));
  ASSERT_TRUE(ctx.prepare(BuiltinShader::Color, Forms::getVertexLayout(), PrimitiveType::TriangleStrip));
  device_->draw(4);
  device_->draw(6, 3);
  //nothing to draw isn't a draw call
  device_->draw(0);
  device_->endPass();
  ASSERT_TRUE(device_->beginPass(PassDesc()));
  ASSERT_TRUE(ctx.prepare(BuiltinShader::Color, Forms::getVertexLayout(), PrimitiveType::TriangleStrip));
  device_->draw(3);
  RenderDevice::FrameStats stats = device_->getFrameStats();
  EXPECT_EQ(stats.draws, 3);
  EXPECT_EQ(stats.instances, 5);
  EXPECT_EQ(stats.vertices, 13);
  EXPECT_EQ(stats.passes, 2);
  //the last frame is the one before until this one ends
  EXPECT_EQ(device_->getLastFrameStats().draws, 0);
  device_->endPass();
  device_->endFrame();
  EXPECT_EQ(device_->getLastFrameStats().draws, 3);
  EXPECT_EQ(device_->getLastFrameStats().passes, 2);

  //a new frame starts at 0 and keeps the last one
  ASSERT_TRUE(device_->beginFrame());
  EXPECT_EQ(device_->getFrameStats().draws, 0);
  EXPECT_EQ(device_->getFrameStats().passes, 0);
  EXPECT_EQ(device_->getLastFrameStats().vertices, 13);
  device_->endFrame();
  EXPECT_EQ(device_->getLastFrameStats().draws, 0);
}

#if defined(CGE_TEST_WINDOW)

namespace{

using TestEnv::TestWindow;

struct Pixel{
  uint8_t r, g, b, a;
};

::testing::AssertionResult isNear(const Pixel& p, int r, int g, int b, int tolerance = 2){
  if (abs(p.r-r) <= tolerance && abs(p.g-g) <= tolerance && abs(p.b-b) <= tolerance)
    return ::testing::AssertionSuccess();
  return ::testing::AssertionFailure() << "pixel (" << (int)p.r << ", " << (int)p.g << ", " << (int)p.b
    << ") instead of (" << r << ", " << g << ", " << b << ")";
}

//! the picture in tests/data/image.png, rows top to bottom
const int picture[2][3][3] = {
  {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}},
  {{255, 255, 255}, {0, 0, 0}, {128, 64, 32}},
};

//! collects the errors and warnings that are traced
class ProblemCollector : public CGE::TraceOutputter{
public:
  bool init() override {return true;}
  void trace(unsigned channel, int level, const char* function, const char* message) override{
    if (level <= TRACE_WARNING)
      problems.push_back(message);
  }
  std::vector<std::string> problems;
};

//! writes a text file
void writeFile(const std::filesystem::path& path, const char* text){
  std::ofstream out(path, std::ios::binary);
  out << text;
}

class Drawing : public ::testing::Test{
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
    ctx_ = std::make_unique<DrawContext>(*device_);
    forms_ = std::make_unique<Forms>(*device_);
    SamplerDesc nearest;
    nearest.minFilter = nearest.magFilter = Filter::Nearest;
    nearest.addressU = nearest.addressV = AddressMode::ClampToEdge;
    nearest_ = device_->createSampler(nearest);
    //the drawing must not cause errors or warnings, also none from the driver (KHR_debug)
    CGE::TraceManager::instance()->setTraceOutputter(&collector_);
    //the manager replays what was traced before
    collector_.problems.clear();
    collecting_ = true;
  }

  void TearDown() override{
    //everything on the device goes before it
    nearest_.reset();
    forms_.reset();
    ctx_.reset();
    if (collecting_){
      CGE::TraceManager::instance()->removeTraceOutputter(&collector_);
      for (const std::string& problem : collector_.problems)
        ADD_FAILURE() << "traced: " << problem;
    }
  }

  std::unique_ptr<Gfx::RenderTarget> target(int width, int height, Format depth = Format::Undefined){
    RenderTargetDesc desc;
    desc.width = width;
    desc.height = height;
    desc.depthFormat = depth;
    return device_->createRenderTarget(desc);
  }

  //! a frame and a black pass into target, with a projection in pixels (y up)
  void begin(Gfx::RenderTarget* target){
    ASSERT_TRUE(device_->beginFrame());
    PassDesc pass;
    pass.target = target;
    pass.clearColor = {0, 0, 0, 1};
    ASSERT_TRUE(device_->beginPass(pass));
    const RenderTargetDesc& desc = target->getDesc();
    ctx_->setProjection(device_->ortho(0, (float)desc.width, 0, (float)desc.height, -10, 10));
    ctx_->setView(Matrix(Matrix::Identity));
  }

  void end(){
    device_->endPass();
    device_->endFrame();
  }

  //! the pixels, rows from the bottom up
  std::vector<Pixel> read(Gfx::RenderTarget* target){
    const RenderTargetDesc& desc = target->getDesc();
    std::vector<Pixel> pixels(desc.width*desc.height);
    EXPECT_TRUE(device_->readPixels(target, 0, {0, 0, desc.width, desc.height}, pixels.data()));
    return pixels;
  }

  //! image.png as a texture
  std::unique_ptr<Gfx::Texture> pictureTexture(){
    std::unique_ptr<Image> image(ImageLoader::load(TestEnv::dataFile("image.png").c_str()));
    if (!image)
      return nullptr;
    image->convertFormat(4);
    TextureDesc desc;
    desc.width = 3;
    desc.height = 2;
    return device_->createTexture(desc, image->getData());
  }

  //! writes an OBJ of a quad from (x0, y0) to (x1, y1) at depth z
  /*! material: the lines of its MTL material; by default white with
      image.png; nullptr for a quad without a material */
  std::string writeQuadObj(const std::string& name, float x0, float y0, float x1, float y1, float z,
    const char* material = "Kd 1 1 1\nmap_Kd image.png\n"){
    std::filesystem::path dir = std::filesystem::temp_directory_path()/"cge_test_drawing";
    std::filesystem::create_directories(dir);
    std::filesystem::copy_file(TestEnv::dataFile("image.png"), dir/"image.png", std::filesystem::copy_options::overwrite_existing);
    char text[1024];
    std::string mtllib, usemtl;
    if (material){
      snprintf(text, sizeof(text), "newmtl pic\n%s", material);
      writeFile(dir/(name+".mtl"), text);
      mtllib = "mtllib "+name+".mtl\n";
      usemtl = "usemtl pic\n";
    }
    snprintf(text, sizeof(text),
      "%s"
      "v %g %g %g\nv %g %g %g\nv %g %g %g\nv %g %g %g\n"
      "vt 0 0\nvt 1 0\nvt 1 1\nvt 0 1\n"
      "vn 0 0 1\n"
      "%s"
      "f 1/1/1 2/2/1 3/3/1 4/4/1\n",
      mtllib.c_str(), x0, y0, z, x1, y0, z, x1, y1, z, x0, y1, z, usemtl.c_str());
    writeFile(dir/(name+".obj"), text);
    return (dir/(name+".obj")).string();
  }

  //! a scene with the quads, a point light and a camera looking at them
  void fillScene(Scene& scene, Camera& cam, const std::vector<std::string>& objs){
    for (const std::string& obj : objs){
      Mesh* mesh = new Mesh();
      ASSERT_TRUE(mesh->loadFromFile(obj));
      ASSERT_TRUE(mesh->buildBuffers(*device_));
      scene.addMesh(mesh);
      scene.addModel(new Model(mesh));
    }
    Light* light = new Light(Light::Point, Vec3f(1.5f, 1, 2));
    light->setColor(Color(1, 0.8f, 0.6f, 1));
    scene.addLight(light);
    cam.project(60, 1.5f, 0.1f, 100);
    cam.lookAt(Vec3f(1.5f, 1, 2.5f), Vec3f(1.5f, 1, 0), Vec3f(0, 1, 0));
    scene.setActiveCam(&cam);
  }

  //declared first, so the device goes before the window
  TestWindow window_;
  std::unique_ptr<RenderDevice> device_;
  std::unique_ptr<DrawContext> ctx_;
  std::unique_ptr<Forms> forms_;
  std::unique_ptr<Sampler> nearest_;
  ProblemCollector collector_;
  bool collecting_ = false;
};

}

TEST_F(Drawing, QuadsTakeTheContextsColorAndModelMatrix){
  auto rt = target(8, 8);
  begin(rt.get());
  ctx_->setColor(1, 0, 0);
  forms_->drawQuad(*ctx_, Vec2f(2, 2), Vec2f(4, 4));
  //the unit quad in the model matrix
  ctx_->setColor(0, 0, 1);
  ctx_->model().push();
  ctx_->model().translate(7, 7, 0);
  ctx_->model().scale(2, 2, 1);
  forms_->drawQuad(*ctx_);
  ctx_->model().pop();
  end();
  std::vector<Pixel> pixels = read(rt.get());
  EXPECT_TRUE(isNear(pixels[2*8+2], 255, 0, 0));
  EXPECT_TRUE(isNear(pixels[5*8+5], 255, 0, 0));
  EXPECT_TRUE(isNear(pixels[1*8+1], 0, 0, 0));
  EXPECT_TRUE(isNear(pixels[6*8+3], 0, 0, 0));
  EXPECT_TRUE(isNear(pixels[7*8+7], 0, 0, 255));
  EXPECT_TRUE(isNear(pixels[6*8+6], 0, 0, 255));
  EXPECT_EQ(ctx_->model().depth(), 1);
}

TEST_F(Drawing, EveryDrawKeepsItsUniforms){
  //eight draws in one pass with eight colours: the stream must not reuse their ranges
  auto rt = target(8, 1);
  begin(rt.get());
  for (int i = 0; i < 8; ++i){
    ctx_->setColor(i/7.0f, 1-i/7.0f, (i%2)*1.0f);
    forms_->drawQuad(*ctx_, Vec2f((float)i, 0), Vec2f(1, 1));
  }
  end();
  std::vector<Pixel> pixels = read(rt.get());
  for (int i = 0; i < 8; ++i)
    EXPECT_TRUE(isNear(pixels[i], (int)(i/7.0f*255+0.5f), (int)((1-i/7.0f)*255+0.5f), (i%2)*255)) << "draw " << i;
}

TEST_F(Drawing, TexturedQuadsAreUpright){
  auto rt = target(3, 2);
  auto tex = pictureTexture();
  ASSERT_NE(tex, nullptr);
  begin(rt.get());
  ctx_->setTexture(tex.get(), nearest_.get());
  forms_->drawQuad(*ctx_, Vec2f(0, 0), Vec2f(3, 2));
  ctx_->setTexture(nullptr);
  end();
  std::vector<Pixel> pixels = read(rt.get());
  for (int y = 0; y < 2; ++y){
    for (int x = 0; x < 3; ++x){
      const int* expected = picture[1-y][x];
      EXPECT_TRUE(isNear(pixels[y*3+x], expected[0], expected[1], expected[2])) << x << ", " << y;
    }
  }
}

TEST_F(Drawing, LinesHaveTheLineWidth){
  auto rt = target(8, 8);
  begin(rt.get());
  ctx_->setColor(0, 1, 0);
  forms_->setLineWidth(2);
  forms_->drawLine(*ctx_, Vec2f(0, 4), Vec2f(8, 4));
  forms_->drawLine(*ctx_, Vec2f(1, 0), Vec2f(1, 2));
  end();
  std::vector<Pixel> pixels = read(rt.get());
  for (int x = 0; x < 8; ++x){
    EXPECT_TRUE(isNear(pixels[3*8+x], 0, 255, 0));
    EXPECT_TRUE(isNear(pixels[4*8+x], 0, 255, 0));
    EXPECT_TRUE(isNear(pixels[6*8+x], 0, 0, 0));
  }
  EXPECT_TRUE(isNear(pixels[0*8+0], 0, 255, 0));
  EXPECT_TRUE(isNear(pixels[1*8+1], 0, 255, 0));
  EXPECT_TRUE(isNear(pixels[1*8+2], 0, 0, 0));
}

TEST_F(Drawing, BlendModesCombineWithWhatIsDrawn){
  auto rt = target(4, 1);
  begin(rt.get());
  ctx_->setColor(0.5f, 0.5f, 0.5f);
  forms_->drawQuad(*ctx_, Vec2f(0, 0), Vec2f(4, 1));
  //premultiplied: src + dst*(1-alpha)
  ctx_->setBlend(BlendMode::PremultipliedAlpha);
  ctx_->setColor(0.5f, 0, 0, 0.5f);
  forms_->drawQuad(*ctx_, Vec2f(0, 0), Vec2f(1, 1));
  //multiply: src*dst
  ctx_->setBlend(BlendMode::Multiply);
  ctx_->setColor(1, 0.5f, 0);
  forms_->drawQuad(*ctx_, Vec2f(1, 0), Vec2f(1, 1));
  //additive: src*alpha + dst
  ctx_->setBlend(BlendMode::Additive);
  ctx_->setColor(0, 0, 1, 0.5f);
  forms_->drawQuad(*ctx_, Vec2f(2, 0), Vec2f(1, 1));
  ctx_->setBlend(BlendMode::Opaque);
  end();
  std::vector<Pixel> pixels = read(rt.get());
  EXPECT_TRUE(isNear(pixels[0], 191, 64, 64));
  EXPECT_TRUE(isNear(pixels[1], 128, 64, 0));
  EXPECT_TRUE(isNear(pixels[2], 128, 128, 255));
  EXPECT_TRUE(isNear(pixels[3], 128, 128, 128));
}

TEST_F(Drawing, DepthOnlyDrawsMaskLaterOnes){
  //a mask in the depth buffer only, then a draw that passes where depth is equal
  auto rt = target(4, 1, Format::Depth24);
  ASSERT_TRUE(device_->beginFrame());
  PassDesc pass;
  pass.target = rt.get();
  pass.clearColor = {0, 0, 0, 1};
  pass.clearDepth = 0;
  ASSERT_TRUE(device_->beginPass(pass));
  ctx_->setProjection(device_->ortho(0, 4, 0, 1, -1, 1));
  ctx_->setView(Matrix(Matrix::Identity));
  ctx_->setColorWrite(false);
  ctx_->setDepth(true, true, CompareFunc::GreaterEqual);
  ctx_->setColor(1, 1, 1);
  forms_->drawQuad(*ctx_, Vec2f(1, 0), Vec2f(2, 1));
  ctx_->setColorWrite(true);
  ctx_->setDepth(true, false, CompareFunc::Equal);
  ctx_->setColor(0, 1, 0);
  forms_->drawQuad(*ctx_, Vec2f(0, 0), Vec2f(4, 1));
  ctx_->setDepth(false, false);
  end();
  std::vector<Pixel> pixels = read(rt.get());
  EXPECT_TRUE(isNear(pixels[0], 0, 0, 0));
  EXPECT_TRUE(isNear(pixels[1], 0, 255, 0));
  EXPECT_TRUE(isNear(pixels[2], 0, 255, 0));
  EXPECT_TRUE(isNear(pixels[3], 0, 0, 0));
}

TEST_F(Drawing, ShapesAreLitByTheLights){
  auto rt = target(8, 8, Format::Depth24);
  auto box = Forms::createBox(*device_, 4, 4, 4);
  ASSERT_NE(box, nullptr);
  Light light(Light::Directional, Vec3f(0, 0, 1));
  light.setColor(Color(0.5f, 0.25f, 1, 1));
  begin(rt.get());
  ctx_->setDepth(true, true);
  //unlit: the material's diffuse colour times the context's colour
  ctx_->setColor(0, 1, 0);
  ctx_->model().push();
  ctx_->model().translate(2, 2, 0);
  Forms::drawShape(*ctx_, *box);
  ctx_->model().pop();
  //lit from the front: the light's colour
  ctx_->setColor(1, 1, 1);
  ctx_->setLights({&light});
  ctx_->model().push();
  ctx_->model().translate(6, 6, 0);
  Forms::drawShape(*ctx_, *box);
  ctx_->model().pop();
  ctx_->clearLights();
  ctx_->setDepth(false, false);
  end();
  std::vector<Pixel> pixels = read(rt.get());
  EXPECT_TRUE(isNear(pixels[1*8+1], 0, 255, 0));
  EXPECT_TRUE(isNear(pixels[6*8+6], 128, 64, 255));
}

TEST_F(Drawing, PointLightsHaveNoCone){
  //a point light with a spot light's cutoff (as Level::addLight gives every light), turned away: it lights all around
  auto rt = target(8, 8, Format::Depth24);
  auto box = Forms::createBox(*device_, 4, 4, 4);
  ASSERT_NE(box, nullptr);
  Light light(Light::Point, Vec3f(4, 4, 10));
  light.setColor(Color(0.5f, 0.25f, 1, 1));
  light.setAttenuation(0);
  light.setCutoff(30);
  light.setDirection(Vec3f(0, 0, 1));
  begin(rt.get());
  ctx_->setDepth(true, true);
  ctx_->setColor(1, 1, 1);
  ctx_->setLights({&light});
  ctx_->model().push();
  ctx_->model().translate(4, 4, 0);
  Forms::drawShape(*ctx_, *box);
  ctx_->model().pop();
  ctx_->clearLights();
  ctx_->setDepth(false, false);
  end();
  std::vector<Pixel> pixels = read(rt.get());
  //the middle faces the light straight on
  EXPECT_TRUE(isNear(pixels[4*8+4], 128, 64, 255));
}

TEST(Lights, FallOffWindowedToZeroAtTheirRadius){
  Light light(Light::Point, Vec3f(0, 0, 0));
  light.setAttenuation(0.5f);
  //1/(1 + a d^2) without a radius
  EXPECT_FLOAT_EQ(light.falloff(0), 1);
  EXPECT_FLOAT_EQ(light.falloff(2), 1.0f/3);
  EXPECT_FLOAT_EQ(light.falloff(100), 1.0f/5001);
  //times Unreal's window saturate(1 - (d/r)^4)^2
  light.setRadius(4);
  EXPECT_FLOAT_EQ(light.falloff(0), 1);
  EXPECT_FLOAT_EQ(light.falloff(2), 1.0f/3*(15.0f/16)*(15.0f/16));
  EXPECT_FLOAT_EQ(light.falloff(4), 0);
  EXPECT_FLOAT_EQ(light.falloff(5), 0);
  light.setRadius(-1);
  EXPECT_EQ(light.getRadius(), 0);
}

TEST(Lights, TheLightsThatReachASphereMostAreChosen){
  //ten white point lights along x, 10 apart
  std::vector<Light> lights;
  for (int i = 0; i < 10; ++i){
    lights.push_back(Light(Light::Point, Vec3f(10.0f*i, 0, 0)));
    lights.back().setColor(Color(1, 1, 1, 1));
  }
  //the eight nearest to a sphere at the last one, in their order
  EXPECT_EQ(chooseLights(lights, Vec3f(90, 0, 0), 1, 8), (std::vector<int>{2, 3, 4, 5, 6, 7, 8, 9}));
  //without bounds the first ones
  EXPECT_EQ(chooseLights(lights, Vec3f(90, 0, 0), -1, 8), (std::vector<int>{0, 1, 2, 3, 4, 5, 6, 7}));
  //a light that doesn't reach so far isn't taken, even with room for it
  lights[5].setRadius(5);
  EXPECT_EQ(chooseLights(lights, Vec3f(90, 0, 0), 1, 20), (std::vector<int>{0, 1, 2, 3, 4, 6, 7, 8, 9}));
  //it reaches a sphere it touches
  EXPECT_GT(lights[5].reach(Vec3f(55.5f, 0, 0), 1), 0);
  //nor does a black one, nor a spot light turned away; a directional light is always taken
  lights[6].setColor(Color(0, 0, 0, 1));
  lights[7] = Light(Vec3f(70, 0, 0), Vec3f(-1, 0, 0), 30);
  lights[7].setColor(Color(1, 1, 1, 1));
  Light sun(Light::Directional, Vec3f(0, 1, 0));
  sun.setColor(Color(0.1f, 0.1f, 0.1f, 1));
  lights.push_back(sun);
  EXPECT_EQ(chooseLights(lights, Vec3f(90, 0, 0), 1, 3), (std::vector<int>{8, 9, 10}));
  EXPECT_EQ(lights[10].reach(Vec3f(1000, 0, 0), 1), Light::kDirectionalReach);
  //turned towards the sphere, the spot light reaches it
  lights[7].setDirection(Vec3f(1, 0, 0));
  EXPECT_GT(lights[7].reach(Vec3f(90, 0, 0), 1), 0);
}

TEST_F(Drawing, ModelsAreLitByTheLightsThatReachThemMost){
  //two white quads side by side, without ambient or specular light; eight
  //dim red lights over the left one (radius 2), then a green one over the
  //right one (radius 1.2), which the left one is beyond. The right quad
  //takes the green light in place of a red one; the first eight lights
  //alone would leave it without
  const char* white = "Kd 1 1 1\nKa 0 0 0\nKs 0 0 0\n";
  Mesh left, right;
  ASSERT_TRUE(left.loadFromFile(writeQuadObj("left", 0, 0, 1, 1, 0, white)));
  ASSERT_TRUE(right.loadFromFile(writeQuadObj("right", 1, 0, 2, 1, 0, white)));
  ASSERT_TRUE(left.buildBuffers(*device_));
  ASSERT_TRUE(right.buildBuffers(*device_));
  Model leftModel(&left), rightModel(&right);
  std::vector<Light> lights;
  for (int i = 0; i < 8; ++i){
    lights.push_back(Light(Light::Point, Vec3f(0.5f, 0.5f, 1)));
    lights.back().setColor(Color(0.1f, 0, 0, 1));
    lights.back().setRadius(2);
  }
  lights.push_back(Light(Light::Point, Vec3f(1.5f, 0.5f, 1)));
  lights.back().setColor(Color(0, 1, 0, 1));
  lights.back().setRadius(1.2f);
  std::vector<Light*> pointers;
  for (Light& light : lights){
    light.setAttenuation(0);
    pointers.push_back(&light);
  }
  auto rt = target(2, 1);
  begin(rt.get());
  ctx_->setLights(pointers);
  EXPECT_EQ(ctx_->getNumLights(), 9);
  leftModel.render(*ctx_, Mesh::DRAW_ALL);
  rightModel.render(*ctx_, Mesh::DRAW_ALL);
  ctx_->clearLights();
  end();
  std::vector<Pixel> pixels = read(rt.get());
  //by hand, the window saturate(1 - (d/r)^4)^2: on the left seven reds
  //straight above at 1 (the green one is beyond its radius), 7*0.1*0.879;
  //on the right the green one straight above at 1, 0.268, and seven reds
  //at 1.41, 45 degrees, 7*0.1*0.707*0.5625
  EXPECT_TRUE(isNear(pixels[0], 157, 0, 0, 3));
  EXPECT_TRUE(isNear(pixels[1], 71, 68, 0, 3));
}

TEST_F(Drawing, MeshesShowTheirMaterialsTextures){
  Mesh mesh;
  ASSERT_TRUE(mesh.loadFromFile(writeQuadObj("picture", 0, 0, 3, 2, 0)));
  ASSERT_TRUE(mesh.buildBuffers(*device_));
  auto rt = target(3, 2);
  begin(rt.get());
  mesh.draw(*ctx_, Mesh::DRAW_ALL);
  end();
  EXPECT_EQ(ctx_->getTexture(), nullptr);
  std::vector<Pixel> pixels = read(rt.get());
  for (int y = 0; y < 2; ++y){
    for (int x = 0; x < 3; ++x){
      const int* expected = picture[1-y][x];
      EXPECT_TRUE(isNear(pixels[y*3+x], expected[0], expected[1], expected[2])) << x << ", " << y;
    }
  }
}

namespace{

//! expects the picture of image.png in pixels of a 3x2 target (rows from the bottom up)
void expectPicture(const std::vector<Pixel>& pixels){
  for (int y = 0; y < 2; ++y){
    for (int x = 0; x < 3; ++x){
      const int* expected = picture[1-y][x];
      EXPECT_TRUE(isNear(pixels[y*3+x], expected[0], expected[1], expected[2])) << x << ", " << y;
    }
  }
}

}

TEST_F(Drawing, MeshesWithoutMaterialKeepTheContextsTexture){
  Mesh mesh;
  ASSERT_TRUE(mesh.loadFromFile(writeQuadObj("plain", 0, 0, 3, 2, 0, nullptr)));
  ASSERT_TRUE(mesh.buildBuffers(*device_));
  auto tex = pictureTexture();
  ASSERT_NE(tex, nullptr);
  auto rt = target(3, 2);
  begin(rt.get());
  ctx_->setTexture(tex.get(), nearest_.get());
  mesh.draw(*ctx_, Mesh::DRAW_ALL);
  end();
  EXPECT_EQ(ctx_->getTexture(), tex.get());
  EXPECT_EQ(ctx_->getSampler(), nearest_.get());
  ctx_->setTexture(nullptr);
  expectPicture(read(rt.get()));
}

TEST_F(Drawing, ModelsGiveMeshesWithoutMaterialTheirDeviceTexture){
  Mesh mesh;
  ASSERT_TRUE(mesh.loadFromFile(writeQuadObj("plain", 0, 0, 3, 2, 0, nullptr)));
  ASSERT_TRUE(mesh.buildBuffers(*device_));
  auto tex = pictureTexture();
  ASSERT_NE(tex, nullptr);
  Model model(&mesh);
  model.assignDeviceTexture(tex.get(), 0);
  auto rt = target(3, 2);
  begin(rt.get());
  model.render(*ctx_, Mesh::DRAW_ALL);
  end();
  EXPECT_EQ(ctx_->getTexture(), nullptr);
  expectPicture(read(rt.get()));
}

TEST_F(Drawing, GltfModelsShowTheirEmbeddedTextures){
  std::unique_ptr<ModelFile> model = ModelFile::load("gltf/quad_picture.gltf");
  ASSERT_NE(model, nullptr);
  auto rt = target(3, 2);
  begin(rt.get());
  model->render(*ctx_);
  end();
  EXPECT_EQ(ctx_->getTexture(), nullptr);
  expectPicture(read(rt.get()));
}

TEST_F(Drawing, GltfModelsMultiplyTheVertexColors){
  //white with grey vertex colours (linear 0.5)
  std::unique_ptr<ModelFile> model = ModelFile::load("gltf/quad_colors.gltf");
  ASSERT_NE(model, nullptr);
  auto rt = target(3, 2);
  begin(rt.get());
  model->render(*ctx_);
  end();
  for (const Pixel& p : read(rt.get()))
    EXPECT_TRUE(isNear(p, 188, 188, 188));
}

TEST_F(Drawing, GltfAlphaMasksLeaveOutPixels){
  //an opaque red and a clear blue pixel, cutoff 0.5
  std::unique_ptr<ModelFile> model = ModelFile::load("gltf/quad_mask.gltf");
  ASSERT_NE(model, nullptr);
  auto rt = target(2, 1);
  begin(rt.get());
  model->render(*ctx_);
  end();
  std::vector<Pixel> pixels = read(rt.get());
  EXPECT_TRUE(isNear(pixels[0], 255, 0, 0));
  EXPECT_TRUE(isNear(pixels[1], 0, 0, 0));
}

TEST_F(Drawing, GltfDoubleSidedBacksAreDrawnAndLit){
  //a green quad seen from behind, its normals away from the viewer, lit from the viewer
  std::unique_ptr<ModelFile> model = ModelFile::load("gltf/quad_back.gltf");
  ASSERT_NE(model, nullptr);
  Light light(Light::Directional, Vec3f(0, 0, 1));
  auto rt = target(3, 2);
  begin(rt.get());
  ctx_->setCull(CullMode::Back);
  ctx_->setLights({&light});
  model->render(*ctx_);
  ctx_->clearLights();
  EXPECT_EQ(ctx_->getCull(), CullMode::Back);
  ctx_->setCull(CullMode::Off);
  end();
  //fully lit (the ambient on top saturates), with the white highlight of a
  //dielectric; the back's normals unflipped would leave only the ambient
  for (const Pixel& p : read(rt.get())){
    EXPECT_EQ(p.g, 255);
    EXPECT_LT(p.r, 64);
    EXPECT_EQ(p.r, p.b);
  }
}

namespace{

//! a view from far in front, so that the metallic-roughness shader sees the
//! surfaces head-on (an orthographic view's eye direction is from the origin)
void viewFromAfar(DrawContext& ctx, RenderDevice& device, int width, int height){
  ctx.setProjection(device.ortho(0, (float)width, 0, (float)height, 1, 2000));
  ctx.setView(Matrix(Matrix::Translation, Vec3f(0, 0, -1000)));
}

}

TEST_F(Drawing, MetallicRoughnessMaterialsReflectAsMetalsOrDielectrics){
  //red, rough; a white light from the viewer. Expected: glTF's BRDF and the
  //ambient 0.2 (sRGB) of an even surrounding, by hand: a metal reflects only
  //its colour, (141, 0, 0); a dielectric mostly diffusely, and white light
  //from its surface, (255, 26, 26)
  std::unique_ptr<ModelFile> metal = ModelFile::load("gltf/quad_metal.gltf");
  std::unique_ptr<ModelFile> dielectric = ModelFile::load("gltf/quad_dielectric.gltf");
  std::unique_ptr<ModelFile> textured = ModelFile::load("gltf/quad_metal_texture.gltf");
  ASSERT_NE(metal, nullptr);
  ASSERT_NE(dielectric, nullptr);
  ASSERT_NE(textured, nullptr);
  Light light(Light::Directional, Vec3f(0, 0, 1));
  auto rt = target(2, 1);
  auto texturedTarget = target(2, 1);
  begin(rt.get());
  viewFromAfar(*ctx_, *device_, 2, 1);
  ctx_->setLights({&light});
  metal->render(*ctx_);
  dielectric->render(*ctx_);
  end();
  //the same by a metallic-roughness texture: metal on the left
  begin(texturedTarget.get());
  viewFromAfar(*ctx_, *device_, 2, 1);
  textured->render(*ctx_);
  ctx_->clearLights();
  end();
  for (const std::vector<Pixel>& pixels : {read(rt.get()), read(texturedTarget.get())}){
    EXPECT_TRUE(isNear(pixels[0], 141, 0, 0, 3));
    EXPECT_TRUE(isNear(pixels[1], 255, 26, 26, 3));
  }
}

TEST_F(Drawing, MetallicRoughnessMaterialsGiveOffTheirEmissiveLight){
  //black, giving off linear (0.5, 0.25, 0) with the strength 2; unlit (no
  //lights) the base colour and the emissive colour
  std::unique_ptr<ModelFile> model = ModelFile::load("gltf/quad_emissive.gltf");
  ASSERT_NE(model, nullptr);
  auto rt = target(1, 1);
  begin(rt.get());
  model->render(*ctx_);
  end();
  EXPECT_TRUE(isNear(read(rt.get())[0], 255, 188, 0));
}

TEST_F(Drawing, LightmapsLightSurfacesInPlaceOfTheAmbientLight){
  //a white rough dielectric 2x1 quad, its lightmap coordinates over the
  //bottom row of a 2x2 lightmap (scale and offset; v from the top), which
  //has linear (0.5, 0.25, 0) and (0, 0, 2); the top row would show red
  //and green. By hand (pbr.glsl): the light times the diffuse colour plus
  //the even surrounding's reflection (1.0157 in all), as sRGB: (189, 138, 0)
  //and (0, 0, 255). Phong takes the light as sRGB roughly is (^1/2.2):
  //(186, 136, 0) and (0, 0, 255)
  std::vector<Vec3f> light = {Vec3f(8, 0, 0), Vec3f(0, 8, 0), Vec3f(0.5f, 0.25f, 0), Vec3f(0, 0, 2)};
  std::shared_ptr<MaterialTexture> lightmap = std::make_shared<MaterialTexture>(encodeRgbmImage(light, 2, 2), "lightmap");
  for (Material::Shading shading : {Material::Shading::MetallicRoughness, Material::Shading::Phong}){
    bool phong = shading == Material::Shading::Phong;
    SCOPED_TRACE(phong ? "Phong" : "metallic-roughness");
    std::unique_ptr<ModelFile> model = ModelFile::load("gltf/quad_lightmap.gltf");
    ASSERT_NE(model, nullptr);
    model->getMeshes()[0]->getMaterials()[1]->setShading(shading);
    Model* quad = dynamic_cast<Model*>(model->findNode("lightmapped"));
    ASSERT_NE(quad, nullptr);
    //without a lightmap, as before: unlit white
    auto plain = target(2, 1);
    begin(plain.get());
    viewFromAfar(*ctx_, *device_, 2, 1);
    model->render(*ctx_);
    end();
    quad->setLightmap(lightmap, Vec2f(1, 0.5f), Vec2f(0, 0.5f));
    auto lit = target(2, 1);
    begin(lit.get());
    viewFromAfar(*ctx_, *device_, 2, 1);
    model->render(*ctx_);
    EXPECT_EQ(ctx_->getLightmap(), nullptr);
    end();
    for (const Pixel& p : read(plain.get()))
      EXPECT_TRUE(isNear(p, 255, 255, 255));
    std::vector<Pixel> pixels = read(lit.get());
    EXPECT_TRUE(phong ? isNear(pixels[0], 186, 136, 0, 3) : isNear(pixels[0], 189, 138, 0, 3));
    EXPECT_TRUE(isNear(pixels[1], 0, 0, 255, 3));
  }
}

TEST_F(Drawing, LightmappedSurfacesTakeOnlyTheHighlightsOfStaticLights){
  //a white light from the viewer onto the lightmapped quad (0.5, 0.25, 0):
  //a static light's diffuse light is in the lightmap, so it adds only its
  //highlight, 0.01 at the roughness 1 (glTF's BRDF): (190, 140, 25); a
  //movable or mixed light adds its diffuse light too, 0.96: (255, 255, 252)
  std::vector<Vec3f> light = {Vec3f(0.5f, 0.25f, 0), Vec3f(0.5f, 0.25f, 0)};
  std::shared_ptr<MaterialTexture> lightmap = std::make_shared<MaterialTexture>(encodeRgbmImage(light, 2, 1), "lightmap");
  std::unique_ptr<ModelFile> model = ModelFile::load("gltf/quad_lightmap.gltf");
  ASSERT_NE(model, nullptr);
  Model* quad = dynamic_cast<Model*>(model->findNode("lightmapped"));
  ASSERT_NE(quad, nullptr);
  quad->setLightmap(lightmap);
  for (Light::Mobility mobility : {Light::Static, Light::Mixed, Light::Movable}){
    SCOPED_TRACE(mobility);
    Light sun(Light::Directional, Vec3f(0, 0, 1));
    sun.setMobility(mobility);
    auto rt = target(2, 1);
    begin(rt.get());
    viewFromAfar(*ctx_, *device_, 2, 1);
    ctx_->setLights({&sun});
    model->render(*ctx_);
    ctx_->clearLights();
    end();
    std::vector<Pixel> pixels = read(rt.get());
    if (mobility == Light::Static)
      EXPECT_TRUE(isNear(pixels[0], 190, 140, 25, 3));
    else
      EXPECT_TRUE(isNear(pixels[0], 255, 255, 252, 3));
  }
}

TEST_F(Drawing, ShadowMasksHideTheLightOfMixedLightsWhereTheirShadowsAre){
  //as LightmappedSurfacesTakeOnlyTheHighlightsOfStaticLights, with a shadow
  //mask over the quad: the left pixel in its channel's shadow (0), the right
  //lit (255). A mixed light with a baked shadow (its channel) adds no light
  //on the left, not even its highlight: the lightmap's (189, 138, 0); on the
  //right all of it. Without a channel the mask isn't taken
  std::vector<Vec3f> light = {Vec3f(0.5f, 0.25f, 0), Vec3f(0.5f, 0.25f, 0)};
  std::shared_ptr<MaterialTexture> lightmap = std::make_shared<MaterialTexture>(encodeRgbmImage(light, 2, 1), "lightmap");
  std::unique_ptr<ModelFile> model = ModelFile::load("gltf/quad_lightmap.gltf");
  ASSERT_NE(model, nullptr);
  Model* quad = dynamic_cast<Model*>(model->findNode("lightmapped"));
  ASSERT_NE(quad, nullptr);
  quad->setLightmap(lightmap);
  for (int channel : {0, 2, -1}){
    SCOPED_TRACE(channel);
    std::unique_ptr<Image> maskImage(new Image(4, 2, 1));
    maskImage->allocateData();
    for (int c = 0; c < 4; ++c){
      maskImage->getData()[c] = c == channel ? 0 : 255;
      maskImage->getData()[4+c] = 255;
    }
    quad->setShadowMask(std::make_shared<MaterialTexture>(std::move(maskImage), "mask"));
    Light sun(Light::Directional, Vec3f(0, 0, 1));
    sun.setMobility(Light::Mixed);
    sun.setShadowMaskChannel(channel);
    auto rt = target(2, 1);
    begin(rt.get());
    viewFromAfar(*ctx_, *device_, 2, 1);
    ctx_->setLights({&sun});
    model->render(*ctx_);
    EXPECT_EQ(ctx_->getShadowMask(), nullptr);
    ctx_->clearLights();
    end();
    std::vector<Pixel> pixels = read(rt.get());
    if (channel >= 0)
      EXPECT_TRUE(isNear(pixels[0], 189, 138, 0, 3));
    else
      EXPECT_TRUE(isNear(pixels[0], 255, 255, 252, 3));
    EXPECT_TRUE(isNear(pixels[1], 255, 255, 252, 3));
  }
}

TEST_F(Drawing, LightingViewsShowTheBakedLightAloneAndTheTexelDensity){
  //the lightmapped quad of LightmapsLightSurfacesInPlaceOfTheAmbientLight:
  //the baked light alone is (0.5, 0.25, 0) as sRGB roughly is (^1/2.2):
  //(186, 136, 0), whatever lights and materials there are; the texel
  //density a checker of the lightmap's texels (2 by 1 on 2 pixels: one
  //dark, one bright); surfaces without a lightmap flat purple
  std::vector<Vec3f> light = {Vec3f(0.5f, 0.25f, 0), Vec3f(0.5f, 0.25f, 0)};
  std::shared_ptr<MaterialTexture> lightmap = std::make_shared<MaterialTexture>(encodeRgbmImage(light, 2, 1), "lightmap");
  std::unique_ptr<ModelFile> model = ModelFile::load("gltf/quad_lightmap.gltf");
  ASSERT_NE(model, nullptr);
  Model* quad = dynamic_cast<Model*>(model->findNode("lightmapped"));
  ASSERT_NE(quad, nullptr);
  auto draw = [&](DrawContext::LightingView view){
    Light sun(Light::Directional, Vec3f(0, 0, 1));
    auto rt = target(2, 1);
    begin(rt.get());
    ctx_->setLightingView(view);
    viewFromAfar(*ctx_, *device_, 2, 1);
    ctx_->setLights({&sun});
    model->render(*ctx_);
    ctx_->clearLights();
    ctx_->setLightingView(DrawContext::LightingView::Lit);
    end();
    return read(rt.get());
  };
  std::vector<Pixel> purple = draw(DrawContext::LightingView::TexelDensity);
  if (!ctx_)
    return;
  for (const Pixel& p : purple)
    EXPECT_TRUE(isNear(p, 115, 64, 115, 3)) << (int)p.r << " " << (int)p.g << " " << (int)p.b;
  quad->setLightmap(lightmap);
  for (const Pixel& p : draw(DrawContext::LightingView::BakedLight))
    EXPECT_TRUE(isNear(p, 186, 136, 0, 3)) << (int)p.r << " " << (int)p.g << " " << (int)p.b;
  std::vector<Pixel> checker = draw(DrawContext::LightingView::TexelDensity);
  EXPECT_GT(std::abs(checker[0].r-checker[1].r), 40) << (int)checker[0].r << " " << (int)checker[1].r;
  //and lit again as before
  for (const Pixel& p : draw(DrawContext::LightingView::Lit))
    EXPECT_TRUE(isNear(p, 255, 255, 252, 3));
}

TEST_F(Drawing, TheLightFromEverywhereLightsSurfacesByTheirWorldNormal){
  //the white rough quad under a surrounding of linear (0.5, 0.25, 0) as in
  //LightmapsLightSurfacesInPlaceOfTheAmbientLight: the same colours. Then
  //light from the world's +x only (17/16 of it facing it, 1/16 behind),
  //with the quad and the camera turned so that the quad faces +x or -x in
  //the world and looks the same on the screen: red 0.5*17/16 = 0.53 and
  //0.03, by hand 194 and 50 (Phong 191 and 53)
  for (Material::Shading shading : {Material::Shading::MetallicRoughness, Material::Shading::Phong}){
    bool phong = shading == Material::Shading::Phong;
    SCOPED_TRACE(phong ? "Phong" : "metallic-roughness");
    std::unique_ptr<ModelFile> model = ModelFile::load("gltf/quad_lightmap.gltf");
    ASSERT_NE(model, nullptr);
    model->getMeshes()[0]->getMaterials()[1]->setShading(shading);
    auto draw = [&](const SphericalLight& light, float turn){
      auto rt = target(2, 1);
      begin(rt.get());
      viewFromAfar(*ctx_, *device_, 2, 1);
      Matrix world(Matrix::Rotation, Vec3f(0, 1, 0), turn);
      ctx_->setView(ctx_->getView()*world.inverse());
      ctx_->setAmbientLight(light);
      ctx_->model().push();
      ctx_->model().multiply(world);
      model->render(*ctx_);
      ctx_->model().pop();
      ctx_->clearAmbientLight();
      EXPECT_FALSE(ctx_->hasAmbientLight());
      end();
      return read(rt.get())[0];
    };
    SphericalLight even(Vec3f(0.5f, 0.25f, 0));
    EXPECT_TRUE(phong ? isNear(draw(even, 0), 186, 136, 0, 3) : isNear(draw(even, 0), 189, 138, 0, 3));
    SphericalLight side;
    side.addLight(Vec3f(1, 0, 0), Vec3f(0.5f, 0, 0));
    const float quarter = 1.57079632679f;
    EXPECT_TRUE(isNear(draw(side, quarter), phong ? 191 : 194, 0, 0, 3));
    EXPECT_TRUE(isNear(draw(side, -quarter), phong ? 53 : 50, 0, 0, 3));
  }
}

TEST_F(Drawing, LightProbesLightModelsWhereTheyAre){
  //a grid of two probes, red at x = 0 and green at x = 10: the quad placed
  //at 0, 5 and 10 in the world takes the light there, in place of the sky
  //light (blue); a static light adds only its highlight (0.01), a movable
  //one its diffuse light too. A lightmapped model keeps its lightmap
  std::shared_ptr<LightProbeGrid> probes = std::make_shared<LightProbeGrid>(Vec3f(0, 0, 0), Vec3f(10, 1, 1), 2, 1, 1);
  probes->getProbe(0).light = SphericalLight(Vec3f(0.5f, 0, 0));
  probes->getProbe(1).light = SphericalLight(Vec3f(0, 0.5f, 0));
  std::unique_ptr<ModelFile> model = ModelFile::load("gltf/quad_lightmap.gltf");
  ASSERT_NE(model, nullptr);
  Model* quad = dynamic_cast<Model*>(model->findNode("lightmapped"));
  ASSERT_NE(quad, nullptr);
  Vec3f middle = quad->getMesh()->getExtents().getCenter();
  auto draw = [&](float x, bool withProbes, Light* light){
    Scene scene;
    SceneNode* copy = model->getRoot()->clone();
    copy->setTrafo(Matrix(Matrix::Translation, Vec3f(x-middle.x, 0, 0)));
    scene.addNode(copy);
    if (light)
      scene.addLight(new Light(*light));
    scene.setSkyLight(Color(0, 0, 1, 1), 0.5f);
    if (withProbes)
      scene.setLightProbes(probes);
    ForwardRenderer forward;
    forward.setScene(scene);
    auto rt = target(2, 1);
    begin(rt.get());
    viewFromAfar(*ctx_, *device_, 2, 1);
    ctx_->setView(ctx_->getView()*Matrix(Matrix::Translation, Vec3f(middle.x-x, 0, 0)));
    forward.render(*ctx_, Mesh::DRAW_ALL);
    EXPECT_FALSE(ctx_->hasAmbientLight());
    EXPECT_EQ(ctx_->getLightProbes(), nullptr);
    end();
    return read(rt.get())[0];
  };
  EXPECT_TRUE(isNear(draw(0, false, nullptr), 0, 0, 189, 3));
  EXPECT_TRUE(isNear(draw(0, true, nullptr), 189, 0, 0, 3));
  EXPECT_TRUE(isNear(draw(10, true, nullptr), 0, 189, 0, 3));
  //half of each, 0.25
  EXPECT_TRUE(isNear(draw(5, true, nullptr), 138, 138, 0, 3));
  Light sun(Light::Directional, Vec3f(0, 0, 1));
  sun.setMobility(Light::Static);
  EXPECT_TRUE(isNear(draw(0, true, &sun), 190, 25, 25, 3));
  //without probes, the static light lights as others do
  EXPECT_TRUE(isNear(draw(0, false, &sun), 252, 252, 255, 3));
  sun.setMobility(Light::Movable);
  EXPECT_TRUE(isNear(draw(0, true, &sun), 255, 252, 252, 3));
  std::vector<Vec3f> light = {Vec3f(0.5f, 0.25f, 0), Vec3f(0.5f, 0.25f, 0)};
  quad->setLightmap(std::make_shared<MaterialTexture>(encodeRgbmImage(light, 2, 1), "lightmap"));
  auto rt = target(2, 1);
  begin(rt.get());
  viewFromAfar(*ctx_, *device_, 2, 1);
  ctx_->setLightProbes(probes.get());
  model->render(*ctx_);
  ctx_->setLightProbes(nullptr);
  end();
  EXPECT_TRUE(isNear(read(rt.get())[0], 189, 138, 0, 3));
}

TEST_F(Drawing, NormalMapsTurnTheNormalsAlongTheTexture){
  //a white quad, its normal map flat, turned towards +x (along u) and
  //towards +y (up in the image); a grey light from the right, then from
  //above, both towards the viewer. The turned normals face one light more
  //and the other less (by hand: 126 and 81; the flat one 109)
  std::unique_ptr<ModelFile> model = ModelFile::load("gltf/quad_normals.gltf");
  ASSERT_NE(model, nullptr);
  const int expected[2][3] = {{109, 126, 81}, {109, 81, 126}};
  const Vec3f directions[2] = {Vec3f(1, 0, 1), Vec3f(0, 1, 1)};
  for (int i = 0; i < 2; ++i){
    Light light(Light::Directional, directions[i]);
    light.setColor(Color(0.5f, 0.5f, 0.5f, 1));
    auto rt = target(3, 1);
    begin(rt.get());
    viewFromAfar(*ctx_, *device_, 3, 1);
    ctx_->setLights({&light});
    model->render(*ctx_);
    ctx_->clearLights();
    end();
    std::vector<Pixel> pixels = read(rt.get());
    for (int x = 0; x < 3; ++x)
      EXPECT_TRUE(isNear(pixels[x], expected[i][x], expected[i][x], expected[i][x], 3)) << "light " << i << ", pixel " << x;
  }
}

TEST_F(Drawing, LightPrepassDrawsMetallicRoughnessMaterialsWithPhong){
  //the G-buffer has Phong's terms; the material's Phong colours stand in
  std::unique_ptr<ModelFile> model = ModelFile::load("gltf/quad_dielectric.gltf");
  ASSERT_NE(model, nullptr);
  Scene scene;
  scene.addNode(model->getRoot()->clone());
  Light* light = new Light(Light::Directional, Vec3f(0, 0, 1));
  scene.addLight(light);
  Camera cam;
  cam.project(60, 1.0f, 0.1f, 100);
  cam.lookAt(Vec3f(1.5f, 0.5f, 2), Vec3f(1.5f, 0.5f, 0), Vec3f(0, 1, 0));
  scene.setActiveCam(&cam);
  LightPrepassRenderer prepass;
  prepass.setScene(scene);
  ASSERT_TRUE(prepass.createResources(*ctx_));
  auto rt = target(8, 8, Format::Depth24);
  ASSERT_TRUE(device_->beginFrame());
  PassDesc output;
  output.target = rt.get();
  prepass.render(*ctx_, output);
  device_->endFrame();
  prepass.releaseResources(*ctx_);
  //the middle of the view is the red quad, with Phong's highlight in the
  //dielectric's specular colour (linear 0.04, sRGB 0.22) seen head-on
  EXPECT_TRUE(isNear(read(rt.get())[4*8+4], 255, 56, 56, 4));
  scene.clear();
}

TEST_F(Drawing, SkinnedMeshesFollowTheirJoints){
  //the white quad from (0, 0) to (1, 2), its top edge on the joint "tip";
  //with Phong and with the metallic-roughness material, unlit
  for (Material::Shading shading : {Material::Shading::MetallicRoughness, Material::Shading::Phong}){
    SCOPED_TRACE(shading == Material::Shading::Phong ? "Phong" : "metallic-roughness");
    std::unique_ptr<ModelFile> model = ModelFile::load("gltf/skinned_quad.gltf");
    ASSERT_NE(model, nullptr);
    model->getMeshes()[0]->getMaterials()[1]->setShading(shading);
    SceneNode* tip = model->findNode("tip");
    ASSERT_NE(tip, nullptr);
    //in its bind pose, then with the top edge 2 to the right: the upper half leans over
    auto bind = target(4, 2);
    begin(bind.get());
    model->render(*ctx_);
    end();
    tip->setTrafo(Matrix(Matrix::Translation, Vec3f(2, 1, 0)));
    auto bent = target(4, 2);
    begin(bent.get());
    model->render(*ctx_);
    EXPECT_EQ(ctx_->getNumJoints(), 0);
    end();
    std::vector<Pixel> before = read(bind.get());
    std::vector<Pixel> after = read(bent.get());
    //rows from the bottom up; the upper half at the height 1.5 is from 1 to 2 when bent
    const int expectBefore[2][4] = {{255, 0, 0, 0}, {255, 0, 0, 0}};
    const int expectAfter[2][4] = {{255, 0, 0, 0}, {0, 255, 0, 0}};
    for (int y = 0; y < 2; ++y){
      for (int x = 0; x < 4; ++x){
        int b = expectBefore[y][x], a = expectAfter[y][x];
        EXPECT_TRUE(isNear(before[y*4+x], b, b, b)) << "bind pose, pixel " << x << ", " << y;
        EXPECT_TRUE(isNear(after[y*4+x], a, a, a)) << "bent, pixel " << x << ", " << y;
      }
    }
  }
}

TEST_F(Drawing, LightPrepassDrawsSkinnedMeshesInTheirPose){
  std::unique_ptr<ModelFile> model = ModelFile::load("gltf/skinned_quad.gltf");
  ASSERT_NE(model, nullptr);
  Scene scene;
  SceneNode* copy = model->getRoot()->clone();
  scene.addNode(copy);
  copy->findNode("tip")->setTrafo(Matrix(Matrix::Translation, Vec3f(2, 1, 0)));
  Light* light = new Light(Light::Directional, Vec3f(0, 0, 1));
  scene.addLight(light);
  Camera cam;
  cam.project(60, 1.0f, 0.1f, 100);
  cam.lookAt(Vec3f(1.5f, 1, 4), Vec3f(1.5f, 1, 0), Vec3f(0, 1, 0));
  scene.setActiveCam(&cam);
  LightPrepassRenderer prepass;
  prepass.setScene(scene);
  ASSERT_TRUE(prepass.createResources(*ctx_));
  auto rt = target(16, 16, Format::Depth24);
  ASSERT_TRUE(device_->beginFrame());
  PassDesc output;
  output.target = rt.get();
  prepass.render(*ctx_, output);
  device_->endFrame();
  prepass.releaseResources(*ctx_);
  std::vector<Pixel> pixels = read(rt.get());
  //a pixel is 0.29 wide; column 3 is at x 0.2, column 6 at x 1.07, row 6 at
  //y 0.57 and row 9 at y 1.44, where the leaning upper half is from 0.87 to 1.87
  EXPECT_GT(pixels[6*16+3].r, 100);
  EXPECT_LT(pixels[9*16+3].r, 10);
  EXPECT_GT(pixels[9*16+6].r, 100);
  scene.clear();
}

TEST_F(Drawing, ObjAndMtlFilesWithWindowsLineEndsFindTheirFiles){
  //a model saved on Windows, read as it is (Linux keeps the \r of each line)
  std::filesystem::path dir = std::filesystem::temp_directory_path()/"cge_test_drawing";
  std::filesystem::create_directories(dir);
  std::filesystem::copy_file(TestEnv::dataFile("image.png"), dir/"image.png", std::filesystem::copy_options::overwrite_existing);
  writeFile(dir/"crlf.mtl", "newmtl skin\r\nKd 1 1 1\r\nmap_Kd image.png\r\n");
  writeFile(dir/"crlf.obj",
    "mtllib crlf.mtl\r\n"
    "v 0 0 0\r\nv 3 0 0\r\nv 3 2 0\r\nv 0 2 0\r\n"
    "vt 0 0\r\nvt 1 0\r\nvt 1 1\r\nvt 0 1\r\n"
    "vn 0 0 1\r\n"
    "usemtl skin\r\n"
    "f 1/1/1 2/2/1 3/3/1 4/4/1\r\n");
  Mesh mesh;
  ASSERT_TRUE(mesh.loadFromFile((dir/"crlf.obj").string()));
  //after the place of no material
  ASSERT_EQ(mesh.getMaterials().size(), 2u);
  EXPECT_EQ(mesh.getMaterials()[1]->getName(), "skin");
  EXPECT_EQ(std::filesystem::path(mesh.getMaterials()[1]->getDiffuseTexFile()).filename().string(), "image.png");
  ASSERT_TRUE(mesh.buildBuffers(*device_));
  auto rt = target(3, 2);
  begin(rt.get());
  mesh.draw(*ctx_, Mesh::DRAW_ALL);
  end();
  expectPicture(read(rt.get()));
}

TEST_F(Drawing, MeshesOfMissingFilesDrawNothing){
  Mesh mesh;
  EXPECT_FALSE(mesh.loadFromFile((std::filesystem::temp_directory_path()/"cge_test_drawing"/"missing.obj").string()));
  EXPECT_FALSE(mesh.buildBuffers(*device_));
  Model model(&mesh);
  auto rt = target(3, 2);
  begin(rt.get());
  model.render(*ctx_, Mesh::DRAW_ALL);
  end();
}

TEST_F(Drawing, ForwardAndLightPrepassLightTheSame){
  Scene scene;
  Camera cam;
  fillScene(scene, cam, {writeQuadObj("lit", 0, 0, 3, 2, 0)});
  ForwardRenderer forward;
  forward.setScene(scene);
  LightPrepassRenderer prepass;
  prepass.setScene(scene);
  ASSERT_TRUE(prepass.createResources(*ctx_));

  auto forwardTarget = target(30, 20, Format::Depth24);
  auto prepassTarget = target(30, 20, Format::Depth24);
  ASSERT_TRUE(device_->beginFrame());
  PassDesc output;
  output.target = forwardTarget.get();
  forward.render(*ctx_, output);
  output.target = prepassTarget.get();
  prepass.render(*ctx_, output);
  device_->endFrame();
  prepass.releaseResources(*ctx_);

  std::vector<Pixel> forwardPixels = read(forwardTarget.get());
  std::vector<Pixel> prepassPixels = read(prepassTarget.get());
  int lit = 0;
  for (size_t i = 0; i < forwardPixels.size(); ++i){
    const Pixel& p = forwardPixels[i];
    EXPECT_TRUE(isNear(prepassPixels[i], p.r, p.g, p.b, 4)) << "pixel " << i;
    if (p.r+p.g+p.b > 20)
      ++lit;
  }
  //the quad covers about half of the view, and one of its texels is black
  EXPECT_GT(lit, (int)forwardPixels.size()/4);
  EXPECT_LT(lit, (int)forwardPixels.size());
}

namespace{

//! linear light as the screen's bytes
Pixel srgbPixel(const Vec3f& light){
  auto byte = [](float c){
    c = c <= 0.0031308f ? c*12.92f : 1.055f*std::pow(c, 1/2.4f)-0.055f;
    return (uint8_t)std::lround(255*(std::min)(1.0f, (std::max)(0.0f, c)));
  };
  return {byte(light.x), byte(light.y), byte(light.z), 255};
}

//! how a scene with an environment is drawn: into a floating-point picture or straight into the output, forward or with the light prepass
struct Way{
  const char* name;
  bool floats;
  bool prepass;
};
const Way kWays[] = {{"forward", true, false}, {"forward without floating-point targets", false, false},
  {"light prepass", true, true}, {"light prepass without floating-point targets", false, true}};

//! what Godot 4.8 shows of a background colour (BG_COLOR), by the tone mapping
struct ToneCase{
  Color color;
  float energy, exposure, white;
  int expected[4][3];
};
const ToneCase kToneCases[] = {
  {Color(0.5f, 0.7f, 0.3f, 1), 1, 1, 1, {{127, 178, 76}, {127, 178, 76}, {162, 210, 97}, {175, 217, 110}}},
  {Color(0.9f, 0.4f, 0.6f, 1), 2, 1.5f, 4, {{255, 169, 250}, {232, 147, 190}, {245, 172, 215}, {255, 206, 232}}},
  {Color(0.8f, 0.8f, 0.2f, 1), 5, 0.8f, 6, {{255, 255, 102}, {225, 225, 96}, {240, 240, 108}, {250, 248, 199}}},
};

class EnvironmentDrawing : public Drawing{
protected:
  //! the scene's picture, rows from the bottom up; after: drawn into the output afterwards, over its colours and depth
  std::vector<Pixel> draw(Scene& scene, const Way& way, int width, int height, const std::function<void()>& after = nullptr){
    ForwardRenderer forward;
    LightPrepassRenderer prepass;
    RenderTechnique& technique = way.prepass ? (RenderTechnique&)prepass : (RenderTechnique&)forward;
    technique.setScene(scene);
    EXPECT_TRUE(technique.createResources(*ctx_));
    (way.prepass ? prepass.getEnvironmentPass() : forward.getEnvironmentPass()).setFloatTargets(way.floats);
    auto rt = target(width, height, Format::Depth24);
    EXPECT_TRUE(device_->beginFrame());
    PassDesc output;
    output.target = rt.get();
    technique.render(*ctx_, output);
    if (after){
      output.colorLoad = output.depthLoad = LoadAction::Load;
      EXPECT_TRUE(device_->beginPass(output));
      after();
      device_->endPass();
    }
    device_->endFrame();
    technique.releaseResources(*ctx_);
    return read(rt.get());
  }

  //! a quad of one colour around the camera's axis at z = 0, seen from (0, 0, distance)
  void addQuad(Scene& scene, Camera& cam, float size, float distance, const char* material){
    Mesh* mesh = new Mesh();
    ASSERT_TRUE(mesh->loadFromFile(writeQuadObj("environment", -size, -size, size, size, 0, material)));
    ASSERT_TRUE(mesh->buildBuffers(*device_));
    scene.addMesh(mesh);
    scene.addModel(new Model(mesh));
    cam.project(60, 1, 0.1f, 100);
    cam.lookAt(Vec3f(0, 0, distance), Vec3f(0, 0, 0), Vec3f(0, 1, 0));
    scene.setActiveCam(&cam);
  }
};

}

TEST(Environment, ToneMapsAsGodot){
  for (const ToneCase& c : kToneCases){
    for (int mode = 0; mode < 4; ++mode){
      Environment env;
      env.toneMapping = (Environment::ToneMapping)mode;
      env.exposure = c.exposure;
      env.white = c.white;
      const int* e = c.expected[mode];
      EXPECT_TRUE(isNear(srgbPixel(env.toneMap(linearColor(c.color)*c.energy)), e[0], e[1], e[2], 1)) << "mode " << mode << ", white " << c.white;
    }
  }
}

TEST_F(EnvironmentDrawing, BackgroundColoursAreToneMappedAsInGodot){
  for (const Way& way : kWays){
    SCOPED_TRACE(way.name);
    Scene scene;
    Camera cam;
    cam.project(60, 1, 0.1f, 100);
    cam.lookAt(Vec3f(0, 0, 1), Vec3f(0, 0, 0), Vec3f(0, 1, 0));
    scene.setActiveCam(&cam);
    for (const ToneCase& c : kToneCases){
      for (int mode = 0; mode < 4; ++mode){
        Environment env;
        env.enabled = true;
        env.background = Environment::Background::Color;
        env.color = c.color;
        env.backgroundEnergy = c.energy;
        env.toneMapping = (Environment::ToneMapping)mode;
        env.exposure = c.exposure;
        env.white = c.white;
        scene.setEnvironment(env);
        const int* e = c.expected[mode];
        EXPECT_TRUE(isNear(draw(scene, way, 4, 4)[5], e[0], e[1], e[2])) << "mode " << mode << ", white " << c.white;
      }
    }
  }
}

TEST_F(EnvironmentDrawing, FogHidesSurfacesByTheirDistanceAsInGodot){
  //a surface of (0.9, 0.5, 0.2), unlit, 10 away in front of a coloured
  //background, half of which the fog hides: the colours of Godot 4.8's frame
  for (const Way& way : kWays){
    SCOPED_TRACE(way.name);
    Scene scene;
    Camera cam;
    addQuad(scene, cam, 2, 10, "Kd 0.9 0.5 0.2\n");
    Environment env;
    env.enabled = true;
    env.background = Environment::Background::Color;
    env.color = Color(0.9f, 0.4f, 0.6f, 1);
    env.backgroundEnergy = 2;
    env.toneMapping = Environment::ToneMapping::Reinhard;
    env.exposure = 1.5f;
    env.white = 4;
    env.fog = true;
    env.fogDensity = 0.05f;
    env.fogColor = Color(0.2f, 0.6f, 0.9f, 1);
    env.fogSkyAffect = 0.5f;
    EXPECT_NEAR(env.fogAmount(10), 1-std::exp(-0.5f), 1e-6f);
    scene.setEnvironment(env);
    std::vector<Pixel> pixels = draw(scene, way, 65, 65);
    //without lights, the light prepass has black surfaces
    Pixel black = srgbPixel(env.toneMap(linearColor(env.fogColor)*env.fogAmount(10)));
    EXPECT_TRUE(way.prepass ? isNear(pixels[32*65+32], black.r, black.g, black.b) : isNear(pixels[32*65+32], 178, 145, 158));
    EXPECT_TRUE(isNear(pixels[2*65+2], 202, 152, 196));
  }
}

TEST_F(EnvironmentDrawing, TheSkyHasItsColoursAtTheZenithAndTheHorizon){
  Environment env;
  env.enabled = true;
  env.background = Environment::Background::Sky;
  env.sky.top = Color(0.2f, 0.3f, 0.8f, 1);
  env.sky.horizon = Color(0.7f, 0.8f, 0.9f, 1);
  env.sky.groundBottom = Color(0.3f, 0.2f, 0.1f, 1);
  env.sky.groundHorizon = Color(0.6f, 0.5f, 0.4f, 1);
  env.sky.curve = 0.3f;
  env.sky.groundCurve = 0.2f;
  const int size = 33;
  const float half = std::tan(30*3.14159265f/180);
  struct View{
    Vec3f at, up;
    Color middle;
  };
  const View views[] = {{Vec3f(0, 1, 0), Vec3f(0, 0, 1), env.sky.top}, {Vec3f(0, -1, 0), Vec3f(0, 0, 1), env.sky.groundBottom},
    {Vec3f(0, 0, -1), Vec3f(0, 1, 0), env.sky.horizon}, {Vec3f(1, 0, 0), Vec3f(0, 1, 0), env.sky.horizon}};
  for (const Way& way : kWays){
    SCOPED_TRACE(way.name);
    for (const View& view : views){
      Scene scene;
      Camera cam;
      cam.project(60, 1, 0.1f, 100);
      cam.lookAt(Vec3f(0, 0, 0), view.at, view.up);
      scene.setActiveCam(&cam);
      //a sun 20 degrees above the horizon, to the front, that shows a glow
      Light* sun = new Light(Light::Directional, Vec3f(0, std::sin(0.349f), -std::cos(0.349f)));
      sun->setColor(Color(1, 0.9f, 0.6f, 1));
      scene.addLight(sun);
      scene.setEnvironment(env);
      std::vector<Pixel> pixels = draw(scene, way, size, size);
      Pixel middle = srgbPixel(linearColor(view.middle));
      if (view.at.z == 0)
        EXPECT_TRUE(isNear(pixels[size/2*size+size/2], middle.r, middle.g, middle.b)) << view.at.x << " " << view.at.y;
      //every pixel as proceduralSkyLight has it
      Vec3f right = view.at.cross(view.up);
      std::vector<SkySun> suns = skySuns(scene.getLights());
      int wrong = 0;
      for (int y = 0; y < size; ++y){
        for (int x = 0; x < size; ++x){
          Vec3f d = view.at+right*(((x+0.5f)/size*2-1)*half)+view.up*(((y+0.5f)/size*2-1)*half);
          d = d*(1/d.length());
          //the halves needn't meet: the row on the horizon may be either's
          if (std::fabs(d.y) < 0.001f)
            continue;
          Pixel p = srgbPixel(proceduralSkyLight(env.sky, suns, d));
          if (!isNear(pixels[y*size+x], p.r, p.g, p.b))
            ++wrong;
        }
      }
      EXPECT_EQ(wrong, 0) << view.at.x << " " << view.at.y << " " << view.at.z;
    }
  }
}

TEST_F(EnvironmentDrawing, PanoramasAreSeenWhereTheyAre){
  //a panorama of four columns: their middles are at 45, 135, 225 and
  //315 degrees around, 0 towards -z and 90 towards +x, as Godot 4.8 shows it
  std::filesystem::path dir = std::filesystem::temp_directory_path()/"cge_test_drawing";
  std::filesystem::create_directories(dir);
  Image image(3, 64, 32);
  image.allocateData();
  const int colours[4][3] = {{255, 0, 0}, {0, 255, 0}, {0, 0, 255}, {255, 255, 0}};
  for (unsigned y = 0; y < 32; ++y){
    for (unsigned x = 0; x < 64; ++x){
      for (unsigned c = 0; c < 3; ++c)
        image.getData()[(y*64+x)*3+c] = (uint8_t)(y < 4 ? 255 : colours[x/16][c]);
    }
  }
  std::vector<uint8_t> png;
  ASSERT_TRUE(image.encodePng(png));
  {
    std::ofstream out(dir/"panorama.png", std::ios::binary);
    out.write((const char*)png.data(), (std::streamsize)png.size());
  }
  Environment env;
  env.enabled = true;
  env.background = Environment::Background::Panorama;
  env.panorama = (dir/"panorama.png").string();
  Scene scene;
  std::string error;
  ASSERT_TRUE(scene.setEnvironment(env, &error)) << error;
  Camera cam;
  cam.project(30, 1, 0.1f, 100);
  scene.setActiveCam(&cam);
  for (int i = 0; i < 4; ++i){
    float angle = (45+90*i)*3.14159265f/180;
    Vec3f at(std::sin(angle), 0, -std::cos(angle));
    cam.lookAt(Vec3f(0, 0, 0), at, Vec3f(0, 1, 0));
    const int* c = colours[i];
    EXPECT_TRUE(isNear(draw(scene, kWays[0], 9, 9)[40], c[0], c[1], c[2])) << i;
    //the light from there, too
    ASSERT_TRUE(scene.getSkyMap());
    Vec3f light = scene.getSkyMap()->at(at);
    EXPECT_NEAR(light.x, c[0]/255.0f, 0.01f) << i;
    EXPECT_NEAR(light.y, c[1]/255.0f, 0.01f) << i;
    EXPECT_NEAR(light.z, c[2]/255.0f, 0.01f) << i;
  }
  cam.lookAt(Vec3f(0, 0, 0), Vec3f(0, 1, 0), Vec3f(0, 0, 1));
  EXPECT_TRUE(isNear(draw(scene, kWays[0], 9, 9)[40], 255, 255, 255));

  env.panorama = (dir/"missing.png").string();
  EXPECT_FALSE(scene.setEnvironment(env, &error));
  EXPECT_NE(error.find("missing.png"), std::string::npos) << error;
  EXPECT_FALSE(scene.getSkyMap());
  collector_.problems.clear();
  EXPECT_TRUE(isNear(draw(scene, kWays[0], 9, 9)[40], 0, 0, 0));
}

TEST_F(EnvironmentDrawing, WhatIsDrawnAfterwardsIsHiddenBehindTheScene){
  for (const Way& way : kWays){
    SCOPED_TRACE(way.name);
    Scene scene;
    Camera cam;
    addQuad(scene, cam, 0.5f, 3, "Kd 1 0 0\n");
    Environment env;
    env.enabled = true;
    env.background = Environment::Background::Color;
    env.color = Color(0, 0, 1, 1);
    scene.setEnvironment(env);
    //a green quad over the whole view, behind the scene's
    std::vector<Pixel> pixels = draw(scene, way, 33, 33, [&](){
      cam.activate(*ctx_);
      ctx_->setDepth(true, true);
      ctx_->setColor(0, 1, 0);
      ctx_->model().push();
      ctx_->model().translate(0, 0, -1);
      forms_->drawQuad(*ctx_, Vec2f(-5, -5), Vec2f(10, 10));
      ctx_->model().pop();
      ctx_->setColor(1, 1, 1);
      ctx_->setDepth(false, false);
    });
    EXPECT_TRUE(isNear(pixels[16*33+16], way.prepass ? 0 : 255, 0, 0));
    EXPECT_TRUE(isNear(pixels[2*33+2], 0, 255, 0));
  }
}

TEST_F(EnvironmentDrawing, LightBrighterThanWhiteIsKeptForTheToneMapping){
  //a surface that gives off 4 times (1, 0.5, 0.25) (linear), at an exposure of a quarter
  std::unique_ptr<ModelFile> model = ModelFile::load("gltf/quad_emissive.gltf");
  ASSERT_NE(model, nullptr);
  for (const auto& material : model->getMaterials()){
    material->setDiffuse(Color(0, 0, 0, 1));
    material->setEmissive(Color(1, 0.735357f, 0.537099f, 1));
    material->setEmissiveTexture(nullptr);
    material->setEmissiveStrength(4);
  }
  Scene scene;
  scene.addNode(model->getRoot()->clone());
  Vec3f middle = model->getMeshes()[0]->getExtents().getCenter();
  Camera cam;
  cam.project(1, 1, 0.1f, 1000);
  cam.lookAt(middle+Vec3f(0, 0, 10), middle, Vec3f(0, 1, 0));
  scene.setActiveCam(&cam);
  Environment env;
  env.enabled = true;
  env.exposure = 0.25f;
  scene.setEnvironment(env);
  for (bool floats : {true, false}){
    Way way = {"", floats, false};
    EXPECT_TRUE(isNear(draw(scene, way, 4, 4)[5], 255, 188, 137)) << floats;
  }
  //without an environment it is cut off
  scene.setEnvironment(Environment());
  EXPECT_TRUE(isNear(draw(scene, kWays[0], 4, 4)[5], 255, 255, 255));
}

TEST_F(EnvironmentDrawing, LitScenesLookTheSameEveryWay){
  Scene scene;
  Camera cam;
  fillScene(scene, cam, {writeQuadObj("environmentLit", 0, 0, 3, 2, 0)});
  Environment env;
  env.enabled = true;
  env.background = Environment::Background::Color;
  env.color = Color(0.2f, 0.4f, 0.6f, 1);
  env.toneMapping = Environment::ToneMapping::Filmic;
  env.exposure = 1.5f;
  env.white = 3;
  env.fog = true;
  env.fogDensity = 0.1f;
  scene.setEnvironment(env);
  std::vector<Pixel> expected = draw(scene, kWays[0], 30, 20);
  Pixel corner = srgbPixel(env.toneMap(linearColor(env.fogColor)));
  EXPECT_TRUE(isNear(expected[0], corner.r, corner.g, corner.b));
  EXPECT_FALSE(isNear(expected[10*30+15], corner.r, corner.g, corner.b, 10));
  for (const Way& way : kWays){
    SCOPED_TRACE(way.name);
    std::vector<Pixel> pixels = draw(scene, way, 30, 20);
    for (size_t i = 0; i < pixels.size(); ++i)
      EXPECT_TRUE(isNear(pixels[i], expected[i].r, expected[i].g, expected[i].b, 5)) << "pixel " << i;
  }
}

TEST_F(EnvironmentDrawing, SurfacesTakeTheSkysLightByTheirNormal){
  //a sky that is red above and blue below: rough white quads facing up and down
  Environment env;
  env.enabled = true;
  env.background = Environment::Background::Sky;
  env.sky.top = env.sky.horizon = Color(1, 0, 0, 1);
  env.sky.groundBottom = env.sky.groundHorizon = Color(0, 0, 1, 1);
  Scene scene;
  scene.setEnvironment(env);
  ASSERT_TRUE(scene.hasAmbientLight());
  Vec3f up = scene.getAmbientLight().evaluate(Vec3f(0, 1, 0));
  Vec3f side = scene.getAmbientLight().evaluate(Vec3f(1, 0, 0));
  Vec3f down = scene.getAmbientLight().evaluate(Vec3f(0, -1, 0));
  EXPECT_NEAR(up.x, 1, 0.02f);
  EXPECT_NEAR(up.z, 0, 0.02f);
  EXPECT_NEAR(side.x, 0.5f, 0.02f);
  EXPECT_NEAR(side.z, 0.5f, 0.02f);
  EXPECT_NEAR(down.x, 0, 0.02f);
  EXPECT_NEAR(down.z, 1, 0.02f);
  //a quarter of the sky's, the rest the plain sky light; what is reflected is the whole sky's
  scene.setSkyLight(Color(0, 1, 0, 1), 0.4f);
  env.skyShare = 0.25f;
  scene.setEnvironment(env);
  up = scene.getAmbientLight().evaluate(Vec3f(0, 1, 0));
  EXPECT_NEAR(up.x, 0.25f, 0.01f);
  EXPECT_NEAR(up.y, 0.3f, 0.01f);
  ASSERT_TRUE(scene.getReflectedLight());
  EXPECT_NEAR(scene.getReflectedLight()->evaluate(Vec3f(0, 1, 0)).x, 1, 0.02f);
  EXPECT_NEAR(scene.getPlainSkyLight().y, 0.3f, 1e-5f);
  //no share: only the plain light, but still a sky to reflect
  env.skyShare = 0;
  scene.setEnvironment(env);
  EXPECT_FALSE(scene.getSkyMap());
  EXPECT_NEAR(scene.getAmbientLight().evaluate(Vec3f(0, 1, 0)).x, 0, 1e-6f);
  EXPECT_TRUE(scene.getReflectedLight());
  //disabled: as without
  env.enabled = false;
  scene.setEnvironment(env);
  EXPECT_FALSE(scene.getReflectedLight());
  EXPECT_NEAR(scene.getPlainSkyLight().y, 0.4f, 1e-5f);
}

TEST_F(Drawing, BurleysDiffuseLightIsBrighterAtGrazingAngles){
  //the rough white quad seen at 80 degrees from its normal, the light from
  //behind the viewer: by hand, Burley's factor there is
  //(1+1.5*(1-cos 80)^5)^2 for light and view in one direction
  auto draw = [&](Material::DiffuseModel diffuse, float degrees){
    std::unique_ptr<ModelFile> model = ModelFile::load("gltf/quad_lightmap.gltf");
    EXPECT_NE(model, nullptr);
    Material* material = model->getMeshes()[0]->getMaterials()[1];
    material->setDiffuseModel(diffuse);
    material->setAmbient(Color(0, 0, 0, 1));
    material->setMetallic(0);
    material->setRoughness(1);
    auto rt = target(2, 1);
    begin(rt.get());
    viewFromAfar(*ctx_, *device_, 2, 1);
    Vec3f middle = model->getMeshes()[0]->getExtents().getCenter();
    Light light(Light::Directional, Vec3f(0, 0, 1));
    //the light at half, so that nothing is cut off
    light.setColor(Color(0.735357f, 0.735357f, 0.735357f, 1));
    std::vector<Light*> lights = {&light};
    ctx_->setLights(lights);
    ctx_->model().push();
    ctx_->model().translate(middle.x, middle.y, middle.z);
    ctx_->model().rotate(degrees, 0, 1, 0);
    ctx_->model().scale(20, 1, 1);
    ctx_->model().translate(-middle.x, -middle.y, -middle.z);
    model->render(*ctx_);
    ctx_->model().pop();
    end();
    Pixel p = read(rt.get())[0];
    return linearColor(Color(p.r/255.0f, p.g/255.0f, p.b/255.0f, 1)).x;
  };
  const float cosine = std::cos(80*3.14159265f/180);
  const float grazing = std::pow(1-cosine, 5.0f);
  const float burley = (1+1.5f*grazing)*(1+1.5f*grazing);
  //the diffuse parts' difference: the highlights are the same, and Lambert's is less what is reflected (4 %)
  EXPECT_NEAR(draw(Material::DiffuseModel::Burley, 80)-draw(Material::DiffuseModel::Lambert, 80), 0.5f*cosine*(burley-0.96f), 0.01f);
  EXPECT_NEAR(draw(Material::DiffuseModel::Burley, 0)-draw(Material::DiffuseModel::Lambert, 0), 0.5f*0.04f, 0.01f);
}

TEST_F(Drawing, LightPrepassHidesTransparentSurfacesBehindOpaqueOnes){
  //a white opaque quad in front of a larger blue transparent one
  const char* white = "Kd 1 1 1\n";
  const char* blue = "Kd 0 0 1\nd 0.5\n";
  Scene scene;
  Camera cam;
  fillScene(scene, cam, {writeQuadObj("front", 1, 0.5f, 2, 1.5f, 0, white), writeQuadObj("back", 0, 0, 3, 2, -0.5f, blue)});
  LightPrepassRenderer prepass;
  prepass.setScene(scene);
  ASSERT_TRUE(prepass.createResources(*ctx_));
  auto rt = target(30, 20, Format::Depth24);
  ASSERT_TRUE(device_->beginFrame());
  PassDesc output;
  output.target = rt.get();
  prepass.render(*ctx_, output);
  device_->endFrame();
  prepass.releaseResources(*ctx_);
  std::vector<Pixel> pixels = read(rt.get());

  //the opaque quad alone, drawn forward
  Scene opaqueOnly;
  Camera cam2;
  fillScene(opaqueOnly, cam2, {writeQuadObj("front2", 1, 0.5f, 2, 1.5f, 0, white)});
  ForwardRenderer forward;
  forward.setScene(opaqueOnly);
  auto reference = target(30, 20, Format::Depth24);
  ASSERT_TRUE(device_->beginFrame());
  output.target = reference.get();
  forward.render(*ctx_, output);
  device_->endFrame();
  std::vector<Pixel> expected = read(reference.get());

  //the centre: the opaque quad, not blended with the blue one behind it
  const Pixel& centre = pixels[10*30+15];
  const Pixel& opaque = expected[10*30+15];
  EXPECT_GT(opaque.r, 20);
  EXPECT_TRUE(isNear(centre, opaque.r, opaque.g, opaque.b, 4));
  //beside it: only the blue quad, blended over black
  const Pixel& beside = pixels[10*30+8];
  EXPECT_LT(beside.r, 3);
  EXPECT_GT(beside.b, 20);
  EXPECT_LT(beside.b, 140);
}


namespace{

//! a camera 10 above the origin looking down (-z), +y up on the screen, seeing 11.5 x 11.5 of the floor
void topCamera(Camera& cam){
  cam.project(60, 1, 0.5f, 50);
  cam.lookAt(Vec3f(0, 0, 10), Vec3f(0, 0, 0), Vec3f(0, 1, 0));
}

//! the pixel of a size x size target where topCamera sees the point (x, y) of the floor (z 0)
int floorPixel(float x, float y, int size){
  float half = 10*std::tan(30*3.14159265f/180);
  int px = (int)((x/half*0.5f + 0.5f)*size);
  int py = (int)((y/half*0.5f + 0.5f)*size);
  return py*size + px;
}

}

//! the floor (z 0, white, without ambient light) and casters lit by a light with its shadows, seen by topCamera
class ShadowDrawing : public Drawing{
protected:
  static const int kSize = 64;

  std::vector<Pixel> drawShadows(Light& light, const std::function<void(DrawContext&)>& casters){
    std::vector<Pixel> pixels;
    if (!floor_){
      floorMesh_ = std::make_unique<Mesh>();
      EXPECT_TRUE(floorMesh_->loadFromFile(writeQuadObj("floor", -6, -6, 6, 6, 0, "Kd 1 1 1\nKa 0 0 0\nKs 0 0 0\n")));
      EXPECT_TRUE(floorMesh_->buildBuffers(*device_));
      floor_ = std::make_unique<Model>(floorMesh_.get());
    }
    if (!shadowsReady_){
      EXPECT_TRUE(shadows_.createResources(*ctx_));
      shadowsReady_ = true;
    }
    Camera cam;
    topCamera(cam);
    auto rt = target(kSize, kSize, Format::Depth24);
    light.setCastShadows(true);
    std::vector<Light*> lights = {&light};
    auto drawAll = [&](DrawContext& ctx){
      floor_->render(ctx, Mesh::DRAW_ALL);
      ctx.resetMaterial();
      casters(ctx);
    };
    EXPECT_TRUE(device_->beginFrame());
    shadows_.render(*ctx_, lights, cam, drawAll);
    EXPECT_TRUE(ctx_->hasShadows());
    PassDesc pass;
    pass.target = rt.get();
    pass.clearColor = {0, 0, 0, 1};
    EXPECT_TRUE(device_->beginPass(pass));
    cam.activate(*ctx_);
    ctx_->setDepth(true, true);
    ctx_->setLights(lights);
    drawAll(*ctx_);
    ctx_->clearLights();
    ctx_->clearShadows();
    ctx_->resetMaterial();
    ctx_->setDepth(false, false);
    device_->endPass();
    device_->endFrame();
    return read(rt.get());
  }

  void TearDown() override{
    if (ctx_)
      shadows_.releaseResources(*ctx_);
    box_.reset();
    floor_.reset();
    floorMesh_.reset();
    Drawing::TearDown();
  }

  //! a 1 x 1 x 1 box on the floor at the origin
  void drawBox(DrawContext& ctx){
    if (!box_)
      box_ = Forms::createBox(*device_, 1, 1, 1);
    ctx.model().push();
    ctx.model().translate(0, 0, 1);
    Forms::drawShape(ctx, *box_);
    ctx.model().pop();
  }

  ShadowMaps shadows_;
  bool shadowsReady_ = false;
  std::unique_ptr<Mesh> floorMesh_;
  std::unique_ptr<Model> floor_;
  std::unique_ptr<Forms::Shape> box_;
};

TEST_F(ShadowDrawing, SpotLightsCastShadows){
  //a spot light up and to the right shines on a box (z 0.5 to 1.5): its
  //top's shadow falls on the floor from x -1.57 to -0.14, y -0.71 to 0.71
  Light spot(Vec3f(2, 0, 5), Vec3f(-2, 0, -5), 50);
  spot.setAttenuation(0);
  std::vector<Pixel> pixels = drawShadows(spot, [&](DrawContext& ctx){drawBox(ctx);});
  if (!ctx_)
    return;
  const Pixel& shadow = pixels[floorPixel(-0.9f, 0, kSize)];
  EXPECT_LT(shadow.r, 10);
  //beside it and beyond it lit, by the light's cosine (0.84 there)
  for (Vec3f p : {Vec3f(1.5f, 0, 0), Vec3f(-0.9f, 1.5f, 0), Vec3f(-2.5f, 0, 0)})
    EXPECT_GT(pixels[floorPixel(p.x, p.y, kSize)].r, 150) << p.x << ", " << p.y;
}

TEST_F(ShadowDrawing, DirectionalLightsCastShadows){
  //the light comes from (2.5, 0, 3.5): the box's top's shadow falls from x -1.57 to -0.57
  Light sun(Light::Directional, Vec3f(2.5f, 0, 3.5f));
  std::vector<Pixel> pixels = drawShadows(sun, [&](DrawContext& ctx){drawBox(ctx);});
  if (!ctx_)
    return;
  EXPECT_LT(pixels[floorPixel(-1.1f, 0, kSize)].r, 10);
  for (Vec3f p : {Vec3f(1.5f, 0, 0), Vec3f(-1.1f, 1.5f, 0), Vec3f(-2.2f, 0, 0)})
    EXPECT_GT(pixels[floorPixel(p.x, p.y, kSize)].r, 150) << p.x << ", " << p.y;
  //three cascades by default; the floor is in the second
  const ShadowData& data = shadows_.getData();
  ASSERT_EQ(data.lights.size(), 1u);
  EXPECT_EQ(data.lights[0].kind, LightShadow::Cascades);
  EXPECT_EQ(data.lights[0].viewCount, 3);
}

TEST_F(ShadowDrawing, PointLightsCastShadowsInEveryDirection){
  //a point light beside the box at its height: the shadow falls along -x
  //(the -x cube face); a second box at (2, 2) shadows the floor beyond it
  //along +y (the +y face)
  Light point(Light::Point, Vec3f(2, 0, 1));
  point.setAttenuation(0);
  std::vector<Pixel> pixels = drawShadows(point, [&](DrawContext& ctx){
    drawBox(ctx);
    ctx.model().push();
    ctx.model().translate(2, 2, 0);
    drawBox(ctx);
    ctx.model().pop();
  });
  if (!ctx_)
    return;
  EXPECT_EQ(shadows_.getData().lights[0].kind, LightShadow::Cube);
  //behind the first box: shadowed; the floor towards +x is lit
  EXPECT_LT(pixels[floorPixel(-1.5f, 0, kSize)].r, 10);
  EXPECT_GT(pixels[floorPixel(3.5f, 0, kSize)].r, 20);
  //the second box (at y 1.5 to 2.5) shadows the floor beyond it in +y
  EXPECT_LT(pixels[floorPixel(2.6f, 3.5f, kSize)].r, 10);
  EXPECT_GT(pixels[floorPixel(3.5f, -1.5f, kSize)].r, 20);
}

TEST_F(ShadowDrawing, ShadowEdgesAreFiltered){
  //small tiles and four lookups per axis: the shadow's edge (x -1.57) goes
  //from dark to lit over a few pixels instead of at once
  Light spot(Vec3f(2, 0, 5), Vec3f(-2, 0, -5), 50);
  spot.setAttenuation(0);
  shadows_.getSettings().spotSize = 64;
  shadows_.getSettings().minSize = 64;
  shadows_.getSettings().filter = 4;
  std::vector<Pixel> pixels = drawShadows(spot, [&](DrawContext& ctx){drawBox(ctx);});
  if (!ctx_)
    return;
  int lit = pixels[floorPixel(-2.5f, 0, kSize)].r;
  EXPECT_GT(lit, 150);
  EXPECT_LT(pixels[floorPixel(-0.9f, 0, kSize)].r, 30);
  int between = 0;
  int last = -1;
  for (int px = floorPixel(-0.9f, 0, kSize); px >= floorPixel(-2.5f, 0, kSize); --px){
    int value = pixels[px].r;
    if (value > lit*0.15f && value < lit*0.85f)
      ++between;
    //it grows towards the light's side (where lit, the light's cosine falls a little)
    EXPECT_GE(value+8, last);
    last = value;
  }
  EXPECT_GE(between, 2);
}

TEST_F(ShadowDrawing, AlphaMasksCastShadowsWithHoles){
  //quad_mask's opaque left half and clear right half, made 4 x 2 and
  //lifted to z 1, under light from (1, 0, 1): the opaque half's shadow
  //falls from x -3 to -1; light goes through the clear half onto -1 to 1
  std::unique_ptr<ModelFile> mask = ModelFile::load("gltf/quad_mask.gltf");
  ASSERT_NE(mask, nullptr);
  Light sun(Light::Directional, Vec3f(1, 0, 1));
  std::vector<Pixel> pixels = drawShadows(sun, [&](DrawContext& ctx){
    ctx.model().push();
    ctx.model().translate(-2, -1, 1);
    ctx.model().scale(2, 2, 1);
    mask->render(ctx);
    ctx.model().pop();
  });
  if (!ctx_)
    return;
  //x -2.5 isn't hidden by the quad from the camera
  EXPECT_LT(pixels[floorPixel(-2.5f, 0, kSize)].r, 10);
  //seen and lit through the hole
  EXPECT_GT(pixels[floorPixel(0.5f, 0, kSize)].r, 120);
}

TEST_F(ShadowDrawing, NodesThatDontCastShadowsLeaveThemOut){
  std::unique_ptr<ModelFile> mask = ModelFile::load("gltf/quad_mask.gltf");
  ASSERT_NE(mask, nullptr);
  mask->getRoot()->setCastShadows(false);
  Light sun(Light::Directional, Vec3f(1, 0, 1));
  std::vector<Pixel> pixels = drawShadows(sun, [&](DrawContext& ctx){
    ctx.model().push();
    ctx.model().translate(-2, -1, 1);
    ctx.model().scale(2, 2, 1);
    mask->render(ctx);
    ctx.model().pop();
  });
  if (!ctx_)
    return;
  EXPECT_GT(pixels[floorPixel(-2.5f, 0, kSize)].r, 120);
}

TEST_F(ShadowDrawing, LightmappedCastersWithShadowMasksLeaveTheShadowMapsOfLightsWithBakedShadows){
  //as AlphaMasksCastShadowsWithHoles, with the lightmapped quad: its shadow
  //is in its shadow mask, so the real-time shadows leave it out for a mixed
  //light with a channel, not for one without, nor without the mask
  std::unique_ptr<ModelFile> quadFile = ModelFile::load("gltf/quad_lightmap.gltf");
  ASSERT_NE(quadFile, nullptr);
  Model* quad = dynamic_cast<Model*>(quadFile->findNode("lightmapped"));
  ASSERT_NE(quad, nullptr);
  std::vector<Vec3f> light = {Vec3f(0.5f, 0.5f, 0.5f), Vec3f(0.5f, 0.5f, 0.5f)};
  quad->setLightmap(std::make_shared<MaterialTexture>(encodeRgbmImage(light, 2, 1), "lightmap"));
  std::unique_ptr<Image> maskImage(new Image(4, 1, 1));
  maskImage->allocateData();
  for (int c = 0; c < 4; ++c)
    maskImage->getData()[c] = 255;
  std::shared_ptr<MaterialTexture> mask = std::make_shared<MaterialTexture>(std::move(maskImage), "mask");
  shadows_.setUseShadowMasks(true);
  auto shadowAt = [&](int channel, bool masked){
    quad->setShadowMask(masked ? mask : nullptr);
    Light sun(Light::Directional, Vec3f(1, 0, 1));
    sun.setMobility(Light::Mixed);
    sun.setShadowMaskChannel(channel);
    std::vector<Pixel> pixels = drawShadows(sun, [&](DrawContext& ctx){
      ctx.model().push();
      ctx.model().translate(-2, -1, 1);
      ctx.model().scale(2, 2, 1);
      quadFile->render(ctx);
      ctx.model().pop();
    });
    return pixels.empty() ? 0 : (int)pixels[floorPixel(-2.5f, 0, kSize)].r;
  };
  int baked = shadowAt(0, true);
  if (!ctx_)
    return;
  EXPECT_GT(baked, 120);
  EXPECT_LT(shadowAt(-1, true), 10);
  EXPECT_LT(shadowAt(0, false), 10);
  //without shadow masks (the light prepass) it casts its shadow
  shadows_.setUseShadowMasks(false);
  EXPECT_LT(shadowAt(0, true), 10);
}

TEST_F(Drawing, ForwardAndLightPrepassShadowTheSame){
  //a floor and a quad over it, lit by a spot light that casts shadows
  //(without ambient light, which the prepass leaves out)
  Scene scene;
  Camera cam;
  const char* white = "Kd 1 1 1\nKa 0 0 0\nKs 0 0 0\n";
  for (std::string obj : {writeQuadObj("floor", -6, -6, 6, 6, 0, white), writeQuadObj("roof", -1, -1, 1, 1, 1, white)}){
    Mesh* mesh = new Mesh();
    ASSERT_TRUE(mesh->loadFromFile(obj));
    ASSERT_TRUE(mesh->buildBuffers(*device_));
    scene.addMesh(mesh);
    scene.addModel(new Model(mesh));
  }
  Light* light = new Light(Vec3f(1, 0.5f, 4), Vec3f(-1, -0.5f, -4), 50);
  light->setAttenuation(0.02f);
  light->setCastShadows(true);
  scene.addLight(light);
  topCamera(cam);
  scene.setActiveCam(&cam);
  ForwardRenderer forward;
  forward.setScene(scene);
  ASSERT_TRUE(forward.createResources(*ctx_));
  LightPrepassRenderer prepass;
  prepass.setScene(scene);
  ASSERT_TRUE(prepass.createResources(*ctx_));

  auto forwardTarget = target(40, 40, Format::Depth24);
  auto prepassTarget = target(40, 40, Format::Depth24);
  ASSERT_TRUE(device_->beginFrame());
  PassDesc output;
  output.target = forwardTarget.get();
  forward.render(*ctx_, output);
  EXPECT_FALSE(ctx_->hasShadows());
  output.target = prepassTarget.get();
  prepass.render(*ctx_, output);
  device_->endFrame();
  prepass.releaseResources(*ctx_);
  forward.releaseResources(*ctx_);

  std::vector<Pixel> forwardPixels = read(forwardTarget.get());
  std::vector<Pixel> prepassPixels = read(prepassTarget.get());
  //the same but at a few pixels of the shadow's edge, where the prepass'
  //position (from the depth) differs a little
  int dark = 0;
  int different = 0;
  for (size_t i = 0; i < forwardPixels.size(); ++i){
    const Pixel& p = forwardPixels[i];
    if (!isNear(prepassPixels[i], p.r, p.g, p.b, 4))
      ++different;
    if (p.r < 10)
      ++dark;
  }
  EXPECT_LE(different, 3);
  //the roof's shadow beside it (the roof hides the rest), and outside the light's cone
  EXPECT_GT(dark, 8);
  EXPECT_LT(forwardPixels[floorPixel(-1.4f, -0.3f, 40)].r, 10);
  EXPECT_LT(prepassPixels[floorPixel(-1.4f, -0.3f, 40)].r, 10);
  EXPECT_GT(forwardPixels[floorPixel(-1.4f, 2.5f, 40)].r, 100);
}

TEST_F(Drawing, ScreenTextDrawsItsTextsInTheirColours){
  //the font is the asset fonts/LiberationMono-Regular.ttf of the engine's folder
  ScreenText text;
  SpriteBatch batch(*ctx_);
  //"A" in red for one frame at (2, 2), "B" in green at (20, 2) for two seconds
  text.setColor(1, 0, 0);
  text.print(2, 2, "A", 0);
  text.setColor(0, 1, 0);
  text.print(20, 2, "B", 0, 2.0f);
  auto rt = target(40, 20);
  std::string root = Assets::getRoot();
  Assets::setRoot(CGE_TEST_ENGINE_DIR);
  begin(rt.get());
  //the virtual screen with y down
  ctx_->setProjection(device_->ortho(0, 40, 20, 0, -10, 10));
  text.render(batch, 20, 0.5);
  batch.flush();
  end();
  Assets::setRoot(root);
  std::vector<Pixel> pixels = read(rt.get());
  //each text's cell is 16 units high from its position (y up), the characters about 10 units wide
  int red = 0, green = 0;
  for (int y = 0; y < 20; ++y){
    for (int x = 0; x < 40; ++x){
      const Pixel& p = pixels[y*40+x];
      EXPECT_EQ(p.b, 0) << x << "," << y;
      if (p.r > 128){
        ++red;
        EXPECT_TRUE(x >= 2 && x < 12 && y >= 0 && y < 18) << x << "," << y;
      }
      if (p.g > 128){
        ++green;
        EXPECT_TRUE(x >= 20 && x < 30 && y >= 0 && y < 18) << x << "," << y;
      }
    }
  }
  EXPECT_GT(red, 10);
  EXPECT_GT(green, 10);
  //the red text was shown for its frame, the green one stays
  EXPECT_FALSE(text.isEmpty());
  begin(rt.get());
  ctx_->setProjection(device_->ortho(0, 40, 20, 0, -10, 10));
  text.render(batch, 20, 0.5);
  batch.flush();
  end();
  pixels = read(rt.get());
  red = green = 0;
  for (const Pixel& p : pixels){
    red += p.r > 128;
    green += p.g > 128;
  }
  EXPECT_EQ(red, 0);
  EXPECT_GT(green, 10);
  text.clear();
  EXPECT_TRUE(text.isEmpty());
  //the fonts go before the device
  text.releaseFonts();
}

#endif
