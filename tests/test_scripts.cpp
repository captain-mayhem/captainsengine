// The Lua scripts of a running game (GameScripts, through Game): the
// functions they define and their order, the exported values, errors, a
// node's place and turn, vectors, input, timers, signals, nodes made and
// freed, changing the level; and GameInput. Without a window.

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <audio/audio.h>
#include <game/game.h>
#include <mesh/mesh.h>
#include <mesh/model.h>
#include <mesh/modelfile.h>
#include <platform/assets.h>
#include <renderer/material.h>
#include <renderer/scenenode.h>

#include "testenv.h"

using namespace CGE;
namespace fs = std::filesystem;

namespace{

//! a project in a folder of its own, whose main level has the nodes a test gives
class Scripts : public ::testing::Test{
protected:
  void SetUp() override{
    mRoot = Assets::getRoot();
#ifdef _WIN32
    std::string id = std::to_string(GetCurrentProcessId());
#else
    std::string id = std::to_string(getpid());
#endif
    mDir = fs::temp_directory_path()/("cge_test_scripts_"+id);
    fs::remove_all(mDir);
    write("project.json", "{\"format\": \"CGE project\", \"version\": 1, \"mainLevel\": \"main.json\", \"physicsRate\": 50, \"input\": {"
      "\"left\": {\"physicalKeys\": [\"A\"]}, \"right\": {\"physicalKeys\": [\"D\"], \"keys\": [\"Right\"]},"
      "\"forward\": {\"physicalKeys\": [\"W\"]}, \"back\": {\"physicalKeys\": [\"S\"]},"
      "\"jump\": {\"keys\": [\"Space\"], \"mouse\": [\"Right\"]}}}");
    mGame.setRandomSeed(1);
    mGame.setOutput([this](GameScripts::Message kind, const std::string& text){
      (kind == GameScripts::Message::Print ? mPrinted : kind == GameScripts::Message::Warning ? mWarnings : mErrors) += text+"\n";
    });
  }

  void TearDown() override{
    mGame.close();
    EXPECT_EQ(mRoot, Assets::getRoot());
    std::error_code ec;
    fs::remove_all(mDir, ec);
  }

  void write(const std::string& file, const std::string& text){
    fs::create_directories((mDir/file).parent_path());
    std::ofstream out(mDir/file, std::ios::binary);
    out << text;
  }

  static std::string levelText(const std::string& nodes, const std::string& script = ""){
    return "{\"format\": \"CGE level\", \"version\": 3, \"script\": \""+script+"\", \"nodes\": ["+nodes+"]}";
  }

  //! a node with a script; more: further members, e.g. its children
  static std::string node(const std::string& name, const std::string& script = "", const std::string& more = ""){
    return "{\"name\": \""+name+"\", \"type\": \"empty\", \"script\": \""+script+"\""+(more.empty() ? "" : ", "+more)+"}";
  }

  //! starts the project with these nodes in its main level
  void start(const std::string& nodes, const std::string& levelScript = ""){
    write("main.json", levelText(nodes, levelScript));
    std::string error;
    ASSERT_TRUE(mGame.open(mDir.string(), &error)) << error;
    ASSERT_TRUE(mGame.start("", &error)) << error;
  }

  //! runs a script as the one node's, "Box" with the child "Head", and gives what it printed
  std::string run(const std::string& script){
    write("test.lua", script);
    start(node("Box", "test.lua", "\"children\": ["+node("Head")+"]"));
    return mPrinted;
  }

  void key(const std::string& name, bool pressed) {mGame.getInput().key(name, name, pressed);}

  //! what was printed since the last call
  std::string printed(){
    std::string text;
    text.swap(mPrinted);
    return text;
  }

  Game mGame;
  fs::path mDir;
  std::string mRoot;
  std::string mPrinted;
  std::string mWarnings;
  std::string mErrors;
};

}

TEST_F(Scripts, AreCalledInGodotsOrder){
  write("a.lua", "function ready(self) print('ready', self.name) end\n"
    "function physicsProcess(self, dt) print('physics', self.name, dt) end\n"
    "function process(self, dt) print('process', self.name, dt) end\n"
    "function input(self, event) print('input', self.name, event.key) end\n"
    "function unhandledKeyInput(self, event) print('key', self.name) end\n"
    "function unhandledInput(self, event) print('unhandled', self.name) end\n");
  write("level.lua", "function ready(self) print('ready level', self == level) end\nfunction process(self) print('process level') end\n");
  start(node("Top", "a.lua", "\"children\": ["+node("First", "a.lua")+", "+node("Second", "a.lua")+"]"), "level.lua");
  EXPECT_EQ("ready\tFirst\nready\tSecond\nready\tTop\nready level\ttrue\n", printed());
  mGame.advance(0.02);
  EXPECT_EQ("physics\tTop\t0.02\nphysics\tFirst\t0.02\nphysics\tSecond\t0.02\n"
    "process level\nprocess\tTop\t0.02\nprocess\tFirst\t0.02\nprocess\tSecond\t0.02\n", printed());
  //the input comes before the steps, for the lowest nodes first
  key("E", true);
  mGame.advance(0.001);
  EXPECT_EQ("input\tSecond\tE\ninput\tFirst\tE\ninput\tTop\tE\nkey\tSecond\nkey\tFirst\nkey\tTop\n"
    "unhandled\tSecond\nunhandled\tFirst\nunhandled\tTop\nprocess level\nprocess\tTop\t0.001\nprocess\tFirst\t0.001\nprocess\tSecond\t0.001\n", printed());
  EXPECT_EQ("", mErrors);
  EXPECT_EQ("", mWarnings);
}

TEST_F(Scripts, AHandledEventGoesNoFurther){
  write("a.lua", "function input(self, event) print(self.name) if self.name == 'B' then event:setHandled() end end\n"
    "function unhandledKeyInput(self, event) print('unhandled') end\n");
  start(node("A", "a.lua")+", "+node("B", "a.lua")+", "+node("C", "a.lua"));
  key("E", true);
  mGame.advance(0.001);
  EXPECT_EQ("C\nB\n", printed());
  EXPECT_EQ("", mErrors);
}

TEST_F(Scripts, EachNodeHasItsOwnGlobalsAndFields){
  write("a.lua", "local count = 0\nshared = (shared or 0)+1\n"
    "function ready(self) self.life = 3 end\n"
    "function hit(self, by) count = count+1 self.life = self.life-by print(self.name, count, self.life, shared) end\n");
  write("b.lua", "function ready(self)\n  local a = level:get('A')\n  a:hit(1)\n  a:hit(1)\n  self:getParent():get('B'):hit(2)\n"
    "  print(a.life, a.count, shared, a == level:get('/A'))\nend\n");
  start(node("A", "a.lua")+", "+node("B", "a.lua")+", "+node("C", "b.lua"));
  EXPECT_EQ("A\t1\t2\t1\nA\t2\t1\t1\nB\t1\t1\t1\n1\tnil\tnil\ttrue\n", printed());
  EXPECT_EQ("", mErrors);
}

TEST_F(Scripts, ExportedValuesComeFromTheNodesProperties){
  write("a.lua", "export = {speed = 3.0, title = 'none', on = false, way = Vec3(1, 2, 3), bad = 7, left = 5}\n"
    "function ready(self) print(self.speed, self.title, self.on, self.way, self.bad, self.left, self.other, self.word, self.missing) self.speed = 9 print(self.speed) end\n");
  start(node("A", "a.lua", "\"properties\": {\"speed\": \"4.5\", \"title\": \"12\", \"on\": \"true\", \"way\": \"4 5 6.5\", \"bad\": \"fast\", \"other\": \"0.25\", \"word\": \"red door\"}"));
  EXPECT_EQ("4.5\t12\ttrue\t(4, 5, 6.5)\t7\t5\t0.25\tred door\tnil\n9\n", printed());
  EXPECT_EQ("a.lua: the property bad of \"A\" can't be \"fast\": the script's own value is taken\n", mWarnings);
  EXPECT_EQ("", mErrors);
}

TEST_F(Scripts, AFailingFunctionIsReportedOnceAndTheGameGoesOn){
  write("folder/a.lua", "function process(self, dt)\n  print(self.name)\n  local x = nil\n  x.y = 1\nend\nfunction physicsProcess(self) print('physics') end\n");
  write("b.lua", "function process(self) self:get('Nowhere') end\n");
  start(node("A", "folder/a.lua")+", "+node("B", "b.lua"));
  mGame.advance(0.02);
  mGame.advance(0.02);
  EXPECT_EQ("physics\nA\nphysics\n", printed());
  EXPECT_EQ("folder/a.lua:4: attempt to index a nil value (local 'x') (in process of \"A\", which isn't called any more)\n"
    "b.lua:1: there is no node \"Nowhere\" from B (in process of \"B\", which isn't called any more)\n", mErrors);
}

TEST_F(Scripts, AFileThatCantBeReadIsReportedWithItsLine){
  std::string longPath = "a/folder/with/a/rather/long/name/that/lua/would/shorten/in/its/messages/broken.lua";
  write(longPath, "local a = 1\nfunction ready(self\nend\n");
  std::string longToo = "a/folder/with/a/rather/long/name/that/lua/would/shorten/in/its/messages/fails.lua";
  write(longToo, "function ready(self)\n  error('oh')\nend\n");
  write("module.lua", "\xEF\xBB\xBFreturn {}\n");
  start(node("A", longPath)+", "+node("B", longPath)+", "+node("C", longToo)+", "+node("D", "missing.lua")+", "+node("E", "print('source')")+", "+node("F", "module.lua"));
  EXPECT_EQ(0u, mErrors.find(longPath+":3: ")) << mErrors;
  //once, though two nodes have it
  EXPECT_EQ(std::string::npos, mErrors.find(longPath, 1)) << mErrors;
  EXPECT_NE(std::string::npos, mErrors.find("\n"+longToo+":2: oh (in ready of \"C\"")) << mErrors;
  EXPECT_EQ("the script of \"D\" isn't there: missing.lua\nthe script of \"E\" isn't the path of a .lua file: it isn't run\n", mWarnings);
}

TEST_F(Scripts, ANodeMovesAndTurns){
  std::string out = run(
    "function ready(self)\n"
    "  self.position = Vec3(1, 2, 3)\n"
    "  self.position.y = self.position.y+1\n"
    "  print(self.position)\n"
    "  self.scale = Vec3(2, 2, 2)\n"
    "  self:rotateY(math.pi/2)\n"
    "  local v = self.transform*Vec3(0, 0, 1)\n"
    "  print(v:isEqualApprox(Vec3(3, 3, 3)), self.scale:isEqualApprox(Vec3(2, 2, 2)), self.rotationDegrees:isEqualApprox(Vec3(0, 90, 0)))\n"
    "  local head = self:get('Head')\n"
    "  head.position = Vec3(0, 1, 0)\n"
    "  print(head.globalPosition:isEqualApprox(Vec3(1, 5, 3)))\n"
    "  head.globalPosition = Vec3(1, 3, 3)\n"
    "  print(head.position:length() < 1e-5)\n"
    "  head:rotateX(math.rad(89))\n"
    "  head:rotateX(math.rad(3))\n"
    "  local before = head.rotationDegrees.x\n"
    "  head.rotationDegrees.x = math.clamp(head.rotationDegrees.x, -90, 90)\n"
    "  print(math.abs(before-92) < 0.01, math.abs(head.rotationDegrees.x-90) < 0.05)\n"
    "  self:lookAt(self.position+Vec3(5, 0, 0))\n"
    "  print((-self.globalBasis.z):isEqualApprox(Vec3(2, 0, 0)))\n"
    "  print(self:toLocal(self:toGlobal(Vec3(1, 2, 3))):isEqualApprox(Vec3(1, 2, 3)))\n"
    "  self.name = 'Crate'\n"
    "  print(self, head:getParent() == self, #self:getChildren(), self:has('Head'), self:has('Foot'), level:find('Head') == head)\n"
    "end\n");
  EXPECT_EQ("", mErrors);
  EXPECT_EQ("(1, 3, 3)\ntrue\ttrue\ttrue\ntrue\ntrue\ntrue\ttrue\ntrue\ntrue\nNode(Crate)\ttrue\t1\ttrue\tfalse\ttrue\n", out);
  Vec3f place = mGame.getLevel().findNode("Crate")->getTrafo().getTranslation();
  EXPECT_NEAR(1, place.x, 1e-5);
  EXPECT_NEAR(3, place.y, 1e-5);
}

TEST_F(Scripts, AngleOrderIsGodots){
  //from Godot: Basis.from_euler(Vector3(0.3, -1.1, 0.7)) * Vector3(1, 2, 3), y times x times z
  std::string out = run(
    "function ready(self)\n"
    "  local e = Vec3(0.3, -1.1, 0.7)\n"
    "  local b = Basis(Vec3(0, 1, 0), e.y)*Basis(Vec3(1, 0, 0), e.x)*Basis(Vec3(0, 0, 1), e.z)\n"
    "  local v = Vec3(1, 2, 3)\n"
    "  print((Basis.fromEuler(e)*v):isEqualApprox(b*v), b:getEuler():isEqualApprox(e))\n"
    "  self.rotation = e\n"
    "  print(self.rotation:isEqualApprox(e), (self.basis*v):isEqualApprox(b*v))\n"
    "  print((b:inverse()*(b*v)):isEqualApprox(v))\n"
    "  local mirrored = Basis(Vec3(-2, 0, 0), Vec3(0, 3, 0), Vec3(0, 0, 4))\n"
    "  self.basis = mirrored\n"
    "  self.rotation = self.rotation\n"
    "  print((self.basis*v):isEqualApprox(mirrored*v))\n"
    "end\n");
  EXPECT_EQ("", mErrors);
  EXPECT_EQ("true\ttrue\ntrue\ttrue\ntrue\ntrue\n", out);
}

TEST_F(Scripts, VectorsReckonAndKnowWhoseTheyAre){
  std::string out = run(
    "function ready(self)\n"
    "  local a, b = Vec3(1, 2, 3), Vec3(4, 5, 6)\n"
    "  print(a+b, b-a, a*2, 2*a, a*b, b/2, -a, a == Vec3(1, 2, 3), a == b)\n"
    "  print(a:dot(b), a:cross(b), Vec3(3, 4, 0):length(), Vec3(0, 5, 0):normalized(), a:lerp(b, 0.5), a:distanceTo(a))\n"
    "  print(Vec2(3, 4):length(), Vec2(1, 2)+Vec2(1, 1), Vec2(2, 0):cross(Vec2(0, 3)), Vec3(0, 0, 0):moveToward(Vec3(10, 0, 0), 4))\n"
    //a field's vector is its own; a copy too; one read from the node is the node's
    "  self.velocity = Vec3()\n"
    "  self.velocity.y = 4\n"
    "  self.start = self.position\n"
    "  self.start.x = 7\n"
    "  local copy = Vec3(self.position)\n"
    "  copy.x = 8\n"
    "  print(self.velocity, self.position, self.start)\n"
    "  local own = self.position\n"
    "  own.x = 9\n"
    "  print(self.position)\n"
    "  print(select(2, pcall(function() self.basis.x.y = 1 end)))\n"
    "  print(select(2, pcall(function() self.basis.x = a end)))\n"
    "  print(select(2, pcall(function() a.w = 1 end)))\n"
    "  print(math.clamp(5, 1, 3), math.lerp(0, 10, 0.25), math.moveToward(0, 10, 3))\n"
    "end\n");
  EXPECT_EQ("", mErrors);
  EXPECT_EQ("(5, 7, 9)\t(3, 3, 3)\t(2, 4, 6)\t(2, 4, 6)\t(4, 10, 18)\t(2, 2.5, 3)\t(-1, -2, -3)\ttrue\tfalse\n"
    "32.0\t(-3, 6, -3)\t5.0\t(0, 1, 0)\t(2.5, 3.5, 4.5)\t0.0\n"
    "5.0\t(2, 3)\t6.0\t(4, 0, 0)\n"
    "(0, 4, 0)\t(0, 0, 0)\t(7, 0, 0)\n"
    "(9, 0, 0)\n"
    "test.lua:16: this vector is a part of a Basis or Transform, which can't be changed in part: change a copy (Vec3(v)) and make a new one\n"
    "test.lua:17: a Basis can't be changed in part: make a new one\n"
    "test.lua:18: a Vec3 has no \"w\"\n"
    "3\t2.5\t3.0\n", out);
}

TEST_F(Scripts, AskForTheProjectsActions){
  run("function physicsProcess(self)\n"
    "  print('p', Input.isActionPressed('jump'), Input.isActionJustPressed('jump'), Input.isActionJustReleased('jump'))\nend\n"
    "function process(self)\n"
    "  print('f', Input.isActionPressed('jump'), Input.isActionJustPressed('jump'), Input.isActionJustReleased('jump'))\n"
    "  local v = Input.getVector('left', 'right', 'forward', 'back')\n"
    "  if v ~= Vec2(0, 0) then print(v, Input.getAxis('left', 'right'), Input.isKeyPressed('W'), Input.isPhysicalKeyPressed('D')) end\nend\n");
  //a key tapped before a frame without a physics step isn't lost for the physics
  key("Space", true);
  key("Space", false);
  mGame.advance(0.001);
  EXPECT_EQ("f\tfalse\ttrue\ttrue\n", printed());
  mGame.advance(0.04);
  EXPECT_EQ("p\tfalse\ttrue\ttrue\np\tfalse\tfalse\tfalse\nf\tfalse\tfalse\tfalse\n", printed());
  //held, repeated by the keyboard, and with the action's other button
  key("Space", true);
  mGame.advance(0.001);
  key("Space", true);
  mGame.getInput().mouseButton("Right", true, 5, 6);
  mGame.advance(0.001);
  key("Space", false);
  mGame.advance(0.001);
  mGame.getInput().mouseButton("Right", false, 5, 6);
  mGame.advance(0.001);
  EXPECT_EQ("f\ttrue\ttrue\tfalse\nf\ttrue\tfalse\tfalse\nf\ttrue\tfalse\tfalse\nf\tfalse\tfalse\ttrue\n", printed());
  key("D", true);
  key("W", true);
  mGame.advance(0.001);
  EXPECT_EQ("f\tfalse\tfalse\tfalse\n(0.707107, -0.707107)\t1.0\ttrue\ttrue\n", printed());
  //the window loses the focus
  mGame.getInput().releaseAll();
  mGame.advance(0.001);
  EXPECT_EQ("f\tfalse\tfalse\tfalse\n", printed());
  EXPECT_EQ("", mErrors);
}

TEST_F(Scripts, GetTheMouseAndSetItsMode){
  run("function ready(self) Input.setMouseMode('captured') print(Input.getMouseMode()) end\n"
    "function input(self, event)\n"
    "  if event.type == 'mouseMotion' then print(event.relative, event.position)\n"
    "  else print(event.type, event.button, event.pressed, event:isActionPressed('jump')) end\nend\n"
    "function unhandledKeyInput(self, event)\n"
    "  if event:isActionPressed('ui_cancel') then Input.setMouseMode('visible') end\nend\n");
  EXPECT_EQ("captured\n", printed());
  EXPECT_EQ(GameInput::MouseMode::Captured, mGame.getInput().getMouseMode());
  //motions in a row are one
  mGame.getInput().mouseMotion(10, 10, 2, 3);
  mGame.getInput().mouseMotion(11, 9, 1, -1);
  mGame.getInput().mouseButton("Right", true, 11, 9);
  mGame.getInput().mouseWheel(true, 11, 9);
  mGame.advance(0.001);
  EXPECT_EQ("(3, 2)\t(11, 9)\nmouseButton\tRight\ttrue\ttrue\nmouseButton\tWheelUp\ttrue\tfalse\nmouseButton\tWheelUp\tfalse\tfalse\n", printed());
  key("Escape", true);
  mGame.advance(0.001);
  EXPECT_EQ(GameInput::MouseMode::Visible, mGame.getInput().getMouseMode());
  EXPECT_EQ("", mErrors);
}

TEST_F(Scripts, AnUnknownActionIsAnError){
  run("function ready(self) Input.isActionPressed('jmup') end\n");
  EXPECT_EQ("test.lua:1: the project has no input action \"jmup\" (in ready of \"Box\", which isn't called any more)\n", mErrors);
}

TEST_F(Scripts, TimersRunByTheGamesTime){
  run("function ready(self)\n"
    "  Timer.after(0.25, function() print('after', Game.getTime()) Timer.after(0, function() print('nested') end) end)\n"
    "  local count = 0\n"
    "  local t\n"
    "  t = Timer.every(0.1, function() count = count+1 print('every', count) if count == 4 then t:stop() end end)\n"
    "  local stopped = Timer.after(0.1, function() print('never') end)\n"
    "  stopped:stop()\n"
    "end\n");
  mGame.advance(0.05);
  EXPECT_EQ("", printed());
  mGame.advance(0.2);
  EXPECT_EQ("every\t1\nevery\t2\nafter\t0.25\n", printed());
  mGame.advance(0.5);
  EXPECT_EQ("nested\nevery\t3\nevery\t4\n", printed());
  mGame.advance(0.5);
  EXPECT_EQ("", printed());
  EXPECT_EQ("", mErrors);
}

TEST_F(Scripts, SignalsCallWhatIsConnected){
  write("door.lua", "function ready(self)\n  level:get('Lever'):connect('pulled', function(how, far) print('door', how, far) end)\nend\n");
  write("bad.lua", "function ready(self)\n  level:get('Lever'):connect('pulled', function() error('stuck') end)\nend\n");
  write("lever.lua", "function pull(self) self:emit('pulled', 'hard', 3) self:emit('nobody') end\n");
  start(node("Door", "door.lua")+", "+node("Bad", "bad.lua")+", "+node("Lever", "lever.lua")+", "+node("User", "user.lua"));
  EXPECT_EQ("the script of \"User\" isn't there: user.lua\n", mWarnings);
  write("user.lua", "function ready(self)\n  local lever = level:get('Lever')\n  local f = function() print('mine') end\n"
    "  lever:connect('pulled', f)\n  lever:pull()\n  lever:disconnect('pulled', f)\n  level:get('Door'):queueFree()\nend\n"
    "function process(self) level:get('Lever'):pull() end\n");
  ASSERT_TRUE(mGame.start());
  EXPECT_EQ("door\thard\t3\nmine\n", printed());
  EXPECT_EQ("bad.lua:2: stuck (in a connected function of \"Bad\", which isn't called any more)\n", mErrors);
  //the freed door's connection went with it, and so did the failed one
  mGame.advance(0.001);
  EXPECT_EQ("", printed());
}

TEST_F(Scripts, FreedNodesAreGone){
  write("child.lua", "function ready(self) Timer.every(0.001, function() print('tick') end) end\nfunction process(self) print('child') end\n");
  write("a.lua", "local child\n"
    "function ready(self) child = self:get('Child') self.other = self:get('Child/Below') end\n"
    "function process(self)\n"
    "  if isInstanceValid(child) then child:queueFree() print(isInstanceValid(child), #self:getChildren()) return end\n"
    "  print(isInstanceValid(child), isInstanceValid(self.other), #self:getChildren(), child)\n"
    "  print(child.position)\nend\n");
  start(node("A", "a.lua", "\"children\": ["+node("Child", "child.lua", "\"children\": ["+node("Below")+"]")+"]"));
  mGame.advance(0.001);
  //it lives until the step's end
  EXPECT_EQ("tick\ntrue\t1\nchild\n", printed());
  EXPECT_EQ(1u, mGame.getLevel().getNodes().size());
  mGame.advance(0.001);
  EXPECT_EQ("false\tfalse\t0\tNode(freed)\n", printed());
  EXPECT_EQ("a.lua:6: the node was freed (in process of \"A\", which isn't called any more)\n", mErrors);
}

TEST_F(Scripts, NodesAreMadeWhileTheGameRuns){
  fs::create_directories(mDir/"models");
  {
    std::unique_ptr<ModelFile> model = ModelFile::create();
    std::unique_ptr<Mesh> mesh(new Mesh());
    for (int i = 0; i < 3; ++i){
      mesh->addVertex((float)i, (float)(i%2), 0);
      mesh->addNormal(0, 0, 1);
    }
    mesh->addTriangle(0, 1, 2, 0, 1, 2);
    mesh->addSubMesh(0, 1, mesh->addMaterial(model->addMaterial(std::unique_ptr<Material>(new Material("Red"))), false));
    Model* part = new Model(model->addMesh(std::move(mesh)));
    part->setName("Part");
    model->getRoot()->addChild(part);
    std::string error;
    ASSERT_TRUE(model->save((mDir/"models/thing.glb").string(), ModelFile::SaveOptions(), &error)) << error;
  }
  write("coin.lua", "export = {value = 1}\nfunction ready(self) print('coin', self.value, self.globalPosition, self:getParent().name) end\n");
  write("items/coin.json", "{\"format\": \"CGE level\", \"version\": 3, \"script\": \"unused.lua\", \"materials\": [{\"name\": \"Gold\", \"baseColor\": [1, 0.8, 0]}], \"nodes\": ["
    "{\"name\": \"Coin\", \"type\": \"model\", \"model\": \"models/thing.glb\", \"translation\": [0, 1, 0], \"script\": \"coin.lua\", \"properties\": {\"value\": 5}, \"materials\": [{\"slot\": 0, \"material\": \"Gold\"}]},"
    "{\"name\": \"Eye\", \"type\": \"camera\", \"camera\": {\"start\": true}}, {\"name\": \"Glow\", \"type\": \"light\", \"light\": {\"type\": \"point\", \"mobility\": \"static\"}}]}");
  write("extra.lua", "function ready(self) print('extra', self.name) end\n");
  run("function ready(self)\n"
    "  self.position = Vec3(3, 0, 0)\n"
    "  local thing = self:instantiate('models/thing.glb')\n"
    "  print(thing, thing:get('Part'), thing:getParent() == self)\n"
    "  print(select(2, pcall(function() thing:get('Part'):queueFree() end)))\n"
    "  self:instantiate('items/coin.json')\n"
    "  level:instantiate('items/coin.json').position = Vec3(0, 0, 1)\n"
    "  local plain = level:addNode('Plain')\n"
    "  plain:setScript('extra.lua')\n"
    "  local copy = plain:duplicate()\n"
    "  copy.name = 'Copy'\n"
    "  self:instantiate('items/none.json')\n"
    "end\n");
  EXPECT_EQ("Node(thing)\tNode(Part)\ttrue\ntest.lua:5: \"Part\" is a part of a model, not a node of the level\n"
    "coin\t5\t(3, 1, 0)\tcoin\ncoin\t5\t(0, 1, 0)\tcoin\nextra\tPlain\nextra\tPlain\n", printed());
  EXPECT_EQ("test.lua:12: cannot read items/none.json (in ready of \"Box\", which isn't called any more)\n", mErrors);
  EXPECT_EQ("", mWarnings);
  Level& level = mGame.getLevel();
  //one material for both coins, lights that aren't in a lightmap, no start camera of the scene's
  ASSERT_EQ(1u, level.getMaterials().size());
  EXPECT_EQ("Gold", level.getMaterials()[0]->getName());
  EXPECT_EQ(level.getMaterials()[0].get(), level.getMaterial(level.findNode("Coin"), 0));
  ASSERT_EQ(2u, level.getScene().getLights().size());
  EXPECT_EQ(Light::Movable, level.getScene().getLights()[0]->getMobility());
  EXPECT_FALSE(level.getInfo(level.findNode("Eye"))->camera.start);
  mGame.advance(0.02);
}

TEST_F(Scripts, TheLevelIsChangedAtTheStepsEnd){
  write("counter.lua", "local M = {levels = 0}\nreturn M\n");
  write("second.lua", "function ready(self)\n  local c = require('counter')\n  c.levels = c.levels+1\n  print('second', c.levels, isInstanceValid(c.node), Game.getLevel(), Game.getTime())\nend\n"
    "function process(self) Game.reloadLevel() end\n");
  write("levels/second.json", levelText(node("Other", "second.lua")));
  write("levels/broken.json", "{\"format\": \"nothing\"}");
  run("function ready(self) local c = require('counter') c.levels = 1 c.node = self end\n"
    "function process(self) if Game.getTime() < 0.0015 then Game.changeLevel('levels/broken.json') else Game.changeLevel('levels/second.json') print('still') end end\n");
  //one that can't be read leaves the game where it is
  mGame.advance(0.001);
  EXPECT_EQ("main.json", mGame.getLevelFile());
  EXPECT_EQ("", printed());
  mGame.advance(0.001);
  EXPECT_EQ("levels/second.json", mGame.getLevelFile());
  EXPECT_EQ("still\nsecond\t2\tfalse\tlevels/second.json\t0.0\n", printed());
  mGame.advance(0.001);
  EXPECT_EQ("second\t3\tfalse\tlevels/second.json\t0.0\n", printed());
  EXPECT_EQ("", mErrors);
}

TEST_F(Scripts, QuitEndsTheGame){
  run("function process(self) Game.quit() end\n");
  EXPECT_FALSE(mGame.isQuitting());
  mGame.advance(0.001);
  EXPECT_TRUE(mGame.isQuitting());
}

TEST_F(Scripts, LuaIsTheGames){
  write("lib/tool.lua", "return {name = ...}\n");
  write("lib/broken.lua", "return {\n");
  std::string out = run(
    "function ready(self)\n"
    "  print(require('lib.tool').name, require('lib.tool') == require('lib.tool'), dofile, loadfile, os.exit)\n"
    "  print((select(2, pcall(require, 'lib.none')):gsub('\\n.*', '')))\n"
    "  print((select(2, pcall(require, 'lib.broken')):gsub('\\n.*', '')))\n"
    "  local co = coroutine.wrap(function() local head = self:get('Head') coroutine.yield(head.name) self:instantiate('sub.json') end)\n"
    "  print(co())\n  co()\n"
    "  warn('mind ', 'the gap')\n"
    "  print(1, nil, 'x')\nend\n");
  EXPECT_EQ("lib.tool\ttrue\tnil\tnil\tnil\n", out.substr(0, out.find('\n')+1));
  EXPECT_NE(std::string::npos, out.find("module 'lib.none' not found")) << out;
  EXPECT_NE(std::string::npos, out.find("lib/broken.lua:")) << out;
  EXPECT_NE(std::string::npos, out.find("\nHead\n")) << out;
  EXPECT_NE(std::string::npos, mErrors.find("cannot read sub.json")) << mErrors;
}

TEST_F(Scripts, TheSameSeedGivesTheSameGame){
  std::string script = "function ready(self) local t = {} for i = 1, 5 do t['k'..math.random(1000)] = i end\n  for k in pairs(t) do print(k) end end\n";
  std::string first = run(script);
  printed();
  mGame.close();
  EXPECT_EQ(first, run(script));
  mGame.close();
  printed();
  mGame.setRandomSeed(0);
  EXPECT_NE(first, run(script));
}

// --- physics ---

const char* const GROUND = "{\"name\": \"Ground\", \"type\": \"empty\", \"translation\": [0, -0.5, 0], \"body\": {\"type\": \"static\"},"
  " \"collider\": {\"shape\": \"box\", \"size\": [40, 1, 40]}}";

//! a node with a body, at a height of 0.9 and x
std::string bodyNode(const std::string& name, const std::string& type, const std::string& script, float x = 0, const std::string& shape = ""){
  return "{\"name\": \""+name+"\", \"type\": \"empty\", \"script\": \""+script+"\", \"translation\": ["+std::to_string(x)+", 0.92, 0],"
    " \"body\": {\"type\": \""+type+"\"}, \"children\": [{\"name\": \"Shape\", \"type\": \"empty\", \"collider\": "+
    (shape.empty() ? "{\"shape\": \"capsule\", \"radius\": 0.25, \"height\": 1.8}" : shape)+"}]}";
}

//as the usual GDScript of a character body has it
TEST_F(Scripts, CharacterWalksFallsAndJumps){
  write("player.lua", R"(
    function physicsProcess(self, dt)
      if not self:isOnFloor() then self.velocity = self.velocity+self:getGravity()*dt end
      if Input.isActionJustPressed("jump") and self:isOnFloor() then self.velocity.y = 4.5 end
      local way = Input.getVector("left", "right", "forward", "back")
      local direction = (self.basis*Vec3(way.x, 0, way.y)):normalized()
      self.velocity.x = direction.x*3
      self.velocity.z = direction.z*3
      self:moveAndSlide()
    end)");
  start(std::string(GROUND)+", "+bodyNode("Player", "character", "player.lua")+","
    "{\"name\": \"Wall\", \"type\": \"empty\", \"translation\": [3, 1, 0], \"collider\": {\"shape\": \"box\", \"size\": [1, 2, 40]}}");
  SceneNode* player = mGame.getLevel().findNode("Player");
  auto place = [&]{return player->getWorldTrafo().getTranslation();};
  for (int i = 0; i < 25; ++i)
    mGame.advance(0.02);
  EXPECT_EQ("", mErrors);
  EXPECT_EQ("", mWarnings);
  EXPECT_NEAR(0.9, place().y, 0.03);
  key("Space", true);
  mGame.advance(0.02);
  key("Space", false);
  float highest = 0;
  for (int i = 0; i < 60; ++i){
    mGame.advance(0.02);
    highest = (std::max)(highest, place().y);
  }
  //4.5²/(2*9.8)
  EXPECT_NEAR(0.9+1.03, highest, 0.08);
  EXPECT_NEAR(0.9, place().y, 0.03);
  key("D", true);
  for (int i = 0; i < 25; ++i)
    mGame.advance(0.02);
  EXPECT_NEAR(1.5, place().x, 0.05);
  //the wall is a collider without a body
  for (int i = 0; i < 50; ++i)
    mGame.advance(0.02);
  EXPECT_NEAR(2.25, place().x, 0.04);
  EXPECT_EQ("", mErrors);
}

TEST_F(Scripts, CharacterSaysWhatItTouches){
  write("player.lua", R"(
    function physicsProcess(self, dt)
      self.velocity = Vec3(3, -5, 0)
      local hit = self:moveAndSlide()
      if self:isOnWall() and not self.told then
        self.told = true
        print(hit, self:isOnFloor(), self:isOnCeiling(), self:getFloorNormal():isEqualApprox(Vec3(0, 1, 0)), self:getWallNormal():isEqualApprox(Vec3(-1, 0, 0)))
        local names = {}
        for _, collision in ipairs(self:getSlideCollisions()) do names[collision.collider.name] = collision.normal end
        print(names.Ground ~= nil, names.Wall ~= nil, self.velocity:length() < 0.001)
      end
    end)");
  start(std::string(GROUND)+", "+bodyNode("Player", "character", "player.lua")+","
    "{\"name\": \"Wall\", \"type\": \"empty\", \"translation\": [2, 1, 0], \"body\": {\"type\": \"static\"}, \"collider\": {\"shape\": \"box\", \"size\": [1, 2, 40]}}");
  for (int i = 0; i < 40; ++i)
    mGame.advance(0.02);
  EXPECT_EQ("true\ttrue\tfalse\ttrue\ttrue\ntrue\ttrue\ttrue\n", mPrinted);
  EXPECT_EQ("", mErrors);
}

TEST_F(Scripts, RigidBodyMovesItsNode){
  write("ball.lua", R"(
    function ready(self) self.linearVelocity.x = 2 end
    function physicsProcess(self, dt)
      if self.pushed then return end
      self.pushed = true
      self:applyImpulse(Vec3(0, 0, -3))
      print(self.linearVelocity)
      self.angularVelocity = Vec3(0, 1, 0)
    end)");
  //below a node that is moved and turned, and scaled
  start(std::string(GROUND)+", {\"name\": \"Group\", \"type\": \"empty\", \"translation\": [0, 2, 0], \"rotation\": [0, 0.7071068, 0, 0.7071068], \"children\": ["
    "{\"name\": \"Ball\", \"type\": \"empty\", \"script\": \"ball.lua\", \"scale\": [2, 2, 2], \"body\": {\"type\": \"rigid\", \"linearDamp\": 0},"
    " \"collider\": {\"shape\": \"sphere\", \"radius\": 0.25}}]}");
  SceneNode* ball = mGame.getLevel().findNode("Ball");
  mGame.advance(0.02);
  EXPECT_EQ("(2, 0, -3)\n", mPrinted);
  for (int i = 0; i < 24; ++i)
    mGame.advance(0.02);
  Vector3D place = ball->getWorldTrafo().getTranslation();
  EXPECT_NEAR(1, place.x, 0.05);
  EXPECT_NEAR(-1.5, place.z, 0.08);
  EXPECT_NEAR(2-9.8*0.5*0.25, place.y, 0.08);
  for (int i = 0; i < 100; ++i)
    mGame.advance(0.02);
  Matrix trafo = ball->getWorldTrafo();
  EXPECT_NEAR(0.5, trafo.at(13), 0.03);
  //it keeps its size
  EXPECT_NEAR(2, Vec3f(trafo.at(0), trafo.at(1), trafo.at(2)).length(), 1e-3);
  EXPECT_EQ("", mErrors);
}

TEST_F(Scripts, AreaSignals){
  write("area.lua", R"(
    function ready(self)
      self:connect("bodyEntered", function(body) print("in "..body.name, #self:getOverlappingBodies()) end)
      self:connect("bodyExited", function(body) print("out "..body.name, #self:getOverlappingBodies()) end)
    end)");
  write("walker.lua", "function physicsProcess(self, dt) self.velocity = Vec3(4, 0, 0) self:moveAndSlide() end");
  start(bodyNode("Walker", "character", "walker.lua", -2)+", {\"name\": \"Door\", \"type\": \"empty\", \"script\": \"area.lua\", \"body\": {\"type\": \"area\"},"
    " \"collider\": {\"shape\": \"box\", \"size\": [1, 3, 1]}}");
  for (int i = 0; i < 15; ++i)
    mGame.advance(0.02);
  EXPECT_EQ("", printed());
  for (int i = 0; i < 10; ++i)
    mGame.advance(0.02);
  EXPECT_EQ("in Walker\t1\n", printed());
  for (int i = 0; i < 25; ++i)
    mGame.advance(0.02);
  EXPECT_EQ("out Walker\t0\n", printed());
  EXPECT_EQ("", mErrors);
}

TEST_F(Scripts, RaysAndKinematicBodies){
  write("test.lua", R"(
    function ready(self)
      self.lift = level:get("Lift")
      local hit = Physics.intersectRay(Vec3(0, 10, 0), Vec3(0, -10, 0))
      print(hit.collider.name, string.format("%.2f", hit.position.y), hit.normal:isEqualApprox(Vec3(0, 1, 0)))
      hit = Physics.intersectRay(Vec3(0, 10, 0), Vec3(0, -10, 0), {exclude = {level:get("Crate")}})
      print(hit.collider.name)
      print(Physics.intersectRay(Vec3(0, 10, 0), Vec3(0, -10, 0), {mask = 4}))
      print(pcall(Physics.intersectRay, Vec3(0, 10, 0), Vec3(0, -10, 0), {exclude = 3}))
    end
    function physicsProcess(self, dt) self.lift:translate(Vec3(0, dt, 0)) end)");
  start(std::string(GROUND)+", "+node("Eye", "test.lua")+", {\"name\": \"Lift\", \"type\": \"empty\", \"translation\": [0, 1, 0], \"body\": {\"type\": \"kinematic\"},"
    " \"collider\": {\"shape\": \"box\", \"size\": [2, 0.5, 2]}}, "
    "{\"name\": \"Crate\", \"type\": \"empty\", \"translation\": [0, 1.75, 0], \"body\": {\"type\": \"rigid\"}, \"collider\": {\"shape\": \"box\"}}");
  EXPECT_EQ("Crate\t2.25\ttrue\nLift\nnil\nfalse\tbad argument #3 to '?' (its exclude isn't a list of nodes)\n",
    mPrinted);
  for (int i = 0; i < 50; ++i)
    mGame.advance(0.02);
  //it is carried up
  EXPECT_NEAR(2.75, mGame.getLevel().findNode("Crate")->getWorldTrafo().getTranslation().y, 0.05);
}

TEST_F(Scripts, BodiesComeAndGoWithTheirNodes){
  write("crate.json", levelText("{\"name\": \"Crate\", \"type\": \"empty\", \"body\": {\"type\": \"rigid\"}, \"collider\": {\"shape\": \"box\"}}"));
  write("test.lua", R"(
    local steps = 0
    function hit(x) local hit = Physics.intersectRay(Vec3(x, 5, 0), Vec3(x, -5, 0)) return hit and hit.collider.name end
    function physicsProcess(self, dt)
      steps = steps+1
      if steps == 1 then
        self.crate = self:instantiate("crate.json")
        self.crate.position = Vec3(5, 0.5, 0)
        self.other = level:get("Ground"):duplicate()
        self.other.name = "Other"
        self.other.position = Vec3(100, -0.5, 0)
      elseif steps == 2 then
        print(hit(5), hit(100))
        self.crate:queueFree()
        self.other:queueFree()
      elseif steps == 3 then
        print(hit(5), hit(100))
      end
    end)");
  start(std::string(GROUND)+", "+node("Box", "test.lua"));
  for (int i = 0; i < 4; ++i)
    mGame.advance(0.02);
  EXPECT_EQ("Crate\tOther\nGround\tnil\n", mPrinted);
  EXPECT_EQ("", mErrors);
}

TEST_F(Scripts, BodyMistakes){
  //a node without a body may have a field of that name
  EXPECT_EQ("3\nfalse\ttest.lua:4: \"Box\" isn't a character body\nfalse\ttest.lua:5: \"Box\" isn't a rigid body\n", run(R"(
    function ready(self) self.velocity = 3
      print(self.velocity)
      print(pcall(function() self:moveAndSlide() end))
      print(pcall(function() self:applyImpulse(Vec3(1, 0, 0)) end))
    end)"));
  //a body without a collider moves, but nothing collides with it
  write("ghost.lua", "function physicsProcess(self, dt) self.velocity = Vec3(1, 0, 0) self:moveAndSlide() end");
  start("{\"name\": \"Ghost\", \"type\": \"empty\", \"script\": \"ghost.lua\", \"body\": {\"type\": \"character\"}}, "
    "{\"name\": \"Broken\", \"type\": \"empty\", \"collider\": {\"shape\": \"mesh\", \"model\": \"nothing.gltf\"}}");
  EXPECT_NE(std::string::npos, mWarnings.find("the body \"Ghost\" has no collider"));
  EXPECT_NE(std::string::npos, mWarnings.find("the collider of \"Broken\" is left out"));
  for (int i = 0; i < 50; ++i)
    mGame.advance(0.02);
  EXPECT_NEAR(1, mGame.getLevel().findNode("Ghost")->getWorldTrafo().getTranslation().x, 1e-3);
  EXPECT_EQ("", mErrors);
}

namespace{

//! a WAV file of a constant value, 16 bits, one channel
std::string wavText(double seconds, int value){
  const int rate = 8000;
  int samples = (int)(seconds*rate);
  std::string file;
  auto put = [&file](unsigned number, int bytes){
    for (int i = 0; i < bytes; ++i)
      file += (char)(number >> (8*i));
  };
  file += "RIFF";
  put(36+samples*2, 4);
  file += "WAVEfmt ";
  put(16, 4);
  put(1, 2);
  put(1, 2);
  put(rate, 4);
  put(rate*2, 4);
  put(2, 2);
  put(16, 2);
  file += "data";
  put(samples*2, 4);
  for (int i = 0; i < samples; ++i)
    put((unsigned)value, 2);
  return file;
}

}

TEST_F(Scripts, SoundsPlayByTheGamesTime){
  write("beep.wav", wavText(0.5, 0));
  write("long.wav", wavText(2, 0));
  write("s.lua", R"(
    function ready(self)
      print(self.playing, self.volumeDb, self.stream, self:getPlaybackPosition())
      self:connect("finished", function() print("finished", math.floor(Game.getTime()*100+0.5), self.playing) end)
      self:play()
    end
    function test(self)
      self.volumeDb = -6
      self.pitchScale = 2
      self:play(0.25)
      print(self.playing, self.volumeDb, self:getPlaybackPosition())
    end)");
  //without an output device: the time is the game's
  start("{\"name\": \"Beep\", \"type\": \"empty\", \"script\": \"s.lua\", \"sound\": {\"file\": \"beep.wav\"}}, "
    "{\"name\": \"Loop\", \"type\": \"empty\", \"sound\": {\"file\": \"beep.wav\", \"loop\": true, \"autoplay\": true, \"spatial\": true}}");
  EXPECT_EQ("false\t0.0\tbeep.wav\t0.0\n", printed());
  for (int i = 0; i < 60; ++i)
    mGame.advance(0.01);
  EXPECT_EQ("finished\t49\tfalse\n", printed());
  GameSounds& sounds = mGame.getSounds();
  SceneNode* loop = mGame.getLevel().findNode("Loop");
  EXPECT_TRUE(sounds.isPlaying(loop));
  EXPECT_NEAR(0.1, sounds.getPosition(loop), 1e-6);
  EXPECT_EQ("", mErrors);
  EXPECT_EQ("", mWarnings);
}

TEST_F(Scripts, SoundsArePausedChangedAndGoWithTheirNodes){
  write("beep.wav", wavText(0.5, 0));
  write("long.wav", wavText(2, 0));
  write("s.lua", R"(
    function ready(self)
      local a = self:get("../A")
      a.pitchScale = 2
      a:play(0.25)
      print(a.playing, a:getPlaybackPosition())
      a.streamPaused = true
      print(a.playing, a.streamPaused)
      a:connect("finished", function() print("A finished") end)
      Timer.after(1, function() a.streamPaused = false end)
      Timer.after(3, function()
        a.stream = "long.wav"
        print(a.playing, a.stream)
        a.playing = true
        a:seek(1.5)
      end)
      Timer.after(5, function()
        a:play()
        a:stop()
        print(a.playing)
        local b = a:duplicate()
        b.name = "B"
        b.playing = true
        a:queueFree()
      end)
      a.playing = 3
    end)");
  start("{\"name\": \"A\", \"type\": \"empty\", \"sound\": {\"file\": \"beep.wav\"}}, "+node("Test", "s.lua")+
    ", {\"name\": \"Lost\", \"type\": \"empty\", \"sound\": {\"file\": \"lost.wav\", \"autoplay\": true}}");
  EXPECT_NE(std::string::npos, mErrors.find("s.lua:26")) << mErrors;
  EXPECT_EQ("the sound of \"Lost\", lost.wav, can't be read\n", mWarnings);
  EXPECT_EQ("true\t0.25\ntrue\ttrue\n", printed());
  for (int i = 0; i < 90; ++i)
    mGame.advance(0.01);
  EXPECT_EQ("", printed());
  for (int i = 0; i < 40; ++i)
    mGame.advance(0.01);
  EXPECT_EQ("A finished\n", printed());
  for (int i = 0; i < 300; ++i)
    mGame.advance(0.01);
  EXPECT_EQ("false\tlong.wav\nA finished\n", printed());
  for (int i = 0; i < 100; ++i)
    mGame.advance(0.01);
  EXPECT_EQ("false\n", printed());
  EXPECT_TRUE(mGame.getSounds().isPlaying(mGame.getLevel().findNode("B")));
  EXPECT_EQ(nullptr, mGame.getLevel().findNode("A"));
}

TEST_F(Scripts, SoundMistakes){
  //a node without a sound may have fields of these names
  EXPECT_EQ("3\nfalse\ttest.lua:4: \"Box\" has no sound\n", run(R"(
    function ready(self) self.playing = 3
      print(self.playing)
      print(pcall(function() self:play() end))
    end)"));
  write("beep.wav", wavText(0.5, 0));
  write("s.lua", "function ready(self) print(pcall(function() self.stream = 'nothing.wav' end)) print(self.stream) end");
  start("{\"name\": \"A\", \"type\": \"empty\", \"script\": \"s.lua\", \"sound\": {\"file\": \"beep.wav\"}}");
  EXPECT_NE(std::string::npos, mPrinted.find("there is no sound nothing.wav\nbeep.wav"));
}

TEST_F(Scripts, SoundsAreHeardFromTheCamera){
  Audio audio;
  Audio::Desc desc;
  desc.device = false;
  desc.sampleRate = 48000;
  ASSERT_TRUE(audio.init(desc));
  mGame.getSounds().setAudio(&audio);
  write("hum.wav", wavText(10, 16384));
  //the camera looks along +x, twice as large: right is +z
  start("{\"name\": \"Eye\", \"type\": \"camera\", \"rotation\": [0, -0.70710678, 0, 0.70710678], \"scale\": [2, 2, 2], \"camera\": {\"start\": true}}, "
    "{\"name\": \"Hum\", \"type\": \"empty\", \"translation\": [0, 0, 10], \"sound\": {\"file\": \"hum.wav\", \"autoplay\": true, \"spatial\": true}}");
  std::vector<float> out(4800*2);
  auto hear = [&](float left, float right){
    mGame.advance(0.02);
    audio.render(out.data(), 4800);
    EXPECT_NEAR(left, out[out.size()-2], 2e-3f);
    EXPECT_NEAR(right, out[out.size()-1], 2e-3f);
  };
  hear(0.5f*0.4472f, 0.5f*0.8944f);
  SceneNode* hum = mGame.getLevel().findNode("Hum");
  hum->setTrafo(Matrix(Matrix::Translation, Vec3f(0, 0, -10)));
  hear(0.5f*0.8944f, 0.5f*0.4472f);
  //the sound is farther, or the camera
  hum->setTrafo(Matrix(Matrix::Translation, Vec3f(20, 0, 0)));
  hear(0.25f*0.7071f, 0.25f*0.7071f);
  hum->setTrafo(Matrix(Matrix::Translation, Vec3f(0, 0, 0)));
  mGame.getLevel().findNode("Eye")->setTrafo(Matrix(Matrix::Translation, Vec3f(0, 0, 40)));
  hear(0.125f*0.7071f, 0.125f*0.7071f);
  mGame.getSounds().setPaused(hum, true);
  hear(0, 0);
  mGame.getSounds().setPaused(hum, false);
  hear(0.125f*0.7071f, 0.125f*0.7071f);
  //the level's end is the sound's
  mGame.stop();
  audio.render(out.data(), 4800);
  EXPECT_EQ(0, out.back());
  mGame.getSounds().setAudio(nullptr);
}
