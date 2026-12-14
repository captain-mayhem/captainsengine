#ifndef CGE_FBXFILE_H
#define CGE_FBXFILE_H

// The FBX reader of ModelFile (internal, not installed).

#include <cstdint>
#include <string>
#include <vector>

namespace CGE{

class ModelFile;

//! reads a binary FBX 7.x file (an asset) into an empty model file; false with the reason in error if it can't
/*! bytes: the file's bytes if they are read already (taken over); else the file is loaded */
bool readFbx(ModelFile& model, const std::string& path, std::string& error, std::vector<uint8_t>* bytes = nullptr);

}

#endif
