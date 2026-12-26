#include "scripteditor.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <vector>

#include <imgui.h>
#include <TextEditor.h>
#include <TextEditorLanguages.h>

#include "platform/assets.h"
#include "platform/services.h"

#include "graphics.h"

namespace fs = std::filesystem;

namespace{

const char* WINDOW = "Scripts";
//! how often the files are looked at for another program's changes, in seconds
const double CHECK_INTERVAL = 1;

//! a script that is open
struct Document{
  std::string file;
  TextEditor editor;
  //! the undo index of what is in the file: anything else is a change
  size_t savedIndex = 0;
  //! the change of the text can't be told by the index (a save, then undo and other typing): the text of the file
  std::string savedText;
  //! the file ends its lines as Windows does
  bool crlf = false;
  bool exists = false;
  fs::file_time_type time;
  double nextCheck = 0;
  //! another program changed the file while it has changes here
  bool conflict = false;
  //! how many of the errors are marked
  size_t marked = 0;
  //! shown in the window
  bool inWindow = false;
  //! asks for the keyboard for some frames: the click that opened it and its new tab take the focus, too
  int focusFrames = 0;
};

struct ScriptError{
  std::string file;
  int line;
  std::string text;
};

std::map<std::string, std::unique_ptr<Document>> documents;
std::vector<ScriptError> errors;
//! counts the runs, so that the documents know their marks are old
bool errorsChanged = false;
//! the window's tab to bring to the front
std::string shownNext;
//! the frame a script had the keyboard in
int focusFrame = -10;

void message(const std::string& text){
  Graphic::instance()->setMessage(text);
}

fs::path pathOf(const std::string& file){
  //an absolute file stays as it is
  return fs::path(CGE::Assets::getRoot())/file;
}

//! the file's text with \n line ends; false if it can't be read
bool readFile(const std::string& file, std::string& text, bool& crlf){
  std::ifstream in(pathOf(file), std::ios::binary);
  if (!in)
    return false;
  text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  crlf = text.find("\r\n") != std::string::npos;
  text.erase(std::remove(text.begin(), text.end(), '\r'), text.end());
  return true;
}

bool isChanged(const Document& doc){
  return doc.exists && doc.editor.GetUndoIndex() != doc.savedIndex && doc.editor.GetText() != doc.savedText;
}

void load(Document& doc){
  std::error_code ec;
  std::string text;
  doc.exists = readFile(doc.file, text, doc.crlf);
  doc.conflict = false;
  if (!doc.exists)
    return;
  doc.time = fs::last_write_time(pathOf(doc.file), ec);
  TextEditor::DocPos cursor = doc.editor.GetMainCursorPosition();
  doc.editor.SetText(text);
  doc.editor.SetCursor(cursor);
  doc.savedText = doc.editor.GetText();
  doc.savedIndex = doc.editor.GetUndoIndex();
  doc.marked = 0;
}

bool save(Document& doc){
  std::string text = doc.editor.GetText();
  std::string out;
  for (char c : text){
    if (c == '\n' && doc.crlf)
      out += '\r';
    out += c;
  }
  std::error_code ec;
  fs::path path = pathOf(doc.file);
  if (path.has_parent_path())
    fs::create_directories(path.parent_path(), ec);
  std::ofstream file(path, std::ios::binary);
  file.write(out.data(), (std::streamsize)out.size());
  file.close();
  if (!file){
    message("Cannot write "+path.string());
    return false;
  }
  doc.exists = true;
  doc.conflict = false;
  doc.time = fs::last_write_time(path, ec);
  doc.savedText = text;
  doc.savedIndex = doc.editor.GetUndoIndex();
  return true;
}

//! the file as the errors and the levels name it
std::string normalized(const std::string& file){
  std::string path = file;
  std::replace(path.begin(), path.end(), '\\', '/');
  while (path.compare(0, 2, "./") == 0)
    path.erase(0, 2);
  return path;
}

Document& documentOf(const std::string& name){
  std::string file = normalized(name);
  std::unique_ptr<Document>& doc = documents[file];
  if (!doc){
    static bool registered = false;
    if (!registered)
      TextEditorLanguages::registerLanguages();
    registered = true;
    doc.reset(new Document());
    doc->file = file;
    doc->editor.SetLanguage(TextEditorLua::getDefinition());
    doc->editor.SetTabSize(2);
    doc->editor.SetInsertSpacesOnTabs(true);
    doc->editor.SetShowWhitespacesEnabled(false);
    load(*doc);
  }
  return *doc;
}

//! looks at the file now and then: another program may have changed it, or made it
void check(Document& doc){
  if (ImGui::GetTime() < doc.nextCheck)
    return;
  doc.nextCheck = ImGui::GetTime()+CHECK_INTERVAL;
  std::error_code ec;
  fs::file_time_type time = fs::last_write_time(pathOf(doc.file), ec);
  if (ec){
    //deleted: what is here can be saved again
    if (doc.exists && !isChanged(doc))
      doc.exists = false;
    return;
  }
  if (doc.exists && time == doc.time)
    return;
  if (!isChanged(doc))
    load(doc);
  else{
    doc.time = time;
    doc.conflict = true;
  }
}

//! an error's file is this one; Lua shortens a long name to its end
bool isOf(const std::string& errorFile, const std::string& file){
  if (errorFile.compare(0, 3, "...") != 0)
    return errorFile == file;
  std::string end = errorFile.substr(3);
  return file.size() >= end.size() && file.compare(file.size()-end.size(), end.size(), end) == 0;
}

void markErrors(Document& doc){
  if (errorsChanged){
    for (auto& entry : documents){
      entry.second->editor.ClearMarkers();
      entry.second->marked = 0;
    }
    errorsChanged = false;
  }
  if (doc.marked == errors.size())
    return;
  doc.editor.ClearMarkers();
  doc.marked = errors.size();
  for (const ScriptError& error : errors){
    if (isOf(error.file, doc.file))
      doc.editor.AddMarker((size_t)(error.line-1), IM_COL32(200, 40, 30, 255), IM_COL32(200, 40, 30, 70), error.text, error.text);
  }
}

//! the font of the text: all characters are of the same width
ImFont* textFont(){
  static ImFont* font = nullptr;
  if (font)
    return font;
  ImFontAtlas* fonts = ImGui::GetIO().Fonts;
  const char* file = "fonts/LiberationMono-Regular.ttf";
  std::vector<uint8> data;
  if (CGE::Assets::exists(file) && CGE::Assets::load(file, data) && !data.empty()){
    void* copy = IM_ALLOC(data.size());
    memcpy(copy, data.data(), data.size());
    font = fonts->AddFontFromMemoryTTF(copy, (int)data.size());
  }
  if (!font)
    font = fonts->AddFontDefaultVector();
  return font;
}

//! the script's text with its buttons
void documentEditor(Document& doc, const ImVec2& size){
  check(doc);
  markErrors(doc);
  bool changed = isChanged(doc);
  ImGui::BeginDisabled(!changed);
  bool wantsSave = ImGui::Button("Save");
  ImGui::EndDisabled();
  if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled))
    ImGui::SetTooltip("Ctrl+S in the text; running the game saves the scripts, too");
  ImGui::SameLine();
  if (ImGui::Button("Open outside")){
    std::error_code ec;
    fs::path path = fs::absolute(pathOf(doc.file), ec);
    if ((changed && !save(doc)) || !CGE::Platform::openFile(path.string()))
      message("Cannot open "+path.string()+" in the system's editor");
  }
  if (ImGui::IsItemHovered())
    ImGui::SetTooltip("In the system's editor for such files; what it saves is shown here");
  if (!doc.inWindow){
    ImGui::SameLine();
    if (ImGui::Button("In a window"))
      ScriptEditor::open(doc.file);
  }
  ImGui::SameLine();
  TextEditor::DocPos cursor = doc.editor.GetMainCursorPosition();
  ImGui::TextDisabled("%d:%d%s", (int)cursor.line+1, (int)cursor.index+1, changed ? "  changed" : "");
  if (doc.conflict){
    ImGui::TextColored(ImVec4(1, 0.7f, 0.3f, 1), "Another program changed the file");
    if (ImGui::SmallButton("Take its text"))
      load(doc);
    ImGui::SameLine();
    if (ImGui::SmallButton("Keep this one"))
      wantsSave = true;
  }
  if (doc.focusFrames > 0){
    --doc.focusFrames;
    doc.editor.SetFocus();
  }
  if (ImGui::BeginChild("##text", size)){
    ImGui::PushFont(textFont(), 0);
    doc.editor.Render("##editor");
    ImGui::PopFont();
    if (ImGui::IsWindowFocused(ImGuiFocusedFlags_ChildWindows)){
      focusFrame = ImGui::GetFrameCount();
      wantsSave = wantsSave || ImGui::IsKeyChordPressed(ImGuiMod_Ctrl | ImGuiKey_S);
    }
  }
  ImGui::EndChild();
  if (wantsSave)
    save(doc);
}

//! a new script: what the engine calls
std::string newScript(const std::string& owner){
  return "-- "+owner+"\n"
    "\n"
    "-- values the level can set (the node's properties): self.speed\n"
    "export = {\n"
    "}\n"
    "\n"
    "function ready(self)\n"
    "end\n"
    "\n"
    "function process(self, dt)\n"
    "end\n";
}

//! a file for a node's script that isn't there yet: scripts/<its name>.lua
std::string newFileName(const std::string& owner){
  std::string name;
  for (char c : owner){
    if (isalnum((unsigned char)c))
      name += (char)tolower((unsigned char)c);
    else if (!name.empty() && name.back() != '_')
      name += '_';
  }
  while (!name.empty() && name.back() == '_')
    name.pop_back();
  if (name.empty())
    name = "script";
  std::error_code ec;
  std::string file = "scripts/"+name+".lua";
  for (int i = 2; fs::exists(pathOf(file), ec); ++i)
    file = "scripts/"+name+std::to_string(i)+".lua";
  return file;
}

//! makes the file and opens it
bool makeFile(const std::string& file, const std::string& owner){
  Document& doc = documentOf(file);
  doc.editor.SetText(newScript(owner));
  return save(doc);
}

}

bool ScriptEditor::isScriptFile(const std::string& file){
  return file.size() > 4 && (file.compare(file.size()-4, 4, ".lua") == 0 || file.compare(file.size()-4, 4, ".LUA") == 0);
}

bool ScriptEditor::section(const char* id, std::string& file, const std::string& owner){
  bool changed = false;
  ImGui::PushID(id);
  //the name counts when it is typed to its end: each letter would be another file
  static std::string edited;
  static std::string editedId;
  char buffer[512];
  const std::string key = std::string(id)+"\n"+owner;
  snprintf(buffer, sizeof(buffer), "%s", editedId == key ? edited.c_str() : file.c_str());
  ImGui::SetNextItemWidth(file.empty() ? -5*ImGui::GetFontSize() : -FLT_MIN);
  ImGui::InputTextWithHint("##file", "a Lua file, or drop one here", buffer, sizeof(buffer));
  if (ImGui::IsItemActive()){
    edited = buffer;
    editedId = key;
  }
  else if (editedId == key){
    editedId.clear();
    if (ImGui::IsItemDeactivatedAfterEdit() && normalized(buffer) != file){
      file = normalized(buffer);
      changed = true;
    }
  }
  if (ImGui::BeginDragDropTarget()){
    if (const ImGuiPayload* payload = ImGui::AcceptDragDropPayload("CGE_ASSET_SCRIPT")){
      file.assign((const char*)payload->Data, payload->DataSize);
      changed = true;
    }
    ImGui::EndDragDropTarget();
  }
  if (file.empty()){
    ImGui::SameLine();
    if (ImGui::Button("New")){
      std::string name = newFileName(owner);
      if (makeFile(name, owner)){
        file = name;
        changed = true;
      }
    }
    if (ImGui::IsItemHovered())
      ImGui::SetTooltip("Makes %s", newFileName(owner).c_str());
  }
  else if (!isScriptFile(file))
    ImGui::TextWrapped("A script is a .lua file among the assets");
  else{
    Document& doc = documentOf(file);
    check(doc);
    if (!doc.exists){
      ImGui::TextWrapped("The file isn't there");
      ImGui::SameLine();
      if (ImGui::SmallButton("Make it"))
        makeFile(file, owner);
    }
    else if (doc.inWindow){
      if (ImGui::Button("Show"))
        open(file);
      ImGui::SameLine();
      ImGui::TextDisabled("Open in the Scripts window");
    }
    else
      documentEditor(doc, ImVec2(0, 20*ImGui::GetTextLineHeight()));
  }
  ImGui::PopID();
  return changed;
}

void ScriptEditor::open(const std::string& file, int line){
  Document& doc = documentOf(file);
  if (!doc.exists){
    message("There is no script "+doc.file);
    return;
  }
  doc.inWindow = true;
  shownNext = doc.file;
  if (line > 0){
    doc.editor.SetCursor(TextEditor::DocPos((size_t)(line-1), 0));
    doc.editor.ScrollToLine((size_t)(line-1));
  }
  doc.focusFrames = 3;
}

void ScriptEditor::window(){
  bool any = false;
  for (const auto& entry : documents)
    any = any || entry.second->inWindow;
  if (!any)
    return;
  const ImGuiViewport* viewport = ImGui::GetMainViewport();
  ImGui::SetNextWindowSize(ImVec2(viewport->WorkSize.x*0.45f, viewport->WorkSize.y*0.6f), ImGuiCond_FirstUseEver);
  ImGui::SetNextWindowPos(viewport->GetCenter(), ImGuiCond_FirstUseEver, ImVec2(0.5f, 0.5f));
  if (!shownNext.empty())
    ImGui::SetNextWindowFocus();
  bool show = true;
  if (ImGui::Begin(WINDOW, &show)){
    if (ImGui::BeginTabBar("##scripts", ImGuiTabBarFlags_Reorderable | ImGuiTabBarFlags_FittingPolicyScroll)){
      for (auto& entry : documents){
        Document& doc = *entry.second;
        if (!doc.inWindow)
          continue;
        ImGuiTabItemFlags flags = isChanged(doc) ? ImGuiTabItemFlags_UnsavedDocument : ImGuiTabItemFlags_None;
        if (shownNext == doc.file)
          flags |= ImGuiTabItemFlags_SetSelected;
        std::string title = fs::path(doc.file).filename().string()+"###"+doc.file;
        bool visible = ImGui::BeginTabItem(title.c_str(), &doc.inWindow, flags);
        if (ImGui::IsItemHovered())
          ImGui::SetTooltip("%s", doc.file.c_str());
        if (visible){
          documentEditor(doc, ImVec2(0, 0));
          ImGui::EndTabItem();
        }
      }
      ImGui::EndTabBar();
    }
    shownNext.clear();
  }
  ImGui::End();
  //closed: the scripts stay open, for their nodes' sections
  if (!show){
    for (auto& entry : documents)
      entry.second->inWindow = false;
  }
}

bool ScriptEditor::isFocused(){
  //the shortcuts are asked before this frame's windows
  return focusFrame >= ImGui::GetFrameCount()-1;
}

bool ScriptEditor::hasChanges(){
  for (const auto& entry : documents){
    if (isChanged(*entry.second))
      return true;
  }
  return false;
}

bool ScriptEditor::saveAll(){
  bool good = true;
  for (auto& entry : documents){
    Document& doc = *entry.second;
    if (!isChanged(doc))
      continue;
    //which text is the right one is the user's to say
    doc.nextCheck = 0;
    check(doc);
    if (doc.conflict){
      message(doc.file+" was changed here and by another program: choose one in its editor");
      open(doc.file);
      good = false;
    }
    else
      good = save(doc) && good;
  }
  return good;
}

void ScriptEditor::clearErrors(){
  errors.clear();
  errorsChanged = true;
}

bool ScriptEditor::findLine(const std::string& text, std::string& file, int& line){
  const std::string mark = ".lua:";
  size_t end = text.find(mark);
  if (end == std::string::npos)
    return false;
  line = atoi(text.c_str()+end+mark.size());
  if (line <= 0)
    return false;
  size_t start = 0;
  for (const char* level : {"ERROR: ", "WARNING: "}){
    std::string prefix = level;
    if (text.compare(0, prefix.size(), prefix) == 0)
      start = prefix.size();
  }
  file = text.substr(start, end+4-start);
  if (file.compare(0, 3, "...") != 0)
    return true;
  //the whole name of a shortened one, if it was open
  for (const auto& entry : documents){
    if (isOf(file, entry.first)){
      file = entry.first;
      break;
    }
  }
  return true;
}

void ScriptEditor::addError(const std::string& text){
  ScriptError error;
  if (!findLine(text, error.file, error.line))
    return;
  error.text = text.compare(0, 7, "ERROR: ") == 0 ? text.substr(7) : text;
  errors.push_back(error);
}

void ScriptEditor::release(){
  documents.clear();
  errors.clear();
}
