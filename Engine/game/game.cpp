#include "game.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <vector>

#if !defined(ANDROID)
#include <filesystem>
#endif

#include "../image/image.h"
#include "../io/Tracing.h"
#include "../platform/assets.h"
#include "../renderer/drawcontext.h"
#include "../renderer/renderdevice.h"
#include "../renderer/scenenode.h"
#include "../renderer/spritebatch.h"
#include "../renderpass/Forward.h"

namespace CGE{

TR_CHANNEL(CGE_Game);

namespace{

bool failed(std::string* error, const std::string& reason){
  if (error)
    *error = reason;
  return false;
}

bool endsWith(const std::string& text, const std::string& end){
  if (text.size() < end.size())
    return false;
  for (size_t i = 0; i < end.size(); ++i){
    if (tolower((unsigned char)text[text.size()-end.size()+i]) != end[i])
      return false;
  }
  return true;
}

}

Game::Game() : mHasProjectFile(false), mOpen(false), mLevel(new Level()), mTime(0), mPhysicsSteps(0), mSeed(0), mScripts(mInput, mPhysics, mSounds), mRenderer(new ForwardRenderer()), mResources(false){
  setOutput(nullptr);
}

Game::~Game(){
  close();
}

void Game::setOutput(const GameScripts::Output& output){
  mScripts.setOutput(output);
  auto warn = [output](const std::string& text){
    TR_USE(CGE_Game);
    if (output)
      output(GameScripts::Message::Warning, text);
    else
      TR_WARN("%s", text.c_str());
  };
  mPhysics.setWarnings(warn);
  mSounds.setWarnings(warn);
}

bool Game::open(const std::string& source, std::string* error){
  close();
  mOldRoot = Assets::getRoot();
  mOpen = true;
  std::string path = source;
#if !defined(ANDROID)
  //the program's own paths are relative to the working directory, not to the assets' root
  std::error_code ec;
  if (!path.empty() && std::filesystem::exists(path, ec)){
    if (endsWith(path, ProjectSettings::FILE_NAME) && !std::filesystem::is_directory(path, ec))
      path = std::filesystem::absolute(path, ec).parent_path().string();
    else
      path = std::filesystem::absolute(path, ec).string();
  }
  bool folder = !path.empty() && std::filesystem::is_directory(path, ec);
#else
  bool folder = false;
#endif
  if (folder)
    Assets::setRoot(path);
  else if (!path.empty()){
    if (!endsWith(path, ".zip") || !Assets::mount(path)){
      close();
      return failed(error, source+" is neither a project's folder nor a zip of one");
    }
    mArchive = path;
  }
  mHasProjectFile = Assets::exists(ProjectSettings::FILE_NAME);
  std::string reason;
  if (mHasProjectFile && !mSettings.load(ProjectSettings::FILE_NAME, &reason)){
    close();
    return failed(error, reason);
  }
  mInput.setActions(mSettings.actions);
  ProjectSettings::Picture picture = mSettings.window.fit(mSettings.window.width, mSettings.window.height);
  mInput.setViewSize(picture.viewWidth, picture.viewHeight);
  mScripts.open(mSeed);
  return true;
}

void Game::stop(){
  mScripts.stop();
  mSounds.stop();
  mPhysics.stop();
  //not only cleared: a level keeps the model files it read
  mLevel.reset(new Level());
  mLevelFile.clear();
  mTime = 0;
  mPhysicsSteps = 0;
}

void Game::close(){
  stop();
  mScripts.close();
  mInput.setActions({});
  mInput.setMouseMode(GameInput::MouseMode::Visible);
  mSettings = ProjectSettings();
  mHasProjectFile = false;
  if (!mOpen)
    return;
  if (!mArchive.empty())
    Assets::unmount(mArchive);
  mArchive.clear();
  Assets::setRoot(mOldRoot);
  mOpen = false;
}

bool Game::start(const std::string& level, std::string* error){
  TR_USE(CGE_Game);
  std::string file = level.empty() ? mSettings.mainLevel : level;
  if (file.empty())
    return failed(error, mHasProjectFile ? "the project names no main level" : std::string("there is no ")+ProjectSettings::FILE_NAME+" that names a main level");
  //a level that can't be read leaves the one before running
  std::unique_ptr<Level> next(new Level());
  std::string reason;
  if (!next->load(file, &reason))
    return failed(error, "cannot start the level "+file+": "+reason);
  stop();
  mLevel = std::move(next);
  if (!mLevel->getEnvironment().enabled)
    mLevel->setEnvironment(mSettings.environment);
  mLevelFile = file;
  mLevel->updateLights();
  mLevel->getScene().setActiveCam(&mCamera);
  if (!mLevel->getStartCamera())
    TR_WARN("The level %s has no camera: it is seen from above its origin", file.c_str());
  mPhysics.start(*mLevel, mSettings.gravity);
  mSounds.start(*mLevel);
  mScripts.start(*mLevel, file);
  mLevel->updateLights();
  mSounds.update();
  return true;
}

void Game::advance(double dt){
  if (dt <= 0)
    return;
  mTime += dt;
  GameEvent event;
  while (mInput.nextEvent(event))
    mScripts.event(event);
  //the steps due by now, counted from the start, so they don't drift from the time;
  //a step that is due but for the rounding of the times added up is due
  long long due = (long long)std::floor(mTime*mSettings.physicsRate+1e-6);
  while (mPhysicsSteps < due){
    ++mPhysicsSteps;
    physicsProcess(1.0/mSettings.physicsRate);
  }
  process(dt);
  std::string next = mScripts.getNextLevel();
  std::string error;
  if (!next.empty() && !mScripts.isQuitting() && !start(next, &error)){
    TR_USE(CGE_Game);
    TR_ERROR("%s", error.c_str());
    mScripts.forgetNextLevel();
  }
}

void Game::physicsProcess(double dt){
  //what the frame's functions moved is there for this step's rays
  mPhysics.update();
  mScripts.physicsProcess(dt);
  mPhysics.step(dt);
  mScripts.areaEvents();
  mInput.endPhysicsStep();
}

void Game::process(double dt){
  mSounds.advance(dt);
  mScripts.soundEvents();
  mScripts.process(dt);
  mInput.endFrame();
  //the lights follow their nodes
  mLevel->updateLights();
  mSounds.update();
}

bool Game::createResources(Gfx::DrawContext& ctx){
  if (!mResources)
    mResources = mRenderer->createResources(ctx);
  return mResources;
}

void Game::releaseResources(Gfx::DrawContext& ctx){
  mTarget = Target();
  mPicture = Target();
  mBatch.reset();
  mSampler.reset();
  if (mResources)
    mRenderer->releaseResources(ctx);
  mResources = false;
}

void Game::render(Gfx::DrawContext& ctx, const Gfx::PassDesc& output, int width, int height){
  const ProjectSettings::Picture picture = mSettings.window.fit(width, height);
  mInput.setViewSize(picture.viewWidth, picture.viewHeight);
  if (picture.width == width && picture.height == height && picture.renderWidth == width && picture.renderHeight == height)
    return renderLevel(ctx, output, width, height);
  Gfx::RenderDevice& device = ctx.getDevice();
  if (!makeTarget(device, picture.renderWidth, picture.renderHeight, mPicture))
    return renderLevel(ctx, output, width, height);
  if (!mSampler){
    //the base size's pixels stay sharp, as in Godot
    Gfx::SamplerDesc desc;
    desc.minFilter = desc.magFilter = Gfx::Filter::Nearest;
    desc.addressU = desc.addressV = Gfx::AddressMode::ClampToEdge;
    mSampler = device.createSampler(desc);
    mBatch.reset(new Gfx::SpriteBatch(ctx, 4));
  }
  Gfx::PassDesc pass = output;
  pass.target = mPicture.drawn.get();
  renderLevel(ctx, pass, picture.renderWidth, picture.renderHeight);
  if (mPicture.resolved)
    device.resolve(mPicture.drawn.get(), mPicture.resolved.get());
  pass = output;
  pass.clearColor = {0, 0, 0, 1};
  if (!device.beginPass(pass))
    return;
  ctx.setProjection(device.ortho(0, (float)width, (float)height, 0, -1, 1));
  ctx.setView(Matrix(Matrix::Identity));
  mBatch->setBlend(Gfx::BlendMode::Opaque);
  mBatch->setSampler(mSampler.get());
  //a target's rows go up
  Gfx::TexRect rect;
  rect.v0 = 1;
  rect.v1 = 0;
  mBatch->draw((mPicture.resolved ? mPicture.resolved : mPicture.drawn)->getColorTexture(0), (float)picture.x, (float)picture.y,
    (float)picture.width, (float)picture.height, rect);
  mBatch->flush();
  device.endPass();
}

void Game::renderLevel(Gfx::DrawContext& ctx, const Gfx::PassDesc& output, int width, int height){
  float aspect = width > 0 && height > 0 ? (float)width/(float)height : 1;
  if (!mLevel->applyCamera(mLevel->getStartCamera(), mCamera, aspect)){
    mCamera.project(60, aspect, 0.1f, 1000);
    mCamera.lookAt(Vec3f(0, 5, 10), Vec3f(0, 0, 0), Vec3f(0, 1, 0));
  }
  ctx.setColor(1, 1, 1, 1);
  ctx.setTexture(nullptr);
  ctx.setBlend(Gfx::BlendMode::Opaque);
  ctx.setCull(Gfx::CullMode::Back);
  mRenderer->setScene(mLevel->getScene());
  mRenderer->render(ctx, output);
  ctx.setCull(Gfx::CullMode::Off);
  ctx.setDepth(false, false);
}

//! with as many samples as the window has; false if the device can't
bool Game::makeTarget(Gfx::RenderDevice& device, int width, int height, Target& target){
  if (target.drawn && target.drawn->getDesc().width == width && target.drawn->getDesc().height == height)
    return true;
  target = Target();
  Gfx::RenderTargetDesc desc;
  desc.width = width;
  desc.height = height;
  desc.samples = device.getSamples();
  target.drawn = device.createRenderTarget(desc);
  if (target.drawn && target.drawn->getDesc().samples > 1){
    desc.samples = 1;
    desc.depthFormat = Gfx::Format::Undefined;
    target.resolved = device.createRenderTarget(desc);
    if (!target.resolved)
      target.drawn.reset();
  }
  return target.drawn != nullptr;
}

bool Game::capture(Gfx::DrawContext& ctx, int width, int height, Image& image){
  Gfx::RenderDevice& device = ctx.getDevice();
  if (!makeTarget(device, width, height, mTarget))
    return false;
  Gfx::PassDesc pass;
  pass.target = mTarget.drawn.get();
  pass.clearColor = {0.3f, 0.3f, 0.3f, 1};
  render(ctx, pass, width, height);
  if (mTarget.resolved && !device.resolve(mTarget.drawn.get(), mTarget.resolved.get()))
    return false;
  std::vector<unsigned char> pixels((size_t)width*height*4);
  if (!device.readPixels((mTarget.resolved ? mTarget.resolved : mTarget.drawn).get(), 0, {0, 0, width, height}, pixels.data()))
    return false;
  image.setFormat(3, width, height);
  image.allocateData();
  for (int y = 0; y < height; ++y){
    const unsigned char* from = pixels.data()+(size_t)(height-1-y)*width*4;
    unsigned char* to = image.getData()+(size_t)y*width*3;
    for (int x = 0; x < width; ++x){
      for (int c = 0; c < 3; ++c)
        *to++ = from[c];
      from += 4;
    }
  }
  return true;
}

}
