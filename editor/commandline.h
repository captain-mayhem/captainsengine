#ifndef CGEDITOR_COMMANDLINE_H
#define CGEDITOR_COMMANDLINE_H

//! the editor's commands that run without a window (--dump, --scan, --import, --bake); true if argv
//! had one, with the program's exit code in exitCode
bool runCommandLine(int argc, char** argv, int& exitCode);

#endif
