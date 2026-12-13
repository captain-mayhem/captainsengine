// Unreal Engine 4 packages (.uasset, .umap), read without Unreal's code.
//
// The layout, as the files show it (little-endian throughout):
// - the summary: a tag, the file versions, the custom versions, the
//   package's flags, and the offsets and counts of the tables that follow;
// - the names: strings, which the rest refers to by index (an FName is
//   the index and a number, "Lamp" and 3 being "Lamp_2");
// - the imports (objects of other packages and classes) and the exports
//   (the package's own objects), referred to by package index: negative
//   for imports (-1 the first), positive for exports (1 the first), 0 none;
// - each export's data: its tagged properties (name, type, size, value;
//   "None" ends them), then whatever its class stores itself, which can
//   include bulk data (a header, with the payload inline or at the end of
//   the file, plain or in zlib-compressed blocks).
// Field order and the versions that add fields are those of the packages
// Unreal Engine 4 writes; the file version (FileVersionUE4) gates them.

#include "package.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>

#include <zlib.h>

#include "../../io/ZipReader.h"

namespace CGE{
namespace Unreal{

namespace{

// file versions (FileVersionUE4) that change what is read
const int32_t kVerSoftPackageReferences = 384;
const int32_t kVerLoadForEditorGame = 365;
const int32_t kVerEngineVersionObject = 336;
const int32_t kVerCompatibleEngineVersion = 444;
const int32_t kVerTextInPackages = 459;
const int32_t kVerCookedAssetsInEditor = 485;
const int32_t kVerNameHashes = 504;
const int32_t kVerPropertyGuidInTag = 503;
const int32_t kVerPreloadDependencies = 507;
const int32_t kVerTemplateIndex = 508;
const int32_t kVerSetMapProperties = 509;
const int32_t kVerSearchableNames = 510;
const int32_t kVerExportSizes64 = 511;
const int32_t kVerSoftObjectPath = 514;
const int32_t kVerLocalizationId = 516;
const int32_t kVerPackageOwner = 518;
const int32_t kVerNonOuterPackageImport = 520;
const int32_t kVerStructGuidInTag = 441;
const int32_t kVerArrayInnerTags = 282;

const uint32_t kPkgFilterEditorOnly = 0x80000000u;
const uint32_t kPkgCooked = 0x00000200u;
const uint32_t kRfClassDefaultObject = 0x00000010u;

// nesting deeper than this is taken as a damaged file
const int kMaxDepth = 64;

std::string latin1ToUtf8(const uint8_t* s, size_t n){
  std::string out;
  out.reserve(n);
  for (size_t i = 0; i < n; ++i){
    uint8_t ch = s[i];
    if (ch < 0x80)
      out += (char)ch;
    else{
      out += (char)(0xC0 | (ch >> 6));
      out += (char)(0x80 | (ch & 0x3F));
    }
  }
  return out;
}

void appendUtf8(std::string& out, uint32_t cp){
  if (cp < 0x80)
    out += (char)cp;
  else if (cp < 0x800){
    out += (char)(0xC0 | (cp >> 6));
    out += (char)(0x80 | (cp & 0x3F));
  }
  else if (cp < 0x10000){
    out += (char)(0xE0 | (cp >> 12));
    out += (char)(0x80 | ((cp >> 6) & 0x3F));
    out += (char)(0x80 | (cp & 0x3F));
  }
  else{
    out += (char)(0xF0 | (cp >> 18));
    out += (char)(0x80 | ((cp >> 12) & 0x3F));
    out += (char)(0x80 | ((cp >> 6) & 0x3F));
    out += (char)(0x80 | (cp & 0x3F));
  }
}

std::string utf16ToUtf8(const uint8_t* s, size_t chars){
  std::string out;
  out.reserve(chars);
  for (size_t i = 0; i < chars; ++i){
    uint32_t ch = s[2*i] | (s[2*i+1] << 8);
    if (ch >= 0xD800 && ch < 0xDC00 && i+1 < chars){
      uint32_t low = s[2*i+2] | (s[2*i+3] << 8);
      if (low >= 0xDC00 && low < 0xE000){
        ch = 0x10000 + ((ch - 0xD800) << 10) + (low - 0xDC00);
        ++i;
      }
    }
    appendUtf8(out, ch);
  }
  return out;
}

std::string hex(const uint8_t* data, size_t n){
  static const char digits[] = "0123456789abcdef";
  std::string out;
  out.reserve(2*n);
  for (size_t i = 0; i < n; ++i){
    out += digits[data[i] >> 4];
    out += digits[data[i] & 15];
  }
  return out;
}

//! reads the package's bytes between pos and end; a read past end fails, and
//! everything after that reads zeros, so callers check ok() where it matters
class Cursor{
public:
  Cursor(const std::vector<uint8_t>& data, size_t pos, size_t end) : data_(data.data()), pos_(pos), end_((std::min)(end, data.size())) {}

  bool ok() const {return ok_;}
  const std::string& error() const {return error_;}
  size_t pos() const {return pos_;}
  size_t end() const {return end_;}
  size_t left() const {return pos_ < end_ ? end_ - pos_ : 0;}
  void seek(size_t pos) {pos_ = pos;}

  void fail(const std::string& message){
    if (ok_){
      ok_ = false;
      error_ = message + " (at byte " + std::to_string(pos_) + ")";
    }
  }
  bool need(size_t n){
    if (!ok_)
      return false;
    if (n > left()){
      fail("the data ends early");
      return false;
    }
    return true;
  }
  void skip(size_t n){
    if (need(n))
      pos_ += n;
  }
  const uint8_t* bytes(size_t n){
    if (!need(n))
      return nullptr;
    const uint8_t* p = data_ + pos_;
    pos_ += n;
    return p;
  }
  template<typename T> T read(){
    T value{};
    if (const uint8_t* p = bytes(sizeof(T)))
      memcpy(&value, p, sizeof(T));
    return value;
  }
  uint8_t u8() {return read<uint8_t>();}
  int8_t i8() {return read<int8_t>();}
  uint16_t u16() {return read<uint16_t>();}
  int16_t i16() {return read<int16_t>();}
  int32_t i32() {return read<int32_t>();}
  uint32_t u32() {return read<uint32_t>();}
  int64_t i64() {return read<int64_t>();}
  uint64_t u64() {return read<uint64_t>();}
  float f32() {return read<float>();}
  double f64() {return read<double>();}
  //! a bool stored in 32 bits (UBOOL)
  bool bool32() {return u32() != 0;}

  //! an FString: a length (negative for UTF-16) with the terminating zero
  std::string string(){
    int32_t length = i32();
    if (!ok_ || length == 0)
      return std::string();
    if (length > 0){
      const uint8_t* p = bytes((size_t)length);
      if (!p)
        return std::string();
      return latin1ToUtf8(p, (size_t)length - 1);
    }
    if (length == INT32_MIN){
      fail("a string's length is impossible");
      return std::string();
    }
    size_t chars = (size_t)(-(int64_t)length);
    const uint8_t* p = bytes(2*chars);
    if (!p)
      return std::string();
    return utf16ToUtf8(p, chars - 1);
  }

  Guid guid(){
    Guid g;
    g.a = u32();
    g.b = u32();
    g.c = u32();
    g.d = u32();
    return g;
  }

private:
  const uint8_t* data_;
  size_t pos_;
  size_t end_;
  bool ok_ = true;
  std::string error_;
};

std::string versionString(const EngineVersion& v){
  std::string s = std::to_string(v.major) + "." + std::to_string(v.minor) + "." + std::to_string(v.patch) + "-" + std::to_string(v.changelist);
  if (!v.branch.empty())
    s += "+" + v.branch;
  return s;
}

}

// ---------------------------------------------------------------------------
// Guid, Value, Property, Object

std::string Guid::toString() const{
  char buf[40];
  snprintf(buf, sizeof(buf), "%08X%08X%08X%08X", a, b, c, d);
  return buf;
}

Value Value::fromBool(bool value){
  Value v(Bool);
  v.bool_ = value;
  return v;
}

Value Value::fromInt(int64_t value){
  Value v(Int);
  v.int_ = value;
  return v;
}

Value Value::fromFloat(double value){
  Value v(Float);
  v.float_ = value;
  return v;
}

Value Value::fromString(Kind kind, const std::string& value){
  Value v(kind);
  v.string_ = value;
  return v;
}

Value Value::fromObject(int32_t index){
  Value v(Object);
  v.object_ = index;
  return v;
}

bool Value::getBool(bool def) const{
  if (kind_ == Bool)
    return bool_;
  if (kind_ == Int)
    return int_ != 0;
  return def;
}

int64_t Value::getInt(int64_t def) const{
  if (kind_ == Int)
    return int_;
  if (kind_ == Bool)
    return bool_ ? 1 : 0;
  if (kind_ == Float)
    return (int64_t)float_;
  return def;
}

double Value::getFloat(double def) const{
  if (kind_ == Float)
    return float_;
  if (kind_ == Int)
    return (double)int_;
  return def;
}

const Value& Value::operator[](const std::string& name) const{
  const Property* p = field(name);
  return p ? p->value : null();
}

const Property* Value::field(const std::string& name, int arrayIndex) const{
  if (kind_ != Struct)
    return nullptr;
  return findProperty(fields_, name, arrayIndex);
}

const Value& Value::operator[](size_t i) const{
  if (i < elements_.size())
    return elements_[i];
  return null();
}

const Value& Value::null(){
  static const Value value;
  return value;
}

const Property* findProperty(const std::vector<Property>& properties, const std::string& name, int arrayIndex){
  for (const Property& p : properties){
    if (p.arrayIndex == arrayIndex && p.name == name)
      return &p;
  }
  return nullptr;
}

const Value& Object::operator[](const std::string& name) const{
  const Property* p = findProperty(properties, name);
  return p ? p->value : Value::null();
}

// ---------------------------------------------------------------------------
// reading properties

namespace{

//! reads an export's properties; knows the package for names and versions
class PropertyReader{
public:
  PropertyReader(const Package& package) : package_(package) {}

  //! an FName: an index into the names and a number (n > 0 appends "_<n-1>")
  std::string name(Cursor& c){
    int32_t index = c.i32();
    int32_t number = c.i32();
    if (!c.ok())
      return std::string();
    const std::vector<std::string>& names = package_.getNames();
    if (index < 0 || (size_t)index >= names.size()){
      c.fail("a name's index " + std::to_string(index) + " is outside the names");
      return std::string();
    }
    if (number == 0)
      return names[index];
    return names[index] + "_" + std::to_string(number - 1);
  }

  //! tagged properties until "None"; errors are noted with path in front
  void readProperties(Cursor& c, std::vector<Property>& out, const std::string& path, std::vector<std::string>& errors, int depth){
    if (depth > kMaxDepth){
      c.fail("properties are nested too deeply");
      return;
    }
    while (c.ok()){
      Property p;
      p.name = name(c);
      if (!c.ok() || p.name == "None")
        return;
      p.type = name(c);
      int32_t size = c.i32();
      p.arrayIndex = c.i32();
      if (p.type == "StructProperty"){
        p.structName = name(c);
        if (package_.getFileVersion() >= kVerStructGuidInTag)
          c.guid();
      }
      else if (p.type == "BoolProperty"){
        p.value = Value::fromBool(c.u8() != 0);
      }
      else if (p.type == "ByteProperty" || p.type == "EnumProperty"){
        p.enumName = name(c);
      }
      else if (p.type == "ArrayProperty"){
        if (package_.getFileVersion() >= kVerArrayInnerTags)
          p.innerType = name(c);
      }
      else if (p.type == "SetProperty" || p.type == "MapProperty"){
        if (package_.getFileVersion() >= kVerSetMapProperties){
          p.innerType = name(c);
          if (p.type == "MapProperty")
            p.valueType = name(c);
        }
      }
      if (package_.getFileVersion() >= kVerPropertyGuidInTag){
        if (c.u8() != 0)
          c.guid();
      }
      if (!c.ok())
        return;
      if (size < 0 || (size_t)size > c.left()){
        c.fail("the property " + p.name + "'s size " + std::to_string(size) + " is larger than what is left");
        return;
      }
      p.size = (uint32_t)size;
      std::string here = path.empty() ? p.name : path + "." + p.name;
      if (p.arrayIndex != 0)
        here += "[" + std::to_string(p.arrayIndex) + "]";
      size_t start = c.pos();
      size_t end = start + (size_t)size;
      if (p.type != "BoolProperty"){
        Cursor v = sub(c, start, end);
        std::vector<std::string> inner;
        readTagValue(v, p, here, inner, depth);
        if (v.ok() && v.pos() != end)
          v.fail("read " + std::to_string(v.pos() - start) + " of the value's " + std::to_string(size) + " bytes");
        if (!v.ok()){
          p.error = v.error();
          p.value = Value();
          errors.push_back(here + ": " + p.error);
        }
        else{
          for (const std::string& e : inner)
            errors.push_back(e);
        }
      }
      c.seek(end);
      out.push_back(std::move(p));
    }
  }

private:
  Cursor sub(const Cursor& c, size_t start, size_t end){
    Cursor s(package_.getData(), start, end);
    (void)c;
    return s;
  }

  //! the value of a tagged property (its tag tells the types)
  void readTagValue(Cursor& c, Property& p, const std::string& path, std::vector<std::string>& errors, int depth){
    const std::string& t = p.type;
    if (t == "StructProperty"){
      readStruct(c, p.structName, p.value, path, errors, depth);
    }
    else if (t == "ByteProperty"){
      // with an enum the value is its name, else a byte
      if (p.size == 1)
        p.value = Value::fromInt(c.u8());
      else
        p.value = Value::fromString(Value::Name, name(c));
    }
    else if (t == "ArrayProperty"){
      readArray(c, p, path, errors, depth);
    }
    else if (t == "SetProperty"){
      int32_t removed = c.i32();
      for (int32_t i = 0; i < removed && c.ok(); ++i){
        Value ignored;
        readElement(c, p.innerType, std::string(), ignored, path, errors, depth);
      }
      int32_t count = c.i32();
      if (!checkCount(c, count, 1))
        return;
      p.value = Value(Value::Array);
      for (int32_t i = 0; i < count && c.ok(); ++i){
        Value e;
        readElement(c, p.innerType, std::string(), e, path + "[" + std::to_string(i) + "]", errors, depth);
        p.value.elements().push_back(std::move(e));
      }
    }
    else if (t == "MapProperty"){
      int32_t removed = c.i32();
      for (int32_t i = 0; i < removed && c.ok(); ++i){
        Value ignored;
        readElement(c, p.innerType, std::string(), ignored, path, errors, depth);
      }
      int32_t count = c.i32();
      if (!checkCount(c, count, 2))
        return;
      p.value = Value(Value::Map);
      for (int32_t i = 0; i < count && c.ok(); ++i){
        Value key, value;
        std::string here = path + "[" + std::to_string(i) + "]";
        readElement(c, p.innerType, std::string(), key, here, errors, depth);
        readElement(c, p.valueType, std::string(), value, here, errors, depth);
        p.value.elements().push_back(std::move(key));
        p.value.elements().push_back(std::move(value));
      }
    }
    else{
      readElement(c, t, p.structName, p.value, path, errors, depth);
    }
  }

  bool checkCount(Cursor& c, int32_t count, size_t minSize){
    if (!c.ok())
      return false;
    if (count < 0 || (size_t)count * minSize > c.left()){
      c.fail("a count of " + std::to_string(count) + " elements doesn't fit");
      return false;
    }
    return true;
  }

  void readArray(Cursor& c, Property& p, const std::string& path, std::vector<std::string>& errors, int depth){
    int32_t count = c.i32();
    if (!checkCount(c, count, 1))
      return;
    p.value = Value(Value::Array);
    std::vector<Value>& elements = p.value.elements();
    elements.reserve(count);
    const std::string& inner = p.innerType;
    if (inner == "StructProperty"){
      // the elements' struct is in a tag of its own before them
      std::string tagName = name(c);
      std::string tagType = name(c);
      c.i32();
      c.i32();
      std::string structName = name(c);
      if (package_.getFileVersion() >= kVerStructGuidInTag)
        c.guid();
      if (package_.getFileVersion() >= kVerPropertyGuidInTag && c.u8() != 0)
        c.guid();
      (void)tagName;
      if (c.ok() && tagType != "StructProperty"){
        c.fail("an array of structs has an element tag of type " + tagType);
        return;
      }
      p.structName = structName;
      for (int32_t i = 0; i < count && c.ok(); ++i){
        Value e;
        readStruct(c, structName, e, path + "[" + std::to_string(i) + "]", errors, depth);
        elements.push_back(std::move(e));
      }
      return;
    }
    if (inner == "ByteProperty"){
      // bytes, or an enum's names (8 bytes each)
      bool names = count > 0 && c.left() == (size_t)count * 8;
      for (int32_t i = 0; i < count && c.ok(); ++i)
        elements.push_back(names ? Value::fromString(Value::Name, name(c)) : Value::fromInt(c.u8()));
      return;
    }
    for (int32_t i = 0; i < count && c.ok(); ++i){
      Value e;
      readElement(c, inner, std::string(), e, path + "[" + std::to_string(i) + "]", errors, depth);
      elements.push_back(std::move(e));
    }
  }

  //! a value of a type without a tag of its own (an element, a key, or a plain property's value)
  void readElement(Cursor& c, const std::string& t, const std::string& structName, Value& out, const std::string& path, std::vector<std::string>& errors, int depth){
    if (t == "IntProperty")
      out = Value::fromInt(c.i32());
    else if (t == "Int8Property")
      out = Value::fromInt(c.i8());
    else if (t == "Int16Property")
      out = Value::fromInt(c.i16());
    else if (t == "Int64Property")
      out = Value::fromInt(c.i64());
    else if (t == "UInt16Property")
      out = Value::fromInt(c.u16());
    else if (t == "UInt32Property")
      out = Value::fromInt(c.u32());
    else if (t == "UInt64Property")
      out = Value::fromInt((int64_t)c.u64());
    else if (t == "FloatProperty")
      out = Value::fromFloat(c.f32());
    else if (t == "DoubleProperty")
      out = Value::fromFloat(c.f64());
    else if (t == "BoolProperty")
      out = Value::fromBool(c.u8() != 0);
    else if (t == "ByteProperty")
      out = Value::fromInt(c.u8());
    else if (t == "NameProperty" || t == "EnumProperty")
      out = Value::fromString(Value::Name, name(c));
    else if (t == "StrProperty")
      out = Value::fromString(Value::String, c.string());
    else if (t == "ObjectProperty" || t == "ClassProperty" || t == "WeakObjectProperty" || t == "InterfaceProperty" || t == "AssetObjectProperty")
      out = Value::fromObject(c.i32());
    else if (t == "LazyObjectProperty")
      out = Value::fromString(Value::String, c.guid().toString());
    else if (t == "SoftObjectProperty" || t == "SoftClassProperty" || t == "AssetClassProperty")
      out = softObjectPath(c);
    else if (t == "TextProperty")
      readText(c, out);
    else if (t == "DelegateProperty"){
      out = Value(Value::Struct);
      addField(out, "Object", Value::fromObject(c.i32()));
      addField(out, "FunctionName", Value::fromString(Value::Name, name(c)));
    }
    else if (t == "MulticastDelegateProperty" || t == "MulticastInlineDelegateProperty" || t == "MulticastSparseDelegateProperty"){
      int32_t count = c.i32();
      if (!checkCount(c, count, 12))
        return;
      out = Value(Value::Array);
      for (int32_t i = 0; i < count && c.ok(); ++i){
        Value d(Value::Struct);
        addField(d, "Object", Value::fromObject(c.i32()));
        addField(d, "FunctionName", Value::fromString(Value::Name, name(c)));
        out.elements().push_back(std::move(d));
      }
    }
    else if (t == "StructProperty"){
      if (!structName.empty()){
        readStruct(c, structName, out, path, errors, depth);
        return;
      }
      // a map's key or value: the struct isn't named; most are stored as
      // properties, keys are often Guids
      size_t start = c.pos();
      Cursor s = sub(c, start, c.end());
      Value v(Value::Struct);
      std::vector<std::string> inner;
      readProperties(s, v.fields(), path, inner, depth + 1);
      if (s.ok() && !v.fields().empty()){
        out = std::move(v);
        for (const std::string& e : inner)
          errors.push_back(e);
        c.seek(s.pos());
        return;
      }
      c.seek(start);
      out = Value::fromString(Value::String, c.guid().toString());
    }
    else
      c.fail("the type " + t + " isn't read");
  }

  Value softObjectPath(Cursor& c){
    std::string path;
    if (package_.getFileVersion() >= kVerSoftObjectPath){
      path = name(c);
      std::string subPath = c.string();
      if (!subPath.empty())
        path += ":" + subPath;
    }
    else
      path = c.string();
    if (path == "None")
      path.clear();
    return Value::fromString(Value::SoftObject, path);
  }

  void readText(Cursor& c, Value& out){
    c.u32(); // flags
    int8_t history = c.i8();
    if (history == -1){
      // no history: maybe a string that is the same in all cultures
      std::string s;
      if (c.bool32())
        s = c.string();
      out = Value::fromString(Value::Text, s);
    }
    else if (history == 0){
      // the base form: a namespace, a key and the source string
      c.string();
      c.string();
      out = Value::fromString(Value::Text, c.string());
    }
    else if (history == 1 || history == 2){
      // a format ("{0} of {1}") with named or numbered arguments: the format is kept
      readText(c, out);
      int32_t count = c.i32();
      if (!checkCount(c, count, 1))
        return;
      for (int32_t i = 0; i < count && c.ok(); ++i){
        if (history == 1)
          c.string();
        formatArgument(c);
      }
    }
    else if (history == 11){
      // an entry of a string table: the table's id and the key
      std::string table = name(c);
      out = Value::fromString(Value::Text, table + ":" + c.string());
    }
    else
      c.fail("a text of history type " + std::to_string(history) + " isn't read");
  }

  //! an argument of a formatted text: a type, then a number or a text
  void formatArgument(Cursor& c){
    int8_t type = c.i8();
    switch (type){
      case 0: c.i64(); break;  // int
      case 1: c.u64(); break;  // unsigned
      case 2: c.f32(); break;  // float
      case 3: c.f64(); break;  // double
      case 4:{                 // text
        Value ignored;
        readText(c, ignored);
        break;
      }
      case 5: c.i8(); break;   // gender
      default: c.fail("a text's format argument of type " + std::to_string(type) + " isn't read");
    }
  }

  static void addField(Value& s, const char* name, Value value){
    Property p;
    p.name = name;
    p.value = std::move(value);
    s.fields().push_back(std::move(p));
  }

  static void floats(Cursor& c, Value& s, std::initializer_list<const char*> names){
    for (const char* n : names)
      addField(s, n, Value::fromFloat(c.f32()));
  }

  Value vectorStruct(Cursor& c){
    Value v(Value::Struct);
    floats(c, v, {"X", "Y", "Z"});
    return v;
  }

  Value expressionInput(Cursor& c){
    Value v(Value::Struct);
    if (!package_.isFilterEditorOnly())
      addField(v, "Expression", Value::fromObject(c.i32()));
    addField(v, "OutputIndex", Value::fromInt(c.i32()));
    addField(v, "InputName", Value::fromString(Value::Name, name(c)));
    addField(v, "Mask", Value::fromInt(c.i32()));
    addField(v, "MaskR", Value::fromInt(c.i32()));
    addField(v, "MaskG", Value::fromInt(c.i32()));
    addField(v, "MaskB", Value::fromInt(c.i32()));
    addField(v, "MaskA", Value::fromInt(c.i32()));
    return v;
  }

  //! a struct: the ones Unreal stores in binary form are known by name, the others are tagged properties
  void readStruct(Cursor& c, const std::string& s, Value& out, const std::string& path, std::vector<std::string>& errors, int depth){
    out = Value(Value::Struct);
    if (s == "Vector" || s == "Vector_NetQuantize" || s == "Vector_NetQuantize10" || s == "Vector_NetQuantize100" || s == "Vector_NetQuantizeNormal")
      out = vectorStruct(c);
    else if (s == "Vector2D")
      floats(c, out, {"X", "Y"});
    else if (s == "Vector4" || s == "Quat" || s == "Plane")
      floats(c, out, {"X", "Y", "Z", "W"});
    else if (s == "Rotator")
      floats(c, out, {"Pitch", "Yaw", "Roll"});
    else if (s == "LinearColor")
      floats(c, out, {"R", "G", "B", "A"});
    else if (s == "Color"){
      // stored as B, G, R, A
      uint8_t b = c.u8(), g = c.u8(), r = c.u8(), a = c.u8();
      addField(out, "R", Value::fromInt(r));
      addField(out, "G", Value::fromInt(g));
      addField(out, "B", Value::fromInt(b));
      addField(out, "A", Value::fromInt(a));
    }
    else if (s == "IntPoint"){
      addField(out, "X", Value::fromInt(c.i32()));
      addField(out, "Y", Value::fromInt(c.i32()));
    }
    else if (s == "IntVector"){
      addField(out, "X", Value::fromInt(c.i32()));
      addField(out, "Y", Value::fromInt(c.i32()));
      addField(out, "Z", Value::fromInt(c.i32()));
    }
    else if (s == "Box"){
      addField(out, "Min", vectorStruct(c));
      addField(out, "Max", vectorStruct(c));
      addField(out, "IsValid", Value::fromBool(c.u8() != 0));
    }
    else if (s == "Box2D"){
      Value mn(Value::Struct), mx(Value::Struct);
      floats(c, mn, {"X", "Y"});
      floats(c, mx, {"X", "Y"});
      addField(out, "Min", std::move(mn));
      addField(out, "Max", std::move(mx));
      addField(out, "bIsValid", Value::fromBool(c.u8() != 0));
    }
    else if (s == "Matrix"){
      for (const char* plane : {"XPlane", "YPlane", "ZPlane", "WPlane"}){
        Value v(Value::Struct);
        floats(c, v, {"X", "Y", "Z", "W"});
        addField(out, plane, std::move(v));
      }
    }
    else if (s == "Guid")
      out = Value::fromString(Value::String, c.guid().toString());
    else if (s == "DateTime" || s == "Timespan")
      addField(out, "Ticks", Value::fromInt(c.i64()));
    else if (s == "FrameNumber")
      addField(out, "Value", Value::fromInt(c.i32()));
    else if (s == "SoftObjectPath" || s == "SoftClassPath" || s == "StringAssetReference" || s == "StringClassReference")
      out = softObjectPath(c);
    else if (s == "PerPlatformFloat" || s == "PerPlatformInt"){
      bool cooked = c.bool32();
      bool isFloat = s == "PerPlatformFloat";
      addField(out, "Default", isFloat ? Value::fromFloat(c.f32()) : Value::fromInt(c.i32()));
      if (!cooked){
        int32_t count = c.i32();
        if (!checkCount(c, count, 12))
          return;
        Value platforms(Value::Map);
        for (int32_t i = 0; i < count && c.ok(); ++i){
          platforms.elements().push_back(Value::fromString(Value::Name, name(c)));
          platforms.elements().push_back(isFloat ? Value::fromFloat(c.f32()) : Value::fromInt(c.i32()));
        }
        addField(out, "PerPlatform", std::move(platforms));
      }
    }
    else if (s == "RichCurveKey"){
      addField(out, "InterpMode", Value::fromInt(c.u8()));
      addField(out, "TangentMode", Value::fromInt(c.u8()));
      addField(out, "TangentWeightMode", Value::fromInt(c.u8()));
      floats(c, out, {"Time", "Value", "ArriveTangent", "ArriveTangentWeight", "LeaveTangent", "LeaveTangentWeight"});
    }
    else if (s == "SimpleCurveKey")
      floats(c, out, {"Time", "Value"});
    else if (s == "NavAgentSelector")
      addField(out, "PackedBits", Value::fromInt(c.u32()));
    else if (s == "ExpressionInput")
      out = expressionInput(c);
    else if (s == "ColorMaterialInput" || s == "ScalarMaterialInput" || s == "VectorMaterialInput" || s == "Vector2MaterialInput" || s == "ShadingModelMaterialInput"){
      // a material's input: the expression's, and a constant used without one
      out = expressionInput(c);
      addField(out, "UseConstant", Value::fromBool(c.bool32()));
      if (s == "ColorMaterialInput"){
        Value color(Value::Struct);
        uint8_t b = c.u8(), g = c.u8(), r = c.u8(), a = c.u8();
        addField(color, "R", Value::fromInt(r));
        addField(color, "G", Value::fromInt(g));
        addField(color, "B", Value::fromInt(b));
        addField(color, "A", Value::fromInt(a));
        addField(out, "Constant", std::move(color));
      }
      else if (s == "ScalarMaterialInput")
        addField(out, "Constant", Value::fromFloat(c.f32()));
      else if (s == "VectorMaterialInput")
        addField(out, "Constant", vectorStruct(c));
      else if (s == "Vector2MaterialInput"){
        Value v(Value::Struct);
        floats(c, v, {"X", "Y"});
        addField(out, "Constant", std::move(v));
      }
      else
        addField(out, "Constant", Value::fromInt(c.u32()));
    }
    else if (s == "MovieSceneFrameRange"){
      // TRange<FFrameNumber>: each bound a type (exclusive, inclusive, open) and a frame
      for (const char* bound : {"LowerBound", "UpperBound"}){
        Value b(Value::Struct);
        addField(b, "Type", Value::fromInt(c.u8()));
        addField(b, "Value", Value::fromInt(c.i32()));
        addField(out, bound, std::move(b));
      }
    }
    else if (s == "MovieSceneFloatValue"){
      addField(out, "Value", Value::fromFloat(c.f32()));
      addField(out, "InterpMode", Value::fromInt(c.u8()));
      addField(out, "TangentMode", Value::fromInt(c.u8()));
      Value tangent(Value::Struct);
      floats(c, tangent, {"ArriveTangent", "LeaveTangent"});
      addField(tangent, "TangentWeightMode", Value::fromInt(c.u8()));
      floats(c, tangent, {"ArriveTangentWeight", "LeaveTangentWeight"});
      addField(out, "Tangent", std::move(tangent));
    }
    else
      readProperties(c, out.fields(), path, errors, depth + 1);
  }

  const Package& package_;
};

}

// ---------------------------------------------------------------------------
// Package

bool Package::fail(const std::string& message){
  error_ = name_.empty() ? message : name_ + ": " + message;
  return false;
}

bool Package::loadFile(const std::string& path){
  name_ = path;
  std::ifstream in(std::filesystem::path((const char8_t*)path.c_str()), std::ios::binary);
  if (!in)
    return fail("can't open the file");
  std::vector<uint8_t> data((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return load(std::move(data), path);
}

bool Package::load(std::vector<uint8_t> data, const std::string& name){
  *this = Package();
  name_ = name;
  data_ = std::move(data);
  Cursor c(data_, 0, data_.size());
  uint32_t tag = c.u32();
  if (!c.ok())
    return fail("not an Unreal package (too short)");
  if (tag == 0xC1832A9E)
    return fail("a big-endian package; only little-endian ones are read");
  if (tag != kTag)
    return fail("not an Unreal package (no package tag)");
  legacyFileVersion_ = c.i32();
  if (legacyFileVersion_ >= 0)
    return fail("an Unreal Engine 3 package; only Unreal Engine 4 packages are read");
  if (legacyFileVersion_ < -7)
    return fail("an Unreal Engine 5 package (legacy file version " + std::to_string(legacyFileVersion_) + "); only Unreal Engine 4 packages are read so far");
  if (legacyFileVersion_ != -4)
    c.i32(); // the version of Unreal Engine 3 it came from
  fileVersion_ = c.i32();
  licenseeVersion_ = c.i32();
  if (legacyFileVersion_ <= -2){
    int32_t count = c.i32();
    if (count < 0 || count > 10000)
      return fail("the custom versions are damaged");
    for (int32_t i = 0; i < count && c.ok(); ++i){
      CustomVersion v;
      if (legacyFileVersion_ == -2){
        // the enum form: a tag and a version
        v.key.a = c.u32();
        v.version = c.i32();
      }
      else{
        v.key = c.guid();
        v.version = c.i32();
        if (legacyFileVersion_ >= -5)
          c.string(); // the friendly name
      }
      customVersions_.push_back(v);
    }
  }
  if (!c.ok())
    return fail("the summary is damaged: " + c.error());
  if (fileVersion_ == 0 && licenseeVersion_ == 0)
    return fail("an unversioned package (cooked for a game); only a project's own editor files are read");
  if (fileVersion_ < kMinFileVersion || fileVersion_ > kMaxFileVersion)
    return fail("file version " + std::to_string(fileVersion_) + " isn't read (" + std::to_string(kMinFileVersion) + " to " + std::to_string(kMaxFileVersion) + " are: Unreal Engine 4.0 to 4.27)");

  totalHeaderSize_ = c.i32();
  folderName_ = c.string();
  packageFlags_ = c.u32();
  if (packageFlags_ & (kPkgFilterEditorOnly | kPkgCooked))
    return fail("a cooked package (for a game, without its editor data); only a project's own editor files are read");
  int32_t nameCount = c.i32();
  int32_t nameOffset = c.i32();
  if (fileVersion_ >= kVerLocalizationId && !isFilterEditorOnly())
    c.string(); // localization id
  if (fileVersion_ >= kVerTextInPackages){
    c.i32(); // gatherable text: count and offset
    c.i32();
  }
  int32_t exportCount = c.i32();
  int32_t exportOffset = c.i32();
  int32_t importCount = c.i32();
  int32_t importOffset = c.i32();
  c.i32(); // depends offset
  if (fileVersion_ >= kVerSoftPackageReferences){
    c.i32();
    c.i32();
  }
  if (fileVersion_ >= kVerSearchableNames)
    c.i32();
  c.i32(); // thumbnail table offset
  guid_ = c.guid();
  if (!isFilterEditorOnly()){
    if (fileVersion_ >= kVerPackageOwner)
      c.guid(); // persistent guid
    if (fileVersion_ >= kVerPackageOwner && fileVersion_ < kVerNonOuterPackageImport)
      c.guid(); // owner's persistent guid
  }
  int32_t generations = c.i32();
  if (generations < 0 || generations > 100000)
    return fail("the summary is damaged (" + std::to_string(generations) + " generations)");
  c.skip((size_t)generations * 8);
  auto engineVersion = [&c](EngineVersion& v){
    v.major = c.u16();
    v.minor = c.u16();
    v.patch = c.u16();
    v.changelist = c.u32();
    v.branch = c.string();
  };
  if (fileVersion_ >= kVerEngineVersionObject)
    engineVersion(savedBy_);
  else
    savedBy_.changelist = c.u32();
  if (fileVersion_ >= kVerCompatibleEngineVersion)
    engineVersion(compatibleWith_);
  else
    compatibleWith_ = savedBy_;
  uint32_t compressionFlags = c.u32();
  int32_t compressedChunks = c.i32();
  if (c.ok() && (compressedChunks != 0 || compressionFlags != 0))
    return fail("a compressed package; only uncompressed ones are read");
  c.u32(); // package source
  int32_t additional = c.i32();
  if (additional < 0 || additional > 100000)
    return fail("the summary is damaged");
  for (int32_t i = 0; i < additional && c.ok(); ++i)
    c.string();
  if (legacyFileVersion_ > -7)
    c.i32(); // texture allocations
  c.i32(); // asset registry data offset
  bulkDataStart_ = c.i64();
  if (!c.ok())
    return fail("the summary is damaged: " + c.error());

  auto inFile = [this](int32_t offset, int32_t count, size_t minSize){
    return offset >= 0 && count >= 0 && (size_t)offset <= data_.size() && (size_t)count * minSize <= data_.size() - offset;
  };
  if (!inFile(nameOffset, nameCount, 5) || !inFile(importOffset, importCount, 28) || !inFile(exportOffset, exportCount, 40))
    return fail("the summary's tables are outside the file");
  if (bulkDataStart_ < 0 || bulkDataStart_ > (int64_t)data_.size())
    return fail("the bulk data's start is outside the file");

  // names
  c.seek(nameOffset);
  names_.reserve(nameCount);
  for (int32_t i = 0; i < nameCount && c.ok(); ++i){
    names_.push_back(c.string());
    if (fileVersion_ >= kVerNameHashes)
      c.u32(); // two 16-bit hashes
  }
  if (!c.ok())
    return fail("the names are damaged: " + c.error());

  PropertyReader names(*this);
  // imports
  c.seek(importOffset);
  imports_.reserve(importCount);
  for (int32_t i = 0; i < importCount && c.ok(); ++i){
    Import imp;
    imp.classPackage = names.name(c);
    imp.className = names.name(c);
    imp.outer = c.i32();
    imp.name = names.name(c);
    if (fileVersion_ >= kVerNonOuterPackageImport && !isFilterEditorOnly())
      names.name(c); // the package, for imports not inside it
    imports_.push_back(imp);
  }
  if (!c.ok())
    return fail("the imports are damaged: " + c.error());

  // exports
  c.seek(exportOffset);
  exports_.reserve(exportCount);
  for (int32_t i = 0; i < exportCount && c.ok(); ++i){
    Export e;
    e.classIndex = c.i32();
    e.superIndex = c.i32();
    if (fileVersion_ >= kVerTemplateIndex)
      e.templateIndex = c.i32();
    e.outer = c.i32();
    e.name = names.name(c);
    e.objectFlags = c.u32();
    if (fileVersion_ >= kVerExportSizes64){
      e.serialSize = c.i64();
      e.serialOffset = c.i64();
    }
    else{
      e.serialSize = c.i32();
      e.serialOffset = c.i32();
    }
    e.forcedExport = c.bool32();
    e.notForClient = c.bool32();
    e.notForServer = c.bool32();
    c.guid(); // package guid
    c.u32(); // package flags
    if (fileVersion_ >= kVerLoadForEditorGame)
      e.notAlwaysLoadedForEditorGame = c.bool32();
    if (fileVersion_ >= kVerCookedAssetsInEditor)
      e.isAsset = c.bool32();
    if (fileVersion_ >= kVerPreloadDependencies)
      c.skip(5*4);
    exports_.push_back(e);
  }
  if (!c.ok())
    return fail("the exports are damaged: " + c.error());
  int32_t objects = (int32_t)exports_.size();
  int32_t imports = (int32_t)imports_.size();
  auto validIndex = [objects, imports](int32_t index){
    return index == 0 || (index > 0 && index <= objects) || (index < 0 && -index <= imports);
  };
  for (const Import& imp : imports_){
    if (!validIndex(imp.outer))
      return fail("the import " + imp.name + "'s outer is outside the tables");
  }
  for (const Export& e : exports_){
    if (!validIndex(e.outer) || !validIndex(e.classIndex))
      return fail("the export " + e.name + "'s class or outer is outside the tables");
  }
  return true;
}

int Package::getCustomVersion(const Guid& key) const{
  for (const CustomVersion& v : customVersions_){
    if (v.key == key)
      return v.version;
  }
  return -1;
}

const Import* Package::getImport(int32_t index) const{
  if (index >= 0 || (size_t)(-(int64_t)index) > imports_.size())
    return nullptr;
  return &imports_[-index - 1];
}

const Export* Package::getExport(int32_t index) const{
  if (index <= 0 || (size_t)index > exports_.size())
    return nullptr;
  return &exports_[index - 1];
}

std::string Package::getObjectName(int32_t index) const{
  if (const Import* imp = getImport(index))
    return imp->name;
  if (const Export* exp = getExport(index))
    return exp->name;
  return "None";
}

std::string Package::getObjectPath(int32_t index) const{
  // the names from the outermost in; a cycle (a damaged file) is cut
  std::vector<std::string> chain;
  for (int guard = 0; index != 0 && guard < 64; ++guard){
    if (const Import* imp = getImport(index)){
      chain.push_back(imp->name);
      index = imp->outer;
    }
    else if (const Export* exp = getExport(index)){
      chain.push_back(exp->name);
      index = exp->outer;
    }
    else
      break;
  }
  std::reverse(chain.begin(), chain.end());
  std::string path;
  for (size_t i = 0; i < chain.size(); ++i){
    if (i > 0)
      path += (i == 2 && !chain[0].empty() && chain[0][0] == '/') ? ":" : ".";
    path += chain[i];
  }
  return path;
}

std::string Package::getClassName(const Export& exp) const{
  if (exp.classIndex == 0)
    return "Class";
  return getObjectName(exp.classIndex);
}

namespace{

bool endsWith(const std::string& s, const char* suffix){
  size_t n = strlen(suffix);
  return s.size() >= n && s.compare(s.size() - n, n, suffix) == 0;
}

}

bool Package::readObject(size_t exportIndex, Object& object) const{
  object = Object();
  if (exportIndex >= exports_.size())
    return false;
  const Export& exp = exports_[exportIndex];
  if (exp.serialOffset < 0 || exp.serialSize < 0 || exp.serialOffset > (int64_t)data_.size() || exp.serialSize > (int64_t)data_.size() - exp.serialOffset){
    object.errors.push_back("the object's data is outside the file");
    return false;
  }
  size_t start = (size_t)exp.serialOffset;
  size_t end = start + (size_t)exp.serialSize;
  Cursor c(data_, start, end);
  std::string className = getClassName(exp);
  // asset import data stores its source files (JSON) before the properties
  if (endsWith(className, "ImportData")){
    Cursor s(data_, start, end);
    int32_t length = s.i32();
    if (s.ok() && length > 0 && (size_t)length <= s.left()){
      Cursor t(data_, start, end);
      std::string json = t.string();
      if (t.ok() && !json.empty() && (json[0] == '[' || json[0] == '{')){
        Property p;
        p.name = "SourceData";
        p.type = "StrProperty";
        p.size = (uint32_t)(t.pos() - start);
        p.value = Value::fromString(Value::String, json);
        object.properties.push_back(std::move(p));
        c.seek(t.pos());
      }
    }
  }
  PropertyReader reader(*this);
  reader.readProperties(c, object.properties, std::string(), object.errors, 0);
  if (!c.ok()){
    object.errors.push_back("the properties end early: " + c.error());
    object.nativeOffset = (int64_t)end;
    return true;
  }
  // an object that isn't a class default may have a guid
  if (!(exp.objectFlags & kRfClassDefaultObject) && c.left() >= 4){
    if (c.bool32())
      c.skip(16);
  }
  object.nativeOffset = (int64_t)c.pos();
  object.nativeSize = (int64_t)(end - (std::min)(c.pos(), end));

  // bulk data in the class's own data: a header whose payload is where it
  // says, in the size it says (and compressed data starts with the tag)
  Cursor b(data_, c.pos(), end);
  const uint32_t knownFlags = 0x7FFF;
  for (size_t pos = c.pos(); pos + 20 <= end; ){
    b.seek(pos);
    BulkData bulk;
    bulk.headerOffset = (int64_t)pos;
    bulk.flags = b.u32();
    bool wide = (bulk.flags & BulkData::Size64Bit) != 0;
    bulk.elementCount = wide ? b.i64() : b.i32();
    bulk.sizeOnDisk = wide ? b.i64() : b.i32();
    bulk.offset = b.i64();
    size_t headerEnd = b.pos();
    bool valid = b.ok() && (bulk.flags & ~knownFlags) == 0 && !(bulk.flags & BulkData::PayloadInSeperateFile) && !(bulk.flags & BulkData::Unused) &&
      bulk.elementCount > 0 && bulk.sizeOnDisk > 0;
    if (valid){
      if (bulk.flags & BulkData::PayloadAtEndOfFile)
        bulk.offset += bulkDataStart_;
      valid = bulk.offset >= 0 && bulk.offset <= (int64_t)data_.size() && bulk.sizeOnDisk <= (int64_t)data_.size() - bulk.offset;
      if (valid && !(bulk.flags & BulkData::PayloadAtEndOfFile))
        valid = bulk.offset == (int64_t)headerEnd && bulk.offset + bulk.sizeOnDisk <= (int64_t)end;
      if (valid && bulk.isCompressed()){
        Cursor z(data_, (size_t)bulk.offset, (size_t)(bulk.offset + bulk.sizeOnDisk));
        uint32_t ztag = (uint32_t)z.i64();
        z.i64();
        z.i64();
        int64_t uncompressed = z.i64();
        valid = z.ok() && ztag == kTag && uncompressed == bulk.elementCount;
      }
      else if (valid)
        valid = bulk.sizeOnDisk == bulk.elementCount;
    }
    if (valid){
      object.bulkData.push_back(bulk);
      pos = (bulk.flags & BulkData::PayloadAtEndOfFile) ? headerEnd : (size_t)(bulk.offset + bulk.sizeOnDisk);
    }
    else
      ++pos;
  }
  return true;
}

bool Package::readBulkData(const BulkData& bulk, std::vector<uint8_t>& out, std::string* error) const{
  out.clear();
  auto failed = [error](const std::string& message){
    if (error)
      *error = message;
    return false;
  };
  if (bulk.offset < 0 || bulk.sizeOnDisk < 0 || bulk.offset > (int64_t)data_.size() || bulk.sizeOnDisk > (int64_t)data_.size() - bulk.offset)
    return failed("the bulk data is outside the file");
  const uint8_t* p = data_.data() + bulk.offset;
  if (!bulk.isCompressed()){
    out.assign(p, p + bulk.sizeOnDisk);
    return true;
  }
  // blocks of zlib data: the tag and the block size, the sizes of the
  // whole, then the compressed and uncompressed size of each block
  Cursor c(data_, (size_t)bulk.offset, (size_t)(bulk.offset + bulk.sizeOnDisk));
  int64_t tag = c.i64();
  int64_t blockSize = c.i64();
  c.i64();
  int64_t total = c.i64();
  if (!c.ok() || (uint32_t)tag != kTag)
    return failed("the compressed bulk data has no tag");
  if (blockSize <= 0 || total < 0 || total > ((int64_t)1 << 32))
    return failed("the compressed bulk data's sizes are damaged");
  int64_t blocks = (total + blockSize - 1) / blockSize;
  if (blocks * 16 > (int64_t)c.left())
    return failed("the compressed bulk data's blocks are damaged");
  std::vector<std::pair<int64_t, int64_t>> sizes((size_t)blocks);
  for (auto& s : sizes){
    s.first = c.i64();
    s.second = c.i64();
  }
  out.resize((size_t)total);
  size_t written = 0;
  for (const auto& s : sizes){
    if (s.first < 0 || s.second < 0 || s.second > (int64_t)(out.size() - written))
      return failed("a compressed block's size is damaged");
    const uint8_t* in = c.bytes((size_t)s.first);
    if (!in)
      return failed("the compressed bulk data ends early");
    uLongf length = (uLongf)s.second;
    if (uncompress(out.data() + written, &length, in, (uLong)s.first) != Z_OK || (int64_t)length != s.second)
      return failed("a compressed block doesn't decompress");
    written += (size_t)length;
  }
  if ((int64_t)written != total)
    return failed("the compressed blocks don't add up to the size");
  return true;
}

// ---------------------------------------------------------------------------
// JSON

namespace{

class JsonWriter{
public:
  JsonWriter(const Package& package, size_t maxArray) : package_(package), maxArray_(maxArray) {}

  JsonValue objectRef(int32_t index){
    if (index == 0)
      return JsonValue();
    std::string cls;
    if (const Import* imp = package_.getImport(index))
      cls = imp->className;
    else if (const Export* exp = package_.getExport(index))
      cls = package_.getClassName(*exp);
    return JsonValue(cls + "'" + package_.getObjectPath(index) + "'");
  }

  JsonValue value(const Value& v){
    switch (v.kind()){
      case Value::Null: return JsonValue();
      case Value::Bool: return JsonValue(v.getBool());
      case Value::Int: return JsonValue((double)v.getInt());
      case Value::Float: return JsonValue(v.getFloat());
      case Value::String:
      case Value::Name:
      case Value::SoftObject:
      case Value::Text: return JsonValue(v.getString());
      case Value::Object: return objectRef(v.object());
      case Value::Struct: return properties(v.fields());
      case Value::Array:
      case Value::Map:{
        JsonValue a = JsonValue::array();
        const std::vector<Value>& e = v.elements();
        bool map = v.kind() == Value::Map;
        size_t count = map ? e.size()/2 : e.size();
        size_t shown = (maxArray_ > 0 && count > maxArray_) ? maxArray_ : count;
        for (size_t i = 0; i < shown; ++i){
          if (map){
            JsonValue pair = JsonValue::array();
            pair.append(value(e[2*i]));
            pair.append(value(e[2*i+1]));
            a.append(pair);
          }
          else
            a.append(value(e[i]));
        }
        if (shown < count)
          a.append(JsonValue("... " + std::to_string(count - shown) + " more of " + std::to_string(count)));
        return a;
      }
      case Value::Bytes: return JsonValue(hex(v.bytes().data(), v.bytes().size()));
    }
    return JsonValue();
  }

  JsonValue properties(const std::vector<Property>& props){
    JsonValue o = JsonValue::object();
    for (const Property& p : props){
      std::string key = p.name;
      if (p.arrayIndex != 0)
        key += "[" + std::to_string(p.arrayIndex) + "]";
      if (!p.error.empty()){
        JsonValue e = JsonValue::object();
        e.set("type", p.type + (p.structName.empty() ? "" : " " + p.structName));
        e.set("error", p.error);
        o.set(key, e);
      }
      else
        o.set(key, value(p.value));
    }
    return o;
  }

private:
  const Package& package_;
  size_t maxArray_;
};

JsonValue engineVersionJson(const EngineVersion& v){
  return JsonValue(versionString(v));
}

}

JsonValue Package::toJson(size_t maxArray) const{
  JsonWriter w(*this, maxArray);
  JsonValue root = JsonValue::object();
  root.set("package", name_);
  JsonValue s = JsonValue::object();
  s.set("legacyFileVersion", legacyFileVersion_);
  s.set("fileVersion", fileVersion_);
  s.set("licenseeVersion", licenseeVersion_);
  s.set("savedBy", engineVersionJson(savedBy_));
  s.set("compatibleWith", engineVersionJson(compatibleWith_));
  s.set("packageFlags", (double)packageFlags_);
  s.set("folderName", folderName_);
  s.set("guid", guid_.toString());
  s.set("bulkDataStart", (double)bulkDataStart_);
  JsonValue custom = JsonValue::array();
  for (const CustomVersion& v : customVersions_){
    JsonValue cv = JsonValue::object();
    cv.set("key", v.key.toString());
    cv.set("version", v.version);
    custom.append(cv);
  }
  s.set("customVersions", custom);
  root.set("summary", s);

  JsonValue names = JsonValue::array();
  for (const std::string& n : names_)
    names.append(JsonValue(n));
  root.set("names", names);

  JsonValue imports = JsonValue::array();
  for (size_t i = 0; i < imports_.size(); ++i){
    int32_t index = -(int32_t)i - 1;
    JsonValue o = JsonValue::object();
    o.set("index", index);
    o.set("class", imports_[i].classPackage + "." + imports_[i].className);
    o.set("path", getObjectPath(index));
    imports.append(o);
  }
  root.set("imports", imports);

  JsonValue exports = JsonValue::array();
  for (size_t i = 0; i < exports_.size(); ++i){
    const Export& e = exports_[i];
    JsonValue o = JsonValue::object();
    o.set("index", (int)i + 1);
    o.set("class", getClassName(e));
    o.set("path", getObjectPath((int32_t)i + 1));
    if (e.superIndex != 0)
      o.set("super", w.objectRef(e.superIndex));
    if (e.templateIndex != 0)
      o.set("template", w.objectRef(e.templateIndex));
    o.set("objectFlags", (double)e.objectFlags);
    if (e.isAsset)
      o.set("isAsset", true);
    o.set("serialOffset", (double)e.serialOffset);
    o.set("serialSize", (double)e.serialSize);
    Object obj;
    readObject(i, obj);
    o.set("properties", w.properties(obj.properties));
    JsonValue native = JsonValue::object();
    native.set("offset", (double)obj.nativeOffset);
    native.set("size", (double)obj.nativeSize);
    o.set("native", native);
    if (!obj.bulkData.empty()){
      JsonValue bulk = JsonValue::array();
      for (const BulkData& b : obj.bulkData){
        JsonValue bo = JsonValue::object();
        bo.set("headerOffset", (double)b.headerOffset);
        bo.set("flags", (double)b.flags);
        bo.set("compressed", b.isCompressed());
        bo.set("offset", (double)b.offset);
        bo.set("sizeOnDisk", (double)b.sizeOnDisk);
        bo.set("size", (double)b.elementCount);
        // what the data is, by its first bytes
        std::vector<uint8_t> data;
        std::string error;
        if (readBulkData(b, data, &error)){
          static const uint8_t png[] = {0x89, 'P', 'N', 'G'};
          if (data.size() >= 4 && memcmp(data.data(), png, 4) == 0)
            bo.set("content", "PNG");
          bo.set("start", hex(data.data(), (std::min<size_t>)(data.size(), 16)));
        }
        else
          bo.set("error", error);
        bulk.append(bo);
      }
      o.set("bulkData", bulk);
    }
    if (!obj.errors.empty()){
      JsonValue errors = JsonValue::array();
      for (const std::string& err : obj.errors)
        errors.append(JsonValue(err));
      o.set("errors", errors);
    }
    exports.append(o);
  }
  root.set("exports", exports);
  return root;
}

// ---------------------------------------------------------------------------
// ProjectFiles

struct ProjectFiles::Zip{
  ZipReader reader;
  explicit Zip(const std::string& path) : reader(path) {}
};

ProjectFiles::ProjectFiles(){
}

ProjectFiles::~ProjectFiles(){
  delete zip_;
}

bool ProjectFiles::open(const std::string& path){
  delete zip_;
  zip_ = nullptr;
  files_.clear();
  root_ = path;
  namespace fs = std::filesystem;
  std::error_code ec;
  fs::path p((const char8_t*)path.c_str());
  if (fs::is_directory(p, ec)){
    for (fs::recursive_directory_iterator it(p, ec), end; it != end && !ec; it.increment(ec)){
      if (!it->is_regular_file(ec))
        continue;
      std::u8string rel = it->path().lexically_relative(p).generic_u8string();
      files_.push_back(std::string(rel.begin(), rel.end()));
    }
  }
  else if (fs::is_regular_file(p, ec)){
    zip_ = new Zip(path);
    std::vector<std::string> entries = zip_->reader.getEntries();
    if (entries.empty()){
      delete zip_;
      zip_ = nullptr;
      return false;
    }
    for (const std::string& e : entries){
      if (!e.empty() && e.back() != '/')
        files_.push_back(e);
    }
  }
  else
    return false;
  std::sort(files_.begin(), files_.end());
  return true;
}

std::vector<std::string> ProjectFiles::getFiles(const std::vector<std::string>& extensions) const{
  std::vector<std::string> out;
  for (const std::string& f : files_){
    for (const std::string& ext : extensions){
      if (f.size() >= ext.size()){
        bool same = true;
        for (size_t i = 0; i < ext.size() && same; ++i)
          same = tolower((unsigned char)f[f.size() - ext.size() + i]) == tolower((unsigned char)ext[i]);
        if (same){
          out.push_back(f);
          break;
        }
      }
    }
  }
  return out;
}

bool ProjectFiles::read(const std::string& file, std::vector<uint8_t>& data){
  data.clear();
  if (zip_){
    MemReader r = zip_->reader.openEntry(file);
    if (!r.getData())
      return false;
    data.assign((const uint8_t*)r.getData(), (const uint8_t*)r.getData() + r.getSize());
    return true;
  }
  std::string full = root_ + "/" + file;
  std::ifstream in(std::filesystem::path((const char8_t*)full.c_str()), std::ios::binary);
  if (!in)
    return false;
  data.assign(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
  return true;
}

}
}
