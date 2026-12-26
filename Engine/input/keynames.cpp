// The keys' names for the games' input actions (game/project.h): by what is
// printed on them, and by their place on the keyboard.

#include "keyboard.h"

#include <string>

#if defined(LINUX)
#include <X11/Xutil.h>
#include "../window/nativeLinux.h"
#endif

namespace{

//! the UTF-8 bytes of a code point, a letter in upper case; empty for what isn't printable
std::string printed(unsigned ch){
  if (ch >= 'a' && ch <= 'z')
    ch -= 'a'-'A';
  //Latin-1's small letters, but for the division sign and the two without a capital there
  else if (ch >= 0xe0 && ch <= 0xfe && ch != 0xf7)
    ch -= 0x20;
  if (ch <= 0x20 || (ch >= 0x7f && ch <= 0xa0))
    return "";
  std::string text;
  if (ch < 0x80)
    text += (char)ch;
  else if (ch < 0x800){
    text += (char)(0xc0 | (ch >> 6));
    text += (char)(0x80 | (ch & 0x3f));
  }
  else{
    text += (char)(0xe0 | ((ch >> 12) & 0x0f));
    text += (char)(0x80 | ((ch >> 6) & 0x3f));
    text += (char)(0x80 | (ch & 0x3f));
  }
  return text;
}

struct Name{
  int key;
  const char* name;
};

#if defined(WIN32) || defined(__EMSCRIPTEN__)
//Windows' virtual keys, whose values the browsers' keyCode has, too
const Name NAMES[] = {
  {8, "Backspace"}, {9, "Tab"}, {13, "Enter"}, {16, "Shift"}, {17, "Ctrl"}, {18, "Alt"}, {19, "Pause"}, {20, "CapsLock"},
  {27, "Escape"}, {32, "Space"}, {33, "PageUp"}, {34, "PageDown"}, {35, "End"}, {36, "Home"}, {37, "Left"}, {38, "Up"},
  {39, "Right"}, {40, "Down"}, {44, "Print"}, {45, "Insert"}, {46, "Delete"}, {91, "Meta"}, {92, "Meta"},
  {106, "KeypadMultiply"}, {107, "KeypadAdd"}, {109, "KeypadSubtract"}, {110, "KeypadPeriod"}, {111, "KeypadDivide"},
  {144, "NumLock"}, {145, "ScrollLock"},
};
const int KEYPAD_0 = 0x60;
const int FIRST_F = 0x70;
const int LAST_F = 0x87;
#elif defined(LINUX)
const Name NAMES[] = {
  {XK_BackSpace, "Backspace"}, {XK_Tab, "Tab"}, {XK_Return, "Enter"}, {XK_Shift_L, "Shift"}, {XK_Shift_R, "Shift"},
  {XK_Control_L, "Ctrl"}, {XK_Control_R, "Ctrl"}, {XK_Alt_L, "Alt"}, {XK_Alt_R, "Alt"}, {XK_Pause, "Pause"}, {XK_Caps_Lock, "CapsLock"},
  {XK_Escape, "Escape"}, {XK_space, "Space"}, {XK_Page_Up, "PageUp"}, {XK_Page_Down, "PageDown"}, {XK_End, "End"}, {XK_Home, "Home"},
  {XK_Left, "Left"}, {XK_Up, "Up"}, {XK_Right, "Right"}, {XK_Down, "Down"}, {XK_Print, "Print"}, {XK_Insert, "Insert"},
  {XK_Delete, "Delete"}, {XK_Super_L, "Meta"}, {XK_Super_R, "Meta"}, {XK_Num_Lock, "NumLock"}, {XK_Scroll_Lock, "ScrollLock"},
  {XK_KP_Multiply, "KeypadMultiply"}, {XK_KP_Add, "KeypadAdd"}, {XK_KP_Subtract, "KeypadSubtract"}, {XK_KP_Divide, "KeypadDivide"},
  {XK_KP_Enter, "KeypadEnter"}, {XK_KP_Decimal, "KeypadPeriod"}, {XK_KP_Separator, "KeypadPeriod"}, {XK_KP_Delete, "KeypadPeriod"},
  //the engine gets the keypad's keys as they are without Num Lock
  {XK_KP_Insert, "Keypad0"}, {XK_KP_End, "Keypad1"}, {XK_KP_Down, "Keypad2"}, {XK_KP_Page_Down, "Keypad3"}, {XK_KP_Left, "Keypad4"},
  {XK_KP_Begin, "Keypad5"}, {XK_KP_Right, "Keypad6"}, {XK_KP_Home, "Keypad7"}, {XK_KP_Up, "Keypad8"}, {XK_KP_Page_Up, "Keypad9"},
};
const int KEYPAD_0 = XK_KP_0;
const int FIRST_F = XK_F1;
const int LAST_F = XK_F35;
#elif defined(ANDROID)
const Name NAMES[] = {
  {AKEYCODE_DEL, "Backspace"}, {AKEYCODE_TAB, "Tab"}, {AKEYCODE_ENTER, "Enter"}, {AKEYCODE_SHIFT_LEFT, "Shift"}, {AKEYCODE_SHIFT_RIGHT, "Shift"},
  {AKEYCODE_CTRL_LEFT, "Ctrl"}, {AKEYCODE_CTRL_RIGHT, "Ctrl"}, {AKEYCODE_ALT_LEFT, "Alt"}, {AKEYCODE_ALT_RIGHT, "Alt"},
  {AKEYCODE_BREAK, "Pause"}, {AKEYCODE_CAPS_LOCK, "CapsLock"}, {AKEYCODE_ESCAPE, "Escape"}, {AKEYCODE_SPACE, "Space"},
  {AKEYCODE_PAGE_UP, "PageUp"}, {AKEYCODE_PAGE_DOWN, "PageDown"}, {AKEYCODE_MOVE_END, "End"}, {AKEYCODE_MOVE_HOME, "Home"},
  {AKEYCODE_DPAD_LEFT, "Left"}, {AKEYCODE_DPAD_UP, "Up"}, {AKEYCODE_DPAD_RIGHT, "Right"}, {AKEYCODE_DPAD_DOWN, "Down"},
  {AKEYCODE_SYSRQ, "Print"}, {AKEYCODE_INSERT, "Insert"}, {AKEYCODE_FORWARD_DEL, "Delete"}, {AKEYCODE_META_LEFT, "Meta"},
  {AKEYCODE_META_RIGHT, "Meta"}, {AKEYCODE_NUM_LOCK, "NumLock"}, {AKEYCODE_SCROLL_LOCK, "ScrollLock"},
  {AKEYCODE_NUMPAD_MULTIPLY, "KeypadMultiply"}, {AKEYCODE_NUMPAD_ADD, "KeypadAdd"}, {AKEYCODE_NUMPAD_SUBTRACT, "KeypadSubtract"},
  {AKEYCODE_NUMPAD_DIVIDE, "KeypadDivide"}, {AKEYCODE_NUMPAD_ENTER, "KeypadEnter"}, {AKEYCODE_NUMPAD_DOT, "KeypadPeriod"},
  {AKEYCODE_COMMA, ","}, {AKEYCODE_PERIOD, "."}, {AKEYCODE_MINUS, "-"}, {AKEYCODE_EQUALS, "="}, {AKEYCODE_SLASH, "/"},
  {AKEYCODE_BACKSLASH, "\\"}, {AKEYCODE_SEMICOLON, ";"}, {AKEYCODE_APOSTROPHE, "'"}, {AKEYCODE_GRAVE, "`"},
  {AKEYCODE_LEFT_BRACKET, "["}, {AKEYCODE_RIGHT_BRACKET, "]"},
};
const int KEYPAD_0 = AKEYCODE_NUMPAD_0;
const int FIRST_F = AKEYCODE_F1;
const int LAST_F = AKEYCODE_F12;
#endif

//! the name of a key that types no character, the same for its label and its place; empty for the others
std::string fixedName(int key){
  for (const Name& name : NAMES){
    if (name.key == key)
      return name.name;
  }
  if (key >= KEYPAD_0 && key < KEYPAD_0+10)
    return "Keypad"+std::to_string(key-KEYPAD_0);
  if (key >= FIRST_F && key <= LAST_F)
    return "F"+std::to_string(key-FIRST_F+1);
  return "";
}

#if defined(WIN32) || defined(LINUX)
//! the US keyboard's key at a scan code (set 1, which Linux' key codes have, too, in the main block)
std::string placeOf(unsigned scanCode){
  static const char* const ROWS[] = {
    //0x02, 0x10, 0x1e, 0x2b
    "1234567890-=", "QWERTYUIOP[]", "ASDFGHJKL;'`", "\\ZXCVBNM,./"};
  static const unsigned STARTS[] = {0x02, 0x10, 0x1e, 0x2b};
  for (int i = 0; i < 4; ++i){
    std::string row = ROWS[i];
    if (scanCode >= STARTS[i] && scanCode < STARTS[i]+row.size())
      return row.substr(scanCode-STARTS[i], 1);
  }
  return "";
}
#endif

}

using namespace Input;

std::string Keyboard::getLabel(int key) const{
  std::string name = fixedName(key);
  if (!name.empty())
    return name;
#if defined(WIN32)
  //the character without modifiers; the highest bit marks a dead key
  return printed(MapVirtualKeyW((UINT)key, MAPVK_VK_TO_CHAR) & 0xffff);
#elif defined(LINUX)
  //KeySyms are Latin-1 or 0x01000000 + Unicode
  if (key < 0x100)
    return printed((unsigned)key);
  if ((key & 0xff000000) == 0x01000000)
    return printed((unsigned)key & 0xffffff);
  switch (key){
    case XK_dead_circumflex: return "^";
    case XK_dead_acute: return printed(0xb4);
    case XK_dead_grave: return "`";
    case XK_dead_tilde: return "~";
    default: return "";
  }
#elif defined(__EMSCRIPTEN__)
  auto names = names_.find(key);
  if (names != names_.end() && !names->second.first.empty())
    return names->second.first;
  return (key >= '0' && key <= '9') || (key >= 'A' && key <= 'Z') ? std::string(1, (char)key) : std::string();
#elif defined(ANDROID)
  if (key >= AKEYCODE_0 && key <= AKEYCODE_9)
    return std::string(1, (char)('0'+key-AKEYCODE_0));
  if (key >= AKEYCODE_A && key <= AKEYCODE_Z)
    return std::string(1, (char)('A'+key-AKEYCODE_A));
  return "";
#endif
}

std::string Keyboard::getPlace(int key) const{
  std::string name = fixedName(key);
  if (!name.empty())
    return name;
#if defined(WIN32)
  std::string place = placeOf(MapVirtualKeyW((UINT)key, MAPVK_VK_TO_VSC));
  return place.empty() ? getLabel(key) : place;
#elif defined(LINUX)
  CGE::X11Window* window = dynamic_cast<CGE::X11Window*>(CGE::Engine::instance()->getWindow());
  KeyCode code = window && window->getDisplay() ? XKeysymToKeycode(window->getDisplay(), (KeySym)key) : 0;
  //X11's key codes are the kernel's and 8
  std::string place = code >= 8 ? placeOf(code-8u) : std::string();
  return place.empty() ? getLabel(key) : place;
#elif defined(__EMSCRIPTEN__)
  auto names = names_.find(key);
  return names != names_.end() && !names->second.second.empty() ? names->second.second : getLabel(key);
#else
  //the key codes are places already
  return getLabel(key);
#endif
}

#if defined(__EMSCRIPTEN__)
void Keyboard::setBrowserNames(int key, const char* label, const char* code){
  std::pair<std::string, std::string>& names = names_[key];
  //a single character, as it is without Shift (empty: not known now, the one before stays)
  std::string text = label;
  if (text.size() == 1)
    names.first = printed((unsigned char)text[0]);
  else if (text.size() == 2 && ((unsigned char)text[0] & 0xe0) == 0xc0)
    names.first = printed((((unsigned char)text[0] & 0x1fu) << 6) | ((unsigned char)text[1] & 0x3fu));
  //"KeyW", "Digit1", "Comma"
  text = code;
  names.second.clear();
  if (text.size() == 4 && text.compare(0, 3, "Key") == 0)
    names.second = text.substr(3);
  else if (text.size() == 6 && text.compare(0, 5, "Digit") == 0)
    names.second = text.substr(5);
  else{
    static const std::pair<const char*, const char*> CODES[] = {
      {"Minus", "-"}, {"Equal", "="}, {"BracketLeft", "["}, {"BracketRight", "]"}, {"Semicolon", ";"}, {"Quote", "'"},
      {"Backquote", "`"}, {"Backslash", "\\"}, {"Comma", ","}, {"Period", "."}, {"Slash", "/"}};
    for (const auto& entry : CODES){
      if (text == entry.first)
        names.second = entry.second;
    }
  }
}
#endif
