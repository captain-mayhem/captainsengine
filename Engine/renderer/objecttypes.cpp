#include "objecttypes.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <sstream>

#include "level.h"
#include "scenenode.h"
#include "../io/json.h"
#include "../platform/assets.h"

using namespace CGE;

namespace{

const char* FORMAT = "CGE object types";

const ObjectType::Kind KINDS[] = {ObjectType::Kind::Text, ObjectType::Kind::Number, ObjectType::Kind::Integer,
  ObjectType::Kind::Boolean, ObjectType::Kind::Choice, ObjectType::Kind::Color, ObjectType::Kind::Node, ObjectType::Kind::Asset};
const ObjectType::Shape SHAPES[] = {ObjectType::Shape::Point, ObjectType::Shape::Box, ObjectType::Shape::Sphere};

//! a number of the whole text (C locale: a point as the decimal separator), else false
bool readNumber(const std::string& text, double& value){
  JsonValue json;
  std::string trimmed = text;
  trimmed.erase(0, trimmed.find_first_not_of(" \t"));
  trimmed.erase(trimmed.find_last_not_of(" \t")+1);
  if (trimmed.empty() || !JsonValue::parse(trimmed, json) || !json.isNumber())
    return false;
  value = json.getNumber();
  return true;
}

//! a property's default in the file: as JSON's own kind where it has one
JsonValue defaultToJson(const ObjectType::Property& property){
  double number;
  switch (property.kind){
    case ObjectType::Kind::Number:
    case ObjectType::Kind::Integer:
      if (readNumber(property.def, number))
        return JsonValue(number);
      break;
    case ObjectType::Kind::Boolean:
      if (property.def == "true" || property.def == "false")
        return JsonValue(property.def == "true");
      break;
    default:
      break;
  }
  return JsonValue(property.def);
}

//! a value of the file as a property's text (numbers and the like as they are written)
std::string valueText(const JsonValue& json){
  if (json.isNull())
    return "";
  if (json.isString())
    return json.getString();
  return json.write(0);
}

JsonValue floats(std::initializer_list<float> values){
  JsonValue json = JsonValue::array();
  for (float value : values)
    json.append(value);
  return json;
}

}

const char* ObjectTypes::kindName(ObjectType::Kind kind){
  switch (kind){
    case ObjectType::Kind::Number: return "number";
    case ObjectType::Kind::Integer: return "integer";
    case ObjectType::Kind::Boolean: return "bool";
    case ObjectType::Kind::Choice: return "choice";
    case ObjectType::Kind::Color: return "color";
    case ObjectType::Kind::Node: return "node";
    case ObjectType::Kind::Asset: return "asset";
    default: return "text";
  }
}

const char* ObjectTypes::shapeName(ObjectType::Shape shape){
  switch (shape){
    case ObjectType::Shape::Box: return "box";
    case ObjectType::Shape::Sphere: return "sphere";
    default: return "point";
  }
}

// --- the file ---

bool ObjectTypes::load(const std::string& path, std::string* error){
  std::string text;
  if (!Assets::loadText(path, text)){
    if (error)
      *error = "cannot read "+path;
    return false;
  }
  JsonValue json;
  std::string parseError;
  if (!JsonValue::parse(text, json, &parseError)){
    if (error)
      *error = path+": "+parseError;
    return false;
  }
  return fromJson(json, error);
}

bool ObjectTypes::save(const std::string& path, std::string* error) const{
  std::ofstream out(path.c_str(), std::ios::binary);
  if (out)
    out << toJson().write(2);
  out.close();
  if (!out){
    if (error)
      *error = "cannot write "+path;
    return false;
  }
  return true;
}

bool ObjectTypes::isTypesJson(const JsonValue& json){
  return json.isObject() && json["format"].getString() == FORMAT;
}

JsonValue ObjectTypes::toJson() const{
  JsonValue json = JsonValue::object();
  json.set("format", FORMAT);
  json.set("version", FILE_VERSION);
  JsonValue& types = json.set("types", JsonValue::array());
  for (const ObjectType& type : mTypes){
    JsonValue entry = JsonValue::object();
    entry.set("name", type.name);
    if (!type.description.empty())
      entry.set("description", type.description);
    if (!type.category.empty())
      entry.set("category", type.category);
    if (!type.extends.empty())
      entry.set("extends", type.extends);
    if (!type.model.empty())
      entry.set("model", type.model);
    entry.set("shape", shapeName(type.shape));
    if (type.shape != ObjectType::Shape::Point)
      entry.set("size", floats({type.size.x, type.size.y, type.size.z}));
    entry.set("color", floats({type.color.r, type.color.g, type.color.b}));
    if (!type.isStatic)
      entry.set("static", false);
    JsonValue& properties = entry.set("properties", JsonValue::array());
    for (const ObjectType::Property& property : type.properties){
      JsonValue desc = JsonValue::object();
      desc.set("name", property.name);
      desc.set("kind", kindName(property.kind));
      desc.set("default", defaultToJson(property));
      if (!property.description.empty())
        desc.set("description", property.description);
      if (property.kind == ObjectType::Kind::Choice){
        JsonValue& choices = desc.set("choices", JsonValue::array());
        for (const std::string& choice : property.choices)
          choices.append(choice);
      }
      if (property.min < property.max){
        desc.set("min", property.min);
        desc.set("max", property.max);
      }
      properties.append(desc);
    }
    types.append(entry);
  }
  return json;
}

bool ObjectTypes::fromJson(const JsonValue& json, std::string* error){
  if (!isTypesJson(json)){
    if (error)
      *error = "not an object types file";
    return false;
  }
  if (json["version"].getInt() > FILE_VERSION){
    if (error)
      *error = "an object types file of a newer version ("+std::to_string(json["version"].getInt())+")";
    return false;
  }
  mTypes.clear();
  mWarnings.clear();
  for (const JsonValue& entry : json["types"].getElements()){
    ObjectType type;
    type.name = entry["name"].getString();
    if (type.name.empty()){
      mWarnings.push_back("a type without a name is left out");
      continue;
    }
    if (find(type.name))
      mWarnings.push_back("the type "+type.name+" comes twice; the last one counts");
    type.description = entry["description"].getString();
    type.category = entry["category"].getString();
    type.extends = entry["extends"].getString();
    type.model = entry["model"].getString();
    type.isStatic = entry["static"].getBool(true);
    std::string shape = entry["shape"].getString();
    for (ObjectType::Shape s : SHAPES){
      if (shape == shapeName(s))
        type.shape = s;
    }
    if (!shape.empty() && shape != shapeName(type.shape))
      mWarnings.push_back(type.name+": no shape "+shape);
    const JsonValue& size = entry["size"];
    if (size.isNumber())
      type.size = Vec3f(size.getFloat(), size.getFloat(), size.getFloat());
    else if (size.isArray() && size.size() >= 3)
      type.size = Vec3f(size[0].getFloat(1), size[1].getFloat(1), size[2].getFloat(1));
    const JsonValue& color = entry["color"];
    if (color.isArray() && color.size() >= 3)
      type.color = Color(color[0].getFloat(1), color[1].getFloat(1), color[2].getFloat(1), color[3].getFloat(1));
    for (const JsonValue& desc : entry["properties"].getElements()){
      ObjectType::Property property;
      property.name = desc["name"].getString();
      if (property.name.empty()){
        mWarnings.push_back(type.name+": a property without a name is left out");
        continue;
      }
      std::string kind = desc["kind"].getString();
      for (ObjectType::Kind k : KINDS){
        if (kind == kindName(k))
          property.kind = k;
      }
      if (!kind.empty() && kind != kindName(property.kind))
        mWarnings.push_back(type.name+"."+property.name+": no kind "+kind+" (text then)");
      property.def = valueText(desc["default"]);
      property.description = desc["description"].getString();
      for (const JsonValue& choice : desc["choices"].getElements())
        property.choices.push_back(valueText(choice));
      if (property.kind == ObjectType::Kind::Choice && property.choices.empty())
        mWarnings.push_back(type.name+"."+property.name+": a choice of nothing");
      property.min = desc["min"].getFloat(0);
      property.max = desc["max"].getFloat(0);
      //a choice's default is one of them
      if (property.kind == ObjectType::Kind::Choice && property.def.empty() && !property.choices.empty())
        property.def = property.choices.front();
      std::string why;
      if (!isValid(property, property.def, &why))
        mWarnings.push_back(type.name+"."+property.name+": the default "+why);
      type.properties.push_back(property);
    }
    add(type);
  }
  for (const ObjectType& type : mTypes){
    if (!type.extends.empty() && !find(type.extends))
      mWarnings.push_back(type.name+" extends "+type.extends+", which isn't a type");
  }
  return true;
}

// --- the types ---

void ObjectTypes::add(const ObjectType& type){
  for (ObjectType& existing : mTypes){
    if (existing.name == type.name){
      existing = type;
      return;
    }
  }
  mTypes.push_back(type);
}

bool ObjectTypes::remove(const std::string& name){
  auto found = std::find_if(mTypes.begin(), mTypes.end(), [&](const ObjectType& type){return type.name == name;});
  if (found == mTypes.end())
    return false;
  mTypes.erase(found);
  return true;
}

const ObjectType* ObjectTypes::find(const std::string& name) const{
  for (const ObjectType& type : mTypes){
    if (type.name == name)
      return &type;
  }
  return nullptr;
}

std::vector<ObjectType::Property> ObjectTypes::getProperties(const std::string& name) const{
  //the chain of types, the base first; a loop ends where it comes back
  std::vector<const ObjectType*> chain;
  for (const ObjectType* type = find(name); type; type = find(type->extends)){
    if (std::find(chain.begin(), chain.end(), type) != chain.end())
      break;
    chain.insert(chain.begin(), type);
  }
  std::vector<ObjectType::Property> properties;
  for (const ObjectType* type : chain){
    for (const ObjectType::Property& property : type->properties){
      auto same = std::find_if(properties.begin(), properties.end(),
        [&](const ObjectType::Property& p){return p.name == property.name;});
      if (same != properties.end())
        *same = property;
      else
        properties.push_back(property);
    }
  }
  return properties;
}

const ObjectType::Property* ObjectTypes::findProperty(const std::string& type, const std::string& property) const{
  //the type's own first, then the ones it extends
  std::vector<const ObjectType*> seen;
  for (const ObjectType* t = find(type); t; t = find(t->extends)){
    if (std::find(seen.begin(), seen.end(), t) != seen.end())
      break;
    seen.push_back(t);
    for (const ObjectType::Property& p : t->properties){
      if (p.name == property)
        return &p;
    }
  }
  return nullptr;
}

bool ObjectTypes::isA(const std::string& type, const std::string& base) const{
  std::vector<const ObjectType*> seen;
  for (const ObjectType* t = find(type); t; t = find(t->extends)){
    if (std::find(seen.begin(), seen.end(), t) != seen.end())
      break;
    seen.push_back(t);
    if (t->name == base)
      return true;
  }
  return false;
}

std::vector<std::string> ObjectTypes::getCategories() const{
  std::vector<std::string> categories;
  for (const ObjectType& type : mTypes){
    if (std::find(categories.begin(), categories.end(), type.category) == categories.end())
      categories.push_back(type.category);
  }
  return categories;
}

// --- levels ---

bool ObjectTypes::apply(Level& level, SceneNode* node, const std::string& type) const{
  if (!level.isLevelNode(node))
    return false;
  if (type.empty()){
    level.setObjectType(node, "");
    return true;
  }
  if (!find(type))
    return false;
  level.setObjectType(node, type);
  if (!find(type)->isStatic)
    node->setStatic(false);
  const Level::NodeInfo* info = level.getInfo(node);
  for (const ObjectType::Property& property : getProperties(type)){
    bool has = false;
    for (const auto& entry : info->properties)
      has = has || entry.first == property.name;
    if (!has)
      level.setProperty(node, property.name, property.def);
  }
  return true;
}

bool ObjectTypes::isValid(const ObjectType::Property& property, const std::string& value, std::string* why){
  auto fail = [&](const std::string& reason){
    if (why)
      *why = reason;
    return false;
  };
  double number;
  switch (property.kind){
    case ObjectType::Kind::Number:
    case ObjectType::Kind::Integer:
      if (!readNumber(value, number))
        return fail("\""+value+"\" isn't a number");
      if (property.kind == ObjectType::Kind::Integer && std::floor(number) != number)
        return fail("\""+value+"\" isn't a whole number");
      if (property.min < property.max && (number < property.min || number > property.max)){
        std::ostringstream range;
        range << "\"" << value << "\" isn't from " << property.min << " to " << property.max;
        return fail(range.str());
      }
      return true;
    case ObjectType::Kind::Boolean:
      if (value != "true" && value != "false")
        return fail("\""+value+"\" isn't true or false");
      return true;
    case ObjectType::Kind::Choice:
      if (std::find(property.choices.begin(), property.choices.end(), value) == property.choices.end())
        return fail("\""+value+"\" isn't one of the choices");
      return true;
    case ObjectType::Kind::Color:{
      std::istringstream in(value);
      std::string part;
      int count = 0;
      while (in >> part){
        if (!readNumber(part, number))
          return fail("\""+value+"\" isn't a colour (r g b, or r g b a)");
        ++count;
      }
      if (count != 3 && count != 4)
        return fail("\""+value+"\" isn't a colour (r g b, or r g b a)");
      return true;
    }
    default:
      return true;
  }
}

std::vector<std::string> ObjectTypes::check(const Level& level) const{
  std::vector<std::string> problems;
  for (SceneNode* node : level.getNodes()){
    const Level::NodeInfo* info = level.getInfo(node);
    if (info->type.empty())
      continue;
    std::string name = node->getName().empty() ? "(no name)" : node->getName();
    if (!find(info->type)){
      problems.push_back(name+": no object type "+info->type);
      continue;
    }
    for (const ObjectType::Property& property : getProperties(info->type)){
      std::string value = level.getProperty(node, property.name, property.def);
      std::string why;
      if (!isValid(property, value, &why))
        problems.push_back(name+"."+property.name+": "+why);
      else if (property.kind == ObjectType::Kind::Node && !value.empty() && !level.findNode(value))
        problems.push_back(name+"."+property.name+": the level has no node "+value);
    }
  }
  return problems;
}
