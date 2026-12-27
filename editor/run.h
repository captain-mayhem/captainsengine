#ifndef RUN_H
#define RUN_H

#include <string>

//! running the game from the editor: CGERunner as a program of its own, and its output in the console window
/*! A game that crashes leaves the editor alone. */
class Run{
public:
  //! starts the level as it is now, saved or not
  static void level();
  //! starts the project's main level (project.json); as it is now, if it is the level open
  static void project();
  //! ends the game
  static void stop();
  static bool isRunning();
  //! makes the level open the one the project starts with, and a project.json if there is none
  static void makeMainLevel();
  //! the folder of the editor's program, where the runner is looked for
  static std::string programFolder();
  //! the game's folder: the assets' root
  static std::string projectFolder();
  //! takes in the game's output; every frame, whether the window is shown or not
  static void update();
  //! the console window
  static void window(const char* title, bool* show);
  //! ends the game when the editor ends
  static void release();
};

#endif
