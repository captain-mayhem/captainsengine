#include "scripts.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <string_view>
#include <vector>

extern "C"{
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
}

#include "../audio/audio.h"
#include "../audio/soundsource.h"
#include "../io/Tracing.h"
#include "../platform/assets.h"
#include "../renderer/level.h"
#include "../renderer/scenenode.h"
#include "../system/engine.h"
#include "input.h"
#include "luamath.h"
#include "physics.h"
#include "sounds.h"

// The functions that Lua calls (int f(lua_State*)) raise errors, and Lua
// leaves them by longjmp then: an object with a destructor must not be alive
// where one can be raised. So they take their arguments first, and what needs
// a std::string is in a block of its own that ends before the error.

namespace CGE{

TR_CHANNEL(CGE_Scripts);

namespace{

const char* const NODE = "Node";
const char* const TIMER = "GameTimer";
const char* const EVENT = "InputEvent";

//! a node as the scripts have it; its user value is the table of the fields the scripts gave it
struct LuaNode{
  //! nullptr for the level
  SceneNode* node;
  //! its script's globals (a registry reference); LUA_NOREF without a script
  int env;
  //! the node was freed
  bool gone;
};

enum Callback{
  CallbackReady,
  CallbackProcess,
  CallbackPhysicsProcess,
  CallbackInput,
  CallbackUnhandledInput,
  CallbackUnhandledKeyInput,
};

const char* const CALLBACKS[] = {"ready", "process", "physicsProcess", "input", "unhandledInput", "unhandledKeyInput"};

//! a node with a script
struct Instance{
  SceneNode* node = nullptr;
  std::string file;
  int env = LUA_NOREF;
  //! the callbacks that failed, as bits
  unsigned off = 0;
  bool gone = false;
};

struct Timer{
  int id = 0;
  double due = 0;
  //! 0: once
  double interval = 0;
  int function = LUA_NOREF;
  //! goes with the node that made it
  SceneNode* owner = nullptr;
  bool gone = false;
};

struct Connection{
  SceneNode* source = nullptr;
  std::string signal;
  int function = LUA_NOREF;
  //! goes with the node that made it, too
  SceneNode* owner = nullptr;
  bool gone = false;
};

void* allocate(void*, void* block, size_t, size_t size){
  if (size == 0){
    free(block);
    return nullptr;
  }
  return realloc(block, size);
}

//! the engine's audio; nullptr without a device
Audio* audio(){
  Engine* engine = Engine::instance();
  Audio* audio = engine ? engine->getAudio() : nullptr;
  return audio && audio->isOpen() ? audio : nullptr;
}

bool endsWith(std::string_view text, std::string_view end){
  return text.size() >= end.size() && text.substr(text.size()-end.size()) == end;
}

//! raises the message on the stack's top, with the script's file and line before it
int raise(lua_State* L){
  luaL_where(L, 1);
  lua_insert(L, -2);
  lua_concat(L, 2);
  return lua_error(L);
}

}

struct GameScripts::Impl{
  Impl(GameInput& in, GamePhysics& bodies, GameSounds& heard) : input(in), physics(bodies), nodeSounds(heard) {}

  GameInput& input;
  GamePhysics& physics;
  GameSounds& nodeSounds;
  Output output;
  lua_State* L = nullptr;
  Level* level = nullptr;
  std::string levelFile;
  //! the registry's table of the nodes' objects, by their addresses
  int nodes = LUA_NOREF;
  //! the metatable of the scripts' globals: the shared ones behind them
  int envMeta = LUA_NOREF;
  std::vector<std::unique_ptr<Instance>> instances;
  //! the instances from the root down; made again when dirty
  std::vector<Instance*> order;
  bool orderDirty = true;
  std::vector<Timer> timers;
  int nextTimer = 1;
  std::vector<Connection> connections;
  std::vector<SceneNode*> toFree;
  std::set<std::string> reported;
  //! those of Sound.play
  std::map<std::string, SoundId> sounds;
  double time = 0;
  bool inPhysics = false;
  //! the seconds of the step that runs
  double step = 0;
  //! the node whose function runs: what it makes goes with it
  SceneNode* current = nullptr;
  std::string nextLevel;
  bool quitting = false;
  std::string warning;

  static Impl& get(lua_State* L) {return **(Impl**)lua_getextraspace(L);}

  void tell(Message kind, const std::string& text){
    TR_USE(CGE_Scripts);
    if (output)
      output(kind, text);
    else if (kind == Message::Error)
      TR_ERROR("%s", text.c_str());
    else if (kind == Message::Warning)
      TR_WARN("%s", text.c_str());
    else
      TR_INFO("%s", text.c_str());
  }

  static std::string nameOf(const SceneNode* node){
    return node ? "\""+node->getName()+"\"" : std::string("the level");
  }

  // --- the nodes' objects ---

  void* keyOf(SceneNode* node) {return node ? (void*)node : (void*)this;}

  //! pushes a node's object, always the same one; nullptr: the level
  void pushNode(lua_State* S, SceneNode* node){
    lua_rawgeti(S, LUA_REGISTRYINDEX, nodes);
    if (lua_rawgetp(S, -1, keyOf(node)) != LUA_TUSERDATA){
      lua_pop(S, 1);
      LuaNode* object = (LuaNode*)lua_newuserdatauv(S, sizeof(LuaNode), 1);
      object->node = node;
      object->env = LUA_NOREF;
      object->gone = false;
      luaL_setmetatable(S, NODE);
      lua_newtable(S);
      lua_setiuservalue(S, -2, 1);
      lua_pushvalue(S, -1);
      lua_rawsetp(S, -3, keyOf(node));
    }
    lua_remove(S, -2);
  }

  //! the level ends: no object has a node any more
  void forgetAll(){
    lua_rawgeti(L, LUA_REGISTRYINDEX, nodes);
    lua_pushnil(L);
    while (lua_next(L, -2)){
      LuaNode* object = (LuaNode*)lua_touserdata(L, -1);
      object->gone = true;
      object->node = nullptr;
      lua_pop(L, 1);
    }
    lua_pop(L, 1);
    lua_newtable(L);
    lua_rawseti(L, LUA_REGISTRYINDEX, nodes);
  }

  //! the node is deleted: its object, if a script has it, says so from now on
  void forgetNode(SceneNode* node){
    lua_rawgeti(L, LUA_REGISTRYINDEX, nodes);
    if (lua_rawgetp(L, -1, keyOf(node)) == LUA_TUSERDATA){
      LuaNode* object = (LuaNode*)lua_touserdata(L, -1);
      object->gone = true;
      object->node = nullptr;
      lua_pushnil(L);
      lua_rawsetp(L, -3, keyOf(node));
    }
    lua_pop(L, 2);
    for (std::unique_ptr<Instance>& instance : instances)
      instance->gone = instance->gone || instance->node == node;
    for (Timer& timer : timers)
      timer.gone = timer.gone || timer.owner == node;
    for (Connection& connection : connections)
      connection.gone = connection.gone || connection.source == node || connection.owner == node;
    for (SceneNode* child : node->getChildren())
      forgetNode(child);
  }

  // --- calls ---

  //! the message of an error, with the file's whole path (Lua shortens long ones)
  static int messageHandler(lua_State* S){
    const char* message = luaL_tolstring(S, 1, nullptr);
    if (strncmp(message, "...", 3) != 0)
      return 1;
    lua_Debug info;
    for (int i = 1; lua_getstack(S, i, &info); ++i){
      lua_getinfo(S, "S", &info);
      size_t length = strlen(info.short_src);
      if (info.source[0] == '@' && strncmp(message, info.short_src, length) == 0){
        lua_pushfstring(S, "%s%s", info.source+1, message+length);
        return 1;
      }
    }
    return 1;
  }

  //! calls the function below its arguments; what fails is reported once
  /*! what: the function's name for the report. node: whose function it is. */
  bool call(lua_State* S, int arguments, SceneNode* node, const char* what){
    int base = lua_gettop(S)-arguments;
    lua_pushcfunction(S, messageHandler);
    lua_insert(S, base);
    SceneNode* before = current;
    current = node;
    int result = lua_pcall(S, arguments, 0, base);
    current = before;
    if (result != LUA_OK){
      size_t length;
      const char* text = lua_tolstring(S, -1, &length);
      std::string message = text ? std::string(text, length) : std::string("an error without a message");
      if (reported.insert(message+what).second)
        tell(Message::Error, message+" (in "+what+" of "+nameOf(node)+", which isn't called any more)");
      lua_pop(S, 1);
    }
    lua_remove(S, base);
    return result == LUA_OK;
  }

  //! pushes the function a script defines for a callback; false (and nothing pushed) if there's none
  bool pushCallback(const Instance& instance, Callback callback){
    if (instance.gone || (instance.off & (1u << callback)))
      return false;
    lua_rawgeti(L, LUA_REGISTRYINDEX, instance.env);
    lua_pushstring(L, CALLBACKS[callback]);
    lua_rawget(L, -2);
    lua_remove(L, -2);
    if (lua_isfunction(L, -1))
      return true;
    lua_pop(L, 1);
    return false;
  }

  void callReady(Instance& instance){
    if (!pushCallback(instance, CallbackReady))
      return;
    pushNode(L, instance.node);
    call(L, 1, instance.node, CALLBACKS[CallbackReady]);
  }

  void callStep(Callback callback, double dt){
    for (Instance* instance : getOrder()){
      if (!pushCallback(*instance, callback))
        continue;
      pushNode(L, instance->node);
      lua_pushnumber(L, dt);
      if (!call(L, 2, instance->node, CALLBACKS[callback]))
        instance->off |= 1u << callback;
    }
  }

  //! an event, whose table is on the stack's top, for all scripts, the lowest in the hierarchy first (as in Godot)
  /*! False once one has handled it. */
  bool callEvent(Callback callback){
    int event = lua_gettop(L);
    std::vector<Instance*> all = getOrder();
    for (auto it = all.rbegin(); it != all.rend(); ++it){
      Instance* instance = *it;
      if (!pushCallback(*instance, callback))
        continue;
      pushNode(L, instance->node);
      lua_pushvalue(L, event);
      if (!call(L, 2, instance->node, CALLBACKS[callback]))
        instance->off |= 1u << callback;
      lua_pushstring(L, "handled");
      lua_rawget(L, event);
      bool handled = lua_toboolean(L, -1) != 0;
      lua_pop(L, 1);
      if (handled)
        return false;
    }
    return true;
  }

  // --- the scripts ---

  void collect(SceneNode* node, const std::map<SceneNode*, Instance*>& byNode, std::vector<Instance*>& list){
    auto found = byNode.find(node);
    if (found != byNode.end())
      list.push_back(found->second);
    for (SceneNode* child : level->getChildren(node))
      collect(child, byNode, list);
  }

  //! a copy: a function may add nodes
  std::vector<Instance*> getOrder(){
    if (orderDirty){
      orderDirty = false;
      order.clear();
      std::map<SceneNode*, Instance*> byNode;
      for (const std::unique_ptr<Instance>& instance : instances){
        if (!instance->gone)
          byNode[instance->node] = instance.get();
      }
      collect(nullptr, byNode, order);
    }
    return order;
  }

  //! a level's text for a property, as the value a script reads: like the default at index, or by its look (index 0)
  /*! False (and nothing pushed) if the text isn't such a value. */
  bool pushValue(const std::string& text, int index){
    double v[3];
    char rest;
    if (index != 0 && lua_type(L, index) == LUA_TSTRING){
      lua_pushlstring(L, text.data(), text.size());
      return true;
    }
    if (index != 0 && luaL_testudata(L, index, "Vec3")){
      if (sscanf(text.c_str(), "%lf %lf %lf %c", &v[0], &v[1], &v[2], &rest) != 3)
        return false;
      LuaMath::pushVec3(L, {v[0], v[1], v[2]});
      return true;
    }
    if (index != 0 && luaL_testudata(L, index, "Vec2")){
      if (sscanf(text.c_str(), "%lf %lf %c", &v[0], &v[1], &rest) != 2)
        return false;
      LuaMath::pushVec2(L, {v[0], v[1], 0});
      return true;
    }
    bool isBool = text == "true" || text == "false";
    if (isBool && (index == 0 || lua_type(L, index) != LUA_TNUMBER)){
      lua_pushboolean(L, text == "true");
      return true;
    }
    if ((index == 0 || lua_type(L, index) != LUA_TBOOLEAN) && lua_stringtonumber(L, text.c_str()) != 0)
      return true;
    if (index != 0 && (lua_type(L, index) == LUA_TNUMBER || lua_type(L, index) == LUA_TBOOLEAN))
      return false;
    lua_pushlstring(L, text.data(), text.size());
    return true;
  }

  const std::string* findProperty(const SceneNode* node, const char* key) const{
    const Level::NodeInfo* info = node ? level->getInfo(node) : nullptr;
    if (!info)
      return nullptr;
    for (const auto& property : info->properties){
      if (property.first == key)
        return &property.second;
    }
    return nullptr;
  }

  //! the values of the script's table "export" become the node's fields: the level's properties, or else as the script has them
  void readExports(Instance& instance){
    lua_rawgeti(L, LUA_REGISTRYINDEX, instance.env);
    lua_pushstring(L, "export");
    lua_rawget(L, -2);
    if (lua_istable(L, -1)){
      int exports = lua_gettop(L);
      pushNode(L, instance.node);
      lua_getiuservalue(L, -1, 1);
      int fields = lua_gettop(L);
      lua_pushnil(L);
      while (lua_next(L, exports)){
        int def = lua_gettop(L);
        if (lua_type(L, def-1) == LUA_TSTRING){
          const char* key = lua_tostring(L, def-1);
          lua_pushvalue(L, def-1);
          const std::string* text = findProperty(instance.node, key);
          if (!text || !pushValue(*text, def)){
            if (text)
              tell(Message::Warning, instance.file+": the property "+key+" of "+nameOf(instance.node)+" can't be \""+*text+"\": the script's own value is taken");
            lua_pushvalue(L, def);
          }
          lua_rawset(L, fields);
        }
        lua_settop(L, def-1);
      }
      lua_settop(L, exports);
    }
    lua_pop(L, 2);
  }

  //! runs a node's script file; nullptr (and a message) if it can't
  Instance* load(SceneNode* node, const std::string& file){
    lua_checkstack(L, 40);
    if (!endsWith(file, ".lua")){
      tell(Message::Warning, "the script of "+nameOf(node)+" isn't the path of a .lua file: it isn't run");
      return nullptr;
    }
    std::string text;
    if (!Assets::loadText(file, text)){
      tell(Message::Warning, "the script of "+nameOf(node)+" isn't there: "+file);
      return nullptr;
    }
    instances.emplace_back(new Instance());
    Instance& instance = *instances.back();
    instance.node = node;
    instance.file = file;
    lua_newtable(L);
    lua_rawgeti(L, LUA_REGISTRYINDEX, envMeta);
    lua_setmetatable(L, -2);
    instance.env = luaL_ref(L, LUA_REGISTRYINDEX);
    pushNode(L, node);
    ((LuaNode*)lua_touserdata(L, -1))->env = instance.env;
    lua_pop(L, 1);
    orderDirty = true;
    if (!pushChunk(L, file, text)){
      //every node that has the script fails the same way
      std::string message = lua_tostring(L, -1);
      lua_pop(L, 1);
      if (reported.insert(message).second)
        tell(Message::Error, message);
      instance.off = ~0u;
      return &instance;
    }
    lua_rawgeti(L, LUA_REGISTRYINDEX, instance.env);
    lua_setupvalue(L, -2, 1);
    if (call(L, 0, node, "the script"))
      readExports(instance);
    else
      instance.off = ~0u;
    return &instance;
  }

  //! pushes a file's function, or the message why it can't be compiled (false)
  static bool pushChunk(lua_State* S, const std::string& file, const std::string& text){
    size_t start = text.compare(0, 3, "\xEF\xBB\xBF") == 0 ? 3 : 0;
    if (luaL_loadbufferx(S, text.data()+start, text.size()-start, ("@"+file).c_str(), "t") == LUA_OK)
      return true;
    //a long path is shortened to "...<its end>:<line>:"
    std::string message = lua_tostring(S, -1);
    size_t end = message.find(".lua:");
    if (message.compare(0, 3, "...") == 0 && end != std::string::npos && endsWith(file, message.substr(3, end+1))){
      message = file+message.substr(end+4);
      lua_pop(S, 1);
      lua_pushstring(S, message.c_str());
    }
    return false;
  }

  void loadBelow(SceneNode* node, std::vector<Instance*>& children){
    if (node){
      const Level::NodeInfo* info = level->getInfo(node);
      std::string file = info ? info->script : std::string();
      Instance* instance = file.empty() ? nullptr : load(node, file);
      for (SceneNode* child : level->getChildren(node))
        loadBelow(child, children);
      if (instance)
        children.push_back(instance);
      return;
    }
    Instance* instance = level->getScript().empty() ? nullptr : load(nullptr, level->getScript());
    for (SceneNode* child : level->getChildren(nullptr))
      loadBelow(child, children);
    if (instance)
      children.push_back(instance);
  }

  //! starts the scripts of a node (nullptr: the level) and the ones below it: all files first, then ready from the children up
  void startBelow(SceneNode* node){
    //also called from a function that a script called
    lua_checkstack(L, 40);
    std::vector<Instance*> ready;
    loadBelow(node, ready);
    for (Instance* instance : ready)
      callReady(*instance);
  }

  //! after the functions of a step: the nodes freed in it go, and what is left of ended timers and connections
  void cleanUp(){
    while (!toFree.empty()){
      std::vector<SceneNode*> nodesToFree;
      nodesToFree.swap(toFree);
      for (SceneNode* node : nodesToFree){
        //it may have gone with one above it
        if (!level->isLevelNode(node))
          continue;
        forgetNode(node);
        physics.remove(node);
        nodeSounds.remove(node);
        level->remove(node);
        orderDirty = true;
      }
    }
    for (size_t i = instances.size(); i-- > 0;){
      if (instances[i]->gone){
        luaL_unref(L, LUA_REGISTRYINDEX, instances[i]->env);
        instances.erase(instances.begin()+i);
        orderDirty = true;
      }
    }
    for (size_t i = timers.size(); i-- > 0;){
      if (timers[i].gone){
        luaL_unref(L, LUA_REGISTRYINDEX, timers[i].function);
        timers.erase(timers.begin()+i);
      }
    }
    for (size_t i = connections.size(); i-- > 0;){
      if (connections[i].gone){
        luaL_unref(L, LUA_REGISTRYINDEX, connections[i].function);
        connections.erase(connections.begin()+i);
      }
    }
  }

  //! calls the functions connected to a node's signal with the arguments from first to the stack's top
  void emit(lua_State* S, SceneNode* source, std::string_view signal, int first){
    int top = lua_gettop(S);
    //those connected by the functions called now wait for the next time
    size_t count = connections.size();
    for (size_t i = 0; i < count; ++i){
      if (connections[i].gone || connections[i].source != source || connections[i].signal != signal)
        continue;
      lua_rawgeti(S, LUA_REGISTRYINDEX, connections[i].function);
      for (int a = first; a <= top; ++a)
        lua_pushvalue(S, a);
      if (!call(S, top-first+1, connections[i].owner, "a connected function"))
        connections[i].gone = true;
    }
  }

  void runTimers(){
    //those made now wait for the next frame
    int end = nextTimer;
    for (;;){
      Timer* next = nullptr;
      for (Timer& timer : timers){
        if (!timer.gone && timer.id < end && timer.due <= time+1e-9 && (!next || timer.due < next->due))
          next = &timer;
      }
      if (!next)
        return;
      lua_rawgeti(L, LUA_REGISTRYINDEX, next->function);
      SceneNode* owner = next->owner;
      int id = next->id;
      if (next->interval > 0)
        next->due += next->interval;
      else
        next->gone = true;
      if (!call(L, 0, owner, "a timer")){
        //the function may have made others: next isn't valid any more
        for (Timer& timer : timers)
          timer.gone = timer.gone || timer.id == id;
      }
    }
  }

  // --- opening ---

  void open(unsigned seed);
  void close();
  void stop();
};

namespace{

typedef GameScripts::Impl Impl;

LuaNode* checkObject(lua_State* L, int index){
  LuaNode* object = (LuaNode*)luaL_checkudata(L, index, NODE);
  if (object->gone)
    luaL_error(L, "the node was freed");
  return object;
}

//! a node of the scene, not the level
SceneNode* checkNode(lua_State* L, int index){
  LuaNode* object = checkObject(L, index);
  if (!object->node)
    luaL_error(L, "the level isn't a node with a place");
  return object->node;
}

// --- the properties of a node ---

enum Property{
  PropertyName,
  PropertyPosition,
  PropertyRotation,
  PropertyRotationDegrees,
  PropertyScale,
  PropertyBasis,
  PropertyTransform,
  PropertyGlobalPosition,
  PropertyGlobalRotation,
  PropertyGlobalBasis,
  PropertyGlobalTransform,
  PropertyObjectType,
  PropertyNone,
};

const char* const PROPERTIES[] = {"name", "position", "rotation", "rotationDegrees", "scale", "basis", "transform",
  "globalPosition", "globalRotation", "globalBasis", "globalTransform", "objectType"};

Property findProperty(const char* key){
  for (int i = 0; i < PropertyNone; ++i){
    if (strcmp(key, PROPERTIES[i]) == 0)
      return (Property)i;
  }
  return PropertyNone;
}

const double DEGREES = 180/3.14159265358979323846;

LuaMath::Transform globalOf(const SceneNode* node){
  return LuaMath::fromMatrix(node->getWorldTrafo());
}

LuaMath::Transform parentOf(const SceneNode* node){
  return node->getParent() ? globalOf(node->getParent()) : LuaMath::Transform();
}

void setGlobal(SceneNode* node, const LuaMath::Transform& transform){
  node->setTrafo(LuaMath::toMatrix(LuaMath::inverse(parentOf(node))*transform));
}

int pushProperty(lua_State* L, SceneNode* node, Property property){
  LuaMath::Transform local = LuaMath::fromMatrix(node->getTrafo());
  LuaMath::Vec angles;
  switch (property){
    case PropertyName:
      lua_pushstring(L, node->getName().c_str());
      return 1;
    case PropertyPosition:
      LuaMath::pushBoundVec3(L, local.origin, 1, PROPERTIES[property]);
      return 1;
    case PropertyRotation:
      LuaMath::pushBoundVec3(L, LuaMath::toEuler(local.basis), 1, PROPERTIES[property]);
      return 1;
    case PropertyRotationDegrees:
      angles = LuaMath::toEuler(local.basis);
      LuaMath::pushBoundVec3(L, {angles.x*DEGREES, angles.y*DEGREES, angles.z*DEGREES}, 1, PROPERTIES[property]);
      return 1;
    case PropertyScale:
      LuaMath::pushBoundVec3(L, LuaMath::scaleOf(local.basis), 1, PROPERTIES[property]);
      return 1;
    case PropertyBasis:
      LuaMath::pushBasis(L, local.basis);
      return 1;
    case PropertyTransform:
      LuaMath::pushTransform(L, local);
      return 1;
    case PropertyGlobalPosition:
      LuaMath::pushBoundVec3(L, globalOf(node).origin, 1, PROPERTIES[property]);
      return 1;
    case PropertyGlobalRotation:
      LuaMath::pushBoundVec3(L, LuaMath::toEuler(globalOf(node).basis), 1, PROPERTIES[property]);
      return 1;
    case PropertyGlobalBasis:
      LuaMath::pushBasis(L, globalOf(node).basis);
      return 1;
    case PropertyGlobalTransform:
      LuaMath::pushTransform(L, globalOf(node));
      return 1;
    case PropertyObjectType:{
      const Level::NodeInfo* info = Impl::get(L).level->getInfo(node);
      lua_pushstring(L, info ? info->type.c_str() : "");
      return 1;
    }
    default:
      return 0;
  }
}

//! sets a property to the value at index 3
void setProperty(lua_State* L, SceneNode* node, Property property){
  LuaMath::Transform local = LuaMath::fromMatrix(node->getTrafo());
  LuaMath::Transform global;
  LuaMath::Vec v;
  switch (property){
    case PropertyName:
      node->setName(luaL_checkstring(L, 3));
      return;
    case PropertyObjectType:
      luaL_error(L, "objectType can't be changed");
      return;
    case PropertyBasis:
      local.basis = LuaMath::checkBasis(L, 3);
      break;
    case PropertyTransform:
      local = LuaMath::checkTransform(L, 3);
      break;
    case PropertyGlobalBasis:
      global = globalOf(node);
      global.basis = LuaMath::checkBasis(L, 3);
      setGlobal(node, global);
      return;
    case PropertyGlobalTransform:
      setGlobal(node, LuaMath::checkTransform(L, 3));
      return;
    case PropertyPosition:
      local.origin = LuaMath::checkVec3(L, 3);
      break;
    case PropertyRotation:
      local.basis = LuaMath::scaled(LuaMath::fromEuler(LuaMath::checkVec3(L, 3)), LuaMath::scaleOf(local.basis));
      break;
    case PropertyRotationDegrees:
      v = LuaMath::checkVec3(L, 3);
      local.basis = LuaMath::scaled(LuaMath::fromEuler({v.x/DEGREES, v.y/DEGREES, v.z/DEGREES}), LuaMath::scaleOf(local.basis));
      break;
    case PropertyScale:
      local.basis = LuaMath::scaled(LuaMath::orthonormalized(local.basis), LuaMath::checkVec3(L, 3));
      break;
    case PropertyGlobalPosition:
      global = globalOf(node);
      global.origin = LuaMath::checkVec3(L, 3);
      setGlobal(node, global);
      return;
    case PropertyGlobalRotation:
      global = globalOf(node);
      global.basis = LuaMath::scaled(LuaMath::fromEuler(LuaMath::checkVec3(L, 3)), LuaMath::scaleOf(global.basis));
      setGlobal(node, global);
      return;
    default:
      return;
  }
  node->setTrafo(LuaMath::toMatrix(local));
}

//! the velocities of a node that has such a body; other nodes may have fields of these names
enum Velocity{
  VelocityNone,
  VelocityCharacter,
  VelocityLinear,
  VelocityAngular,
};

Velocity findVelocity(lua_State* L, const SceneNode* node, const char* key){
  Velocity velocity = strcmp(key, "velocity") == 0 ? VelocityCharacter : strcmp(key, "linearVelocity") == 0 ? VelocityLinear :
    strcmp(key, "angularVelocity") == 0 ? VelocityAngular : VelocityNone;
  if (velocity == VelocityNone || !node)
    return VelocityNone;
  PhysicsBody::Type type = velocity == VelocityCharacter ? PhysicsBody::Type::Character : PhysicsBody::Type::Rigid;
  return Impl::get(L).physics.getType(node) == type ? velocity : VelocityNone;
}

//! the sound of a node that has one; other nodes may have fields of these names
enum SoundProperty{
  SoundPlaying,
  SoundPaused,
  SoundVolume,
  SoundPitch,
  SoundStream,
  SoundAutoplay,
  SoundUnitSize,
  SoundMaxDistance,
  SoundMaxDb,
  SoundPanning,
  SoundNone,
};

const char* const SOUND_PROPERTIES[] = {"playing", "streamPaused", "volumeDb", "pitchScale", "stream", "autoplay", "unitSize",
  "maxDistance", "maxDb", "panningStrength"};

SoundProperty findSound(lua_State* L, const SceneNode* node, const char* key){
  if (!node || !Impl::get(L).nodeSounds.getSource(node))
    return SoundNone;
  for (int i = 0; i < SoundNone; ++i){
    if (strcmp(key, SOUND_PROPERTIES[i]) == 0)
      return (SoundProperty)i;
  }
  return SoundNone;
}

//! a number of the sound; nullptr for the other properties
float* soundNumber(SoundSource& source, SoundProperty property){
  switch (property){
    case SoundVolume: return &source.volumeDb;
    case SoundPitch: return &source.pitch;
    case SoundUnitSize: return &source.unitSize;
    case SoundMaxDistance: return &source.maxDistance;
    case SoundMaxDb: return &source.maxDb;
    case SoundPanning: return &source.panning;
    default: return nullptr;
  }
}

int pushSound(lua_State* L, SceneNode* node, SoundProperty property){
  GameSounds& sounds = Impl::get(L).nodeSounds;
  SoundSource& source = *sounds.getSource(node);
  if (float* number = soundNumber(source, property))
    lua_pushnumber(L, *number);
  else if (property == SoundStream)
    lua_pushstring(L, source.file.c_str());
  else
    lua_pushboolean(L, property == SoundPlaying ? sounds.isPlaying(node) : property == SoundPaused ? sounds.isPaused(node) : source.autoplay);
  return 1;
}

//! sets a property of a sound to the value at index 3
void setSound(lua_State* L, SceneNode* node, SoundProperty property){
  GameSounds& sounds = Impl::get(L).nodeSounds;
  SoundSource& source = *sounds.getSource(node);
  if (float* number = soundNumber(source, property))
    *number = (float)luaL_checknumber(L, 3);
  else if (property == SoundStream){
    const char* file = lua_isnil(L, 3) ? "" : luaL_checkstring(L, 3);
    if (*file && !Assets::exists(file))
      luaL_error(L, "there is no sound %s", file);
    sounds.setFile(node, file);
  }
  else{
    luaL_checktype(L, 3, LUA_TBOOLEAN);
    bool on = lua_toboolean(L, 3) != 0;
    if (property == SoundPaused)
      sounds.setPaused(node, on);
    else if (property == SoundAutoplay)
      source.autoplay = on;
    else if (!on)
      sounds.stop(node);
    else if (!sounds.isPlaying(node))
      sounds.play(node);
  }
}

int nodeIndex(lua_State* L){
  LuaNode* object = checkObject(L, 1);
  if (lua_type(L, 2) == LUA_TSTRING){
    Property property = findProperty(lua_tostring(L, 2));
    if (property == PropertyName && !object->node){
      lua_pushstring(L, "");
      return 1;
    }
    if (property != PropertyNone)
      return pushProperty(L, checkNode(L, 1), property);
    const char* key = lua_tostring(L, 2);
    if (Velocity velocity = findVelocity(L, object->node, key)){
      GamePhysics& physics = Impl::get(L).physics;
      Vec3f v = velocity == VelocityAngular ? physics.getAngularVelocity(object->node) : physics.getVelocity(object->node);
      LuaMath::pushBoundVec3(L, {v.x, v.y, v.z}, 1, key);
      return 1;
    }
    SoundProperty sound = findSound(L, object->node, key);
    if (sound != SoundNone)
      return pushSound(L, object->node, sound);
  }
  //what the scripts gave it
  lua_getiuservalue(L, 1, 1);
  lua_pushvalue(L, 2);
  if (lua_rawget(L, -2) != LUA_TNIL)
    return 1;
  //its script's functions
  if (object->env != LUA_NOREF){
    lua_rawgeti(L, LUA_REGISTRYINDEX, object->env);
    lua_pushvalue(L, 2);
    if (lua_rawget(L, -2) == LUA_TFUNCTION)
      return 1;
  }
  //the level's properties
  if (object->node && lua_type(L, 2) == LUA_TSTRING){
    Impl& impl = Impl::get(L);
    const std::string* text = impl.findProperty(object->node, lua_tostring(L, 2));
    if (text){
      //impl's state may be another coroutine's
      if (impl.pushValue(*text, 0)){
        if (impl.L != L)
          lua_xmove(impl.L, L, 1);
        return 1;
      }
    }
  }
  //the functions of all nodes
  lua_pushvalue(L, 2);
  lua_rawget(L, lua_upvalueindex(1));
  return 1;
}

int nodeNewIndex(lua_State* L){
  LuaNode* object = checkObject(L, 1);
  if (lua_type(L, 2) == LUA_TSTRING){
    Property property = findProperty(lua_tostring(L, 2));
    if (property != PropertyNone){
      setProperty(L, checkNode(L, 1), property);
      return 0;
    }
    if (Velocity velocity = findVelocity(L, object->node, lua_tostring(L, 2))){
      LuaMath::Vec v = LuaMath::checkVec3(L, 3);
      GamePhysics& physics = Impl::get(L).physics;
      if (velocity == VelocityAngular)
        physics.setAngularVelocity(object->node, Vec3f((float)v.x, (float)v.y, (float)v.z));
      else
        physics.setVelocity(object->node, Vec3f((float)v.x, (float)v.y, (float)v.z));
      return 0;
    }
    SoundProperty sound = findSound(L, object->node, lua_tostring(L, 2));
    if (sound != SoundNone){
      setSound(L, object->node, sound);
      return 0;
    }
  }
  lua_getiuservalue(L, 1, 1);
  lua_pushvalue(L, 2);
  lua_pushvalue(L, 3);
  //a field has a vector of its own, not a node's position
  LuaMath::unbind(L);
  lua_rawset(L, -3);
  return 0;
}

int nodeToString(lua_State* L){
  LuaNode* object = (LuaNode*)luaL_checkudata(L, 1, NODE);
  if (object->gone)
    lua_pushstring(L, "Node(freed)");
  else if (!object->node)
    lua_pushstring(L, "Level");
  else
    lua_pushfstring(L, "Node(%s)", object->node->getName().c_str());
  return 1;
}

// --- a node's functions ---

//! the child of that name: a level node first, then one of a model's own; nullptr if there's none
SceneNode* findChild(const Level& level, const SceneNode* node, std::string_view name){
  for (SceneNode* child : level.getChildren(node)){
    if (child->getName() == name)
      return child;
  }
  if (node){
    for (SceneNode* child : node->getChildren()){
      if (child->getName() == name)
        return child;
    }
  }
  return nullptr;
}

//! follows a path ("Head/Camera", "../Door", "/Player") from node (nullptr: the level); false if it leads nowhere
bool follow(const Level& level, SceneNode*& node, std::string_view path){
  if (!path.empty() && path[0] == '/')
    node = nullptr;
  while (!path.empty()){
    size_t slash = path.find('/');
    std::string_view part = path.substr(0, slash);
    path = slash == std::string_view::npos ? std::string_view() : path.substr(slash+1);
    if (part.empty() || part == ".")
      continue;
    if (part == ".."){
      if (!node)
        return false;
      node = node->getParent();
      continue;
    }
    node = findChild(level, node, part);
    if (!node)
      return false;
  }
  return true;
}

int nodeGet(lua_State* L){
  LuaNode* object = checkObject(L, 1);
  const char* path = luaL_checkstring(L, 2);
  Impl& impl = Impl::get(L);
  SceneNode* node = object->node;
  if (!follow(*impl.level, node, path))
    return luaL_error(L, "there is no node \"%s\" from %s", path, object->node ? object->node->getName().c_str() : "the level");
  impl.pushNode(L, node);
  return 1;
}

int nodeHas(lua_State* L){
  LuaNode* object = checkObject(L, 1);
  SceneNode* node = object->node;
  lua_pushboolean(L, follow(*Impl::get(L).level, node, luaL_checkstring(L, 2)));
  return 1;
}

//! the first node of a name below node, a level's or a model's
SceneNode* findBelow(const Level& level, SceneNode* node, const char* name){
  if (node){
    for (SceneNode* child : node->getChildren()){
      if (SceneNode* found = child->findNode(name))
        return found;
    }
    return nullptr;
  }
  for (SceneNode* child : level.getChildren(nullptr)){
    if (SceneNode* found = child->findNode(name))
      return found;
  }
  return nullptr;
}

int nodeFind(lua_State* L){
  LuaNode* object = checkObject(L, 1);
  const char* name = luaL_checkstring(L, 2);
  Impl& impl = Impl::get(L);
  SceneNode* found = findBelow(*impl.level, object->node, name);
  if (found)
    impl.pushNode(L, found);
  else
    lua_pushnil(L);
  return 1;
}

int nodeGetParent(lua_State* L){
  LuaNode* object = checkObject(L, 1);
  //the level has none
  if (!object->node)
    lua_pushnil(L);
  else
    Impl::get(L).pushNode(L, object->node->getParent());
  return 1;
}

int nodeGetChildren(lua_State* L){
  LuaNode* object = checkObject(L, 1);
  Impl& impl = Impl::get(L);
  lua_newtable(L);
  luaL_checkstack(L, 10, nullptr);
  int i = 0;
  for (SceneNode* child : object->node ? object->node->getChildren() : impl.level->getChildren(nullptr)){
    impl.pushNode(L, child);
    lua_rawseti(L, -2, ++i);
  }
  return 1;
}

int nodeFindObjects(lua_State* L){
  if (checkObject(L, 1)->node)
    return luaL_error(L, "findObjects is a function of the level");
  const char* type = luaL_checkstring(L, 2);
  Impl& impl = Impl::get(L);
  lua_newtable(L);
  luaL_checkstack(L, 10, nullptr);
  int i = 0;
  for (SceneNode* node : impl.level->findObjects(type)){
    impl.pushNode(L, node);
    lua_rawseti(L, -2, ++i);
  }
  return 1;
}

//! turns a node in its parent's space (as Godot's rotate), or in its own
int turn(lua_State* L, SceneNode* node, const LuaMath::Basis& by, bool own = false){
  LuaMath::Transform local = LuaMath::fromMatrix(node->getTrafo());
  local.basis = own ? local.basis*by : by*local.basis;
  node->setTrafo(LuaMath::toMatrix(local));
  return 0;
}

int nodeRotateX(lua_State* L){
  SceneNode* node = checkNode(L, 1);
  return turn(L, node, LuaMath::rotation({1, 0, 0}, luaL_checknumber(L, 2)));
}

int nodeRotateY(lua_State* L){
  SceneNode* node = checkNode(L, 1);
  return turn(L, node, LuaMath::rotation({0, 1, 0}, luaL_checknumber(L, 2)));
}

int nodeRotateZ(lua_State* L){
  SceneNode* node = checkNode(L, 1);
  return turn(L, node, LuaMath::rotation({0, 0, 1}, luaL_checknumber(L, 2)));
}

LuaMath::Vec checkAxis(lua_State* L, int index){
  LuaMath::Vec axis = LuaMath::checkVec3(L, index);
  if (LuaMath::length(axis) == 0)
    luaL_error(L, "the axis is a vector of length 0");
  return axis;
}

int nodeRotate(lua_State* L){
  SceneNode* node = checkNode(L, 1);
  return turn(L, node, LuaMath::rotation(checkAxis(L, 2), luaL_checknumber(L, 3)));
}

int nodeRotateObjectLocal(lua_State* L){
  SceneNode* node = checkNode(L, 1);
  return turn(L, node, LuaMath::rotation(checkAxis(L, 2), luaL_checknumber(L, 3)), true);
}

int nodeTranslate(lua_State* L){
  SceneNode* node = checkNode(L, 1);
  LuaMath::Vec way = LuaMath::checkVec3(L, 2);
  LuaMath::Transform local = LuaMath::fromMatrix(node->getTrafo());
  local.origin = local*way;
  node->setTrafo(LuaMath::toMatrix(local));
  return 0;
}

int nodeGlobalTranslate(lua_State* L){
  SceneNode* node = checkNode(L, 1);
  LuaMath::Vec way = LuaMath::checkVec3(L, 2);
  LuaMath::Transform global = globalOf(node);
  global.origin = {global.origin.x+way.x, global.origin.y+way.y, global.origin.z+way.z};
  setGlobal(node, global);
  return 0;
}

int nodeLookAt(lua_State* L){
  SceneNode* node = checkNode(L, 1);
  LuaMath::Vec target = LuaMath::checkVec3(L, 2);
  LuaMath::Vec up = lua_isnoneornil(L, 3) ? LuaMath::Vec{0, 1, 0} : LuaMath::checkVec3(L, 3);
  LuaMath::Transform global = globalOf(node);
  LuaMath::Vec way = {target.x-global.origin.x, target.y-global.origin.y, target.z-global.origin.z};
  if (LuaMath::length(way) == 0)
    return luaL_error(L, "the node is at the point it should look at");
  global.basis = LuaMath::scaled(LuaMath::lookingAt(way, up), LuaMath::scaleOf(global.basis));
  setGlobal(node, global);
  return 0;
}

int nodeToLocal(lua_State* L){
  SceneNode* node = checkNode(L, 1);
  LuaMath::pushVec3(L, LuaMath::inverse(globalOf(node))*LuaMath::checkVec3(L, 2));
  return 1;
}

int nodeToGlobal(lua_State* L){
  SceneNode* node = checkNode(L, 1);
  LuaMath::pushVec3(L, globalOf(node)*LuaMath::checkVec3(L, 2));
  return 1;
}

//! the level node at index, or the level (nullptr): what others can be added to
SceneNode* checkLevelNode(lua_State* L, int index){
  LuaNode* object = checkObject(L, index);
  if (object->node && !Impl::get(L).level->isLevelNode(object->node))
    luaL_error(L, "\"%s\" is a part of a model, not a node of the level", object->node->getName().c_str());
  return object->node;
}

int nodeInstantiate(lua_State* L){
  SceneNode* parent = checkLevelNode(L, 1);
  const char* file = luaL_checkstring(L, 2);
  Impl& impl = Impl::get(L);
  SceneNode* node = nullptr;
  {
    std::string error;
    size_t warnings = impl.level->getWarnings().size();
    if (endsWith(file, ".json"))
      node = impl.level->addScene(file, parent, &error);
    else
      node = impl.level->addModel(file, parent, &error);
    for (size_t i = warnings; i < impl.level->getWarnings().size(); ++i)
      impl.tell(GameScripts::Message::Warning, std::string(file)+": "+impl.level->getWarnings()[i]);
    if (!node)
      lua_pushfstring(L, "%s", error.c_str());
    else{
      impl.physics.add(node);
      impl.nodeSounds.add(node);
      impl.startBelow(node);
    }
  }
  if (!node)
    return raise(L);
  impl.pushNode(L, node);
  return 1;
}

int nodeAddNode(lua_State* L){
  SceneNode* parent = checkLevelNode(L, 1);
  const char* name = luaL_checkstring(L, 2);
  Impl& impl = Impl::get(L);
  impl.pushNode(L, impl.level->addEmpty(name, parent));
  return 1;
}

int nodeDuplicate(lua_State* L){
  SceneNode* node = checkLevelNode(L, 1);
  if (!node)
    return luaL_error(L, "the level can't be duplicated");
  Impl& impl = Impl::get(L);
  SceneNode* copy = impl.level->duplicate(node);
  impl.physics.add(copy);
  impl.nodeSounds.add(copy);
  impl.startBelow(copy);
  impl.pushNode(L, copy);
  return 1;
}

int nodeSetScript(lua_State* L){
  SceneNode* node = checkLevelNode(L, 1);
  const char* file = luaL_checkstring(L, 2);
  LuaNode* object = (LuaNode*)lua_touserdata(L, 1);
  if (!node)
    return luaL_error(L, "the level's script can't be changed while it runs");
  if (object->env != LUA_NOREF)
    return luaL_error(L, "\"%s\" has a script already", node->getName().c_str());
  Impl& impl = Impl::get(L);
  impl.level->getInfo(node)->script = file;
  if (Instance* instance = impl.load(node, file))
    impl.callReady(*instance);
  return 0;
}

int nodeQueueFree(lua_State* L){
  SceneNode* node = checkLevelNode(L, 1);
  if (!node)
    return luaL_error(L, "the level can't be freed: Game.changeLevel starts another one");
  std::vector<SceneNode*>& toFree = Impl::get(L).toFree;
  if (std::find(toFree.begin(), toFree.end(), node) == toFree.end())
    toFree.push_back(node);
  return 0;
}

int nodeConnect(lua_State* L){
  LuaNode* object = checkObject(L, 1);
  const char* signal = luaL_checkstring(L, 2);
  luaL_checktype(L, 3, LUA_TFUNCTION);
  Impl& impl = Impl::get(L);
  lua_pushvalue(L, 3);
  int function = luaL_ref(L, LUA_REGISTRYINDEX);
  Connection connection;
  connection.source = object->node;
  connection.signal = signal;
  connection.function = function;
  connection.owner = impl.current;
  impl.connections.push_back(connection);
  return 0;
}

int nodeDisconnect(lua_State* L){
  LuaNode* object = checkObject(L, 1);
  const char* signal = luaL_checkstring(L, 2);
  luaL_checktype(L, 3, LUA_TFUNCTION);
  for (Connection& connection : Impl::get(L).connections){
    if (connection.gone || connection.source != object->node || connection.signal != signal)
      continue;
    lua_rawgeti(L, LUA_REGISTRYINDEX, connection.function);
    if (lua_rawequal(L, -1, 3))
      connection.gone = true;
    lua_pop(L, 1);
  }
  return 0;
}

int nodeEmit(lua_State* L){
  LuaNode* object = checkObject(L, 1);
  const char* signal = luaL_checkstring(L, 2);
  luaL_checkstack(L, lua_gettop(L)+10, "too many arguments");
  Impl::get(L).emit(L, object->node, signal, 3);
  return 0;
}

// --- a node's body ---

Vec3f toFloats(const LuaMath::Vec& v){
  return Vec3f((float)v.x, (float)v.y, (float)v.z);
}

LuaMath::Vec toVec(const Vec3f& v){
  return {v.x, v.y, v.z};
}

//! a node that is a body of a type; what: that type in the error's words
SceneNode* checkBody(lua_State* L, int index, PhysicsBody::Type type, const char* what){
  SceneNode* node = checkNode(L, index);
  if (Impl::get(L).physics.getType(node) != type)
    luaL_error(L, "\"%s\" isn't %s", node->getName().c_str(), what);
  return node;
}

SceneNode* checkCharacter(lua_State* L){
  return checkBody(L, 1, PhysicsBody::Type::Character, "a character body");
}

SceneNode* checkRigid(lua_State* L){
  return checkBody(L, 1, PhysicsBody::Type::Rigid, "a rigid body");
}

int nodeMoveAndSlide(lua_State* L){
  SceneNode* node = checkCharacter(L);
  Impl& impl = Impl::get(L);
  lua_pushboolean(L, !impl.physics.moveAndSlide(node, impl.step).contacts.empty());
  return 1;
}

int nodeIsOnFloor(lua_State* L){
  SceneNode* node = checkCharacter(L);
  lua_pushboolean(L, Impl::get(L).physics.getMotion(node).onFloor);
  return 1;
}

int nodeIsOnWall(lua_State* L){
  SceneNode* node = checkCharacter(L);
  lua_pushboolean(L, Impl::get(L).physics.getMotion(node).onWall);
  return 1;
}

int nodeIsOnCeiling(lua_State* L){
  SceneNode* node = checkCharacter(L);
  lua_pushboolean(L, Impl::get(L).physics.getMotion(node).onCeiling);
  return 1;
}

int nodeGetFloorNormal(lua_State* L){
  SceneNode* node = checkCharacter(L);
  LuaMath::pushVec3(L, toVec(Impl::get(L).physics.getMotion(node).floorNormal));
  return 1;
}

int nodeGetWallNormal(lua_State* L){
  SceneNode* node = checkCharacter(L);
  LuaMath::pushVec3(L, toVec(Impl::get(L).physics.getMotion(node).wallNormal));
  return 1;
}

//! pushes what was hit: position, normal and collider (the body's node, or nil)
void pushHit(lua_State* L, const Vec3f& position, const Vec3f& normal, SceneNode* node){
  luaL_checkstack(L, 10, nullptr);
  lua_newtable(L);
  LuaMath::pushVec3(L, toVec(position));
  lua_setfield(L, -2, "position");
  LuaMath::pushVec3(L, toVec(normal));
  lua_setfield(L, -2, "normal");
  if (node){
    Impl::get(L).pushNode(L, node);
    lua_setfield(L, -2, "collider");
  }
}

int nodeGetSlideCollisions(lua_State* L){
  SceneNode* node = checkCharacter(L);
  Impl& impl = Impl::get(L);
  lua_newtable(L);
  int i = 0;
  for (const PhysicsWorld::Contact& contact : impl.physics.getMotion(node).contacts){
    pushHit(L, contact.position, contact.normal, impl.physics.getNode(contact.body));
    lua_rawseti(L, -2, ++i);
  }
  return 1;
}

int nodeGetGravity(lua_State* L){
  checkObject(L, 1);
  LuaMath::pushVec3(L, toVec(Impl::get(L).physics.getGravity()));
  return 1;
}

int nodeApplyImpulse(lua_State* L){
  SceneNode* node = checkRigid(L);
  LuaMath::Vec impulse = LuaMath::checkVec3(L, 2);
  bool central = lua_isnoneornil(L, 3);
  Vec3f offset = central ? Vec3f() : toFloats(LuaMath::checkVec3(L, 3));
  Impl::get(L).physics.applyImpulse(node, toFloats(impulse), central ? nullptr : &offset);
  return 0;
}

int nodeApplyForce(lua_State* L){
  SceneNode* node = checkRigid(L);
  LuaMath::Vec force = LuaMath::checkVec3(L, 2);
  bool central = lua_isnoneornil(L, 3);
  Vec3f offset = central ? Vec3f() : toFloats(LuaMath::checkVec3(L, 3));
  Impl::get(L).physics.applyForce(node, toFloats(force), central ? nullptr : &offset);
  return 0;
}

int nodeGetOverlappingBodies(lua_State* L){
  SceneNode* node = checkBody(L, 1, PhysicsBody::Type::Area, "an area");
  Impl& impl = Impl::get(L);
  lua_newtable(L);
  luaL_checkstack(L, 10, nullptr);
  int i = 0;
  for (SceneNode* body : impl.physics.getOverlaps(node)){
    impl.pushNode(L, body);
    lua_rawseti(L, -2, ++i);
  }
  return 1;
}

// --- a node's sound ---

SceneNode* checkSound(lua_State* L){
  SceneNode* node = checkNode(L, 1);
  if (!Impl::get(L).nodeSounds.getSource(node))
    luaL_error(L, "\"%s\" has no sound", node->getName().c_str());
  return node;
}

int nodePlay(lua_State* L){
  SceneNode* node = checkSound(L);
  double from = luaL_optnumber(L, 2, 0);
  Impl::get(L).nodeSounds.play(node, from);
  return 0;
}

int nodeStop(lua_State* L){
  Impl::get(L).nodeSounds.stop(checkSound(L));
  return 0;
}

int nodeSeek(lua_State* L){
  SceneNode* node = checkSound(L);
  double to = luaL_checknumber(L, 2);
  Impl::get(L).nodeSounds.seek(node, to);
  return 0;
}

int nodeGetPlaybackPosition(lua_State* L){
  SceneNode* node = checkSound(L);
  lua_pushnumber(L, Impl::get(L).nodeSounds.getPosition(node));
  return 1;
}

const luaL_Reg NODE_METHODS[] = {
  {"get", nodeGet}, {"has", nodeHas}, {"find", nodeFind}, {"findObjects", nodeFindObjects},
  {"getParent", nodeGetParent}, {"getChildren", nodeGetChildren},
  {"rotateX", nodeRotateX}, {"rotateY", nodeRotateY}, {"rotateZ", nodeRotateZ}, {"rotate", nodeRotate},
  {"rotateObjectLocal", nodeRotateObjectLocal}, {"translate", nodeTranslate}, {"globalTranslate", nodeGlobalTranslate},
  {"lookAt", nodeLookAt}, {"toLocal", nodeToLocal}, {"toGlobal", nodeToGlobal},
  {"instantiate", nodeInstantiate}, {"addNode", nodeAddNode}, {"duplicate", nodeDuplicate}, {"setScript", nodeSetScript},
  {"queueFree", nodeQueueFree},
  {"moveAndSlide", nodeMoveAndSlide}, {"isOnFloor", nodeIsOnFloor}, {"isOnWall", nodeIsOnWall}, {"isOnCeiling", nodeIsOnCeiling},
  {"getFloorNormal", nodeGetFloorNormal}, {"getWallNormal", nodeGetWallNormal}, {"getSlideCollisions", nodeGetSlideCollisions},
  {"getGravity", nodeGetGravity}, {"applyImpulse", nodeApplyImpulse}, {"applyForce", nodeApplyForce},
  {"getOverlappingBodies", nodeGetOverlappingBodies},
  {"play", nodePlay}, {"stop", nodeStop}, {"seek", nodeSeek}, {"getPlaybackPosition", nodeGetPlaybackPosition},
  {"connect", nodeConnect}, {"disconnect", nodeDisconnect}, {"emit", nodeEmit}, {nullptr, nullptr}};

int isInstanceValid(lua_State* L){
  LuaNode* object = (LuaNode*)luaL_testudata(L, 1, NODE);
  lua_pushboolean(L, object && !object->gone);
  return 1;
}

// --- Input ---

const char* checkAction(lua_State* L, int index){
  const char* action = luaL_checkstring(L, index);
  if (!Impl::get(L).input.hasAction(action))
    luaL_error(L, "the project has no input action \"%s\"", action);
  return action;
}

int inputIsActionPressed(lua_State* L){
  const char* action = checkAction(L, 1);
  lua_pushboolean(L, Impl::get(L).input.isPressed(action));
  return 1;
}

int inputIsActionJustPressed(lua_State* L){
  const char* action = checkAction(L, 1);
  Impl& impl = Impl::get(L);
  lua_pushboolean(L, impl.input.isJustPressed(action, impl.inPhysics));
  return 1;
}

int inputIsActionJustReleased(lua_State* L){
  const char* action = checkAction(L, 1);
  Impl& impl = Impl::get(L);
  lua_pushboolean(L, impl.input.isJustReleased(action, impl.inPhysics));
  return 1;
}

//! 1 for the second action, -1 for the first, 0 for both or none
double axis(lua_State* L, int index){
  const char* negative = checkAction(L, index);
  const char* positive = checkAction(L, index+1);
  GameInput& input = Impl::get(L).input;
  return (input.isPressed(positive) ? 1 : 0)-(input.isPressed(negative) ? 1 : 0);
}

int inputGetAxis(lua_State* L){
  lua_pushnumber(L, axis(L, 1));
  return 1;
}

int inputGetVector(lua_State* L){
  LuaMath::Vec v;
  v.x = axis(L, 1);
  v.y = axis(L, 3);
  //slanting isn't faster
  LuaMath::pushVec2(L, LuaMath::length(v) > 1 ? LuaMath::normalized(v) : v);
  return 1;
}

int inputIsKeyPressed(lua_State* L){
  const char* key = luaL_checkstring(L, 1);
  lua_pushboolean(L, Impl::get(L).input.isKeyPressed(key));
  return 1;
}

int inputIsPhysicalKeyPressed(lua_State* L){
  const char* key = luaL_checkstring(L, 1);
  lua_pushboolean(L, Impl::get(L).input.isPhysicalKeyPressed(key));
  return 1;
}

int inputIsMouseButtonPressed(lua_State* L){
  const char* button = luaL_checkstring(L, 1);
  lua_pushboolean(L, Impl::get(L).input.isMouseButtonPressed(button));
  return 1;
}

int inputGetMousePosition(lua_State* L){
  GameInput& input = Impl::get(L).input;
  LuaMath::pushVec2(L, {input.getMouseX(), input.getMouseY(), 0});
  return 1;
}

const char* const MOUSE_MODES[] = {"visible", "hidden", "captured", nullptr};

int inputSetMouseMode(lua_State* L){
  Impl::get(L).input.setMouseMode((GameInput::MouseMode)luaL_checkoption(L, 1, nullptr, MOUSE_MODES));
  return 0;
}

int inputGetMouseMode(lua_State* L){
  lua_pushstring(L, MOUSE_MODES[(int)Impl::get(L).input.getMouseMode()]);
  return 1;
}

const luaL_Reg INPUT[] = {
  {"isActionPressed", inputIsActionPressed}, {"isActionJustPressed", inputIsActionJustPressed}, {"isActionJustReleased", inputIsActionJustReleased},
  {"getAxis", inputGetAxis}, {"getVector", inputGetVector}, {"isKeyPressed", inputIsKeyPressed},
  {"isPhysicalKeyPressed", inputIsPhysicalKeyPressed}, {"isMouseButtonPressed", inputIsMouseButtonPressed},
  {"getMousePosition", inputGetMousePosition}, {"setMouseMode", inputSetMouseMode}, {"getMouseMode", inputGetMouseMode}, {nullptr, nullptr}};

// --- an event: a table with its values ---

const char* const EVENT_TYPES[] = {"key", "mouseButton", "mouseMotion"};

void pushEvent(lua_State* L, const GameEvent& event){
  lua_newtable(L);
  luaL_setmetatable(L, EVENT);
  lua_pushstring(L, EVENT_TYPES[(int)event.type]);
  lua_setfield(L, -2, "type");
  if (event.type == GameEvent::Type::Key){
    lua_pushstring(L, event.key.c_str());
    lua_setfield(L, -2, "key");
    lua_pushstring(L, event.physicalKey.c_str());
    lua_setfield(L, -2, "physicalKey");
    lua_pushboolean(L, event.echo);
    lua_setfield(L, -2, "echo");
  }
  else{
    LuaMath::pushVec2(L, {event.x, event.y, 0});
    lua_setfield(L, -2, "position");
  }
  if (event.type == GameEvent::Type::MouseButton){
    lua_pushstring(L, event.button.c_str());
    lua_setfield(L, -2, "button");
  }
  if (event.type == GameEvent::Type::MouseMotion){
    LuaMath::pushVec2(L, {event.dx, event.dy, 0});
    lua_setfield(L, -2, "relative");
  }
  else{
    lua_pushboolean(L, event.pressed);
    lua_setfield(L, -2, "pressed");
  }
}

//! whether the event at index 1 is of the action at index 2
bool isAction(lua_State* L){
  luaL_checktype(L, 1, LUA_TTABLE);
  const char* action = checkAction(L, 2);
  const char* names[4];
  const char* const fields[4] = {"type", "key", "physicalKey", "button"};
  for (int i = 0; i < 4; ++i){
    lua_pushstring(L, fields[i]);
    lua_rawget(L, 1);
    names[i] = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
  }
  bool matches;
  {
    GameEvent event;
    event.type = strcmp(names[0], EVENT_TYPES[0]) == 0 ? GameEvent::Type::Key :
      strcmp(names[0], EVENT_TYPES[1]) == 0 ? GameEvent::Type::MouseButton : GameEvent::Type::MouseMotion;
    event.key = names[1];
    event.physicalKey = names[2];
    event.button = names[3];
    matches = Impl::get(L).input.matches(event, action);
  }
  lua_pop(L, 4);
  return matches;
}

bool eventField(lua_State* L, const char* name){
  lua_pushstring(L, name);
  lua_rawget(L, 1);
  bool value = lua_toboolean(L, -1) != 0;
  lua_pop(L, 1);
  return value;
}

int eventIsAction(lua_State* L){
  lua_pushboolean(L, isAction(L));
  return 1;
}

int eventIsActionPressed(lua_State* L){
  //a held key's repetitions only if they're asked for
  bool echo = lua_toboolean(L, 3) != 0;
  lua_pushboolean(L, isAction(L) && eventField(L, "pressed") && (echo || !eventField(L, "echo")));
  return 1;
}

int eventIsActionReleased(lua_State* L){
  lua_pushboolean(L, isAction(L) && !eventField(L, "pressed"));
  return 1;
}

int eventSetHandled(lua_State* L){
  luaL_checktype(L, 1, LUA_TTABLE);
  lua_pushboolean(L, 1);
  lua_setfield(L, 1, "handled");
  return 0;
}

const luaL_Reg EVENT_METHODS[] = {
  {"isAction", eventIsAction}, {"isActionPressed", eventIsActionPressed}, {"isActionReleased", eventIsActionReleased},
  {"setHandled", eventSetHandled}, {nullptr, nullptr}};

// --- Timer ---

int addTimer(lua_State* L, bool repeat){
  double seconds = luaL_checknumber(L, 1);
  luaL_checktype(L, 2, LUA_TFUNCTION);
  if (repeat && !(seconds > 0))
    return luaL_error(L, "the interval must be longer than 0");
  Impl& impl = Impl::get(L);
  int* id = (int*)lua_newuserdatauv(L, sizeof(int), 0);
  *id = impl.nextTimer++;
  luaL_setmetatable(L, TIMER);
  lua_pushvalue(L, 2);
  Timer timer;
  timer.id = *id;
  timer.due = impl.time+(std::max)(0.0, seconds);
  timer.interval = repeat ? seconds : 0;
  timer.function = luaL_ref(L, LUA_REGISTRYINDEX);
  timer.owner = impl.current;
  impl.timers.push_back(timer);
  return 1;
}

int timerAfter(lua_State* L){
  return addTimer(L, false);
}

int timerEvery(lua_State* L){
  return addTimer(L, true);
}

int timerStop(lua_State* L){
  int id = *(int*)luaL_checkudata(L, 1, TIMER);
  for (Timer& timer : Impl::get(L).timers)
    timer.gone = timer.gone || timer.id == id;
  return 0;
}

const luaL_Reg TIMERS[] = {{"after", timerAfter}, {"every", timerEvery}, {nullptr, nullptr}};
const luaL_Reg TIMER_METHODS[] = {{"stop", timerStop}, {nullptr, nullptr}};

// --- Physics ---

//! the first body between two points: position, normal and collider; nil if there's none
int physicsIntersectRay(lua_State* L){
  LuaMath::Vec from = LuaMath::checkVec3(L, 1);
  LuaMath::Vec to = LuaMath::checkVec3(L, 2);
  unsigned mask = ~0u;
  int count = 0;
  lua_settop(L, 3);
  if (!lua_isnil(L, 3)){
    luaL_checktype(L, 3, LUA_TTABLE);
    if (lua_getfield(L, 3, "mask") != LUA_TNIL){
      luaL_argcheck(L, lua_isinteger(L, -1), 3, "its mask isn't an integer");
      mask = (unsigned)lua_tointeger(L, -1);
    }
    lua_pop(L, 1);
    if (lua_getfield(L, 3, "exclude") != LUA_TNIL){
      luaL_argcheck(L, lua_istable(L, -1), 3, "its exclude isn't a list of nodes");
      count = (int)lua_rawlen(L, -1);
      for (int i = 1; i <= count; ++i){
        lua_rawgeti(L, -1, i);
        luaL_argcheck(L, luaL_testudata(L, -1, NODE), 3, "its exclude isn't a list of nodes");
        lua_pop(L, 1);
      }
    }
  }
  //the list, if there is one, is at index 4
  GamePhysics::RayHit hit;
  bool found;
  {
    std::vector<const SceneNode*> exclude;
    for (int i = 1; i <= count; ++i){
      lua_rawgeti(L, 4, i);
      //nullptr for one that was freed
      exclude.push_back(((LuaNode*)lua_touserdata(L, -1))->node);
      lua_pop(L, 1);
    }
    found = Impl::get(L).physics.castRay(toFloats(from), toFloats(to), hit, mask, exclude);
  }
  if (found)
    pushHit(L, hit.position, hit.normal, hit.node);
  else
    lua_pushnil(L);
  return 1;
}

const luaL_Reg PHYSICS[] = {{"intersectRay", physicsIntersectRay}, {nullptr, nullptr}};

// --- Sound ---

int soundPlay(lua_State* L){
  const char* file = luaL_checkstring(L, 1);
  float volume = (float)luaL_optnumber(L, 2, 1);
  float pitch = (float)luaL_optnumber(L, 3, 1);
  if (!Assets::exists(file))
    return luaL_error(L, "there is no sound %s", file);
  Audio* out = audio();
  if (!out)
    return 0;
  SoundId& sound = Impl::get(L).sounds[file];
  if (sound == 0)
    sound = out->loadSound(file);
  if (sound == 0)
    return luaL_error(L, "%s can't be read as a sound", file);
  out->playSound(sound, volume, pitch);
  return 0;
}

int soundPlayMusic(lua_State* L){
  const char* file = luaL_checkstring(L, 1);
  bool loop = lua_isnoneornil(L, 2) || lua_toboolean(L, 2);
  float fade = (float)luaL_optnumber(L, 3, 0);
  if (!Assets::exists(file))
    return luaL_error(L, "there is no music %s", file);
  Audio* out = audio();
  if (out && !out->playMusic(file, loop, fade))
    return luaL_error(L, "%s can't be read as music", file);
  return 0;
}

int soundStopMusic(lua_State* L){
  float fade = (float)luaL_optnumber(L, 1, 0);
  if (Audio* out = audio())
    out->stopMusic(fade);
  return 0;
}

const luaL_Reg SOUND[] = {{"play", soundPlay}, {"playMusic", soundPlayMusic}, {"stopMusic", soundStopMusic}, {nullptr, nullptr}};

// --- Game ---

int gameChangeLevel(lua_State* L){
  const char* file = luaL_checkstring(L, 1);
  if (!Assets::exists(file))
    return luaL_error(L, "there is no level %s", file);
  Impl::get(L).nextLevel = file;
  return 0;
}

int gameReloadLevel(lua_State* L){
  Impl& impl = Impl::get(L);
  impl.nextLevel = impl.levelFile;
  return 0;
}

int gameGetLevel(lua_State* L){
  lua_pushstring(L, Impl::get(L).levelFile.c_str());
  return 1;
}

int gameGetTime(lua_State* L){
  lua_pushnumber(L, Impl::get(L).time);
  return 1;
}

int gameGetViewSize(lua_State* L){
  GameInput& input = Impl::get(L).input;
  LuaMath::pushVec2(L, {(double)input.getViewWidth(), (double)input.getViewHeight(), 0});
  return 1;
}

int gameQuit(lua_State* L){
  Impl::get(L).quitting = true;
  return 0;
}

const luaL_Reg GAME[] = {{"changeLevel", gameChangeLevel}, {"reloadLevel", gameReloadLevel}, {"getLevel", gameGetLevel},
  {"getTime", gameGetTime}, {"getViewSize", gameGetViewSize}, {"quit", gameQuit}, {nullptr, nullptr}};

// --- Lua's own functions that are different in a game ---

int print(lua_State* L){
  int count = lua_gettop(L);
  luaL_Buffer buffer;
  luaL_buffinit(L, &buffer);
  for (int i = 1; i <= count; ++i){
    if (i > 1)
      luaL_addchar(&buffer, '\t');
    luaL_tolstring(L, i, nullptr);
    luaL_addvalue(&buffer);
  }
  luaL_pushresult(&buffer);
  Impl::get(L).tell(GameScripts::Message::Print, lua_tostring(L, -1));
  return 0;
}

//! warn: its pieces come one by one
void warning(void* data, const char* message, int more){
  Impl& impl = *(Impl*)data;
  impl.warning += message;
  if (more)
    return;
  impl.tell(GameScripts::Message::Warning, impl.warning);
  impl.warning.clear();
}

//! require looks for its modules among the assets: "lib.items" is lib/items.lua
int searchModule(lua_State* L){
  const char* name = luaL_checkstring(L, 1);
  const char* path = luaL_gsub(L, name, ".", "/");
  path = lua_pushfstring(L, "%s.lua", path);
  int found = 0;
  {
    std::string text;
    if (Assets::loadText(path, text))
      found = Impl::pushChunk(L, path, text) ? 1 : -1;
  }
  if (found < 0)
    return lua_error(L);
  if (found == 0){
    lua_pushfstring(L, "no file %s in the game", path);
    return 1;
  }
  lua_pushstring(L, path);
  return 2;
}

//! a type's metatable whose values have functions
void newType(lua_State* L, const char* name, const luaL_Reg* methods){
  luaL_newmetatable(L, name);
  lua_newtable(L);
  luaL_setfuncs(L, methods, 0);
  lua_setfield(L, -2, "__index");
  lua_pop(L, 1);
}

void newLibrary(lua_State* L, const char* name, const luaL_Reg* functions){
  lua_newtable(L);
  luaL_setfuncs(L, functions, 0);
  lua_setglobal(L, name);
}

}

void GameScripts::Impl::open(unsigned seed){
  close();
  //the seed also decides the order of a table's keys
  lua_State* S = lua_newstate(allocate, nullptr, seed);
  if (!S)
    return;
  if (seed == 0){
    unsigned random = luaL_makeseed(S);
    lua_close(S);
    S = lua_newstate(allocate, nullptr, random);
    if (!S)
      return;
  }
  L = S;
  *(Impl**)lua_getextraspace(L) = this;
  luaL_openlibs(L);
  lua_setwarnf(L, CGE::warning, this);
  if (seed != 0){
    lua_getglobal(L, "math");
    lua_getfield(L, -1, "randomseed");
    lua_pushinteger(L, seed);
    lua_call(L, 1, 0);
    lua_pop(L, 1);
  }
  lua_pushcfunction(L, print);
  lua_setglobal(L, "print");
  //these read plain files, not the assets
  for (const char* name : {"dofile", "loadfile"}){
    lua_pushnil(L);
    lua_setglobal(L, name);
  }
  //Game.quit ends the game in order
  lua_getglobal(L, "os");
  lua_pushnil(L);
  lua_setfield(L, -2, "exit");
  lua_pop(L, 1);
  lua_getglobal(L, "package");
  lua_getfield(L, -1, "searchers");
  lua_pushcfunction(L, searchModule);
  lua_rawseti(L, -2, 2);
  for (int i = (int)lua_rawlen(L, -1); i > 2; --i){
    lua_pushnil(L);
    lua_rawseti(L, -2, i);
  }
  lua_pop(L, 2);

  LuaMath::open(L);
  luaL_newmetatable(L, NODE);
  lua_newtable(L);
  luaL_setfuncs(L, NODE_METHODS, 0);
  lua_pushcclosure(L, nodeIndex, 1);
  lua_setfield(L, -2, "__index");
  lua_pushcfunction(L, nodeNewIndex);
  lua_setfield(L, -2, "__newindex");
  lua_pushcfunction(L, nodeToString);
  lua_setfield(L, -2, "__tostring");
  lua_pop(L, 1);
  newType(L, TIMER, TIMER_METHODS);
  newType(L, EVENT, EVENT_METHODS);
  newLibrary(L, "Input", INPUT);
  newLibrary(L, "Timer", TIMERS);
  newLibrary(L, "Physics", PHYSICS);
  newLibrary(L, "Sound", SOUND);
  newLibrary(L, "Game", GAME);
  lua_pushcfunction(L, isInstanceValid);
  lua_setglobal(L, "isInstanceValid");

  lua_newtable(L);
  nodes = luaL_ref(L, LUA_REGISTRYINDEX);
  lua_newtable(L);
  lua_pushglobaltable(L);
  lua_setfield(L, -2, "__index");
  envMeta = luaL_ref(L, LUA_REGISTRYINDEX);
}

void GameScripts::Impl::stop(){
  if (level){
    //a module may still have the nodes
    forgetAll();
    level = nullptr;
  }
  if (L){
    for (const std::unique_ptr<Instance>& instance : instances)
      luaL_unref(L, LUA_REGISTRYINDEX, instance->env);
    for (const Timer& timer : timers)
      luaL_unref(L, LUA_REGISTRYINDEX, timer.function);
    for (const Connection& connection : connections)
      luaL_unref(L, LUA_REGISTRYINDEX, connection.function);
    lua_pushnil(L);
    lua_setglobal(L, "level");
  }
  instances.clear();
  order.clear();
  orderDirty = true;
  timers.clear();
  connections.clear();
  toFree.clear();
  reported.clear();
  levelFile.clear();
  nextLevel.clear();
  quitting = false;
  time = 0;
  step = 0;
}

void GameScripts::Impl::close(){
  stop();
  if (Audio* out = audio()){
    for (const auto& sound : sounds)
      out->unloadSound(sound.second);
    if (L)
      out->stopMusic();
  }
  sounds.clear();
  if (L)
    lua_close(L);
  L = nullptr;
}

GameScripts::GameScripts(GameInput& input, GamePhysics& physics, GameSounds& sounds) : mImpl(new Impl(input, physics, sounds)){
}

GameScripts::~GameScripts(){
  close();
}

void GameScripts::setOutput(const Output& output){
  mImpl->output = output;
}

void GameScripts::open(unsigned seed){
  mImpl->open(seed);
}

void GameScripts::close(){
  mImpl->close();
}

void GameScripts::start(Level& level, const std::string& file){
  stop();
  if (!mImpl->L)
    return;
  mImpl->level = &level;
  mImpl->levelFile = file;
  mImpl->pushNode(mImpl->L, nullptr);
  lua_setglobal(mImpl->L, "level");
  mImpl->startBelow(nullptr);
  mImpl->cleanUp();
}

void GameScripts::stop(){
  mImpl->stop();
}

void GameScripts::event(const GameEvent& event){
  if (!mImpl->level)
    return;
  lua_State* L = mImpl->L;
  pushEvent(L, event);
  bool unhandled = mImpl->callEvent(CallbackInput);
  if (unhandled && event.type == GameEvent::Type::Key)
    unhandled = mImpl->callEvent(CallbackUnhandledKeyInput);
  if (unhandled)
    mImpl->callEvent(CallbackUnhandledInput);
  lua_pop(L, 1);
  mImpl->cleanUp();
}

void GameScripts::physicsProcess(double dt){
  if (!mImpl->level)
    return;
  mImpl->inPhysics = true;
  mImpl->step = dt;
  mImpl->callStep(CallbackPhysicsProcess, dt);
  mImpl->inPhysics = false;
  mImpl->cleanUp();
}

void GameScripts::areaEvents(){
  if (!mImpl->level || mImpl->physics.getAreaEvents().empty())
    return;
  lua_State* L = mImpl->L;
  lua_checkstack(L, 40);
  mImpl->inPhysics = true;
  for (const GamePhysics::AreaEvent& event : std::vector<GamePhysics::AreaEvent>(mImpl->physics.getAreaEvents())){
    mImpl->pushNode(L, event.body);
    mImpl->emit(L, event.area, event.entered ? "bodyEntered" : "bodyExited", lua_gettop(L));
    lua_pop(L, 1);
  }
  mImpl->inPhysics = false;
  mImpl->cleanUp();
}

void GameScripts::soundEvents(){
  if (!mImpl->level || mImpl->nodeSounds.getFinished().empty())
    return;
  lua_State* L = mImpl->L;
  lua_checkstack(L, 40);
  //a copy: a function may start another sound. The nodes go only in cleanUp
  for (SceneNode* node : std::vector<SceneNode*>(mImpl->nodeSounds.getFinished()))
    mImpl->emit(L, node, "finished", lua_gettop(L)+1);
  mImpl->cleanUp();
}

void GameScripts::process(double dt){
  if (!mImpl->level)
    return;
  mImpl->time += dt;
  mImpl->step = dt;
  mImpl->runTimers();
  mImpl->callStep(CallbackProcess, dt);
  mImpl->cleanUp();
}

const std::string& GameScripts::getNextLevel() const{
  return mImpl->nextLevel;
}

void GameScripts::forgetNextLevel(){
  mImpl->nextLevel.clear();
}

bool GameScripts::isQuitting() const{
  return mImpl->quitting;
}

}
