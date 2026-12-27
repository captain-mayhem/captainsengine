#ifndef CGE_EXPORTER_H
#define CGE_EXPORTER_H

#include <cge_export.h>

#include <cstdint>
#include <string>
#include <vector>

#include "../import/importer.h"

namespace CGE{

//! Where an export finds what it doesn't make itself
struct ExportOptions{
  //! the folder of the program that exports: the runners are looked for around it (findExportRunner)
  std::string programFolder;
  //! the folder of the platform's runner (with its runner.json); empty: findExportRunner's
  std::string runner;
  //! Android: the runner's Gradle project (runner/android in the engine's sources); empty: there is none, and no APK can be made
  std::string androidProject;
};

//! What an export wrote
struct ExportReport{
  //! what starts the game: the program, index.html or the APK, as a path in the file system
  std::string program;
  //! the project's files in the game's archive, and the archive's size
  size_t files = 0;
  uint64_t archiveSize = 0;
  //! what was left out, and what is to be known, one line each
  std::vector<std::string> notes;
  //! cancelled (ImportProgress::cancel): what was written until then stays
  bool cancelled = false;
};

//! the platforms a game can be exported for: "windows", "linux", "web", "android"
CGE_API const std::vector<std::string>& getExportPlatforms();

//! the folder of a platform's runner, built or installed; empty (with the reason) if there is none
/*! It is known by its runner.json, which the runner's build and
    installation write. Looked for in templates/<platform> in the program's
    folder, then where the program's own build or installation has it, then
    in the builds and installations next to that (build/<preset>/runner,
    build/install/<preset>/CGERunner), where the newest is taken. A web
    runner with threads isn't taken: its page needs special server headers. */
CGE_API std::string findExportRunner(const std::string& platform, const std::string& programFolder, std::string* error = nullptr);

//! makes a game that runs without the editor from a project's folder
/*! The project's files go into one archive, game.zip, which the runner
    opens; ProjectSettings::exports says which don't, and names the icon,
    the version and Android's application ID. Left out are always files and folders
    whose names begin with '.', imports.json, logs, a project's engine.ini
    (the game has the runner's), APKs, and folders with an exported game.
    A file that a level or a glTF model names and the game won't have, or
    names by an absolute path, is told in the notes.

    Into the folder target, made if it isn't there, come
    - windows: <name>.exe with the icon, the engine's libraries,
      engine.ini, fonts/ and game.zip;
    - linux: the same with the program <name> and the libraries in lib/;
    - web: index.html, the runner's files and game.zip, for a web server
      (a browser doesn't load them from the disk);
    - android: <name>.apk, built by Gradle from the runner's sources, which
      needs a JDK (JAVA_HOME, or Android Studio's) and the Android SDK.

    Files of the same names are written over, others stay. False (with
    error) if the game couldn't be made. */
CGE_API bool exportGame(const std::string& project, const std::string& platform, const std::string& target, const ExportOptions& options,
                        ExportReport& report, std::string& error, ImportProgress* progress = nullptr);

}

#endif
