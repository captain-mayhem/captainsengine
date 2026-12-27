// The editor's commands that run without a window.
//
// --dump <package> [<output.json>]
//   writes an Unreal package (.uasset, .umap) as JSON, to the file or to
//   the standard output
// --dump <project folder or zip> <output folder>
//   writes every package of the project as JSON into the output folder
//   (the package's path with ".json" appended), and lists the packages that
//   couldn't be read and the properties that couldn't be read
// --max-array <n> (before --dump): arrays are cut after n elements
//   (default 64; 0 writes them whole)
// --scan <project>
//   lists what a project holds (the models, materials, textures and levels)
//   as the importer that takes it finds it
// --import <project> <output folder> [--mapping <file>]
//     [--max-texture <n>] [--mesh-descriptions] [--asset-folder <path>]
//     [--light-scale <x>] [--only <asset>]...
//   imports a project with the importer that takes it (for an Unreal
//   project's folder, .uproject or zip: its static meshes with their
//   materials and textures as glTF models and PNG textures, and its levels
//   as CGE levels, Unreal::importProject; for a Godot 4 project's folder,
//   project.godot or zip: its 3D scenes as glTF models and CGE levels,
//   Godot::importProject) into the output folder, and prints
//   what was approximated or left out; --mapping names a JSON file that maps master
//   materials and materials (Unreal only; the others say they ignore it),
//   --max-texture halves textures larger than n,
//   --mesh-descriptions reads every mesh from its package (not from its FBX
//   file), --asset-folder is the output folder as the game's assets name it
//   (the levels name their models and textures by it; the output folder as
//   given by default), which also tells the game's folder: the project file
//   (project.json) and the record of the imports (imports.json) go there
//   (CGE::importInto; what the last import of the project wrote and this
//   one doesn't is removed), --light-scale the engine's brightness of a lux
//   (1 by default), --only chooses a model or level (by its name in the
//   project, as --scan lists it; more than one --only for more; a level
//   brings the models it places)
// --bake <level.json> [--density <n>] [--samples <n>] [--max-atlas <n>]
//     [--threads <n>] [--seed <n>] [--bounces <n>] [--bounce-samples <n>]
//     [--denoise <n>] [--sky <r,g,b>] [--probe-spacing <n>]
//     [--probe-samples <n>] [--max-probes <n>]
//   bakes the level's lightmaps and light probes (CGE::bakeLevel: its
//   static copies lit by its static lights, their bounces, emissive
//   materials and its sky light; the mixed lights' bounces, and their
//   shadows into shadow masks) next to it as <level>_lightmap0.png, ...,
//   <level>_shadowmask0.png, ... (with mixed lights) and
//   <level>_probes.bin, writes model files that got
//   lightmap coordinates again, and saves the level; --density is the
//   texels per world unit (10), --samples the shadow rays per texel and
//   light (16), --max-atlas the atlases' largest size (2048), --bounces the
//   light's bounces (3; 0: direct light only), --bounce-samples the rays
//   per texel and bounce (64), --denoise the filter's passes over each
//   bounce (3; 0: none), --sky the sky's light, linear, in place of the
//   level's, --probe-spacing the distance between the light probes (1;
//   0: none), --probe-samples the rays per probe (256), --max-probes the
//   most probes (32768)
// --export <project> <platform> <output folder> [--runner <folder>]
//   makes a game that runs without the editor from a project's folder
//   (CGE::exportGame), for the platform windows, linux, web or android, and
//   prints what was left out; --runner is the folder of the platform's
//   runner (CGERunner with its runner.json; by default the one built or
//   installed next to the editor, see CGE::findExportRunner)

#include "commandline.h"

#ifdef WIN32
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#endif

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

#include "export/exporter.h"
#include "import/importer.h"
#include "import/unreal/package.h"
#include "renderer/level.h"
#include "renderer/lightbaker.h"

#include "run.h"

namespace{

namespace fs = std::filesystem;

fs::path utf8Path(const std::string& s){
  return fs::path((const char8_t*)s.c_str());
}

bool writeFile(const fs::path& path, const std::string& text){
  std::error_code ec;
  if (path.has_parent_path())
    fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary);
  if (!out)
    return false;
  out << text;
  return (bool)out;
}

bool isPackage(const std::string& path){
  std::string ext = fs::path(path).extension().string();
  for (char& ch : ext)
    ch = (char)tolower((unsigned char)ch);
  return ext == ".uasset" || ext == ".umap";
}

int dumpOne(const std::string& source, const std::string& output, size_t maxArray){
  CGE::Unreal::Package package;
  if (!package.loadFile(source)){
    fprintf(stderr, "%s\n", package.getError().c_str());
    return 1;
  }
  std::string json = package.toJson(maxArray).write(2) + "\n";
  if (output.empty())
    fwrite(json.data(), 1, json.size(), stdout);
  else if (!writeFile(utf8Path(output), json)){
    fprintf(stderr, "can't write %s\n", output.c_str());
    return 1;
  }
  return 0;
}

int dumpProject(const std::string& source, const std::string& output, size_t maxArray){
  CGE::Unreal::ProjectFiles files;
  if (!files.open(source)){
    fprintf(stderr, "%s is neither a folder nor a zip archive\n", source.c_str());
    return 1;
  }
  std::vector<std::string> packages = files.getFiles({".uasset", ".umap"});
  int failed = 0;
  int withErrors = 0;
  size_t propertyErrors = 0;
  for (const std::string& name : packages){
    std::vector<uint8_t> data;
    CGE::Unreal::Package package;
    if (!files.read(name, data)){
      printf("%s: can't be read from the archive\n", name.c_str());
      ++failed;
      continue;
    }
    if (!package.load(std::move(data), name)){
      printf("%s\n", package.getError().c_str());
      ++failed;
      continue;
    }
    CGE::JsonValue json = package.toJson(maxArray);
    // the errors are in the JSON too; listed here so a run shows them
    bool any = false;
    const CGE::JsonValue& exports = json["exports"];
    for (size_t i = 0; i < exports.size(); ++i){
      const CGE::JsonValue& errors = exports[i]["errors"];
      for (size_t j = 0; j < errors.size(); ++j){
        printf("%s: %s: %s\n", name.c_str(), exports[i]["path"].getString().c_str(), errors[j].getString().c_str());
        ++propertyErrors;
        any = true;
      }
    }
    if (any)
      ++withErrors;
    if (!writeFile(utf8Path(output) / utf8Path(name + ".json"), json.write(2) + "\n")){
      fprintf(stderr, "can't write into %s\n", output.c_str());
      return 1;
    }
  }
  printf("%zu packages: %zu read, %d not read, %d with properties that couldn't be read (%zu)\n",
    packages.size(), packages.size() - failed, failed, withErrors, propertyErrors);
  return failed > 0 ? 1 : 0;
}

bool readText(const std::string& path, std::string& text){
  std::ifstream in(utf8Path(path), std::ios::binary);
  if (!in)
    return false;
  text.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  return true;
}

int importProject(int argc, char** argv, int at){
  if (at + 2 >= argc){
    fprintf(stderr, "usage: CGEditor --import <project> <output folder> [--mapping <file>] [--max-texture <n>] [--mesh-descriptions] [--asset-folder <path>] [--light-scale <x>] [--only <asset>]...\n");
    return 2;
  }
  std::string source = argv[at+1];
  std::string target = argv[at+2];
  CGE::Importer* importer = CGE::findImporter(source);
  if (!importer){
    fprintf(stderr, "%s isn't a project that can be imported\n", source.c_str());
    return 1;
  }
  CGE::ImportOptions options;
  for (int i = at + 3; i < argc; ++i){
    if (strcmp(argv[i], "--mapping") == 0 && i + 1 < argc){
      std::string text, error;
      if (!readText(argv[i+1], text)){
        fprintf(stderr, "can't read %s\n", argv[i+1]);
        return 1;
      }
      if (!CGE::JsonValue::parse(text, options.mapping, &error)){
        fprintf(stderr, "%s: %s\n", argv[i+1], error.c_str());
        return 1;
      }
      ++i;
    }
    else if (strcmp(argv[i], "--max-texture") == 0 && i + 1 < argc){
      options.maxTextureSize = atoi(argv[i+1]);
      ++i;
    }
    else if (strcmp(argv[i], "--mesh-descriptions") == 0)
      options.meshDescriptionsOnly = true;
    else if (strcmp(argv[i], "--asset-folder") == 0 && i + 1 < argc){
      options.assetFolder = argv[i+1];
      ++i;
    }
    else if (strcmp(argv[i], "--light-scale") == 0 && i + 1 < argc){
      options.lightScale = strtod(argv[i+1], nullptr);
      ++i;
    }
    else if (strcmp(argv[i], "--only") == 0 && i + 1 < argc){
      options.selection.push_back(argv[i+1]);
      ++i;
    }
    else{
      fprintf(stderr, "unknown option %s\n", argv[i]);
      return 2;
    }
  }
  if (!options.mapping.isNull() && !importer->takesMapping())
    fprintf(stderr, "the %s importer doesn't use a mapping: --mapping is ignored\n", importer->getName().c_str());
  CGE::ImportReport report;
  std::string error;
  if (!CGE::importInto(*importer, source, target, options, report, error)){
    fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  for (const std::string& line : report.notes)
    printf("%s\n", line.c_str());
  for (const std::string& file : report.removed)
    printf("removed, no longer part of the import: %s\n", file.c_str());
  for (const std::string& line : report.errors)
    printf("not imported: %s\n", line.c_str());
  if (!report.projectFile.empty())
    printf("project file: %s\n", report.projectFile.c_str());
  printf("%d models, %d materials, %d textures, %d levels written; %zu notes, %zu not imported\n",
    report.models, report.materials, report.textures, report.levels, report.notes.size(), report.errors.size());
  return report.errors.empty() ? 0 : 1;
}

int exportProject(int argc, char** argv, int at){
  if (at + 3 >= argc){
    fprintf(stderr, "usage: CGEditor --export <project> <windows|linux|web|android> <output folder> [--runner <folder>]\n");
    return 2;
  }
  CGE::ExportOptions options;
  options.programFolder = Run::programFolder();
  options.androidProject = CGE_ANDROID_PROJECT;
  for (int i = at + 4; i < argc; ++i){
    if (strcmp(argv[i], "--runner") != 0 || i + 1 >= argc){
      fprintf(stderr, "unknown option %s\n", argv[i]);
      return 2;
    }
    options.runner = argv[++i];
  }
  CGE::ExportReport report;
  std::string error;
  if (!CGE::exportGame(argv[at+1], argv[at+2], argv[at+3], options, report, error)){
    fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  for (const std::string& line : report.notes)
    printf("%s\n", line.c_str());
  printf("%zu files packed (%.1f MB); the game: %s\n", report.files, report.archiveSize/1048576.0, report.program.c_str());
  return 0;
}

int scanProject(const std::string& source){
  CGE::Importer* importer = CGE::findImporter(source);
  if (!importer){
    fprintf(stderr, "%s isn't a project that can be imported\n", source.c_str());
    return 1;
  }
  CGE::ImportContents contents;
  std::string error;
  if (!importer->scan(source, contents, error)){
    fprintf(stderr, "%s\n", error.c_str());
    return 1;
  }
  auto list = [](const char* kind, const std::vector<std::string>& names){
    for (const std::string& name : names)
      printf("%s %s\n", kind, name.c_str());
  };
  list("model", contents.models);
  list("level", contents.levels);
  list("material", contents.materials);
  list("texture", contents.textures);
  for (const std::string& line : contents.notes)
    printf("not read: %s\n", line.c_str());
  printf("%s: %zu models, %zu materials, %zu textures, %zu levels; %zu not read\n", contents.kind.c_str(), contents.models.size(),
    contents.materials.size(), contents.textures.size(), contents.levels.size(), contents.notes.size());
  return 0;
}

#ifdef WIN32
//! a program of the window subsystem has no console: its output goes to the
//! console it was started from, unless it is redirected
void attachConsole(){
  HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
  if (out != NULL && out != INVALID_HANDLE_VALUE)
    return;
  if (AttachConsole(ATTACH_PARENT_PROCESS)){
    freopen("CONOUT$", "w", stdout);
    freopen("CONOUT$", "w", stderr);
  }
}
#endif

}

namespace{

int bakeLevel(int argc, char** argv, int at){
  if (at + 1 >= argc){
    fprintf(stderr, "usage: CGEditor --bake <level.json> [--density <n>] [--samples <n>] [--max-atlas <n>] [--threads <n>] [--seed <n>]"
      " [--bounces <n>] [--bounce-samples <n>] [--denoise <n>] [--sky <r,g,b>]"
      " [--probe-spacing <n>] [--probe-samples <n>] [--max-probes <n>]\n");
    return 2;
  }
  std::string path = argv[at+1];
  CGE::LightBakeSettings settings;
  for (int i = at + 2; i < argc; ++i){
    if (i + 1 >= argc){
      fprintf(stderr, "%s needs a value\n", argv[i]);
      return 2;
    }
    if (strcmp(argv[i], "--density") == 0)
      settings.texelsPerUnit = (float)atof(argv[i+1]);
    else if (strcmp(argv[i], "--samples") == 0)
      settings.shadowSamples = atoi(argv[i+1]);
    else if (strcmp(argv[i], "--max-atlas") == 0)
      settings.maxAtlasSize = atoi(argv[i+1]);
    else if (strcmp(argv[i], "--threads") == 0)
      settings.threads = atoi(argv[i+1]);
    else if (strcmp(argv[i], "--seed") == 0)
      settings.seed = (unsigned)strtoul(argv[i+1], nullptr, 10);
    else if (strcmp(argv[i], "--bounces") == 0)
      settings.bounces = atoi(argv[i+1]);
    else if (strcmp(argv[i], "--bounce-samples") == 0)
      settings.bounceSamples = atoi(argv[i+1]);
    else if (strcmp(argv[i], "--denoise") == 0)
      settings.denoise = atoi(argv[i+1]);
    else if (strcmp(argv[i], "--sky") == 0){
      float r, g, b;
      if (sscanf(argv[i+1], "%f,%f,%f", &r, &g, &b) != 3){
        fprintf(stderr, "--sky needs r,g,b\n");
        return 2;
      }
      settings.sky = CGE::Vec3f(r, g, b);
      settings.levelSky = false;
    }
    else if (strcmp(argv[i], "--probe-spacing") == 0)
      settings.probeSpacing = (float)atof(argv[i+1]);
    else if (strcmp(argv[i], "--probe-samples") == 0)
      settings.probeSamples = atoi(argv[i+1]);
    else if (strcmp(argv[i], "--max-probes") == 0)
      settings.maxProbes = atoi(argv[i+1]);
    else{
      fprintf(stderr, "unknown option %s\n", argv[i]);
      return 2;
    }
    ++i;
  }
  CGE::Level level;
  std::string error;
  if (!level.load(path, &error)){
    fprintf(stderr, "cannot load %s: %s\n", path.c_str(), error.c_str());
    return 1;
  }
  for (const std::string& warning : level.getWarnings())
    printf("warning: %s\n", warning.c_str());
  std::string prefix = path;
  size_t dot = prefix.find_last_of('.');
  size_t slash = prefix.find_last_of("/\\");
  if (dot != std::string::npos && (slash == std::string::npos || dot > slash))
    prefix.erase(dot);
  int lastPercent = -1;
  auto progress = [&](float done, const std::string& what){
    int percent = (int)(done*100);
    if (percent / 10 != lastPercent / 10){
      printf("%3d%% %s\n", percent, what.c_str());
      fflush(stdout);
      lastPercent = percent;
    }
    return true;
  };
  CGE::LevelBakeReport report;
  bool baked = CGE::bakeLevel(level, prefix, settings, report, progress, &error);
  for (const std::string& file : report.rewritten)
    printf("written with lightmap coordinates: %s\n", file.c_str());
  for (const std::string& warning : report.warnings)
    printf("warning: %s\n", warning.c_str());
  if (!baked){
    fprintf(stderr, "cannot bake %s: %s\n", path.c_str(), error.c_str());
    return 1;
  }
  for (const std::string& file : report.files)
    printf("lightmap: %s\n", file.c_str());
  for (const std::string& file : report.shadowMaskFiles)
    printf("shadow mask: %s\n", file.c_str());
  printf("%d meshes baked with %d static and mixed lights; %lld texels, %lld of them inside other geometry\n", report.meshes,
    report.lights, report.texels, report.insideTexels);
  if (report.mixedLights > 0)
    printf("mixed lights: %d, %d of them with their shadows in the shadow masks\n", report.mixedLights, report.maskedLights);
  if (report.probes > 0)
    printf("light probes: %s, %d of them, %d inside geometry\n", report.probesFile.c_str(), report.probes, report.insideProbes);
  if (!level.save(path, &error)){
    fprintf(stderr, "cannot save %s: %s\n", path.c_str(), error.c_str());
    return 1;
  }
  return 0;
}

}

bool runCommandLine(int argc, char** argv, int& exitCode){
  size_t maxArray = 64;
  for (int i = 1; i < argc; ++i){
    if (strcmp(argv[i], "--max-array") == 0 && i + 1 < argc){
      maxArray = (size_t)strtoul(argv[i+1], nullptr, 10);
      ++i;
      continue;
    }
    if (strcmp(argv[i], "--import") == 0){
#ifdef WIN32
      attachConsole();
#endif
      exitCode = importProject(argc, argv, i);
      fflush(stdout);
      fflush(stderr);
      return true;
    }
    if (strcmp(argv[i], "--export") == 0){
#ifdef WIN32
      attachConsole();
#endif
      exitCode = exportProject(argc, argv, i);
      fflush(stdout);
      fflush(stderr);
      return true;
    }
    if (strcmp(argv[i], "--bake") == 0){
#ifdef WIN32
      attachConsole();
#endif
      exitCode = bakeLevel(argc, argv, i);
      fflush(stdout);
      fflush(stderr);
      return true;
    }
    if (strcmp(argv[i], "--scan") == 0){
#ifdef WIN32
      attachConsole();
#endif
      if (i + 1 >= argc){
        fprintf(stderr, "usage: CGEditor --scan <project>\n");
        exitCode = 2;
      }
      else
        exitCode = scanProject(argv[i+1]);
      fflush(stdout);
      fflush(stderr);
      return true;
    }
    if (strcmp(argv[i], "--dump") != 0)
      continue;
#ifdef WIN32
    attachConsole();
#endif
    if (i + 1 >= argc){
      fprintf(stderr, "usage: CGEditor [--max-array <n>] --dump <package or project> [<output>]\n");
      exitCode = 2;
      return true;
    }
    std::string source = argv[i+1];
    std::string output = i + 2 < argc ? argv[i+2] : std::string();
    std::error_code ec;
    if (isPackage(source) && !fs::is_directory(utf8Path(source), ec))
      exitCode = dumpOne(source, output, maxArray);
    else if (output.empty()){
      fprintf(stderr, "a project is dumped into a folder: --dump <project> <output folder>\n");
      exitCode = 2;
    }
    else
      exitCode = dumpProject(source, output, maxArray);
    fflush(stdout);
    fflush(stderr);
    return true;
  }
  return false;
}
