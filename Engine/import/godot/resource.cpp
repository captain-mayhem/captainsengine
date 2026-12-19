// Godot's text resources (resource.h): a parser of the sections and of the
// values, as Godot's documentation of the TSCN format and its files show
// them. Unknown constructs are read by their syntax, Name(arguments), so a
// new value type doesn't stop the reader.

#include "resource.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iterator>

namespace CGE{

namespace Godot{

namespace{

const Value kNull;

bool isIdentStart(char c){
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

bool isIdentChar(char c){
  return isIdentStart(c) || (c >= '0' && c <= '9');
}

void appendUtf8(std::string& out, uint32_t c){
  if (c < 0x80)
    out += (char)c;
  else if (c < 0x800){
    out += (char)(0xC0 | (c >> 6));
    out += (char)(0x80 | (c & 0x3F));
  }
  else if (c < 0x10000){
    out += (char)(0xE0 | (c >> 12));
    out += (char)(0x80 | ((c >> 6) & 0x3F));
    out += (char)(0x80 | (c & 0x3F));
  }
  else{
    out += (char)(0xF0 | (c >> 18));
    out += (char)(0x80 | ((c >> 12) & 0x3F));
    out += (char)(0x80 | ((c >> 6) & 0x3F));
    out += (char)(0x80 | (c & 0x3F));
  }
}

//! Reads the text: sections, properties and values; the first error stops it
class Parser{
public:
  explicit Parser(const std::string& text) : text_(text){
    // a UTF-8 byte order mark
    if (text_.compare(0, 3, "\xEF\xBB\xBF") == 0)
      pos_ = 3;
  }

  bool run(std::vector<Section>& sections, std::string& error){
    sections.clear();
    while (true){
      skipSpace();
      if (pos_ >= text_.size())
        return true;
      if (text_[pos_] == '['){
        Section section;
        section.line = line_;
        if (!header(section))
          return failed(error);
        sections.push_back(std::move(section));
        continue;
      }
      // a property before any section (a project file's config_version) goes into an untagged section
      if (sections.empty()){
        sections.emplace_back();
        sections.back().line = line_;
      }
      std::string key;
      Value value;
      if (!property(key, value))
        return failed(error);
      sections.back().properties.emplace_back(std::move(key), std::move(value));
    }
  }

private:
  bool failed(std::string& error){
    error = "line " + std::to_string(errorLine_) + ": " + error_;
    return false;
  }

  bool fail(const std::string& what){
    return failAt(line_, what);
  }

  bool failAt(int line, const std::string& what){
    if (error_.empty()){
      error_ = what;
      errorLine_ = line;
    }
    return false;
  }

  char peek() const {return pos_ < text_.size() ? text_[pos_] : '\0';}

  void next(){
    if (pos_ < text_.size()){
      if (text_[pos_] == '\n')
        ++line_;
      ++pos_;
    }
  }

  //! white space, line ends and comments (';' to the end of the line)
  void skipSpace(){
    while (pos_ < text_.size()){
      char c = text_[pos_];
      if (c == ';'){
        while (pos_ < text_.size() && text_[pos_] != '\n')
          next();
      }
      else if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
        next();
      else
        break;
    }
  }

  bool expect(char c){
    skipSpace();
    if (peek() != c)
      return fail(std::string("expected '") + c + "'" + found());
    next();
    return true;
  }

  std::string found() const{
    if (pos_ >= text_.size())
      return " at the end of the file";
    return std::string(", found '") + text_[pos_] + "'";
  }

  std::string identifier(){
    std::string out;
    while (pos_ < text_.size() && isIdentChar(text_[pos_])){
      out += text_[pos_];
      next();
    }
    return out;
  }

  //! [tag name=value ...]
  bool header(Section& section){
    next();
    skipSpace();
    section.tag = identifier();
    if (section.tag.empty())
      return fail("a section without a tag");
    while (true){
      skipSpace();
      char c = peek();
      if (c == ']'){
        next();
        return true;
      }
      if (!isIdentStart(c))
        return fail("expected an attribute or ']' in [" + section.tag + "]" + found());
      std::string name = identifier();
      if (!expect('='))
        return false;
      Value value;
      if (!parseValue(value))
        return false;
      section.attributes.emplace_back(std::move(name), std::move(value));
    }
  }

  //! key = value; the key may have '/' (surface_material_override/0, config/name) or be quoted
  bool property(std::string& key, Value& value){
    if (peek() == '"'){
      if (!quoted(key))
        return false;
    }
    else{
      size_t start = pos_;
      while (pos_ < text_.size() && text_[pos_] != '=' && text_[pos_] != '\n')
        ++pos_;
      key = text_.substr(start, pos_ - start);
      while (!key.empty() && (key.back() == ' ' || key.back() == '\t' || key.back() == '\r'))
        key.pop_back();
    }
    if (key.empty())
      return fail("a property without a name");
    // the '=' on the key's line
    if (peek() != '=')
      return fail("expected '=' after " + key + found());
    next();
    return parseValue(value);
  }

  //! "text" with its escapes; the quote is next
  bool quoted(std::string& out){
    int start = line_;
    next();
    out.clear();
    while (true){
      if (pos_ >= text_.size())
        return failAt(start, "a string isn't closed");
      char c = text_[pos_];
      next();
      if (c == '"')
        return true;
      if (c != '\\'){
        out += c;
        continue;
      }
      if (pos_ >= text_.size())
        return failAt(start, "a string isn't closed");
      char e = text_[pos_];
      next();
      switch (e){
        case 'n': out += '\n'; break;
        case 't': out += '\t'; break;
        case 'r': out += '\r'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'u':
        case 'U':{
          int digits = e == 'u' ? 4 : 6;
          uint32_t code = 0;
          for (int i = 0; i < digits; ++i){
            char h = peek();
            int v = h >= '0' && h <= '9' ? h - '0' : h >= 'a' && h <= 'f' ? h - 'a' + 10 : h >= 'A' && h <= 'F' ? h - 'A' + 10 : -1;
            if (v < 0)
              return fail("a \\" + std::string(1, e) + " escape without its hexadecimal digits");
            code = code * 16 + (uint32_t)v;
            next();
          }
          // a UTF-16 surrogate pair, as Godot writes characters beyond the BMP with \u
          if (code >= 0xD800 && code <= 0xDBFF && text_.compare(pos_, 2, "\\u") == 0){
            uint32_t low = (uint32_t)strtoul(text_.substr(pos_ + 2, 4).c_str(), nullptr, 16);
            if (low >= 0xDC00 && low <= 0xDFFF){
              for (int i = 0; i < 6; ++i)
                next();
              code = 0x10000 + ((code - 0xD800) << 10) + (low - 0xDC00);
            }
          }
          appendUtf8(out, code);
          break;
        }
        default:
          // \" \\ \' and anything else: the character itself
          out += e;
      }
    }
  }

  bool number(Value& value){
    size_t start = pos_;
    if (peek() == '-' || peek() == '+')
      next();
    // -inf
    if (text_.compare(pos_, 3, "inf") == 0 && !isIdentChar(pos_ + 3 < text_.size() ? text_[pos_ + 3] : '\0')){
      pos_ += 3;
      value = Value::number(text_[start] == '-' ? -INFINITY : INFINITY);
      return true;
    }
    bool isFloat = false;
    while (pos_ < text_.size()){
      char c = text_[pos_];
      if (c >= '0' && c <= '9')
        ++pos_;
      else if (c == '.' || c == 'e' || c == 'E'){
        isFloat = true;
        ++pos_;
        if ((c == 'e' || c == 'E') && (peek() == '-' || peek() == '+'))
          ++pos_;
      }
      else
        break;
    }
    std::string token = text_.substr(start, pos_ - start);
    if (token.empty() || token == "-" || token == "+")
      return fail("expected a number" + found());
    char* end = nullptr;
    if (isFloat){
      double d = strtod(token.c_str(), &end);
      if (*end != '\0')
        return fail("not a number: " + token);
      value = Value::number(d);
    }
    else{
      long long i = strtoll(token.c_str(), &end, 10);
      if (*end != '\0')
        return fail("not a number: " + token);
      value = Value::integer(i);
    }
    return true;
  }

  //! a list of values up to close, separated by commas (a comma before close is allowed)
  bool list(char close, Value& into){
    while (true){
      skipSpace();
      if (peek() == close){
        next();
        return true;
      }
      Value element;
      if (!parseValue(element))
        return false;
      into.append(std::move(element));
      skipSpace();
      if (peek() == ','){
        next();
        continue;
      }
      if (peek() != close)
        return fail(std::string("expected ',' or '") + close + "'" + found());
    }
  }

  //! {key: value, ...} (or Object's "key": value after its class), up to close
  bool members(char close, Value& into){
    while (true){
      skipSpace();
      if (peek() == close){
        next();
        return true;
      }
      Value key, member;
      if (!parseValue(key))
        return false;
      if (!expect(':'))
        return false;
      if (!parseValue(member))
        return false;
      into.set(std::move(key), std::move(member));
      skipSpace();
      if (peek() == ','){
        next();
        continue;
      }
      if (peek() != close)
        return fail(std::string("expected ',' or '") + close + "'" + found());
    }
  }

  bool parseValue(Value& value){
    // the depth of nesting, against files that would overflow the stack
    if (++depth_ > 256)
      return fail("values nested too deeply");
    bool ok = valueAt(value);
    --depth_;
    return ok;
  }

  bool valueAt(Value& value){
    skipSpace();
    char c = peek();
    if (c == '"'){
      std::string s;
      if (!quoted(s))
        return false;
      value = Value::string(s);
      return true;
    }
    if ((c == '&' || c == '^') && pos_ + 1 < text_.size() && text_[pos_ + 1] == '"'){
      next();
      std::string s;
      if (!quoted(s))
        return false;
      value = Value::string(s, c == '&' ? Value::Type::StringName : Value::Type::NodePath);
      return true;
    }
    if (c == '['){
      next();
      value = Value::array();
      return list(']', value);
    }
    if (c == '{'){
      next();
      value = Value::dictionary();
      return members('}', value);
    }
    if (c == '-' || c == '+' || c == '.' || (c >= '0' && c <= '9'))
      return number(value);
    if (!isIdentStart(c))
      return fail("expected a value" + found());
    std::string name = identifier();
    if (name == "true" || name == "false"){
      value = Value::boolean(name == "true");
      return true;
    }
    if (name == "null" || name == "nil"){
      value = Value();
      return true;
    }
    if (name == "inf" || name == "inf_neg" || name == "nan"){
      value = Value::number(name == "nan" ? NAN : name == "inf" ? INFINITY : -INFINITY);
      return true;
    }
    skipSpace();
    // a typed container, Array[int]([1, 2]) or Dictionary[String, int]({...}): the container itself
    if (peek() == '[' && (name == "Array" || name == "Dictionary")){
      int brackets = 0;
      do{
        if (pos_ >= text_.size())
          return fail("the type of a typed " + name + " isn't closed");
        if (text_[pos_] == '[')
          ++brackets;
        else if (text_[pos_] == ']')
          --brackets;
        next();
      } while (brackets > 0);
      if (!expect('('))
        return false;
      if (!parseValue(value))
        return false;
      if ((name == "Array" && !value.isArray()) || (name == "Dictionary" && !value.isDictionary()))
        return fail("a typed " + name + " without its " + (name == "Array" ? "array" : "dictionary"));
      return expect(')');
    }
    if (peek() != '(')
      return fail("expected '(' after " + name + found());
    next();
    value = Value::construct(name);
    if (name == "Object"){
      // Object(Class, "member": value, ...)
      skipSpace();
      std::string cls = identifier();
      if (cls.empty())
        return fail("an Object without its class");
      value.append(Value::string(cls));
      skipSpace();
      if (peek() == ','){
        next();
        return members(')', value);
      }
      return expect(')');
    }
    return list(')', value);
  }

  const std::string& text_;
  size_t pos_ = 0;
  int line_ = 1;
  int depth_ = 0;
  std::string error_;
  int errorLine_ = 0;
};

std::string numberText(double d){
  if (std::isnan(d))
    return "nan";
  if (std::isinf(d))
    return d < 0 ? "-inf" : "inf";
  char buffer[32];
  snprintf(buffer, sizeof(buffer), "%.9g", d);
  std::string s = buffer;
  if (s.find_first_of(".en") == std::string::npos)
    s += ".0";
  return s;
}

std::string quote(const std::string& s){
  std::string out = "\"";
  for (char c : s){
    switch (c){
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\t': out += "\\t"; break;
      case '\r': out += "\\r"; break;
      default: out += c;
    }
  }
  return out + "\"";
}

int base64Digit(char c){
  if (c >= 'A' && c <= 'Z')
    return c - 'A';
  if (c >= 'a' && c <= 'z')
    return c - 'a' + 26;
  if (c >= '0' && c <= '9')
    return c - '0' + 52;
  if (c == '+')
    return 62;
  if (c == '/')
    return 63;
  return -1;
}

}

// --- Value ---

Value Value::boolean(bool b){
  Value v;
  v.type_ = Type::Bool;
  v.bool_ = b;
  return v;
}

Value Value::integer(int64_t i){
  Value v;
  v.type_ = Type::Int;
  v.int_ = i;
  return v;
}

Value Value::number(double d){
  Value v;
  v.type_ = Type::Float;
  v.float_ = d;
  return v;
}

Value Value::string(const std::string& s, Type type){
  Value v;
  v.type_ = type;
  v.text_ = s;
  return v;
}

Value Value::array(){
  Value v;
  v.type_ = Type::Array;
  return v;
}

Value Value::dictionary(){
  Value v;
  v.type_ = Type::Dictionary;
  return v;
}

Value Value::construct(const std::string& name){
  Value v;
  v.type_ = Type::Construct;
  v.name_ = name;
  return v;
}

int64_t Value::getInt(int64_t def) const{
  if (type_ == Type::Int)
    return int_;
  if (type_ == Type::Float && std::isfinite(float_))
    return (int64_t)float_;
  return def;
}

double Value::getNumber(double def) const{
  if (type_ == Type::Int)
    return (double)int_;
  if (type_ == Type::Float)
    return float_;
  return def;
}

std::string Value::getString(const std::string& def) const{
  if (isString())
    return text_;
  // NodePath("path"), StringName("name")
  if ((isConstruct("NodePath") || isConstruct("StringName")) && elements_.size() == 1 && elements_[0].isString())
    return elements_[0].text_;
  return def;
}

const Value& Value::operator[](const std::string& key) const{
  for (const auto& member : members_){
    if (member.first.isString() && member.first.text_ == key)
      return member.second;
  }
  return kNull;
}

bool Value::has(const std::string& key) const{
  for (const auto& member : members_){
    if (member.first.isString() && member.first.text_ == key)
      return true;
  }
  return false;
}

bool Value::getNumbers(std::vector<double>& out) const{
  out.clear();
  if (type_ != Type::Construct && type_ != Type::Array)
    return false;
  for (const Value& e : elements_){
    if (!e.isNumber())
      return false;
    out.push_back(e.getNumber());
  }
  return true;
}

bool Value::getBytes(std::vector<uint8_t>& out) const{
  out.clear();
  if (!isConstruct("PackedByteArray"))
    return false;
  // format 4: one base64 string; format 3: the bytes as numbers
  if (elements_.size() == 1 && elements_[0].isString())
    return decodeBase64(elements_[0].text_, out);
  for (const Value& e : elements_){
    if (e.type_ != Type::Int || e.int_ < 0 || e.int_ > 255){
      out.clear();
      return false;
    }
    out.push_back((uint8_t)e.int_);
  }
  return true;
}

std::string Value::getResourceId() const{
  if ((!isSubResource() && !isExtResource()) || elements_.size() != 1)
    return std::string();
  // Godot 4 writes the id as a string, Godot 3 as a number
  const Value& id = elements_[0];
  if (id.isString())
    return id.text_;
  if (id.type_ == Type::Int)
    return std::to_string(id.int_);
  return std::string();
}

std::string Value::toText() const{
  switch (type_){
    case Type::Null: return "null";
    case Type::Bool: return bool_ ? "true" : "false";
    case Type::Int: return std::to_string(int_);
    case Type::Float: return numberText(float_);
    case Type::String: return quote(text_);
    case Type::StringName: return "&" + quote(text_);
    case Type::NodePath: return "^" + quote(text_);
    case Type::Array:{
      std::string out = "[";
      for (size_t i = 0; i < elements_.size(); ++i)
        out += (i ? ", " : "") + elements_[i].toText();
      return out + "]";
    }
    case Type::Dictionary:{
      std::string out = "{";
      for (size_t i = 0; i < members_.size(); ++i)
        out += (i ? ",\n" : "\n") + members_[i].first.toText() + ": " + members_[i].second.toText();
      return out + (members_.empty() ? "}" : "\n}");
    }
    case Type::Construct:{
      std::string out = name_ + "(";
      if (name_ == "Object" && !elements_.empty()){
        out += elements_[0].text_;
        for (const auto& member : members_)
          out += "," + member.first.toText() + ":" + member.second.toText();
        return out + ")";
      }
      for (size_t i = 0; i < elements_.size(); ++i)
        out += (i ? ", " : "") + elements_[i].toText();
      return out + ")";
    }
  }
  return std::string();
}

// --- Section ---

const Value& Section::attribute(const std::string& name) const{
  for (const auto& a : attributes){
    if (a.first == name)
      return a.second;
  }
  return kNull;
}

const Value& Section::property(const std::string& name) const{
  for (const auto& p : properties){
    if (p.first == name)
      return p.second;
  }
  return kNull;
}

bool Section::hasProperty(const std::string& name) const{
  for (const auto& p : properties){
    if (p.first == name)
      return true;
  }
  return false;
}

// --- TextResource ---

bool TextResource::parse(const std::string& text, std::string& error){
  Parser parser(text);
  if (!parser.run(sections_, error)){
    sections_.clear();
    return false;
  }
  return true;
}

bool TextResource::load(const std::string& path, std::string& error){
  std::ifstream in(path, std::ios::binary);
  if (!in){
    error = "can't be read";
    return false;
  }
  std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  return parse(text, error);
}

const Section* TextResource::getHeader() const{
  if (!sections_.empty() && (sections_[0].tag == "gd_scene" || sections_[0].tag == "gd_resource"))
    return &sections_[0];
  return nullptr;
}

std::string TextResource::getKind() const{
  const Section* header = getHeader();
  return header ? header->tag : std::string();
}

int TextResource::getFormat() const{
  const Section* header = getHeader();
  return header ? (int)header->attribute("format").getInt(0) : 0;
}

std::vector<const Section*> TextResource::sectionsTagged(const std::string& tag) const{
  std::vector<const Section*> out;
  for (const Section& s : sections_){
    if (s.tag == tag)
      out.push_back(&s);
  }
  return out;
}

const Section* TextResource::findExtResource(const std::string& id) const{
  for (const Section& s : sections_){
    if (s.tag != "ext_resource")
      continue;
    const Value& v = s.attribute("id");
    if ((v.isString() && v.getString() == id) || (v.getType() == Value::Type::Int && std::to_string(v.getInt()) == id))
      return &s;
  }
  return nullptr;
}

const Section* TextResource::findSubResource(const std::string& id) const{
  for (const Section& s : sections_){
    if (s.tag != "sub_resource")
      continue;
    const Value& v = s.attribute("id");
    if ((v.isString() && v.getString() == id) || (v.getType() == Value::Type::Int && std::to_string(v.getInt()) == id))
      return &s;
  }
  return nullptr;
}

const Section* TextResource::getMainResource() const{
  for (const Section& s : sections_){
    if (s.tag == "resource")
      return &s;
  }
  return nullptr;
}

bool decodeBase64(const std::string& text, std::vector<uint8_t>& out){
  out.clear();
  uint32_t bits = 0;
  int count = 0;
  size_t padding = 0;
  for (char c : text){
    if (c == ' ' || c == '\n' || c == '\r' || c == '\t')
      continue;
    if (c == '='){
      ++padding;
      continue;
    }
    // nothing but padding after padding
    if (padding > 0)
      return false;
    int d = base64Digit(c);
    if (d < 0)
      return false;
    bits = (bits << 6) | (uint32_t)d;
    count += 6;
    if (count >= 8){
      count -= 8;
      out.push_back((uint8_t)((bits >> count) & 0xFF));
    }
  }
  // a single digit left over isn't a byte
  if (count >= 6 || padding > 2){
    out.clear();
    return false;
  }
  return true;
}

}

}
