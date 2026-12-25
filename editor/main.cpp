#ifdef WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif
//#include <GL/gl.h>
//#include "include/cal3d/cal3d.h"
#include <filesystem>
#include <iostream>
//before the window's headers: X11 defines Bool, which JsonValue has as a name
#include "game/project.h"
#include "system/engine.h"
#include "system/application.h"
#include "window/window.h"
#include "system/script.h"
#include "math/vector.h"
#include "input/keyboard.h"
#include "input/mouse.h"
#include "io/TraceManager.h"
#include "platform/assets.h"

#include <imgui.h>
#include <cstring>
#include <string>

#include "commandline.h"
#include "graphics.h"
#include "editor.h"

using std::cerr;
using namespace CGE;

class EditorApp : public CGE::IApplication{
public:
  void init(int argc, char** argv) override;
  void render() override {Graphic::render(); updateTitle();}
  //the scene's buffers and textures go before the render device
  void shutdown() override {Graphic::release();}
  void onResize(int width, int height) override {Graphic::resize(width, height);}
  void onKeyDown(int key) override {Editor::keypress(key);}

private:
  //! "CGEditor - level.json *": the level's file, and * while it has changes
  void updateTitle(){
    Graphic* gfx = Graphic::instance();
    if (!gfx)
      return;
    std::string title = "CGEditor";
    const std::string& file = gfx->getLevelFile();
    if (!file.empty())
      title += " - " + file.substr(file.find_last_of("/\\")+1);
    if (gfx->isModified())
      title += " *";
    if (title != mTitle){
      mTitle = title;
      if (CGE::AppWindow* win = CGE::Engine::instance()->getWindow())
        win->setTitle(mTitle);
    }
  }

  std::string mTitle;
};

void EditorApp::init(int argc, char** argv){
  CGE::LogOutputter* putty = new CGE::LogOutputter("CGEditor.log");
  CGE::TraceManager::instance()->setTraceOutputter(putty);
  //started in a game's folder that has no engine.ini, the engine took the
  //editor's, and its folder for the assets; the game's folder is the right one
  std::error_code ec;
  if (!CGE::Assets::getRoot().empty() && std::filesystem::exists(CGE::ProjectSettings::FILE_NAME, ec))
    CGE::Assets::setRoot("");
  Editor::init();
  ImGuiIO& io = ImGui::GetIO();
  io.ConfigFlags |= ImGuiConfigFlags_DockingEnable;
  //the layout is made at the start, not kept
  io.IniFilename = nullptr;

  //-m model (more than one), -l level, or a level file

  //check command line
  int state = 0;
  for (int i = 1; i < argc; ++i){
    if (state == 0){
      if (strcmp(argv[i], "-m") == 0){
        state = 1;
      }
      else if (strcmp(argv[i], "-l") == 0){
        state = 3;
      }
      else if (Graphic::isLevelFile(argv[i]))
        Editor::instance()->setStartupLevel(argv[i]);
    }
    else if (state == 1){
      char* model = argv[i];
      Editor::instance()->addStartupModel(model);
      state = 0;
    }
    else if (state == 3){
      Editor::instance()->setStartupLevel(argv[i]);
      state = 0;
    }
  }

  Graphic::init();
  //engine.ini's maximized decides (the window did it); without it, e.g. in a
  //game's engine.ini (the working directory's comes first), maximized
  bool maximizedSet = false;
  CGE::Script::instance()->getBoolSetting("maximized", &maximizedSet);
  CGE::AppWindow* win = CGE::Engine::instance()->getWindow();
  if (win && !maximizedSet)
    win->maximize();
}

// CGE_MAIN, with the commands that run without a window first (commandline.cpp)
#if defined(_WIN32)
int WINAPI WinMain(HINSTANCE, HINSTANCE, LPSTR cmdline, int){
  int exitCode = 0;
  if (runCommandLine(__argc, __argv, exitCode))
    return exitCode;
  EditorApp app;
  return CGE::runApplication(cmdline, app);
}
#else
int main(int argc, char** argv){
  int exitCode = 0;
  if (runCommandLine(argc, argv, exitCode))
    return exitCode;
  EditorApp app;
  return CGE::runApplication(argc, argv, app);
}
#endif
