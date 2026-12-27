#include "menu.h"
#include "export.h"
#include "graphics.h"
#include "editor.h"
#include "run.h"
#include "scripteditor.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <atomic>
#include <chrono>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

#include <imgui.h>
#include <imgui_internal.h>
#include <ImGuizmo.h>

#include "audio/audio.h"
#include "audio/audioplayer.h"
#include "platform/assets.h"
#include "system/engine.h"
#include "system/file.h"
#include "import/importer.h"
#include "mesh/animation.h"
#include "mesh/mesh.h"
#include "mesh/model.h"
#include "mesh/modelfile.h"
#include "renderer/drawcontext.h"
#include "renderer/level.h"
#include "renderer/lightbaker.h"
#include "renderer/lightprobes.h"
#include "renderer/material.h"
#include "renderer/objecttypes.h"
#include "renderer/scenenode.h"
#include "renderer/textureloader.h"
#include "ui/imgui_impl_cge_render.h"

using std::string;
using std::vector;

using CGE::AnimationClip;
using CGE::AnimationPlayer;
using CGE::Filesystem;
using CGE::Level;
using CGE::Light;
using CGE::Material;
using CGE::MaterialTexture;
using CGE::Matrix;
using CGE::Collider;
using CGE::PhysicsBody;
using CGE::Mesh;
using CGE::Model;
using CGE::ModelFile;
using CGE::ObjectType;
using CGE::ObjectTypes;
using CGE::SceneNode;
using CGE::SoundSource;
using CGE::Vec3f;
using CGE::Vec4f;

#ifdef WIN32
#define SEPARATOR "\\"
#endif
#ifdef UNIX
#define SEPARATOR "/"
#endif

namespace{

// the windows, docked around the 3D view
const char* HIERARCHY = "Hierarchy";
const char* INSPECTOR = "Inspector";
const char* LEVEL = "Level";
const char* ASSETS = "Assets";
const char* CONSOLE = "Console";

// drag and drop: a level node (SceneNode*), an asset's path
const char* PAYLOAD_NODE = "CGE_LEVEL_NODE";
const char* PAYLOAD_MODEL = "CGE_ASSET_MODEL";
const char* PAYLOAD_IMAGE = "CGE_ASSET_IMAGE";
const char* PAYLOAD_TYPES = "CGE_ASSET_TYPES";
const char* PAYLOAD_SCRIPT = "CGE_ASSET_SCRIPT";
const char* PAYLOAD_SOUND = "CGE_ASSET_SOUND";

//! the dialogs; one is open at a time
enum class Dialog{
  None,
  File,
  Options,
};

//! what the file dialog was opened for
enum class FileAction{
  OpenLevel,
  SaveLevel,
  AddModelFile,
  //the import's project (a folder or a file) and its mapping file
  ImportSource,
  ImportMapping,
};

//! what waits for the user to throw away the level's changes
enum class Pending{
  None,
  New,
  Open,
};

const char* PLANE_NAMES[] = {"XZ Plane", "XY Plane", "YZ Plane"};

//! the open dialog and what it shows
struct State{
  Dialog dialog = Dialog::None;
  //the dialog was opened in this frame: it is centred
  bool opened = false;
  //file dialog: the working directory, the path relative to it and its contents
  FileAction fileAction = FileAction::OpenLevel;
  string cwd = Filesystem::getCwd();
  string path = ".";
  vector<string> dirs;
  vector<string> files;
  char filename[256] = "";
  //the arrow keys' plane
  int plane = 0;
  float gridStep = 1;
  //the docked layout is made once
  bool layoutDone = false;
  //a change waits to be kept in the history until no widget is used any more
  bool changed = false;
  //the gizmo was dragged in the last frame
  bool gizmoUsed = false;
  //the node's scale when the gizmo's drag started (the gizmo scales from it)
  float scaleStart[3] = {1, 1, 1};
  //a model asset dragged from the assets, dropped on the view when released there
  string draggedModel;
  //the level file waiting to be opened after the question
  Pending pending = Pending::None;
  string pendingFile;
  bool askDiscard = false;
  //the assets: the folder shown, relative to the working directory
  string assetPath = "";
  vector<string> assetDirs;
  vector<string> assetFiles;
  bool assetsListed = false;
  //the JSON files that are object types files, by path (read once)
  std::map<string, bool> typesFiles;
  //the object types file typed in the Level window
  string typesFile;
  bool typesFileShown = false;
  //what the last check of the level found
  vector<string> problems;
  bool checked = false;
  float thumbSize = 4;
  //the rotation shown, which isn't read back from the matrix while it is edited
  SceneNode* eulerNode = nullptr;
  float euler[3] = {0, 0, 0};
  //the showing of the windows
  bool showHierarchy = true;
  bool showInspector = true;
  //! the outlines of the colliders in the view
  bool showColliders = true;
  bool showLevel = true;
  bool showAssets = true;
  bool showConsole = true;
  bool showDemo = false;
};

State state;

//! the image files shown in the assets, as textures, by path
std::map<string, std::unique_ptr<CGE::Gfx::Texture>> thumbnails;

void changed(){
  state.changed = true;
}

void open(Dialog dialog){
  state.dialog = dialog;
  state.opened = true;
}

void close(){
  state.dialog = Dialog::None;
}

Graphic* gfx(){
  return Graphic::instance();
}

Level& level(){
  return Graphic::instance()->getLevel();
}

//! an editable string, growing as needed
/*! multiline: a box of size. */
bool inputString(const char* label, string& text, ImGuiInputTextFlags flags = 0, bool multiline = false, const ImVec2& size = ImVec2(0, 0)){
  struct Callback{
    static int resize(ImGuiInputTextCallbackData* data){
      if (data->EventFlag == ImGuiInputTextFlags_CallbackResize){
        string* str = (string*)data->UserData;
        str->resize(data->BufTextLen);
        data->Buf = &(*str)[0];
      }
      return 0;
    }
  };
  flags |= ImGuiInputTextFlags_CallbackResize;
  //a buffer with room for the terminating zero
  text.reserve(text.size()+1);
  if (multiline)
    return ImGui::InputTextMultiline(label, &text[0], text.capacity()+1, size, flags, Callback::resize, &text);
  return ImGui::InputText(label, &text[0], text.capacity()+1, flags, Callback::resize, &text);
}

string nodeLabel(const SceneNode* node){
  return node->getName().empty() ? "(no name)" : node->getName();
}

//! a dialog window of width x height font sizes, centred when it opens
/*! Always followed by ImGui::End(). */
bool beginDialog(const char* title, float width, float height){
  if (state.opened){
    const float size = ImGui::GetFontSize();
    ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2(0.5f, 0.5f));
    ImGui::SetNextWindowSize(ImVec2(width*size, height*size));
    state.opened = false;
  }
  bool keepOpen = true;
  bool visible = ImGui::Begin(title, &keepOpen, ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoDocking);
  if (!keepOpen)
    close();
  return visible;
}

// --- the import's state (the window is further down) ---

//! what a scan or an import in the background gives
struct ImportResult{
  bool ok = false;
  string error;
  CGE::ImportContents contents;
  CGE::ImportReport report;
};

//! the import window: the project, what it holds, the options, the job in the background and its result
struct ImportState{
  bool show = false;
  //the project (a folder or a file) and the importer that takes it (nullptr: none)
  string source;
  //the project as typed
  string sourceText;
  CGE::Importer* importer = nullptr;
  //what the last scan found, and whether it was of this source
  bool scanned = false;
  string scanError;
  CGE::ImportContents contents;
  //the models and levels chosen, by name
  std::set<string> chosen;
  string filter;
  //the options: the target below the working directory (the assets), the texture cap, the mapping file
  string target;
  int maxTexture = 0;
  string mapping;
  //the scan or import running in the background
  enum class Job{None, Scan, Import};
  Job job = Job::None;
  std::thread worker;
  std::atomic<bool> running{false};
  std::unique_ptr<CGE::ImportProgress> progress;
  std::shared_ptr<ImportResult> result;
  //the last import's result
  bool imported = false;
  string importError;
  CGE::ImportReport report;
  string reportTarget;
};

ImportState importState;

//! the bake window: the settings, the bake in the background and its report
struct BakeState{
  bool show = false;
  CGE::LightBakeSettings settings;
  //the bake: prepared here, run in the worker, finished here
  std::unique_ptr<CGE::LevelBake> bake;
  std::thread worker;
  std::atomic<bool> running{false};
  std::atomic<bool> cancel{false};
  std::atomic<float> done{0};
  std::mutex whatLock;
  string what;
  bool ok = false;
  string error;
  //the last bake's result
  bool baked = false;
  string bakeError;
  CGE::LevelBakeReport report;
  double seconds = 0;
  std::chrono::steady_clock::time_point started;
};

BakeState bakeState;

//! a file the import takes as a project (zip archives, Unreal's .uproject, Godot's project.godot)
bool isImportFile(const string& file){
  string low = file.substr(file.find_last_of("/\\") == string::npos ? 0 : file.find_last_of("/\\")+1);
  std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c){return (char)tolower(c);});
  string ext = low.substr(low.find_last_of('.') == string::npos ? low.size() : low.find_last_of('.'));
  return ext == ".zip" || ext == ".uproject" || low == "project.godot";
}

void chooseImportSource(const string& source);

// --- file dialog ---

void listDirectory(){
  state.dirs = Filesystem::getDirectories(state.cwd+SEPARATOR+state.path);
  state.files = Filesystem::getFiles(state.cwd+SEPARATOR+state.path);
  //only the files the action takes
  vector<string> files;
  for (const string& file : state.files){
    bool fits = true;
    if (state.fileAction == FileAction::AddModelFile)
      fits = Graphic::isModelFile(file);
    else if (state.fileAction == FileAction::OpenLevel || state.fileAction == FileAction::SaveLevel || state.fileAction == FileAction::ImportMapping)
      fits = Graphic::isLevelFile(file);
    else if (state.fileAction == FileAction::ImportSource)
      fits = isImportFile(file);
    if (fits)
      files.push_back(file);
  }
  state.files.swap(files);
  std::sort(state.dirs.begin(), state.dirs.end());
  std::sort(state.files.begin(), state.files.end());
}

//! the dialog's directory as an absolute path, without . and ..
string absoluteDir(){
  string full = state.cwd+SEPARATOR+state.path;
  std::replace(full.begin(), full.end(), '\\', '/');
  //the root: a drive (C:) or /
  string root;
  size_t pos = 0;
  if (full.size() >= 2 && full[1] == ':'){
    root = full.substr(0, 2);
    pos = 2;
  }
  vector<string> parts;
  while (pos < full.size()){
    size_t end = full.find('/', pos);
    if (end == string::npos)
      end = full.size();
    string part = full.substr(pos, end-pos);
    if (part == ".."){
      if (!parts.empty())
        parts.pop_back();
    }
    else if (!part.empty() && part != ".")
      parts.push_back(part);
    pos = end+1;
  }
  string dir = root;
  for (const string& part : parts)
    dir += SEPARATOR+part;
  return parts.empty() ? dir+SEPARATOR : dir;
}

void openFile(FileAction action){
  state.fileAction = action;
  state.filename[0] = '\0';
  if (action == FileAction::SaveLevel){
    string name = gfx()->getLevelFile();
    name = name.empty() ? "level.json" : name.substr(name.find_last_of("/\\")+1);
    snprintf(state.filename, sizeof(state.filename), "%s", name.c_str());
  }
  listDirectory();
  open(Dialog::File);
}

void changeDir(const string& dir){
  //collapse the path when .. is chosen and the situation is appropriate
  string& path = state.path;
  if (dir == ".." && path.length() > 1 && path[path.length()-1] != '.'){
    size_t n = path.find_last_of(SEPARATOR);
    if (n != path.npos)
      path.erase(n);
    else
      path += ".";
  }
  else
    path += SEPARATOR+dir;
  listDirectory();
}

//! a path relative to the working directory, with slashes: the assets' paths
string assetPathOf(const string& relFile){
  string file = relFile;
  std::replace(file.begin(), file.end(), '\\', '/');
  while (file.compare(0, 2, "./") == 0)
    file.erase(0, 2);
  return file;
}

void openLevel(const string& file){
  if (gfx()->openLevel(file))
    gfx()->frame(nullptr);
}

void ask(Pending pending, const string& file = ""){
  if (!gfx()->isModified()){
    if (pending == Pending::New)
      gfx()->newLevel();
    else
      openLevel(file);
    return;
  }
  state.pending = pending;
  state.pendingFile = file;
  state.askDiscard = true;
}

void acceptFile(){
  string relFile = state.path+SEPARATOR+state.filename;
  switch (state.fileAction){
    case FileAction::OpenLevel:
      ask(Pending::Open, assetPathOf(relFile));
      break;
    case FileAction::SaveLevel:{
      string name = assetPathOf(relFile);
      if (!Graphic::isLevelFile(name))
        name += ".json";
      gfx()->saveLevel(name);
      break;
    }
    case FileAction::AddModelFile:
      gfx()->addModelFile(assetPathOf(relFile));
      break;
    case FileAction::ImportSource:
      chooseImportSource(absoluteDir()+SEPARATOR+state.filename);
      break;
    case FileAction::ImportMapping:
      importState.mapping = absoluteDir()+SEPARATOR+state.filename;
      break;
  }
  close();
}

void fileDialog(){
  if (beginDialog("Choose a file", 50, 30)){
    ImGui::TextWrapped("%s", absoluteDir().c_str());
    const ImGuiStyle& style = ImGui::GetStyle();
    const float half = (ImGui::GetContentRegionAvail().x - style.ItemSpacing.x)/2;
    const ImVec2 listSize(half, -2*ImGui::GetFrameHeightWithSpacing());
    string dir;
    if (ImGui::BeginListBox("##dirs", listSize)){
      for (const string& entry : state.dirs){
        if (ImGui::Selectable(entry.c_str()))
          dir = entry;
      }
      ImGui::EndListBox();
    }
    ImGui::SameLine();
    bool accept = false;
    if (ImGui::BeginListBox("##files", listSize)){
      for (const string& entry : state.files){
        if (ImGui::Selectable(entry.c_str(), entry == state.filename, ImGuiSelectableFlags_AllowDoubleClick)){
          snprintf(state.filename, sizeof(state.filename), "%s", entry.c_str());
          accept = ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
        }
      }
      ImGui::EndListBox();
    }
    //after the lists, which it changes
    if (!dir.empty())
      changeDir(dir);
    ImGui::SetNextItemWidth(-FLT_MIN);
    if (ImGui::InputText("##file", state.filename, sizeof(state.filename), ImGuiInputTextFlags_EnterReturnsTrue))
      accept = true;
    ImGui::BeginDisabled(state.filename[0] == '\0');
    if (ImGui::Button("OK", ImVec2(6*ImGui::GetFontSize(), 0)))
      accept = true;
    ImGui::EndDisabled();
    ImGui::SameLine();
    if (ImGui::Button("Abort", ImVec2(6*ImGui::GetFontSize(), 0)))
      close();
    //a project is often a folder
    if (state.fileAction == FileAction::ImportSource){
      ImGui::SameLine();
      if (ImGui::Button("This folder")){
        chooseImportSource(absoluteDir());
        close();
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Import the folder shown (a project's folder)");
    }
    if (accept && state.filename[0] != '\0')
      acceptFile();
  }
  ImGui::End();
}

void discardQuestion(){
  if (state.askDiscard){
    ImGui::OpenPopup("Discard the changes?");
    state.askDiscard = false;
  }
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
  if (ImGui::BeginPopupModal("Discard the changes?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)){
    ImGui::TextUnformatted("The level has changes that aren't saved.");
    const ImVec2 size(8*ImGui::GetFontSize(), 0);
    if (ImGui::Button("Discard", size)){
      if (state.pending == Pending::New)
        gfx()->newLevel();
      else if (state.pending == Pending::Open)
        openLevel(state.pendingFile);
      state.pending = Pending::None;
      ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel", size) || ImGui::IsKeyPressed(ImGuiKey_Escape)){
      state.pending = Pending::None;
      ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
  }
}

// --- the arrow keys ---

void openOptions(){
  state.plane = (int)Editor::instance()->getEditPlane();
  state.gridStep = Editor::instance()->getGridStep();
  open(Dialog::Options);
}

void optionsDialog(){
  if (beginDialog("Arrow keys", 22, 9)){
    ImGui::Combo("Edit plane", &state.plane, PLANE_NAMES, IM_ARRAYSIZE(PLANE_NAMES));
    ImGui::InputFloat("Grid step", &state.gridStep);
    if (ImGui::Button("OK", ImVec2(6*ImGui::GetFontSize(), 0))){
      Editor::instance()->setEditPlane((Editor::Plane)state.plane);
      Editor::instance()->setGridStep(state.gridStep);
      close();
    }
  }
  ImGui::End();
}

// --- materials ---

bool colorEdit(const char* label, CGE::Color& color, bool alpha){
  float c[4] = {color.r, color.g, color.b, color.a};
  bool edited = alpha ? ImGui::ColorEdit4(label, c) : ImGui::ColorEdit3(label, c);
  if (edited)
    color = CGE::Color(c[0], c[1], c[2], alpha ? c[3] : color.a);
  return edited;
}

typedef std::shared_ptr<MaterialTexture> (Material::*TextureGetter)() const;

//! a material's texture: a small picture, the list of the level's textures, and images dropped from the assets
void textureSlot(Material& mat, const char* label, int kind){
  const std::shared_ptr<MaterialTexture>* current = nullptr;
  switch (kind){
    case 0: current = &mat.getDiffuseTexture(); break;
    case 1: current = &mat.getMetallicRoughnessTexture(); break;
    case 2: current = &mat.getNormalTexture(); break;
    case 3: current = &mat.getOcclusionTexture(); break;
    default: current = &mat.getEmissiveTexture(); break;
  }
  auto set = [&](const std::shared_ptr<MaterialTexture>& texture){
    switch (kind){
      case 0: mat.setDiffuseTexture(texture); break;
      case 1: mat.setMetallicRoughnessTexture(texture); break;
      case 2: mat.setNormalTexture(texture); break;
      case 3: mat.setOcclusionTexture(texture); break;
      default: mat.setEmissiveTexture(texture); break;
    }
    changed();
  };
  ImGui::PushID(kind);
  const float size = ImGui::GetFrameHeight();
  CGE::Gfx::Texture* shown = *current ? (*current)->getTexture(*CGE::Engine::instance()->getRenderDevice()) : nullptr;
  if (shown)
    ImGui::Image(ImGui_ImplCGE_TextureID(shown), ImVec2(size, size));
  else
    ImGui::Dummy(ImVec2(size, size));
  if (shown && ImGui::IsItemHovered()){
    ImGui::BeginTooltip();
    ImGui::Image(ImGui_ImplCGE_TextureID(shown), ImVec2(12*size, 12*size));
    ImGui::EndTooltip();
  }
  ImGui::SameLine();
  string name = *current ? level().getTextureName(current->get()) : "";
  if (*current && name.empty())
    name = (*current)->getName();
  ImGui::SetNextItemWidth(ImGui::CalcItemWidth()-size-ImGui::GetStyle().ItemSpacing.x);
  if (ImGui::BeginCombo(label, *current ? name.c_str() : "(none)")){
    if (ImGui::Selectable("(none)", !*current))
      set(nullptr);
    for (const auto& entry : level().getTextures()){
      if (ImGui::Selectable(entry.first.c_str(), entry.second == *current))
        set(entry.second);
    }
    ImGui::EndCombo();
  }
  if (ImGui::BeginDragDropTarget()){
    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(PAYLOAD_IMAGE)){
      string file((const char*)payload->Data, payload->DataSize);
      string error;
      std::shared_ptr<MaterialTexture> texture = level().loadTexture(file, &error);
      if (texture)
        set(texture);
      else
        gfx()->setMessage(error);
    }
    ImGui::EndDragDropTarget();
  }
  if (ImGui::IsItemHovered() && !ImGui::IsPopupOpen(label))
    ImGui::SetTooltip("Drop an image from the Assets here");
  ImGui::PopID();
}

//! a material's settings, changed where they are shown
void materialEditor(Material& mat){
  int shading = mat.isMetallicRoughness() ? 1 : 0;
  const char* shadings[] = {"Phong", "Metallic-roughness"};
  if (ImGui::Combo("Shading", &shading, shadings, 2)){
    mat.setShading(shading ? Material::Shading::MetallicRoughness : Material::Shading::Phong);
    changed();
  }
  CGE::Color base = mat.getDiffuse();
  base.a = mat.getOpacity();
  if (colorEdit(mat.isMetallicRoughness() ? "Base colour" : "Diffuse", base, true)){
    mat.setDiffuse(CGE::Color(base.r, base.g, base.b, 1));
    mat.setOpacity(base.a);
    changed();
  }
  if (mat.isMetallicRoughness()){
    float metallic = mat.getMetallic();
    if (ImGui::SliderFloat("Metallic", &metallic, 0, 1)){
      mat.setMetallic(metallic);
      changed();
    }
    float roughness = mat.getRoughness();
    if (ImGui::SliderFloat("Roughness", &roughness, 0, 1)){
      mat.setRoughness(roughness);
      changed();
    }
    int model = (int)mat.getDiffuseModel();
    const char* models[] = {"Lambert (glTF)", "Burley (Godot)"};
    if (ImGui::Combo("Diffuse light", &model, models, 2)){
      mat.setDiffuseModel((Material::DiffuseModel)model);
      changed();
    }
    CGE::Color emissive = mat.getEmissive();
    if (colorEdit("Emissive", emissive, false)){
      mat.setEmissive(emissive);
      changed();
    }
    float strength = mat.getEmissiveStrength();
    if (ImGui::DragFloat("Emissive strength", &strength, 0.05f, 0, 100)){
      mat.setEmissiveStrength(strength);
      changed();
    }
    float scale = mat.getNormalScale();
    if (ImGui::SliderFloat("Normal scale", &scale, 0, 2)){
      mat.setNormalScale(scale);
      changed();
    }
    float occlusion = mat.getOcclusionStrength();
    if (ImGui::SliderFloat("Occlusion", &occlusion, 0, 1)){
      mat.setOcclusionStrength(occlusion);
      changed();
    }
  }
  else{
    CGE::Color specular = mat.getSpecular();
    if (colorEdit("Specular", specular, false)){
      mat.setSpecular(specular);
      changed();
    }
    float power = mat.getPower();
    if (ImGui::SliderFloat("Shininess", &power, 1, 128)){
      mat.setPower(power);
      changed();
    }
  }
  const char* modes[] = {"Default", "Opaque", "Mask", "Blend"};
  int mode = (int)mat.getAlphaMode();
  if (ImGui::Combo("Alpha", &mode, modes, 4)){
    mat.setAlphaMode((Material::AlphaMode)mode);
    changed();
  }
  if (mat.getAlphaMode() == Material::AlphaMode::Mask){
    float cutoff = mat.getAlphaCutoff();
    if (ImGui::SliderFloat("Alpha cutoff", &cutoff, 0, 1)){
      mat.setAlphaCutoff(cutoff);
      changed();
    }
  }
  bool doubleSided = mat.isDoubleSided();
  if (ImGui::Checkbox("Double-sided", &doubleSided)){
    mat.setDoubleSided(doubleSided);
    changed();
  }
  ImGui::SeparatorText("Textures");
  textureSlot(mat, mat.isMetallicRoughness() ? "Base colour##tex" : "Diffuse##tex", 0);
  if (mat.isMetallicRoughness()){
    textureSlot(mat, "Metallic-roughness##tex", 1);
    textureSlot(mat, "Normal##tex", 2);
    textureSlot(mat, "Occlusion##tex", 3);
    textureSlot(mat, "Emissive##tex", 4);
  }
}

// --- the inspector ---

//! the model's own nodes below a copy, with the names of their meshes and skins
void nodeTree(SceneNode* node){
  string label = nodeLabel(node);
  if (node->getType() == SceneNode::MESH && ((Model*)node)->getMesh()){
    Model* model = (Model*)node;
    label += "  [mesh "+model->getMesh()->getName()+"]";
    if (const CGE::Skin* skin = model->getSkin())
      label += "  [skin "+skin->getName()+", "+std::to_string(skin->getNumJoints())+" joints]";
  }
  ImGui::PushID(node);
  ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow;
  if (node->getChildren().empty())
    flags |= ImGuiTreeNodeFlags_Leaf;
  if (ImGui::TreeNodeEx(label.c_str(), flags)){
    for (SceneNode* child : node->getChildren()){
      if (!level().isLevelNode(child))
        nodeTree(child);
    }
    ImGui::TreePop();
  }
  ImGui::PopID();
}

//! the model's animations: a list, play and stop with a cross-fade, the speed and the time
void animationControls(const ModelFile& file, SceneNode* node){
  AnimationPlayer* player = gfx()->getPlayer(node);
  if (!player)
    return;
  const vector<AnimationClip>& clips = file.getAnimations();
  //the choices stay for the next model
  static int selected = 0;
  static bool loop = true;
  static float fade = 0.3f;
  if (selected >= (int)clips.size())
    selected = 0;
  const float rows = (float)(std::min)((size_t)6, clips.size());
  if (ImGui::BeginListBox("##animations", ImVec2(-FLT_MIN, rows*ImGui::GetTextLineHeightWithSpacing()+ImGui::GetStyle().FramePadding.y*2))){
    for (size_t i = 0; i < clips.size(); ++i){
      ImGui::PushID((int)i);
      char label[256];
      snprintf(label, sizeof(label), "%s (%.2f s, %d channels)", clips[i].getName().c_str(), clips[i].getDuration(),
        (int)clips[i].getChannels().size());
      if (ImGui::Selectable(label, selected == (int)i, ImGuiSelectableFlags_AllowDoubleClick)){
        selected = (int)i;
        if (ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
          player->play(&clips[i], loop ? AnimationPlayer::Mode::Loop : AnimationPlayer::Mode::Once, fade);
      }
      ImGui::PopID();
    }
    ImGui::EndListBox();
  }
  if (ImGui::Button("Play"))
    player->play(&clips[selected], loop ? AnimationPlayer::Mode::Loop : AnimationPlayer::Mode::Once, fade);
  ImGui::SameLine();
  if (ImGui::Button("Stop"))
    player->stop(fade);
  ImGui::SameLine();
  ImGui::Checkbox("Loop", &loop);
  ImGui::SliderFloat("Fade", &fade, 0, 2, "%.1f s");
  float speed = player->getSpeed();
  if (ImGui::SliderFloat("Speed", &speed, -2, 2, "%.2f"))
    player->setSpeed(speed);
  ImGui::SameLine();
  if (ImGui::SmallButton("1x"))
    player->setSpeed(1);
  const AnimationClip* clip = player->getClip();
  if (clip){
    float time = player->getTime();
    if (ImGui::SliderFloat("Time", &time, 0, clip->getDuration(), "%.2f s")){
      player->setTime(time);
      player->apply();
    }
    const char* what = player->isPlaying() ? "playing" : "at its end";
    if (player->getFadeWeight() < 1)
      ImGui::Text("%s: fading in (%.0f%%)", clip->getName().c_str(), player->getFadeWeight()*100);
    else
      ImGui::Text("%s: %s", clip->getName().c_str(), what);
  }
  else
    ImGui::TextDisabled(player->getFadeWeight() < 1 ? "Fading back to the rest pose" : "Nothing plays");
  ImGui::TextDisabled("The level keeps the rest pose");
}

//! the scale with all three axes changed by the factor of the one that changed most
void uniformScale(const float before[3], float after[3]){
  int axis = -1;
  float most = 0;
  for (int i = 0; i < 3; ++i){
    float change = fabsf(after[i]-before[i]);
    if (change > most){
      most = change;
      axis = i;
    }
  }
  if (axis < 0)
    return;
  if (fabsf(before[axis]) < 1e-6f){
    after[0] = after[1] = after[2] = after[axis];
    return;
  }
  float factor = after[axis]/before[axis];
  for (int i = 0; i < 3; ++i)
    after[i] = before[i]*factor;
}

//! the node's place, turn and size relative to its parent
void transformEditor(SceneNode* node){
  float m[16];
  memcpy(m, node->getTrafo().getData(), sizeof(m));
  float t[3], r[3], s[3];
  ImGuizmo::DecomposeMatrixToComponents(m, t, r, s);
  //the angles stay as typed while they're edited (they aren't unique)
  bool editing = state.eulerNode == node;
  //-0.000 shows as 0.000
  for (int i = 0; i < 3; ++i)
    t[i] = fabsf(t[i]) < 0.0005f ? 0.0f : t[i];
  if (!editing){
    //tiny angles show as 0.0, not -0.0
    for (int i = 0; i < 3; ++i)
      state.euler[i] = fabsf(r[i]) < 0.05f ? 0.0f : r[i];
  }
  bool edited = false;
  float step = Editor::instance()->getGridStep();
  edited |= ImGui::DragFloat3("Position", t, step > 0 ? step*0.05f : 0.01f);
  edited |= ImGui::DragFloat3("Rotation", state.euler, 0.5f, 0, 0, "%.1f");
  bool rotationActive = ImGui::IsItemActive();
  float before[3] = {s[0], s[1], s[2]};
  if (ImGui::DragFloat3("Scale", s, 0.01f)){
    if (Editor::instance()->isUniform())
      uniformScale(before, s);
    edited = true;
  }
  ImGui::SameLine();
  bool uniform = Editor::instance()->isUniform();
  if (ImGui::Checkbox("##uniform", &uniform))
    Editor::instance()->setUniform(uniform);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Uniform: the three axes scale together");
  state.eulerNode = rotationActive ? node : nullptr;
  if (edited){
    ImGuizmo::RecomposeMatrixFromComponents(t, state.euler, s, m);
    node->setTrafo(Matrix(m));
    changed();
  }
  if (ImGui::SmallButton("Reset")){
    node->setTrafo(Matrix(Matrix::Translation, node->getTrafo().getTranslation()));
    changed();
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("On the grid")){
    Matrix mat = node->getTrafo();
    Vec3f at = Editor::instance()->snapPoint(mat.getTranslation());
    float* d = (float*)mat.getData();
    d[12] = at.x;
    d[13] = roundf(at.y/(step > 0 ? step : 1))*(step > 0 ? step : 1);
    d[14] = at.z;
    node->setTrafo(mat);
    changed();
  }
}

//! the game's data of a node: keys and values (but those shown as the object type's, hidden)
void propertiesEditor(Level::NodeInfo& info, const vector<string>& hidden){
  int remove = -1;
  if (ImGui::BeginTable("##properties", 3, ImGuiTableFlags_SizingStretchProp)){
    ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthStretch, 1);
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 1.5f);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
    for (size_t i = 0; i < info.properties.size(); ++i){
      if (std::find(hidden.begin(), hidden.end(), info.properties[i].first) != hidden.end())
        continue;
      ImGui::PushID((int)i);
      ImGui::TableNextRow();
      ImGui::TableNextColumn();
      ImGui::SetNextItemWidth(-FLT_MIN);
      if (inputString("##key", info.properties[i].first))
        changed();
      ImGui::TableNextColumn();
      ImGui::SetNextItemWidth(-FLT_MIN);
      if (inputString("##value", info.properties[i].second))
        changed();
      ImGui::TableNextColumn();
      if (ImGui::SmallButton("x"))
        remove = (int)i;
      ImGui::PopID();
    }
    ImGui::EndTable();
  }
  if (remove >= 0){
    info.properties.erase(info.properties.begin()+remove);
    changed();
  }
  if (ImGui::SmallButton("Add a property")){
    string key = "key";
    for (int n = 2; ; ++n){
      bool taken = false;
      for (const auto& property : info.properties)
        taken = taken || property.first == key;
      if (!taken)
        break;
      key = "key"+std::to_string(n);
    }
    info.properties.emplace_back(key, "");
    changed();
  }
}

//! the materials of a copy of a model: the model's, shared by its copies, or one of the level's in its place
void modelMaterials(SceneNode* node, ModelFile& file){
  vector<Material*> slots = Level::getMaterialSlots(file);
  if (slots.empty()){
    ImGui::TextDisabled("none");
    return;
  }
  for (size_t i = 0; i < slots.size(); ++i){
    ImGui::PushID((int)i);
    Material* drawn = level().getMaterial(node, (int)i);
    bool own = drawn == slots[i];
    string label = nodeLabel(node);
    label = std::to_string(i)+": "+(slots[i]->getName().empty() ? "(no name)" : slots[i]->getName());
    if (!own)
      label += " -> "+drawn->getName();
    if (ImGui::TreeNode("##slot", "%s", label.c_str())){
      //which material this copy draws
      string current = own ? "The model's (all copies)" : drawn->getName();
      if (ImGui::BeginCombo("Material", current.c_str())){
        if (ImGui::Selectable("The model's (all copies)", own)){
          level().assignMaterial(node, (int)i, nullptr);
          changed();
        }
        for (const std::unique_ptr<Material>& mat : level().getMaterials()){
          if (ImGui::Selectable(mat->getName().c_str(), mat.get() == drawn)){
            level().assignMaterial(node, (int)i, mat.get());
            changed();
          }
        }
        ImGui::EndCombo();
      }
      if (own){
        if (ImGui::SmallButton("Make one of the level's for this copy")){
          Material* copy = level().addMaterial(file.getMaterials().empty() ? "Material" : slots[i]->getName(), slots[i]);
          level().assignMaterial(node, (int)i, copy);
          changed();
        }
        ImGui::SameLine();
        const Material* original = level().getOriginal(slots[i]);
        ImGui::BeginDisabled(!original);
        if (ImGui::SmallButton("As in the file") && original){
          *slots[i] = *original;
          changed();
        }
        ImGui::EndDisabled();
        ImGui::TextDisabled("Changes show on every copy of the model");
      }
      else
        ImGui::TextDisabled("One of the level's materials (see Level)");
      materialEditor(*drawn);
      ImGui::TreePop();
    }
    ImGui::PopID();
  }
}

//! a camera's projection, and the view through it
void cameraEditor(SceneNode* node, Level::CameraInfo& camera){
  if (ImGui::SliderFloat("Field of view", &camera.fov, 5, 150, "%.0f deg"))
    changed();
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Vertical, in degrees");
  if (ImGui::DragFloat("Near", &camera.nearDist, 0.01f, 0.001f, camera.farDist, "%.3f")){
    camera.nearDist = (std::max)(camera.nearDist, 0.001f);
    changed();
  }
  if (ImGui::DragFloat("Far", &camera.farDist, 1, camera.nearDist, 1e6f, "%.1f")){
    camera.farDist = (std::max)(camera.farDist, camera.nearDist+0.001f);
    changed();
  }
  bool start = level().getStartCamera() == node;
  if (ImGui::Checkbox("The level's start camera", &start)){
    level().setStartCamera(start ? node : nullptr);
    changed();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The camera a game starts with (Level::getStartCamera): the one marked, else the first");
  if (ImGui::Button("Look through it"))
    gfx()->lookThrough(node);
  ImGui::SameLine();
  if (ImGui::Button("Set it from the view")){
    gfx()->cameraFromView(node);
    changed();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The camera goes where the view is, and looks as it does");
  ImGui::BeginDisabled(!gfx()->hasSavedView());
  if (ImGui::Button("Back to the editor's view"))
    gfx()->restoreView();
  ImGui::EndDisabled();
  ImGui::TextDisabled("It looks along the node's -z axis");
}

//! the collision layers as their numbers, chosen in a popup; true if they changed
bool layersEdit(const char* label, unsigned& layers, const char* tooltip){
  string text;
  for (int i = 0; i < 32; ++i){
    if (layers & (1u << i))
      text += (text.empty() ? "" : ", ")+std::to_string(i+1);
  }
  if (text.empty())
    text = "none";
  else if (layers == ~0u)
    text = "all";
  bool edited = false;
  ImGui::PushID(label);
  if (ImGui::Button((text+"###layers").c_str(), ImVec2(ImGui::CalcItemWidth(), 0)))
    ImGui::OpenPopup("layers");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("%s", tooltip);
  ImGui::SameLine(0, ImGui::GetStyle().ItemInnerSpacing.x);
  ImGui::TextUnformatted(label);
  if (ImGui::BeginPopup("layers")){
    if (ImGui::BeginTable("bits", 8)){
      for (int i = 0; i < 32; ++i){
        ImGui::TableNextColumn();
        bool on = (layers & (1u << i)) != 0;
        if (ImGui::Checkbox(std::to_string(i+1).c_str(), &on)){
          layers ^= 1u << i;
          edited = true;
        }
      }
      ImGui::EndTable();
    }
    ImGui::EndPopup();
  }
  ImGui::PopID();
  return edited;
}

//! a node's body and collider
void physicsEditor(SceneNode* node, Level::NodeInfo& info){
  typedef PhysicsBody::Type Type;
  typedef Collider::Shape Shape;
  PhysicsBody& body = info.body;
  const char* types[] = {"None", "Static", "Kinematic", "Character", "Rigid", "Area"};
  const char* typeTips[] = {"No body", "Stays where it is: the ground, a wall", "Moved by a script or an animation, and moves what is in its way: a door, a lift",
    "Walks by its script (velocity and moveAndSlide) and slides along what it hits", "Falls and is pushed around", "Tells its script what comes into it (bodyEntered, bodyExited)"};
  bool edited = false;
  if (ImGui::BeginCombo("Body", types[(int)body.type])){
    for (int i = 0; i < IM_ARRAYSIZE(types); ++i){
      if (ImGui::Selectable(types[i], (int)body.type == i)){
        body.type = (Type)i;
        //what moves isn't baked
        if (body.type == Type::Kinematic || body.type == Type::Character || body.type == Type::Rigid)
          node->setStatic(false);
        edited = true;
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", typeTips[i]);
    }
    ImGui::EndCombo();
  }
  auto tip = [](const char* text){
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("%s", text);
  };
  auto drag = [&](const char* label, float& value, float speed, float lo, float hi, const char* format, const char* text){
    if (ImGui::DragFloat(label, &value, speed, lo, hi, format)){
      value = (std::min)((std::max)(value, lo), hi);
      edited = true;
    }
    tip(text);
  };
  if (body.type != Type::None){
    if (body.type != Type::Area)
      edited = layersEdit("Layers", body.layer, "The collision layers it is in") || edited;
    if (body.type == Type::Character || body.type == Type::Rigid || body.type == Type::Area)
      edited = layersEdit("Collides with", body.mask, "The layers of what stops it, or what an area sees") || edited;
  }
  if (body.type == Type::Static || body.type == Type::Kinematic || body.type == Type::Rigid){
    drag("Friction", body.friction, 0.01f, 0, 10, "%.2f", "Two bodies rub with the lower one of the two");
    drag("Bounce", body.bounce, 0.01f, 0, 1, "%.2f", "0: it stops, 1: it bounces as fast as it came");
  }
  if (body.type == Type::Character){
    drag("Steepest slope", body.maxSlope, 0.5f, 0, 89, "%.0f deg", "What is steeper is a wall");
    drag("Hold on the floor", body.snap, 0.01f, 0, 10, "%.2f", "How far below its feet the floor may be when it walks downhill");
    drag("Step height", body.stepHeight, 0.01f, 0, 10, "%.2f", "The highest step it walks up by itself; 0: none");
  }
  if (body.type == Type::Rigid){
    drag("Mass", body.mass, 0.1f, 0.001f, 1e6f, "%.2f kg", "In kilograms");
    drag("Gravity", body.gravityScale, 0.01f, -100, 100, "%.2f", "Times the project's gravity");
    drag("Damping", body.linearDamp, 0.01f, 0, 100, "%.2f", "The share of its speed that it loses per second");
    drag("Turning damping", body.angularDamp, 0.01f, 0, 100, "%.2f", "The share of its turning that it loses per second");
    edited = ImGui::Checkbox("Doesn't turn", &body.lockRotation) || edited;
    edited = ImGui::Checkbox("Small and fast", &body.continuous) || edited;
    tip("It doesn't pass through thin things");
    edited = ImGui::Checkbox("Its own centre of mass", &body.ownCentre) || edited;
    tip("Off: in the middle of its colliders");
    if (body.ownCentre)
      edited = ImGui::DragFloat3("Centre of mass", &body.centre.x, 0.01f, 0, 0, "%.2f") || edited;
  }

  Collider& collider = info.collider;
  const char* shapes[] = {"None", "Box", "Sphere", "Capsule", "Cylinder", "Convex hull", "Mesh"};
  const char* shapeTips[] = {"No collider here", "Around the node's origin", "Around the node's origin", "Upright, around the node's origin", "Upright, around the node's origin",
    "The convex shape around the model's points", "The model's triangles: for what doesn't move"};
  if (ImGui::BeginCombo("Collider", shapes[(int)collider.shape])){
    for (int i = 0; i < IM_ARRAYSIZE(shapes); ++i){
      if (ImGui::Selectable(shapes[i], (int)collider.shape == i)){
        ModelFile* file = level().getModelFile(node);
        if (collider.shape == Shape::None && file){
          //as large as the model
          Vec3f size = file->getBounds().getMax()-file->getBounds().getMin();
          collider.size = size;
          collider.height = size.y;
          collider.radius = (std::max)(size.x, size.z)/2;
        }
        collider.shape = (Shape)i;
        edited = true;
      }
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", shapeTips[i]);
    }
    ImGui::EndCombo();
  }
  if (collider.shape == Shape::Box && ImGui::DragFloat3("Size", &collider.size.x, 0.01f, 0, 1e6f, "%.2f")){
    collider.size = Vec3f((std::max)(collider.size.x, 0.0f), (std::max)(collider.size.y, 0.0f), (std::max)(collider.size.z, 0.0f));
    edited = true;
  }
  if (collider.shape == Shape::Sphere || collider.shape == Shape::Capsule || collider.shape == Shape::Cylinder)
    drag("Radius", collider.radius, 0.01f, 0, 1e6f, "%.2f", "In the node's space: its scale counts");
  if (collider.shape == Shape::Capsule || collider.shape == Shape::Cylinder)
    drag("Height", collider.height, 0.01f, 0, 1e6f, "%.2f", "The whole height, a capsule's with its round ends");
  if (collider.shape == Shape::Hull || collider.shape == Shape::Mesh){
    if (!collider.points.empty()){
      ImGui::TextDisabled("%d points of its own", (int)collider.points.size());
      ImGui::SameLine();
      if (ImGui::SmallButton("Take a model's")){
        collider.points.clear();
        edited = true;
      }
    }
    else{
      edited = inputString("Of the model", collider.model, ImGuiInputTextFlags_EnterReturnsTrue) || edited;
      tip("A model file (an asset); empty: the node's own model");
    }
  }
  if (collider.shape != Shape::None && body.type == Type::None){
    SceneNode* owner = node->getParent();
    while (owner && !(level().getInfo(owner) && level().getInfo(owner)->body.type != Type::None))
      owner = owner->getParent();
    if (owner)
      ImGui::TextDisabled("Belongs to the body %s", owner->getName().c_str());
    else
      ImGui::TextDisabled("Stands still by itself: there is no body above it");
  }
  if (edited)
    changed();
}

//! what is listened to in the editor: a node's sound or one of the assets
struct Preview{
  std::unique_ptr<CGE::AudioPlayer> player;
  string file;
} preview;

bool isListening(const string& file){
  return preview.player && preview.file == file && preview.player->isPlaying();
}

//! plays a sound file as it is, or stops it
void listenTo(const string& file, const SoundSource& source = SoundSource()){
  bool stop = isListening(file);
  preview.player.reset();
  if (stop || file.empty())
    return;
  CGE::Audio* audio = CGE::Engine::instance()->getAudio();
  if (!audio || !audio->isOpen())
    return gfx()->setMessage("There is no audio output");
  vector<uint8_t> data;
  if (CGE::Assets::load(file, data))
    preview.player = audio->createPlayer(std::move(data));
  if (!preview.player)
    return gfx()->setMessage(file+" can't be read as a sound");
  preview.file = file;
  preview.player->setVolume(SoundSource::gainOf(source.volumeDb));
  preview.player->setPitch(source.pitch);
  preview.player->play(source.loop);
}

//! a node's sound
void soundEditor(SoundSource& sound){
  bool edited = false;
  auto tip = [](const char* text){
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("%s", text);
  };
  auto drag = [&](const char* label, float& value, float speed, float lo, float hi, const char* format, const char* text){
    if (ImGui::DragFloat(label, &value, speed, lo, hi, format)){
      value = (std::min)((std::max)(value, lo), hi);
      edited = true;
    }
    tip(text);
  };
  edited = inputString("File", sound.file, ImGuiInputTextFlags_EnterReturnsTrue) || edited;
  tip("A sound file (an asset): WAV, Ogg Vorbis, MP3 or FLAC; drop one here. Empty: no sound");
  if (ImGui::BeginDragDropTarget()){
    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(PAYLOAD_SOUND)){
      sound.file.assign((const char*)payload->Data, payload->DataSize);
      edited = true;
    }
    ImGui::EndDragDropTarget();
  }
  ImGui::BeginDisabled(sound.file.empty());
  if (ImGui::Button(isListening(sound.file) ? "Stop###listen" : "Listen###listen"))
    listenTo(sound.file, sound);
  ImGui::EndDisabled();
  tip("Plays it here, as near by");
  if (!sound.file.empty() && !CGE::Assets::exists(sound.file))
    ImGui::TextColored(ImVec4(1, 0.4f, 0.3f, 1), "There is no such file");
  edited = ImGui::Checkbox("In space", &sound.spatial) || edited;
  tip("It is heard from the node's place, quieter far away. Off: the same everywhere, e.g. music");
  edited = ImGui::Checkbox("Starts by itself", &sound.autoplay) || edited;
  tip("Else a script plays it: node:play()");
  edited = ImGui::Checkbox("Loop", &sound.loop) || edited;
  int group = sound.group == CGE::AudioGroup::Music ? 1 : 0;
  if (ImGui::Combo("Group", &group, "Sounds\0Music\0")){
    sound.group = group == 1 ? CGE::AudioGroup::Music : CGE::AudioGroup::Sound;
    edited = true;
  }
  drag("Volume", sound.volumeDb, 0.1f, -80, 24, "%.1f dB", "0: as the file is; -6: half of it");
  drag("Pitch", sound.pitch, 0.01f, 0.01f, 4, "%.2f", "Times its speed and pitch");
  if (sound.spatial){
    int falloff = (int)sound.falloff;
    if (ImGui::Combo("Falloff", &falloff, "Inverse\0Inverse square\0Logarithmic\0None\0")){
      sound.falloff = (SoundSource::Falloff)falloff;
      edited = true;
    }
    tip("How it gets quieter with the distance. Inverse: half as loud at twice the distance");
    drag("Unit size", sound.unitSize, 0.1f, 0.1f, 1e5f, "%.1f", "The distance at which it has its volume");
    drag("Loudest", sound.maxDb, 0.1f, -24, 6, "%.1f dB", "The most it gets near by");
    drag("Heard up to", sound.maxDistance, 0.5f, 0, 1e6f, "%.1f", "It fades towards this distance, and isn't heard from there on; 0: no end");
    drag("Panning", sound.panning, 0.01f, 0, 3, "%.2f", "How much it comes from its side; 0: from the middle");
    drag("Dull far away", sound.filterDb, 0.5f, -80, 0, "%.0f dB", "How much is taken from its high tones far away; 0: nothing");
    drag("High tones from", sound.filterCutoff, 50, 100, 20500, "%.0f Hz", "What is above it gets duller");
  }
  if (edited)
    changed();
}

//! "r g b [a]" as numbers; false if it isn't
bool parseColor(const string& text, float rgba[4]){
  float values[4] = {0, 0, 0, 1};
  int count = 0;
  const char* p = text.c_str();
  while (*p && count < 4){
    char* end = nullptr;
    float value = strtof(p, &end);
    if (end == p)
      break;
    values[count++] = value;
    p = end;
  }
  if (count < 3)
    return false;
  memcpy(rgba, values, sizeof(values));
  return true;
}

string formatNumber(double value){
  char text[32];
  snprintf(text, sizeof(text), "%g", value);
  //the C locale's decimal separator may not be a point
  for (char* c = text; *c; ++c){
    if (*c == ',')
      *c = '.';
  }
  return text;
}

//! a field for a property of an object type; true if the value changed
bool typedProperty(SceneNode* node, const ObjectType::Property& property, string& value){
  const char* label = property.name.c_str();
  bool edited = false;
  bool ranged = property.min < property.max;
  switch (property.kind){
    case ObjectType::Kind::Boolean:{
      bool on = value == "true";
      if (ImGui::Checkbox(label, &on)){
        value = on ? "true" : "false";
        edited = true;
      }
      break;
    }
    case ObjectType::Kind::Integer:{
      int number = atoi(value.c_str());
      if (ranged ? ImGui::SliderInt(label, &number, (int)property.min, (int)property.max) : ImGui::DragInt(label, &number)){
        value = std::to_string(number);
        edited = true;
      }
      break;
    }
    case ObjectType::Kind::Number:{
      float number = (float)atof(value.c_str());
      float speed = ranged ? (property.max-property.min)/200.0f : 0.05f;
      if (ImGui::DragFloat(label, &number, speed, ranged ? property.min : 0, ranged ? property.max : 0, "%.3g")){
        value = formatNumber(number);
        edited = true;
      }
      break;
    }
    case ObjectType::Kind::Choice:
      if (ImGui::BeginCombo(label, value.c_str())){
        for (const string& choice : property.choices){
          if (ImGui::Selectable(choice.c_str(), choice == value)){
            value = choice;
            edited = true;
          }
        }
        ImGui::EndCombo();
      }
      break;
    case ObjectType::Kind::Color:{
      float rgba[4] = {1, 1, 1, 1};
      int parts = 0;
      for (const char* p = value.c_str(); *p; ++p){
        if ((p == value.c_str() || *(p-1) == ' ') && *p != ' ')
          ++parts;
      }
      parseColor(value, rgba);
      bool alpha = parts == 4;
      if (alpha ? ImGui::ColorEdit4(label, rgba) : ImGui::ColorEdit3(label, rgba)){
        value = formatNumber(rgba[0])+" "+formatNumber(rgba[1])+" "+formatNumber(rgba[2]);
        if (alpha)
          value += " "+formatNumber(rgba[3]);
        edited = true;
      }
      break;
    }
    case ObjectType::Kind::Node:
      if (ImGui::BeginCombo(label, value.empty() ? "(none)" : value.c_str())){
        if (ImGui::Selectable("(none)", value.empty())){
          value.clear();
          edited = true;
        }
        for (SceneNode* other : level().getNodes()){
          if (other == node || other->getName().empty())
            continue;
          ImGui::PushID(other);
          string name = other->getName();
          string type = level().getObjectType(other);
          if (ImGui::Selectable((type.empty() ? name : name+"  ("+type+")").c_str(), name == value)){
            value = name;
            edited = true;
          }
          ImGui::PopID();
        }
        ImGui::EndCombo();
      }
      break;
    default:
      edited = inputString(label, value);
      if (property.kind == ObjectType::Kind::Asset && ImGui::BeginDragDropTarget()){
        //an asset dropped from the Assets
        for (const char* type : {PAYLOAD_MODEL, PAYLOAD_IMAGE, PAYLOAD_SOUND}){
          if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(type)){
            value = string((const char*)payload->Data, payload->DataSize);
            edited = true;
          }
        }
        ImGui::EndDragDropTarget();
      }
      break;
  }
  if (!property.description.empty() && ImGui::IsItemHovered())
    ImGui::SetTooltip("%s", property.description.c_str());
  string why;
  if (!ObjectTypes::isValid(property, value, &why))
    ImGui::TextColored(ImVec4(1, 0.4f, 0.3f, 1), "%s", why.c_str());
  else if (property.kind == ObjectType::Kind::Node && !value.empty() && !level().findNode(value))
    ImGui::TextColored(ImVec4(1, 0.4f, 0.3f, 1), "The level has no node %s", value.c_str());
  return edited;
}

//! the node's object type and its properties
void objectEditor(SceneNode* node, Level::NodeInfo& info){
  const ObjectTypes& types = gfx()->getTypes();
  const ObjectType* type = types.find(info.type);
  string current = info.type.empty() ? "(none)" : info.type;
  if (ImGui::BeginCombo("Object type", current.c_str())){
    if (ImGui::Selectable("(none)", info.type.empty())){
      types.apply(level(), node, "");
      changed();
    }
    for (const ObjectType& t : types.getTypes()){
      string label = t.category.empty() ? t.name : t.category+" / "+t.name;
      if (ImGui::Selectable(label.c_str(), t.name == info.type)){
        types.apply(level(), node, t.name);
        changed();
      }
      if (!t.description.empty() && ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", t.description.c_str());
    }
    ImGui::EndCombo();
  }
  if (types.getTypes().empty() && ImGui::IsItemHovered())
    ImGui::SetTooltip("The level has no object types: choose a types file in the Level window");
  if (info.type.empty())
    return;
  if (!type){
    ImGui::TextColored(ImVec4(1, 0.4f, 0.3f, 1), "%s isn't one of the types of %s", info.type.c_str(),
      level().getTypesFile().empty() ? "the level (it has no types file)" : level().getTypesFile().c_str());
    return;
  }
  if (!type->description.empty())
    ImGui::TextWrapped("%s", type->description.c_str());
  for (const ObjectType::Property& property : types.getProperties(type->name)){
    ImGui::PushID(property.name.c_str());
    string value = level().getProperty(node, property.name, property.def);
    if (typedProperty(node, property, value)){
      level().setProperty(node, property.name, value);
      changed();
    }
    ImGui::PopID();
  }
}

void lightEditor(Light& light){
  const char* types[] = {"Directional", "Point", "Spot"};
  int type = (int)light.getType();
  if (ImGui::Combo("Type", &type, types, 3) && type != (int)light.getType()){
    //a light's type is made with it
    Light changedLight((Light::Type)type, CGE::Vec3f());
    changedLight.setColor(light.getColor());
    changedLight.setAttenuation(type == Light::Directional ? 0.0f : (light.getAttenuation() > 0 ? light.getAttenuation() : 0.05f));
    changedLight.setCutoff(light.getCutoff() < 180 ? light.getCutoff() : 30);
    changedLight.setRadius(light.getRadius());
    changedLight.setCastShadows(light.getCastShadows());
    changedLight.setShadowBias(light.getShadowBias());
    changedLight.setShadowNormalOffset(light.getShadowNormalOffset());
    changedLight.setMobility(light.getMobility());
    //a directional light's source is an angle, the others' a radius: the new type's default
    light = changedLight;
    level().updateLights();
    changed();
  }
  CGE::Color color = light.getColor();
  if (colorEdit("Colour", color, false)){
    light.setColor(color);
    changed();
  }
  if (light.getType() != Light::Directional){
    float attenuation = light.getAttenuation();
    if (ImGui::DragFloat("Attenuation", &attenuation, 0.001f, 0, 10, "%.3f")){
      light.setAttenuation((std::max)(attenuation, 0.0f));
      changed();
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The light falls off as 1/(1+a*d*d) with the distance d");
    float radius = light.getRadius();
    if (ImGui::DragFloat("Radius", &radius, 0.05f, 0, 10000, radius > 0 ? "%.2f" : "none")){
      light.setRadius(radius);
      changed();
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Where the light ends: its falloff goes to zero there (0: it reaches everywhere)");
  }
  if (light.getType() == Light::Spot){
    float cutoff = light.getCutoff();
    if (ImGui::SliderFloat("Cone angle", &cutoff, 1, 90, "%.0f")){
      light.setCutoff(cutoff);
      changed();
    }
  }
  if (light.getType() != Light::Point)
    ImGui::TextDisabled("It shines along the node's -z axis");
  bool cast = light.getCastShadows();
  if (ImGui::Checkbox("Cast shadows", &cast)){
    light.setCastShadows(cast);
    changed();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Real-time shadows from this light (View, Shadows); the lights nearest the view get them first");
  if (cast){
    float bias = light.getShadowBias();
    if (ImGui::DragFloat("Shadow bias", &bias, 0.05f, 0, 20, "%.2f")){
      light.setShadowBias((std::max)(bias, 0.0f));
      changed();
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Moves the lookups towards the light, in shadow-map texels: against surfaces shadowing themselves (acne);\n"
        "too much lets shadows start away from their casters");
    float offset = light.getShadowNormalOffset();
    if (ImGui::DragFloat("Normal offset", &offset, 0.05f, 0, 20, "%.2f")){
      light.setShadowNormalOffset((std::max)(offset, 0.0f));
      changed();
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Moves the lookups along the surface's normal, in shadow-map texels: against acne at grazing angles");
  }
  const char* mobilities[] = {"Movable", "Mixed", "Static"};
  int mobility = (int)light.getMobility();
  if (ImGui::Combo("Mobility", &mobility, mobilities, 3)){
    light.setMobility((Light::Mobility)mobility);
    changed();
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Movable: drawn in real time only. Mixed: its bounced light and its shadows of what doesn't move are baked\n"
      "(the shadow masks), its direct light is drawn in real time, and only what moves casts its real-time shadows.\n"
      "Static: baked; lightmapped surfaces take only its highlights in real time");
  if (light.getMobility() == Light::Mixed){
    if (light.getShadowMaskChannel() >= 0)
      ImGui::TextDisabled("Baked shadow: channel %d of the shadow masks", light.getShadowMaskChannel());
    else
      ImGui::TextDisabled("No baked shadow yet: bake the lighting (Lighting, Bake)");
  }
  if (light.getMobility() != Light::Movable){
    float source = light.getSourceRadius();
    bool directional = light.getType() == Light::Directional;
    if (ImGui::DragFloat("Source radius", &source, directional ? 0.01f : 0.005f, 0, directional ? 45.0f : 100.0f,
      directional ? "%.2f deg" : "%.3f")){
      light.setSourceRadius(source);
      changed();
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip(directional ? "The sun's angular radius in degrees (0.27 for the real one): the baked shadows' softness"
        : "The bulb's radius: the baked shadows' softness (0: hard shadows)");
  }
}

void inspectorWindow(){
  if (!state.showInspector)
    return;
  if (!ImGui::Begin(INSPECTOR, &state.showInspector)){
    ImGui::End();
    return;
  }
  SceneNode* node = gfx()->getCurrNode();
  if (!node){
    ImGui::TextDisabled("Nothing selected: click a model in the view or a node in the Hierarchy.");
    ImGui::End();
    return;
  }
  Level::NodeInfo* info = level().getInfo(node);
  if (!info){
    ImGui::End();
    return;
  }
  string name = node->getName();
  if (inputString("Name", name)){
    node->setName(name);
    changed();
  }
  const char* kinds[] = {"Plain node", "Model", "Light", "Camera"};
  ImGui::TextDisabled("%s%s%s", kinds[(int)info->kind], info->kind == Level::NodeKind::Model ? ": " : "", info->model.c_str());
  if (ImGui::CollapsingHeader("Transformation", ImGuiTreeNodeFlags_DefaultOpen))
    transformEditor(node);
  if (info->kind == Level::NodeKind::Model || info->kind == Level::NodeKind::Empty){
    bool cast = node->getCastShadows();
    if (ImGui::Checkbox("Cast shadows", &cast)){
      node->setCastShadows(cast);
      changed();
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Off: the node and what is below it cast no shadows (they still receive them)");
    bool isStatic = node->isStatic();
    if (ImGui::Checkbox("Static", &isStatic)){
      node->setStatic(isStatic);
      changed();
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Stays in place: baked into the lightmaps (Bake). Off for what moves, e.g. a door");
  }
  if (info->kind == Level::NodeKind::Light && info->light && ImGui::CollapsingHeader("Light", ImGuiTreeNodeFlags_DefaultOpen))
    lightEditor(*info->light);
  if (info->kind == Level::NodeKind::Camera && ImGui::CollapsingHeader("Camera", ImGuiTreeNodeFlags_DefaultOpen))
    cameraEditor(node, info->camera);
  bool physical = info->body.type != PhysicsBody::Type::None || info->collider.shape != Collider::Shape::None;
  if (info->kind != Level::NodeKind::Light && info->kind != Level::NodeKind::Camera && ImGui::CollapsingHeader("Physics", physical ? ImGuiTreeNodeFlags_DefaultOpen : 0))
    physicsEditor(node, *info);
  bool sounding = !info->sound.file.empty() || info->sound.spatial;
  if (ImGui::CollapsingHeader("Sound", sounding ? ImGuiTreeNodeFlags_DefaultOpen : 0))
    soundEditor(info->sound);
  if (ImGui::CollapsingHeader("Game object", ImGuiTreeNodeFlags_DefaultOpen))
    objectEditor(node, *info);
  //the type's properties are shown there, the others below
  vector<string> typed;
  if (gfx()->getTypes().find(info->type)){
    for (const ObjectType::Property& property : gfx()->getTypes().getProperties(info->type))
      typed.push_back(property.name);
  }
  ModelFile* file = level().getModelFile(node);
  if (file){
    if (ImGui::CollapsingHeader("Materials", ImGuiTreeNodeFlags_DefaultOpen))
      modelMaterials(node, *file);
    if (!file->getAnimations().empty() && ImGui::CollapsingHeader("Animations"))
      animationControls(*file, node);
    if (ImGui::CollapsingHeader("The model's nodes")){
      for (SceneNode* child : node->getChildren()){
        if (!level().isLevelNode(child))
          nodeTree(child);
      }
    }
    if (!file->getWarnings().empty() && ImGui::CollapsingHeader("Warnings")){
      for (const string& warning : file->getWarnings())
        ImGui::BulletText("%s", warning.c_str());
    }
  }
  if (ImGui::CollapsingHeader(typed.empty() ? "Properties###properties" : "Other properties###properties", ImGuiTreeNodeFlags_DefaultOpen))
    propertiesEditor(*info, typed);
  if (ImGui::CollapsingHeader("Script", info->script.empty() ? 0 : ImGuiTreeNodeFlags_DefaultOpen)){
    if (ScriptEditor::section("node", info->script, nodeLabel(node)))
      changed();
  }
  ImGui::End();
}

// --- the level: its script, materials and environment ---

void environmentEditor(){
  CGE::Environment env = level().getEnvironment();
  bool edited = ImGui::Checkbox("Use##environment", &env.enabled);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The level's background, tone mapping and fog.\nWithout one, a game takes the project file's, if it has one");
  if (env.enabled){
    using Background = CGE::Environment::Background;
    auto drag = [&](const char* label, float& value, float speed, float low, float high, const char* tip){
      if (ImGui::DragFloat(label, &value, speed, low, high, "%.3f")){
        value = (std::min)(high, (std::max)(low, value));
        edited = true;
      }
      if (tip && ImGui::IsItemHovered())
        ImGui::SetTooltip("%s", tip);
    };
    int background = (int)env.background;
    if (ImGui::Combo("Background", &background, "None (grey)\0Colour\0Sky\0Panorama\0")){
      env.background = (Background)background;
      edited = true;
    }
    if (env.background == Background::Color)
      edited = colorEdit("Colour##background", env.color, false) || edited;
    if (env.background == Background::Sky){
      CGE::ProceduralSky& sky = env.sky;
      edited = colorEdit("Top", sky.top, false) || edited;
      edited = colorEdit("Horizon", sky.horizon, false) || edited;
      drag("Curve", sky.curve, 0.005f, 0.001f, 1, "How far the horizon's colour reaches up");
      drag("Brightness", sky.energy, 0.01f, 0, 100, nullptr);
      edited = colorEdit("Ground", sky.groundBottom, false) || edited;
      edited = colorEdit("Ground's horizon", sky.groundHorizon, false) || edited;
      drag("Ground's curve", sky.groundCurve, 0.005f, 0.001f, 1, nullptr);
      drag("Ground's brightness", sky.groundEnergy, 0.01f, 0, 100, nullptr);
      drag("Sun's glow", sky.sunAngle, 0.5f, 0, 180, "How far the glow around the directional lights reaches, in degrees");
      drag("Sun's curve", sky.sunCurve, 0.005f, 0.001f, 1, "How the glow falls off");
    }
    if (env.background == Background::Panorama){
      //the field shows the level's file until it is edited
      static string panorama;
      static bool typing = false;
      if (!typing)
        panorama = env.panorama;
      bool enter = inputString("Image##panorama", panorama, ImGuiInputTextFlags_EnterReturnsTrue);
      typing = ImGui::IsItemActive();
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("An image of everything around (twice as wide as high); drop one from the Assets here");
      if (ImGui::BeginDragDropTarget()){
        if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(PAYLOAD_IMAGE)){
          panorama = string((const char*)payload->Data, payload->DataSize);
          enter = true;
        }
        ImGui::EndDragDropTarget();
      }
      if (enter || ImGui::IsItemDeactivatedAfterEdit()){
        env.panorama = panorama;
        edited = true;
      }
    }
    if (env.background != Background::Clear)
      drag("Energy", env.backgroundEnergy, 0.01f, 0, 100, "Multiplies the background's light");
    if (env.hasSky())
      drag("Sky's share", env.skyShare, 0.005f, 0, 1, "How much of the light from everywhere comes from this sky; the rest is the sky light above.\n"
        "The bake takes it, too (bake again after a change)");
    ImGui::Separator();
    int tone = (int)env.toneMapping;
    if (ImGui::Combo("Tone mapping", &tone, "Linear\0Reinhard\0Filmic\0ACES\0")){
      env.toneMapping = (CGE::Environment::ToneMapping)tone;
      edited = true;
    }
    drag("Exposure", env.exposure, 0.01f, 0, 100, nullptr);
    if (env.toneMapping != CGE::Environment::ToneMapping::Linear)
      drag("White", env.white, 0.01f, 0.01f, 100, "The light that becomes white");
    ImGui::Separator();
    edited = ImGui::Checkbox("Fog", &env.fog) || edited;
    if (env.fog){
      edited = colorEdit("Colour##fog", env.fogColor, false) || edited;
      drag("Energy##fog", env.fogEnergy, 0.01f, 0, 100, nullptr);
      drag("Density", env.fogDensity, 0.0005f, 0, 10, nullptr);
      drag("Hides the sky", env.fogSkyAffect, 0.005f, 0, 1, nullptr);
    }
  }
  if (edited){
    level().setEnvironment(env);
    changed();
  }
}

void levelWindow(){
  if (!state.showLevel)
    return;
  if (!ImGui::Begin(LEVEL, &state.showLevel)){
    ImGui::End();
    return;
  }
  string file = gfx()->getLevelFile();
  ImGui::TextWrapped("%s%s", file.empty() ? "A new level" : file.c_str(), gfx()->isModified() ? " (changed)" : "");
  if (ImGui::CollapsingHeader("Materials", ImGuiTreeNodeFlags_DefaultOpen)){
    ImGui::TextDisabled("The level's own; a copy of a model draws them in place of its own (Inspector, Materials)");
    Material* remove = nullptr;
    for (const std::unique_ptr<Material>& mat : level().getMaterials()){
      ImGui::PushID(mat.get());
      if (ImGui::TreeNode("##material", "%s", mat->getName().c_str())){
        string name = mat->getName();
        if (inputString("Name", name, ImGuiInputTextFlags_EnterReturnsTrue)){
          level().renameMaterial(mat.get(), name);
          changed();
        }
        materialEditor(*mat);
        if (ImGui::SmallButton("Delete"))
          remove = mat.get();
        ImGui::TreePop();
      }
      ImGui::PopID();
    }
    if (remove){
      level().removeMaterial(remove);
      changed();
    }
    if (ImGui::SmallButton("New material")){
      level().addMaterial("Material");
      changed();
    }
  }
  if (ImGui::CollapsingHeader("Sky light", ImGuiTreeNodeFlags_DefaultOpen)){
    CGE::Color sky = level().getSkyColor();
    float strength = level().getSkyStrength();
    bool edited = colorEdit("Colour##sky", sky, false);
    edited = ImGui::DragFloat("Strength##sky", &strength, 0.01f, 0, 100, "%.3f") || edited;
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The light from everywhere, in place of the materials' ambient colours; 0: none.\n"
        "The bake takes it as the sky's light (bake again after a change)");
    if (edited){
      level().setSkyLight(sky, (std::max)(strength, 0.0f));
      changed();
    }
    if (const CGE::LightProbeGrid* probes = level().getScene().getLightProbes().get())
      ImGui::TextDisabled("Light probes: %d x %d x %d", probes->getCount(0), probes->getCount(1), probes->getCount(2));
  }
  if (ImGui::CollapsingHeader("Environment", ImGuiTreeNodeFlags_DefaultOpen))
    environmentEditor();
  if (ImGui::CollapsingHeader("Game object types", ImGuiTreeNodeFlags_DefaultOpen)){
    ImGui::TextDisabled("A JSON file of the game's types (the engine's ObjectTypes); drop one from the Assets here");
    //the field shows the level's file until it is edited
    if (!state.typesFileShown || (!ImGui::IsAnyItemActive() && state.typesFile != level().getTypesFile())){
      state.typesFile = level().getTypesFile();
      state.typesFileShown = true;
    }
    ImGui::SetNextItemWidth(-6*ImGui::GetFontSize());
    bool enter = inputString("##typesfile", state.typesFile, ImGuiInputTextFlags_EnterReturnsTrue);
    if (ImGui::BeginDragDropTarget()){
      if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(PAYLOAD_TYPES)){
        state.typesFile = string((const char*)payload->Data, payload->DataSize);
        enter = true;
      }
      ImGui::EndDragDropTarget();
    }
    ImGui::SameLine();
    if (ImGui::Button(state.typesFile == level().getTypesFile() ? "Reload" : "Use") || enter){
      if (state.typesFile == level().getTypesFile())
        gfx()->reloadTypes();
      else
        gfx()->setTypesFile(state.typesFile);
      state.checked = false;
    }
    const ObjectTypes& types = gfx()->getTypes();
    if (!level().getTypesFile().empty()){
      for (const string& category : types.getCategories()){
        if (!category.empty())
          ImGui::SeparatorText(category.c_str());
        for (const ObjectType& type : types.getTypes()){
          if (type.category != category)
            continue;
          ImGui::PushID(type.name.c_str());
          ImGui::ColorButton("##colour", ImVec4(type.color.r, type.color.g, type.color.b, 1), ImGuiColorEditFlags_NoTooltip,
            ImVec2(ImGui::GetTextLineHeight(), ImGui::GetTextLineHeight()));
          ImGui::SameLine();
          int count = (int)level().findObjects(type.name).size();
          ImGui::Text("%s%s", type.name.c_str(), count > 0 ? ("  ("+std::to_string(count)+")").c_str() : "");
          if (ImGui::IsItemHovered()){
            string tip = type.description;
            if (!type.extends.empty())
              tip += (tip.empty() ? "" : "\n")+string("Extends ")+type.extends;
            for (const ObjectType::Property& property : types.getProperties(type.name))
              tip += "\n  "+property.name+" ("+ObjectTypes::kindName(property.kind)+(property.def.empty() ? "" : ", "+property.def)+")";
            ImGui::SetTooltip("%s", tip.c_str());
          }
          ImGui::SameLine();
          if (ImGui::SmallButton("Add"))
            gfx()->addObject(type.name);
          ImGui::PopID();
        }
      }
      if (types.getTypes().empty())
        ImGui::TextDisabled("No types read from it");
    }
    if (ImGui::SmallButton("Check the level")){
      state.problems = types.check(level());
      state.checked = true;
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Objects of unknown types, values not of their kind, nodes named that aren't there");
    if (state.checked){
      if (state.problems.empty())
        ImGui::TextDisabled("Nothing found");
      for (const string& problem : state.problems)
        ImGui::BulletText("%s", problem.c_str());
    }
  }
  if (ImGui::CollapsingHeader("Cameras")){
    vector<SceneNode*> cameras = level().getCameras();
    SceneNode* start = level().getStartCamera();
    for (SceneNode* camera : cameras){
      ImGui::PushID(camera);
      if (ImGui::Selectable((nodeLabel(camera)+(camera == start ? "  (start)" : "")).c_str(), gfx()->getCurrNode() == camera))
        gfx()->setCurrNode(camera);
      if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
        gfx()->lookThrough(camera);
      ImGui::PopID();
    }
    if (cameras.empty())
      ImGui::TextDisabled("None (Add, Camera)");
    else
      ImGui::TextDisabled("Double-click: look through it");
    ImGui::BeginDisabled(!gfx()->hasSavedView());
    if (ImGui::SmallButton("Back to the editor's view"))
      gfx()->restoreView();
    ImGui::EndDisabled();
  }
  if (ImGui::CollapsingHeader("Script")){
    ImGui::TextDisabled("Runs before the nodes' scripts; self is the level");
    string script = level().getScript();
    string name = gfx()->getLevelFile();
    name = name.substr(name.find_last_of("/\\")+1);
    name = name.substr(0, name.find_last_of('.'));
    if (ScriptEditor::section("level", script, name.empty() ? "level" : name)){
      level().setScript(script);
      changed();
    }
  }
  if (ImGui::CollapsingHeader("Models loaded")){
    for (const auto& entry : level().getModelFiles())
      ImGui::BulletText("%s", entry.first.c_str());
  }
  ImGui::End();
}

// --- the hierarchy ---

void dropOnNode(SceneNode* target){
  if (!ImGui::BeginDragDropTarget())
    return;
  if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(PAYLOAD_NODE)){
    SceneNode* moved = *(SceneNode**)payload->Data;
    if (level().setParent(moved, target))
      changed();
    else
      gfx()->setMessage("A node can't go below itself");
  }
  if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload(PAYLOAD_MODEL)){
    string file((const char*)payload->Data, payload->DataSize);
    string error;
    SceneNode* node = level().addModel(file, target, &error);
    if (node){
      gfx()->setCurrNode(node);
      changed();
    }
    else
      gfx()->setMessage(error);
  }
  if (const ImGuiPayload* payload = target ? ImGui::AcceptDragDropPayload(PAYLOAD_SCRIPT) : nullptr){
    level().getInfo(target)->script.assign((const char*)payload->Data, payload->DataSize);
    gfx()->setCurrNode(target);
    changed();
  }
  if (const ImGuiPayload* payload = target ? ImGui::AcceptDragDropPayload(PAYLOAD_SOUND) : nullptr){
    level().getInfo(target)->sound.file.assign((const char*)payload->Data, payload->DataSize);
    gfx()->setCurrNode(target);
    changed();
  }
  ImGui::EndDragDropTarget();
}

void hierarchyNode(SceneNode* node, SceneNode*& toDelete, SceneNode*& toDuplicate){
  const Level::NodeInfo* info = level().getInfo(node);
  vector<SceneNode*> children = level().getChildren(node);
  ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow | ImGuiTreeNodeFlags_OpenOnDoubleClick | ImGuiTreeNodeFlags_SpanAvailWidth | ImGuiTreeNodeFlags_DefaultOpen;
  if (children.empty())
    flags |= ImGuiTreeNodeFlags_Leaf;
  if (gfx()->getCurrNode() == node)
    flags |= ImGuiTreeNodeFlags_Selected;
  const char* icon = info->kind == Level::NodeKind::Light ? "* " : info->kind == Level::NodeKind::Camera ? "> " :
    info->kind == Level::NodeKind::Model ? "" : "+ ";
  string label = nodeLabel(node);
  if (!info->type.empty())
    label += "  ["+info->type+"]";
  //the selection's parents open
  SceneNode* selected = gfx()->getCurrNode();
  for (SceneNode* p = selected ? selected->getParent() : nullptr; p; p = p->getParent()){
    if (p == node)
      ImGui::SetNextItemOpen(true);
  }
  bool open = ImGui::TreeNodeEx(node, flags, "%s%s", icon, label.c_str());
  if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen())
    gfx()->setCurrNode(node);
  if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
    gfx()->frame(node);
  if (ImGui::BeginDragDropSource()){
    ImGui::SetDragDropPayload(PAYLOAD_NODE, &node, sizeof(node));
    ImGui::Text("%s", nodeLabel(node).c_str());
    ImGui::EndDragDropSource();
  }
  dropOnNode(node);
  if (ImGui::BeginPopupContextItem()){
    gfx()->setCurrNode(node);
    if (ImGui::MenuItem("Add a plain node below"))
      gfx()->addEmpty(true);
    if (ImGui::MenuItem("Duplicate", "Ctrl+D"))
      toDuplicate = node;
    if (ImGui::MenuItem("To the top", nullptr, false, node->getParent() != nullptr)){
      level().setParent(node, nullptr);
      changed();
    }
    if (ImGui::MenuItem("Frame", "F"))
      gfx()->frame(node);
    ImGui::Separator();
    if (ImGui::MenuItem("Delete", "Del"))
      toDelete = node;
    ImGui::EndPopup();
  }
  if (open){
    for (SceneNode* child : children)
      hierarchyNode(child, toDelete, toDuplicate);
    ImGui::TreePop();
  }
}

void hierarchyWindow(){
  if (!state.showHierarchy)
    return;
  if (!ImGui::Begin(HIERARCHY, &state.showHierarchy)){
    ImGui::End();
    return;
  }
  SceneNode* toDelete = nullptr;
  SceneNode* toDuplicate = nullptr;
  for (SceneNode* node : level().getChildren(nullptr))
    hierarchyNode(node, toDelete, toDuplicate);
  //the rest of the window: dropped there, a node goes to the top
  ImVec2 rest = ImGui::GetContentRegionAvail();
  if (rest.y < ImGui::GetFrameHeight())
    rest.y = ImGui::GetFrameHeight();
  ImGui::InvisibleButton("##top", ImVec2((std::max)(rest.x, 1.0f), rest.y));
  if (ImGui::IsItemClicked())
    gfx()->setCurrNode(nullptr);
  dropOnNode(nullptr);
  if (toDuplicate){
    gfx()->setCurrNode(toDuplicate);
    gfx()->duplicateSelection();
  }
  if (toDelete){
    gfx()->setCurrNode(toDelete);
    gfx()->deleteSelection();
  }
  ImGui::End();
}

// --- the assets ---

void listAssets(){
  string dir = state.cwd+(state.assetPath.empty() ? "" : SEPARATOR+state.assetPath);
  state.assetDirs = Filesystem::getDirectories(dir);
  state.assetDirs.erase(std::remove_if(state.assetDirs.begin(), state.assetDirs.end(),
    [](const string& d){return d == "." || d == ".." || d.empty() || d[0] == '.';}), state.assetDirs.end());
  state.assetFiles.clear();
  for (const string& file : Filesystem::getFiles(dir)){
    if (Graphic::isModelFile(file) || Graphic::isImageFile(file) || Graphic::isLevelFile(file) || Graphic::isSoundFile(file) || ScriptEditor::isScriptFile(file))
      state.assetFiles.push_back(file);
    //a JSON file is a level or the game's object types
    if (Graphic::isLevelFile(file)){
      string path = state.assetPath.empty() ? file : state.assetPath+"/"+file;
      if (state.typesFiles.find(path) == state.typesFiles.end())
        state.typesFiles[path] = Graphic::isTypesFile(path);
    }
  }
  std::sort(state.assetDirs.begin(), state.assetDirs.end());
  std::sort(state.assetFiles.begin(), state.assetFiles.end());
  state.assetsListed = true;
}

CGE::Gfx::Texture* thumbnail(const string& file){
  auto found = thumbnails.find(file);
  if (found != thumbnails.end())
    return found->second.get();
  //at most a few new ones per frame, so that a big folder doesn't stall
  static int frame = -1;
  static int loaded = 0;
  if (frame != ImGui::GetFrameCount()){
    frame = ImGui::GetFrameCount();
    loaded = 0;
  }
  if (loaded >= 4)
    return nullptr;
  ++loaded;
  std::unique_ptr<CGE::Gfx::Texture> texture = CGE::Gfx::loadTexture(*CGE::Engine::instance()->getRenderDevice(), file);
  CGE::Gfx::Texture* result = texture.get();
  thumbnails[file] = std::move(texture);
  return result;
}

void assetsWindow(){
  if (!state.showAssets)
    return;
  if (!ImGui::Begin(ASSETS, &state.showAssets)){
    ImGui::End();
    return;
  }
  if (!state.assetsListed)
    listAssets();
  ImGui::BeginDisabled(state.assetPath.empty());
  bool up = ImGui::SmallButton("Up");
  ImGui::EndDisabled();
  if (up){
    size_t slash = state.assetPath.find_last_of('/');
    state.assetPath = slash == string::npos ? "" : state.assetPath.substr(0, slash);
    listAssets();
  }
  ImGui::SameLine();
  if (ImGui::SmallButton("Refresh")){
    thumbnails.clear();
    state.typesFiles.clear();
    listAssets();
  }
  ImGui::SameLine();
  ImGui::SetNextItemWidth(6*ImGui::GetFontSize());
  ImGui::SliderFloat("##size", &state.thumbSize, 2, 10, "Size %.0f");
  ImGui::SameLine();
  ImGui::TextDisabled("/%s", state.assetPath.c_str());
  ImGui::Separator();
  if (ImGui::BeginChild("##assetlist")){
    const float cell = state.thumbSize*ImGui::GetFontSize();
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float width = ImGui::GetContentRegionAvail().x;
    int columns = (std::max)(1, (int)((width+spacing)/(cell+spacing)));
    int column = 0;
    string enter;
    auto next = [&](){
      if (++column < columns)
        ImGui::SameLine();
      else
        column = 0;
    };
    for (const string& dir : state.assetDirs){
      ImGui::PushID(dir.c_str());
      ImGui::BeginGroup();
      ImGui::Button("[folder]", ImVec2(cell, cell));
      if (ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left))
        enter = dir;
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+cell);
      ImGui::TextUnformatted(dir.c_str());
      ImGui::PopTextWrapPos();
      ImGui::EndGroup();
      ImGui::PopID();
      next();
    }
    for (const string& file : state.assetFiles){
      string path = state.assetPath.empty() ? file : state.assetPath+"/"+file;
      ImGui::PushID(path.c_str());
      ImGui::BeginGroup();
      bool image = Graphic::isImageFile(file);
      bool model = Graphic::isModelFile(file);
      bool script = ScriptEditor::isScriptFile(file);
      bool sound = Graphic::isSoundFile(file);
      bool types = !script && !sound && state.typesFiles[path];
      if (image){
        CGE::Gfx::Texture* texture = thumbnail(path);
        if (texture)
          ImGui::ImageButton("##thumb", ImGui_ImplCGE_TextureID(texture), ImVec2(cell-2*ImGui::GetStyle().FramePadding.x, cell-2*ImGui::GetStyle().FramePadding.y));
        else
          ImGui::Button("[image]", ImVec2(cell, cell));
      }
      else
        ImGui::Button(model ? "[model]" : script ? "[script]" : sound ? (isListening(path) ? "[playing]" : "[sound]") : types ? "[types]" : "[level]", ImVec2(cell, cell));
      bool doubleClicked = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s\n%s", path.c_str(), model ? "Double-click: add; drag into the view or onto a node" :
          image ? "Drag onto a material's texture" : script ? "Double-click: open; drag onto a node, or into a Script section" :
          sound ? "Double-click: listen, or stop; drag onto a node, or into a Sound section" : types ? "Object types; double-click: the level's types" : "Double-click: open");
      if ((model || image || script || sound || types) && ImGui::BeginDragDropSource()){
        ImGui::SetDragDropPayload(model ? PAYLOAD_MODEL : image ? PAYLOAD_IMAGE : script ? PAYLOAD_SCRIPT : sound ? PAYLOAD_SOUND : PAYLOAD_TYPES, path.data(), path.size());
        ImGui::Text("%s", file.c_str());
        if (model)
          state.draggedModel = path;
        ImGui::EndDragDropSource();
      }
      if (doubleClicked){
        if (model)
          gfx()->addModelFile(path);
        else if (script)
          ScriptEditor::open(path);
        else if (sound)
          listenTo(path);
        else if (types)
          gfx()->setTypesFile(path);
        else if (!image)
          ask(Pending::Open, path);
      }
      ImGui::PushTextWrapPos(ImGui::GetCursorPosX()+cell);
      ImGui::TextUnformatted(file.c_str());
      ImGui::PopTextWrapPos();
      ImGui::EndGroup();
      ImGui::PopID();
      next();
    }
    if (state.assetDirs.empty() && state.assetFiles.empty())
      ImGui::TextDisabled("No models, images, levels, scripts or sounds here. The assets are the files below the working directory.");
    if (!enter.empty()){
      state.assetPath = state.assetPath.empty() ? enter : state.assetPath+"/"+enter;
      listAssets();
    }
  }
  ImGui::EndChild();
  ImGui::End();
}

// --- the 3D view: grid, markers, selection, gizmo, picking ---

void drawBox(ImDrawList* draw, const Vec3f& lo, const Vec3f& hi, ImU32 color){
  Vec3f corners[8];
  for (int i = 0; i < 8; ++i)
    corners[i] = Vec3f(i & 1 ? hi.x : lo.x, i & 2 ? hi.y : lo.y, i & 4 ? hi.z : lo.z);
  const int edges[12][2] = {{0,1},{2,3},{4,5},{6,7},{0,2},{1,3},{4,6},{5,7},{0,4},{1,5},{2,6},{3,7}};
  for (const auto& edge : edges){
    float x0, y0, x1, y1;
    if (gfx()->toScreen(corners[edge[0]], x0, y0) && gfx()->toScreen(corners[edge[1]], x1, y1))
      draw->AddLine(ImVec2(x0, y0), ImVec2(x1, y1), color, 1.5f);
  }
}

//! a line in the world, where it is in front of the camera
void drawLine(ImDrawList* draw, const Vec3f& a, const Vec3f& b, ImU32 color, float thickness = 1.5f){
  float x0, y0, x1, y1;
  if (gfx()->toScreen(a, x0, y0) && gfx()->toScreen(b, x1, y1))
    draw->AddLine(ImVec2(x0, y0), ImVec2(x1, y1), color, thickness);
}

Vec3f transformPoint(const Matrix& m, const Vec3f& p){
  Vec4f v = m*Vec4f(p.x, p.y, p.z, 1);
  return Vec3f(v.x, v.y, v.z);
}

ImU32 toImColor(const CGE::Color& c, int alpha = 255){
  auto byte = [](float v){return (int)((std::min)((std::max)(v, 0.0f), 1.0f)*255);};
  return IM_COL32(byte(c.r), byte(c.g), byte(c.b), alpha);
}

//! a camera node as the pyramid of its view (a unit deep), with a mark on its top side
void drawCamera(ImDrawList* draw, const Matrix& world, const Level::CameraInfo& camera, ImU32 color){
  ImGuiIO& io = ImGui::GetIO();
  float aspect = io.DisplaySize.y > 0 ? io.DisplaySize.x/io.DisplaySize.y : 1;
  float h = tanf(camera.fov*0.5f*3.14159265f/180.0f);
  float w = h*aspect;
  Vec3f apex = transformPoint(world, Vec3f(0, 0, 0));
  Vec3f corners[4] = {
    transformPoint(world, Vec3f(-w, -h, -1)), transformPoint(world, Vec3f(w, -h, -1)),
    transformPoint(world, Vec3f(w, h, -1)), transformPoint(world, Vec3f(-w, h, -1)),
  };
  for (int i = 0; i < 4; ++i){
    drawLine(draw, apex, corners[i], color);
    drawLine(draw, corners[i], corners[(i+1)%4], color);
  }
  //up
  Vec3f top = transformPoint(world, Vec3f(0, h*1.5f, -1));
  drawLine(draw, corners[2], top, color);
  drawLine(draw, top, corners[3], color);
}

//! a sphere around a node as three rings
void drawRings(ImDrawList* draw, const Matrix& world, float r, ImU32 color){
  const int segments = 32;
  for (int axis = 0; axis < 3; ++axis){
    Vec3f last;
    for (int i = 0; i <= segments; ++i){
      float a = i*2*3.14159265f/segments;
      float c = cosf(a)*r, d = sinf(a)*r;
      Vec3f p = axis == 0 ? Vec3f(0, c, d) : axis == 1 ? Vec3f(c, 0, d) : Vec3f(c, d, 0);
      p = transformPoint(world, p);
      if (i > 0)
        drawLine(draw, last, p, color);
      last = p;
    }
  }
}

//! an object type's shape around a node
void drawShape(ImDrawList* draw, const Matrix& world, const ObjectType& type, ImU32 color){
  if (type.shape == ObjectType::Shape::Box){
    Vec3f half = type.size*0.5f;
    Vec3f corners[8];
    for (int i = 0; i < 8; ++i)
      corners[i] = transformPoint(world, Vec3f(i & 1 ? half.x : -half.x, i & 2 ? half.y : -half.y, i & 4 ? half.z : -half.z));
    const int edges[12][2] = {{0,1},{2,3},{4,5},{6,7},{0,2},{1,3},{4,6},{5,7},{0,4},{1,5},{2,6},{3,7}};
    for (const auto& edge : edges)
      drawLine(draw, corners[edge[0]], corners[edge[1]], color);
  }
  else if (type.shape == ObjectType::Shape::Sphere)
    drawRings(draw, world, type.size.x, color);
}

//! the outlines of the nodes' colliders, green, those of the selection orange
/*! A mesh's triangles only when it is selected: they would cover the view. */
void drawColliders(ImDrawList* draw){
  struct Outline{
    Collider collider;
    string model;
    vector<Vec3f> lines;
    bool used = false;
  };
  //made again only when the collider changes
  static std::map<SceneNode*, Outline> outlines;
  const size_t mostPoints = 60000;
  SceneNode* current = gfx()->getCurrNode();
  for (auto& entry : outlines)
    entry.second.used = false;
  if (state.showColliders){
    for (SceneNode* node : level().getNodes()){
      const Level::NodeInfo* info = level().getInfo(node);
      const Collider& collider = info->collider;
      if (collider.shape == Collider::Shape::None)
        continue;
      bool selected = false;
      for (SceneNode* n = node; n && !selected; n = n->getParent())
        selected = n == current;
      if (collider.shape == Collider::Shape::Mesh && !selected)
        continue;
      Outline& outline = outlines[node];
      outline.used = true;
      const Collider& old = outline.collider;
      bool same = old.shape == collider.shape && old.size == collider.size && old.radius == collider.radius && old.height == collider.height &&
        old.model == collider.model && old.points.size() == collider.points.size() && outline.model == info->model;
      if (!same){
        outline.collider = collider;
        outline.model = info->model;
        vector<Vec3f> points;
        level().getColliderPoints(node, points);
        outline.lines = collider.getOutline(points);
        //too many to draw every frame: a part of them
        if (outline.lines.size() > mostPoints)
          outline.lines.resize(mostPoints);
      }
      Matrix world = node->getWorldTrafo();
      ImU32 color = selected ? IM_COL32(255, 160, 0, 255) : IM_COL32(90, 220, 120, 200);
      for (size_t i = 0; i+1 < outline.lines.size(); i += 2)
        drawLine(draw, transformPoint(world, outline.lines[i]), transformPoint(world, outline.lines[i+1]), color, 1);
    }
  }
  for (auto it = outlines.begin(); it != outlines.end();)
    it = it->second.used ? std::next(it) : outlines.erase(it);
}

//! the lights, cameras and plain nodes, which have nothing to click on, as marks; returns the one under the mouse
/*! Objects of a game's type are drawn in the type's colour, with its shape. */
SceneNode* drawMarkers(ImDrawList* draw, const vector<SceneNode*>& nodes, SceneNode* hovered, float& hoveredDistance){
  ImVec2 mouse = ImGui::GetIO().MousePos;
  for (SceneNode* node : nodes){
    const Level::NodeInfo* info = level().getInfo(node);
    const ObjectType* type = gfx()->getTypes().find(info->type);
    bool selected = gfx()->getCurrNode() == node;
    Matrix world = node->getWorldTrafo();
    if (type && info->kind == Level::NodeKind::Model){
      //a model of a type: its name and type
      float x, y;
      if (gfx()->toScreen(world.getTranslation(), x, y))
        draw->AddText(ImVec2(x+10, y-7), selected ? IM_COL32(255, 160, 0, 255) : toImColor(type->color, 220),
          (nodeLabel(node) == type->name ? type->name : nodeLabel(node)+" ("+type->name+")").c_str());
    }
    if (info->kind != Level::NodeKind::Model){
      Vec3f at = world.getTranslation();
      float x, y;
      ImU32 color = selected ? IM_COL32(255, 160, 0, 255) : type ? toImColor(type->color, 230) : IM_COL32(255, 255, 255, 220);
      if (type)
        drawShape(draw, world, *type, color);
      if (info->kind == Level::NodeKind::Camera)
        drawCamera(draw, world, info->camera, color);
      if (gfx()->toScreen(at, x, y)){
        if (info->kind == Level::NodeKind::Camera){
          draw->AddCircleFilled(ImVec2(x, y), 4, color);
          if (level().getStartCamera() == node)
            draw->AddCircle(ImVec2(x, y), 8, color, 0, 2);
        }
        else if (info->kind == Level::NodeKind::Light){
          const CGE::Color& c = info->light->getColor();
          draw->AddCircleFilled(ImVec2(x, y), 7, IM_COL32((int)(c.r*255), (int)(c.g*255), (int)(c.b*255), 255));
          draw->AddCircle(ImVec2(x, y), 8, color, 0, 2);
          if (info->light->getType() != Light::Point){
            Vec4f dir = world*Vec4f(0, 0, -1, 0);
            float x1, y1;
            if (gfx()->toScreen(at+Vec3f(dir.x, dir.y, dir.z).normalized(), x1, y1))
              draw->AddLine(ImVec2(x, y), ImVec2(x1, y1), color, 2);
          }
        }
        else if (type && type->shape == ObjectType::Shape::Point){
          draw->AddQuadFilled(ImVec2(x, y-7), ImVec2(x+7, y), ImVec2(x, y+7), ImVec2(x-7, y), toImColor(type->color));
          draw->AddQuad(ImVec2(x, y-7), ImVec2(x+7, y), ImVec2(x, y+7), ImVec2(x-7, y), color, 2);
          //the way it faces
          Vec4f dir = world*Vec4f(0, 0, -1, 0);
          drawLine(draw, at, at+Vec3f(dir.x, dir.y, dir.z).normalized()*0.75f, color, 2);
        }
        else if (!info->sound.file.empty() || info->sound.spatial){
          //a loudspeaker
          const ImVec2 speaker[] = {ImVec2(x-8, y-3), ImVec2(x-4, y-3), ImVec2(x+1, y-8), ImVec2(x+1, y+8), ImVec2(x-4, y+3), ImVec2(x-8, y+3)};
          draw->AddPolyline(speaker, IM_ARRAYSIZE(speaker), color, ImDrawFlags_Closed, 2);
          for (float r : {5.0f, 9.0f}){
            draw->PathArcTo(ImVec2(x+1, y), r, -0.8f, 0.8f);
            draw->PathStroke(color, 0, 2);
          }
          if (selected && info->sound.spatial){
            //where it has its volume, and where it ends; not scaled with the node
            Matrix place(Matrix::Translation, at);
            drawRings(draw, place, info->sound.unitSize, IM_COL32(255, 160, 0, 120));
            if (info->sound.maxDistance > 0)
              drawRings(draw, place, info->sound.maxDistance, color);
          }
        }
        else{
          draw->AddQuad(ImVec2(x, y-6), ImVec2(x+6, y), ImVec2(x, y+6), ImVec2(x-6, y), color, 2);
        }
        string label = nodeLabel(node);
        if (type && label != type->name)
          label += " ("+type->name+")";
        draw->AddText(ImVec2(x+10, y-7), color, label.c_str());
        float distance = sqrtf((mouse.x-x)*(mouse.x-x)+(mouse.y-y)*(mouse.y-y));
        if (distance < 10 && distance < hoveredDistance){
          hovered = node;
          hoveredDistance = distance;
        }
      }
    }
    hovered = drawMarkers(draw, level().getChildren(node), hovered, hoveredDistance);
  }
  return hovered;
}

void view(){
  ImGuiIO& io = ImGui::GetIO();
  ImGuizmo::BeginFrame();
  //behind the docked windows, over the 3D view
  ImGuizmo::SetDrawlist(ImGui::GetBackgroundDrawList());
  ImGuizmo::SetOrthographic(false);
  ImGuizmo::SetRect(0, 0, io.DisplaySize.x, io.DisplaySize.y);
  Matrix viewMat = gfx()->getCam().getViewMat();
  Matrix proj = gfx()->getProjection();
  Editor* editor = Editor::instance();
  ImDrawList* draw = ImGui::GetBackgroundDrawList();
  drawColliders(draw);
  float hoveredDistance = FLT_MAX;
  SceneNode* marker = drawMarkers(draw, level().getChildren(nullptr), nullptr, hoveredDistance);
  SceneNode* node = gfx()->getCurrNode();
  if (node){
    Vec3f lo, hi;
    if (gfx()->getBounds(node, lo, hi))
      drawBox(draw, lo, hi, IM_COL32(255, 160, 0, 255));
    //the gizmo works on the node in the world
    Matrix world = node->getWorldTrafo();
    float m[16];
    memcpy(m, world.getData(), sizeof(m));
    ImGuizmo::OPERATION op = editor->getGizmo() == Editor::Gizmo::Rotate ? ImGuizmo::ROTATE :
      editor->getGizmo() == Editor::Gizmo::Scale ? ImGuizmo::SCALE : ImGuizmo::TRANSLATE;
    //scaling is along the node's axes
    ImGuizmo::MODE mode = editor->isLocal() || op == ImGuizmo::SCALE ? ImGuizmo::LOCAL : ImGuizmo::WORLD;
    bool snap = editor->getSnap() != io.KeyCtrl;
    float snapValues[3];
    float step = op == ImGuizmo::ROTATE ? editor->getAngleStep() : op == ImGuizmo::SCALE ? editor->getScaleStep() : editor->getGridStep();
    snapValues[0] = snapValues[1] = snapValues[2] = step;
    //no gizmo while a window is over the view or a dialog is open
    ImGuizmo::Enable(state.dialog == Dialog::None && !ImGui::IsPopupOpen(nullptr, ImGuiPopupFlags_AnyPopupId));
    if (!state.gizmoUsed){
      float local[16], t[3], r[3];
      memcpy(local, node->getTrafo().getData(), sizeof(local));
      ImGuizmo::DecomposeMatrixToComponents(local, t, r, state.scaleStart);
    }
    if (ImGuizmo::Manipulate(viewMat.getData(), proj.getData(), op, mode, m, nullptr, snap && step > 0 ? snapValues : nullptr)){
      SceneNode* parent = node->getParent();
      Matrix parentWorld = parent ? parent->getWorldTrafo() : Matrix(Matrix::Identity);
      Matrix local = parentWorld.inverse()*Matrix(m);
      if (op == ImGuizmo::SCALE && editor->isUniform()){
        //any handle scales the three axes together, by the factor of the
        //dragged one since the drag started
        float now[16], t[3], r[3], after[3];
        memcpy(now, local.getData(), sizeof(now));
        ImGuizmo::DecomposeMatrixToComponents(now, t, r, after);
        uniformScale(state.scaleStart, after);
        ImGuizmo::RecomposeMatrixFromComponents(t, r, after, now);
        local = Matrix(now);
      }
      node->setTrafo(local);
      changed();
    }
  }
  bool gizmo = node && (ImGuizmo::IsUsing() || ImGuizmo::IsOver());
  state.gizmoUsed = node && ImGuizmo::IsUsing();
  bool overView = !io.WantCaptureMouse && !ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow);
  //a click on the view selects what is under the mouse: a mark, else a model
  if (overView && !gizmo && ImGui::IsMouseClicked(ImGuiMouseButton_Left) && state.dialog == Dialog::None){
    if (marker)
      gfx()->setCurrNode(marker);
    else{
      CGE::Ray ray = gfx()->pickingRay(io.MousePos.x, io.MousePos.y);
      gfx()->setCurrNode(level().pick(ray));
    }
  }
  //a model dragged from the assets, dropped onto the view: on the ground under the mouse
  if (!state.draggedModel.empty()){
    bool overAnyWindow = ImGui::IsWindowHovered(ImGuiHoveredFlags_AnyWindow | ImGuiHoveredFlags_AllowWhenBlockedByActiveItem);
    Vec3f point;
    bool onGround = gfx()->groundPoint(io.MousePos.x, io.MousePos.y, 0, point);
    if (!overAnyWindow && onGround){
      point = editor->snapPoint(point);
      float x, y;
      if (gfx()->toScreen(point, x, y))
        draw->AddCircle(ImVec2(x, y), 10, IM_COL32(255, 160, 0, 255), 0, 2);
    }
    if (ImGui::IsMouseReleased(ImGuiMouseButton_Left)){
      if (!overAnyWindow){
        //in front of the camera if the ground isn't under the mouse
        gfx()->addModelFile(state.draggedModel, onGround ? &point : nullptr);
      }
      state.draggedModel.clear();
    }
    else if (!ImGui::IsMouseDown(ImGuiMouseButton_Left))
      state.draggedModel.clear();
  }
}

// --- the import ---

//! starts a scan or an import in the background; its result is taken in by finishImportJob
void startImportJob(ImportState::Job job){
  ImportState& imp = importState;
  if (imp.running || !imp.importer)
    return;
  imp.job = job;
  imp.progress.reset(new CGE::ImportProgress());
  imp.result = std::make_shared<ImportResult>();
  imp.running = true;
  CGE::Importer* importer = imp.importer;
  CGE::ImportProgress* progress = imp.progress.get();
  std::shared_ptr<ImportResult> result = imp.result;
  string source = imp.source;
  if (job == ImportState::Job::Scan){
    imp.worker = std::thread([importer, progress, result, source](){
      result->ok = importer->scan(source, result->contents, result->error, progress);
      importState.running = false;
    });
    return;
  }
  //the import: the levels name the models by the target as the assets do (relative to the working directory)
  CGE::ImportOptions options;
  options.maxTextureSize = imp.maxTexture;
  options.assetFolder = assetPathOf(imp.target);
  //all chosen is the same as no choice, which also imports what a scan doesn't list
  if (imp.chosen.size() < imp.contents.models.size() + imp.contents.levels.size())
    options.selection.assign(imp.chosen.begin(), imp.chosen.end());
  string target = imp.target;
  imp.reportTarget = assetPathOf(imp.target);
  //the mapping file only for an importer that reads it (the window shows it only then)
  if (!imp.mapping.empty() && importer->takesMapping()){
    std::ifstream in(imp.mapping, std::ios::binary);
    string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    string error;
    if (!in.good() && text.empty())
      error = "can't read "+imp.mapping;
    else if (!CGE::JsonValue::parse(text, options.mapping, &error))
      error = imp.mapping+": "+error;
    if (!error.empty()){
      imp.running = false;
      imp.job = ImportState::Job::None;
      imp.imported = true;
      imp.importError = error;
      imp.report = CGE::ImportReport();
      return;
    }
  }
  imp.worker = std::thread([importer, progress, result, source, target, options](){
    result->ok = CGE::importInto(*importer, source, target, options, result->report, result->error, progress);
    importState.running = false;
  });
}

//! takes in the result of the job in the background once it is done
void finishImportJob(){
  ImportState& imp = importState;
  if (imp.running || !imp.worker.joinable())
    return;
  imp.worker.join();
  ImportResult& result = *imp.result;
  if (imp.job == ImportState::Job::Scan){
    imp.scanned = result.ok;
    imp.scanError = result.ok ? string() : result.error;
    imp.contents = result.contents;
    imp.chosen.clear();
    //everything chosen at first
    imp.chosen.insert(imp.contents.models.begin(), imp.contents.models.end());
    imp.chosen.insert(imp.contents.levels.begin(), imp.contents.levels.end());
  }
  else{
    imp.imported = true;
    imp.importError = result.ok ? string() : result.error;
    imp.report = result.report;
    //the new files in the assets
    state.assetsListed = false;
  }
  imp.job = ImportState::Job::None;
  imp.result.reset();
}

//! stops the job in the background and waits for it (when the editor ends)
void stopImportJob(){
  ImportState& imp = importState;
  if (imp.progress)
    imp.progress->cancel();
  if (imp.worker.joinable())
    imp.worker.join();
  imp.running = false;
}

void chooseImportSource(const string& source){
  ImportState& imp = importState;
  if (imp.running)
    return;
  imp.source = source;
  imp.sourceText = source;
  imp.importer = CGE::findImporter(source);
  imp.scanned = false;
  imp.scanError.clear();
  imp.contents = CGE::ImportContents();
  imp.chosen.clear();
  imp.imported = false;
  //the target: imported/<the project's name>, below the working directory
  string name = source;
  while (!name.empty() && (name.back() == '/' || name.back() == '\\'))
    name.pop_back();
  //Godot's project file is always project.godot: the project's name is its folder's
  string file = name.substr(name.find_last_of("/\\") == string::npos ? 0 : name.find_last_of("/\\")+1);
  std::transform(file.begin(), file.end(), file.begin(), [](unsigned char c){return (char)tolower(c);});
  if (file == "project.godot" && name.find_last_of("/\\") != string::npos)
    name.erase(name.find_last_of("/\\"));
  name = name.substr(name.find_last_of("/\\") == string::npos ? 0 : name.find_last_of("/\\")+1);
  if (name.find('.') != string::npos && name.find('.') > 0)
    name = name.substr(0, name.find_last_of('.'));
  imp.target = "imported/"+(name.empty() ? string("project") : name);
  if (imp.importer)
    startImportJob(ImportState::Job::Scan);
}

void openImport(){
  importState.show = true;
  ImGui::SetWindowFocus("Import");
}

//! the models or levels to choose from, with a check box each
void importChoice(const char* label, const vector<string>& names){
  ImportState& imp = importState;
  size_t chosen = 0;
  for (const string& name : names)
    chosen += imp.chosen.count(name);
  if (!ImGui::TreeNodeEx(label, ImGuiTreeNodeFlags_DefaultOpen, "%s (%zu of %zu chosen)", label, chosen, names.size()))
    return;
  ImGui::PushID(label);
  bool all = ImGui::SmallButton("All");
  ImGui::SameLine();
  bool none = ImGui::SmallButton("None");
  if (!imp.filter.empty()){
    ImGui::SameLine();
    ImGui::TextDisabled("(those shown)");
  }
  string filter = imp.filter;
  std::transform(filter.begin(), filter.end(), filter.begin(), [](unsigned char c){return (char)tolower(c);});
  for (const string& name : names){
    string low = name;
    std::transform(low.begin(), low.end(), low.begin(), [](unsigned char c){return (char)tolower(c);});
    if (!filter.empty() && low.find(filter) == string::npos)
      continue;
    if (all)
      imp.chosen.insert(name);
    if (none)
      imp.chosen.erase(name);
    bool on = imp.chosen.count(name) > 0;
    if (ImGui::Checkbox(name.c_str(), &on)){
      if (on)
        imp.chosen.insert(name);
      else
        imp.chosen.erase(name);
    }
  }
  ImGui::PopID();
  ImGui::TreePop();
}

// --- the bake ---

//! where the bake's files go: next to the level, named after it
string bakePrefix(){
  string prefix = gfx()->getLevelFile();
  size_t dot = prefix.find_last_of('.');
  size_t slash = prefix.find_last_of("/\\");
  if (dot != string::npos && (slash == string::npos || dot > slash))
    prefix.erase(dot);
  return prefix;
}

void startBake(){
  BakeState& b = bakeState;
  if (b.running || gfx()->getLevelFile().empty())
    return;
  b.bake.reset(new CGE::LevelBake());
  b.baked = false;
  b.cancel = false;
  b.done = 0;
  b.what = "Preparing";
  b.started = std::chrono::steady_clock::now();
  //the model files get their lightmap coordinates here, while nothing draws them
  string error;
  if (!CGE::prepareLevelBake(level(), bakePrefix(), b.settings, *b.bake, CGE::LightBakeProgress(), &error)){
    b.baked = true;
    b.bakeError = error;
    b.report = b.bake->report;
    b.bake.reset();
    return;
  }
  b.running = true;
  CGE::LevelBake* bake = b.bake.get();
  b.worker = std::thread([bake](){
    BakeState& state = bakeState;
    auto progress = [&state](float done, const std::string& what){
      state.done = done;
      {
        std::lock_guard<std::mutex> lock(state.whatLock);
        state.what = what;
      }
      return !state.cancel;
    };
    state.ok = CGE::runLevelBake(*bake, progress, &state.error);
    state.running = false;
  });
  ImGui::OpenPopup("Baking the lighting");
}

//! takes in the bake's result once it is done
void finishBake(){
  BakeState& b = bakeState;
  if (b.running || !b.worker.joinable())
    return;
  b.worker.join();
  b.baked = true;
  b.bakeError.clear();
  if (b.ok && !CGE::finishLevelBake(level(), *b.bake, &b.bakeError))
    b.ok = false;
  else if (!b.ok)
    b.bakeError = b.error;
  b.report = b.bake->report;
  b.bake.reset();
  b.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now()-b.started).count();
  if (b.ok){
    //the new files in the assets, and the bake in the history
    state.assetsListed = false;
    changed();
  }
}

//! stops the bake and waits for it (when the editor ends)
void stopBake(){
  bakeState.cancel = true;
  if (bakeState.worker.joinable())
    bakeState.worker.join();
  bakeState.running = false;
  bakeState.bake.reset();
}

void bakeWindow(){
  BakeState& b = bakeState;
  finishBake();
  if (!b.show && !b.running)
    return;
  const float size = ImGui::GetFontSize();
  ImGui::SetNextWindowSize(ImVec2(34*size, 30*size), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
  if (!ImGui::Begin("Bake lighting", &b.show, ImGuiWindowFlags_NoDocking)){
    ImGui::End();
    return;
  }
  //what the level has to bake
  int statics = 0, mixed = 0, models = 0;
  for (SceneNode* node : level().getNodes()){
    const Level::NodeInfo* info = level().getInfo(node);
    if (!info)
      continue;
    if (info->kind == Level::NodeKind::Light && info->light){
      statics += info->light->getMobility() == Light::Static;
      mixed += info->light->getMobility() == Light::Mixed;
    }
    if (info->kind == Level::NodeKind::Model && node->isStatic())
      ++models;
  }
  ImGui::TextWrapped("%d static model copies, %d static and %d mixed lights%s", models, statics, mixed,
    level().getSkyStrength() > 0 ? ", the sky light" : "");
  CGE::LightBakeSettings& s = b.settings;
  ImGui::SeparatorText("Lightmaps");
  ImGui::DragFloat("Texels per unit", &s.texelsPerUnit, 0.1f, 0.5f, 200, "%.1f");
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The lightmaps' texel density (View the texel density in the Lighting menu)");
  const int atlasSizes[] = {256, 512, 1024, 2048, 4096};
  int atlas = 3;
  for (int i = 0; i < 5; ++i){
    if (atlasSizes[i] == s.maxAtlasSize)
      atlas = i;
  }
  if (ImGui::Combo("Largest atlas", &atlas, "256\0" "512\0" "1024\0" "2048\0" "4096\0"))
    s.maxAtlasSize = atlasSizes[atlas];
  ImGui::SliderInt("Shadow rays", &s.shadowSamples, 1, 64);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("Rays per texel and light to its source: the soft shadows' smoothness");
  ImGui::SliderInt("Bounces", &s.bounces, 0, 8);
  ImGui::SliderInt("Rays per bounce", &s.bounceSamples, 4, 512);
  ImGui::SliderInt("Filter passes", &s.denoise, 0, 5);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("The edge-aware filter over the bounced light (0: none)");
  ImGui::SeparatorText("Light probes");
  ImGui::DragFloat("Spacing", &s.probeSpacing, 0.05f, 0, 20, s.probeSpacing > 0 ? "%.2f" : "no probes");
  ImGui::SliderInt("Rays per probe", &s.probeSamples, 16, 2048);
  ImGui::SeparatorText("The bake");
  ImGui::SliderInt("Threads", &s.threads, 0, 64, s.threads > 0 ? "%d" : "all cores");
  int seed = (int)s.seed;
  if (ImGui::InputInt("Seed", &seed))
    s.seed = (unsigned)(std::max)(seed, 0);
  bool unsaved = gfx()->getLevelFile().empty();
  ImGui::BeginDisabled(unsaved || b.running);
  if (ImGui::Button("Bake", ImVec2(7*size, 0)))
    startBake();
  ImGui::EndDisabled();
  ImGui::SameLine();
  if (unsaved)
    ImGui::TextDisabled("Save the level first: the files go next to it");
  else
    ImGui::TextDisabled("Into %s_lightmap0.png, ...", bakePrefix().c_str());

  //the bake runs: the level stays as it is
  if (ImGui::BeginPopupModal("Baking the lighting", nullptr, ImGuiWindowFlags_AlwaysAutoResize)){
    string what;
    {
      std::lock_guard<std::mutex> lock(b.whatLock);
      what = b.what;
    }
    ImGui::TextUnformatted(what.c_str());
    char overlay[32];
    snprintf(overlay, sizeof(overlay), "%d%%", (int)(b.done*100));
    ImGui::ProgressBar(b.done, ImVec2(24*size, 0), overlay);
    ImGui::BeginDisabled(b.cancel);
    if (ImGui::Button("Cancel", ImVec2(7*size, 0)))
      b.cancel = true;
    ImGui::EndDisabled();
    if (!b.running)
      ImGui::CloseCurrentPopup();
    ImGui::EndPopup();
  }

  //the report
  if (b.baked && !b.running){
    ImGui::Separator();
    const CGE::LevelBakeReport& r = b.report;
    if (!b.bakeError.empty())
      ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "Not baked: %s", b.bakeError.c_str());
    else{
      ImGui::TextWrapped("Baked in %.1f s: %d meshes with %d lights into %d lightmaps; %lld texels, %lld of them inside other geometry",
        b.seconds, r.meshes, r.lights, (int)r.files.size(), r.texels, r.insideTexels);
      if (r.mixedLights > 0)
        ImGui::TextWrapped("%d of %d mixed lights have their shadows in %d shadow masks", r.maskedLights, r.mixedLights,
          (int)r.shadowMaskFiles.size());
      if (r.probes > 0)
        ImGui::TextWrapped("%d light probes, %d of them inside geometry", r.probes, r.insideProbes);
      for (const string& file : r.rewritten)
        ImGui::TextWrapped("Written with lightmap coordinates: %s", file.c_str());
      ImGui::TextDisabled("Save the level to keep the bake");
    }
    if (!r.warnings.empty() && ImGui::TreeNode("##warnings", "%d warnings", (int)r.warnings.size())){
      for (const string& warning : r.warnings)
        ImGui::TextWrapped("%s", warning.c_str());
      ImGui::TreePop();
    }
  }
  ImGui::End();
}

void importWindow(){
  ImportState& imp = importState;
  finishImportJob();
  if (!imp.show)
    return;
  const float size = ImGui::GetFontSize();
  ImGui::SetNextWindowSize(ImVec2(46*size, 40*size), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
  if (!ImGui::Begin("Import", &imp.show, ImGuiWindowFlags_NoDocking)){
    ImGui::End();
    return;
  }
  const bool busy = imp.running;
  const float buttonWidth = 7*size;

  //the project
  ImGui::BeginDisabled(busy);
  ImGui::TextUnformatted("Project");
  ImGui::SetNextItemWidth(-buttonWidth-ImGui::GetStyle().ItemSpacing.x);
  if (inputString("##source", imp.sourceText, ImGuiInputTextFlags_EnterReturnsTrue))
    chooseImportSource(imp.sourceText);
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("A project's folder or file; Enter reads it");
  ImGui::SameLine();
  if (ImGui::Button("Choose...", ImVec2(buttonWidth, 0)))
    openFile(FileAction::ImportSource);
  ImGui::EndDisabled();
  if (imp.source.empty()){
    ImGui::TextWrapped("Choose a project to import. The editor imports:");
    for (CGE::Importer* importer : CGE::getImporters())
      ImGui::BulletText("%s", importer->getSourceDescription().c_str());
  }
  else if (!imp.importer)
    ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "No importer takes this. It must be a project's folder or file that the editor imports.");
  else if (!imp.scanError.empty())
    ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "%s", imp.scanError.c_str());
  else if (imp.scanned){
    const CGE::ImportContents& c = imp.contents;
    ImGui::Text("%s: %zu models, %zu materials, %zu textures, %zu levels", c.kind.c_str(), c.models.size(), c.materials.size(),
                c.textures.size(), c.levels.size());
    if (!c.notes.empty()){
      ImGui::SameLine();
      ImGui::TextColored(ImVec4(1, 0.7f, 0.3f, 1), "(%zu files not read)", c.notes.size());
      if (ImGui::IsItemHovered()){
        string text;
        for (size_t i = 0; i < c.notes.size() && i < 20; ++i)
          text += c.notes[i]+"\n";
        ImGui::SetTooltip("%s", text.c_str());
      }
    }
  }

  //what to import
  if (imp.scanned && !busy){
    ImGui::Separator();
    ImGui::SetNextItemWidth(14*size);
    inputString("Filter", imp.filter);
    const float listHeight = (std::max)(6*size, ImGui::GetContentRegionAvail().y-13*ImGui::GetFrameHeightWithSpacing());
    if (ImGui::BeginChild("##choice", ImVec2(0, listHeight), ImGuiChildFlags_Borders)){
      importChoice("Levels", imp.contents.levels);
      importChoice("Models", imp.contents.models);
    }
    ImGui::EndChild();
    ImGui::TextDisabled("A level brings the models it places; the materials and textures come with the models that use them.");

    //the options
    ImGui::Separator();
    ImGui::SetNextItemWidth(-12*size);
    inputString("Target folder", imp.target);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Below the working directory, where the assets are; the levels name the models by it");
    const char* caps[] = {"no limit", "4096", "2048", "1024", "512", "256"};
    const int capSizes[] = {0, 4096, 2048, 1024, 512, 256};
    int cap = 0;
    for (int i = 0; i < IM_ARRAYSIZE(capSizes); ++i){
      if (capSizes[i] == imp.maxTexture)
        cap = i;
    }
    ImGui::SetNextItemWidth(8*size);
    if (ImGui::Combo("Largest texture", &cap, caps, IM_ARRAYSIZE(caps)))
      imp.maxTexture = capSizes[cap];
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Larger textures are halved until they fit");
    if (imp.importer->takesMapping()){
      ImGui::SetNextItemWidth(-buttonWidth-12*size);
      inputString("##mapping", imp.mapping);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("A JSON file that maps the project's materials onto the engine's (optional)");
      ImGui::SameLine();
      if (ImGui::Button("Choose...##mapping", ImVec2(buttonWidth, 0)))
        openFile(FileAction::ImportMapping);
      ImGui::SameLine();
      ImGui::TextUnformatted("Mapping file");
    }
    bool nothing = imp.chosen.empty();
    bool noTarget = assetPathOf(imp.target).empty();
    ImGui::BeginDisabled(nothing || noTarget);
    if (ImGui::Button("Import", ImVec2(buttonWidth, 0)))
      startImportJob(ImportState::Job::Import);
    ImGui::EndDisabled();
    if (nothing || noTarget){
      ImGui::SameLine();
      ImGui::TextDisabled(nothing ? "Choose a model or a level" : "Give the target folder");
    }
  }

  //the job in the background
  if (busy && imp.progress){
    CGE::ImportProgress::State p = imp.progress->get();
    ImGui::Separator();
    ImGui::TextUnformatted(imp.job == ImportState::Job::Scan ? "Reading the project..." : "Importing...");
    char overlay[128];
    //a stage whose steps aren't known before (total 0) shows its count
    if (p.total > 0)
      snprintf(overlay, sizeof(overlay), "%s: %zu of %zu", p.stage.c_str(), p.done, p.total);
    else
      snprintf(overlay, sizeof(overlay), "%s: %zu", p.stage.c_str(), p.done);
    ImGui::ProgressBar(p.total > 0 ? (float)p.done/p.total : 0.0f, ImVec2(-buttonWidth-ImGui::GetStyle().ItemSpacing.x, 0), overlay);
    ImGui::SameLine();
    ImGui::BeginDisabled(imp.progress->cancelled());
    if (ImGui::Button("Cancel", ImVec2(buttonWidth, 0)))
      imp.progress->cancel();
    ImGui::EndDisabled();
  }

  //the report
  if (imp.imported && !busy){
    ImGui::Separator();
    const CGE::ImportReport& r = imp.report;
    if (!imp.importError.empty())
      ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "Not imported: %s", imp.importError.c_str());
    else{
      ImGui::Text("%s%d models, %d materials, %d textures, %d levels written into %s", r.cancelled ? "Cancelled: " : "",
                  r.models, r.materials, r.textures, r.levels, imp.reportTarget.c_str());
      if (r.cancelled)
        ImGui::TextDisabled("The files written until then are there.");
      for (const string& file : r.files){
        if (!Graphic::isLevelFile(file))
          continue;
        ImGui::PushID(file.c_str());
        if (ImGui::SmallButton("Open"))
          ask(Pending::Open, imp.reportTarget+"/"+file);
        ImGui::PopID();
        ImGui::SameLine();
        ImGui::TextUnformatted(file.c_str());
      }
      if (!r.projectFile.empty())
        ImGui::Text("The project file: %s", r.projectFile.c_str());
      if (!r.removed.empty() && ImGui::TreeNode("##removed", "Removed, no longer part of the import (%zu)", r.removed.size())){
        for (const string& file : r.removed)
          ImGui::TextUnformatted(file.c_str());
        ImGui::TreePop();
      }
      if (!r.errors.empty() && ImGui::TreeNode("##errors", "Not imported (%zu)", r.errors.size())){
        for (const string& line : r.errors)
          ImGui::TextColored(ImVec4(1, 0.5f, 0.4f, 1), "%s", line.c_str());
        ImGui::TreePop();
      }
      if (!r.notes.empty() && ImGui::TreeNode("##notes", "Notes: what was approximated or left out (%zu)", r.notes.size())){
        for (const string& line : r.notes)
          ImGui::TextWrapped("%s", line.c_str());
        ImGui::TreePop();
      }
    }
  }

  ImGui::Separator();
  ImGui::PushTextWrapPos(0);
  ImGui::TextDisabled("Whether an asset may be used outside the program it was made for is a matter of its licence. "
                      "The editor isn't affiliated with Epic Games or the Godot Foundation; product names only say what is imported.");
  ImGui::PopTextWrapPos();
  ImGui::End();
}

// --- the menus ---

bool shortcut(ImGuiKeyChord chord){
  //nothing changes the level while its lighting is baked
  return !ImGui::GetIO().WantTextInput && !ScriptEditor::isFocused() && !bakeState.running && ImGui::IsKeyChordPressed(chord);
}

//! starts the level or the project, with its output in view
void runGame(bool project){
  state.showConsole = true;
  ImGui::SetWindowFocus(CONSOLE);
  if (project)
    Run::project();
  else
    Run::level();
}

void mainMenu(){
  Editor* editor = Editor::instance();
  SceneNode* node = gfx()->getCurrNode();
  bool levelNode = level().isLevelNode(node);
  if (ImGui::BeginMainMenuBar()){
    if (ImGui::BeginMenu("File")){
      if (ImGui::MenuItem("New level", "Ctrl+N"))
        ask(Pending::New);
      if (ImGui::MenuItem("Open level...", "Ctrl+O"))
        openFile(FileAction::OpenLevel);
      if (ImGui::MenuItem("Save level", "Ctrl+S")){
        if (gfx()->getLevelFile().empty())
          openFile(FileAction::SaveLevel);
        else
          gfx()->saveLevel();
      }
      if (ImGui::MenuItem("Save level as...", "Ctrl+Shift+S"))
        openFile(FileAction::SaveLevel);
      if (ImGui::MenuItem("Save the scripts", nullptr, false, ScriptEditor::hasChanges()))
        ScriptEditor::saveAll();
      ImGui::Separator();
      if (ImGui::MenuItem("Import...", nullptr, false, !bakeState.running))
        openImport();
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Another program's project as models, textures and levels");
      ImGui::Separator();
      if (ImGui::MenuItem("Quit"))
        EXIT();
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Edit")){
      if (ImGui::MenuItem("Undo", "Ctrl+Z", false, gfx()->canUndo()))
        gfx()->undo();
      if (ImGui::MenuItem("Redo", "Ctrl+Y", false, gfx()->canRedo()))
        gfx()->redo();
      ImGui::Separator();
      if (ImGui::MenuItem("Duplicate", "Ctrl+D", false, node != nullptr))
        gfx()->duplicateSelection();
      if (ImGui::MenuItem("Delete", "Del", false, node != nullptr))
        gfx()->deleteSelection();
      if (ImGui::MenuItem("Frame the selection", "F", false, node != nullptr))
        gfx()->frame(node);
      if (ImGui::MenuItem("Select nothing", "Esc", false, node != nullptr))
        gfx()->setCurrNode(nullptr);
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Add")){
      if (ImGui::MenuItem("Model..."))
        openFile(FileAction::AddModelFile);
      if (ImGui::BeginMenu("Model loaded", !level().getModelFiles().empty())){
        for (const auto& entry : level().getModelFiles()){
          if (ImGui::MenuItem(entry.first.c_str()))
            gfx()->addModelFile(entry.first);
        }
        ImGui::EndMenu();
      }
      ImGui::Separator();
      if (ImGui::MenuItem("Plain node"))
        gfx()->addEmpty(false);
      if (ImGui::MenuItem("Plain node below the selection", nullptr, false, levelNode))
        gfx()->addEmpty(true);
      if (ImGui::MenuItem("Collider below the selection", nullptr, false, levelNode))
        gfx()->addCollider();
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("A box around the model, as a node of its own that can be moved; its shape is in the Inspector");
      ImGui::Separator();
      if (ImGui::MenuItem("Point light"))
        gfx()->addLight(Light::Point);
      if (ImGui::MenuItem("Spot light"))
        gfx()->addLight(Light::Spot);
      if (ImGui::MenuItem("Directional light"))
        gfx()->addLight(Light::Directional);
      ImGui::Separator();
      if (ImGui::MenuItem("Camera"))
        gfx()->addCamera();
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Where the view is, looking as it does");
      if (ImGui::MenuItem("Sound in space"))
        gfx()->addSound(true);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Heard from its place; its file is in the Inspector");
      if (ImGui::MenuItem("Sound"))
        gfx()->addSound(false);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The same everywhere, e.g. music");
      const ObjectTypes& types = gfx()->getTypes();
      if (ImGui::BeginMenu("Game object", !types.getTypes().empty())){
        for (const string& category : types.getCategories()){
          //the types without a category at the top
          bool sub = !category.empty() && ImGui::BeginMenu(category.c_str());
          if (!category.empty() && !sub)
            continue;
          for (const ObjectType& type : types.getTypes()){
            if (type.category != category)
              continue;
            if (ImGui::MenuItem(type.name.c_str()))
              gfx()->addObject(type.name);
            if (!type.description.empty() && ImGui::IsItemHovered())
              ImGui::SetTooltip("%s", type.description.c_str());
          }
          if (sub)
            ImGui::EndMenu();
        }
        ImGui::EndMenu();
      }
      if (types.getTypes().empty() && ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
        ImGui::SetTooltip("The level has no object types: choose a types file in the Level window");
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Game")){
      if (ImGui::MenuItem("Run this level", "F5", false, !bakeState.running))
        runGame(false);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("As it is now; its changes needn't be saved");
      if (ImGui::MenuItem("Run the project", "F6", false, !bakeState.running))
        runGame(true);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Its main level (project.json)");
      if (ImGui::MenuItem("Stop", "F8", false, Run::isRunning()))
        Run::stop();
      ImGui::Separator();
      if (ImGui::MenuItem("Make this level the main level"))
        Run::makeMainLevel();
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The level the project starts with, in project.json");
      ImGui::Separator();
      if (ImGui::MenuItem("Export...", nullptr, false, !bakeState.running))
        Export::open();
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The project as a game for Windows, Linux, the web or Android");
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Lighting")){
      if (ImGui::MenuItem("Bake...", nullptr, false, !bakeState.running))
        bakeState.show = true;
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Bakes the static and mixed lights into lightmaps, shadow masks and light probes");
      ImGui::Separator();
      CGE::Gfx::DrawContext& ctx = *CGE::Engine::instance()->getDrawContext();
      CGE::Gfx::DrawContext::LightingView lighting = ctx.getLightingView();
      if (ImGui::MenuItem("Lit", nullptr, lighting == CGE::Gfx::DrawContext::LightingView::Lit))
        ctx.setLightingView(CGE::Gfx::DrawContext::LightingView::Lit);
      if (ImGui::MenuItem("Baked light alone", nullptr, lighting == CGE::Gfx::DrawContext::LightingView::BakedLight))
        ctx.setLightingView(CGE::Gfx::DrawContext::LightingView::BakedLight);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The lightmaps' light on white; what isn't lightmapped shows the light probes' or the sky's light");
      if (ImGui::MenuItem("Texel density", nullptr, lighting == CGE::Gfx::DrawContext::LightingView::TexelDensity))
        ctx.setLightingView(CGE::Gfx::DrawContext::LightingView::TexelDensity);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Each lightmap texel a square of the checker; what isn't lightmapped is purple");
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")){
      ImGui::MenuItem("Hierarchy", nullptr, &state.showHierarchy);
      ImGui::MenuItem("Inspector", nullptr, &state.showInspector);
      ImGui::MenuItem("Level", nullptr, &state.showLevel);
      ImGui::MenuItem("Assets", nullptr, &state.showAssets);
      ImGui::MenuItem("Console", nullptr, &state.showConsole);
      ImGui::Separator();
      bool grid = editor->getShowGrid();
      if (ImGui::MenuItem("Grid", nullptr, &grid))
        editor->setShowGrid(grid);
      bool lights = gfx()->hasDefaultLights();
      if (ImGui::MenuItem("Default lights", nullptr, &lights))
        gfx()->setDefaultLights(lights);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Light from the camera while the level has no lights");
      bool shadows = gfx()->hasShadows();
      if (ImGui::MenuItem("Shadows", nullptr, &shadows))
        gfx()->setShadows(shadows);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Real-time shadows of the lights that cast them (Inspector, Light)");
      ImGui::MenuItem("Colliders", nullptr, &state.showColliders);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Their outlines (Inspector, Physics); a mesh's triangles only when it is selected");
      if (ImGui::MenuItem("Arrow keys..."))
        openOptions();
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("The plane the arrow keys move the selection in, and their step");
      ImGui::Separator();
      if (ImGui::MenuItem("Reset the layout"))
        state.layoutDone = false;
      ImGui::MenuItem("ImGui demo", nullptr, &state.showDemo);
      ImGui::EndMenu();
    }
    //the gizmo and the snapping
    ImGui::Separator();
    int gizmo = (int)editor->getGizmo();
    if (ImGui::RadioButton("Move (W)", &gizmo, 0))
      editor->setGizmo(Editor::Gizmo::Translate);
    if (ImGui::RadioButton("Turn (E)", &gizmo, 1))
      editor->setGizmo(Editor::Gizmo::Rotate);
    if (ImGui::RadioButton("Scale (R)", &gizmo, 2))
      editor->setGizmo(Editor::Gizmo::Scale);
    if (gizmo == 2){
      bool uniform = editor->isUniform();
      if (ImGui::Checkbox("Uniform", &uniform))
        editor->setUniform(uniform);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Scaling changes the three axes together");
    }
    bool local = editor->isLocal();
    if (ImGui::Checkbox("Local", &local))
      editor->setLocal(local);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("The gizmo along the node's axes, else the world's");
    bool snap = editor->getSnap();
    if (ImGui::Checkbox("Snap", &snap))
      editor->setSnap(snap);
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("To the grid, the angle step and the scale step; Ctrl while dragging swaps it");
    ImGui::SetNextItemWidth(4*ImGui::GetFontSize());
    float step = editor->getGridStep();
    if (ImGui::DragFloat("##grid", &step, 0.05f, 0.01f, 1000, "grid %.2f"))
      editor->setGridStep((std::max)(step, 0.01f));
    ImGui::SetNextItemWidth(4*ImGui::GetFontSize());
    float angle = editor->getAngleStep();
    if (ImGui::DragFloat("##angle", &angle, 0.5f, 1, 180, "%.0f"))
      editor->setAngleStep(angle);
    ImGui::SetNextItemWidth(4*ImGui::GetFontSize());
    float scale = editor->getScaleStep();
    if (ImGui::DragFloat("##scale", &scale, 0.01f, 0.01f, 10, "x%.2f"))
      editor->setScaleStep(scale);
    //the level's name on the right, with a star for unsaved changes
    string name = gfx()->getLevelFile().empty() ? "new level" : gfx()->getLevelFile();
    if (gfx()->isModified())
      name += " *";
    float width = ImGui::CalcTextSize(name.c_str()).x;
    if (ImGui::GetCursorPosX() < ImGui::GetWindowWidth()-width-ImGui::GetStyle().ItemSpacing.x*2)
      ImGui::SameLine(ImGui::GetWindowWidth()-width-ImGui::GetStyle().ItemSpacing.x*2);
    ImGui::TextDisabled("%s", name.c_str());
    ImGui::EndMainMenuBar();
  }
  //the shortcuts
  if (shortcut(ImGuiMod_Ctrl | ImGuiKey_N))
    ask(Pending::New);
  if (shortcut(ImGuiMod_Ctrl | ImGuiKey_O))
    openFile(FileAction::OpenLevel);
  if (shortcut(ImGuiMod_Ctrl | ImGuiKey_S)){
    if (gfx()->getLevelFile().empty())
      openFile(FileAction::SaveLevel);
    else
      gfx()->saveLevel();
  }
  if (shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_S))
    openFile(FileAction::SaveLevel);
  if (shortcut(ImGuiMod_Ctrl | ImGuiKey_Z))
    gfx()->undo();
  if (shortcut(ImGuiMod_Ctrl | ImGuiKey_Y) || shortcut(ImGuiMod_Ctrl | ImGuiMod_Shift | ImGuiKey_Z))
    gfx()->redo();
  if (shortcut(ImGuiMod_Ctrl | ImGuiKey_D))
    gfx()->duplicateSelection();
  //also while a script is typed
  bool run = !ImGui::GetIO().WantTextInput || ScriptEditor::isFocused();
  if (run && !bakeState.running && ImGui::IsKeyPressed(ImGuiKey_F5, false))
    runGame(false);
  if (run && !bakeState.running && ImGui::IsKeyPressed(ImGuiKey_F6, false))
    runGame(true);
  if (ImGui::IsKeyPressed(ImGuiKey_F8, false))
    Run::stop();
}

void dock(){
  ImGuiID dockspace = ImGui::DockSpaceOverViewport(0, nullptr, ImGuiDockNodeFlags_PassthruCentralNode);
  if (state.layoutDone)
    return;
  state.layoutDone = true;
  //the hierarchy on the left, the inspector and the level on the right, the assets and the console below; the view in the middle
  ImGui::DockBuilderRemoveNode(dockspace);
  ImGui::DockBuilderAddNode(dockspace, (int)ImGuiDockNodeFlags_DockSpace | (int)ImGuiDockNodeFlags_PassthruCentralNode);
  ImGui::DockBuilderSetNodeSize(dockspace, ImGui::GetMainViewport()->WorkSize);
  ImGuiID rest, left, right, bottom;
  ImGui::DockBuilderSplitNode(dockspace, ImGuiDir_Left, 0.2f, &left, &rest);
  ImGui::DockBuilderSplitNode(rest, ImGuiDir_Right, 0.3f, &right, &rest);
  ImGui::DockBuilderSplitNode(rest, ImGuiDir_Down, 0.28f, &bottom, &rest);
  ImGui::DockBuilderDockWindow(HIERARCHY, left);
  ImGui::DockBuilderDockWindow(INSPECTOR, right);
  ImGui::DockBuilderDockWindow(LEVEL, right);
  ImGui::DockBuilderDockWindow(CONSOLE, bottom);
  ImGui::DockBuilderDockWindow(ASSETS, bottom);
  ImGui::DockBuilderFinish(dockspace);
  state.showHierarchy = state.showInspector = state.showLevel = state.showAssets = state.showConsole = true;
}

void messageWindow(){
  const string& message = gfx()->getMessage();
  if (message.empty())
    return;
  const ImGuiViewport* viewport = ImGui::GetMainViewport();
  ImGui::SetNextWindowPos(ImVec2(viewport->WorkPos.x+viewport->WorkSize.x*0.5f, viewport->WorkPos.y+viewport->WorkSize.y-ImGui::GetFontSize()),
    ImGuiCond_Always, ImVec2(0.5f, 1));
  ImGui::SetNextWindowSizeConstraints(ImVec2(0, 0), ImVec2(viewport->WorkSize.x*0.6f, viewport->WorkSize.y*0.5f));
  if (ImGui::Begin("##message", nullptr, ImGuiWindowFlags_AlwaysAutoResize | ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
    ImGuiWindowFlags_NoDocking | ImGuiWindowFlags_NoFocusOnAppearing)){
    ImGui::PushTextWrapPos(viewport->WorkSize.x*0.55f);
    ImGui::TextUnformatted(message.c_str());
    ImGui::PopTextWrapPos();
    if (ImGui::SmallButton("OK"))
      gfx()->setMessage("");
  }
  ImGui::End();
}

}

void Menu::render(){
  if (!ImGui::GetCurrentContext())
    return;
  //the view first: its gizmo window lies behind the others
  view();
  mainMenu();
  dock();
  hierarchyWindow();
  inspectorWindow();
  levelWindow();
  Run::update();
  Run::window(CONSOLE, &state.showConsole);
  assetsWindow();
  ScriptEditor::window();
  messageWindow();
  importWindow();
  Export::window();
  bakeWindow();
  if (state.showDemo)
    ImGui::ShowDemoWindow(&state.showDemo);
  switch (state.dialog){
    case Dialog::File:
      fileDialog();
      break;
    case Dialog::Options:
      optionsDialog();
      break;
    case Dialog::None:
      break;
  }
  discardQuestion();
  //a change is kept in the history once it is done: no widget, gizmo or button in use
  if (state.changed && !ImGui::IsAnyItemActive() && !state.gizmoUsed && !ImGui::IsMouseDown(ImGuiMouseButton_Left)){
    state.changed = false;
    gfx()->commit();
  }
}

bool Menu::isBusy(){
  return bakeState.running;
}

void Menu::release(){
  Run::release();
  stopBake();
  stopImportJob();
  Export::release();
  preview.player.reset();
  thumbnails.clear();
  ScriptEditor::release();
}
