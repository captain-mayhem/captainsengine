// exportGame: a project's folder as a game for Windows, Linux, the web and
// Android. The game is the runner (CGERunner) with the project in game.zip.

#include "exporter.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <memory>
#include <set>
#include <thread>

#include "../game/project.h"
#include "../image/image.h"
#include "../io/ZipWriter.h"
#include "../io/json.h"
#include "../system/process.h"
#include "icon.h"

#ifdef UNIX
#include <unistd.h>
#endif

namespace CGE{

namespace{

namespace fs = std::filesystem;

const char* const RUNNER_FILE = "runner.json";
const char* const RUNNER_FORMAT = "CGE runner";
const char* const ARCHIVE = "game.zip";

//! a path the caller gave, in the engine's narrow encoding
fs::path tidyPath(const std::string& path){
  std::error_code ec;
  fs::path p = fs::absolute(fs::path(path), ec).lexically_normal();
  if (!p.has_filename() && p.has_relative_path())
    p = p.parent_path();
  return p;
}

fs::path utf8Path(const std::string& s){
  return fs::path(std::u8string(s.begin(), s.end()));
}

std::string utf8String(const fs::path& p){
  std::u8string s = p.generic_u8string();
  return std::string(s.begin(), s.end());
}

bool readFile(const fs::path& file, std::string& data){
  std::ifstream in(file, std::ios::binary);
  if (!in)
    return false;
  data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  return !in.bad();
}

bool writeFile(const fs::path& file, const void* data, size_t size, std::string& error){
  std::error_code ec;
  fs::create_directories(file.parent_path(), ec);
  std::ofstream out(file, std::ios::binary);
  out.write((const char*)data, (std::streamsize)size);
  out.close();
  if (!out){
    error = "can't write "+utf8String(file);
    return false;
  }
  return true;
}

bool writeFile(const fs::path& file, const std::string& text, std::string& error){
  return writeFile(file, text.data(), text.size(), error);
}

bool copyFile(const fs::path& from, const fs::path& to, std::string& error){
  std::error_code ec;
  fs::create_directories(to.parent_path(), ec);
  if (!fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec) || ec){
    error = "can't copy "+utf8String(from)+" to "+utf8String(to)+(ec ? ": "+ec.message() : "");
    return false;
  }
  return true;
}

//! copies a folder's files, if it is there
bool copyFolder(const fs::path& from, const fs::path& to, std::string& error){
  std::error_code ec;
  for (fs::recursive_directory_iterator it(from, ec), end; !ec && it != end; it.increment(ec)){
    if (it->is_regular_file() && !copyFile(it->path(), to/it->path().lexically_relative(from), error))
      return false;
  }
  return true;
}

bool isCancelled(ImportProgress* progress, ExportReport& report){
  if (progress && progress->cancelled())
    report.cancelled = true;
  return report.cancelled;
}

//! '*' stands for any characters, also '/', '?' for one
bool matches(const char* pattern, const char* text){
  for (; *pattern; ++pattern, ++text){
    if (*pattern == '*'){
      while (*pattern == '*')
        ++pattern;
      if (!*pattern)
        return true;
      for (; *text; ++text){
        if (matches(pattern, text))
          return true;
      }
      return false;
    }
    if (!*text || (*pattern != '?' && *pattern != *text))
      return false;
  }
  return !*text;
}

bool isExcluded(const std::vector<std::string>& patterns, const std::string& path){
  for (std::string pattern : patterns){
    std::replace(pattern.begin(), pattern.end(), '\\', '/');
    while (!pattern.empty() && pattern.back() == '/')
      pattern.pop_back();
    if (matches(pattern.c_str(), path.c_str()))
      return true;
  }
  return false;
}

std::string lowerExtension(const fs::path& path){
  std::string ext = utf8String(path.extension());
  for (char& c : ext)
    c = c >= 'A' && c <= 'Z' ? (char)(c-'A'+'a') : c;
  return ext;
}

//! a file of a project
struct Asset{
  //! its entry in the archive
  std::string name;
  fs::path path;
};

//! the files that go into the game, sorted; false if the folder can't be read
bool collectAssets(const fs::path& project, const fs::path& target, const std::vector<std::string>& exclude,
                   std::vector<Asset>& assets, ExportReport& report, std::string& error){
  std::error_code ec;
  size_t objs = 0, odd = 0;
  std::string obj, oddName;
  fs::recursive_directory_iterator it(project, ec), end;
  for (; !ec && it != end; it.increment(ec)){
    const std::string name = utf8String(it->path().lexically_relative(project));
    const std::string file = utf8String(it->path().filename());
    std::error_code ignored;
    if (it->is_directory(ignored)){
      const bool exported = fs::exists(it->path()/ARCHIVE, ignored);
      if (file[0] == '.' || isExcluded(exclude, name) || it->path() == target || exported)
        it.disable_recursion_pending();
      if (exported && it->path() != target)
        report.notes.push_back(name+": left out, since it has an exported game ("+ARCHIVE+")");
      continue;
    }
    if (!it->is_regular_file(ignored) || file[0] == '.' || isExcluded(exclude, name))
      continue;
    const std::string ext = lowerExtension(it->path());
    if (name == IMPORTS_FILE_NAME || name == ARCHIVE || ext == ".log" || ext == ".apk" || file == "Thumbs.db" || file == "desktop.ini")
      continue;
    if (name == "engine.ini"){
      report.notes.push_back("engine.ini: left out: the game has the runner's, as when the editor runs it");
      continue;
    }
    if (ext == ".obj" || ext == ".off"){
      ++objs;
      obj = name;
    }
    if (std::any_of(name.begin(), name.end(), [](char c) {return (unsigned char)c >= 128;})){
      ++odd;
      oddName = name;
    }
    assets.push_back({name, it->path()});
  }
  if (ec){
    error = "can't read the project's folder "+utf8String(project)+": "+ec.message();
    return false;
  }
  std::sort(assets.begin(), assets.end(), [](const Asset& a, const Asset& b) {return a.name < b.name;});
  if (objs > 0)
    report.notes.push_back(obj+(objs > 1 ? " and "+std::to_string(objs-1)+" more" : "")+": OBJ and OFF models aren't found in the game's archive; use glTF");
  if (odd > 0)
    report.notes.push_back(oddName+(odd > 1 ? " and "+std::to_string(odd-1)+" more" : "")+": the game may not find files with other characters than ASCII's in their names");
  return true;
}

//! an entry's name with "dir/.." and "." resolved, as the engine looks it up
std::string entryName(const std::string& path){
  return utf8String(utf8Path(path).lexically_normal());
}

bool isAbsolute(const std::string& path){
  return !path.empty() && (path[0] == '/' || path[0] == '\\' || (path.size() > 1 && path[1] == ':'));
}

//! the files a level names: the strings that end as a file of the engine's does, but for the names of nodes
void collectFileNames(const JsonValue& json, std::set<std::string>& files){
  static const std::set<std::string> extensions = {".gltf", ".glb", ".fbx", ".obj", ".off", ".png", ".jpg", ".jpeg", ".bmp", ".gif",
    ".tif", ".tiff", ".lua", ".json", ".bin", ".wav", ".ogg", ".mp3", ".flac"};
  if (json.isObject()){
    for (const auto& member : json.getMembers()){
      if (member.first != "name")
        collectFileNames(member.second, files);
    }
    return;
  }
  for (const JsonValue& entry : json.getElements())
    collectFileNames(entry, files);
  const std::string& text = json.getString();
  if (!text.empty() && extensions.count(lowerExtension(utf8Path(text))))
    files.insert(text);
}

//! "%20" and the like in a glTF file's names
std::string decodeUri(const std::string& uri){
  std::string ret;
  for (size_t i = 0; i < uri.size(); ++i){
    if (uri[i] == '%' && i+2 < uri.size() && isxdigit((unsigned char)uri[i+1]) && isxdigit((unsigned char)uri[i+2])){
      ret += (char)strtol(uri.substr(i+1, 2).c_str(), nullptr, 16);
      i += 2;
    }
    else
      ret += uri[i];
  }
  return ret;
}

//! notes the files that a level or a model names and the game doesn't have, though the project may run with them on this machine
void checkFileNames(const Asset& asset, const std::string& data, const std::set<std::string>& names, ExportReport& report){
  const std::string ext = lowerExtension(asset.path);
  JsonValue json;
  if ((ext != ".json" && ext != ".gltf") || !JsonValue::parse(data, json))
    return;
  std::set<std::string> files;
  std::string folder;
  if (ext == ".gltf"){
    folder = asset.name.substr(0, asset.name.rfind('/')+1);
    if (asset.name.find('/') == std::string::npos)
      folder.clear();
    for (const char* list : {"buffers", "images"}){
      for (const JsonValue& entry : json[list].getElements()){
        const std::string& uri = entry["uri"].getString();
        if (!uri.empty() && uri.compare(0, 5, "data:") != 0)
          files.insert(decodeUri(uri));
      }
    }
  }
  else if (json["format"].getString() == "CGE level")
    collectFileNames(json, files);
  for (const std::string& file : files){
    if (isAbsolute(file))
      report.notes.push_back(asset.name+": names "+file+" by its place on this machine: other machines don't find it");
    else if (!names.count(entryName(folder+file)))
      report.notes.push_back(asset.name+": names "+file+", which isn't among the game's files (capital letters count)");
  }
}

//! the project's files as a zip
bool packAssets(const std::vector<Asset>& assets, ZipWriter& zip, ExportReport& report, std::string& error, ImportProgress* progress){
  //the engine reads archives with 32-bit places (long on Windows)
  const uint64_t most = 0x7fffffff;
  if (progress)
    progress->begin("Packing the files", assets.size());
  std::set<std::string> names;
  for (const Asset& asset : assets)
    names.insert(asset.name);
  std::string data;
  for (const Asset& asset : assets){
    if (isCancelled(progress, report))
      return true;
    std::error_code ec;
    if (fs::file_size(asset.path, ec) > most && !ec){
      error = asset.name+" is larger than 2 GB";
      return false;
    }
    if (!readFile(asset.path, data)){
      error = "can't read "+utf8String(asset.path);
      return false;
    }
    checkFileNames(asset, data, names, report);
    if (!zip.addEntry(asset.name, data.data(), data.size())){
      error = "can't pack "+asset.name;
      return false;
    }
    if (zip.getData().size() > most){
      error = "the game's files are more than 2 GB, too many for one archive";
      return false;
    }
    if (progress)
      progress->advance();
  }
  if (!zip.close() || zip.getData().size() > most){
    error = "can't pack the project's files";
    return false;
  }
  report.files = assets.size();
  report.archiveSize = zip.getData().size();
  return true;
}

//! the game's name as a file's
std::string fileName(const std::string& name){
  std::string ret;
  for (char c : name)
    ret += (unsigned char)c < 32 || std::string("<>:\"/\\|?*").find(c) != std::string::npos ? '_' : c;
  while (!ret.empty() && (ret.back() == '.' || ret.back() == ' '))
    ret.pop_back();
  while (!ret.empty() && (ret.front() == '.' || ret.front() == ' '))
    ret.erase(0, 1);
  if (ret.empty())
    return "game";
  //folders of the game on Linux
  return ret == "lib" || ret == "fonts" ? ret+"_game" : ret;
}

//! a string in Lua
std::string quoted(const std::string& text){
  std::string ret = "\"";
  for (char c : text){
    if (c == '"' || c == '\\')
      ret += '\\';
    ret += (unsigned char)c < 32 ? ' ' : c;
  }
  return ret+"\"";
}

//! the runner's engine.ini with a setting changed, or added at its end
void setSetting(std::string& ini, const std::string& key, const std::string& value){
  const std::string line = key+" = "+value;
  for (size_t start = 0; start < ini.size();){
    size_t end = (std::min)(ini.find('\n', start), ini.size());
    size_t after = start+key.size();
    if (ini.compare(start, key.size(), key) == 0){
      while (after < end && (ini[after] == ' ' || ini[after] == '\t'))
        ++after;
      if (after < end && ini[after] == '='){
        if (ini[end-1] == '\r')
          --end;
        ini.replace(start, end-start, line);
        return;
      }
    }
    start = end+1;
  }
  if (!ini.empty() && ini.back() != '\n')
    ini += '\n';
  ini += line+"\n";
}

void replace(std::string& text, const std::string& from, const std::string& to){
  size_t at = text.find(from);
  if (at != std::string::npos)
    text.replace(at, from.size(), to);
}

std::string escapeHtml(const std::string& text){
  std::string ret;
  for (char c : text){
    if (c == '<')
      ret += "&lt;";
    else if (c == '&')
      ret += "&amp;";
    else
      ret += c;
  }
  return ret;
}

//! what every platform's export has
struct Export{
  const ProjectSettings& settings;
  fs::path target;
  //! the runner's folder; on Android its Gradle project
  fs::path runner;
  //! the program's name, UTF-8
  std::string name;
  const std::vector<uint8_t>& archive;
  //! nullptr for none
  std::unique_ptr<Image> icon;
  ExportReport& report;
  std::string& error;
  ImportProgress* progress;
};

bool writeIcon(const Export& e, const fs::path& file, int size){
  std::vector<uint8_t> png;
  if (!ExportIcon::resized(*e.icon, size)->encodePng(png)){
    e.error = "can't write the icon";
    return false;
  }
  return writeFile(file, png.data(), png.size(), e.error);
}

//! engine.ini with the game's name: its title and its folder for settings
bool makeEngineIni(const Export& e, const fs::path& from, std::string& ini){
  if (!readFile(from, ini)){
    e.error = "can't read "+utf8String(from);
    return false;
  }
  setSetting(ini, "appName", quoted(e.name));
  setSetting(ini, "windowTitle", quoted(e.settings.name.empty() ? e.name : e.settings.name));
  return true;
}

bool exportDesktop(const Export& e, bool windows){
  std::string ini;
  const fs::path program = e.target/utf8Path(e.name+(windows ? ".exe" : ""));
  if (!makeEngineIni(e, e.runner/"engine.ini", ini) ||
      !copyFile(e.runner/(windows ? "CGERunner.exe" : "CGERunner"), program, e.error))
    return false;
  if (windows){
    std::error_code ec;
    for (fs::directory_iterator it(e.runner, ec), end; !ec && it != end; it.increment(ec)){
      if (lowerExtension(it->path()) == ".dll" && !copyFile(it->path(), e.target/it->path().filename(), e.error))
        return false;
    }
    if (e.icon && !ExportIcon::setProgramIcon(program, *e.icon))
#ifdef WIN32
      e.report.notes.push_back("the program has no icon: Windows couldn't write it into the file");
#else
      e.report.notes.push_back("the program has no icon: only the editor on Windows can write it into the file");
#endif
  }
  else{
    if (!copyFolder(e.runner/"lib", e.target/"lib", e.error))
      return false;
    if (e.icon && !writeIcon(e, e.target/utf8Path(e.name+".png"), 256))
      return false;
#ifdef WIN32
    e.report.notes.push_back("on Linux, make the program executable (chmod +x): Windows can't keep that in the file");
#else
    std::error_code ec;
    fs::permissions(program, fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::add, ec);
#endif
  }
  e.report.program = program.string();
  return copyFolder(e.runner/"fonts", e.target/"fonts", e.error) &&
    copyFile(e.runner/"LICENSE.txt", e.target/"CGE_LICENSE.txt", e.error) &&
    writeFile(e.target/"engine.ini", ini, e.error) &&
    writeFile(e.target/ARCHIVE, e.archive.data(), e.archive.size(), e.error);
}

//! loads the game into the page's file system before the runner starts; game.js of the export
const char* const WEB_LOADER = R"JS(// Loads the game (game.zip) for the runner, before it starts. Written by the
// export: SIZE is the archive's, INI the game's engine.ini.
(function() {
  var SIZE = @SIZE@;
  var INI = @INI@;
  Module.preRun = [].concat(Module.preRun || []);
  Module.preRun.push(function() {
    Module.addRunDependency("game");
    fetch("game.zip").then(function(response) {
      if (!response.ok)
        throw new Error("the server says " + response.status);
      var data = new Uint8Array(SIZE);
      var reader = response.body.getReader();
      var got = 0;
      function next(part) {
        if (part.done) {
          if (got !== SIZE)
            throw new Error("it is another version's; reload the page");
          return data;
        }
        if (got + part.value.length > SIZE)
          throw new Error("it is another version's; reload the page");
        data.set(part.value, got);
        got += part.value.length;
        Module.setStatus("Downloading the game... (" + got + "/" + SIZE + ")");
        return reader.read().then(next);
      }
      return reader.read().then(next);
    }).then(function(data) {
      Module.FS_createDataFile("/", "game.zip", data, true, true, true);
      Module.removeRunDependency("game");
    }).catch(function(error) {
      fail("Can't load game.zip: " + error.message);
    });
  });
  // the runner's own files are there now
  Module.onRuntimeInitialized = function() {
    Module.FS_unlink("/engine.ini");
    Module.FS_createDataFile("/", "engine.ini", new TextEncoder().encode(INI), true, true, true);
  };
})();
)JS";

bool exportWeb(const Export& e){
  std::string ini, page;
  if (!makeEngineIni(e, e.runner/"engine.ini", ini))
    return false;
  if (!readFile(e.runner/"shell.html", page)){
    e.error = "can't read "+utf8String(e.runner/"shell.html");
    return false;
  }
  const std::string title = "<title>"+escapeHtml(e.settings.name.empty() ? e.name : e.settings.name)+"</title>";
  replace(page, "<title>Captain's Game Engine</title>", title+(e.icon ? "\n<link rel=\"icon\" href=\"icon.png\">" : ""));
  replace(page, "<meta name=\"cge-packages\" content=\"\">", "<meta name=\"cge-packages\" content=\"game\">");
  replace(page, "{{{ SCRIPT }}}", "<script src=\"CGERunner.js\"></script>");
  std::string loader = WEB_LOADER;
  replace(loader, "@SIZE@", std::to_string(e.archive.size()));
  replace(loader, "@INI@", JsonValue(ini).write(0));
  for (const char* file : {"CGERunner.js", "CGERunner.wasm", "CGERunner.data"}){
    if (!copyFile(e.runner/file, e.target/file, e.error))
      return false;
  }
  if (e.icon && !writeIcon(e, e.target/"icon.png", 256))
    return false;
  e.report.program = (e.target/"index.html").string();
  e.report.notes.push_back("the page runs from a web server; a browser doesn't load it from the disk");
  return copyFile(e.runner/"LICENSE.txt", e.target/"CGE_LICENSE.txt", e.error) &&
    writeFile(e.target/"game.js", loader, e.error) &&
    writeFile(e.target/ARCHIVE, e.archive.data(), e.archive.size(), e.error) &&
    writeFile(e.target/"index.html", page, e.error);
}

std::string environment(const char* name){
  const char* value = getenv(name);
  return value ? value : "";
}

//! the Java that runs Gradle: JAVA_HOME's, else Android Studio's; empty if there is none
std::string findJava(){
#ifdef WIN32
  const char* const program = "bin/java.exe";
  const std::vector<std::string> homes = {environment("JAVA_HOME"), environment("ProgramFiles")+"/Android/Android Studio/jbr"};
#else
  const char* const program = "bin/java";
  const std::vector<std::string> homes = {environment("JAVA_HOME"), "/usr/lib/jvm/default-java", "/opt/android-studio/jbr"};
#endif
  std::error_code ec;
  for (const std::string& home : homes){
    if (!home.empty() && fs::is_regular_file(fs::path(home)/program, ec))
      return (fs::path(home)/program).make_preferred().string();
  }
  return "";
}

//! tells Gradle where the Android SDK is, unless the environment or local.properties does; false if there is none
bool findAndroidSdk(const fs::path& gradleProject){
  std::error_code ec;
  if (!environment("ANDROID_HOME").empty() || fs::exists(gradleProject/"local.properties", ec))
    return true;
#ifdef WIN32
  const fs::path sdk = fs::path(environment("LOCALAPPDATA"))/"Android"/"Sdk";
#else
  const fs::path sdk = fs::path(environment("HOME"))/"Android"/"Sdk";
#endif
  if (!fs::is_directory(sdk, ec))
    return false;
#ifdef WIN32
  _putenv_s("ANDROID_HOME", sdk.string().c_str());
#else
  setenv("ANDROID_HOME", sdk.string().c_str(), 1);
#endif
  return true;
}

//! an application ID: two parts or more, of letters, digits and '_', each beginning with a letter
bool isApplicationId(const std::string& id){
  auto letter = [](char c) {return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');};
  size_t parts = 0;
  bool first = true;
  for (char c : id){
    if (first ? !letter(c) : !letter(c) && !(c >= '0' && c <= '9') && c != '_' && c != '.')
      return false;
    parts += first ? 1 : 0;
    first = c == '.';
  }
  return parts >= 2 && !first;
}

//! a value in a Java properties file
std::string property(const std::string& key, const std::string& value){
  std::string ret = key+"=";
  for (char c : value){
    if (c == '\\')
      ret += '\\';
    ret += (unsigned char)c < 32 ? ' ' : c;
  }
  return ret+"\n";
}

//! runs Gradle on the runner's project; false with the end of its output if the build fails
bool runGradle(const Export& e, const fs::path& game){
  const std::string java = findJava();
  if (java.empty()){
    e.error = "Gradle needs a Java development kit, version 17 or newer: set JAVA_HOME, or install Android Studio";
    return false;
  }
  if (!findAndroidSdk(e.runner)){
    e.error = "there is no Android SDK: set ANDROID_HOME, or install it with Android Studio";
    return false;
  }
  if (e.progress)
    e.progress->begin("Building the APK (the first time takes minutes)", 0);
  Process gradle;
  gradle.setExecutable(java);
  //the wrapper itself instead of its script: no shell takes the arguments apart
  gradle.setArgumentList({"-cp", (e.runner/"gradle"/"wrapper"/"gradle-wrapper.jar").string(), "org.gradle.wrapper.GradleWrapperMain",
    "--no-daemon", "--console=plain", "-Pcge.game="+game.generic_string(), "assembleRelease"});
  gradle.setWorkingDirectory(e.runner.string());
  gradle.setCaptureOutput(true);
  if (!gradle.start()){
    e.error = "can't start "+java;
    return false;
  }
  std::string output;
  //not until the output is closed: a process that Gradle leaves may hold it
  while (gradle.isRunning()){
    gradle.readOutput(output);
    if (isCancelled(e.progress, e.report)){
      gradle.stop();
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(50));
  }
  gradle.readOutput(output);
  if (gradle.getExitCode() == 0)
    return true;
  //what went wrong is at the end
  const size_t most = 3000;
  if (output.size() > most)
    output = "..."+output.substr(output.size()-most);
  e.error = "Gradle couldn't build the APK:\n"+output;
  return false;
}

bool exportAndroid(const Export& e){
  std::string id = e.settings.exports.applicationId;
  if (id.empty()){
    std::string part;
    for (char c : e.name){
      if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9' && !part.empty()))
        part += c;
      else if (c >= 'A' && c <= 'Z')
        part += (char)(c-'A'+'a');
    }
    id = "org.example."+(part.empty() ? "game" : part);
    e.report.notes.push_back("the project names no application ID: the app is "+id+", which a store doesn't take");
  }
  else if (!isApplicationId(id)){
    e.error = "\""+id+"\" can't be an application ID: it has parts of letters, digits and '_' with dots between them, as com.company.game";
    return false;
  }
  //what Gradle packs: the assets, the icon, and the app's values
  std::error_code ec;
#ifdef WIN32
  const std::string process = std::to_string(GetCurrentProcessId());
#else
  const std::string process = std::to_string(getpid());
#endif
  const fs::path game = fs::temp_directory_path(ec)/("cge_export_"+process);
  fs::remove_all(game, ec);
  struct Remover{
    const fs::path& folder;
    ~Remover() {std::error_code ec; fs::remove_all(folder, ec);}
  } remover{game};
  std::string ini;
  if (!makeEngineIni(e, e.runner/".."/"engine.ini", ini) ||
      !writeFile(game/"assets"/"engine.ini", ini, e.error) ||
      !writeFile(game/"assets"/ARCHIVE, e.archive.data(), e.archive.size(), e.error) ||
      (e.icon && !writeIcon(e, game/"res"/"mipmap-xxxhdpi"/"ic_launcher.png", 192)) ||
      !writeFile(game/"game.properties", property("applicationId", id)+property("name", e.settings.name.empty() ? e.name : e.settings.name)+
        property("versionName", e.settings.exports.version)+property("versionCode", std::to_string(e.settings.exports.versionCode))+
        property("orientation", e.settings.window.width >= e.settings.window.height ? "sensorLandscape" : "sensorPortrait"), e.error))
    return false;
  if (!runGradle(e, game))
    return false;
  if (e.report.cancelled)
    return true;
  const fs::path apk = e.target/utf8Path(e.name+".apk");
  e.report.program = apk.string();
  e.report.notes.push_back("the APK is signed with the key that cge.keystore names in Gradle's properties, or with this machine's debug key if there is none");
  return copyFile(e.runner/"app"/"build"/"outputs"/"apk"/"release"/"app-release.apk", apk, e.error);
}

//! is this a platform's runner (its runner.json says so)
bool isRunner(const fs::path& folder, const std::string& platform){
  std::string text;
  JsonValue json;
  return readFile(folder/RUNNER_FILE, text) && JsonValue::parse(text, json) && json["format"].getString() == RUNNER_FORMAT &&
    json["platform"].getString() == platform && !json["threads"].getBool(false);
}

}

const std::vector<std::string>& getExportPlatforms(){
  static const std::vector<std::string> platforms = {"windows", "linux", "web", "android"};
  return platforms;
}

std::string findExportRunner(const std::string& platform, const std::string& programFolder, std::string* error){
  const fs::path program = tidyPath(programFolder);
  const fs::path up = program.parent_path();
  for (const fs::path& folder : {program/"templates"/platform, program, up/"CGERunner", up/"runner", up.parent_path()/"runner"/program.filename()}){
    if (isRunner(folder, platform))
      return folder.string();
  }
  //the other builds and installations
  std::set<fs::path> folders;
  std::error_code ec;
  for (const fs::path& builds : {up.parent_path(), up.parent_path().parent_path()}){
    for (const fs::path& parent : {builds, builds/"install"}){
      for (fs::directory_iterator it(parent, fs::directory_options::skip_permission_denied, ec), end; !ec && it != end; it.increment(ec)){
        for (const fs::path& folder : {it->path()/"runner", it->path()/"runner"/"Release", it->path()/"CGERunner"})
          folders.insert(folder);
      }
    }
  }
  const std::string file = platform == "windows" ? "CGERunner.exe" : platform == "web" ? "CGERunner.wasm" : "CGERunner";
  fs::path best;
  fs::file_time_type newest;
  for (const fs::path& folder : folders){
    if (!isRunner(folder, platform))
      continue;
    fs::file_time_type time = fs::last_write_time(folder/file, ec);
    if (!ec && (best.empty() || time > newest)){
      best = folder;
      newest = time;
    }
  }
  if (best.empty() && error)
    *error = "there is no runner for "+platform+": build "+(platform == "linux" ? "and install " : "")+"CGERunner for it, or put it into "+
      utf8String(program/"templates"/platform);
  return best.string();
}

bool exportGame(const std::string& project, const std::string& platform, const std::string& target, const ExportOptions& options,
                ExportReport& report, std::string& error, ImportProgress* progress){
  report = ExportReport();
  const std::vector<std::string>& platforms = getExportPlatforms();
  if (std::find(platforms.begin(), platforms.end(), platform) == platforms.end()){
    error = "\""+platform+"\" isn't a platform: windows, linux, web or android";
    return false;
  }
  if (target.empty()){
    error = "the export needs a folder";
    return false;
  }
  std::error_code ec;
  fs::path folder = tidyPath(project);
  if (folder.filename() == ProjectSettings::FILE_NAME)
    folder = folder.parent_path();
  const fs::path into = tidyPath(target);

  ProjectSettings settings;
  std::string text;
  JsonValue json;
  if (!readFile(folder/ProjectSettings::FILE_NAME, text)){
    error = utf8String(folder)+" isn't a project's folder: it has no "+ProjectSettings::FILE_NAME;
    return false;
  }
  if (!JsonValue::parse(text, json, &error) || !settings.fromJson(json, &error)){
    error = utf8String(folder/ProjectSettings::FILE_NAME)+": "+error;
    return false;
  }

  //the runner first: without one, nothing is worth packing
  fs::path runner;
  if (platform == "android"){
    if (!options.androidProject.empty())
      runner = tidyPath(options.androidProject);
    if (runner.empty() || !fs::exists(runner/"gradle"/"wrapper"/"gradle-wrapper.jar", ec)){
      error = "an APK is built from the engine's sources, and the runner's Android project isn't there"+(runner.empty() ? "" : ": "+utf8String(runner));
      return false;
    }
  }
  else if (!options.runner.empty()){
    runner = tidyPath(options.runner);
    if (!isRunner(runner, platform)){
      error = utf8String(runner)+" isn't a runner for "+platform+" (its "+RUNNER_FILE+" would say so)";
      return false;
    }
  }
  else{
    const std::string found = findExportRunner(platform, options.programFolder, &error);
    if (found.empty())
      return false;
    runner = tidyPath(found);
  }
  //neither the project nor the runner is written over
  for (const fs::path& kept : {folder, runner}){
    if (into == kept || fs::equivalent(into, kept, ec)){
      error = "the game can't be written into "+utf8String(kept)+": choose a folder of its own";
      return false;
    }
  }

  std::vector<Asset> assets;
  if (!collectAssets(folder, into, settings.exports.exclude, assets, report, error))
    return false;
  if (settings.mainLevel.empty()){
    error = std::string(ProjectSettings::FILE_NAME)+" names no main level: the game wouldn't start";
    return false;
  }
  if (std::none_of(assets.begin(), assets.end(), [&](const Asset& a) {return a.name == settings.mainLevel;})){
    error = "the main level "+settings.mainLevel+" isn't among the game's files (capital letters count)";
    return false;
  }

  std::string name = settings.name.empty() ? utf8String(folder.filename()) : settings.name;
  std::unique_ptr<Image> icon;
  const std::string iconFile = settings.exports.icon.empty() ? "icon.png" : settings.exports.icon;
  if (!settings.exports.icon.empty() || fs::exists(folder/iconFile, ec)){
    icon = ExportIcon::load(folder/utf8Path(iconFile));
    if (!icon){
      error = "can't read the icon "+iconFile+" (a PNG or JPEG file in the project's folder)";
      return false;
    }
  }
  else
    report.notes.push_back("the game has no icon: name one in "+std::string(ProjectSettings::FILE_NAME)+", or put icon.png into the project's folder");

  ZipWriter zip;
  if (!packAssets(assets, zip, report, error, progress))
    return false;
  if (report.cancelled)
    return true;
  fs::create_directories(into, ec);
  if (!fs::is_directory(into, ec)){
    error = "can't make the folder "+utf8String(into);
    return false;
  }
  if (progress)
    progress->begin("Writing the game", 0);
  Export e{settings, into, runner, fileName(name), zip.getData(), std::move(icon), report, error, progress};
  if (platform == "web")
    return exportWeb(e);
  if (platform == "android")
    return exportAndroid(e);
  return exportDesktop(e, platform == "windows");
}

}
