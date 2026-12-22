#ifndef CGE_UNREAL_LEVELIMPORT_H
#define CGE_UNREAL_LEVELIMPORT_H

// Internal to the importer (not installed): an Unreal level (.umap) as a CGE
// level (Level's JSON), with the models and materials from the asset import.

#include <string>
#include <vector>

#include "../../io/json.h"

namespace CGE{

struct ImportOptions;

namespace Unreal{

class Package;

//! A static mesh's model, as a level names it
struct LevelModel{
  //! the model file as the level names it (an asset path)
  std::string file;
  //! the mesh's material slots' materials (Unreal's paths, "/Game/Materials/MI_Wood"; empty for none)
  std::vector<std::string> slotMaterials;
  //! each slot's material slot in the model file (Level::getMaterialSlots); -1 for a slot without triangles
  std::vector<int> levelSlots;
};

//! What a level's import needs from the import of the project's assets
class LevelAssets{
public:
  virtual ~LevelAssets() {}
  //! the model of a static mesh ("/Game/Meshes/SM_Bed"); false if there is none (the reason in why)
  virtual bool model(const std::string& mesh, LevelModel& out, std::string& why) = 0;
  //! a material ("/Game/Materials/MI_Wood") as one of the level's materials (Level::materialToJson's form, named after the material)
  virtual JsonValue material(const std::string& material) = 0;
};

//! What a level's import did
struct LevelReport{
  //! what was approximated, one line each
  std::vector<std::string> notes;
};

//! makes a CGE level (Level's JSON) of an Unreal level package; false (with error) if it has no level
/*! The static mesh actors become copies of their models, foliage instances
    one copy each, lights lights (the sky light the level's, and a plain node with its
    values), cine cameras and cameras the level's cameras (the first the
    start camera), the outliner's folders plain nodes; markers (PlayerStart,
    TargetPoint, Note) plain nodes. What else the level has is counted in
    the report. */
bool importLevel(const Package& package, LevelAssets& assets, const ImportOptions& options, JsonValue& level, LevelReport& report, std::string& error);

}
}

#endif
