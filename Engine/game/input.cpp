#include "input.h"

#include <algorithm>

namespace CGE{

namespace{

bool contains(const std::vector<std::string>& names, const std::string& name){
  return !name.empty() && std::find(names.begin(), names.end(), name) != names.end();
}

//! Godot's built-in actions that a game without an interface has a use for
std::vector<InputAction> builtinActions(){
  const std::pair<const char*, std::vector<std::string>> keys[] = {
    {"ui_accept", {"Enter", "KeypadEnter", "Space"}}, {"ui_select", {"Space"}}, {"ui_cancel", {"Escape"}},
    {"ui_left", {"Left"}}, {"ui_right", {"Right"}}, {"ui_up", {"Up"}}, {"ui_down", {"Down"}},
  };
  std::vector<InputAction> actions;
  for (const auto& entry : keys){
    InputAction action;
    action.name = entry.first;
    action.keys = entry.second;
    actions.push_back(action);
  }
  return actions;
}

}

void GameInput::setActions(const std::vector<InputAction>& actions){
  mActions.clear();
  mEvents.clear();
  mReported.clear();
  mKeys.clear();
  mReportedButtons.clear();
  mButtons.clear();
  for (const InputAction& action : builtinActions())
    mActions[action.name].input = action;
  for (const InputAction& action : actions)
    mActions[action.name].input = action;
}

void GameInput::key(const std::string& label, const std::string& place, bool pressed){
  GameEvent event;
  event.key = label;
  event.physicalKey = place;
  event.pressed = pressed;
  //a key is known by its place: another label for its release (a changed layout) is the same key
  const std::string& id = place.empty() ? label : place;
  if (id.empty())
    return;
  if (pressed)
    event.echo = !mReported.emplace(id, label).second;
  else if (mReported.erase(id) == 0)
    return;
  mEvents.push_back(event);
}

void GameInput::mouseButton(const std::string& button, bool pressed, double x, double y){
  if (pressed ? !mReportedButtons.insert(button).second : mReportedButtons.erase(button) == 0)
    return;
  GameEvent event;
  event.type = GameEvent::Type::MouseButton;
  event.button = button;
  event.pressed = pressed;
  event.x = x;
  event.y = y;
  mEvents.push_back(event);
}

void GameInput::mouseWheel(bool up, double x, double y){
  mouseButton(up ? "WheelUp" : "WheelDown", true, x, y);
  mouseButton(up ? "WheelUp" : "WheelDown", false, x, y);
}

void GameInput::mouseMotion(double x, double y, double dx, double dy){
  if (dx == 0 && dy == 0)
    return;
  //several motions in a row are one
  if (!mEvents.empty() && mEvents.back().type == GameEvent::Type::MouseMotion){
    GameEvent& last = mEvents.back();
    last.x = x;
    last.y = y;
    last.dx += dx;
    last.dy += dy;
    return;
  }
  GameEvent event;
  event.type = GameEvent::Type::MouseMotion;
  event.x = x;
  event.y = y;
  event.dx = dx;
  event.dy = dy;
  mEvents.push_back(event);
}

void GameInput::releaseAll(){
  const std::map<std::string, std::string> keys = mReported;
  for (const auto& held : keys)
    key(held.second, held.first, false);
  const std::set<std::string> buttons = mReportedButtons;
  for (const std::string& button : buttons)
    mouseButton(button, false, mMouseX, mMouseY);
}

bool GameInput::nextEvent(GameEvent& event){
  if (mEvents.empty())
    return false;
  event = mEvents.front();
  mEvents.erase(mEvents.begin());
  apply(event);
  return true;
}

void GameInput::apply(const GameEvent& event){
  std::string id;
  switch (event.type){
    case GameEvent::Type::MouseMotion:
      mMouseX = event.x;
      mMouseY = event.y;
      return;
    case GameEvent::Type::MouseButton:
      mMouseX = event.x;
      mMouseY = event.y;
      id = "mouse "+event.button;
      if (event.pressed)
        mButtons.insert(event.button);
      else
        mButtons.erase(event.button);
      break;
    case GameEvent::Type::Key:{
      if (event.echo)
        return;
      const std::string& place = event.physicalKey.empty() ? event.key : event.physicalKey;
      id = "key "+place;
      if (event.pressed)
        mKeys[place] = event.key;
      else
        mKeys.erase(place);
      break;
    }
  }
  for (auto& entry : mActions){
    Action& action = entry.second;
    if (event.pressed){
      if (!matches(event, action.input))
        continue;
      //a second key of the action doesn't press it again
      if (action.held.empty())
        action.pressed[0] = action.pressed[1] = true;
      action.held.insert(id);
    }
    else if (action.held.erase(id) > 0 && action.held.empty())
      action.released[0] = action.released[1] = true;
  }
}

void GameInput::endPhysicsStep(){
  for (auto& entry : mActions)
    entry.second.pressed[1] = entry.second.released[1] = false;
}

void GameInput::endFrame(){
  for (auto& entry : mActions)
    entry.second.pressed[0] = entry.second.released[0] = false;
}

bool GameInput::isPressed(const std::string& action) const{
  auto found = mActions.find(action);
  return found != mActions.end() && !found->second.held.empty();
}

bool GameInput::isJustPressed(const std::string& action, bool physics) const{
  auto found = mActions.find(action);
  return found != mActions.end() && found->second.pressed[physics ? 1 : 0];
}

bool GameInput::isJustReleased(const std::string& action, bool physics) const{
  auto found = mActions.find(action);
  return found != mActions.end() && found->second.released[physics ? 1 : 0];
}

bool GameInput::isKeyPressed(const std::string& label) const{
  for (const auto& held : mKeys){
    if (held.second == label)
      return true;
  }
  return false;
}

bool GameInput::isPhysicalKeyPressed(const std::string& place) const{
  return mKeys.count(place) > 0;
}

bool GameInput::matches(const GameEvent& event, const std::string& action) const{
  auto found = mActions.find(action);
  return found != mActions.end() && matches(event, found->second.input);
}

bool GameInput::matches(const GameEvent& event, const InputAction& action){
  if (event.type == GameEvent::Type::MouseButton)
    return contains(action.mouse, event.button);
  if (event.type != GameEvent::Type::Key)
    return false;
  return contains(action.keys, event.key) || contains(action.physicalKeys, event.physicalKey);
}

}
