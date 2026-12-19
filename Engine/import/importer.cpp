// The importers of other programs' projects, and the progress they report.

#include "importer.h"

#include "godot/importer.h"
#include "unreal/importer.h"

namespace CGE{

void ImportProgress::begin(const std::string& stage, size_t total){
  std::lock_guard<std::mutex> lock(mutex_);
  state_.stage = stage;
  state_.done = 0;
  state_.total = total;
}

void ImportProgress::advance(size_t n){
  std::lock_guard<std::mutex> lock(mutex_);
  state_.done += n;
}

ImportProgress::State ImportProgress::get() const{
  std::lock_guard<std::mutex> lock(mutex_);
  return state_;
}

const std::vector<Importer*>& getImporters(){
  static Unreal::ProjectImporter unreal;
  static Godot::ProjectImporter godot;
  static const std::vector<Importer*> all = {&unreal, &godot};
  return all;
}

Importer* findImporter(const std::string& source){
  for (Importer* importer : getImporters()){
    if (importer->canImport(source))
      return importer;
  }
  return nullptr;
}

}
