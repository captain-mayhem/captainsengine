#include <gtest/gtest.h>

#include <cmath>
#include <cstdlib>
#include <memory>
#include <vector>

#include <math/matrix.h>
#include <renderer/drawcontext.h>
#include <renderer/flyups.h>
#include <renderer/glow.h>
#include <renderer/renderdevice.h>
#include <renderer/screenshake.h>
#include <renderer/spritebatch.h>

#include "testwindow.h"

using namespace CGE;
using namespace CGE::Gfx;

// The effects for a game's feel: ScreenShake, FlyUps, and the Glow, whose
// pictures are drawn into render targets on a hidden window and read back.

TEST(ScreenShake, StillWithoutTrauma){
  ScreenShake shake;
  shake.update(0.5f);
  EXPECT_FALSE(shake.isShaking());
  EXPECT_EQ(shake.getOffset().x, 0);
  EXPECT_EQ(shake.getOffset().y, 0);
  EXPECT_EQ(shake.getAngle(), 0);
}

TEST(ScreenShake, TraumaAddsUpToOneAndDecays){
  ScreenShake shake;
  shake.getSettings().decay = 2;
  shake.add(0.7f);
  shake.add(0.7f);
  EXPECT_FLOAT_EQ(shake.getTrauma(), 1);
  shake.update(0.25f);
  EXPECT_FLOAT_EQ(shake.getTrauma(), 0.5f);
  shake.update(1);
  EXPECT_FALSE(shake.isShaking());
  EXPECT_EQ(shake.getOffset().x, 0);
}

TEST(ScreenShake, OffsetStaysWithinTheLimit){
  ScreenShake shake(7);
  ScreenShakeSettings& s = shake.getSettings();
  s.maxOffset = 10;
  s.maxAngle = 3;
  s.decay = 0;
  shake.add(0.5f);
  //the trauma squared: a quarter of the limits
  float largest = 0;
  for (int i = 0; i < 500; ++i){
    shake.update(0.01f);
    EXPECT_LE(std::fabs(shake.getOffset().x), 2.5f + 1e-4f);
    EXPECT_LE(std::fabs(shake.getOffset().y), 2.5f + 1e-4f);
    EXPECT_LE(std::fabs(shake.getAngle()), 0.75f + 1e-4f);
    largest = (std::max)(largest, std::fabs(shake.getOffset().x));
  }
  //and it does move
  EXPECT_GT(largest, 1.0f);
}

TEST(ScreenShake, NoiseIsSmoothAndRepeatable){
  for (float t = 0; t < 20; t += 0.05f){
    const float a = ScreenShake::noise(3, 0, t);
    EXPECT_GE(a, -1.0f);
    EXPECT_LE(a, 1.0f);
    EXPECT_EQ(a, ScreenShake::noise(3, 0, t));
    //no jumps between near times
    EXPECT_LT(std::fabs(ScreenShake::noise(3, 0, t + 0.01f) - a), 0.05f);
  }
  //other seeds and channels move differently
  int differs = 0;
  for (int i = 0; i < 10; ++i){
    if (ScreenShake::noise(3, 0, i + 0.5f) != ScreenShake::noise(4, 0, i + 0.5f))
      ++differs;
    if (ScreenShake::noise(3, 0, i + 0.5f) != ScreenShake::noise(3, 1, i + 0.5f))
      ++differs;
  }
  EXPECT_EQ(differs, 20);
}

TEST(FlyUps, RiseFadeAndGo){
  FlyUps flyups;
  FlyUpSettings& s = flyups.getSettings();
  s.life = 1;
  s.rise = 100;
  s.pop = 0.5f;
  s.popTime = 0.2f;
  s.fadeFrom = 0.5f;
  flyups.add("+10", Vec2f(50, 200));
  ASSERT_EQ(flyups.getCount(), 1);
  FlyUps::Look look = flyups.getLook(flyups.getItems()[0]);
  EXPECT_FLOAT_EQ(look.position.y, 200);
  EXPECT_FLOAT_EQ(look.scale, 1.5f);
  EXPECT_FLOAT_EQ(look.alpha, 1);

  flyups.update(0.5f);
  look = flyups.getLook(flyups.getItems()[0]);
  //eased: three quarters of the way up at half its life
  EXPECT_FLOAT_EQ(look.position.x, 50);
  EXPECT_FLOAT_EQ(look.position.y, 125);
  EXPECT_FLOAT_EQ(look.scale, 1);
  EXPECT_FLOAT_EQ(look.alpha, 1);

  flyups.update(0.25f);
  look = flyups.getLook(flyups.getItems()[0]);
  EXPECT_NEAR(look.alpha, 0.5f, 1e-5f);

  flyups.update(0.25f);
  EXPECT_EQ(flyups.getCount(), 0);
}

TEST(FlyUps, SpacingKeepsNewOnesApart){
  FlyUps flyups;
  flyups.getSettings().spacing = 30;
  flyups.add("a", Vec2f(100, 100));
  flyups.add("b", Vec2f(110, 105));
  flyups.add("c", Vec2f(300, 100));
  ASSERT_EQ(flyups.getCount(), 3);
  EXPECT_FLOAT_EQ(flyups.getItems()[1].start.y, 70);
  EXPECT_FLOAT_EQ(flyups.getItems()[2].start.y, 100);
  //one that has popped no longer pushes
  flyups.update(0.5f);
  flyups.add("d", Vec2f(100, 100));
  EXPECT_FLOAT_EQ(flyups.getItems()[3].start.y, 100);
}

#if defined(CGE_TEST_WINDOW)

namespace{

using TestEnv::TestWindow;

struct Pixel{
  uint8_t r, g, b, a;
};

const int W = 64;
const int H = 48;

//! a picture of 64x48 drawn into the glow's picture target, and the glow
//! applied into an output target of the same size
class GlowPixels : public ::testing::Test{
protected:
  void SetUp() override{
    device_ = RenderDevice::create("OpenGL");
    ASSERT_NE(device_, nullptr);
    DeviceDesc desc;
    if (!window_.create(*device_, desc))
      GTEST_SKIP() << "no window";
    if (!device_->init(window_.native(), desc))
      GTEST_SKIP() << "no OpenGL 3.3 core-profile driver";
    ctx_ = std::make_unique<DrawContext>(*device_);
    batch_ = std::make_unique<SpriteBatch>(*ctx_);
    glow_ = std::make_unique<Glow>(*device_);
    ASSERT_TRUE(glow_->isValid());
    RenderTargetDesc rt;
    rt.width = W;
    rt.height = H;
    rt.depthFormat = Format::Undefined;
    output_ = device_->createRenderTarget(rt);
  }

  void TearDown() override{
    output_.reset();
    glow_.reset();
    batch_.reset();
    ctx_.reset();
  }

  //! a black picture with a square of the colour in its middle, with the
  //! glow, read back (rows from the top down)
  std::vector<Pixel> square(const Color& color, int size = 4){
    EXPECT_TRUE(device_->beginFrame());
    PassDesc pass;
    pass.target = glow_->getPictureTarget(W, H);
    EXPECT_NE(pass.target, nullptr);
    pass.clearColor = {0, 0, 0, 1};
    EXPECT_TRUE(device_->beginPass(pass));
    ctx_->setProjection(device_->ortho(0, (float)W, (float)H, 0, -10, 10));
    ctx_->setView(Matrix(Matrix::Identity));
    batch_->draw(nullptr, (W - size)/2.0f, (H - size)/2.0f, (float)size, (float)size, TexRect(), color);
    batch_->flush();
    device_->endPass();
    PassDesc out;
    out.target = output_.get();
    out.clearColor = {0, 0, 1, 1};
    EXPECT_TRUE(glow_->apply(*ctx_, out));
    device_->endPass();
    device_->endFrame();
    std::vector<Pixel> bottomUp(W*H);
    EXPECT_TRUE(device_->readPixels(output_.get(), 0, {0, 0, W, H}, bottomUp.data()));
    std::vector<Pixel> pixels(bottomUp.size());
    for (int y = 0; y < H; ++y){
      for (int x = 0; x < W; ++x)
        pixels[y*W+x] = bottomUp[(H-1-y)*W+x];
    }
    return pixels;
  }

  static const Pixel& at(const std::vector<Pixel>& pixels, int x, int y){
    return pixels[y*W+x];
  }

  //declared first, so the device goes before the window
  TestWindow window_;
  std::unique_ptr<RenderDevice> device_;
  std::unique_ptr<DrawContext> ctx_;
  std::unique_ptr<SpriteBatch> batch_;
  std::unique_ptr<Glow> glow_;
  std::unique_ptr<RenderTarget> output_;
};

}

TEST_F(GlowPixels, BrightPartsShineAround){
  std::vector<Pixel> p = square(Color(1, 1, 1, 1), 8);
  //the square stays white, the output's clear colour is covered
  EXPECT_EQ(at(p, W/2, H/2).r, 255);
  EXPECT_EQ(at(p, 0, 0).b, at(p, 0, 0).r);
  //around it the glow, less with the distance
  const int nearby = at(p, W/2 + 6, H/2).r;
  const int farther = at(p, W/2 + 14, H/2).r;
  EXPECT_GT(nearby, 20);
  EXPECT_GT(nearby, farther);
  EXPECT_LT(at(p, 0, 0).r, nearby);
}

TEST_F(GlowPixels, DarkPartsDontGlow){
  //below the threshold and its knee
  glow_->getSettings().threshold = 0.75f;
  glow_->getSettings().knee = 0.25f;
  std::vector<Pixel> p = square(Color(0.4f, 0.4f, 0.4f, 1), 8);
  EXPECT_NEAR(at(p, W/2, H/2).r, 102, 2);
  EXPECT_EQ(at(p, W/2 + 7, H/2).r, 0);
}

TEST_F(GlowPixels, NoStrengthIsThePicture){
  glow_->getSettings().strength = 0;
  std::vector<Pixel> p = square(Color(1, 0.5f, 0, 1));
  EXPECT_EQ(at(p, W/2, H/2).r, 255);
  EXPECT_NEAR(at(p, W/2, H/2).g, 128, 1);
  EXPECT_EQ(at(p, W/2 + 4, H/2).r, 0);
  EXPECT_EQ(at(p, 0, 0).b, 0);
}

TEST_F(GlowPixels, FollowsTheSizeAndTheLevels){
  glow_->getSettings().levels = 2;
  std::vector<Pixel> p = square(Color(1, 1, 1, 1), 8);
  EXPECT_GT(at(p, W/2 + 6, H/2).r, 20);
  //two levels don't reach far
  EXPECT_EQ(at(p, 2, 2).r, 0);
  //a larger target is made again
  RenderTarget* larger = glow_->getPictureTarget(W*2, H);
  ASSERT_NE(larger, nullptr);
  EXPECT_EQ(larger->getDesc().width, W*2);
  EXPECT_EQ(glow_->getPictureTarget(W*2, H), larger);
}

#endif
