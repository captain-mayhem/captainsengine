// CGERunner: runs a game made in the editor (CGE::Game). The editor's Run
// starts it, and it is what a game ships.
//
// CGERunner [<project>] [--level <level.json>] [--verbose]
//     [--write-frames <folder> [--frames <n>] [--fixed-fps <n>] [--size <w>x<h>]]
//
// <project>: the project's folder, its project.json, or a zip of the folder
//   with project.json at its top. Without one: the project in the working
//   directory or next to the program (engine.ini's place), or else game.zip
//   there.
// --level: starts this level instead of the project's main level; relative
//   to the project's folder, or an absolute path
// --write-frames: draws n frames (1) at a fixed time step (60 per second)
//   and writes them into the folder as frame00000.png, frame00001.png, ...,
//   then ends. The first one is the game after its first step. --size is
//   the pictures' size in pixels (the project's window size); the
//   window's size and the screen's scaling have no part in it
// --verbose: also prints what the engine traces besides warnings and errors
//
// It prints to the standard output, and returns 0, or 1 if the game
// couldn't be started or a frame not be written, or 2 for a wrong command
// line.

#ifdef WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include <algorithm>
#include <cstdio>
#include <cstdint>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>

#if !defined(ANDROID)
#include <filesystem>
#endif

#include "game/game.h"
#include "image/image.h"
#include "input/keyboard.h"
#include "io/TraceManager.h"
#include "io/Tracing.h"
#include "platform/assets.h"
#include "renderer/drawcontext.h"
#include "renderer/renderdevice.h"
#include "system/application.h"
#include "system/engine.h"
#include "window/window.h"

namespace{

//! the most time a frame may take for the game: after a longer one it goes on slower, not in a leap
const double MAX_FRAME_TIME = 0.25;

//! prints what the engine traces, warnings and errors marked for the editor's console
class ConsoleOutputter : public CGE::TraceOutputter{
public:
  explicit ConsoleOutputter(bool verbose) : mVerbose(verbose) {}
  bool init() override {return true;}
  void trace(unsigned channel, int level, const char* function, const char* message) override{
    if (level > TRACE_WARNING && !mVerbose)
      return;
    const char* mark = level <= TRACE_ERROR ? "ERROR: " : level == TRACE_WARNING ? "WARNING: " : "";
    printf("%s%s\n", mark, message);
    //at once, also into the editor's pipe
    fflush(stdout);
  }
private:
  bool mVerbose;
};

struct Options{
  std::string project;
  std::string level;
  bool verbose = false;
  std::string framesFolder;
  int frames = 1;
  double fps = 60;
  int width = 0;
  int height = 0;
};

//! false (with the reason) if the command line is wrong
bool parseOptions(int argc, char** argv, Options& options, std::string& error){
  for (int i = 1; i < argc; ++i){
    std::string arg = argv[i];
    if (arg.compare(0, 2, "--") != 0){
      if (!options.project.empty()){
        error = "more than one project: "+arg;
        return false;
      }
      options.project = arg;
      continue;
    }
    if (arg == "--verbose"){
      options.verbose = true;
      continue;
    }
    if (arg != "--level" && arg != "--write-frames" && arg != "--frames" && arg != "--fixed-fps" && arg != "--size"){
      error = "unknown option "+arg;
      return false;
    }
    if (i+1 >= argc){
      error = arg+" needs a value";
      return false;
    }
    std::string value = argv[++i];
    bool good = !value.empty();
    if (arg == "--level")
      options.level = value;
    else if (arg == "--write-frames")
      options.framesFolder = value;
    else if (arg == "--frames")
      good = (options.frames = atoi(value.c_str())) > 0;
    else if (arg == "--fixed-fps")
      good = (options.fps = atof(value.c_str())) > 0;
    else
      good = sscanf(value.c_str(), "%dx%d", &options.width, &options.height) == 2 && options.width > 0 && options.height > 0;
    if (!good){
      error = arg+" can't be "+value;
      return false;
    }
  }
  return true;
}

class RunnerApp : public CGE::IApplication{
public:
  void init(int argc, char** argv) override;
  void render() override;
  void shutdown() override{
    //the level's buffers and textures go before the render device
    mGame.releaseResources(*CGE::Engine::instance()->getDrawContext());
    mGame.close();
  }
  void onDeviceLost() override{
    mLostLevel = mGame.getLevelFile();
    mGame.releaseResources(*CGE::Engine::instance()->getDrawContext());
    mGame.stop();
  }
  void onDeviceRestored() override{
    //the level starts again: its models and textures were on the lost device
    std::string error;
    mGame.createResources(*CGE::Engine::instance()->getDrawContext());
    if (!mLostLevel.empty() && !mGame.start(mLostLevel, &error))
      fail(error);
  }
  //the keys are the game's: Escape doesn't quit
  void onKeyDown(int key) override {}

  //! what the program returns
  int getExitCode() const {return mExitCode;}

private:
  void fail(const std::string& reason, int exitCode = 1);
  void writeFrame();

  Options mOptions;
  CGE::Game mGame;
  std::string mLostLevel;
  int mFrame = 0;
  //1 until the game runs, so that an engine that doesn't start counts, too
  int mExitCode = 1;
  bool mInteractive = false;
};

void RunnerApp::fail(const std::string& reason, int exitCode){
  mExitCode = exitCode;
  printf("ERROR: %s\n", reason.c_str());
  fflush(stdout);
  //started by a double click: nobody sees the output
  if (mInteractive)
    CGE::Engine::instance()->messageBox(reason, "CGERunner");
  CGE::Engine::instance()->requestShutdown();
}

void RunnerApp::init(int argc, char** argv){
  mInteractive = argc <= 1;
  std::string error;
  if (!parseOptions(argc, argv, mOptions, error))
    return fail(error, 2);
  std::string project = mOptions.project;
  if (project.empty() && !CGE::Assets::exists(CGE::ProjectSettings::FILE_NAME) && CGE::Assets::exists("game.zip"))
    project = "game.zip";
  if (!mGame.open(project, &error))
    return fail(error);
  if (!mGame.start(mOptions.level, &error))
    return fail(error);
  for (const std::string& warning : mGame.getLevel().getWarnings()){
    printf("WARNING: %s: %s\n", mGame.getLevelFile().c_str(), warning.c_str());
    fflush(stdout);
  }
  const CGE::ProjectSettings& settings = mGame.getSettings();
  CGE::Engine* engine = CGE::Engine::instance();
  if (!mGame.createResources(*engine->getDrawContext()))
    printf("WARNING: no shadows: the renderer's resources can't be made\n");
  //'~' is the game's, too
  Input::Keyboard::instance()->enableBuitInConsole(false);

  CGE::AppWindow* window = engine->getWindow();
  if (window && !settings.name.empty())
    window->setTitle(settings.name);
  if (!mOptions.framesFolder.empty()){
    if (mOptions.width <= 0){
      mOptions.width = settings.window.width;
      mOptions.height = settings.window.height;
    }
#if !defined(ANDROID)
    std::error_code ec;
    std::filesystem::create_directories(mOptions.framesFolder, ec);
    if (!std::filesystem::is_directory(mOptions.framesFolder, ec))
      return fail("can't make the folder "+mOptions.framesFolder);
#endif
    //0 when the last frame is written
    return;
  }
#if !defined(ANDROID) && !defined(__EMSCRIPTEN__)
  //there the system's screen or the page gives the size
  if (window && mGame.hasProjectFile()){
    window->changeSize(settings.window.width, settings.window.height);
    if (settings.window.fullscreen != window->isFullscreen())
      window->setFullscreen(settings.window.fullscreen);
  }
#endif
  mExitCode = 0;
}

void RunnerApp::render(){
  CGE::Engine* engine = CGE::Engine::instance();
  if (mGame.getLevelFile().empty())
    return;
  if (!mOptions.framesFolder.empty()){
    writeFrame();
    return;
  }
  mGame.advance((std::min)(engine->getFrameInterval(), MAX_FRAME_TIME));
  CGE::Gfx::RenderDevice* device = engine->getRenderDevice();
  CGE::Gfx::PassDesc pass;
  pass.clearColor = {0.3f, 0.3f, 0.3f, 1};
  mGame.render(*engine->getDrawContext(), pass, device->getWidth(), device->getHeight());
}

void RunnerApp::writeFrame(){
  if (mFrame >= mOptions.frames)
    return;
  mGame.advance(1/mOptions.fps);
  CGE::Image image;
  if (!mGame.capture(*CGE::Engine::instance()->getDrawContext(), mOptions.width, mOptions.height, image))
    return fail("can't draw a frame of "+std::to_string(mOptions.width)+"x"+std::to_string(mOptions.height)+" pixels");
  char name[32];
  snprintf(name, sizeof(name), "/frame%05d.png", mFrame);
  std::vector<uint8_t> png;
  std::ofstream out;
  if (image.encodePng(png)){
    out.open(mOptions.framesFolder+name, std::ios::binary);
    out.write((const char*)png.data(), (std::streamsize)png.size());
    out.close();
  }
  if (png.empty() || !out)
    return fail("can't write "+mOptions.framesFolder+name);
  if (++mFrame < mOptions.frames)
    return;
  printf("%d frames written to %s\n", mFrame, mOptions.framesFolder.c_str());
  fflush(stdout);
  mExitCode = 0;
  CGE::Engine::instance()->requestShutdown();
}

}

#if defined(ANDROID)
CGE_MAIN(RunnerApp)
#else
namespace{

int run(int argc, char** argv){
  bool verbose = false;
  for (int i = 1; i < argc; ++i)
    verbose = verbose || std::string(argv[i]) == "--verbose";
  //before the engine starts, so that what goes wrong there is seen; the manager deletes it
  CGE::TraceManager::instance()->setTraceOutputter(new ConsoleOutputter(verbose));
  RunnerApp app;
  int ret = CGE::runApplication(argc, argv, app);
  return ret != 0 ? ret : app.getExitCode();
}

}

#if defined(_WIN32)
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR, int){
  //a program of the window subsystem has no console: its output goes to the
  //console it was started from, unless it is redirected (the editor's pipe)
  HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
  if ((out == NULL || out == INVALID_HANDLE_VALUE) && AttachConsole(ATTACH_PARENT_PROCESS)){
    freopen("CONOUT$", "w", stdout);
    freopen("CONOUT$", "w", stderr);
  }
  return run(__argc, __argv);
}
#else
int main(int argc, char** argv){
  return run(argc, argv);
}
#endif
#endif
