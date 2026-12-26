// importInto: imports into a game's folder that may hold other imports and
// files of its own. imports.json there says what each import wrote, so that
// the next one of the same source removes only what is its own, and what it
// set in the project file, so that changes made by hand stay.

#include "importer.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>

#include "../game/project.h"

namespace CGE{

namespace{

namespace fs = std::filesystem;

const char* const FORMAT = "CGE imports";
const int VERSION = 1;

fs::path utf8Path(const std::string& s){
  return fs::path(std::u8string(s.begin(), s.end()));
}

std::string utf8String(const fs::path& p){
  std::u8string s = p.generic_u8string();
  return std::string(s.begin(), s.end());
}

//! an absolute path without ".", ".." and a '/' at its end
fs::path tidyPath(const std::string& path){
  std::error_code ec;
  fs::path p = fs::absolute(utf8Path(path), ec).lexically_normal();
  if (!p.has_filename() && p.has_relative_path())
    p = p.parent_path();
  return p;
}

//! the game's folder of an import (see importInto)
fs::path gameFolder(const std::string& target, const std::string& assetFolder){
  std::string name = assetFolder.empty() ? target : assetFolder;
  std::replace(name.begin(), name.end(), '\\', '/');
  fs::path folder = tidyPath(target);
  if (utf8Path(name).is_absolute())
    return folder;
  std::vector<fs::path> parts;
  for (const fs::path& part : utf8Path(name).lexically_normal()){
    if (!part.empty() && part != ".")
      parts.push_back(part);
  }
  fs::path root = folder;
  for (size_t i = parts.size(); i-- > 0;){
    //the target isn't the asset folder: only the target is known to be the game's
    if (root.filename() != parts[i])
      return folder;
    root = root.parent_path();
  }
  return root;
}

bool readJson(const fs::path& file, JsonValue& json, std::string& error){
  std::ifstream in(file, std::ios::binary);
  std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  if (!in){
    error = "can't read "+utf8String(file);
    return false;
  }
  if (!JsonValue::parse(text, json, &error)){
    error = utf8String(file)+": "+error;
    return false;
  }
  return true;
}

//! writes into a file next to it first, so that a full disk doesn't cost the old one
bool writeJson(const fs::path& file, const JsonValue& json, std::string& error){
  fs::path temp = file;
  temp += ".tmp";
  std::ofstream out(temp, std::ios::binary);
  out << json.write(2) << "\n";
  out.close();
  std::error_code ec;
  if (out)
    fs::rename(temp, file, ec);
  if (!out || ec){
    fs::remove(temp, ec);
    error = "can't write "+utf8String(file);
    return false;
  }
  return true;
}

bool same(const JsonValue& a, const JsonValue& b){
  return a.write(0) == b.write(0);
}

JsonValue toArray(const std::set<std::string>& names){
  JsonValue list = JsonValue::array();
  for (const std::string& name : names)
    list.append(name);
  return list;
}

//! the object without a member
JsonValue without(const JsonValue& object, const std::string& key){
  JsonValue ret = JsonValue::object();
  for (const auto& member : object.getMembers()){
    if (member.first != key)
      ret.set(member.first, member.second);
  }
  return ret;
}

//! a path in imports.json that stays in the game's folder
bool isInside(const std::string& file){
  fs::path path = utf8Path(file).lexically_normal();
  return !path.empty() && !path.has_root_path() && *path.begin() != "..";
}

JsonValue optionsToJson(const ImportOptions& options){
  JsonValue json = JsonValue::object();
  json.set("assetFolder", options.assetFolder);
  json.set("maxTextureSize", options.maxTextureSize);
  json.set("lightScale", options.lightScale);
  json.set("meshDescriptionsOnly", options.meshDescriptionsOnly);
  JsonValue& selection = json.set("selection", JsonValue::array());
  for (const std::string& name : options.selection)
    selection.append(name);
  if (!options.mapping.isNull())
    json.set("mapping", options.mapping);
  return json;
}

//! puts an import's settings into an object of the project file; set gets what the import has set there
/*! A member is set if the project file hasn't it, or has it as the last
    import set it (before). One the import no longer has goes, if it is
    still as it was set. */
void mergeMembers(JsonValue& into, const JsonValue& from, const JsonValue& before, JsonValue& set, std::vector<std::string>* kept){
  for (const auto& member : before.getMembers()){
    if (!from.has(member.first) && into.has(member.first) && same(into[member.first], member.second))
      into = without(into, member.first);
  }
  set = JsonValue::object();
  for (const auto& member : from.getMembers()){
    const std::string& key = member.first;
    if (into.has(key) && !(before.has(key) && same(into[key], before[key]))){
      if (kept && !same(into[key], member.second))
        kept->push_back(key);
      continue;
    }
    into.set(key, member.second);
    set.set(key, member.second);
  }
}

//! the project file with an import's settings; the settings it set, for its record
bool mergeProject(const fs::path& file, const ProjectSettings& settings, const JsonValue& before, const std::string& gone,
                  JsonValue& set, std::vector<std::string>& notes, std::string& error){
  JsonValue project;
  std::error_code ec;
  if (fs::exists(file, ec)){
    ProjectSettings check;
    if (!readJson(file, project, error))
      return false;
    if (!check.fromJson(project, &error)){
      error = utf8String(file)+": "+error;
      return false;
    }
  }
  else{
    project = JsonValue::object();
    project.set("format", settings.toJson()["format"]);
    project.set("version", settings.toJson()["version"]);
  }
  JsonValue from = settings.toJson();
  //the file's own members and the groups are merged on their own, the main level only if there is none
  JsonValue plain = JsonValue::object();
  const char* const plainKeys[] = {"name", "physicsRate", "gravity", "environment"};
  for (const char* key : plainKeys){
    if (from.has(key))
      plain.set(key, from[key]);
  }
  JsonValue plainBefore = JsonValue::object();
  for (const char* key : plainKeys){
    if (before.has(key))
      plainBefore.set(key, before[key]);
  }
  mergeMembers(project, plain, plainBefore, set, nullptr);
  std::string level = project["mainLevel"].getString();
  if (level.empty() || level == gone)
    project.set("mainLevel", settings.mainLevel);
  for (const char* group : {"window", "input"}){
    JsonValue into = project[group].isObject() ? project[group] : JsonValue::object();
    JsonValue groupSet;
    std::vector<std::string> kept;
    mergeMembers(into, from[group], before[group], groupSet, &kept);
    project.set(group, into);
    set.set(group, groupSet);
    for (const std::string& key : kept)
      notes.push_back(std::string(ProjectSettings::FILE_NAME)+": "+group+" \""+key+"\" stays as it is there (changed by hand, or another import's)");
  }
  return writeJson(file, project, error);
}

}

const char* const IMPORTS_FILE_NAME = "imports.json";

bool importInto(Importer& importer, const std::string& source, const std::string& target, const ImportOptions& options,
                ImportReport& report, std::string& error, ImportProgress* progress){
  const fs::path root = gameFolder(target, options.assetFolder);
  const fs::path folder = tidyPath(target);
  const fs::path recordFile = root / IMPORTS_FILE_NAME;
  std::error_code ec;

  //the imports before; not overwritten if they can't be read
  JsonValue records;
  if (fs::exists(recordFile, ec)){
    if (!readJson(recordFile, records, error))
      return false;
    if (records["format"].getString() != FORMAT || records["version"].getInt() > VERSION){
      error = utf8String(recordFile)+" isn't a list of imports this version reads";
      return false;
    }
  }
  //a project named by its file (project.godot) is the one named by its folder
  fs::path sourcePath = tidyPath(source);
  if (fs::is_regular_file(sourcePath, ec) && sourcePath.extension() != ".zip")
    sourcePath = sourcePath.parent_path();
  const std::string sourceName = utf8String(sourcePath);
  const std::string targetName = utf8String(folder.lexically_relative(root));
  JsonValue last;
  std::set<std::string> othersFiles;
  for (const JsonValue& record : records["imports"].getElements()){
    if (record["importer"].getString() == importer.getName() && record["source"].getString() == sourceName &&
        record["target"].getString() == targetName){
      last = record;
      continue;
    }
    for (const JsonValue& file : record["files"].getElements())
      othersFiles.insert(file.getString());
  }

  //what is there already and no import has recorded: told if it is written over
  std::set<std::string> unknown;
  for (fs::recursive_directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)){
    if (it->is_regular_file(ec))
      unknown.insert(utf8String(it->path().lexically_relative(root)));
  }
  for (const std::string& file : othersFiles)
    unknown.erase(file);
  for (const JsonValue& file : last["files"].getElements())
    unknown.erase(file.getString());

  if (!importer.run(source, target, options, report, error, progress))
    return false;

  std::set<std::string> files;
  for (const std::string& file : report.files)
    files.insert(utf8String((utf8Path(targetName) / utf8Path(file)).lexically_normal()));
  for (const std::string& file : files){
    if (othersFiles.count(file))
      report.notes.push_back(file+": was written by another import too: this one's is there now");
  }

  size_t written = 0;
  std::string names;
  for (const std::string& file : files){
    if (unknown.count(file) && ++written <= 3)
      names += (names.empty() ? "" : ", ")+file;
  }
  if (written > 0)
    report.notes.push_back(std::to_string(written)+" files that no import had recorded were there and are written over: "+names+(written > 3 ? ", ..." : ""));

  //what the last import wrote and this one didn't
  std::string goneLevel;
  const bool complete = !report.cancelled && report.errors.empty();
  size_t left = 0;
  for (const JsonValue& entry : last["files"].getElements()){
    const std::string& file = entry.getString();
    if (files.count(file) || !isInside(file))
      continue;
    if (!complete){
      //perhaps only not written this time: still this import's
      files.insert(file);
      ++left;
      continue;
    }
    if (othersFiles.count(file))
      continue;
    fs::path path = root / utf8Path(file);
    if (!fs::is_regular_file(path, ec))
      continue;
    if (!fs::remove(path, ec)){
      report.errors.push_back(file+": is no longer part of the import, but can't be removed");
      files.insert(file);
      continue;
    }
    report.removed.push_back(utf8String(path.lexically_relative(folder)));
    //the folders it leaves empty; one that isn't empty isn't removed
    for (fs::path dir = path.parent_path(); dir != root && dir != folder && fs::remove(dir, ec);)
      dir = dir.parent_path();
  }
  if (left > 0)
    report.notes.push_back(std::to_string(left)+" files of the last import weren't written this time; they stay, since this import isn't complete");

  JsonValue record = JsonValue::object();
  record.set("importer", importer.getName());
  record.set("source", sourceName);
  record.set("target", targetName);
  record.set("options", optionsToJson(options));
  record.set("files", toArray(files));
  record.set("project", last["project"].isObject() ? last["project"] : JsonValue::object());

  //the project file; the import itself is good without it
  ProjectSettings settings;
  if (!report.cancelled && importer.readSettings(source, settings, report.notes)){
    const std::string prefix = targetName == "." ? "" : targetName+"/";
    if (!settings.mainLevel.empty()){
      settings.mainLevel = prefix+settings.mainLevel;
      if (!files.count(settings.mainLevel)){
        report.notes.push_back(std::string(ProjectSettings::FILE_NAME)+": the project's main scene wasn't imported as a level: it isn't the main level");
        settings.mainLevel.clear();
      }
    }
    for (const std::string& file : report.removed)
      goneLevel = last["project"]["mainLevel"].getString() == prefix+file ? prefix+file : goneLevel;
    JsonValue set;
    std::string reason;
    const fs::path projectFile = root / ProjectSettings::FILE_NAME;
    if (mergeProject(projectFile, settings, last["project"], goneLevel, set, report.notes, reason)){
      set.set("mainLevel", settings.mainLevel);
      record.set("project", set);
      report.projectFile = utf8String(projectFile);
    }
    else
      report.errors.push_back(std::string(ProjectSettings::FILE_NAME)+": the project's settings weren't taken over: "+reason);
  }

  //the imports in their order, this one in its old place or at the end
  JsonValue list = JsonValue::array();
  bool placed = false;
  for (const JsonValue& entry : records["imports"].getElements()){
    if (!placed && !last.isNull() && same(entry, last)){
      list.append(record);
      placed = true;
    }
    else
      list.append(entry);
  }
  if (!placed)
    list.append(record);
  JsonValue out = JsonValue::object();
  out.set("format", FORMAT);
  out.set("version", VERSION);
  out.set("imports", list);
  return writeJson(recordFile, out, error);
}

}
