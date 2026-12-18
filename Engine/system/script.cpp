
#include "engine.h"
#include "script.h"
#include "file.h"
#include "../platform/assets.h"
#include "../platform/platform_internal.h"

using std::string;

namespace CGE{

TR_CHANNEL(CGE_Script);

Script* Script::scr_ = nullptr;

Script::Script() : L(0) {
}

Script::~Script(){
	if (L)
		lua_close(L);
}

//void Script::init(){
//  scr_ = new Script();
//}

void Script::initEnv(){
  TR_USE(CGE_Script);
  TR_INFO("Initialize Lua Scripting environment");
	L = luaL_newstate();
  // Lua 5.2: the libraries become globals only through luaL_requiref
  luaL_requiref(L, "_G", luaopen_base, 1);
  lua_pop(L, 1);
  luaL_requiref(L, "table", luaopen_table, 1);
  lua_pop(L, 1);
  luaL_requiref(L, "io", luaopen_io, 1);
  lua_pop(L, 1);
  luaL_requiref(L, "string", luaopen_string, 1);
  lua_pop(L, 1);
  luaL_requiref(L, "math", luaopen_math, 1);
  lua_pop(L, 1);
  //engine.ini can choose settings by platform
#if defined(__EMSCRIPTEN__)
  lua_pushstring(L, "web");
#elif defined(ANDROID)
  lua_pushstring(L, "android");
#elif defined(WIN32)
  lua_pushstring(L, "windows");
#else
  lua_pushstring(L, "linux");
#endif
  lua_setglobal(L, "platform");

  //engine.ini is an asset (in the APK on Android)
  std::string ini;
  bool loaded = Assets::loadText("engine.ini", ini);
  //applications started from any folder (e.g. with a document) have it next
  //to the executable, which then is the asset folder
  std::string exeDir = PlatformInternal::getExecutableDir();
  if (!loaded && Assets::getRoot().empty() && !exeDir.empty()
      && Assets::loadText(exeDir + "/engine.ini", ini)){
    loaded = true;
    Assets::setRoot(exeDir);
    TR_INFO("Using engine.ini and the assets in %s", exeDir.c_str());
  }
  if (!loaded){
    TR_WARN("Cannot load engine.ini");
  }
  else if (luaL_loadbuffer(L, ini.data(), ini.size(), "engine.ini") || lua_pcall(L,0,0,0)){
    TR_WARN("Cannot load engine.ini: %s", lua_tostring(L, -1));
  }
}

int Script::getNumberSetting(const string& name, bool* exists){
  TR_USE(CGE_Script);
  lua_getglobal(L, name.c_str());
  if (!lua_isnumber(L,-1)){
    //a caller that asks whether it exists has a default for a missing setting
    if (!exists || !lua_isnil(L,-1))
      TR_WARN("Lua_Error: %s is no number.", name.c_str());
    if (exists)
      *exists = false;
    lua_pop(L, 1);
    return 0;
  }
  if (exists)
    *exists = true;
  int ret = (int)lua_tonumber(L,-1);
  lua_pop(L, 1);
  return ret;
}

bool Script::getBoolSetting(const string& name, bool* exists){
  TR_USE(CGE_Script);
  lua_getglobal(L, name.c_str());
  if (!lua_isboolean(L,-1)){
    //a caller that asks whether it exists has a default for a missing setting
    if (!exists || !lua_isnil(L,-1))
      TR_WARN("Lua_Error: %s is no boolean.", name.c_str());
    if (exists)
      *exists = false;
    lua_pop(L, 1);
    return false;
  }
  if (exists)
    *exists = true;
  bool ret = lua_toboolean(L,-1) != 0;
  lua_pop(L, 1);
  return ret;
}

string Script::getStringSetting(const string& name, bool warnIfMissing){
  TR_USE(CGE_Script);
  lua_getglobal(L, name.c_str());
  if (!lua_isstring(L,-1)){
    if (warnIfMissing)
      TR_WARN("Lua_Error: %s is no string.", name.c_str());
    lua_pop(L, 1);
    return "";
  }
  string ret = string(lua_tostring(L,-1));
  lua_pop(L, 1);
  return ret;
}

float Script::getRealSetting(const string& name){
  TR_USE(CGE_Script);
  lua_getglobal(L, name.c_str());
  if (!lua_isnumber(L,-1)){
    TR_WARN("Lua_Error: %s is no string.", name.c_str());
    lua_pop(L, 1);
    return 0;
  }
  float ret = (float)lua_tonumber(L,-1);
  lua_pop(L, 1);
  return ret;
}

}