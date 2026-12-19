#ifndef CGE_GODOT_RESOURCE_H
#define CGE_GODOT_RESOURCE_H

// Godot's text resources: scenes (.tscn), resources (.tres) and the project
// file (project.godot), read into their sections and values. Written from
// Godot's documentation of the format (the TSCN file format page) and the
// files themselves.

#include <cge_export.h>

#include <cstdint>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace CGE{

namespace Godot{

//! A value of Godot's text format (a Variant as Godot writes it)
/*! Constructors, such as Vector3(1, 2, 3), Color(...), Transform3D(...),
    PackedByteArray(...), SubResource("id"), ExtResource("id") or a typed
    Array[int]([...]), are kept by their name with their arguments, so a
    construct the reader doesn't know is still read. Object(Class, "key":
    value, ...) is a construct named "Object" with the class as its
    argument and the members as its members. */
class CGE_API Value{
public:
  enum class Type{
    Null,
    Bool,
    Int,
    Float,
    //! "text"
    String,
    //! &"name"
    StringName,
    //! ^"path" or NodePath("path")
    NodePath,
    //! [a, b]
    Array,
    //! {key: value}
    Dictionary,
    //! Name(arguments)
    Construct,
  };

  Value() {}
  static Value boolean(bool b);
  static Value integer(int64_t i);
  static Value number(double d);
  static Value string(const std::string& s, Type type = Type::String);
  static Value array();
  static Value dictionary();
  static Value construct(const std::string& name);

  Type getType() const {return type_;}
  bool isNull() const {return type_ == Type::Null;}
  bool isNumber() const {return type_ == Type::Int || type_ == Type::Float;}
  bool isString() const {return type_ == Type::String || type_ == Type::StringName || type_ == Type::NodePath;}
  bool isArray() const {return type_ == Type::Array;}
  bool isDictionary() const {return type_ == Type::Dictionary;}
  bool isConstruct(const char* name = nullptr) const{
    return type_ == Type::Construct && (name == nullptr || name_ == name);
  }

  bool getBool(bool def = false) const {return type_ == Type::Bool ? bool_ : def;}
  //! an integer, or a float without its fraction
  int64_t getInt(int64_t def = 0) const;
  //! an integer or a float
  double getNumber(double def = 0) const;
  //! the text of a string, string name or node path; NodePath("path") too
  std::string getString(const std::string& def = std::string()) const;
  //! a construct's name ("Vector3")
  const std::string& getName() const {return name_;}

  //! an array's elements, a construct's arguments
  const std::vector<Value>& getElements() const {return elements_;}
  //! a dictionary's members, an Object's; keys are values (mostly strings)
  const std::vector<std::pair<Value, Value>>& getMembers() const {return members_;}
  //! the value of a dictionary's (or Object's) member with a string key; a null value if there is none
  const Value& operator[](const std::string& key) const;
  //! a dictionary's or Object's member with a string key exists
  bool has(const std::string& key) const;

  void append(Value v) {elements_.push_back(std::move(v));}
  void set(Value key, Value v) {members_.emplace_back(std::move(key), std::move(v));}

  //! the numbers of a construct (Vector3(...), Color(...), Transform3D(...), PackedFloat32Array(...)) or an array; false if one isn't a number
  bool getNumbers(std::vector<double>& out) const;
  //! a PackedByteArray's bytes: base64 (format 4) or numbers (format 3); false if it isn't one
  bool getBytes(std::vector<uint8_t>& out) const;
  //! the id of SubResource("id") or ExtResource("id"); empty for other values
  std::string getResourceId() const;
  bool isSubResource() const {return isConstruct("SubResource");}
  bool isExtResource() const {return isConstruct("ExtResource");}

  //! the value in Godot's format (for notes and tests; packed arrays as they were read)
  std::string toText() const;

private:
  Type type_ = Type::Null;
  bool bool_ = false;
  int64_t int_ = 0;
  double float_ = 0;
  //! a string's text, a construct's name
  std::string text_;
  std::string name_;
  std::vector<Value> elements_;
  std::vector<std::pair<Value, Value>> members_;
};

//! A section of a text resource: [tag attributes] and the properties below it
struct CGE_API Section{
  //! "gd_scene", "ext_resource", "sub_resource", "node", "connection", "resource", or a project file's section ("application")
  std::string tag;
  //! the header's attributes in their order (type="Node3D", id="1_ab", instance=ExtResource("2"))
  std::vector<std::pair<std::string, Value>> attributes;
  //! the properties in their order (transform = Transform3D(...), surface_material_override/0 = ...)
  std::vector<std::pair<std::string, Value>> properties;
  //! the header's line in the file (from 1)
  int line = 0;

  //! an attribute's value; a null value if there is none
  const Value& attribute(const std::string& name) const;
  //! a property's value; a null value if there is none
  const Value& property(const std::string& name) const;
  bool hasProperty(const std::string& name) const;
};

//! A text resource: a scene (.tscn), a resource (.tres) or a project file (project.godot)
/*! The first section of a scene or resource is its header (gd_scene or
    gd_resource, with format, uid, load_steps and, for a resource, its
    type). A project file's properties before its first section (such as
    config_version) are in a section with an empty tag. */
class CGE_API TextResource{
public:
  //! reads the text; false (with the reason and its line in error) if it isn't Godot's text format
  bool parse(const std::string& text, std::string& error);
  //! reads a file; false (with the reason) if it can't be read or parsed
  bool load(const std::string& path, std::string& error);

  const std::vector<Section>& getSections() const {return sections_;}
  //! the header (gd_scene, gd_resource); nullptr for a project file
  const Section* getHeader() const;
  //! "gd_scene", "gd_resource", or empty for a project file
  std::string getKind() const;
  //! the header's format (3 for Godot 4.0 to 4.2, 4 since 4.3); 0 if there is none
  int getFormat() const;

  //! the sections with a tag, in their order
  std::vector<const Section*> sectionsTagged(const std::string& tag) const;
  //! the [ext_resource] with an id; nullptr if there is none
  const Section* findExtResource(const std::string& id) const;
  //! the [sub_resource] with an id; nullptr if there is none
  const Section* findSubResource(const std::string& id) const;
  //! the [node] sections, in their order (the first is the scene's root)
  std::vector<const Section*> getNodes() const {return sectionsTagged("node");}
  //! a [resource] section: the main resource of a .tres; nullptr if there is none
  const Section* getMainResource() const;

private:
  std::vector<Section> sections_;
};

//! decodes base64 (as PackedByteArray writes it); false if it isn't base64
CGE_API bool decodeBase64(const std::string& text, std::vector<uint8_t>& out);

}

}

#endif
