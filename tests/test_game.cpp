// Running a game made in the editor: the project file (ProjectSettings), the
// game (Game: a project in a folder and in a zip, its time and its
// pictures), the programs the editor starts (Process), and imports into a
// game's folder (importInto: imports.json and the project file).

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

#include <game/game.h>
#include <game/project.h>
#include <image/image.h>
#include <import/importer.h>
#include <io/ZipWriter.h>
#include <io/json.h>
#include <mesh/mesh.h>
#include <mesh/model.h>
#include <mesh/modelfile.h>
#include <platform/assets.h>
#include <renderer/drawcontext.h>
#include <renderer/material.h>
#include <renderer/renderdevice.h>
#include <renderer/scenenode.h>
#include <system/process.h>

#include "testenv.h"
#include "testwindow.h"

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

JsonValue readJson(const fs::path& file){
  JsonValue json;
  std::string error;
  EXPECT_TRUE(JsonValue::parse(readText(file), json, &error)) << file << ": " << error;
  return json;
}

//! an empty folder for a test, of this process alone (ctest runs them side by side)
fs::path makeFolder(const std::string& name){
#ifdef _WIN32
  std::string id = std::to_string(GetCurrentProcessId());
#else
  std::string id = std::to_string(getpid());
#endif
  fs::path dir = fs::temp_directory_path()/("cge_test_game_"+id)/name;
  fs::remove_all(dir);
  fs::create_directories(dir);
  return dir;
}

//! removes makeFolder's folders after each test, and checks that the assets' root is as before
class GameFiles : public ::testing::Test{
protected:
  void SetUp() override {mRoot = Assets::getRoot();}
  void TearDown() override{
    EXPECT_EQ(mRoot, Assets::getRoot());
    EXPECT_TRUE(Assets::getMounts().empty());
    std::error_code ec;
    fs::remove_all(makeFolder("end").parent_path(), ec);
  }
  std::string mRoot;
};
typedef GameFiles ProjectFile;
typedef GameFiles ImportInto;

//! a red square of 2 units around the origin, facing +z, that gives off its light itself, as a .glb
void writeSquare(const fs::path& file){
  std::unique_ptr<ModelFile> model = ModelFile::create();
  std::unique_ptr<Material> red(new Material("Red"));
  red->setShading(Material::Shading::MetallicRoughness);
  red->setDiffuse(Color(0, 0, 0, 1));
  red->setEmissive(Color(1, 0, 0, 1));
  std::unique_ptr<Mesh> mesh(new Mesh());
  for (int i = 0; i < 4; ++i){
    mesh->addVertex(i == 1 || i == 2 ? 1.0f : -1.0f, i >= 2 ? 1.0f : -1.0f, 0);
    mesh->addNormal(0, 0, 1);
  }
  mesh->addTriangle(0, 1, 2, 0, 1, 2);
  mesh->addTriangle(0, 2, 3, 0, 2, 3);
  mesh->addSubMesh(0, 2, mesh->addMaterial(model->addMaterial(std::move(red)), false));
  model->getRoot()->addChild(new Model(model->addMesh(std::move(mesh))));
  fs::create_directories(file.parent_path());
  std::string error;
  EXPECT_TRUE(model->save(file.string(), ModelFile::SaveOptions(), &error)) << error;
}

//! a level with the square and a camera 5 units in front of its place, looking at it; shift moves the square
std::string levelText(double shift){
  return "{\"format\": \"CGE level\", \"version\": 3, \"nodes\": ["
    "{\"name\": \"Square\", \"type\": \"model\", \"model\": \"models/square.glb\", \"translation\": ["+std::to_string(shift)+", 0, 0]},"
    "{\"name\": \"Eye\", \"type\": \"camera\", \"translation\": [0, 0, 5], \"camera\": {\"fov\": 60, \"near\": 0.1, \"far\": 100, \"start\": true}}]}";
}

//! a project of two levels: the square on the left, on the right
fs::path makeProject(const std::string& name){
  fs::path dir = makeFolder(name);
  writeText(dir/"project.json", "{\"format\": \"CGE project\", \"version\": 1, \"name\": \"Squares\", \"mainLevel\": \"levels/left.json\", \"physicsRate\": 50}");
  writeText(dir/"levels/left.json", levelText(-1.5));
  writeText(dir/"levels/right.json", levelText(1.5));
  writeSquare(dir/"models/square.glb");
  return dir;
}

}

TEST_F(ProjectFile, IsReadAsItWasWritten){
  ProjectSettings settings;
  settings.name = "Lantern \"Walk\"";
  settings.mainLevel = "levels/start.json";
  settings.window.width = 1920;
  settings.window.height = 1080;
  settings.window.fullscreen = true;
  settings.window.stretch = "viewport";
  settings.window.aspect = "expand";
  settings.window.baseWidth = 640;
  settings.window.baseHeight = 360;
  settings.physicsRate = 120;
  settings.gravity = 1.62f;
  settings.environment.enabled = true;
  settings.environment.background = Environment::Background::Color;
  settings.environment.color = Color(0.1f, 0.2f, 0.3f, 1);
  settings.environment.toneMapping = Environment::ToneMapping::Filmic;
  InputAction jump;
  jump.name = "jump";
  jump.keys = {"Space"};
  jump.physicalKeys = {"W"};
  jump.mouse = {"Left"};
  jump.gamepad = {"A", "LeftY-"};
  jump.deadzone = 0.2;
  settings.actions = {jump};
  fs::path file = makeFolder("project")/"project.json";
  std::string error;
  ASSERT_TRUE(settings.save(file.string(), &error)) << error;

  ProjectSettings read;
  ASSERT_TRUE(read.load(file.string(), &error)) << error;
  EXPECT_EQ(settings.toJson().write(), read.toJson().write());
  EXPECT_EQ("Lantern \"Walk\"", read.name);
  EXPECT_EQ("levels/start.json", read.mainLevel);
  EXPECT_EQ(1920, read.window.width);
  EXPECT_TRUE(read.window.fullscreen);
  EXPECT_EQ("viewport", read.window.stretch);
  EXPECT_EQ("expand", read.window.aspect);
  EXPECT_EQ(640, read.window.baseWidth);
  EXPECT_EQ(360, read.window.baseHeight);
  EXPECT_EQ(120, read.physicsRate);
  EXPECT_FLOAT_EQ(1.62f, read.gravity);
  EXPECT_TRUE(settings.environment == read.environment);
  ASSERT_NE(nullptr, read.findAction("jump"));
  EXPECT_EQ(nullptr, read.findAction("fly"));
  EXPECT_EQ(jump.keys, read.findAction("jump")->keys);
  EXPECT_EQ(jump.physicalKeys, read.findAction("jump")->physicalKeys);
  EXPECT_EQ(jump.mouse, read.findAction("jump")->mouse);
  EXPECT_EQ(jump.gamepad, read.findAction("jump")->gamepad);
  EXPECT_EQ(0.2, read.findAction("jump")->deadzone);
}

TEST_F(ProjectFile, KeepsWhatItDoesntKnowAndTakesDefaults){
  JsonValue json;
  ASSERT_TRUE(JsonValue::parse("{\"format\": \"CGE project\", \"version\": 1, \"lighting\": {\"rooms\": 2},"
    " \"window\": {\"width\": 640, \"icon\": \"a.png\", \"stretch\": \"rubber\"}, \"physicsRate\": -5}", json));
  ProjectSettings settings;
  ASSERT_TRUE(settings.fromJson(json));
  EXPECT_EQ(640, settings.window.width);
  EXPECT_EQ(720, settings.window.height);
  EXPECT_EQ("disabled", settings.window.stretch);
  EXPECT_EQ(60, settings.physicsRate);
  EXPECT_FLOAT_EQ(9.8f, settings.gravity);
  settings.name = "New";
  JsonValue out = settings.toJson();
  EXPECT_EQ(2, out["lighting"]["rooms"].getInt());
  EXPECT_FALSE(settings.environment.enabled);
  EXPECT_FALSE(out.has("environment"));
  EXPECT_EQ("a.png", out["window"]["icon"].getString());
  EXPECT_FALSE(out["window"].has("baseWidth"));
  EXPECT_EQ("New", out["name"].getString());
}

// what Godot 4.8 gives for a base size of 640x360: get_visible_rect, the
// texture's size in the mode "viewport", and get_screen_transform
TEST_F(ProjectFile, FitsThePictureAsGodotDoes){
  struct Case{
    int width, height;
    const char* aspect;
    int x, y, pictureWidth, pictureHeight, viewWidth, viewHeight;
  };
  const Case cases[] = {
    {1000, 500, "ignore", 0, 0, 1000, 500, 640, 360},
    {1000, 500, "keep", 56, 0, 888, 500, 640, 360},
    {1000, 500, "keep_width", 56, 0, 888, 500, 640, 360},
    {1000, 500, "keep_height", 0, 0, 1000, 500, 720, 360},
    {1000, 500, "expand", 0, 0, 1000, 500, 720, 360},
    {700, 601, "ignore", 0, 0, 700, 601, 640, 360},
    {700, 601, "keep", 0, 104, 700, 393, 640, 360},
    {700, 601, "keep_width", 0, 0, 700, 601, 640, 549},
    {700, 601, "keep_height", 0, 104, 700, 393, 640, 360},
    {700, 601, "expand", 0, 0, 700, 601, 640, 549},
    {1280, 720, "keep", 0, 0, 1280, 720, 640, 360},
  };
  ProjectSettings::Window window;
  window.width = 640;
  window.height = 360;
  for (const Case& c : cases){
    for (const char* stretch : {"disabled", "canvas_items", "viewport"}){
      SCOPED_TRACE(std::string(stretch)+" "+c.aspect+" "+std::to_string(c.width));
      window.stretch = stretch;
      window.aspect = c.aspect;
      ProjectSettings::Picture p = window.fit(c.width, c.height);
      bool on = window.stretch != "disabled", scaled = window.stretch == "viewport";
      EXPECT_EQ(on ? c.x : 0, p.x);
      EXPECT_EQ(on ? c.y : 0, p.y);
      EXPECT_EQ(on ? c.pictureWidth : c.width, p.width);
      EXPECT_EQ(on ? c.pictureHeight : c.height, p.height);
      EXPECT_EQ(on ? c.viewWidth : c.width, p.viewWidth);
      EXPECT_EQ(on ? c.viewHeight : c.height, p.viewHeight);
      EXPECT_EQ(scaled ? p.viewWidth : p.width, p.renderWidth);
      EXPECT_EQ(scaled ? p.viewHeight : p.height, p.renderHeight);
      //the picture's corners are the view's
      EXPECT_DOUBLE_EQ(0, p.toViewX(p.x));
      EXPECT_DOUBLE_EQ(p.viewHeight, p.toViewY(p.y+p.height));
      EXPECT_DOUBLE_EQ(p.viewWidth/2.0, p.scaleX(p.width/2.0));
    }
  }
  //the base size isn't the window's
  window.baseWidth = 320;
  window.baseHeight = 180;
  EXPECT_EQ(320, window.fit(640, 360).renderWidth);
  EXPECT_EQ(0, window.fit(0, 0).width);
}

TEST_F(ProjectFile, RefusesOtherFiles){
  ProjectSettings settings;
  JsonValue json;
  std::string error;
  JsonValue::parse("{\"format\": \"CGE level\", \"version\": 3}", json);
  EXPECT_FALSE(settings.fromJson(json, &error));
  EXPECT_NE(std::string::npos, error.find("not a project file"));
  JsonValue::parse("{\"format\": \"CGE project\", \"version\": 99}", json);
  EXPECT_FALSE(settings.fromJson(json, &error));
  EXPECT_NE(std::string::npos, error.find("newer version"));
  EXPECT_FALSE(settings.load("no_such_project.json", &error));
  EXPECT_NE(std::string::npos, error.find("no_such_project.json"));
}

TEST_F(GameFiles, OpensAFolderItsProjectFileAndAZip){
  fs::path dir = makeProject("open");
  fs::path zip = makeFolder("zip")/"squares.zip";
  {
    ZipWriter writer(zip.string());
    for (const char* file : {"project.json", "levels/left.json", "levels/right.json", "models/square.glb"}){
      std::string data = readText(dir/file);
      ASSERT_TRUE(writer.addEntry(file, data.data(), data.size()));
    }
  }
  for (const fs::path& source : {dir, dir/"project.json", zip}){
    Game game;
    std::string error;
    ASSERT_TRUE(game.open(source.string(), &error)) << error;
    EXPECT_TRUE(game.hasProjectFile());
    EXPECT_EQ("Squares", game.getSettings().name);
    ASSERT_TRUE(game.start("", &error)) << error;
    EXPECT_EQ("levels/left.json", game.getLevelFile());
    EXPECT_TRUE(game.getLevel().getWarnings().empty()) << source << ": " << game.getLevel().getWarnings()[0];
    ASSERT_NE(nullptr, game.getLevel().findNode("Square"));
    //another level of it, and one that isn't there
    ASSERT_TRUE(game.start("levels/right.json", &error)) << error;
    EXPECT_FLOAT_EQ(1.5f, game.getLevel().findNode("Square")->getTrafo().getTranslation().x);
    EXPECT_FALSE(game.start("levels/none.json", &error));
    EXPECT_NE(std::string::npos, error.find("levels/none.json")) << error;
    //the one that runs goes on
    EXPECT_EQ("levels/right.json", game.getLevelFile());
  }
}

TEST_F(GameFiles, SaysWhatIsMissing){
  Game game;
  std::string error;
  EXPECT_FALSE(game.open((makeFolder("missing")/"none").string(), &error));
  EXPECT_NE(std::string::npos, error.find("none")) << error;
  //a folder without a project file can play its levels, but has no main one
  fs::path dir = makeProject("bare");
  fs::remove(dir/"project.json");
  ASSERT_TRUE(game.open(dir.string(), &error)) << error;
  EXPECT_FALSE(game.hasProjectFile());
  EXPECT_FALSE(game.start("", &error));
  EXPECT_NE(std::string::npos, error.find("project.json")) << error;
  EXPECT_TRUE(game.start("levels/left.json", &error)) << error;
  //a broken project file isn't passed over
  writeText(dir/"project.json", "{\"format\": ");
  EXPECT_FALSE(game.open(dir.string(), &error));
  EXPECT_NE(std::string::npos, error.find("project.json")) << error;
}

TEST_F(GameFiles, ItsPhysicsStepsFollowTheTimeNotTheFrames){
  Game game;
  ASSERT_TRUE(game.open(makeProject("steps").string()));
  //50 steps per second, whatever the frames
  for (double fps : {25.0, 50.0, 60.0, 144.0}){
    ASSERT_TRUE(game.start());
    EXPECT_EQ(0, game.getPhysicsSteps());
    for (int i = 0; i < (int)fps*20; ++i)
      game.advance(1/fps);
    EXPECT_EQ(1000, game.getPhysicsSteps()) << fps;
    EXPECT_NEAR(20, game.getTime(), 1e-6);
  }
  //a frame as long as a step is a step each time
  ASSERT_TRUE(game.start());
  for (int i = 1; i <= 500; ++i){
    game.advance(0.02);
    ASSERT_EQ(i, game.getPhysicsSteps());
  }
}

#ifdef CGE_TEST_WINDOW
TEST_F(GameFiles, DrawsItsLevelThroughItsCamera){
  std::unique_ptr<Gfx::RenderDevice> device = Gfx::RenderDevice::create("OpenGL");
  ASSERT_NE(nullptr, device);
  Gfx::DeviceDesc desc;
  desc.samples = 4;
  TestEnv::TestWindow window;
  if (!window.create(*device, desc))
    GTEST_SKIP() << "no window";
  if (!device->init(window.native(), desc))
    GTEST_SKIP() << "no OpenGL 3.3 core-profile driver";
  {
    Gfx::DrawContext ctx(*device);
    Game game;
    fs::path project = makeProject("draw");
    ASSERT_TRUE(game.open(project.string()));
    ASSERT_TRUE(game.createResources(ctx));
    auto isRed = [](const Image& image, int x, int y){
      return image.getPixelChannel(x, y, 0) > 200 && image.getPixelChannel(x, y, 1) < 30 && image.getPixelChannel(x, y, 2) < 30;
    };
    auto isGrey = [](const Image& image, int x, int y){
      return image.getPixelChannel(x, y, 0) == image.getPixelChannel(x, y, 1) && image.getPixelChannel(x, y, 0) > 60 && image.getPixelChannel(x, y, 0) < 90;
    };
    //larger than the window; the square's middle is 1.5 units aside at a distance of 5
    const int width = 200, height = 100;
    const int aside = (int)(1.5/(5*std::tan(3.14159265/6))*height/2);
    for (const char* level : {"levels/left.json", "levels/right.json"}){
      ASSERT_TRUE(game.start(level));
      game.advance(1.0/60);
      Image image;
      ASSERT_TRUE(device->beginFrame());
      ASSERT_TRUE(game.capture(ctx, width, height, image));
      device->endFrame();
      ASSERT_EQ(3u, image.getNumChannels());
      ASSERT_EQ(200u, image.getWidth());
      ASSERT_EQ(100u, image.getHeight());
      bool left = std::string(level) == "levels/left.json";
      EXPECT_TRUE(isRed(image, width/2-aside, height/2) == left) << level;
      EXPECT_TRUE(isRed(image, width/2+aside, height/2) != left) << level;
      EXPECT_TRUE(isGrey(image, left ? width/2+aside : width/2-aside, height/2)) << level;
      EXPECT_TRUE(isGrey(image, width/2, 2));
    }
    //the picture's top is the camera's up
    game.getLevel().findNode("Square")->setTrafo(Matrix(Matrix::Translation, Vec3f(0, 1.5f, 0)));
    Image image;
    ASSERT_TRUE(device->beginFrame());
    ASSERT_TRUE(game.capture(ctx, width, height, image));
    device->endFrame();
    EXPECT_TRUE(isRed(image, width/2, height/2-aside));
    EXPECT_TRUE(isGrey(image, width/2, height/2+aside));
    //the project's environment for a level without one
    Environment env;
    env.enabled = true;
    env.background = Environment::Background::Color;
    env.color = Color(0, 0, 1, 1);
    ProjectSettings settings = game.getSettings();
    settings.environment = env;
    std::string error;
    ASSERT_TRUE(settings.save((project/"project.json").string(), &error)) << error;
    ASSERT_TRUE(game.open(project.string(), &error)) << error;
    ASSERT_TRUE(game.start("levels/left.json"));
    EXPECT_TRUE(game.getLevel().getEnvironment() == env);
    ASSERT_TRUE(device->beginFrame());
    ASSERT_TRUE(game.capture(ctx, width, height, image));
    device->endFrame();
    EXPECT_EQ(0, image.getPixelChannel(width/2, 2, 0));
    EXPECT_EQ(255, image.getPixelChannel(width/2, 2, 2));
    EXPECT_GT(image.getPixelChannel(width/2-aside, height/2, 0), 200);
    //another shape than the base size's: black bars, and with "viewport" the base size's pixels, twice as large
    for (const char* stretch : {"canvas_items", "viewport"}){
      SCOPED_TRACE(stretch);
      settings.window.stretch = stretch;
      settings.window.aspect = "keep";
      settings.window.baseWidth = settings.window.baseHeight = 50;
      ASSERT_TRUE(settings.save((project/"project.json").string(), &error)) << error;
      ASSERT_TRUE(game.open(project.string(), &error)) << error;
      ASSERT_TRUE(game.start("levels/left.json"));
      game.getLevel().findNode("Square")->setTrafo(Matrix(Matrix::Translation, Vec3f(-1.5f, 1, 0)));
      game.advance(1.0/60);
      ASSERT_TRUE(device->beginFrame());
      ASSERT_TRUE(game.capture(ctx, width, height, image));
      device->endFrame();
      EXPECT_EQ(50, game.getInput().getViewWidth());
      auto blue = [&](int x, int y){return (int)image.getPixelChannel(x, y, 2);};
      auto red = [&](int x, int y){return (int)image.getPixelChannel(x, y, 0);};
      for (int y : {0, 50, 99}){
        EXPECT_EQ(0, blue(0, y));
        EXPECT_EQ(0, blue(49, y));
        EXPECT_EQ(0, blue(150, y));
        EXPECT_EQ(255, blue(149, y));
      }
      //left of the middle and above it
      const int up = (int)(1/(5*std::tan(3.14159265/6))*height/2);
      EXPECT_GT(red(width/2-aside, height/2-up), 200);
      EXPECT_EQ(0, red(width/2-aside, height/2+up));
      int different = 0;
      for (int y = 0; y < height; y += 2){
        for (int x = 0; x < width; x += 2)
          different += red(x, y) != red(x+1, y+1);
      }
      if (std::string(stretch) == "viewport")
        EXPECT_EQ(0, different);
      else
        EXPECT_GT(different, 0);
    }
    game.releaseResources(ctx);
    game.close();
  }
  device->shutdown();
}
#endif

namespace{

//! a program of the system, as a script line
void setScript(Process& process, const std::string& windows, const std::string& other){
#ifdef _WIN32
  process.setExecutable(std::string(getenv("SystemRoot"))+"\\System32\\cmd.exe");
  process.setArgumentList({"/d", "/c", windows});
#else
  process.setExecutable("/bin/sh");
  process.setArgumentList({"-c", other});
#endif
}

//! waits for the program's end, at most 20 seconds, and gives what it wrote
std::string finish(Process& process){
  std::string output;
  for (int i = 0; i < 2000 && process.readOutput(output); ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  for (int i = 0; i < 2000 && process.isRunning(); ++i)
    std::this_thread::sleep_for(std::chrono::milliseconds(10));
  EXPECT_FALSE(process.isRunning());
  return output;
}

}

TEST(Programs, GiveTheirOutputAndTheirExitCode){
  Process process;
  process.setCaptureOutput(true);
  setScript(process, "echo first& echo second 1>&2& exit 7", "echo first; echo second 1>&2; exit 7");
  ASSERT_TRUE(process.start());
  std::string output = finish(process);
  EXPECT_NE(std::string::npos, output.find("first")) << output;
  EXPECT_NE(std::string::npos, output.find("second")) << output;
  EXPECT_EQ(7, process.getExitCode());
  //the same one again
  setScript(process, "echo third", "echo third");
  ASSERT_TRUE(process.start());
  EXPECT_NE(std::string::npos, finish(process).find("third"));
  EXPECT_EQ(0, process.getExitCode());
}

TEST(Programs, AreStoppedWhileTheyRun){
  Process process;
  process.setCaptureOutput(true);
  EXPECT_FALSE(process.isRunning());
  process.stop();
#ifdef _WIN32
  process.setExecutable(std::string(getenv("SystemRoot"))+"\\System32\\ping.exe");
  process.setArgumentList({"-n", "60", "127.0.0.1"});
#else
  process.setExecutable("/bin/sleep");
  process.setArgumentList({"60"});
#endif
  ASSERT_TRUE(process.start());
  EXPECT_TRUE(process.isRunning());
  auto before = std::chrono::steady_clock::now();
  process.stop();
  EXPECT_FALSE(process.isRunning());
  EXPECT_LT(std::chrono::steady_clock::now()-before, std::chrono::seconds(20));
  EXPECT_EQ(-1, process.getExitCode());
}

TEST(Programs, SayIfTheyCantBeStarted){
  Process process;
  process.setCaptureOutput(true);
  process.setExecutable((fs::temp_directory_path()/"cge_no_such_program").string());
  process.setArgumentList({"a b"});
  EXPECT_FALSE(process.start());
  EXPECT_FALSE(process.isRunning());
}

namespace{

//! an importer that writes the files it is told to
class TestImporter : public Importer{
public:
  std::string getName() const override {return "Test";}
  std::string getSourceDescription() const override {return "";}
  bool canImport(const std::string& source) const override {return true;}
  bool scan(const std::string&, ImportContents&, std::string&, ImportProgress*) override {return true;}
  bool run(const std::string& source, const std::string& target, const ImportOptions&, ImportReport& report, std::string&, ImportProgress*) override{
    report = ImportReport();
    for (const std::string& file : files){
      writeText(fs::path(target)/file, "from "+source);
      report.files.push_back(file);
    }
    report.errors = errors;
    report.cancelled = cancelled;
    return true;
  }
  bool readSettings(const std::string&, ProjectSettings& out, std::vector<std::string>&) override{
    out = settings;
    return true;
  }

  std::vector<std::string> files;
  std::vector<std::string> errors;
  bool cancelled = false;
  ProjectSettings settings;
};

InputAction keyAction(const std::string& name, const std::string& key){
  InputAction action;
  action.name = name;
  action.keys = {key};
  return action;
}

//! two sources imported into one folder of a game
struct TwoImports{
  explicit TwoImports(const std::string& name) : game(makeFolder(name)), target(game/"imported"){
    first.files = {"props/rock.gltf", "props/old/tree.gltf", "main.json"};
    first.settings.name = "First";
    first.settings.mainLevel = "main.json";
    first.settings.window.width = 800;
    first.settings.actions = {keyAction("walk", "W"), keyAction("jump", "Space")};
    second.files = {"props/chair.gltf", "other.json"};
    second.settings.name = "Second";
    second.settings.mainLevel = "other.json";
    second.settings.window.width = 1000;
    second.settings.actions = {keyAction("jump", "J"), keyAction("sit", "C")};
    options.assetFolder = "imported";
  }
  bool import(TestImporter& importer, const std::string& source){
    return importInto(importer, (game/source).string(), target.string(), options, report, error);
  }
  ProjectSettings project(){
    ProjectSettings settings;
    std::string reason;
    EXPECT_TRUE(settings.load((game/"project.json").string(), &reason)) << reason;
    return settings;
  }
  fs::path game;
  fs::path target;
  TestImporter first;
  TestImporter second;
  ImportOptions options;
  ImportReport report;
  std::string error;
};

}

TEST_F(ImportInto, RemovesOnlyWhatTheSameImportWrote){
  TwoImports two("two");
  ASSERT_TRUE(two.import(two.first, "a")) << two.error;
  ASSERT_TRUE(two.import(two.second, "b")) << two.error;
  EXPECT_TRUE(two.report.removed.empty());
  writeText(two.target/"props/hand.gltf", "by hand");
  writeText(two.target/"main.lua", "by hand");
  writeText(two.target/"props/rock.gltf", "changed since");

  //the first again, with fewer models
  two.first.files = {"props/rock.gltf", "main.json"};
  ASSERT_TRUE(two.import(two.first, "a")) << two.error;
  EXPECT_EQ(std::vector<std::string>{"props/old/tree.gltf"}, two.report.removed);
  EXPECT_FALSE(fs::exists(two.target/"props/old"));
  EXPECT_NE("changed since", readText(two.target/"props/rock.gltf"));
  EXPECT_TRUE(fs::exists(two.target/"props/chair.gltf"));
  EXPECT_TRUE(fs::exists(two.target/"other.json"));
  EXPECT_EQ("by hand", readText(two.target/"props/hand.gltf"));
  EXPECT_EQ("by hand", readText(two.target/"main.lua"));

  JsonValue record = readJson(two.game/"imports.json");
  ASSERT_EQ(2u, record["imports"].size());
  EXPECT_EQ("Test", record["imports"][0]["importer"].getString());
  EXPECT_EQ("imported", record["imports"][0]["target"].getString());
  EXPECT_EQ(2u, record["imports"][0]["files"].size());
  EXPECT_EQ("imported/main.json", record["imports"][0]["files"][0].getString());
}

TEST_F(ImportInto, KeepsFilesThatAnotherImportWroteToo){
  TwoImports two("shared");
  two.second.files.push_back("props/rock.gltf");
  ASSERT_TRUE(two.import(two.first, "a"));
  ASSERT_TRUE(two.import(two.second, "b"));
  EXPECT_FALSE(two.report.notes.empty());
  two.first.files = {"main.json"};
  ASSERT_TRUE(two.import(two.first, "a"));
  EXPECT_TRUE(fs::exists(two.target/"props/rock.gltf"));
  EXPECT_FALSE(fs::exists(two.target/"props/old/tree.gltf"));
}

TEST_F(ImportInto, RemovesNothingIfItIsntComplete){
  TwoImports two("incomplete");
  ASSERT_TRUE(two.import(two.first, "a"));
  std::vector<std::string> all = two.first.files;
  two.first.files = {"main.json"};
  two.first.errors = {"rock: can't be read"};
  ASSERT_TRUE(two.import(two.first, "a"));
  EXPECT_TRUE(fs::exists(two.target/"props/rock.gltf"));
  two.first.errors.clear();
  two.first.cancelled = true;
  ASSERT_TRUE(two.import(two.first, "a"));
  EXPECT_TRUE(fs::exists(two.target/"props/rock.gltf"));
  //they are still the import's: the next complete one removes them
  two.first.cancelled = false;
  ASSERT_TRUE(two.import(two.first, "a"));
  EXPECT_FALSE(fs::exists(two.target/"props/rock.gltf"));
}

TEST_F(ImportInto, NeverRemovesOutsideTheGamesFolder){
  TwoImports two("outside");
  ASSERT_TRUE(two.import(two.first, "a"));
  fs::path outside = two.game.parent_path()/"outside.txt";
  writeText(outside, "not the game's");
  std::string text = readText(two.game/"imports.json");
  std::string old = "imported/props/rock.gltf";
  for (const std::string& path : {std::string("../outside.txt"), std::string("imported/../../outside.txt"), outside.generic_string()}){
    std::string changed = text;
    changed.replace(changed.find(old), old.size(), path);
    writeText(two.game/"imports.json", changed);
    ASSERT_TRUE(two.import(two.first, "a")) << two.error;
    EXPECT_TRUE(fs::exists(outside)) << path;
  }
}

TEST_F(ImportInto, SetsInTheProjectFileOnlyWhatIsItsOwn){
  TwoImports two("project");
  ASSERT_TRUE(two.import(two.first, "a"));
  EXPECT_EQ("First", two.project().name);
  EXPECT_EQ("imported/main.json", two.project().mainLevel);
  EXPECT_EQ(800, two.project().window.width);

  //the second one adds what isn't there
  ASSERT_TRUE(two.import(two.second, "b"));
  ProjectSettings project = two.project();
  EXPECT_EQ("First", project.name);
  EXPECT_EQ("imported/main.json", project.mainLevel);
  EXPECT_EQ(800, project.window.width);
  ASSERT_EQ(3u, project.actions.size());
  EXPECT_EQ("Space", project.findAction("jump")->keys[0]);
  EXPECT_EQ("C", project.findAction("sit")->keys[0]);

  //by hand: a changed action, a new one, another height
  project.actions[0].keys = {"Up"};
  project.actions.push_back(keyAction("wave", "V"));
  project.window.height = 333;
  ASSERT_TRUE(project.save((two.game/"project.json").string()));

  //the first one again: its settings are other ones, and it has no jump any more
  two.first.settings.window.width = 900;
  two.first.settings.window.height = 555;
  two.first.settings.actions = {keyAction("walk", "Z"), keyAction("run", "Shift")};
  ASSERT_TRUE(two.import(two.first, "a"));
  project = two.project();
  EXPECT_EQ(900, project.window.width);
  EXPECT_EQ(333, project.window.height);
  EXPECT_EQ("Up", project.findAction("walk")->keys[0]);
  EXPECT_EQ("Shift", project.findAction("run")->keys[0]);
  EXPECT_EQ(nullptr, project.findAction("jump"));
  EXPECT_NE(nullptr, project.findAction("sit"));
  EXPECT_NE(nullptr, project.findAction("wave"));
}

TEST_F(ImportInto, LeavesBrokenFilesAlone){
  TwoImports two("broken");
  writeText(two.game/"imports.json", "{\"format\"");
  EXPECT_FALSE(two.import(two.first, "a"));
  EXPECT_FALSE(fs::exists(two.target/"main.json"));
  EXPECT_EQ("{\"format\"", readText(two.game/"imports.json"));
  fs::remove(two.game/"imports.json");
  writeText(two.game/"project.json", "{\"format\"");
  ASSERT_TRUE(two.import(two.first, "a")) << two.error;
  EXPECT_FALSE(two.report.errors.empty());
  EXPECT_EQ("", two.report.projectFile);
  EXPECT_EQ("{\"format\"", readText(two.game/"project.json"));
}

//! project.godot's settings, through the importer that is found for it
TEST_F(ImportInto, TakesTheSettingsOfAGodotProject){
  fs::path source = makeFolder("godot");
  writeText(source/"project.godot",
    "config_version=5\n\n[application]\n\nconfig/name=\"Lantern\"\nrun/main_scene=\"uid://start\"\n\n"
    "[display]\n\nwindow/size/viewport_width=1920\nwindow/size/viewport_height=1080\nwindow/size/mode=3\nwindow/stretch/mode=\"canvas_items\"\n\n"
    "[input]\n\n"
    "forward={\n\"deadzone\": 0.2,\n\"events\": ["
    "Object(InputEventKey,\"keycode\":0,\"physical_keycode\":87,\"unicode\":119,\"script\":null)\n, "
    "Object(InputEventKey,\"keycode\":4194320,\"physical_keycode\":0,\"script\":null)\n, "
    "Object(InputEventJoypadMotion,\"axis\":1,\"axis_value\":-1.0,\"script\":null)\n]\n}\n"
    "act={\n\"deadzone\": 0.5,\n\"events\": ["
    "Object(InputEventMouseButton,\"button_index\":1,\"script\":null)\n, "
    "Object(InputEventJoypadButton,\"button_index\":2,\"script\":null)\n, "
    "Object(InputEventKey,\"keycode\":4194335,\"ctrl_pressed\":true,\"script\":null)\n, "
    "Object(InputEventKey,\"keycode\":4194325,\"script\":null)\n, "
    "Object(InputEventKey,\"keycode\":4194438,\"script\":null)\n, "
    "Object(InputEventMIDI,\"channel\":0,\"script\":null)\n]\n}\n\n"
    "[physics]\n\ncommon/physics_ticks_per_second=30\n3d/default_gravity=3.7\n\n"
    "[rendering]\n\nenvironment/defaults/default_environment=\"res://default_env.tres\"\n");
  writeText(source/"default_env.tres",
    "[gd_resource type=\"Environment\" load_steps=3 format=3]\n\n"
    "[sub_resource type=\"ProceduralSkyMaterial\" id=\"1\"]\nsky_top_color = Color(0.1, 0.2, 0.3, 1)\n\n"
    "[sub_resource type=\"Sky\" id=\"2\"]\nsky_material = SubResource(\"1\")\n\n"
    "[resource]\nbackground_mode = 2\nsky = SubResource(\"2\")\ntonemap_mode = 3\n");
  writeText(source/"levels/start.tscn",
    "[gd_scene format=3 uid=\"uid://start\"]\n\n[node name=\"Start\" type=\"Node3D\"]\n\n[node name=\"Eye\" type=\"Camera3D\" parent=\".\"]\n");
  fs::path game = makeFolder("game");
  ImportOptions options;
  options.assetFolder = "imported/lantern";
  ImportReport report;
  std::string error;
  Importer* importer = findImporter((source/"project.godot").string());
  ASSERT_NE(nullptr, importer);
  ASSERT_TRUE(importInto(*importer, (source/"project.godot").string(), (game/"imported/lantern").string(), options, report, error)) << error;
  ASSERT_FALSE(report.projectFile.empty());
  ProjectSettings settings;
  ASSERT_TRUE(settings.load((game/"project.json").string(), &error)) << error;
  EXPECT_EQ("Lantern", settings.name);
  EXPECT_EQ("imported/lantern/levels/start.json", settings.mainLevel);
  EXPECT_EQ(1920, settings.window.width);
  EXPECT_EQ(1080, settings.window.height);
  EXPECT_TRUE(settings.window.fullscreen);
  EXPECT_EQ("canvas_items", settings.window.stretch);
  EXPECT_EQ("keep", settings.window.aspect);
  EXPECT_EQ(30, settings.physicsRate);
  EXPECT_FLOAT_EQ(3.7f, settings.gravity);
  EXPECT_TRUE(settings.environment.enabled);
  EXPECT_EQ(Environment::Background::Sky, settings.environment.background);
  EXPECT_NEAR(0.2f, settings.environment.sky.top.g, 1e-6f);
  EXPECT_FLOAT_EQ(1, settings.environment.skyShare);
  EXPECT_EQ(Environment::ToneMapping::Aces, settings.environment.toneMapping);
  ASSERT_EQ(2u, settings.actions.size());
  const InputAction& forward = settings.actions[0];
  EXPECT_EQ("forward", forward.name);
  EXPECT_EQ(0.2, forward.deadzone);
  EXPECT_EQ(std::vector<std::string>{"W"}, forward.physicalKeys);
  EXPECT_EQ(std::vector<std::string>{"Up"}, forward.keys);
  EXPECT_EQ(std::vector<std::string>{"LeftY-"}, forward.gamepad);
  const InputAction& act = settings.actions[1];
  EXPECT_EQ((std::vector<std::string>{"F4", "Shift", "Keypad0"}), act.keys);
  EXPECT_EQ(std::vector<std::string>{"Left"}, act.mouse);
  EXPECT_EQ(std::vector<std::string>{"X"}, act.gamepad);
  //the MIDI event and the Ctrl key are told
  std::string notes;
  for (const std::string& note : report.notes)
    notes += note+"\n";
  EXPECT_NE(std::string::npos, notes.find("InputEventMIDI")) << notes;
  EXPECT_NE(std::string::npos, notes.find("modifier")) << notes;

  //the game runs, and the folder as the source is the same import
  Game run;
  ASSERT_TRUE(run.open(game.string(), &error)) << error;
  EXPECT_TRUE(run.start("", &error)) << error;
  run.close();
  ASSERT_TRUE(importInto(*importer, source.string(), (game/"imported/lantern").string(), options, report, error)) << error;
  EXPECT_EQ(1u, readJson(game/"imports.json")["imports"].size());
}
