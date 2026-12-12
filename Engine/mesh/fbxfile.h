#ifndef CGE_FBXFILE_H
#define CGE_FBXFILE_H

// The FBX reader of ModelFile (internal, not installed).

#include <string>

namespace CGE{

class ModelFile;

//! reads a binary FBX 7.x file (an asset) into an empty model file; false with the reason in error if it can't
bool readFbx(ModelFile& model, const std::string& path, std::string& error);

}

#endif
