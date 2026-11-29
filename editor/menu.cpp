#include "menu.h"
#include "graphics.h"
#include "editor.h"
#include "tdmExport.h"

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>

#include <imgui.h>
#include <imgui_internal.h>
#include <ImGuizmo.h>

#include "system/engine.h"
#include "system/file.h"
#include "mesh/animation.h"
#include "mesh/mesh.h"
#include "mesh/model.h"
#include "mesh/modelfile.h"
#include "renderer/level.h"
#include "renderer/material.h"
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
using CGE::Mesh;
using CGE::Model;
using CGE::ModelFile;
using CGE::SceneNode;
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

// drag and drop: a level node (SceneNode*), an asset's path
const char* PAYLOAD_NODE = "CGE_LEVEL_NODE";
const char* PAYLOAD_MODEL = "CGE_ASSET_MODEL";
const char* PAYLOAD_IMAGE = "CGE_ASSET_IMAGE";

//! the dialogs; one is open at a time
enum class Dialog{
  None,
  File,
  AddModel,
  Properties,
  AssignTexture,
  Options,
};

//! what the file dialog was opened for
enum class FileAction{
  OpenLevel,
  SaveLevel,
  AddModelFile,
  AddMesh,
  AddTexture,
  SaveScene,
  LoadScene,
};

//! what waits for the user to throw away the level's changes
enum class Pending{
  None,
  New,
  Open,
};

const int NUM_ATTRIBS = 8;
const int NUM_STAGES = 8;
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
  //the selected list entry
  int selected = -1;
  //the texture stage
  int stage = 0;
  //the current model's attributes
  char attribs[NUM_ATTRIBS][64] = {};
  int plane = 0;
  float gridStep = 1;
  //the docked layout is made once
  bool layoutDone = false;
  //a change waits to be kept in the history until no widget is used any more
  bool changed = false;
  //the gizmo was dragged in the last frame
  bool gizmoUsed = false;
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
  float thumbSize = 4;
  //the rotation shown, which isn't read back from the matrix while it is edited
  SceneNode* eulerNode = nullptr;
  float euler[3] = {0, 0, 0};
  //the showing of the windows
  bool showHierarchy = true;
  bool showInspector = true;
  bool showLevel = true;
  bool showAssets = true;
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
  state.selected = -1;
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
    else if (state.fileAction == FileAction::OpenLevel || state.fileAction == FileAction::SaveLevel)
      fits = Graphic::isLevelFile(file);
    if (fits)
      files.push_back(file);
  }
  state.files.swap(files);
  std::sort(state.dirs.begin(), state.dirs.end());
  std::sort(state.files.begin(), state.files.end());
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
  string file = state.cwd+SEPARATOR+relFile;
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
    case FileAction::AddMesh:
      gfx()->addMesh(relFile);
      break;
    case FileAction::AddTexture:
      gfx()->addTexture(relFile);
      break;
    case FileAction::SaveScene:
      gfx()->getScene().save(file);
      gfx()->setFilename(file);
      if (!level().getChildren(nullptr).empty())
        gfx()->setMessage("The old scene file keeps the old scene's models, not the level's (File, Save level)");
      break;
    case FileAction::LoadScene:
      gfx()->loadScene(file);
      gfx()->setFilename(file);
      break;
  }
  close();
}

void fileDialog(){
  if (beginDialog("Choose a file", 50, 30)){
    ImGui::TextUnformatted(state.path.c_str());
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

// --- old scenes' dialogs ---

//! a list box of names that sets state.selected
void selectionList(const char* id, const vector<string>& names){
  if (ImGui::BeginListBox(id, ImVec2(-FLT_MIN, -ImGui::GetFrameHeightWithSpacing()*2))){
    for (int i = 0; i < (int)names.size(); i++){
      ImGui::PushID(i);
      if (ImGui::Selectable(names[i].c_str(), state.selected == i))
        state.selected = i;
      ImGui::PopID();
    }
    ImGui::EndListBox();
  }
}

void addModelDialog(){
  if (beginDialog("Add a model of a mesh", 30, 30)){
    vector<string> names;
    for (Mesh* mesh : gfx()->getScene().getMeshes())
      names.push_back(mesh->getName());
    selectionList("##meshes", names);
    if (ImGui::Button("OK", ImVec2(6*ImGui::GetFontSize(), 0))){
      if (state.selected >= 0 && state.selected < (int)names.size())
        gfx()->addModel(state.selected);
      close();
    }
  }
  ImGui::End();
}

void openProperties(){
  Model* mdl = gfx()->getCurrModel();
  for (int i = 0; i < NUM_ATTRIBS; i++){
    string text = mdl ? Editor::instance()->attribString(mdl->getAttrib(i)) : "-1";
    snprintf(state.attribs[i], sizeof(state.attribs[i]), "%s", text.c_str());
  }
  open(Dialog::Properties);
}

void evaluateAttribs(){
  Model* mdl = gfx()->getCurrModel();
  if (!mdl)
    return;
  for (int i = 0; i < NUM_ATTRIBS; i++)
    mdl->setAttrib(i, Editor::instance()->attribValue(state.attribs[i]));
}

void propertiesDialog(){
  if (beginDialog("Model attributes", 25, 22)){
    if (!gfx()->getCurrModel())
      ImGui::TextUnformatted("No model of the old scene selected");
    if (ImGui::Button("Assign texture"))
      open(Dialog::AssignTexture);
    for (int i = 0; i < NUM_ATTRIBS; i++){
      char label[32];
      snprintf(label, sizeof(label), "Attribute %d", i);
      ImGui::InputText(label, state.attribs[i], sizeof(state.attribs[i]));
    }
    if (ImGui::Button("Close", ImVec2(6*ImGui::GetFontSize(), 0))){
      evaluateAttribs();
      close();
    }
  }
  ImGui::End();
}

void assignTextureDialog(){
  if (beginDialog("Assign texture", 30, 30)){
    const CGE::Scene& scene = gfx()->getScene();
    vector<string> names;
    for (const string& file : scene.getDeviceTextureNames())
      names.push_back(file.substr(file.find_last_of('/')+1));
    char stage[16];
    snprintf(stage, sizeof(stage), "Stage %d", state.stage);
    if (ImGui::BeginCombo("Texture stage", stage)){
      for (int i = 0; i < NUM_STAGES; i++){
        snprintf(stage, sizeof(stage), "Stage %d", i);
        if (ImGui::Selectable(stage, state.stage == i))
          state.stage = i;
      }
      ImGui::EndCombo();
    }
    selectionList("##textures", names);
    if (ImGui::Button("OK", ImVec2(6*ImGui::GetFontSize(), 0))){
      Model* mdl = gfx()->getCurrModel();
      if (mdl && state.selected >= 0 && state.selected < (int)names.size())
        mdl->assignDeviceTexture(scene.getDeviceTextureAt(state.selected), state.stage);
      close();
    }
  }
  ImGui::End();
}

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

void tdmExport(){
  TDMExport exp;
  std::string file = gfx()->getFilename();
  if (file.empty()){
    gfx()->setMessage("Export TDM needs an old scene file (Old scene, Open or Save)");
    return;
  }
  size_t idx = file.find_last_of('.');
  if (idx != string::npos)
    file.erase(idx+1);
  else
    file += ".";
  file += "tdm";
  exp.exportTDM(gfx()->getScene(), file);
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
  edited |= ImGui::DragFloat3("Scale", s, 0.01f);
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

//! the game's data of a node: keys and values
void propertiesEditor(Level::NodeInfo& info){
  int remove = -1;
  if (ImGui::BeginTable("##properties", 3, ImGuiTableFlags_SizingStretchProp)){
    ImGui::TableSetupColumn("Key", ImGuiTableColumnFlags_WidthStretch, 1);
    ImGui::TableSetupColumn("Value", ImGuiTableColumnFlags_WidthStretch, 1.5f);
    ImGui::TableSetupColumn("", ImGuiTableColumnFlags_WidthFixed);
    for (size_t i = 0; i < info.properties.size(); ++i){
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

void lightEditor(Light& light){
  const char* types[] = {"Directional", "Point", "Spot"};
  int type = (int)light.getType();
  if (ImGui::Combo("Type", &type, types, 3) && type != (int)light.getType()){
    //a light's type is made with it
    Light changedLight((Light::Type)type, CGE::Vec3f());
    changedLight.setColor(light.getColor());
    changedLight.setAttenuation(type == Light::Directional ? 0.0f : (light.getAttenuation() > 0 ? light.getAttenuation() : 0.05f));
    changedLight.setCutoff(light.getCutoff() < 180 ? light.getCutoff() : 30);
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
    //an old scene's model
    ImGui::Text("%s (old scene)", nodeLabel(node).c_str());
    transformEditor(node);
    if (ImGui::Button("Attributes"))
      openProperties();
    ImGui::End();
    return;
  }
  string name = node->getName();
  if (inputString("Name", name)){
    node->setName(name);
    changed();
  }
  const char* kinds[] = {"Plain node", "Model", "Light"};
  ImGui::TextDisabled("%s%s%s", kinds[(int)info->kind], info->kind == Level::NodeKind::Model ? ": " : "", info->model.c_str());
  if (ImGui::CollapsingHeader("Transformation", ImGuiTreeNodeFlags_DefaultOpen))
    transformEditor(node);
  if (info->kind == Level::NodeKind::Light && info->light && ImGui::CollapsingHeader("Light", ImGuiTreeNodeFlags_DefaultOpen))
    lightEditor(*info->light);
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
  if (ImGui::CollapsingHeader("Properties", ImGuiTreeNodeFlags_DefaultOpen))
    propertiesEditor(*info);
  if (ImGui::CollapsingHeader("Script")){
    ImGui::TextDisabled("Kept with the node for the game to run (e.g. Lua)");
    if (inputString("##script", info->script, ImGuiInputTextFlags_AllowTabInput, true,
      ImVec2(-FLT_MIN, 10*ImGui::GetTextLineHeight())))
      changed();
  }
  ImGui::End();
}

// --- the level: its script and materials ---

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
  if (ImGui::CollapsingHeader("Script")){
    ImGui::TextDisabled("Kept with the level for the game to run (e.g. Lua)");
    string script = level().getScript();
    if (inputString("##levelscript", script, ImGuiInputTextFlags_AllowTabInput, true,
      ImVec2(-FLT_MIN, 12*ImGui::GetTextLineHeight()))){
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
  const char* icon = info->kind == Level::NodeKind::Light ? "* " : info->kind == Level::NodeKind::Model ? "" : "+ ";
  //the selection's parents open
  SceneNode* selected = gfx()->getCurrNode();
  for (SceneNode* p = selected ? selected->getParent() : nullptr; p; p = p->getParent()){
    if (p == node)
      ImGui::SetNextItemOpen(true);
  }
  bool open = ImGui::TreeNodeEx(node, flags, "%s%s", icon, nodeLabel(node).c_str());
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
  vector<SceneNode*> others = gfx()->getOtherNodes();
  if (!others.empty()){
    ImGui::SeparatorText("Old scene");
    for (SceneNode* node : others){
      ImGui::PushID(node);
      string label = nodeLabel(node);
      if (label == "(no name)" && node->getType() == SceneNode::MESH && ((Model*)node)->getMesh())
        label = ((Model*)node)->getMesh()->getName()+" #"+std::to_string(node->getID());
      if (ImGui::Selectable(label.c_str(), gfx()->getCurrNode() == node))
        gfx()->setCurrNode(node);
      ImGui::PopID();
    }
  }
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
    if (Graphic::isModelFile(file) || Graphic::isImageFile(file) || Graphic::isLevelFile(file))
      state.assetFiles.push_back(file);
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
      if (image){
        CGE::Gfx::Texture* texture = thumbnail(path);
        if (texture)
          ImGui::ImageButton("##thumb", ImGui_ImplCGE_TextureID(texture), ImVec2(cell-2*ImGui::GetStyle().FramePadding.x, cell-2*ImGui::GetStyle().FramePadding.y));
        else
          ImGui::Button("[image]", ImVec2(cell, cell));
      }
      else
        ImGui::Button(model ? "[model]" : "[level]", ImVec2(cell, cell));
      bool doubleClicked = ImGui::IsItemHovered() && ImGui::IsMouseDoubleClicked(ImGuiMouseButton_Left);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("%s\n%s", path.c_str(), model ? "Double-click: add; drag into the view or onto a node" :
          image ? "Drag onto a material's texture" : "Double-click: open");
      if ((model || image) && ImGui::BeginDragDropSource()){
        ImGui::SetDragDropPayload(model ? PAYLOAD_MODEL : PAYLOAD_IMAGE, path.data(), path.size());
        ImGui::Text("%s", file.c_str());
        if (model)
          state.draggedModel = path;
        ImGui::EndDragDropSource();
      }
      if (doubleClicked){
        if (model)
          gfx()->addModelFile(path);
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
      ImGui::TextDisabled("No models, images or levels here. The assets are the files below the working directory.");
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

//! the lights and plain nodes, which have nothing to click on, as marks; returns the one under the mouse
SceneNode* drawMarkers(ImDrawList* draw, const vector<SceneNode*>& nodes, SceneNode* hovered, float& hoveredDistance){
  ImVec2 mouse = ImGui::GetIO().MousePos;
  for (SceneNode* node : nodes){
    const Level::NodeInfo* info = level().getInfo(node);
    if (info->kind != Level::NodeKind::Model){
      Matrix world = node->getWorldTrafo();
      Vec3f at = world.getTranslation();
      float x, y;
      if (gfx()->toScreen(at, x, y)){
        bool selected = gfx()->getCurrNode() == node;
        ImU32 color = selected ? IM_COL32(255, 160, 0, 255) : IM_COL32(255, 255, 255, 220);
        if (info->kind == Level::NodeKind::Light){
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
        else{
          draw->AddQuad(ImVec2(x, y-6), ImVec2(x+6, y), ImVec2(x, y+6), ImVec2(x-6, y), color, 2);
        }
        draw->AddText(ImVec2(x+10, y-7), color, nodeLabel(node).c_str());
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
    if (ImGuizmo::Manipulate(viewMat.getData(), proj.getData(), op, mode, m, nullptr, snap && step > 0 ? snapValues : nullptr)){
      SceneNode* parent = node->getParent();
      Matrix parentWorld = parent ? parent->getWorldTrafo() : Matrix(Matrix::Identity);
      node->setTrafo(parentWorld.inverse()*Matrix(m));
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
      SceneNode* picked = level().pick(ray);
      //an old scene's models
      if (!picked){
        SceneNode* hit = gfx()->getScene().pickNode(ray);
        if (hit && !level().isLevelNode(hit))
          picked = hit;
      }
      gfx()->setCurrNode(picked);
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

// --- the menus ---

bool shortcut(ImGuiKeyChord chord){
  return !ImGui::GetIO().WantTextInput && ImGui::IsKeyChordPressed(chord);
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
      ImGui::Separator();
      if (ImGui::MenuItem("Point light"))
        gfx()->addLight(Light::Point);
      if (ImGui::MenuItem("Spot light"))
        gfx()->addLight(Light::Spot);
      if (ImGui::MenuItem("Directional light"))
        gfx()->addLight(Light::Directional);
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("View")){
      ImGui::MenuItem("Hierarchy", nullptr, &state.showHierarchy);
      ImGui::MenuItem("Inspector", nullptr, &state.showInspector);
      ImGui::MenuItem("Level", nullptr, &state.showLevel);
      ImGui::MenuItem("Assets", nullptr, &state.showAssets);
      ImGui::Separator();
      bool grid = editor->getShowGrid();
      if (ImGui::MenuItem("Grid", nullptr, &grid))
        editor->setShowGrid(grid);
      bool lights = gfx()->hasDefaultLights();
      if (ImGui::MenuItem("Default lights", nullptr, &lights))
        gfx()->setDefaultLights(lights);
      if (ImGui::IsItemHovered())
        ImGui::SetTooltip("Light from the camera while the level has no lights");
      ImGui::Separator();
      if (ImGui::MenuItem("Reset the layout"))
        state.layoutDone = false;
      ImGui::MenuItem("ImGui demo", nullptr, &state.showDemo);
      ImGui::EndMenu();
    }
    if (ImGui::BeginMenu("Old scene")){
      ImGui::TextDisabled("Scene files of the old binary format (Torchdelve's levels)");
      if (ImGui::MenuItem("Open scene..."))
        openFile(FileAction::LoadScene);
      if (ImGui::MenuItem("Save scene..."))
        openFile(FileAction::SaveScene);
      if (ImGui::MenuItem("Export TDM"))
        tdmExport();
      ImGui::Separator();
      if (ImGui::MenuItem("Add mesh..."))
        openFile(FileAction::AddMesh);
      if (ImGui::MenuItem("Add model of a mesh...", nullptr, false, !gfx()->getScene().getMeshes().empty()))
        open(Dialog::AddModel);
      if (ImGui::MenuItem("Add texture..."))
        openFile(FileAction::AddTexture);
      if (ImGui::MenuItem("Model attributes...", nullptr, false, gfx()->getCurrModel() != nullptr))
        openProperties();
      if (ImGui::MenuItem("Arrow keys..."))
        openOptions();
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
}

void dock(){
  ImGuiID dockspace = ImGui::DockSpaceOverViewport(0, nullptr, ImGuiDockNodeFlags_PassthruCentralNode);
  if (state.layoutDone)
    return;
  state.layoutDone = true;
  //the hierarchy on the left, the inspector and the level on the right, the assets below; the view in the middle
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
  ImGui::DockBuilderDockWindow(ASSETS, bottom);
  ImGui::DockBuilderFinish(dockspace);
  state.showHierarchy = state.showInspector = state.showLevel = state.showAssets = true;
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
  assetsWindow();
  messageWindow();
  if (state.showDemo)
    ImGui::ShowDemoWindow(&state.showDemo);
  switch (state.dialog){
    case Dialog::File:
      fileDialog();
      break;
    case Dialog::AddModel:
      addModelDialog();
      break;
    case Dialog::Properties:
      propertiesDialog();
      break;
    case Dialog::AssignTexture:
      assignTextureDialog();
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

void Menu::release(){
  thumbnails.clear();
}
