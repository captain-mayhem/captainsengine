#ifndef SCRIPTEDITOR_H
#define SCRIPTEDITOR_H

#include <string>

//! the game's Lua files in the editor: the inspector's Script section and the window of the open scripts
/*! A node or a level names its script by the file (an asset); what is
    typed here goes into the file, not into the level. A file once shown stays
    open, with its changes, until the editor ends. */
class ScriptEditor{
public:
  static bool isScriptFile(const std::string& file);
  //! a Script section: the file's name, and its text below
  /*! id tells the sections apart; owner is the node's or level's name, which
      a new file is named after. True if file changed. */
  static bool section(const char* id, std::string& file, const std::string& owner);
  //! shows a file in the window of the open scripts, at a line (from 1; 0: where it was)
  static void open(const std::string& file, int line = 0);
  //! the window of the open scripts
  static void window();
  //! the keyboard is a script's: the shortcuts are the text's, not the level's
  static bool isFocused();
  //! saves the changed scripts, false (with a message) if one can't be written
  static bool saveAll();
  static bool hasChanges();
  //! forgets the last run's errors
  static void clearErrors();
  //! takes an error of the game's output if it names a script's line ("scripts/hero.lua:12: ...")
  static void addError(const std::string& text);
  //! the script and line an error names; false if it names none
  static bool findLine(const std::string& text, std::string& file, int& line);
  //! closes the scripts
  static void release();
};

#endif
