#ifndef CGE_OBJECTTYPES_H
#define CGE_OBJECTTYPES_H

#include <cge_export.h>

#include <string>
#include <vector>

#include "../math/vector.h"
#include "material.h"

namespace CGE{

class JsonValue;
class Level;
class SceneNode;

//! A kind of game object that a game places in its levels, e.g. a player's start, a trigger or a door
/*! A level node of a type (Level::setObjectType) carries the type's
    properties among its own (Level::getProperty), as text. The type says
    which properties there are, what kind of value each holds and its
    default, so that the editor shows fitting fields; the game reads them.
    A type may extend another one: it has the other's properties first,
    then its own (a property of the same name replaces the other's). */
struct CGE_API ObjectType{
  //! what a property holds; the value is always kept as text
  enum class Kind{
    //! any text
    Text,
    //! a number, e.g. "2.5"
    Number,
    //! a whole number, e.g. "3"
    Integer,
    //! "true" or "false" (not Bool: X11 has a macro of that name)
    Boolean,
    //! one of the choices
    Choice,
    //! a colour: "r g b" or "r g b a", each from 0 to 1
    Color,
    //! the name of another level node, e.g. the door a trigger opens; empty for none
    Node,
    //! an asset's path, e.g. a sound
    Asset,
  };
  //! how the editor shows a node of the type that has no model
  enum class Shape{
    //! a mark
    Point,
    //! a box of size, around the node
    Box,
    //! a sphere of radius size.x
    Sphere,
  };
  struct Property{
    std::string name;
    Kind kind = Kind::Text;
    //! the value a new object gets
    std::string def;
    //! shown as the field's tooltip
    std::string description;
    //! Choice: the values to choose from
    std::vector<std::string> choices;
    //! Number and Integer: the range; none if min >= max
    float min = 0;
    float max = 0;
  };
  //! the name, which the level keeps; unique among the types
  std::string name;
  std::string description;
  //! the menu the editor lists it in; empty: at the top
  std::string category;
  //! the type whose properties come first; empty for none
  std::string extends;
  //! a model file a new object of the type is a copy of; empty: a plain node
  std::string model;
  Shape shape = Shape::Point;
  Vec3f size = Vec3f(1, 1, 1);
  Color color = Color(1, 1, 1, 1);
  //! whether its objects stay in place, so that the lightmaps are baked with them; false e.g. for a door
  /*! apply makes a node of a type that isn't static not static (SceneNode::setStatic). */
  bool isStatic = true;
  //! its own properties, in their order (getProperties adds the ones it extends)
  std::vector<Property> properties;
};

//! The object types of a game, e.g. read from the file a level names (Level::getTypesFile)
/*! The file is JSON, {"format": "CGE object types", "version": 1, "types":
    [...]}, each type as toJson writes it. A game may also add its types in
    code; the editor reads the file, so that it needs no game code. */
class CGE_API ObjectTypes{
public:
  //! the version save writes; load reads it and the ones before
  static const int FILE_VERSION = 1;

  //! reads a types file (an asset) in place of the types; false if it can't be read or isn't one
  bool load(const std::string& path, std::string* error = nullptr);
  bool save(const std::string& path, std::string* error = nullptr) const;
  JsonValue toJson() const;
  bool fromJson(const JsonValue& json, std::string* error = nullptr);
  //! true for a document of a types file (its format), e.g. to tell it from a level
  static bool isTypesJson(const JsonValue& json);
  //! what the last load or fromJson found odd (e.g. a property of an unknown kind)
  const std::vector<std::string>& getWarnings() const {return mWarnings;}

  //! adds a type, or replaces the one of its name
  void add(const ObjectType& type);
  //! removes the type of that name; false if there's none
  bool remove(const std::string& name);
  void clear() {mTypes.clear();}
  //! nullptr if there's no such type
  const ObjectType* find(const std::string& name) const;
  const std::vector<ObjectType>& getTypes() const {return mTypes;}
  //! a type's properties with the ones it extends (theirs first); empty for an unknown type
  std::vector<ObjectType::Property> getProperties(const std::string& type) const;
  //! the property of a type by its name (also one it extends); nullptr if none
  const ObjectType::Property* findProperty(const std::string& type, const std::string& property) const;
  //! the type and the ones it extends: is type the same as base or does it extend it?
  bool isA(const std::string& type, const std::string& base) const;
  //! the categories of the types, each once, in the order of the types
  std::vector<std::string> getCategories() const;

  //! makes a level node an object of a type, with the type's properties it hasn't yet (their defaults)
  /*! An empty type makes it a plain node of no type again; its properties
      stay. A type that isn't static makes the node not static. False if the
      type isn't known or the node isn't the level's. */
  bool apply(Level& level, SceneNode* node, const std::string& type) const;
  //! what in a level doesn't fit the types: unknown types, values not of their kind, nodes named that aren't there
  std::vector<std::string> check(const Level& level) const;
  //! whether a value fits a property; why not, if it doesn't
  static bool isValid(const ObjectType::Property& property, const std::string& value, std::string* why = nullptr);

  static const char* kindName(ObjectType::Kind kind);
  static const char* shapeName(ObjectType::Shape shape);
private:
  std::vector<ObjectType> mTypes;
  std::vector<std::string> mWarnings;
};

}

#endif
