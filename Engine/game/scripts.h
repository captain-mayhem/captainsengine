#ifndef CGE_GAME_SCRIPTS_H
#define CGE_GAME_SCRIPTS_H

#include <cge_export.h>

#include <functional>
#include <memory>
#include <string>

namespace CGE{

class GameInput;
class GamePhysics;
class GameSounds;
class Level;
struct GameEvent;

//! The Lua scripts of a running game: a level's nodes and the level itself, each with its .lua file
/*! A script's file is run once for each node that names it (Level::NodeInfo::
    script), with globals of its own. The functions it defines are called
    with the node: ready(self), process(self, dt), physicsProcess(self, dt),
    input(self, event), unhandledInput(self, event) and
    unhandledKeyInput(self, event). scripting.md, next to this file, says
    what a script can do.

    A function that fails is reported once, with its file and line, and not
    called for that node any more; the game goes on.

    The Lua state lives from open to close, so what a module (require) keeps
    lives on from level to level; the scripts of a level end with stop. */
class CGE_API GameScripts{
public:
  enum class Message{
    //! what a script prints
    Print,
    Warning,
    Error,
  };
  typedef std::function<void(Message, const std::string&)> Output;

  GameScripts(GameInput& input, GamePhysics& physics, GameSounds& sounds);
  ~GameScripts();
  GameScripts(const GameScripts&) = delete;
  GameScripts& operator=(const GameScripts&) = delete;

  //! where the messages go; without it, they are traced
  void setOutput(const Output& output);
  //! starts Lua; the same seed (not 0) gives the same random numbers, 0 others each time
  void open(unsigned seed = 0);
  //! ends the level's scripts and Lua
  void close();

  //! starts the scripts of a level's nodes: ready, from the children up, the level's own last
  void start(Level& level, const std::string& file);
  //! ends the level's scripts; before the level goes
  void stop();
  //! an event of the player: input for all, then, unless one has handled it, the unhandled ones
  void event(const GameEvent& event);
  void physicsProcess(double dt);
  //! after the physics' step: the areas' signals bodyEntered and bodyExited
  void areaEvents();
  //! after the sounds' time went on: the signal finished of those that ended
  void soundEvents();
  //! the timers that are due, then process
  void process(double dt);

  //! the level a script asked for (Game.changeLevel); empty for none
  const std::string& getNextLevel() const;
  //! it couldn't be started
  void forgetNextLevel();
  //! a script asked for the game's end (Game.quit)
  bool isQuitting() const;

  struct Impl;
private:
  std::unique_ptr<Impl> mImpl;
};

}

#endif
