#ifndef CGE_IMPORTER_H
#define CGE_IMPORTER_H

#include <cge_export.h>

#include <atomic>
#include <cstddef>
#include <mutex>
#include <string>
#include <vector>

#include "../game/project.h"
#include "../io/json.h"

namespace CGE{

//! How a project is imported (Importer::run)
struct ImportOptions{
  //! the largest width and height of a texture: larger ones are halved until they fit (0: no limit)
  int maxTextureSize = 0;
  //! the mapping of the project's materials onto the engine's (the importer's own format); a null value for none
  JsonValue mapping;
  //! the models and levels to import, by their names in the project (ImportContents); empty: all of them
  /*! A level brings the models it places, and the models their materials
      and textures, whether they are chosen or not. */
  std::vector<std::string> selection;
  //! the threads that convert textures (0: as many as the machine has)
  int threads = 0;
  //! the target folder as the game's assets name it ("levels/house"): the levels name their models and textures by it; empty: the target as given
  std::string assetFolder;
  //! the brightness of a lux in the engine's light colours (a lit white surface): the project's light units to the engine's colours and falloff;
  //! 1 set by eye on the hospital's Showcase (2026-12-22)
  double lightScale = 1.0;
  //! Unreal: every mesh from its package's source geometry, also where an FBX file of it is there (to compare the two)
  bool meshDescriptionsOnly = false;
};

//! What an import did
struct ImportReport{
  //! the files written
  int models = 0;
  int materials = 0;
  int textures = 0;
  int levels = 0;
  //! the files written, relative to the target, with '/', sorted
  std::vector<std::string> files;
  //! what was approximated or left out, one line each ("asset: what"), sorted by asset
  std::vector<std::string> notes;
  //! what couldn't be imported, one line each, sorted by asset
  std::vector<std::string> errors;
  //! importInto: the files of the import before that this one no longer writes, removed; relative to the target
  std::vector<std::string> removed;
  //! importInto: the project file written, as a path in the file system; empty for none
  std::string projectFile;
  //! the import was cancelled (ImportProgress::cancel): the files written until then stay
  bool cancelled = false;
};

//! What a project holds, as an importer found it (Importer::scan)
/*! The names are the project's own ("/Game/Meshes/SM_Bed"), sorted; models
    and levels are what ImportOptions::selection chooses from. */
struct ImportContents{
  //! the kind of project ("Unreal Engine 4 project")
  std::string kind;
  std::vector<std::string> models;
  std::vector<std::string> materials;
  std::vector<std::string> textures;
  std::vector<std::string> levels;
  //! the project's files that couldn't be read, one line each
  std::vector<std::string> notes;
};

//! How far an import or scan is, and the user's cancel; shared between the importing thread and the one showing it
class CGE_API ImportProgress{
public:
  //! what is shown
  struct State{
    std::string stage;
    size_t done = 0;
    size_t total = 0;
  };

  //! a new stage ("Textures") of total steps (0: not known before)
  void begin(const std::string& stage, size_t total);
  //! n steps of the stage are done (from any thread)
  void advance(size_t n = 1);
  State get() const;
  //! asks the import to stop: it stops after the step it is on
  void cancel() {cancelled_ = true;}
  bool cancelled() const {return cancelled_;}

private:
  mutable std::mutex mutex_;
  State state_;
  std::atomic<bool> cancelled_{false};
};

//! An importer of another program's projects
/*! The editor's import finds the importer by the source (findImporter),
    shows what scan found, and runs it with the options chosen. The written
    files are what the engine reads (glTF models, PNG textures, CGE levels);
    the same project and options give the same files. */
class CGE_API Importer{
public:
  virtual ~Importer() {}
  //! the kind of project it reads ("Unreal Engine 4")
  virtual std::string getName() const = 0;
  //! the files or folders it takes, for a file dialog ("a project folder, its .uproject or a zip of it")
  virtual std::string getSourceDescription() const = 0;
  //! source looks like a project of its kind (quick: the files aren't read)
  virtual bool canImport(const std::string& source) const = 0;
  //! it reads ImportOptions::mapping (the editor offers a mapping file only then)
  virtual bool takesMapping() const {return false;}
  //! what the project holds; false (with error) if it can't be read
  virtual bool scan(const std::string& source, ImportContents& contents, std::string& error, ImportProgress* progress = nullptr) = 0;
  //! imports the project into the folder target
  /*! false (with error) only if nothing could be imported (the source
      can't be read, the target can't be written); what couldn't be imported
      is in the report. Cancelled (progress), it returns true with
      report.cancelled. */
  virtual bool run(const std::string& source, const std::string& target, const ImportOptions& options, ImportReport& report,
                   std::string& error, ImportProgress* progress = nullptr) = 0;
  //! the project's own settings, for the project file: its name, window, physics rate and input actions, and its main level
  /*! The main level as the file run writes for it, relative to the target
      ("levels/main.json"). What can't be taken over is told in notes. False
      if the project has none (or its kind of project isn't read for them). */
  virtual bool readSettings(const std::string& source, ProjectSettings& settings, std::vector<std::string>& notes) {return false;}
};

//! the engine's importers
CGE_API const std::vector<Importer*>& getImporters();
//! the importer that takes source; nullptr if none does
CGE_API Importer* findImporter(const std::string& source);

//! the file in a game's folder that keeps what each import into it wrote (importInto)
extern CGE_API const char* const IMPORTS_FILE_NAME;

//! imports a project into a game's folder that may hold more: other imports, and files of the game's own
/*! Runs the importer, then keeps a record of the import (its source, its
    options, the files it wrote) in imports.json in the game's folder. The
    game's folder is target without options.assetFolder at its end; without
    an asset folder it is the working directory for a relative target, and
    the target itself for an absolute one.

    The next import of the same source into the same target writes its files
    again, also where they were changed since, and removes those it no
    longer writes, unless another import wrote them too. If it was cancelled
    or something couldn't be imported, nothing is removed. Files that no
    record names are never removed.

    The project file (ProjectSettings) gets the settings of the project
    (Importer::readSettings) that it doesn't have yet, and those that are
    still as the last import of this source set them. What was changed by
    hand, or came from another import, stays; the main level is set only if
    there is none.

    False (with error) if nothing could be imported, or if imports.json
    can't be read or written. */
CGE_API bool importInto(Importer& importer, const std::string& source, const std::string& target, const ImportOptions& options,
                        ImportReport& report, std::string& error, ImportProgress* progress = nullptr);

}

#endif
