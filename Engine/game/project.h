#ifndef CGE_PROJECT_H
#define CGE_PROJECT_H

#include <cge_export.h>

#include <string>
#include <vector>

#include "../io/json.h"
#include "../renderer/environment.h"

namespace CGE{

//! What triggers an input action, by name, the same on every platform
/*! Keys: "A" to "Z", "0" to "9", "F1" to "F35", "Space", "Enter", "Escape",
    "Tab", "Backspace", "Insert", "Delete", "Home", "End", "PageUp",
    "PageDown", "Left", "Right", "Up", "Down", "Shift", "Ctrl", "Alt",
    "Meta", "CapsLock", "NumLock", "ScrollLock", "Pause", "Print",
    "Keypad0" to "Keypad9", "KeypadEnter", "KeypadAdd", "KeypadSubtract",
    "KeypadMultiply", "KeypadDivide", "KeypadPeriod", and the character for
    the other keys that type one (","). Mouse buttons: "Left", "Right",
    "Middle", "WheelUp", "WheelDown", "WheelLeft", "WheelRight", "X1", "X2".
    Gamepad buttons: "A", "B", "X", "Y", "Back", "Guide", "Start",
    "LeftStick", "RightStick", "LeftShoulder", "RightShoulder", "DpadUp",
    "DpadDown", "DpadLeft", "DpadRight"; its axes in one direction:
    "LeftX-", "LeftX+", "LeftY-" (up), "LeftY+", "RightX-", "RightX+",
    "RightY-", "RightY+", "LeftTrigger", "RightTrigger". */
struct InputAction{
  std::string name;
  //! keys by what is printed on them (they move with the keyboard's layout)
  std::vector<std::string> keys;
  //! keys by their place, named as on a US keyboard
  std::vector<std::string> physicalKeys;
  std::vector<std::string> mouse;
  std::vector<std::string> gamepad;
  //! how far an axis must be moved (0 to 1)
  double deadzone = 0.5;
};

//! A game's project file (project.json): its name, its main level, its window, its input
/*! It lies in the game's folder, the assets' root: the levels name their
    models relative to it, and so does mainLevel. The editor and the
    importers write it, the runner (Game) reads it. Members it doesn't know
    (of a later version) are kept when it is written again. */
class CGE_API ProjectSettings{
public:
  //! the project file's name in the game's folder
  static const char* const FILE_NAME;
  static const int FILE_VERSION = 1;

  //! where a game's picture is in its window, and how large it is for the game
  struct Picture{
    //! in the window's pixels from its top left; around it are black bars
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    //! the pixels it is drawn with; not the ones above: it is scaled to them
    int renderWidth = 0;
    int renderHeight = 0;
    //! its size as the game has it: the mouse's places are in it
    int viewWidth = 0;
    int viewHeight = 0;

    //! from the window's pixels to the game's, and for a distance
    double toViewX(double x) const {return width > 0 ? (x-this->x)*viewWidth/width : 0;}
    double toViewY(double y) const {return height > 0 ? (y-this->y)*viewHeight/height : 0;}
    double scaleX(double dx) const {return width > 0 ? dx*viewWidth/width : 0;}
    double scaleY(double dy) const {return height > 0 ? dy*viewHeight/height : 0;}
  };

  struct CGE_API Window{
    //! in logical pixels (AppWindow::changeSize)
    int width = 1280;
    int height = 720;
    bool fullscreen = false;
    //! the size the picture is made for, which stretch starts from; 0: the window's
    int baseWidth = 0;
    int baseHeight = 0;
    //! how the picture follows the window's size (Godot's modes)
    /*! "disabled": it is as large as the window. "canvas_items": it is
        drawn with the window's pixels, but the game reckons with the base
        size. "viewport": it is drawn with the base size's pixels, and
        scaled up. */
    std::string stretch = "disabled";
    //! what happens when the window has another shape than the base size
    /*! "ignore": the picture is distorted (with "viewport"; else only the
        mouse's places). "keep": black bars. "expand": the picture gets
        wider or higher than the base size. "keep_width": only higher, else
        bars; "keep_height": only wider, else bars. */
    std::string aspect = "keep";

    //! the picture in a window of a size in pixels
    Picture fit(int windowWidth, int windowHeight) const;
  };

  //! what an export (exportGame) needs to know besides
  struct Export{
    //! the game's icon, a square PNG or JPEG file in the game's folder; empty: icon.png there, if there is one
    std::string icon;
    //! files and folders that don't go into the game, relative to its folder; '*' stands for any characters, '?' for one
    std::vector<std::string> exclude;
    //! Android's name for the app, which never changes ("com.company.game")
    std::string applicationId;
    //! the version as it is shown, and Android's number, which grows with each release
    std::string version = "1.0";
    int versionCode = 1;
  };

  std::string name;
  //! the level the game starts with, relative to the game's folder; empty for none
  std::string mainLevel;
  Window window;
  //! the fixed steps of the game's physics per second
  int physicsRate = 60;
  //! how fast things get when they fall, downwards, in m/s²
  float gravity = 9.8f;
  std::vector<InputAction> actions;
  //! what levels without an environment of their own are drawn with (Level::setEnvironment); not enabled: none
  Environment environment;
  Export exports;

  //! nullptr if there is no action of that name
  const InputAction* findAction(const std::string& name) const;

  //! reads the file, an asset (Assets); false (with the reason) if it can't be read or isn't a project file
  bool load(const std::string& path = FILE_NAME, std::string* error = nullptr);
  //! writes it into the file system; false (with the reason) if it can't
  bool save(const std::string& path, std::string* error = nullptr) const;
  JsonValue toJson() const;
  //! false (with the reason) if it isn't a project file; what is missing gets its default
  bool fromJson(const JsonValue& json, std::string* error = nullptr);

private:
  //! the document read, for the members this version doesn't know
  JsonValue read_;
};

}

#endif
