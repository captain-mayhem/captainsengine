#include "run.h"

#include <cstdio>
#include <deque>
#include <filesystem>

#include <imgui.h>

#include "game/project.h"
#include "platform/assets.h"
#include "system/process.h"

#include "graphics.h"
#include "scripteditor.h"

#ifdef WIN32
#include <process.h>
#define getpid _getpid
#else
#include <unistd.h>
#endif

namespace fs = std::filesystem;

namespace{

struct Line{
  enum class Kind{Output, Warning, Error, Editor};
  Kind kind;
  std::string text;
};

//! the console keeps the last lines
const size_t MAX_LINES = 5000;

CGE::Process game;
bool started = false;
std::deque<Line> lines;
//! the output's last line, not ended yet
std::string rest;
//! the level saved for a run, removed at the end
fs::path savedLevel;

void addLine(Line::Kind kind, const std::string& text){
  lines.push_back({kind, text});
  if (lines.size() > MAX_LINES)
    lines.pop_front();
}

void addOutput(const std::string& text){
  rest += text;
  for (size_t end; (end = rest.find('\n')) != std::string::npos; rest.erase(0, end+1)){
    std::string line = rest.substr(0, end);
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    Line::Kind kind = line.compare(0, 7, "ERROR: ") == 0 ? Line::Kind::Error :
      line.compare(0, 9, "WARNING: ") == 0 ? Line::Kind::Warning : Line::Kind::Output;
    addLine(kind, line);
    if (kind == Line::Kind::Error)
      ScriptEditor::addError(line);
  }
}

void fail(const std::string& reason){
  addLine(Line::Kind::Error, reason);
  Graphic::instance()->setMessage(reason);
}

//! the folder of the editor's program
fs::path programFolder(){
#ifdef WIN32
  char file[MAX_PATH];
  DWORD length = GetModuleFileNameA(nullptr, file, MAX_PATH);
  if (length > 0 && length < MAX_PATH)
    return fs::path(std::string(file, length)).parent_path();
#else
  std::error_code ec;
  fs::path file = fs::read_symlink("/proc/self/exe", ec);
  if (!ec)
    return file.parent_path();
#endif
  return fs::path();
}

//! the runner's program: next to the editor, in its folder of an installation, or in the build folder; empty if it isn't there
fs::path findRunner(){
#ifdef WIN32
  const char* name = "CGERunner.exe";
#else
  const char* name = "CGERunner";
#endif
  fs::path folder = programFolder();
  std::error_code ec;
  for (const fs::path& file : {folder/name, folder/".."/"CGERunner"/name, folder/".."/"runner"/name,
                               folder/".."/".."/"runner"/folder.filename()/name}){
    if (fs::is_regular_file(file, ec))
      return fs::weakly_canonical(file, ec);
  }
  return fs::path();
}

//! the game's folder: the assets' root
fs::path projectFolder(){
  std::error_code ec;
  const std::string& root = CGE::Assets::getRoot();
  return root.empty() ? fs::current_path(ec) : fs::absolute(root, ec);
}

//! starts the runner on the project, with a level in place of the main one unless it is empty
void start(const std::string& level){
  Run::stop();
  //the game reads its files
  if (!ScriptEditor::saveAll())
    return;
  fs::path runner = findRunner();
  if (runner.empty()){
    fail("CGERunner isn't next to the editor, nor in ../CGERunner");
    return;
  }
  std::vector<std::string> arguments = {projectFolder().string()};
  if (!level.empty()){
    arguments.push_back("--level");
    arguments.push_back(level);
  }
  rest.clear();
  lines.clear();
  ScriptEditor::clearErrors();
  game.setExecutable(runner.string());
  game.setArgumentList(arguments);
  //the runner's own engine.ini, not the editor's
  game.setWorkingDirectory(runner.parent_path().string());
  game.setCaptureOutput(true);
  if (!game.start()){
    fail("Cannot start "+runner.string());
    return;
  }
  started = true;
  addLine(Line::Kind::Editor, level.empty() ? "Running the project" : "Running the level "+
    (Graphic::instance()->getLevelFile().empty() ? std::string("(not saved yet)") : Graphic::instance()->getLevelFile()));
}

}

void Run::level(){
  Graphic* gfx = Graphic::instance();
  const std::string& file = gfx->getLevelFile();
  std::error_code ec;
  if (!file.empty() && !gfx->isModified()){
    //as the editor reads it: an asset, or an absolute path
    start(file);
    return;
  }
  //the level's changes go to the game, not into the level's file
  fs::path temp = fs::temp_directory_path(ec)/("CGEditor_run_"+std::to_string(getpid())+".json");
  std::string error;
  if (!gfx->getLevel().save(temp.string(), &error)){
    fail(error);
    return;
  }
  savedLevel = temp;
  start(temp.string());
}

void Run::project(){
  CGE::ProjectSettings settings;
  std::string error;
  if (!settings.load(CGE::ProjectSettings::FILE_NAME, &error)){
    fail("Cannot run the project: "+error+". \"Make this level the main level\" in the Game menu makes one.");
    return;
  }
  if (settings.mainLevel.empty()){
    fail("Cannot run the project: "+std::string(CGE::ProjectSettings::FILE_NAME)+" names no main level");
    return;
  }
  Graphic* gfx = Graphic::instance();
  std::error_code ec;
  fs::path folder = projectFolder();
  if (!gfx->getLevelFile().empty() && gfx->isModified() &&
      fs::equivalent(folder/gfx->getLevelFile(), folder/settings.mainLevel, ec))
    level();
  else
    start("");
}

void Run::stop(){
  if (!started)
    return;
  bool running = game.isRunning();
  game.stop();
  update();
  //stopping it isn't an error, whatever code it ends with
  if (running)
    lines.back() = {Line::Kind::Editor, "Stopped"};
}

std::string Run::programFolder(){
  return ::programFolder().string();
}

std::string Run::projectFolder(){
  return ::projectFolder().string();
}

bool Run::isRunning(){
  return started;
}

void Run::makeMainLevel(){
  Graphic* gfx = Graphic::instance();
  if (gfx->getLevelFile().empty()){
    gfx->setMessage("Save the level first: the project names it by its file");
    return;
  }
  fs::path folder = projectFolder();
  std::error_code ec;
  std::string file = fs::weakly_canonical(folder/gfx->getLevelFile(), ec).lexically_relative(fs::weakly_canonical(folder, ec)).generic_string();
  if (file.empty() || file.compare(0, 2, "..") == 0){
    gfx->setMessage(gfx->getLevelFile()+" isn't in the project's folder "+folder.string());
    return;
  }
  CGE::ProjectSettings settings;
  std::string error;
  if (!CGE::Assets::exists(CGE::ProjectSettings::FILE_NAME))
    settings.name = folder.filename().string();
  //a broken file isn't written over
  else if (!settings.load(CGE::ProjectSettings::FILE_NAME, &error)){
    gfx->setMessage(error);
    return;
  }
  settings.mainLevel = file;
  if (!settings.save((folder/CGE::ProjectSettings::FILE_NAME).string(), &error))
    gfx->setMessage(error);
  else
    gfx->setMessage("The project starts with "+file+" now ("+CGE::ProjectSettings::FILE_NAME+")");
}

void Run::update(){
  if (!started)
    return;
  //first whether it runs, then its output: so nothing of it is missed
  bool running = game.isRunning();
  std::string output;
  game.readOutput(output);
  addOutput(output);
  if (running)
    return;
  started = false;
  if (!rest.empty())
    addOutput("\n");
  int code = game.getExitCode();
  if (code == 0)
    addLine(Line::Kind::Editor, "The game ended");
  else{
    char text[64];
    //a crash's code on Windows is known by its hexadecimal form
    snprintf(text, sizeof(text), code < -1 ? "The game ended with an error (0x%X)" : "The game ended with an error (%d)", code);
    addLine(Line::Kind::Error, text);
  }
}

void Run::window(const char* title, bool* show){
  if (!*show)
    return;
  if (ImGui::Begin(title, show)){
    ImGui::BeginDisabled(!started);
    if (ImGui::Button("Stop"))
      stop();
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Clear"))
      lines.clear();
    ImGui::SameLine();
    if (ImGui::Button("Copy")){
      std::string text;
      for (const Line& line : lines)
        text += line.text+"\n";
      ImGui::SetClipboardText(text.c_str());
    }
    ImGui::Separator();
    if (ImGui::BeginChild("##lines", ImVec2(0, 0), ImGuiChildFlags_None, ImGuiWindowFlags_HorizontalScrollbar)){
      ImGuiListClipper clipper;
      clipper.Begin((int)lines.size());
      while (clipper.Step()){
        for (int i = clipper.DisplayStart; i < clipper.DisplayEnd; ++i){
          const Line& line = lines[(size_t)i];
          ImVec4 color = ImGui::GetStyleColorVec4(line.kind == Line::Kind::Editor ? ImGuiCol_TextDisabled : ImGuiCol_Text);
          if (line.kind == Line::Kind::Error)
            color = ImVec4(1, 0.5f, 0.4f, 1);
          else if (line.kind == Line::Kind::Warning)
            color = ImVec4(1, 0.7f, 0.3f, 1);
          ImGui::PushStyleColor(ImGuiCol_Text, color);
          ImGui::TextUnformatted(line.text.c_str());
          ImGui::PopStyleColor();
          std::string script;
          int scriptLine;
          if (ImGui::IsItemHovered() && ScriptEditor::findLine(line.text, script, scriptLine)){
            ImGui::SetTooltip("Double-click: %s, line %d", script.c_str(), scriptLine);
            if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
              ScriptEditor::open(script, scriptLine);
          }
        }
      }
      //the newest line stays in view unless the user scrolled up
      if (ImGui::GetScrollY() >= ImGui::GetScrollMaxY())
        ImGui::SetScrollHereY(1);
    }
    ImGui::EndChild();
  }
  ImGui::End();
}

void Run::release(){
  stop();
  std::error_code ec;
  if (!savedLevel.empty())
    fs::remove(savedLevel, ec);
  savedLevel.clear();
}
