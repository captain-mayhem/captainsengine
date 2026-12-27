#include "export.h"

#include <algorithm>
#include <atomic>
#include <filesystem>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <imgui.h>

#include "export/exporter.h"
#include "game/project.h"
#include "platform/services.h"

#include "graphics.h"
#include "run.h"
#include "scripteditor.h"

namespace fs = std::filesystem;

namespace{

const ImVec4 ERROR_COLOR(1, 0.5f, 0.4f, 1);
const char* const PLATFORM_NAMES[] = {"Windows", "Linux", "Web", "Android"};

//! what the background's export gives
struct Result{
  bool ok = false;
  std::string error;
  CGE::ExportReport report;
};

struct State{
  bool show = false;
  int platform = 0;
  //the text fields' buffers
  char target[1024] = "";
  char icon[512] = "";
  char applicationId[256] = "";
  char version[64] = "";
  char exclude[4096] = "";
  int versionCode = 1;
  //the project file couldn't be read
  std::string projectError;

  std::thread worker;
  std::atomic<bool> running{false};
  std::unique_ptr<CGE::ImportProgress> progress;
  std::shared_ptr<Result> result;
  //the last export's result is shown
  bool done = false;
};

State state;

template<size_t N> void put(char (&buffer)[N], const std::string& text){
  size_t length = (std::min)(text.size(), N-1);
  std::copy_n(text.begin(), length, buffer);
  buffer[length] = 0;
}

fs::path projectFile(){
  return fs::path(Run::projectFolder())/CGE::ProjectSettings::FILE_NAME;
}

//! takes the settings from the project file
void read(){
  CGE::ProjectSettings settings;
  state.projectError.clear();
  if (!settings.load(CGE::ProjectSettings::FILE_NAME, &state.projectError))
    return;
  put(state.icon, settings.exports.icon);
  put(state.applicationId, settings.exports.applicationId);
  put(state.version, settings.exports.version);
  state.versionCode = settings.exports.versionCode;
  std::string lines;
  for (const std::string& pattern : settings.exports.exclude)
    lines += pattern+"\n";
  put(state.exclude, lines);
}

//! writes them into the project file, if they changed there
bool write(std::string& error){
  CGE::ProjectSettings settings;
  if (!settings.load(CGE::ProjectSettings::FILE_NAME, &error))
    return false;
  const std::string before = settings.toJson().write(0);
  settings.exports.icon = state.icon;
  settings.exports.applicationId = state.applicationId;
  settings.exports.version = state.version[0] ? state.version : "1.0";
  settings.exports.versionCode = (std::max)(1, state.versionCode);
  settings.exports.exclude.clear();
  std::string line;
  for (const char* c = state.exclude; ; ++c){
    if (*c && *c != '\n'){
      line += *c;
      continue;
    }
    if (!line.empty())
      settings.exports.exclude.push_back(line);
    line.clear();
    if (!*c)
      break;
  }
  return settings.toJson().write(0) == before || settings.save(projectFile().string(), &error);
}

void start(){
  state.done = false;
  state.result = std::make_shared<Result>();
  //the game gets the files as they are on the disk
  if (!ScriptEditor::saveAll() || !write(state.result->error)){
    if (state.result->error.empty())
      state.result->error = "a changed script couldn't be saved";
    state.done = true;
    return;
  }
  CGE::ExportOptions options;
  options.programFolder = Run::programFolder();
  options.androidProject = CGE_ANDROID_PROJECT;
  const std::string project = Run::projectFolder();
  const std::string platform = CGE::getExportPlatforms()[state.platform];
  //relative to the game's folder, as the editor's other paths
  const std::string target = (fs::path(project)/state.target).string();
  state.progress.reset(new CGE::ImportProgress());
  state.running = true;
  CGE::ImportProgress* progress = state.progress.get();
  std::shared_ptr<Result> result = state.result;
  state.worker = std::thread([=](){
    result->ok = CGE::exportGame(project, platform, target, options, result->report, result->error, progress);
    state.running = false;
  });
}

void showResult(){
  const Result& result = *state.result;
  ImGui::Separator();
  ImGui::PushTextWrapPos(0);
  if (!result.ok)
    ImGui::TextColored(ERROR_COLOR, "Not exported: %s", result.error.c_str());
  else if (result.report.cancelled)
    ImGui::TextUnformatted("Cancelled. What was written until then is there.");
  else{
    ImGui::Text("Exported: %s", result.report.program.c_str());
    ImGui::Text("%zu files packed, %.1f MB", result.report.files, result.report.archiveSize/1048576.0);
    if (ImGui::Button("Open the folder"))
      CGE::Platform::openFile(fs::path(result.report.program).parent_path().string());
    for (const std::string& note : result.report.notes)
      ImGui::BulletText("%s", note.c_str());
  }
  ImGui::PopTextWrapPos();
}

}

void Export::open(){
  state.show = true;
  if (!state.running)
    read();
  ImGui::SetWindowFocus("Export");
}

void Export::window(){
  if (!state.running && state.worker.joinable()){
    state.worker.join();
    state.progress.reset();
    state.done = true;
  }
  if (!state.show)
    return;
  const float size = ImGui::GetFontSize();
  ImGui::SetNextWindowSize(ImVec2(42*size, 34*size), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
  if (!ImGui::Begin("Export", &state.show, ImGuiWindowFlags_NoDocking)){
    ImGui::End();
    return;
  }
  if (!state.projectError.empty()){
    ImGui::PushTextWrapPos(0);
    ImGui::TextColored(ERROR_COLOR, "%s", state.projectError.c_str());
    ImGui::TextUnformatted("An export needs a project file. \"Make this level the main level\" in the Game menu makes one.");
    ImGui::PopTextWrapPos();
    ImGui::End();
    return;
  }
  const bool busy = state.running;
  const float labelWidth = 11*size;
  ImGui::BeginDisabled(busy);
  ImGui::SetNextItemWidth(-labelWidth);
  ImGui::Combo("Platform", &state.platform, PLATFORM_NAMES, IM_ARRAYSIZE(PLATFORM_NAMES));
  ImGui::SetNextItemWidth(-labelWidth);
  ImGui::InputTextWithHint("Folder", "where the game goes", state.target, sizeof(state.target));
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("A folder of its own, absolute or relative to the game's folder; files of the same names there are written over");
  ImGui::SeparatorText("The project's settings (project.json)");
  ImGui::SetNextItemWidth(-labelWidth);
  ImGui::InputTextWithHint("Icon", "icon.png, if it is there", state.icon, sizeof(state.icon));
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("A square PNG or JPEG file in the game's folder, best 256 pixels wide or more");
  ImGui::SetNextItemWidth(-labelWidth);
  ImGui::InputTextMultiline("Left out", state.exclude, sizeof(state.exclude), ImVec2(0, 4*ImGui::GetTextLineHeightWithSpacing()));
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Files and folders that don't go into the game, one a line; * stands for any characters (sources/*, *.blend)");
  if (state.platform == 3){
    ImGui::SetNextItemWidth(-labelWidth);
    ImGui::InputTextWithHint("Application ID", "com.company.game", state.applicationId, sizeof(state.applicationId));
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Android knows the app by it; it stays the same for all versions");
    ImGui::SetNextItemWidth(-labelWidth);
    ImGui::InputText("Version", state.version, sizeof(state.version));
    ImGui::SetNextItemWidth(-labelWidth);
    ImGui::InputInt("Version number", &state.versionCode);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Grows with each version: Android doesn't install a lower one over a higher one");
  }
  ImGui::BeginDisabled(!state.target[0]);
  if (ImGui::Button("Export", ImVec2(7*size, 0)))
    start();
  ImGui::EndDisabled();
  ImGui::EndDisabled();
  if (!busy && Graphic::instance()->isModified()){
    ImGui::SameLine();
    ImGui::TextColored(ImVec4(1, 0.7f, 0.3f, 1), "The level's changes aren't saved: the game gets its file");
  }
  if (state.running && state.progress){
    CGE::ImportProgress::State p = state.progress->get();
    ImGui::Separator();
    ImGui::TextUnformatted(p.stage.c_str());
    if (p.total > 0)
      ImGui::ProgressBar((float)p.done/p.total, ImVec2(-8*size, 0));
    else
      ImGui::ProgressBar(-(float)ImGui::GetTime(), ImVec2(-8*size, 0), "");
    ImGui::SameLine();
    ImGui::BeginDisabled(state.progress->cancelled());
    if (ImGui::Button("Cancel", ImVec2(7*size, 0)))
      state.progress->cancel();
    ImGui::EndDisabled();
  }
  if (state.done)
    showResult();
  ImGui::End();
}

void Export::release(){
  if (state.progress)
    state.progress->cancel();
  if (state.worker.joinable())
    state.worker.join();
}
