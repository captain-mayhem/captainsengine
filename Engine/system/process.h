#ifndef CGE_PROCESS_H
#define CGE_PROCESS_H

#include <cge_export.h>

#include <string>
#include <vector>

#ifdef WIN32
#include <Windows.h>
#endif
#ifdef UNIX
#include <unistd.h>
#endif

namespace CGE{

//! Another program, started by this one
/*! It runs on when the Process is deleted; stop ends it. */
class CGE_API Process{
public:
  Process();
  Process(std::string const& name);
  ~Process();
  Process(const Process&) = delete;
  Process& operator=(const Process&) = delete;
  //! starts the program; false if it can't be started (on Linux without captured output, only if there can be no new process)
  /*! A program started before that still runs runs on, but this Process knows only the new one. */
  bool start();
  void setExecutable(std::string const& exe) { mName = exe; }
  //! Windows: the whole command line, the program's name included; elsewhere the program's one argument
  void setArguments(std::string const& name) { mArguments = name; mArgumentList.clear(); mHasList = false; }
  //! the program's arguments, without its name, the same on every platform
  void setArgumentList(std::vector<std::string> const& arguments) { mArgumentList = arguments; mHasList = true; }
  void setWorkingDirectory(std::string const& dir) { mWD = dir; }
  //! what the program writes (its standard output and errors) comes to readOutput instead of the console
  void setCaptureOutput(bool capture) { mCapture = capture; }
  //! appends what the program wrote since the last call; doesn't wait for more. False once all is read and the program closed its output
  bool readOutput(std::string& output);
  //! has the program been started and not ended yet?
  bool isRunning();
  //! what the program returned once it isn't running any more; -1 if it was ended or crashed (Windows: the crash's code), or never ran
  int getExitCode() const { return mExitCode; }
  //! ends the program at once and waits until it is gone
  void stop();
private:
  void closeOutput();
  std::string mName;
  std::string mArguments;
  std::string mWD;
  std::vector<std::string> mArgumentList;
  bool mHasList = false;
  bool mCapture = false;
  int mExitCode = -1;
#ifdef WIN32
  HANDLE mProcess;
  HANDLE mOutput = INVALID_HANDLE_VALUE;
#endif
#if defined(UNIX)
  pid_t mProcess = -1;
  int mOutput = -1;
#endif
};

}

#endif
