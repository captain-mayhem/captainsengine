#ifndef CGE_GAME_LUAMATH_H
#define CGE_GAME_LUAMATH_H

// Vectors, turns and transformations for the games' Lua scripts, with the
// names and the conventions of Godot (scripting.md lists them). Internal to
// the engine: only scripts.cpp uses it.

#include "../math/matrix.h"

struct lua_State;

namespace CGE{

namespace LuaMath{

//! a vector of 2 or 3 numbers (z is 0 for 2)
struct Vec{
  double x = 0;
  double y = 0;
  double z = 0;
};

//! a turn with a scale: the axes x, y and z as columns
struct Basis{
  Vec axis[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};
};

//! a basis and a place
struct Transform{
  Basis basis;
  Vec origin;
};

double length(const Vec& v);
Vec normalized(const Vec& v);
Vec cross(const Vec& a, const Vec& b);
Vec operator*(const Basis& basis, const Vec& v);
Basis operator*(const Basis& a, const Basis& b);
Vec operator*(const Transform& transform, const Vec& v);
Transform operator*(const Transform& a, const Transform& b);
Basis inverse(const Basis& basis);
Transform inverse(const Transform& transform);
Basis rotation(const Vec& axis, double angle);
//! turns around z first, then around x, then around y (radians), as Godot does
Basis fromEuler(const Vec& angles);
//! the angles fromEuler makes the basis' turn of
Vec toEuler(const Basis& basis);
//! the axes' lengths, negative for a basis that mirrors
Vec scaleOf(const Basis& basis);
Basis scaled(const Basis& turn, const Vec& scale);
//! the basis without its scale
Basis orthonormalized(const Basis& basis);
//! the basis whose -z axis points along direction, its y axis up as far as it can
Basis lookingAt(const Vec& direction, const Vec& up);

Transform fromMatrix(const Matrix& matrix);
Matrix toMatrix(const Transform& transform);

//! makes the types' globals: Vec2, Vec3, Basis, Transform, and a few functions in math
void open(lua_State* L);

void pushVec2(lua_State* L, const Vec& v);
void pushVec3(lua_State* L, const Vec& v);
//! a Vec3 that is a property of the object at index owner: changing a part of it changes the property
void pushBoundVec3(lua_State* L, const Vec& v, int owner, const char* property);
void pushBasis(lua_State* L, const Basis& basis);
void pushTransform(lua_State* L, const Transform& transform);
//! the value at index; a Lua error if it is another type
Vec checkVec3(lua_State* L, int index);
Basis checkBasis(lua_State* L, int index);
Transform checkTransform(lua_State* L, int index);
//! replaces a bound vector on the stack's top by a copy of its own; leaves everything else
void unbind(lua_State* L);

}

}

#endif
