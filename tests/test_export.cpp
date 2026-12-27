// Exporting a game made in the editor (exportGame): what goes into its
// archive, what each platform's folder gets, and where the runner is found.
// The runners here are folders with stand-ins for the files.

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <export/exporter.h>
#include <game/game.h>
#include <game/project.h>
#include <image/image.h>
#include <io/ZipReader.h>
#include <io/json.h>
#include <platform/assets.h>

#ifdef _WIN32
#include <windows.h>
#else
#include <unistd.h>
#endif

using namespace CGE;
namespace fs = std::filesystem;

namespace{

void writeText(const fs::path& file, const std::string& text){
  fs::create_directories(file.parent_path());
  std::ofstream out(file, std::ios::binary);
  out << text;
}

std::string readText(const fs::path& file){
  std::ifstream in(file, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

const char* const LEVEL = "{\"format\": \"CGE level\", \"version\": 3, \"nodes\": [{\"name\": \"Here\", \"type\": \"empty\"}]}";

class Exports : public ::testing::Test{
protected:
  void SetUp() override{
#ifdef _WIN32
    std::string id = std::to_string(GetCurrentProcessId());
#else
    std::string id = std::to_string(getpid());
#endif
    mDir = fs::temp_directory_path()/("cge_test_export_"+id);
    fs::remove_all(mDir);
    mProject = mDir/"project";
    writeProject("");
    writeText(mProject/"levels/start.json", LEVEL);
  }
  void TearDown() override{
    std::error_code ec;
    fs::remove_all(mDir, ec);
  }
  //! project.json with an "export" member
  void writeProject(const std::string& exports, const std::string& level = "levels/start.json"){
    writeText(mProject/"project.json", "{\"format\": \"CGE project\", \"version\": 1, \"name\": \"Moon: <Walk>\", \"mainLevel\": \""+level+"\""+
      (exports.empty() ? "" : ", \"export\": "+exports)+"}");
  }
  fs::path writeRunner(const fs::path& folder, const std::string& platform, bool threads = false){
    writeText(folder/"runner.json", "{\"format\": \"CGE runner\", \"platform\": \""+platform+"\", \"threads\": "+(threads ? "true" : "false")+"}");
    writeText(folder/"LICENSE.txt", "LGPL");
    writeText(folder/"engine.ini", "-- settings\r\nappName = \"CGERunner\"\r\nwindowTitle = \"CGERunner\"\r\nwidth = 1280\r\n");
    if (platform == "web"){
      for (const char* file : {"CGERunner.js", "CGERunner.wasm", "CGERunner.data"})
        writeText(folder/file, file);
      fs::copy_file(fs::path(CGE_TEST_ENGINE_DIR)/"web/shell.html", folder/"shell.html");
      return folder;
    }
    writeText(folder/(platform == "windows" ? "CGERunner.exe" : "CGERunner"), "program");
    writeText(folder/(platform == "windows" ? "CGE.dll" : "lib/libCGE.so"), "engine");
    writeText(folder/"fonts/a.ttf", "font");
    writeText(folder/"CGERunner.pdb", "symbols");
    return folder;
  }
  bool run(const std::string& platform){
    mOptions.runner = mRunner.string();
    mError.clear();
    return exportGame(mProject.string(), platform, (mDir/"out").string(), mOptions, mReport, mError);
  }
  std::vector<std::string> packed(){
    std::string data = readText(mDir/"out/game.zip");
    ZipReader zip(data.data(), (uint32)data.size());
    return zip.getEntries();
  }
  bool noted(const std::string& text){
    return std::any_of(mReport.notes.begin(), mReport.notes.end(), [&](const std::string& n) {return n.find(text) != std::string::npos;});
  }

  fs::path mDir, mProject, mRunner;
  ExportOptions mOptions;
  ExportReport mReport;
  std::string mError;
};

}

TEST_F(Exports, PackWhatTheGameNeeds){
  writeProject("{\"exclude\": [\"sources/\", \"*.blend\"]}");
  for (const char* file : {"imports.json", "engine.ini", "CGEditor.log", ".git/config", "sources/a/b.txt", "models/tree.blend", "old.apk",
                           "models/tree.gltf", "scripts/.hidden", "scripts/a.lua", "export/web/game.zip", "export/web/index.html", "models/a.obj"})
    writeText(mProject/file, "x");
  mRunner = writeRunner(mDir/"runner", "linux");
  ASSERT_TRUE(run("linux")) << mError;
  EXPECT_EQ((std::vector<std::string>{"levels/start.json", "models/a.obj", "models/tree.gltf", "project.json", "scripts/a.lua"}), packed());
  EXPECT_EQ(5u, mReport.files);
  EXPECT_EQ(fs::file_size(mDir/"out/game.zip"), mReport.archiveSize);
  EXPECT_TRUE(noted("engine.ini"));
  EXPECT_TRUE(noted("export/web"));
  EXPECT_TRUE(noted("models/a.obj"));
}

TEST_F(Exports, DontPackTheirOwnFolder){
  mRunner = writeRunner(mDir/"runner", "linux");
  mOptions.runner = mRunner.string();
  for (int i = 0; i < 2; ++i){
    ASSERT_TRUE(exportGame((mProject/"project.json").string(), "linux", (mProject/"game").string(), mOptions, mReport, mError)) << mError;
    EXPECT_EQ(2u, mReport.files);
    EXPECT_FALSE(noted("left out, since"));
  }
}

TEST_F(Exports, MakeADesktopGame){
  mRunner = writeRunner(mDir/"runner", "linux");
  ASSERT_TRUE(run("linux")) << mError;
  const fs::path out = mDir/"out";
  //the name without what a file's name can't have
  EXPECT_EQ("program", readText(out/"Moon_ _Walk_"));
  EXPECT_EQ((out/"Moon_ _Walk_").string(), mReport.program);
  EXPECT_EQ("engine", readText(out/"lib/libCGE.so"));
  EXPECT_EQ("font", readText(out/"fonts/a.ttf"));
  EXPECT_EQ("LGPL", readText(out/"CGE_LICENSE.txt"));
  EXPECT_FALSE(fs::exists(out/"CGERunner.pdb"));
  EXPECT_FALSE(fs::exists(out/"runner.json"));
  EXPECT_EQ("-- settings\r\nappName = \"Moon_ _Walk_\"\r\nwindowTitle = \"Moon: <Walk>\"\r\nwidth = 1280\r\n", readText(out/"engine.ini"));
#ifndef _WIN32
  EXPECT_NE(fs::perms::none, fs::status(out/"Moon_ _Walk_").permissions() & fs::perms::owner_exec);
#endif
  //the archive is a game
  Game game;
  ASSERT_TRUE(game.open((out/"game.zip").string(), &mError)) << mError;
  EXPECT_EQ("Moon: <Walk>", game.getSettings().name);
  EXPECT_TRUE(game.start("", &mError)) << mError;
}

#ifdef _WIN32
TEST_F(Exports, GiveAWindowsProgramItsIcon){
  mRunner = writeRunner(mDir/"runner", "windows");
  //a real program, this one
  char self[MAX_PATH];
  GetModuleFileNameA(nullptr, self, MAX_PATH);
  fs::copy_file(self, mRunner/"CGERunner.exe", fs::copy_options::overwrite_existing);
  //wider than high: transparent above and below
  Image image(3, 64, 32);
  image.allocateData();
  for (unsigned i = 0; i < image.getImageSize(); ++i)
    image.getData()[i] = i%3 == 0 ? 255 : 0;
  ASSERT_TRUE(image.savePng((mProject/"icon.png").string()));
  ASSERT_TRUE(run("windows")) << mError;
  EXPECT_FALSE(noted("icon"));
  EXPECT_EQ("engine", readText(mDir/"out/CGE.dll"));
  const std::wstring program = (mDir/"out/Moon_ _Walk_.exe").wstring();
  HMODULE module = LoadLibraryExW(program.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE);
  ASSERT_NE(nullptr, module);
  for (int size : {16, 48, 256}){
    HICON icon = (HICON)LoadImageW(module, MAKEINTRESOURCEW(1), IMAGE_ICON, size, size, LR_DEFAULTCOLOR);
    ASSERT_NE(nullptr, icon) << size;
    ICONINFO info;
    ASSERT_TRUE(GetIconInfo(icon, &info));
    HDC dc = CreateCompatibleDC(nullptr);
    BITMAPINFO format = {};
    format.bmiHeader.biSize = sizeof(format.bmiHeader);
    format.bmiHeader.biWidth = size;
    format.bmiHeader.biHeight = -size;
    format.bmiHeader.biPlanes = 1;
    format.bmiHeader.biBitCount = 32;
    std::vector<uint32_t> pixels(size*size);
    EXPECT_EQ(size, GetDIBits(dc, info.hbmColor, 0, size, pixels.data(), &format, DIB_RGB_COLORS));
    EXPECT_EQ(0xffff0000u, pixels[size/2*size+size/2]) << size;
    EXPECT_EQ(0u, pixels[size/2] >> 24) << size;
    DeleteDC(dc);
    DeleteObject(info.hbmColor);
    DeleteObject(info.hbmMask);
    DestroyIcon(icon);
  }
  FreeLibrary(module);
}
#endif

TEST_F(Exports, MakeAWebPage){
  writeProject("{\"icon\": \"art/icon.png\"}");
  Image image(4, 8, 8);
  image.allocateData();
  std::fill_n(image.getData(), image.getImageSize(), (unsigned char)200);
  fs::create_directories(mProject/"art");
  ASSERT_TRUE(image.savePng((mProject/"art/icon.png").string()));
  mRunner = writeRunner(mDir/"runner", "web");
  ASSERT_TRUE(run("web")) << mError;
  const fs::path out = mDir/"out";
  const std::string page = readText(out/"index.html");
  EXPECT_NE(std::string::npos, page.find("<title>Moon: &lt;Walk></title>"));
  EXPECT_NE(std::string::npos, page.find("content=\"game\""));
  EXPECT_NE(std::string::npos, page.find("<script src=\"CGERunner.js\"></script>"));
  EXPECT_EQ(std::string::npos, page.find("{{{"));
  EXPECT_NE(std::string::npos, page.find("href=\"icon.png\""));
  EXPECT_TRUE(fs::exists(out/"icon.png"));
  const std::string loader = readText(out/"game.js");
  EXPECT_NE(std::string::npos, loader.find("SIZE = "+std::to_string(mReport.archiveSize)+";"));
  EXPECT_NE(std::string::npos, loader.find("windowTitle = \\\"Moon: <Walk>\\\""));
  EXPECT_EQ("CGERunner.wasm", readText(out/"CGERunner.wasm"));
  EXPECT_EQ(3u, packed().size());
}

TEST_F(Exports, TellOfFilesTheGameWontHave){
  writeText(mProject/"levels/start.json", "{\"format\": \"CGE level\", \"version\": 3, \"nodes\": ["
    "{\"name\": \"Not a file.glb\", \"type\": \"model\", \"model\": \"models/a.gltf\", \"script\": \"scripts/./gone.lua\", \"children\": ["
    "{\"name\": \"B\", \"type\": \"model\", \"model\": \"C:/work/models/a.gltf\"},"
    "{\"name\": \"C\", \"type\": \"model\", \"model\": \"Models/a.gltf\"}]}]}");
  writeText(mProject/"models/a.gltf", "{\"buffers\": [{\"uri\": \"a%20b.bin\"}, {\"uri\": \"data:x\"}], \"images\": [{\"uri\": \"../art/x.png\"}, {\"uri\": \"y.png\"}]}");
  writeText(mProject/"models/a b.bin", "x");
  writeText(mProject/"art/x.png", "x");
  mRunner = writeRunner(mDir/"runner", "linux");
  ASSERT_TRUE(run("linux")) << mError;
  EXPECT_TRUE(noted("names scripts/./gone.lua, which isn't"));
  EXPECT_TRUE(noted("names C:/work/models/a.gltf by its place"));
  EXPECT_TRUE(noted("names Models/a.gltf, which isn't"));
  EXPECT_TRUE(noted("models/a.gltf: names y.png, which isn't"));
  for (const char* there : {"names models/a.gltf", "a b.bin", "x.png", "Not a file"})
    EXPECT_FALSE(noted(there)) << there;
}

TEST_F(Exports, SayWhatIsWrong){
  mRunner = writeRunner(mDir/"runner", "linux");
  EXPECT_FALSE(run("amiga"));
  EXPECT_NE(std::string::npos, mError.find("amiga"));
  EXPECT_FALSE(run("windows"));
  EXPECT_NE(std::string::npos, mError.find("isn't a runner for windows"));
  EXPECT_FALSE(run("android"));
  //other capitals are another file in the archive
  writeProject("", "Levels/start.json");
  EXPECT_FALSE(run("linux"));
  EXPECT_NE(std::string::npos, mError.find("Levels/start.json"));
  writeProject("", "");
  EXPECT_FALSE(run("linux"));
  writeProject("{\"icon\": \"none.png\"}");
  EXPECT_FALSE(run("linux"));
  EXPECT_NE(std::string::npos, mError.find("none.png"));
  EXPECT_FALSE(fs::exists(mDir/"out"));
  writeProject("");
  for (const fs::path& kept : {mProject, mRunner}){
    EXPECT_FALSE(exportGame(mProject.string(), "linux", kept.string()+"/", mOptions, mReport, mError)) << kept;
    EXPECT_NE(std::string::npos, mError.find("folder of its own"));
  }
  fs::remove(mProject/"project.json");
  EXPECT_FALSE(run("linux"));
}

TEST_F(Exports, StopWhenCancelled){
  mRunner = writeRunner(mDir/"runner", "linux");
  mOptions.runner = mRunner.string();
  ImportProgress progress;
  progress.cancel();
  EXPECT_TRUE(exportGame(mProject.string(), "linux", (mDir/"out").string(), mOptions, mReport, mError, &progress));
  EXPECT_TRUE(mReport.cancelled);
  EXPECT_FALSE(fs::exists(mDir/"out"));
}

TEST_F(Exports, FindTheRunner){
  const fs::path builds = mDir/"build";
  const std::string program = (builds/"mine/editor/Release").string();
  fs::create_directories(program);
  EXPECT_EQ("", findExportRunner("web", program, &mError));
  EXPECT_NE(std::string::npos, mError.find("web"));
  //with threads the page needs special headers
  writeRunner(builds/"threads/runner", "web", true);
  EXPECT_EQ("", findExportRunner("web", program));
  fs::path old = writeRunner(builds/"install/web/CGERunner", "web");
  EXPECT_EQ(old, fs::path(findExportRunner("web", program)));
  fs::path web = writeRunner(builds/"web/runner", "web");
  fs::last_write_time(old/"CGERunner.wasm", fs::last_write_time(web/"CGERunner.wasm")-std::chrono::hours(1));
  EXPECT_EQ(web, fs::path(findExportRunner("web", program)));
  //its own build's, however old
  writeRunner(builds/"other/runner/Release", "windows");
  fs::path own = writeRunner(builds/"mine/runner/Release", "windows");
  fs::last_write_time(own/"CGERunner.exe", fs::last_write_time(own/"CGERunner.exe")-std::chrono::hours(1));
  EXPECT_EQ(own, fs::path(findExportRunner("windows", program)));
  //what was put there on purpose comes first
  fs::path chosen = writeRunner(fs::path(program)/"templates/web", "web");
  EXPECT_EQ(chosen, fs::path(findExportRunner("web", program)));
}

TEST_F(Exports, KeepTheirSettingsInTheProjectFile){
  ProjectSettings settings;
  EXPECT_FALSE(settings.toJson().has("export"));
  settings.exports.icon = "icon.png";
  settings.exports.exclude = {"sources", "*.blend"};
  settings.exports.applicationId = "com.example.moon";
  settings.exports.version = "1.2";
  settings.exports.versionCode = 7;
  ProjectSettings read;
  ASSERT_TRUE(read.fromJson(settings.toJson(), &mError)) << mError;
  EXPECT_EQ(settings.toJson().write(), read.toJson().write());
  EXPECT_EQ(settings.exports.exclude, read.exports.exclude);
  EXPECT_EQ("com.example.moon", read.exports.applicationId);
  EXPECT_EQ(7, read.exports.versionCode);
}
