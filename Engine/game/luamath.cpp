#include "luamath.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

extern "C"{
#include <lua.h>
#include <lauxlib.h>
#include <lualib.h>
}

// These functions are called by Lua, whose errors leave them by longjmp: no
// object with a destructor may be alive where one can be raised.

namespace CGE{

namespace LuaMath{

double length(const Vec& v){
  return std::sqrt(v.x*v.x+v.y*v.y+v.z*v.z);
}

namespace{

double dot(const Vec& a, const Vec& b){
  return a.x*b.x+a.y*b.y+a.z*b.z;
}

Vec plus(const Vec& a, const Vec& b, double factor = 1){
  return {a.x+b.x*factor, a.y+b.y*factor, a.z+b.z*factor};
}

Vec times(const Vec& v, double factor){
  return {v.x*factor, v.y*factor, v.z*factor};
}

double determinant(const Basis& b){
  return dot(b.axis[0], cross(b.axis[1], b.axis[2]));
}

}

Vec normalized(const Vec& v){
  double len = length(v);
  return len > 0 ? times(v, 1/len) : Vec();
}

Vec cross(const Vec& a, const Vec& b){
  return {a.y*b.z-a.z*b.y, a.z*b.x-a.x*b.z, a.x*b.y-a.y*b.x};
}

Vec operator*(const Basis& basis, const Vec& v){
  return plus(plus(times(basis.axis[0], v.x), basis.axis[1], v.y), basis.axis[2], v.z);
}

Basis operator*(const Basis& a, const Basis& b){
  Basis result;
  for (int i = 0; i < 3; ++i)
    result.axis[i] = a*b.axis[i];
  return result;
}

Vec operator*(const Transform& transform, const Vec& v){
  return plus(transform.basis*v, transform.origin);
}

Transform operator*(const Transform& a, const Transform& b){
  Transform result;
  result.basis = a.basis*b.basis;
  result.origin = a*b.origin;
  return result;
}

Basis inverse(const Basis& basis){
  double det = determinant(basis);
  Basis result;
  if (det == 0)
    return result;
  //the rows of the inverse
  Vec rows[3] = {
    times(cross(basis.axis[1], basis.axis[2]), 1/det),
    times(cross(basis.axis[2], basis.axis[0]), 1/det),
    times(cross(basis.axis[0], basis.axis[1]), 1/det),
  };
  result.axis[0] = {rows[0].x, rows[1].x, rows[2].x};
  result.axis[1] = {rows[0].y, rows[1].y, rows[2].y};
  result.axis[2] = {rows[0].z, rows[1].z, rows[2].z};
  return result;
}

Transform inverse(const Transform& transform){
  Transform result;
  result.basis = inverse(transform.basis);
  result.origin = times(result.basis*transform.origin, -1);
  return result;
}

Basis rotation(const Vec& axis, double angle){
  Vec a = normalized(axis);
  double s = std::sin(angle);
  double c = std::cos(angle);
  double t = 1-c;
  Basis result;
  result.axis[0] = {t*a.x*a.x+c, t*a.x*a.y+s*a.z, t*a.x*a.z-s*a.y};
  result.axis[1] = {t*a.x*a.y-s*a.z, t*a.y*a.y+c, t*a.y*a.z+s*a.x};
  result.axis[2] = {t*a.x*a.z+s*a.y, t*a.y*a.z-s*a.x, t*a.z*a.z+c};
  return result;
}

Basis fromEuler(const Vec& angles){
  return rotation({0, 1, 0}, angles.y)*rotation({1, 0, 0}, angles.x)*rotation({0, 0, 1}, angles.z);
}

Vec toEuler(const Basis& basis){
  Basis b = orthonormalized(basis);
  const double EPS = 1e-6;
  //the matrices are floats, which come no nearer to a right angle
  const double RIGHT = 1-1e-7;
  //row 1 of the columns
  double r01 = b.axis[1].x, r00 = b.axis[0].x;
  double m = b.axis[2].y;
  if (m >= RIGHT)
    return {-std::acos(-1.0)/2, -std::atan2(r01, r00), 0};
  if (m <= -RIGHT)
    return {std::acos(-1.0)/2, std::atan2(r01, r00), 0};
  //a turn around x alone keeps its angle beyond 90 degrees, so that a script can clamp it
  if (std::fabs(b.axis[0].y) < EPS && std::fabs(b.axis[0].z) < EPS && std::fabs(r01) < EPS &&
      std::fabs(b.axis[2].x) < EPS && std::fabs(r00-1) < EPS)
    return {std::atan2(-m, b.axis[1].y), 0, 0};
  return {std::asin(-m), std::atan2(b.axis[2].x, b.axis[2].z), std::atan2(b.axis[0].y, b.axis[1].y)};
}

Vec scaleOf(const Basis& basis){
  double sign = determinant(basis) < 0 ? -1 : 1;
  return {sign*length(basis.axis[0]), sign*length(basis.axis[1]), sign*length(basis.axis[2])};
}

Basis scaled(const Basis& turn, const Vec& scale){
  Basis result;
  result.axis[0] = times(turn.axis[0], scale.x);
  result.axis[1] = times(turn.axis[1], scale.y);
  result.axis[2] = times(turn.axis[2], scale.z);
  return result;
}

Basis orthonormalized(const Basis& basis){
  //a basis that mirrors is a turn times a negative scale
  double sign = determinant(basis) < 0 ? -1 : 1;
  Basis result;
  result.axis[0] = normalized(times(basis.axis[0], sign));
  Vec y = times(basis.axis[1], sign);
  result.axis[1] = normalized(plus(y, result.axis[0], -dot(result.axis[0], y)));
  result.axis[2] = cross(result.axis[0], result.axis[1]);
  return result;
}

Basis lookingAt(const Vec& direction, const Vec& up){
  Basis result;
  result.axis[2] = times(normalized(direction), -1);
  Vec side = cross(up, result.axis[2]);
  //looking along up: any side will do
  if (length(side) < 1e-9)
    side = cross(std::fabs(result.axis[2].x) < 0.9 ? Vec{1, 0, 0} : Vec{0, 0, 1}, result.axis[2]);
  result.axis[0] = normalized(side);
  result.axis[1] = cross(result.axis[2], result.axis[0]);
  return result;
}

Transform fromMatrix(const Matrix& matrix){
  const float* m = matrix.getData();
  Transform result;
  for (int i = 0; i < 3; ++i)
    result.basis.axis[i] = {m[i*4], m[i*4+1], m[i*4+2]};
  result.origin = {m[12], m[13], m[14]};
  return result;
}

Matrix toMatrix(const Transform& transform){
  float m[16];
  const Vec columns[4] = {transform.basis.axis[0], transform.basis.axis[1], transform.basis.axis[2], transform.origin};
  for (int i = 0; i < 4; ++i){
    m[i*4] = (float)columns[i].x;
    m[i*4+1] = (float)columns[i].y;
    m[i*4+2] = (float)columns[i].z;
    m[i*4+3] = i == 3 ? 1.0f : 0.0f;
  }
  return Matrix(m);
}

// --- Lua ---

namespace{

const char* const VEC2 = "Vec2";
const char* const VEC3 = "Vec3";
const char* const BASIS = "Basis";
const char* const TRANSFORM = "Transform";

//! a vector as a userdatum; the user values of a bound one are its owner and the property's name
struct LuaVec{
  Vec v;
  enum class State{
    Free,
    //! a property of an object, which changes with it
    Bound,
    //! read out of a basis or a transform, which can't be changed in part
    Part,
  } state;
};

void pushVec(lua_State* L, const Vec& v, bool two, LuaVec::State state = LuaVec::State::Free){
  LuaVec* vec = (LuaVec*)lua_newuserdatauv(L, sizeof(LuaVec), state == LuaVec::State::Bound ? 2 : 0);
  vec->v = v;
  if (two)
    vec->v.z = 0;
  vec->state = state;
  luaL_setmetatable(L, two ? VEC2 : VEC3);
}

//! the vectors' functions have as their upvalue whether they are Vec2's
bool isTwo(lua_State* L){
  return lua_toboolean(L, lua_upvalueindex(1)) != 0;
}

Vec checkVec(lua_State* L, int index){
  return ((LuaVec*)luaL_checkudata(L, index, isTwo(L) ? VEC2 : VEC3))->v;
}

int returnVec(lua_State* L, const Vec& v){
  pushVec(L, v, isTwo(L));
  return 1;
}

double* component(LuaVec* vec, const char* key, bool two){
  if (key[0] == '\0' || key[1] != '\0')
    return nullptr;
  switch (key[0]){
    case 'x': return &vec->v.x;
    case 'y': return &vec->v.y;
    case 'z': return two ? nullptr : &vec->v.z;
    default: return nullptr;
  }
}

int vecNew(lua_State* L){
  //called as Vec3(...): the first argument is the table Vec3
  bool two = isTwo(L);
  if (lua_gettop(L) == 2 && lua_isuserdata(L, 2))
    return returnVec(L, checkVec(L, 2));
  Vec v;
  if (lua_gettop(L) > 1){
    v.x = luaL_checknumber(L, 2);
    v.y = luaL_checknumber(L, 3);
    v.z = two ? 0 : luaL_checknumber(L, 4);
  }
  return returnVec(L, v);
}

int vecIndex(lua_State* L){
  LuaVec* vec = (LuaVec*)luaL_checkudata(L, 1, isTwo(L) ? VEC2 : VEC3);
  if (lua_type(L, 2) == LUA_TSTRING){
    if (const double* value = component(vec, lua_tostring(L, 2), isTwo(L))){
      lua_pushnumber(L, *value);
      return 1;
    }
  }
  //a method
  lua_pushvalue(L, 2);
  lua_rawget(L, lua_upvalueindex(2));
  return 1;
}

int vecNewIndex(lua_State* L){
  bool two = isTwo(L);
  LuaVec* vec = (LuaVec*)luaL_checkudata(L, 1, two ? VEC2 : VEC3);
  const char* key = luaL_checkstring(L, 2);
  double* target = component(vec, key, two);
  if (!target)
    return luaL_error(L, "a %s has no \"%s\"", two ? VEC2 : VEC3, key);
  double value = luaL_checknumber(L, 3);
  if (vec->state == LuaVec::State::Part)
    return luaL_error(L, "this vector is a part of a Basis or Transform, which can't be changed in part: change a copy (Vec3(v)) and make a new one");
  *target = value;
  if (vec->state != LuaVec::State::Bound)
    return 0;
  //the property as it is now, with this part changed
  lua_getiuservalue(L, 1, 1);
  lua_getiuservalue(L, 1, 2);
  lua_pushvalue(L, -1);
  lua_gettable(L, -3);
  LuaVec* now = (LuaVec*)luaL_checkudata(L, -1, VEC3);
  *component(now, key, false) = value;
  lua_settable(L, -3);
  return 0;
}

int vecEq(lua_State* L){
  const char* name = isTwo(L) ? VEC2 : VEC3;
  LuaVec* a = (LuaVec*)luaL_testudata(L, 1, name);
  LuaVec* b = (LuaVec*)luaL_testudata(L, 2, name);
  lua_pushboolean(L, a && b && a->v.x == b->v.x && a->v.y == b->v.y && a->v.z == b->v.z);
  return 1;
}

int vecToString(lua_State* L){
  Vec v = checkVec(L, 1);
  char text[128];
  if (isTwo(L))
    snprintf(text, sizeof(text), "(%.6g, %.6g)", v.x, v.y);
  else
    snprintf(text, sizeof(text), "(%.6g, %.6g, %.6g)", v.x, v.y, v.z);
  lua_pushstring(L, text);
  return 1;
}

int vecAdd(lua_State* L){
  return returnVec(L, plus(checkVec(L, 1), checkVec(L, 2)));
}

int vecSub(lua_State* L){
  return returnVec(L, plus(checkVec(L, 1), checkVec(L, 2), -1));
}

int vecMul(lua_State* L){
  if (lua_type(L, 1) == LUA_TNUMBER)
    return returnVec(L, times(checkVec(L, 2), lua_tonumber(L, 1)));
  Vec a = checkVec(L, 1);
  if (lua_type(L, 2) == LUA_TNUMBER)
    return returnVec(L, times(a, lua_tonumber(L, 2)));
  Vec b = checkVec(L, 2);
  return returnVec(L, {a.x*b.x, a.y*b.y, a.z*b.z});
}

int vecDiv(lua_State* L){
  Vec a = checkVec(L, 1);
  if (lua_type(L, 2) == LUA_TNUMBER){
    double d = lua_tonumber(L, 2);
    return returnVec(L, {a.x/d, a.y/d, isTwo(L) ? 0 : a.z/d});
  }
  Vec b = checkVec(L, 2);
  return returnVec(L, {a.x/b.x, a.y/b.y, isTwo(L) ? 0 : a.z/b.z});
}

int vecUnm(lua_State* L){
  return returnVec(L, times(checkVec(L, 1), -1));
}

int vecLength(lua_State* L){
  lua_pushnumber(L, length(checkVec(L, 1)));
  return 1;
}

int vecLengthSquared(lua_State* L){
  Vec v = checkVec(L, 1);
  lua_pushnumber(L, dot(v, v));
  return 1;
}

int vecNormalized(lua_State* L){
  return returnVec(L, normalized(checkVec(L, 1)));
}

int vecDot(lua_State* L){
  lua_pushnumber(L, dot(checkVec(L, 1), checkVec(L, 2)));
  return 1;
}

int vecCross(lua_State* L){
  Vec c = cross(checkVec(L, 1), checkVec(L, 2));
  //of two Vec2: a number, as in Godot
  if (isTwo(L)){
    lua_pushnumber(L, c.z);
    return 1;
  }
  return returnVec(L, c);
}

int vecDistanceTo(lua_State* L){
  lua_pushnumber(L, length(plus(checkVec(L, 1), checkVec(L, 2), -1)));
  return 1;
}

int vecDirectionTo(lua_State* L){
  return returnVec(L, normalized(plus(checkVec(L, 2), checkVec(L, 1), -1)));
}

int vecAngleTo(lua_State* L){
  Vec a = checkVec(L, 1);
  Vec b = checkVec(L, 2);
  lua_pushnumber(L, std::atan2(length(cross(a, b)), dot(a, b)));
  return 1;
}

int vecLerp(lua_State* L){
  Vec a = checkVec(L, 1);
  Vec b = checkVec(L, 2);
  return returnVec(L, plus(a, plus(b, a, -1), luaL_checknumber(L, 3)));
}

int vecMoveToward(lua_State* L){
  Vec a = checkVec(L, 1);
  Vec b = checkVec(L, 2);
  double step = luaL_checknumber(L, 3);
  Vec way = plus(b, a, -1);
  double len = length(way);
  return returnVec(L, len <= step || len == 0 ? b : plus(a, way, step/len));
}

int vecRotated(lua_State* L){
  Vec v = checkVec(L, 1);
  if (isTwo(L))
    return returnVec(L, rotation({0, 0, 1}, luaL_checknumber(L, 2))*v);
  return returnVec(L, rotation(checkVec(L, 2), luaL_checknumber(L, 3))*v);
}

int vecIsEqualApprox(lua_State* L){
  Vec a = checkVec(L, 1);
  Vec b = checkVec(L, 2);
  auto near = [](double p, double q){return std::fabs(p-q) <= 1e-5*(std::max)(1.0, std::fabs(p));};
  lua_pushboolean(L, near(a.x, b.x) && near(a.y, b.y) && near(a.z, b.z));
  return 1;
}

//! a value that a script can only replace as a whole
int noNewIndex(lua_State* L){
  luaL_getmetafield(L, 1, "__name");
  return luaL_error(L, "a %s can't be changed in part: make a new one", lua_tostring(L, -1));
}

int basisNew(lua_State* L){
  Basis basis;
  int count = lua_gettop(L)-1;
  //of its axes, or a turn around an axis
  if (count == 3){
    for (int i = 0; i < 3; ++i)
      basis.axis[i] = checkVec3(L, i+2);
  }
  else if (count == 2)
    basis = rotation(checkVec3(L, 2), luaL_checknumber(L, 3));
  else if (count != 0)
    return luaL_error(L, "Basis takes nothing, an axis and an angle, or three axes");
  pushBasis(L, basis);
  return 1;
}

int basisFromEuler(lua_State* L){
  pushBasis(L, fromEuler(checkVec3(L, 1)));
  return 1;
}

int basisLookingAt(lua_State* L){
  Vec up = lua_isnoneornil(L, 2) ? Vec{0, 1, 0} : checkVec3(L, 2);
  pushBasis(L, lookingAt(checkVec3(L, 1), up));
  return 1;
}

int basisIndex(lua_State* L){
  Basis* basis = (Basis*)luaL_checkudata(L, 1, BASIS);
  const char* key = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : "";
  if (key[0] >= 'x' && key[0] <= 'z' && key[1] == '\0'){
    pushVec(L, basis->axis[key[0]-'x'], false, LuaVec::State::Part);
    return 1;
  }
  lua_pushvalue(L, 2);
  lua_rawget(L, lua_upvalueindex(1));
  return 1;
}

int basisMul(lua_State* L){
  Basis a = checkBasis(L, 1);
  if (LuaVec* v = (LuaVec*)luaL_testudata(L, 2, VEC3))
    pushVec3(L, a*v->v);
  else
    pushBasis(L, a*checkBasis(L, 2));
  return 1;
}

int basisInverse(lua_State* L){
  pushBasis(L, inverse(checkBasis(L, 1)));
  return 1;
}

int basisOrthonormalized(lua_State* L){
  pushBasis(L, orthonormalized(checkBasis(L, 1)));
  return 1;
}

int basisGetEuler(lua_State* L){
  pushVec3(L, toEuler(checkBasis(L, 1)));
  return 1;
}

int basisGetScale(lua_State* L){
  pushVec3(L, scaleOf(checkBasis(L, 1)));
  return 1;
}

int basisToString(lua_State* L){
  Basis b = checkBasis(L, 1);
  char text[256];
  snprintf(text, sizeof(text), "[x: (%.6g, %.6g, %.6g), y: (%.6g, %.6g, %.6g), z: (%.6g, %.6g, %.6g)]", b.axis[0].x, b.axis[0].y, b.axis[0].z,
    b.axis[1].x, b.axis[1].y, b.axis[1].z, b.axis[2].x, b.axis[2].y, b.axis[2].z);
  lua_pushstring(L, text);
  return 1;
}

int transformNew(lua_State* L){
  Transform transform;
  int count = lua_gettop(L)-1;
  if (count != 0 && count != 2)
    return luaL_error(L, "Transform takes nothing, or a Basis and the origin");
  if (count == 2){
    transform.basis = checkBasis(L, 2);
    transform.origin = checkVec3(L, 3);
  }
  pushTransform(L, transform);
  return 1;
}

int transformIndex(lua_State* L){
  Transform* transform = (Transform*)luaL_checkudata(L, 1, TRANSFORM);
  const char* key = lua_type(L, 2) == LUA_TSTRING ? lua_tostring(L, 2) : "";
  if (strcmp(key, "basis") == 0)
    pushBasis(L, transform->basis);
  else if (strcmp(key, "origin") == 0)
    pushVec(L, transform->origin, false, LuaVec::State::Part);
  else{
    lua_pushvalue(L, 2);
    lua_rawget(L, lua_upvalueindex(1));
  }
  return 1;
}

int transformMul(lua_State* L){
  Transform a = checkTransform(L, 1);
  if (LuaVec* v = (LuaVec*)luaL_testudata(L, 2, VEC3))
    pushVec3(L, a*v->v);
  else
    pushTransform(L, a*checkTransform(L, 2));
  return 1;
}

int transformInverse(lua_State* L){
  pushTransform(L, inverse(checkTransform(L, 1)));
  return 1;
}

int transformToString(lua_State* L){
  Transform* transform = (Transform*)luaL_checkudata(L, 1, TRANSFORM);
  pushBasis(L, transform->basis);
  luaL_tolstring(L, -1, nullptr);
  pushVec3(L, transform->origin);
  luaL_tolstring(L, -1, nullptr);
  lua_pushfstring(L, "[basis: %s, origin: %s]", lua_tostring(L, -3), lua_tostring(L, -1));
  return 1;
}

int mathClamp(lua_State* L){
  double value = luaL_checknumber(L, 1);
  double low = luaL_checknumber(L, 2);
  double high = luaL_checknumber(L, 3);
  lua_pushvalue(L, value < low ? 2 : value > high ? 3 : 1);
  return 1;
}

int mathLerp(lua_State* L){
  double a = luaL_checknumber(L, 1);
  double b = luaL_checknumber(L, 2);
  lua_pushnumber(L, a+(b-a)*luaL_checknumber(L, 3));
  return 1;
}

int mathMoveToward(lua_State* L){
  double a = luaL_checknumber(L, 1);
  double b = luaL_checknumber(L, 2);
  double step = luaL_checknumber(L, 3);
  lua_pushnumber(L, std::fabs(b-a) <= step ? b : b > a ? a+step : a-step);
  return 1;
}

const luaL_Reg VEC_META[] = {
  {"__newindex", vecNewIndex}, {"__eq", vecEq}, {"__tostring", vecToString}, {"__add", vecAdd}, {"__sub", vecSub},
  {"__mul", vecMul}, {"__div", vecDiv}, {"__unm", vecUnm}, {nullptr, nullptr}};
const luaL_Reg VEC_METHODS[] = {
  {"length", vecLength}, {"lengthSquared", vecLengthSquared}, {"normalized", vecNormalized}, {"dot", vecDot}, {"cross", vecCross},
  {"distanceTo", vecDistanceTo}, {"directionTo", vecDirectionTo}, {"angleTo", vecAngleTo}, {"lerp", vecLerp},
  {"moveToward", vecMoveToward}, {"rotated", vecRotated}, {"isEqualApprox", vecIsEqualApprox}, {nullptr, nullptr}};
const luaL_Reg BASIS_META[] = {
  {"__newindex", noNewIndex}, {"__mul", basisMul}, {"__tostring", basisToString}, {nullptr, nullptr}};
const luaL_Reg BASIS_METHODS[] = {
  {"inverse", basisInverse}, {"orthonormalized", basisOrthonormalized}, {"getEuler", basisGetEuler}, {"getScale", basisGetScale}, {nullptr, nullptr}};
const luaL_Reg BASIS_STATIC[] = {
  {"fromEuler", basisFromEuler}, {"lookingAt", basisLookingAt}, {nullptr, nullptr}};
const luaL_Reg TRANSFORM_META[] = {
  {"__newindex", noNewIndex}, {"__mul", transformMul}, {"__tostring", transformToString}, {nullptr, nullptr}};
const luaL_Reg TRANSFORM_METHODS[] = {
  {"inverse", transformInverse}, {nullptr, nullptr}};
const luaL_Reg NO_STATIC[] = {{nullptr, nullptr}};

//! the type's metatable, and its global: a table that is called to make a value
void openType(lua_State* L, const char* name, const luaL_Reg* meta, const luaL_Reg* methods, const luaL_Reg* statics,
              lua_CFunction index, lua_CFunction make){
  luaL_newmetatable(L, name);
  luaL_setfuncs(L, meta, 0);
  lua_newtable(L);
  luaL_setfuncs(L, methods, 0);
  lua_pushcclosure(L, index, 1);
  lua_setfield(L, -2, "__index");
  lua_pop(L, 1);
  lua_newtable(L);
  luaL_setfuncs(L, statics, 0);
  lua_newtable(L);
  lua_pushcfunction(L, make);
  lua_setfield(L, -2, "__call");
  lua_setmetatable(L, -2);
  lua_setglobal(L, name);
}

//! Vec2 or Vec3, whose functions have which of them as their first upvalue
void openVec(lua_State* L, bool two){
  const char* name = two ? VEC2 : VEC3;
  luaL_newmetatable(L, name);
  lua_pushboolean(L, two);
  luaL_setfuncs(L, VEC_META, 1);
  lua_pushboolean(L, two);
  lua_newtable(L);
  lua_pushboolean(L, two);
  luaL_setfuncs(L, VEC_METHODS, 1);
  lua_pushcclosure(L, vecIndex, 2);
  lua_setfield(L, -2, "__index");
  lua_pop(L, 1);
  lua_newtable(L);
  lua_newtable(L);
  lua_pushboolean(L, two);
  lua_pushcclosure(L, vecNew, 1);
  lua_setfield(L, -2, "__call");
  lua_setmetatable(L, -2);
  lua_setglobal(L, name);
}

}

void open(lua_State* L){
  openVec(L, true);
  openVec(L, false);
  openType(L, BASIS, BASIS_META, BASIS_METHODS, BASIS_STATIC, basisIndex, basisNew);
  openType(L, TRANSFORM, TRANSFORM_META, TRANSFORM_METHODS, NO_STATIC, transformIndex, transformNew);
  lua_getglobal(L, "math");
  lua_pushcfunction(L, mathClamp);
  lua_setfield(L, -2, "clamp");
  lua_pushcfunction(L, mathLerp);
  lua_setfield(L, -2, "lerp");
  lua_pushcfunction(L, mathMoveToward);
  lua_setfield(L, -2, "moveToward");
  lua_pop(L, 1);
}

void pushVec2(lua_State* L, const Vec& v){
  pushVec(L, v, true);
}

void pushVec3(lua_State* L, const Vec& v){
  pushVec(L, v, false);
}

void pushBoundVec3(lua_State* L, const Vec& v, int owner, const char* property){
  owner = lua_absindex(L, owner);
  pushVec(L, v, false, LuaVec::State::Bound);
  lua_pushvalue(L, owner);
  lua_setiuservalue(L, -2, 1);
  lua_pushstring(L, property);
  lua_setiuservalue(L, -2, 2);
}

void pushBasis(lua_State* L, const Basis& basis){
  *(Basis*)lua_newuserdatauv(L, sizeof(Basis), 0) = basis;
  luaL_setmetatable(L, BASIS);
}

void pushTransform(lua_State* L, const Transform& transform){
  *(Transform*)lua_newuserdatauv(L, sizeof(Transform), 0) = transform;
  luaL_setmetatable(L, TRANSFORM);
}

Vec checkVec3(lua_State* L, int index){
  return ((LuaVec*)luaL_checkudata(L, index, VEC3))->v;
}

Basis checkBasis(lua_State* L, int index){
  return *(Basis*)luaL_checkudata(L, index, BASIS);
}

Transform checkTransform(lua_State* L, int index){
  return *(Transform*)luaL_checkudata(L, index, TRANSFORM);
}

void unbind(lua_State* L){
  LuaVec* vec = (LuaVec*)luaL_testudata(L, -1, VEC3);
  if (!vec || vec->state == LuaVec::State::Free)
    return;
  pushVec3(L, vec->v);
  lua_replace(L, -2);
}

}

}
