#include "assets.h"

#include <cstdio>
#include <mutex>
#include <set>

#include "../io/MemReader.h"
#include "../io/ZipReader.h"
#include "../io/Tracing.h"
#include "../system/file.h"
#include "platform_internal.h"

#ifdef ANDROID
#include <android/asset_manager.h>
#endif

using namespace CGE;

TR_CHANNEL(CGE_Assets);

namespace{

std::string assetRoot;
#ifdef ANDROID
AAssetManager* assetManager = nullptr;
#endif

//! a mounted zip archive, held in memory, with the names of its files and folders
struct Archive{
  std::string name;
  std::vector<uint8> data;
  std::unique_ptr<ZipReader> zip;
  std::set<std::string> files;
  std::set<std::string> folders;
};

//! the mounted archives, in the order they are searched; the mutex also
//! guards the ZipReaders, which keep the entry they read last
std::mutex mountMutex;
std::vector<std::unique_ptr<Archive>> mounts;

//! a relative path as an archive's entry: '/' only, no "./" and no empty parts
std::string entryPath(const std::string& path){
  std::string ret;
  size_t start = 0;
  while (start <= path.size()){
    size_t end = path.find_first_of("/\\", start);
    if (end == std::string::npos)
      end = path.size();
    std::string part = path.substr(start, end-start);
    if (!part.empty() && part != "."){
      if (!ret.empty())
        ret += '/';
      ret += part;
    }
    start = end+1;
  }
  return ret;
}

//! a MemReader that owns the data it reads
class AssetReader : public MemReader{
public:
  explicit AssetReader(std::vector<uint8>&& data) : mData(std::move(data)){
    mStart = (char*)mData.data();
    mEnd = mStart + mData.size();
    mCurrent = mStart;
  }
private:
  std::vector<uint8> mData;
};

bool loadPlainFile(const std::string& filename, std::vector<uint8>& data){
  FILE* f = fopen(filename.c_str(), "rb");
  if (!f)
    return false;
  bool ok = fseek(f, 0, SEEK_END) == 0;
  long size = ok ? ftell(f) : -1;
  ok = size >= 0 && fseek(f, 0, SEEK_SET) == 0;
  if (ok){
    data.resize((size_t)size);
    ok = size == 0 || fread(data.data(), 1, (size_t)size, f) == (size_t)size;
  }
  fclose(f);
  if (!ok)
    data.clear();
  return ok;
}

#ifdef ANDROID
//! AAssetManager wants "dir/file", without "./" and with '/' only
std::string apkPath(const std::string& path){
  std::string ret = path;
  for (char& ch : ret){
    if (ch == '\\')
      ch = '/';
  }
  while (ret.compare(0, 2, "./") == 0)
    ret.erase(0, 2);
  while (!ret.empty() && ret.back() == '/')
    ret.pop_back();
  return ret;
}
#endif

//! reads an asset from the APK (Android) or the asset folder, not from the mounted archives
bool loadUnmounted(const std::string& path, std::vector<uint8>& data){
  data.clear();
#ifdef ANDROID
  if (!Assets::isAbsolute(path)){
    AAsset* asset = assetManager ? AAssetManager_open(assetManager, apkPath(path).c_str(), AASSET_MODE_BUFFER) : nullptr;
    if (!asset)
      return false;
    const void* buffer = AAsset_getBuffer(asset);
    off_t size = AAsset_getLength(asset);
    if (buffer)
      data.assign((const uint8*)buffer, (const uint8*)buffer + size);
    AAsset_close(asset);
    return buffer != nullptr;
  }
#endif
  return loadPlainFile(Assets::getFilePath(path), data);
}

//! the files in a folder of the APK (Android) or the asset folder
std::vector<std::string> listUnmounted(const std::string& dir){
#ifdef ANDROID
  if (!Assets::isAbsolute(dir)){
    std::vector<std::string> result;
    AAssetDir* adir = assetManager ? AAssetManager_openDir(assetManager, apkPath(dir).c_str()) : nullptr;
    if (!adir)
      return result;
    while (const char* name = AAssetDir_getNextFileName(adir))
      result.push_back(name);
    AAssetDir_close(adir);
    return result;
  }
#endif
  std::string path = Assets::getFilePath(dir);
  return Filesystem::getFiles(path.empty() ? "." : path);
}

}

void Assets::setRoot(const std::string& dir){
  assetRoot = dir;
  while (assetRoot.size() > 1 && (assetRoot.back() == '/' || assetRoot.back() == '\\'))
    assetRoot.pop_back();
}

const std::string& Assets::getRoot(){
  return assetRoot;
}

bool Assets::isAbsolute(const std::string& path){
  if (path.empty())
    return false;
  if (path[0] == '/' || path[0] == '\\')
    return true;
  //drive letter
  return path.size() > 1 && path[1] == ':';
}

std::string Assets::getFilePath(const std::string& path){
  if (isAbsolute(path))
    return path;
#ifdef ANDROID
  return "";
#else
  if (assetRoot.empty())
    return path;
  return assetRoot + "/" + path;
#endif
}

bool Assets::mount(const std::string& archive){
  TR_USE(CGE_Assets);
  auto mounted = std::make_unique<Archive>();
  mounted->name = archive;
  //an archive is never looked up in the other archives
  if (!loadUnmounted(archive, mounted->data)){
    TR_INFO("asset archive %s not found", archive.c_str());
    return false;
  }
  mounted->zip = std::make_unique<ZipReader>(mounted->data.data(), (uint32)mounted->data.size());
  std::vector<std::string> entries = mounted->zip->getEntries();
  if (entries.empty()){
    TR_WARN("asset archive %s can't be read", archive.c_str());
    return false;
  }
  for (const std::string& entry : entries){
    std::string name = entryPath(entry);
    if (name.empty())
      continue;
    //a folder's own entry ends with '/'; a file's path names its folders too
    if (entry.back() == '/')
      mounted->folders.insert(name);
    else
      mounted->files.insert(name);
    for (size_t slash = name.find('/'); slash != std::string::npos; slash = name.find('/', slash+1))
      mounted->folders.insert(name.substr(0, slash));
  }
  TR_INFO("asset archive %s mounted (%u files)", archive.c_str(), (unsigned)mounted->files.size());
  std::lock_guard<std::mutex> lock(mountMutex);
  mounts.push_back(std::move(mounted));
  return true;
}

bool Assets::unmount(const std::string& archive){
  std::lock_guard<std::mutex> lock(mountMutex);
  for (auto it = mounts.begin(); it != mounts.end(); ++it){
    if ((*it)->name == archive){
      mounts.erase(it);
      return true;
    }
  }
  return false;
}

std::vector<std::string> Assets::getMounts(){
  std::lock_guard<std::mutex> lock(mountMutex);
  std::vector<std::string> names;
  for (const auto& archive : mounts)
    names.push_back(archive->name);
  return names;
}

bool Assets::exists(const std::string& path){
  if (!isAbsolute(path)){
    std::string entry = entryPath(path);
    std::lock_guard<std::mutex> lock(mountMutex);
    for (const auto& archive : mounts){
      if (archive->files.count(entry) || archive->folders.count(entry))
        return true;
    }
  }
#ifdef ANDROID
  if (!isAbsolute(path)){
    if (!assetManager)
      return false;
    AAsset* asset = AAssetManager_open(assetManager, apkPath(path).c_str(), AASSET_MODE_STREAMING);
    if (!asset)
      return false;
    AAsset_close(asset);
    return true;
  }
#endif
  return Filesystem::exists(getFilePath(path));
}

bool Assets::load(const std::string& path, std::vector<uint8>& data){
  TR_USE(CGE_Assets);
  data.clear();
  if (!isAbsolute(path)){
    std::string entry = entryPath(path);
    std::lock_guard<std::mutex> lock(mountMutex);
    for (const auto& archive : mounts){
      if (!archive->files.count(entry))
        continue;
      //the reader points into the ZipReader's buffer, which the next entry
      //reuses (so it's copied under the lock); an empty file reads as empty
      //like a damaged entry, which ZipReader doesn't tell apart
      MemReader rdr = archive->zip->openEntry(entry);
      if (rdr.getSize() > 0)
        data.assign((const uint8*)rdr.getData(), (const uint8*)rdr.getData()+rdr.getSize());
      return true;
    }
  }
  if (!loadUnmounted(path, data)){
    TR_DEBUG("asset %s not found", path.c_str());
    return false;
  }
  return true;
}

bool Assets::loadText(const std::string& path, std::string& text){
  std::vector<uint8> data;
  if (!load(path, data)){
    text.clear();
    return false;
  }
  text.assign(data.begin(), data.end());
  return true;
}

std::unique_ptr<MemReader> Assets::open(const std::string& path){
  std::vector<uint8> data;
  if (!load(path, data))
    return nullptr;
  return std::make_unique<AssetReader>(std::move(data));
}

std::vector<std::string> Assets::listFiles(const std::string& dir){
  std::vector<std::string> result = listUnmounted(dir);
  if (isAbsolute(dir))
    return result;
  std::string prefix = entryPath(dir);
  if (!prefix.empty())
    prefix += '/';
  std::set<std::string> archived;
  {
    std::lock_guard<std::mutex> lock(mountMutex);
    for (const auto& archive : mounts){
      for (auto it = archive->files.lower_bound(prefix); it != archive->files.end() && it->compare(0, prefix.size(), prefix) == 0; ++it){
        if (it->find('/', prefix.size()) == std::string::npos)
          archived.insert(it->substr(prefix.size()));
      }
    }
  }
  //a file both in an archive and in the folder is listed once
  for (const std::string& file : result)
    archived.erase(file);
  result.insert(result.end(), archived.begin(), archived.end());
  return result;
}

#ifdef ANDROID
namespace CGE{
namespace PlatformInternal{
void setAssetManager(AAssetManager* mgr){
  assetManager = mgr;
}
}
}
#endif
