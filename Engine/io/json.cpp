#include "json.h"

#include <algorithm>
#include <charconv>
#include <clocale>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <locale>
#include <sstream>

namespace CGE{

namespace{

//! a number as JSON writes it (a point as the decimal separator), independent of the C locale
/*! strtod, with the point turned into the C locale's decimal separator;
    much faster than a stream with the classic locale. */
double readNumber(const char* text, size_t length){
  char buffer[64];
  if (length >= sizeof(buffer)){
    std::istringstream in(std::string(text, length));
    in.imbue(std::locale::classic());
    double number = 0;
    in >> number;
    return number;
  }
  memcpy(buffer, text, length);
  buffer[length] = 0;
  char point = *localeconv()->decimal_point;
  if (point != '.'){
    for (char* c = buffer; *c; ++c){
      if (*c == '.')
        *c = point;
    }
  }
  return strtod(buffer, nullptr);
}

//! the significant digits of the shortest decimal that reads back as the number (to_chars' own); at least 1
template<typename T>
int shortestDigits(T number){
  char text[64];
  std::to_chars_result result = std::to_chars(text, text+sizeof(text), number, std::chars_format::scientific);
  int digits = 0;
  for (const char* c = text; c != result.ptr && *c != 'e'; ++c){
    if (*c >= '0' && *c <= '9')
      ++digits;
  }
  return (std::max)(digits, 1);
}

}

//! a recursive descent parser for JsonValue::parse
class JsonParser{
public:
  explicit JsonParser(const std::string& text) : text_(text), pos_(0), line_(1){}

  bool parseDocument(JsonValue& value, std::string* error){
    skipSpace();
    bool ok = parseValue(value, 0);
    if (ok){
      skipSpace();
      if (pos_ < text_.size())
        ok = fail("text after the value");
    }
    if (!ok && error)
      *error = "line " + std::to_string(line_) + ": " + message_;
    return ok;
  }

private:
  //! nesting deeper than this is refused, so the stack can't overflow
  static const int MAX_DEPTH = 256;

  bool fail(const char* message){
    if (message_.empty())
      message_ = message;
    return false;
  }

  bool atEnd() const {return pos_ >= text_.size();}
  char peek() const {return atEnd() ? '\0' : text_[pos_];}

  void skipSpace(){
    while (!atEnd()){
      char c = text_[pos_];
      if (c == '\n')
        ++line_;
      else if (c != ' ' && c != '\t' && c != '\r')
        return;
      ++pos_;
    }
  }

  bool expectWord(const char* word){
    for (const char* c = word; *c; ++c){
      if (peek() != *c)
        return fail("unknown value");
      ++pos_;
    }
    return true;
  }

  bool parseValue(JsonValue& value, int depth){
    if (depth > MAX_DEPTH)
      return fail("nested too deeply");
    value = JsonValue();
    switch (peek()){
      case '{':
        return parseObject(value, depth);
      case '[':
        return parseArray(value, depth);
      case '"':
        value.type_ = JsonValue::String;
        return parseString(value.string_);
      case 't':
        value.type_ = JsonValue::Bool;
        value.bool_ = true;
        return expectWord("true");
      case 'f':
        value.type_ = JsonValue::Bool;
        value.bool_ = false;
        return expectWord("false");
      case 'n':
        return expectWord("null");
      case '\0':
        if (atEnd())
          return fail("unexpected end");
        return fail("unexpected character");
      default:
        return parseNumber(value);
    }
  }

  bool parseObject(JsonValue& value, int depth){
    value.type_ = JsonValue::Object;
    ++pos_;
    skipSpace();
    if (peek() == '}'){
      ++pos_;
      return true;
    }
    while (true){
      skipSpace();
      if (peek() != '"')
        return fail("expected a member name");
      std::string key;
      if (!parseString(key))
        return false;
      skipSpace();
      if (peek() != ':')
        return fail("expected ':'");
      ++pos_;
      skipSpace();
      value.members_.emplace_back(key, JsonValue());
      if (!parseValue(value.members_.back().second, depth+1))
        return false;
      skipSpace();
      char c = peek();
      ++pos_;
      if (c == '}')
        return true;
      if (c != ',')
        return fail("expected ',' or '}'");
    }
  }

  bool parseArray(JsonValue& value, int depth){
    value.type_ = JsonValue::Array;
    ++pos_;
    skipSpace();
    if (peek() == ']'){
      ++pos_;
      return true;
    }
    while (true){
      skipSpace();
      value.elements_.emplace_back();
      if (!parseValue(value.elements_.back(), depth+1))
        return false;
      skipSpace();
      char c = peek();
      ++pos_;
      if (c == ']')
        return true;
      if (c != ',')
        return fail("expected ',' or ']'");
    }
  }

  bool parseHex4(unsigned& code){
    code = 0;
    for (int i = 0; i < 4; ++i){
      char c = peek();
      ++pos_;
      code <<= 4;
      if (c >= '0' && c <= '9')
        code |= c-'0';
      else if (c >= 'a' && c <= 'f')
        code |= c-'a'+10;
      else if (c >= 'A' && c <= 'F')
        code |= c-'A'+10;
      else
        return fail("bad \\u escape");
    }
    return true;
  }

  static void appendUtf8(std::string& out, unsigned code){
    if (code < 0x80)
      out += (char)code;
    else if (code < 0x800){
      out += (char)(0xC0 | (code >> 6));
      out += (char)(0x80 | (code & 0x3F));
    }
    else if (code < 0x10000){
      out += (char)(0xE0 | (code >> 12));
      out += (char)(0x80 | ((code >> 6) & 0x3F));
      out += (char)(0x80 | (code & 0x3F));
    }
    else{
      out += (char)(0xF0 | (code >> 18));
      out += (char)(0x80 | ((code >> 12) & 0x3F));
      out += (char)(0x80 | ((code >> 6) & 0x3F));
      out += (char)(0x80 | (code & 0x3F));
    }
  }

  bool parseString(std::string& out){
    ++pos_;
    while (true){
      if (atEnd())
        return fail("unterminated string");
      char c = text_[pos_++];
      if (c == '"')
        return true;
      if ((unsigned char)c < 0x20)
        return fail("control character in a string");
      if (c != '\\'){
        out += c;
        continue;
      }
      c = peek();
      ++pos_;
      switch (c){
        case '"': out += '"'; break;
        case '\\': out += '\\'; break;
        case '/': out += '/'; break;
        case 'b': out += '\b'; break;
        case 'f': out += '\f'; break;
        case 'n': out += '\n'; break;
        case 'r': out += '\r'; break;
        case 't': out += '\t'; break;
        case 'u':{
          unsigned code;
          if (!parseHex4(code))
            return false;
          //a surrogate pair is one character
          if (code >= 0xD800 && code < 0xDC00 && peek() == '\\' && pos_+1 < text_.size() && text_[pos_+1] == 'u'){
            size_t back = pos_;
            pos_ += 2;
            unsigned low;
            if (!parseHex4(low))
              return false;
            if (low >= 0xDC00 && low < 0xE000)
              code = 0x10000 + ((code-0xD800) << 10) + (low-0xDC00);
            else
              pos_ = back;
          }
          appendUtf8(out, code);
          break;
        }
        default:
          return fail("bad escape in a string");
      }
    }
  }

  static bool isDigit(char c) {return c >= '0' && c <= '9';}

  bool parseNumber(JsonValue& value){
    size_t start = pos_;
    if (peek() == '-')
      ++pos_;
    if (peek() == '0')
      ++pos_;
    else if (isDigit(peek())){
      while (isDigit(peek()))
        ++pos_;
    }
    else
      return fail("unexpected character");
    if (peek() == '.'){
      ++pos_;
      if (!isDigit(peek()))
        return fail("bad number");
      while (isDigit(peek()))
        ++pos_;
    }
    if (peek() == 'e' || peek() == 'E'){
      ++pos_;
      if (peek() == '+' || peek() == '-')
        ++pos_;
      if (!isDigit(peek()))
        return fail("bad number");
      while (isDigit(peek()))
        ++pos_;
    }
    value.type_ = JsonValue::Number;
    value.number_ = readNumber(text_.data()+start, pos_-start);
    return true;
  }

  const std::string& text_;
  size_t pos_;
  int line_;
  std::string message_;
};

namespace{

const JsonValue& nullValue(){
  static const JsonValue null;
  return null;
}

//! the number in the C locale with that many significant digits (as printf's %.*g)
std::string formatNumber(double number, int precision){
  char text[64];
  std::to_chars_result result = std::to_chars(text, text+sizeof(text), number, std::chars_format::general, precision);
  return std::string(text, result.ptr);
}

//! the shortest text that reads back as the same double
std::string shortestNumber(double number){
  //whole numbers as they are (10, not 1e+01)
  if (number == std::floor(number) && std::fabs(number) < 1e15){
    char text[32];
    snprintf(text, sizeof(text), "%.0f", number);
    return strcmp(text, "-0") == 0 ? "0" : text;
  }
  //no fewer digits than the shortest form that reads back can do
  for (int precision = shortestDigits(number); precision < 17; ++precision){
    std::string text = formatNumber(number, precision);
    if (readNumber(text.data(), text.size()) == number)
      return text;
  }
  return formatNumber(number, 17);
}

void writeString(const std::string& text, std::string& out){
  out += '"';
  for (char c : text){
    switch (c){
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      default:
        //the other control characters as escapes; UTF-8 stays as it is
        if ((unsigned char)c < 0x20){
          char escape[8];
          snprintf(escape, sizeof(escape), "\\u%04x", (unsigned char)c);
          out += escape;
        }
        else
          out += c;
    }
  }
  out += '"';
}

void writeValue(const JsonValue& value, int indent, int depth, std::string& out){
  auto newline = [&](int level){
    if (indent <= 0)
      return;
    out += '\n';
    out.append((size_t)(indent*level), ' ');
  };
  switch (value.getType()){
    case JsonValue::Null:
      out += "null";
      break;
    case JsonValue::Bool:
      out += value.getBool() ? "true" : "false";
      break;
    case JsonValue::Number:{
      double number = value.getNumber();
      if (std::isnan(number) || std::isinf(number))
        out += "null";
      else
        out += shortestNumber(number);
      break;
    }
    case JsonValue::String:
      writeString(value.getString(), out);
      break;
    case JsonValue::Array:{
      const std::vector<JsonValue>& elements = value.getElements();
      if (elements.empty()){
        out += "[]";
        break;
      }
      //arrays of numbers (vectors, colours) stay on one line
      bool flat = true;
      for (const JsonValue& element : elements)
        flat = flat && (element.isNumber() || element.isBool() || element.isNull());
      out += '[';
      for (size_t i = 0; i < elements.size(); ++i){
        if (i > 0)
          out += flat && indent > 0 ? ", " : ",";
        if (!flat)
          newline(depth+1);
        writeValue(elements[i], indent, depth+1, out);
      }
      if (!flat)
        newline(depth);
      out += ']';
      break;
    }
    case JsonValue::Object:{
      const auto& members = value.getMembers();
      if (members.empty()){
        out += "{}";
        break;
      }
      out += '{';
      for (size_t i = 0; i < members.size(); ++i){
        if (i > 0)
          out += ',';
        newline(depth+1);
        writeString(members[i].first, out);
        out += indent > 0 ? ": " : ":";
        writeValue(members[i].second, indent, depth+1, out);
      }
      newline(depth);
      out += '}';
      break;
    }
  }
}

}

JsonValue::JsonValue() : type_(Null), bool_(false), number_(0){
}

JsonValue::JsonValue(bool value) : type_(Bool), bool_(value), number_(0){
}

JsonValue::JsonValue(int value) : type_(Number), bool_(false), number_(value){
}

JsonValue::JsonValue(double value) : type_(Number), bool_(false), number_(value){
}

JsonValue::JsonValue(float value) : type_(Number), bool_(false), number_(value){
  //the shortest decimal that is the same float, kept as that decimal
  if (std::isnan(value) || std::isinf(value))
    return;
  for (int precision = shortestDigits(value); precision <= 9; ++precision){
    std::string text = formatNumber(value, precision);
    double number = readNumber(text.data(), text.size());
    if ((float)number == value){
      number_ = number;
      return;
    }
  }
}

JsonValue::JsonValue(const char* value) : type_(String), bool_(false), number_(0), string_(value ? value : ""){
}

JsonValue::JsonValue(const std::string& value) : type_(String), bool_(false), number_(0), string_(value){
}

JsonValue JsonValue::array(){
  JsonValue value;
  value.type_ = Array;
  return value;
}

JsonValue JsonValue::object(){
  JsonValue value;
  value.type_ = Object;
  return value;
}

JsonValue& JsonValue::append(const JsonValue& value){
  if (type_ == Null)
    type_ = Array;
  elements_.push_back(value);
  return elements_.back();
}

JsonValue& JsonValue::append(JsonValue&& value){
  if (type_ == Null)
    type_ = Array;
  elements_.push_back(std::move(value));
  return elements_.back();
}

JsonValue& JsonValue::set(const std::string& key, const JsonValue& value){
  if (type_ == Null)
    type_ = Object;
  for (auto& member : members_){
    if (member.first == key){
      member.second = value;
      return member.second;
    }
  }
  members_.emplace_back(key, value);
  return members_.back().second;
}

JsonValue& JsonValue::set(const std::string& key, JsonValue&& value){
  if (type_ == Null)
    type_ = Object;
  for (auto& member : members_){
    if (member.first == key){
      member.second = std::move(value);
      return member.second;
    }
  }
  members_.emplace_back(key, std::move(value));
  return members_.back().second;
}

std::string JsonValue::write(int indent) const{
  std::string out;
  writeValue(*this, indent, 0, out);
  if (indent > 0)
    out += '\n';
  return out;
}

bool JsonValue::parse(const std::string& text, JsonValue& value, std::string* error){
  JsonParser parser(text);
  if (parser.parseDocument(value, error))
    return true;
  value = JsonValue();
  return false;
}

size_t JsonValue::size() const{
  if (type_ == Array)
    return elements_.size();
  if (type_ == Object)
    return members_.size();
  return 0;
}

const JsonValue& JsonValue::operator[](size_t i) const{
  if (i < elements_.size())
    return elements_[i];
  return nullValue();
}

const JsonValue& JsonValue::operator[](const std::string& key) const{
  for (const auto& member : members_){
    if (member.first == key)
      return member.second;
  }
  return nullValue();
}

bool JsonValue::has(const std::string& key) const{
  for (const auto& member : members_){
    if (member.first == key)
      return true;
  }
  return false;
}

}
