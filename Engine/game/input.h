#ifndef CGE_GAME_INPUT_H
#define CGE_GAME_INPUT_H

#include <cge_export.h>

#include <map>
#include <set>
#include <string>
#include <vector>

#include "project.h"

namespace CGE{

//! something the player did, as a game's scripts get it
struct GameEvent{
  enum class Type{
    Key,
    MouseButton,
    MouseMotion,
  };
  Type type = Type::Key;
  //! Key: by what is printed on it, and by its place on a US keyboard (InputAction's names)
  std::string key;
  std::string physicalKey;
  //! MouseButton: InputAction's names
  std::string button;
  //! Key and MouseButton: pressed or released
  bool pressed = false;
  //! Key: the keyboard repeats a key that is held down
  bool echo = false;
  //! MouseButton and MouseMotion: where the mouse is, in pixels of the picture (GameInput::setViewSize) from its top left
  double x = 0;
  double y = 0;
  //! MouseMotion: how far it moved, in pixels
  double dx = 0;
  double dy = 0;
};

//! A running game's input: which of the project's actions are pressed
/*! The program that runs the game (CGERunner, or a test) reports what the
    player does; it waits here until the game's next step (Game::advance),
    which gives it to the scripts event by event. So all of a step sees the
    same input, and a key tapped between two steps isn't lost.

    Besides the project's actions there are Godot's built-in ones, unless
    the project has its own: "ui_accept" (Enter, Space), "ui_select"
    (Space), "ui_cancel" (Escape), "ui_left", "ui_right", "ui_up", "ui_down"
    (the arrow keys). The engine reads no gamepads yet: their buttons in an
    action do nothing. */
class CGE_API GameInput{
public:
  enum class MouseMode{
    Visible,
    Hidden,
    //! hidden and kept in the window; it only reports how far it moves
    Captured,
  };

  //! the project's actions; nothing is pressed then
  void setActions(const std::vector<InputAction>& actions);

  // --- what the player does ---
  //! a key was pressed (again while it is held: a repetition) or released
  void key(const std::string& label, const std::string& place, bool pressed);
  //! a mouse button was pressed or released
  void mouseButton(const std::string& button, bool pressed, double x, double y);
  //! the wheel turned a notch: the button "WheelUp" or "WheelDown", pressed and released at once
  void mouseWheel(bool up, double x, double y);
  //! the mouse moved by dx, dy pixels
  void mouseMotion(double x, double y, double dx, double dy);
  //! releases what is pressed, e.g. when the window loses the focus
  void releaseAll();

  // --- the game's steps ---
  //! takes the next event, whose actions and keys count from now on; false if there is none
  bool nextEvent(GameEvent& event);
  //! a physics step was done: what was just pressed for it isn't any more
  void endPhysicsStep();
  //! the same for a frame's step
  void endFrame();

  // --- what the scripts ask ---
  bool hasAction(const std::string& action) const {return mActions.count(action) > 0;}
  bool isPressed(const std::string& action) const;
  //! pressed or released since the last step of that kind (physics or a frame's), also if it was undone since
  bool isJustPressed(const std::string& action, bool physics) const;
  bool isJustReleased(const std::string& action, bool physics) const;
  bool isKeyPressed(const std::string& label) const;
  bool isPhysicalKeyPressed(const std::string& place) const;
  bool isMouseButtonPressed(const std::string& button) const {return mButtons.count(button) > 0;}
  //! whether an event is of an action
  bool matches(const GameEvent& event, const std::string& action) const;
  double getMouseX() const {return mMouseX;}
  double getMouseY() const {return mMouseY;}

  //! the picture's size as the game has it (ProjectSettings::Picture), which the mouse's places are in; Game sets it when it draws
  void setViewSize(int width, int height) {mViewWidth = width; mViewHeight = height;}
  int getViewWidth() const {return mViewWidth;}
  int getViewHeight() const {return mViewHeight;}

  //! what the game wants of the mouse; who runs it does it
  void setMouseMode(MouseMode mode) {mMouseMode = mode;}
  MouseMode getMouseMode() const {return mMouseMode;}

private:
  struct Action{
    InputAction input;
    //! the keys and buttons that hold it down
    std::set<std::string> held;
    bool pressed[2] = {false, false};
    bool released[2] = {false, false};
  };
  //! an event counts
  void apply(const GameEvent& event);
  static bool matches(const GameEvent& event, const InputAction& action);

  std::map<std::string, Action> mActions;
  std::vector<GameEvent> mEvents;
  //! the keys held as reported (for the repetitions) and as the game knows it, their labels by their places
  std::map<std::string, std::string> mReported;
  std::map<std::string, std::string> mKeys;
  std::set<std::string> mReportedButtons;
  std::set<std::string> mButtons;
  double mMouseX = 0;
  double mMouseY = 0;
  int mViewWidth = 0;
  int mViewHeight = 0;
  MouseMode mMouseMode = MouseMode::Visible;
};

}

#endif
