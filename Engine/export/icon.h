#ifndef CGE_EXPORT_ICON_H
#define CGE_EXPORT_ICON_H

#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <vector>

namespace CGE{

class Image;

namespace ExportIcon{

//! an icon's image (PNG or JPEG), as a square with 4 channels, transparent where it isn't square; nullptr if it can't be read
std::unique_ptr<Image> load(const std::filesystem::path& file);
//! the square at another size
std::unique_ptr<Image> resized(const Image& icon, int size);
//! makes it the icon of a Windows program (resource 1); false if it can't, and always where Windows isn't the system
bool setProgramIcon(const std::filesystem::path& program, const Image& icon);

}

}

#endif
