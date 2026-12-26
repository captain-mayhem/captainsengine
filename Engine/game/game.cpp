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

Game::Game() : mHasProjectFile(false), mOpen(false), mLevel(new Level()), mTime(0), mPhysicsSteps(0), mSeed(0), mScripts(mInput, mPhysics), mRenderer(new ForwardRenderer()), mResources(false){
  setOutput(nullptr);
}

Game::~Game(){
  close();
}

void Game::setOutput(const GameScripts::Output& output){
  mScripts.setOutput(output);
  mPhysics.setWarnings([output](const std::string& text){
    TR_USE(CGE_Game);
    if (output)
      output(GameScripts::Message::Warning, text);
    else
      TR_WARN("%s", text.c_str());
  });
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
  mScripts.open(mSeed);
  return true;
}

void Game::stop(){
  mScripts.stop();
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
  mScripts.start(*mLevel, file);
  mLevel->updateLights();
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
  mScripts.process(dt);
  mInput.endFrame();
  //the lights follow their nodes
  mLevel->updateLights();
}

bool Game::createResources(Gfx::DrawContext& ctx){
  if (!mResources)
    mResources = mRenderer->createResources(ctx);
  return mResources;
}

void Game::releaseResources(Gfx::DrawContext& ctx){
  mTarget.reset();
  mResolved.reset();
  if (mResources)
    mRenderer->releaseResources(ctx);
  mResources = false;
}

void Game::render(Gfx::DrawContext& ctx, const Gfx::PassDesc& output, int width, int height){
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

bool Game::capture(Gfx::DrawContext& ctx, int width, int height, Image& image){
  Gfx::RenderDevice& device = ctx.getDevice();
  if (!mTarget || mTarget->getDesc().width != width || mTarget->getDesc().height != height){
    mTarget.reset();
    mResolved.reset();
    Gfx::RenderTargetDesc desc;
    desc.width = width;
    desc.height = height;
    desc.samples = device.getSamples();
    mTarget = device.createRenderTarget(desc);
    if (mTarget && mTarget->getDesc().samples > 1){
      desc.samples = 1;
      desc.depthFormat = Gfx::Format::Undefined;
      mResolved = device.createRenderTarget(desc);
      if (!mResolved)
        mTarget.reset();
    }
    if (!mTarget)
      return false;
  }
  Gfx::PassDesc pass;
  pass.target = mTarget.get();
  pass.clearColor = {0.3f, 0.3f, 0.3f, 1};
  render(ctx, pass, width, height);
  if (mResolved && !device.resolve(mTarget.get(), mResolved.get()))
    return false;
  std::vector<unsigned char> pixels((size_t)width*height*4);
  if (!device.readPixels(mResolved ? mResolved.get() : mTarget.get(), 0, {0, 0, width, height}, pixels.data()))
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
