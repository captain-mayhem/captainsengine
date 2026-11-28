#ifndef CGE_ASSETS_H
#define CGE_ASSETS_H

#include <cge_export.h>

#include <system/types.h>

#include <memory>
#include <string>
#include <vector>

namespace CGE{

class MemReader;

//! Read-only access to the application's assets, the same on every platform
/*! A relative path names an asset: on desktop a file below the asset folder
    (assetDir in engine.ini, by default the working directory, or the
    executable's folder if engine.ini is only there), on Android
    an asset in the APK (AAssetManager), and on the web a file in the virtual
    file system that --preload-file fills. Absolute paths (for example below
    UserDirs::getDataDir()) are always read as plain files.
    Paths use '/' as separator.
    Zip archives can be mounted (at the start, engine.ini's assetArchives
    mounts the ones it lists, separated by ';'): a relative path is then looked up in them first, in the order
    they were mounted, and only then in the asset folder. */
class CGE_API Assets{
public:
  //! mounts a zip archive (a plain file, or an asset itself, below the asset folder or in the APK); false if it can't be read
  static bool mount(const std::string& archive);
  //! removes a mounted archive (by the name it was mounted with); false if it isn't mounted
  static bool unmount(const std::string& archive);
  //! the mounted archives, in the order they are searched
  static std::vector<std::string> getMounts();
  //! sets the folder relative asset paths are resolved against (desktop and web)
  static void setRoot(const std::string& dir);
  //! the folder relative asset paths are resolved against; empty means the working directory
  static const std::string& getRoot();
  //! the path of an asset as a plain file (desktop and web); empty on Android, where assets are in the APK. Not for assets in a mounted archive
  static std::string getFilePath(const std::string& path);
  //! does the asset exist
  static bool exists(const std::string& path);
  //! reads a whole asset into data; false if it doesn't exist or can't be read
  static bool load(const std::string& path, std::vector<uint8>& data);
  //! reads a whole asset into a string
  static bool loadText(const std::string& path, std::string& text);
  //! reads a whole asset and returns a reader over it, or null
  static std::unique_ptr<MemReader> open(const std::string& path);
  //! the files (not the folders) in an asset folder
  static std::vector<std::string> listFiles(const std::string& dir);
  //! is the path absolute (read as a plain file on every platform)
  static bool isAbsolute(const std::string& path);
};

}

#endif
