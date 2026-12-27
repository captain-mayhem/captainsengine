#include "project.h"

#include <algorithm>
#include <cmath>
#include <fstream>

#include "../platform/assets.h"

namespace CGE{

namespace{

const char* const FORMAT = "CGE project";

//! the string if it is one of the choices, else def
std::string choice(const JsonValue& value, const std::vector<const char*>& choices, const std::string& def){
  for (const char* c : choices){
    if (value.getString() == c)
      return c;
  }
  return def;
}

void readNames(const JsonValue& list, std::vector<std::string>& names){
  names.clear();
  for (const JsonValue& entry : list.getElements()){
    if (!entry.getString().empty())
      names.push_back(entry.getString());
  }
}

void writeNames(JsonValue& json, const char* key, const std::vector<std::string>& names){
  if (names.empty())
    return;
  JsonValue& list = json.set(key, JsonValue::array());
  for (const std::string& name : names)
    list.append(name);
}

bool failed(std::string* error, const std::string& reason){
  if (error)
    *error = reason;
  return false;
}

}

const char* const ProjectSettings::FILE_NAME = "project.json";

const InputAction* ProjectSettings::findAction(const std::string& name) const{
  for (const InputAction& action : actions){
    if (action.name == name)
      return &action;
  }
  return nullptr;
}

bool ProjectSettings::load(const std::string& path, std::string* error){
  std::string text;
  if (!Assets::loadText(path, text))
    return failed(error, "cannot read "+path);
  JsonValue json;
  std::string reason;
  if (!JsonValue::parse(text, json, &reason) || !fromJson(json, &reason))
    return failed(error, path+": "+reason);
  return true;
}

bool ProjectSettings::save(const std::string& path, std::string* error) const{
  std::ofstream out(path.c_str(), std::ios::binary);
  out << toJson().write(2) << "\n";
  out.close();
  if (!out)
    return failed(error, "cannot write "+path);
  return true;
}

//as Godot 4's Window::_update_viewport_size, also in its rounding
ProjectSettings::Picture ProjectSettings::Window::fit(int windowWidth, int windowHeight) const{
  Picture p;
  p.width = p.renderWidth = p.viewWidth = windowWidth;
  p.height = p.renderHeight = p.viewHeight = windowHeight;
  if (stretch == "disabled" || windowWidth <= 0 || windowHeight <= 0)
    return p;
  const bool based = baseWidth > 0 && baseHeight > 0;
  const double w = based ? baseWidth : width;
  const double h = based ? baseHeight : height;
  const double shape = w/h;
  const double windowShape = (double)windowWidth/windowHeight;
  const bool same = std::fabs(shape-windowShape) < 1e-5*shape;
  double viewWide = w;
  double viewHigh = h;
  if (!same && aspect != "ignore"){
    if (windowShape > shape){
      if (aspect == "keep_height" || aspect == "expand")
        viewWide = h*windowShape;
      else
        p.width = (std::max)(1, (int)(windowHeight*shape));
    }
    else{
      if (aspect == "keep_width" || aspect == "expand")
        viewHigh = w/windowShape;
      else
        p.height = (std::max)(1, (int)(windowWidth/shape));
    }
  }
  //what is whole but for the rounding stays so
  p.viewWidth = (std::max)(1, (int)(viewWide+1e-6));
  p.viewHeight = (std::max)(1, (int)(viewHigh+1e-6));
  p.x = (int)std::lround((windowWidth-p.width)/2.0);
  p.y = (int)std::lround((windowHeight-p.height)/2.0);
  const bool scaled = stretch == "viewport";
  p.renderWidth = scaled ? p.viewWidth : p.width;
  p.renderHeight = scaled ? p.viewHeight : p.height;
  return p;
}

JsonValue ProjectSettings::toJson() const{
  //the members read stay in their places, those not known as they were
  JsonValue json = read_.isObject() ? read_ : JsonValue::object();
  json.set("format", FORMAT);
  json.set("version", FILE_VERSION);
  json.set("name", name);
  json.set("mainLevel", mainLevel);
  JsonValue win = json["window"].isObject() ? json["window"] : JsonValue::object();
  win.set("width", window.width);
  win.set("height", window.height);
  if (window.baseWidth > 0 && window.baseHeight > 0){
    win.set("baseWidth", window.baseWidth);
    win.set("baseHeight", window.baseHeight);
  }
  else if (win.has("baseWidth") || win.has("baseHeight")){
    win.set("baseWidth", 0);
    win.set("baseHeight", 0);
  }
  win.set("fullscreen", window.fullscreen);
  win.set("stretch", window.stretch);
  win.set("aspect", window.aspect);
  json.set("window", win);
  json.set("physicsRate", physicsRate);
  //to a few digits, not a float's in binary
  json.set("gravity", std::round(gravity*1e5)/1e5);
  if (environment.enabled)
    json.set("environment", environment.toJson());
  else if (json.has("environment"))
    json.set("environment", JsonValue());
  JsonValue input = JsonValue::object();
  for (const InputAction& action : actions){
    JsonValue& entry = input.set(action.name, JsonValue::object());
    writeNames(entry, "keys", action.keys);
    writeNames(entry, "physicalKeys", action.physicalKeys);
    writeNames(entry, "mouse", action.mouse);
    writeNames(entry, "gamepad", action.gamepad);
    entry.set("deadzone", action.deadzone);
  }
  json.set("input", input);
  //only if there is something to say
  const Export def;
  if (json.has("export") || !exports.icon.empty() || !exports.exclude.empty() || !exports.applicationId.empty() ||
      exports.version != def.version || exports.versionCode != def.versionCode){
    JsonValue ex = json["export"].isObject() ? json["export"] : JsonValue::object();
    ex.set("icon", exports.icon);
    ex.set("applicationId", exports.applicationId);
    ex.set("version", exports.version);
    ex.set("versionCode", exports.versionCode);
    JsonValue exclude = JsonValue::array();
    for (const std::string& pattern : exports.exclude)
      exclude.append(pattern);
    ex.set("exclude", exclude);
    json.set("export", ex);
  }
  return json;
}

bool ProjectSettings::fromJson(const JsonValue& json, std::string* error){
  if (json["format"].getString() != FORMAT)
    return failed(error, "not a project file (its format isn't \""+std::string(FORMAT)+"\")");
  if (json["version"].getInt() > FILE_VERSION)
    return failed(error, "written by a newer version of the engine");
  const ProjectSettings def;
  read_ = json;
  name = json["name"].getString();
  mainLevel = json["mainLevel"].getString();
  const JsonValue& win = json["window"];
  window.width = (std::max)(1, win["width"].getInt(def.window.width));
  window.height = (std::max)(1, win["height"].getInt(def.window.height));
  window.baseWidth = (std::max)(0, win["baseWidth"].getInt(0));
  window.baseHeight = (std::max)(0, win["baseHeight"].getInt(0));
  window.fullscreen = win["fullscreen"].getBool(def.window.fullscreen);
  window.stretch = choice(win["stretch"], {"disabled", "canvas_items", "viewport"}, def.window.stretch);
  window.aspect = choice(win["aspect"], {"ignore", "keep", "keep_width", "keep_height", "expand"}, def.window.aspect);
  physicsRate = json["physicsRate"].getInt(def.physicsRate);
  if (physicsRate <= 0)
    physicsRate = def.physicsRate;
  gravity = json["gravity"].getFloat(def.gravity);
  environment = Environment::fromJson(json["environment"]);
  const JsonValue& ex = json["export"];
  exports.icon = ex["icon"].getString();
  exports.applicationId = ex["applicationId"].getString();
  exports.version = ex["version"].getString().empty() ? def.exports.version : ex["version"].getString();
  exports.versionCode = (std::max)(1, ex["versionCode"].getInt(def.exports.versionCode));
  readNames(ex["exclude"], exports.exclude);
  actions.clear();
  for (const auto& member : json["input"].getMembers()){
    InputAction action;
    action.name = member.first;
    readNames(member.second["keys"], action.keys);
    readNames(member.second["physicalKeys"], action.physicalKeys);
    readNames(member.second["mouse"], action.mouse);
    readNames(member.second["gamepad"], action.gamepad);
    action.deadzone = member.second["deadzone"].getNumber(action.deadzone);
    actions.push_back(action);
  }
  return true;
}

}
