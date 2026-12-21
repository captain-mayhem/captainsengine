// Importing an Unreal Engine 4 project's static meshes, with their materials
// and textures, as glTF models and PNG textures (importer.h says what is
// done how). Written from the project's files and public descriptions of
// the formats, without Unreal's code.
//
// The order: every package of the content is read once to find the static
// meshes; each mesh's material slots name its materials, which are resolved
// along their parents to the master material (parameters and properties);
// the materials name the textures they use, each in a variant (as it is,
// as a normal map, converted to sRGB, or with another texture's alpha);
// the textures are converted in threads; then each model is written. The
// levels come after the meshes: their copies name the meshes' models, and
// the materials they put in place of a mesh's are made as the meshes' are.

#include "importer.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <thread>

#include "levelimport.h"
#include "meshdescription.h"
#include "package.h"
#include "../../image/image.h"
#include "../../image/loader.h"
#include "../../math/matrix.h"
#include "../../mesh/mesh.h"
#include "../../mesh/model.h"
#include "../../mesh/modelfile.h"
#include "../../renderer/material.h"
#include "../../renderer/scenenode.h"

namespace CGE{
namespace Unreal{

namespace{

namespace fs = std::filesystem;

fs::path utf8Path(const std::string& s){
  return fs::path((const char8_t*)s.c_str());
}

std::string utf8String(const fs::path& p){
  std::u8string s = p.generic_u8string();
  return std::string(s.begin(), s.end());
}

std::string lower(std::string s){
  for (char& c : s)
    c = (char)tolower((unsigned char)c);
  return s;
}

//! a name for matching: lower case letters and digits only ("Base Color" and "BaseColor" are "basecolor")
std::string simplified(const std::string& s){
  std::string out;
  for (char c : s){
    if (isalnum((unsigned char)c))
      out += (char)tolower((unsigned char)c);
  }
  return out;
}

bool contains(const std::string& s, const char* part){
  return s.find(part) != std::string::npos;
}

//! an enum value without its enum ("EBlendMode::BLEND_Masked" is "BLEND_Masked", as a ByteProperty stores it)
std::string enumValue(const Value& v){
  const std::string& s = v.getString();
  size_t colons = s.rfind("::");
  return colons == std::string::npos ? s : s.substr(colons + 2);
}

// ---------------------------------------------------------------------------
// MD5 (RFC 1321), to tell whether an FBX file is the one a mesh was imported from

std::string md5Hex(const std::vector<uint8_t>& data){
  static const uint32_t k[64] = {
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501,
    0x698098d8, 0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821,
    0xf61e2562, 0xc040b340, 0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8,
    0x21e1cde6, 0xc33707d6, 0xf4d50d87, 0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a,
    0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c, 0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70,
    0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039, 0xe6db99e5, 0x1fa27cf8, 0xc4ac5665,
    0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92, 0xffeff47d, 0x85845dd1,
    0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb, 0xeb86d391};
  static const int shift[16] = {7, 12, 17, 22, 5, 9, 14, 20, 4, 11, 16, 23, 6, 10, 15, 21};
  uint32_t h[4] = {0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476};
  // the message, a 1 bit, zeros to 56 bytes of a block, its length in bits
  std::vector<uint8_t> tail(data.end() - (std::ptrdiff_t)(data.size() % 64), data.end());
  tail.push_back(0x80);
  while (tail.size() % 64 != 56)
    tail.push_back(0);
  uint64_t bits = (uint64_t)data.size() * 8;
  for (int i = 0; i < 8; ++i)
    tail.push_back((uint8_t)(bits >> (8 * i)));
  size_t whole = data.size() - data.size() % 64;
  auto block = [&](const uint8_t* p){
    uint32_t m[16];
    for (int i = 0; i < 16; ++i)
      m[i] = p[4*i] | (p[4*i+1] << 8) | (p[4*i+2] << 16) | ((uint32_t)p[4*i+3] << 24);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3];
    for (int i = 0; i < 64; ++i){
      uint32_t f;
      int g;
      if (i < 16){
        f = (b & c) | (~b & d);
        g = i;
      }
      else if (i < 32){
        f = (d & b) | (~d & c);
        g = (5 * i + 1) % 16;
      }
      else if (i < 48){
        f = b ^ c ^ d;
        g = (3 * i + 5) % 16;
      }
      else{
        f = c ^ (b | ~d);
        g = (7 * i) % 16;
      }
      f += a + k[i] + m[g];
      a = d;
      d = c;
      c = b;
      int s = shift[(i / 16) * 4 + i % 4];
      b += (f << s) | (f >> (32 - s));
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
  };
  for (size_t i = 0; i < whole; i += 64)
    block(data.data() + i);
  for (size_t i = 0; i < tail.size(); i += 64)
    block(tail.data() + i);
  static const char* hex = "0123456789abcdef";
  std::string out;
  for (uint32_t v : h){
    for (int i = 0; i < 4; ++i){
      uint8_t byte = (uint8_t)(v >> (8 * i));
      out += hex[byte >> 4];
      out += hex[byte & 15];
    }
  }
  return out;
}

// ---------------------------------------------------------------------------
// colours

float linearToSrgb(float c){
  if (c <= 0)
    return 0;
  if (c >= 1)
    return 1;
  return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1 / 2.4f) - 0.055f;
}

using Color4 = std::array<float, 4>;

// ---------------------------------------------------------------------------
// the project's content

//! "/Game/Folder/Asset" of an object path ("/Game/Folder/Asset.Asset", "...:Sub")
std::string assetOf(const std::string& objectPath){
  size_t slash = objectPath.rfind('/');
  size_t dot = objectPath.find_first_of(".:", slash == std::string::npos ? 0 : slash);
  return dot == std::string::npos ? objectPath : objectPath.substr(0, dot);
}

//! the asset's name: the last part of its path
std::string nameOf(const std::string& asset){
  size_t slash = asset.rfind('/');
  return slash == std::string::npos ? asset : asset.substr(slash + 1);
}

//! the project of a source: a .uproject file's folder, else the source
std::string projectFolder(const std::string& source){
  if (lower(utf8String(utf8Path(source).extension())) != ".uproject")
    return source;
  fs::path folder = utf8Path(source).parent_path();
  return folder.empty() ? std::string(".") : utf8String(folder);
}

//! A package read from the project, with its main object
struct LoadedPackage{
  Package package;
  //! the export that is the asset (its index in the exports); -1 if there is none
  int asset = -1;
  std::string className;
  Object object;
};

class Project{
public:
  bool open(const std::string& path, std::string& error){
    std::string source = projectFolder(path);
    if (!files_.open(source)){
      error = source + " is neither a folder nor a zip archive";
      return false;
    }
    // the project's folder: where its .uproject is (the shortest path), else where a Content folder is
    std::string best;
    bool found = false;
    for (const std::string& f : files_.getFiles({".uproject"})){
      std::string dir = f.substr(0, f.rfind('/') + 1);
      if (!found || dir.size() < best.size()){
        best = dir;
        found = true;
      }
    }
    if (!found){
      for (const std::string& f : files_.getFiles()){
        size_t at = f == "Content" || f.compare(0, 8, "Content/") == 0 ? 0 : f.find("/Content/");
        if (at != std::string::npos){
          std::string dir = at == 0 ? std::string() : f.substr(0, at + 1);
          if (!found || dir.size() < best.size()){
            best = dir;
            found = true;
          }
        }
      }
    }
    if (!found){
      error = source + " has no Unreal project (no .uproject and no Content folder)";
      return false;
    }
    content_ = best + "Content/";
    return true;
  }

  //! the content's packages (.uasset, not levels), sorted
  std::vector<std::string> packages() const{
    std::vector<std::string> out;
    for (const std::string& f : files_.getFiles({".uasset"})){
      if (f.compare(0, content_.size(), content_) == 0)
        out.push_back(f);
    }
    return out;
  }

  //! the content's levels (.umap), sorted
  std::vector<std::string> levels() const{
    std::vector<std::string> out;
    for (const std::string& f : files_.getFiles({".umap"})){
      if (f.compare(0, content_.size(), content_) == 0)
        out.push_back(f);
    }
    return out;
  }

  //! the asset's path of a content file ("/Game/Folder/Asset")
  std::string assetOfFile(const std::string& file) const{
    std::string rel = file.substr(content_.size());
    size_t dot = rel.rfind('.');
    return "/Game/" + (dot == std::string::npos ? rel : rel.substr(0, dot));
  }

  //! the content file of an asset path with an extension; empty for assets outside the project's content (the engine's, plugins')
  std::string fileOf(const std::string& asset, const char* ext) const{
    if (asset.compare(0, 6, "/Game/") != 0)
      return std::string();
    return content_ + asset.substr(6) + ext;
  }

  //! the folder of a content file, with '/' at the end
  static std::string folderOf(const std::string& file){
    return file.substr(0, file.rfind('/') + 1);
  }

  //! a file of the project, case-insensitively; empty if it isn't there
  std::string find(const std::string& file) const{
    const std::vector<std::string>& all = files_.getFiles();
    if (std::binary_search(all.begin(), all.end(), file))
      return file;
    std::string wanted = lower(file);
    for (const std::string& f : all){
      if (lower(f) == wanted)
        return f;
    }
    return std::string();
  }

  bool read(const std::string& file, std::vector<uint8_t>& data){
    std::lock_guard<std::mutex> lock(mutex_);
    return files_.read(file, data);
  }

  //! reads a package and its asset's object (or only the asset's class); false with the reason in error
  bool load(const std::string& file, LoadedPackage& out, std::string& error, bool withObject = true){
    std::vector<uint8_t> data;
    if (!read(file, data)){
      error = "can't be read";
      return false;
    }
    if (!out.package.load(std::move(data), file)){
      error = out.package.getError();
      return false;
    }
    std::string name = nameOf(assetOfFile(file));
    const std::vector<Export>& exports = out.package.getExports();
    for (size_t i = 0; i < exports.size(); ++i){
      if (exports[i].outer == 0 && (exports[i].isAsset || exports[i].name == name)){
        out.asset = (int)i;
        if (exports[i].name == name)
          break;
      }
    }
    if (out.asset < 0){
      error = "has no asset";
      return false;
    }
    out.className = out.package.getClassName(exports[(size_t)out.asset]);
    if (withObject)
      out.package.readObject((size_t)out.asset, out.object);
    return true;
  }

private:
  ProjectFiles files_;
  std::string content_;
  std::mutex mutex_;
};

// ---------------------------------------------------------------------------
// textures

//! a texture's settings (its package's properties)
struct TextureInfo{
  bool ok = false;
  std::string error;
  std::string format;
  std::string compression = "TC_Default";
  bool srgb = true;
  bool noAlpha = false;
  bool flipGreen = false;
  //! its source's pixels have been looked at (alpha, blackRed)
  bool inspected = false;
  //! the alpha of its source: 0 opaque throughout (or none), 1 used
  int alpha = 0;
  //! its red channel is 0 throughout (an occlusion channel left empty)
  bool blackRed = false;
};

//! how a texture is written
struct TextureVariant{
  std::string texture;
  enum Kind{
    Plain,
    //! green turned over (DirectX to OpenGL)
    Normal,
    //! the alpha from another texture's channel
    WithAlpha,
    //! white with the texture's channel as the alpha
    AlphaOnly,
  };
  Kind kind = Plain;
  std::string alphaTexture;
  int alphaChannel = 3;
  //! the colours (not the alpha) converted from linear values to sRGB
  bool srgb = false;
  bool operator<(const TextureVariant& o) const{
    if (texture != o.texture)
      return texture < o.texture;
    if (kind != o.kind)
      return kind < o.kind;
    if (srgb != o.srgb)
      return srgb < o.srgb;
    if (alphaTexture != o.alphaTexture)
      return alphaTexture < o.alphaTexture;
    return alphaChannel < o.alphaChannel;
  }
};

const char* kChannelNames = "rgba";

//! reads a texture's source image as 8-bit grey, RGB or RGBA (red first); nullptr with the reason in error
std::unique_ptr<Image> readTextureImage(LoadedPackage& pkg, std::string& error){
  const Value& source = pkg.object["Source"];
  if (source.isNull()){
    error = "has no source image";
    return nullptr;
  }
  int width = (int)source["SizeX"].getInt();
  int height = (int)source["SizeY"].getInt();
  int slices = (int)source["NumSlices"].getInt(1);
  bool png = source["bPNGCompressed"].getBool();
  std::string format = enumValue(source["Format"]);
  if (slices > 1){
    error = "has " + std::to_string(slices) + " slices (a cube or array texture), which aren't read";
    return nullptr;
  }
  if (pkg.object.bulkData.empty()){
    error = "has no source data";
    return nullptr;
  }
  std::vector<uint8_t> data;
  std::string bulkError;
  if (!pkg.package.readBulkData(pkg.object.bulkData[0], data, &bulkError)){
    error = "source data: " + bulkError;
    return nullptr;
  }
  std::unique_ptr<Image> image;
  if (png){
    image.reset(ImageLoader::load(data.data(), (unsigned)data.size(), ImageLoader::PNG));
    if (!image || image->getWidth() == 0){
      error = "its source PNG can't be decoded";
      return nullptr;
    }
    // 8-bit colour sources are stored blue first, also as PNG (their thumbnails too)
    if (format == "TSF_BGRA8" && image->getNumChannels() >= 3){
      unsigned char* p = image->getData();
      size_t n = (size_t)image->getWidth() * image->getHeight();
      int c = (int)image->getNumChannels();
      for (size_t i = 0; i < n; ++i)
        std::swap(p[i * c], p[i * c + 2]);
    }
    return image;
  }
  // raw pixels, the first mip
  int bytesPerPixel = format == "TSF_G8" ? 1 : format == "TSF_G16" ? 2 : format == "TSF_BGRA8" ? 4 : format == "TSF_RGBA16" ? 8 : 0;
  if (bytesPerPixel == 0){
    error = "its source format " + format + " isn't read (G8, G16, BGRA8 and RGBA16 are)";
    return nullptr;
  }
  size_t pixels = (size_t)width * (size_t)height;
  if (width <= 0 || height <= 0 || data.size() < pixels * bytesPerPixel){
    error = "its source data is smaller than its size";
    return nullptr;
  }
  int channels = bytesPerPixel <= 2 ? 1 : 4;
  image.reset(new Image(channels, width, height));
  image->allocateData();
  unsigned char* out = image->getData();
  const uint8_t* in = data.data();
  for (size_t i = 0; i < pixels; ++i){
    switch (bytesPerPixel){
      case 1: out[i] = in[i]; break;
      case 2: out[i] = in[2*i+1]; break;
      case 4:
        out[4*i] = in[4*i+2];
        out[4*i+1] = in[4*i+1];
        out[4*i+2] = in[4*i];
        out[4*i+3] = in[4*i+3];
        break;
      case 8:
        for (int c = 0; c < 4; ++c)
          out[4*i+c] = in[8*i+2*c+1];
        break;
    }
  }
  return image;
}

//! a channel of a pixel (grey images give their grey for r, g and b, 255 for a missing alpha)
unsigned char channelAt(const Image& image, size_t pixel, int channel){
  int c = (int)image.getNumChannels();
  const unsigned char* p = image.getData() + pixel * c;
  if (c == 1)
    return channel == 3 ? 255 : p[0];
  if (c == 2)
    return channel == 3 ? p[1] : p[0];
  if (channel == 3)
    return c == 4 ? p[3] : 255;
  return p[channel];
}

//! whether an image's alpha has other values than 255
bool usesAlpha(const Image& image){
  if (image.getNumChannels() != 2 && image.getNumChannels() != 4)
    return false;
  size_t n = (size_t)image.getWidth() * image.getHeight();
  for (size_t i = 0; i < n; ++i){
    if (channelAt(image, i, 3) != 255)
      return true;
  }
  return false;
}

//! the image with channels channels (1 grey, 3 RGB, 4 RGBA)
std::unique_ptr<Image> withChannels(const Image& image, int channels){
  std::unique_ptr<Image> out(new Image(channels, (int)image.getWidth(), (int)image.getHeight()));
  out->allocateData();
  size_t n = (size_t)image.getWidth() * image.getHeight();
  unsigned char* o = out->getData();
  for (size_t i = 0; i < n; ++i){
    if (channels == 1)
      o[i] = channelAt(image, i, 0);
    else{
      for (int k = 0; k < channels; ++k)
        o[i * channels + k] = channelAt(image, i, k);
    }
  }
  return out;
}

// ---------------------------------------------------------------------------
// materials

//! A material's parameters and properties, collected from it, its parents and the master material
struct MaterialParams{
  bool ok = false;
  std::string error;
  //! the material or a parent is outside the project's content: expected, so a note
  bool outside = false;
  //! the master material's path
  std::string master;
  std::vector<std::string> chain;
  std::map<std::string, std::string> textures;
  std::map<std::string, double> scalars;
  std::map<std::string, Color4> vectors;
  std::map<std::string, bool> switches;
  //! the parameters an instance sets (not the master's defaults)
  std::set<std::string> setByInstance;
  //! the master's parameters (an instance's others do nothing)
  std::set<std::string> masterHas;
  std::string blendMode = "BLEND_Opaque";
  std::string shadingModel = "MSM_DefaultLit";
  std::string domain = "MD_Surface";
  bool twoSided = false;
  double cutoff = 0.3333;
  bool hasBlendMode = false, hasShadingModel = false, hasTwoSided = false, hasCutoff = false;
};

//! What a material becomes: a glTF metallic-roughness material
struct MaterialDesc{
  std::string baseColor;
  Color4 baseColorFactor = {1, 1, 1, 1};
  std::string normal;
  float normalScale = 1;
  std::string occlusion;
  float occlusionStrength = 1;
  std::string metallicRoughness;
  float metallic = 0;
  float roughness = 0.5f;
  std::string emissive;
  Color4 emissiveFactor = {0, 0, 0, 1};
  float emissiveStrength = 1;
  std::string opacity;
  int opacityChannel = 3;
  Material::AlphaMode alphaMode = Material::AlphaMode::Opaque;
  float cutoff = 0.3333f;
  bool doubleSided = false;
  //! the parameters used, for the notes on the ones that aren't
  std::set<std::string> used;
  std::vector<std::string> notes;
};

//! a parameter's value from a struct of the instance's parameter arrays (ParameterInfo.Name, or ParameterName in old packages)
std::string parameterName(const Value& element){
  const Value& info = element["ParameterInfo"];
  if (!info.isNull() && !info["Name"].getString().empty())
    return info["Name"].getString();
  return element["ParameterName"].getString();
}

Color4 colorOf(const Value& v, const Color4& def = {0, 0, 0, 0}){
  if (v.isNull())
    return def;
  return Color4{(float)v["R"].getFloat(), (float)v["G"].getFloat(), (float)v["B"].getFloat(), (float)v["A"].getFloat(1)};
}

//! The import: the project, the caches and the report
class Importer : public LevelAssets{
public:
  Importer(const ImportOptions& options, ImportReport& report, ImportProgress* progress)
      : options_(options), report_(report), progress_(progress) {}

  bool run(const std::string& source, const std::string& target, std::string& error);

  // what the levels need (LevelAssets)
  bool model(const std::string& mesh, LevelModel& out, std::string& why) override;
  JsonValue material(const std::string& material) override;

private:
  void note(const std::string& asset, const std::string& text){
    notes_[asset].insert(text);
  }
  void fail(const std::string& asset, const std::string& text){
    errors_[asset].insert(text);
  }

  // materials
  const MaterialParams& params(const std::string& material);
  void collect(const std::string& material, MaterialParams& params, std::set<std::string>& visited);
  const MaterialDesc& desc(const std::string& material);
  void guess(const MaterialParams& p, MaterialDesc& d);
  void applyRules(const JsonValue& rules, const MaterialParams& p, MaterialDesc& d, const std::string& material);
  const JsonValue* mappingFor(const char* section, const std::string& asset) const;
  int alphaOf(const std::string& texture);
  const TextureInfo& textureInfo(const std::string& texture);
  //! the texture's info with what its pixels say (decodes it once)
  const TextureInfo& inspected(const std::string& texture);
  std::unique_ptr<Material> makeMaterial(const std::string& material);
  std::shared_ptr<MaterialTexture> use(const TextureVariant& variant);
  std::string variantFile(const TextureVariant& variant) const;

  // textures
  bool writeTexture(const TextureVariant& variant, std::string& error);

  // meshes
  struct Slot{
    std::string name;
    std::string importedName;
    std::string material;
  };
  //! imports a static mesh's package (loaded with its object), once
  void importMesh(const std::string& file, const LoadedPackage& pkg);
  //! imports a static mesh a level places that wasn't chosen; false if it isn't one
  bool importMeshOfLevel(const std::string& asset);
  void begin(const char* stage, size_t total){
    if (progress_)
      progress_->begin(stage, total);
  }
  void advance(size_t n = 1){
    if (progress_)
      progress_->advance(n);
  }
  bool cancelled() const{
    return progress_ && progress_->cancelled();
  }
  //! the written file below the target, for the report
  void written(const fs::path& file);
  //! Unreal's basic shape (/Engine/BasicShapes/Cube) as a model; false if it isn't one
  bool basicShape(const std::string& asset);
  //! a model to be written: its file below the target, its slots for the levels
  void addPending(const std::string& asset, std::unique_ptr<ModelFile> model, const std::string& file,
                  const std::vector<std::string>& slotMaterials, const std::vector<int>& levelSlots);
  void importLevel(const std::string& file);

  const ImportOptions& options_;
  ImportReport& report_;
  ImportProgress* progress_;
  Project project_;
  fs::path target_;
  //! the meshes imported (or tried), by asset
  std::set<std::string> meshesDone_;
  std::mutex writtenMutex_;
  std::map<std::string, MaterialParams> params_;
  std::map<std::string, MaterialDesc> descs_;
  std::map<std::string, TextureInfo> textures_;
  //! the texture files to write, and the texture objects naming them
  std::map<TextureVariant, std::shared_ptr<MaterialTexture>> variants_;
  std::vector<std::string> meshes_;
  std::map<std::string, std::set<std::string>> notes_;
  std::map<std::string, std::set<std::string>> errors_;
  std::set<std::string> materialsWritten_;
  //! the models, written after the textures they name
  struct Pending{
    std::string asset;
    std::unique_ptr<ModelFile> model;
    fs::path path;
  };
  std::vector<Pending> pending_;
  //! the meshes' models as the levels name them
  std::map<std::string, LevelModel> levelModels_;
  //! the folder of the target as the levels name it, with '/' at the end (or empty)
  std::string assetFolder_;
  //! the levels, written last
  std::vector<std::pair<fs::path, JsonValue>> levels_;
};

}

// --- materials ---

void Importer::collect(const std::string& material, MaterialParams& p, std::set<std::string>& visited){
  if (visited.count(material) || visited.size() > 32){
    p.error = "its parents form a loop";
    return;
  }
  visited.insert(material);
  p.chain.push_back(material);
  std::string file = project_.fileOf(material, ".uasset");
  if (file.empty()){
    p.outside = true;
    p.error = p.chain.size() == 1 ? std::string("is outside the project's content (Unreal's own or a plugin's): grey")
                                  : "its parent " + material + " is outside the project's content";
    return;
  }
  std::string found = project_.find(file);
  LoadedPackage pkg;
  std::string error;
  if (found.empty()){
    p.error = (p.chain.size() == 1 ? std::string("it") : material) + " isn't in the project";
    return;
  }
  if (!project_.load(found, pkg, error)){
    p.error = material + " " + error;
    return;
  }
  const Object& o = pkg.object;
  bool instance = pkg.className.find("MaterialInstance") != std::string::npos;
  if (instance){
    for (const Value& e : o["TextureParameterValues"].elements()){
      std::string name = parameterName(e);
      if (!p.textures.count(name)){
        int32_t ref = e["ParameterValue"].object();
        p.textures[name] = ref == 0 ? std::string() : assetOf(pkg.package.getObjectPath(ref));
        p.setByInstance.insert(name);
      }
    }
    for (const Value& e : o["ScalarParameterValues"].elements()){
      std::string name = parameterName(e);
      if (!p.scalars.count(name)){
        p.scalars[name] = e["ParameterValue"].getFloat();
        p.setByInstance.insert(name);
      }
    }
    for (const Value& e : o["VectorParameterValues"].elements()){
      std::string name = parameterName(e);
      if (!p.vectors.count(name)){
        p.vectors[name] = colorOf(e["ParameterValue"]);
        p.setByInstance.insert(name);
      }
    }
    for (const Value& e : o["StaticParameters"]["StaticSwitchParameters"].elements()){
      std::string name = parameterName(e);
      if (e["bOverride"].getBool() && !p.switches.count(name)){
        p.switches[name] = e["Value"].getBool();
        p.setByInstance.insert(name);
      }
    }
    // the base property overrides count where their flags say so
    const Value& overrides = o["BasePropertyOverrides"];
    if (overrides["bOverride_BlendMode"].getBool() && !p.hasBlendMode){
      p.blendMode = enumValue(overrides["BlendMode"]);
      p.hasBlendMode = true;
    }
    if (overrides["bOverride_ShadingModel"].getBool() && !p.hasShadingModel){
      p.shadingModel = enumValue(overrides["ShadingModel"]);
      p.hasShadingModel = true;
    }
    if (overrides["bOverride_TwoSided"].getBool() && !p.hasTwoSided){
      p.twoSided = overrides["TwoSided"].getBool();
      p.hasTwoSided = true;
    }
    if (overrides["bOverride_OpacityMaskClipValue"].getBool() && !p.hasCutoff){
      p.cutoff = overrides["OpacityMaskClipValue"].getFloat(0.3333);
      p.hasCutoff = true;
    }
    int32_t parent = o["Parent"].object();
    if (parent == 0){
      p.error = "has no parent material";
      return;
    }
    collect(assetOf(pkg.package.getObjectPath(parent)), p, visited);
    return;
  }
  if (pkg.className != "Material"){
    p.error = material + " is a " + pkg.className + ", not a material";
    return;
  }
  // the master: its properties and its parameter expressions' defaults
  p.master = material;
  if (!p.hasBlendMode && !o["BlendMode"].isNull())
    p.blendMode = enumValue(o["BlendMode"]);
  if (!p.hasShadingModel && !o["ShadingModel"].isNull())
    p.shadingModel = enumValue(o["ShadingModel"]);
  if (!p.hasTwoSided)
    p.twoSided = o["TwoSided"].getBool();
  if (!p.hasCutoff && !o["OpacityMaskClipValue"].isNull())
    p.cutoff = o["OpacityMaskClipValue"].getFloat(0.3333);
  if (!o["MaterialDomain"].isNull())
    p.domain = enumValue(o["MaterialDomain"]);
  const std::vector<Export>& exports = pkg.package.getExports();
  for (size_t i = 0; i < exports.size(); ++i){
    std::string cls = pkg.package.getClassName(exports[i]);
    if (cls.compare(0, 18, "MaterialExpression") != 0 || cls.find("Parameter") == std::string::npos)
      continue;
    Object expr;
    pkg.package.readObject(i, expr);
    std::string name = expr["ParameterName"].getString();
    if (name.empty())
      continue;
    p.masterHas.insert(name);
    if (cls.find("Texture") != std::string::npos){
      if (!p.textures.count(name)){
        int32_t ref = expr["Texture"].object();
        p.textures[name] = ref == 0 ? std::string() : assetOf(pkg.package.getObjectPath(ref));
      }
    }
    else if (cls == "MaterialExpressionScalarParameter"){
      if (!p.scalars.count(name))
        p.scalars[name] = expr["DefaultValue"].getFloat(0);
    }
    else if (cls == "MaterialExpressionVectorParameter"){
      if (!p.vectors.count(name))
        p.vectors[name] = colorOf(expr["DefaultValue"]);
    }
    else if (cls == "MaterialExpressionStaticSwitchParameter" || cls == "MaterialExpressionStaticBoolParameter"){
      if (!p.switches.count(name))
        p.switches[name] = expr["DefaultValue"].getBool();
    }
  }
  p.ok = true;
}

const MaterialParams& Importer::params(const std::string& material){
  auto found = params_.find(material);
  if (found != params_.end())
    return found->second;
  MaterialParams p;
  std::set<std::string> visited;
  collect(material, p, visited);
  return params_[material] = std::move(p);
}

const TextureInfo& Importer::textureInfo(const std::string& texture){
  auto found = textures_.find(texture);
  if (found != textures_.end())
    return found->second;
  TextureInfo info;
  std::string file = project_.fileOf(texture, ".uasset");
  std::string present = file.empty() ? std::string() : project_.find(file);
  LoadedPackage pkg;
  std::string error;
  if (present.empty())
    info.error = file.empty() ? "is outside the project's content" : "isn't in the project";
  else if (!project_.load(present, pkg, error))
    info.error = error;
  else if (pkg.className != "Texture2D")
    info.error = "is a " + pkg.className + ", not a 2D texture";
  else{
    const Object& o = pkg.object;
    info.ok = true;
    info.format = enumValue(o["Source"]["Format"]);
    if (!o["CompressionSettings"].isNull())
      info.compression = enumValue(o["CompressionSettings"]);
    info.srgb = o["SRGB"].isNull() ? true : o["SRGB"].getBool();
    info.noAlpha = o["CompressionNoAlpha"].getBool();
    info.flipGreen = o["bFlipGreenChannel"].getBool();
  }
  return textures_[texture] = info;
}

const TextureInfo& Importer::inspected(const std::string& texture){
  const TextureInfo& known = textureInfo(texture);
  if (!known.ok || known.inspected)
    return known;
  TextureInfo& info = textures_[texture];
  info.inspected = true;
  LoadedPackage pkg;
  std::string error;
  std::string file = project_.find(project_.fileOf(texture, ".uasset"));
  if (!project_.load(file, pkg, error))
    return info;
  std::unique_ptr<Image> image = readTextureImage(pkg, error);
  if (!image)
    return info;
  info.alpha = !info.noAlpha && usesAlpha(*image) ? 1 : 0;
  size_t n = (size_t)image->getWidth() * image->getHeight();
  info.blackRed = n > 0;
  for (size_t i = 0; i < n && info.blackRed; ++i)
    info.blackRed = channelAt(*image, i, 0) == 0;
  return info;
}

int Importer::alphaOf(const std::string& texture){
  const TextureInfo& info = textureInfo(texture);
  if (!info.ok || info.noAlpha)
    return 0;
  return inspected(texture).alpha;
}

const JsonValue* Importer::mappingFor(const char* section, const std::string& asset) const{
  const JsonValue& entries = options_.mapping[section];
  if (entries.has(asset))
    return &entries[asset];
  std::string name = nameOf(asset);
  if (entries.has(name))
    return &entries[name];
  return nullptr;
}

void Importer::guess(const MaterialParams& p, MaterialDesc& d){
  // the textures' roles: by the parameter's name, else by the texture's settings
  std::map<std::string, std::vector<std::string>> roles;
  for (const auto& entry : p.textures){
    if (entry.second.empty())
      continue;
    std::string s = simplified(entry.first);
    std::string role;
    if (contains(s, "normal"))
      role = "normal";
    else if (s == "orm" || s == "aorm" || contains(s, "occlusionroughnessmetal"))
      role = "orm";
    else if (contains(s, "emis") || contains(s, "emmis"))
      role = "emissive";
    else if (contains(s, "basecolo") || contains(s, "albedo") || contains(s, "diffuse"))
      role = "baseColor";
    else if (contains(s, "opacity") || contains(s, "alpha"))
      role = "opacity";
    else{
      const TextureInfo& info = textureInfo(entry.second);
      if (!info.ok)
        continue;
      if (info.compression == "TC_Normalmap")
        role = "normal";
      else if (info.compression == "TC_Masks" && !info.srgb)
        role = "orm";
      else if (info.srgb && info.compression == "TC_Default")
        role = "baseColor";
    }
    if (!role.empty())
      roles[role].push_back(entry.first);
  }
  auto take = [&](const char* role) -> std::string{
    auto found = roles.find(role);
    if (found == roles.end())
      return std::string();
    d.used.insert(found->second[0]);
    return found->second[0];
  };
  std::string base = take("baseColor"), normal = take("normal"), orm = take("orm"), emissive = take("emissive"), opacity = take("opacity");
  if (!base.empty())
    d.baseColor = p.textures.at(base);
  if (!normal.empty())
    d.normal = p.textures.at(normal);
  if (!orm.empty()){
    d.occlusion = p.textures.at(orm);
    d.metallicRoughness = p.textures.at(orm);
    d.metallic = 1;
    d.roughness = 1;
  }
  // the scalars and colours, by name
  for (const auto& entry : p.scalars){
    std::string s = simplified(entry.first);
    if (orm.empty() && contains(s, "rough") && !d.used.count("#roughness")){
      d.roughness = (float)entry.second;
      d.used.insert(entry.first);
      d.used.insert("#roughness");
    }
    else if (orm.empty() && contains(s, "metal") && !d.used.count("#metallic")){
      d.metallic = (float)entry.second;
      d.used.insert(entry.first);
      d.used.insert("#metallic");
    }
    else if ((contains(s, "emis") || contains(s, "emmis")) && !d.used.count("#emissiveStrength")){
      d.emissiveStrength = (float)entry.second;
      d.used.insert(entry.first);
      d.used.insert("#emissiveStrength");
    }
  }
  bool emissiveColor = false;
  for (const auto& entry : p.vectors){
    std::string s = simplified(entry.first);
    if ((contains(s, "emis") || contains(s, "emmis")) && !emissiveColor){
      d.emissiveFactor = entry.second;
      d.emissiveFactor[3] = 1;
      d.used.insert(entry.first);
      emissiveColor = true;
    }
    else if (base.empty() && (contains(s, "basecolo") || s == "color" || s == "colour") && !d.used.count("#baseColor")){
      d.baseColorFactor = entry.second;
      d.baseColorFactor[3] = 1;
      d.used.insert(entry.first);
      d.used.insert("#baseColor");
    }
  }
  if (!emissive.empty()){
    d.emissive = p.textures.at(emissive);
    if (!emissiveColor)
      d.emissiveFactor = {1, 1, 1, 1};
  }
  else if (!emissiveColor && d.used.count("#emissiveStrength"))
    d.emissiveFactor = {1, 1, 1, 1};

  // the blend mode
  const std::string& blend = p.blendMode;
  if (blend == "BLEND_Masked")
    d.alphaMode = Material::AlphaMode::Mask;
  else if (blend == "BLEND_Translucent" || blend == "BLEND_Additive" || blend == "BLEND_Modulate" || blend == "BLEND_AlphaComposite")
    d.alphaMode = Material::AlphaMode::Blend;
  if (blend != "BLEND_Opaque" && blend != "BLEND_Masked" && blend != "BLEND_Translucent")
    d.notes.push_back("its blend mode " + blend + " is drawn as translucent");
  d.cutoff = (float)p.cutoff;
  d.doubleSided = p.twoSided;
  if (p.shadingModel != "MSM_DefaultLit")
    d.notes.push_back("its shading model " + p.shadingModel + " is drawn as the default lit one");
  if (p.domain != "MD_Surface")
    d.notes.push_back("it is a material of the domain " + p.domain + ", imported as a surface material");

  // the alpha of masked and translucent materials
  if (d.alphaMode != Material::AlphaMode::Opaque){
    if (!d.baseColor.empty() && alphaOf(d.baseColor) == 1){
      d.opacity = d.baseColor;
      d.opacityChannel = 3;
    }
    else if (!d.occlusion.empty() && alphaOf(d.occlusion) == 1){
      d.opacity = d.occlusion;
      d.opacityChannel = 3;
    }
    else if (!opacity.empty()){
      d.opacity = p.textures.at(opacity);
      d.opacityChannel = 0;
    }
  }
  else if (!opacity.empty())
    d.used.erase(opacity);
}

void Importer::applyRules(const JsonValue& rules, const MaterialParams& p, MaterialDesc& d, const std::string& material){
  auto texture = [&](const char* key, std::string& out){
    if (!rules.has(key))
      return;
    const JsonValue& v = rules[key];
    if (v.isNull()){
      out.clear();
      return;
    }
    auto found = p.textures.find(v.getString());
    if (found == p.textures.end()){
      note(material, std::string("the mapping's ") + key + " \"" + v.getString() + "\" isn't a texture parameter of it");
      return;
    }
    out = found->second;
    d.used.insert(found->first);
  };
  auto number = [&](const char* key, float& out){
    if (!rules.has(key))
      return;
    const JsonValue& v = rules[key];
    if (v.isNumber()){
      out = v.getFloat();
      return;
    }
    auto found = p.scalars.find(v.getString());
    if (found == p.scalars.end()){
      note(material, std::string("the mapping's ") + key + " \"" + v.getString() + "\" isn't a scalar parameter of it");
      return;
    }
    out = (float)found->second;
    d.used.insert(found->first);
  };
  auto color = [&](const char* key, Color4& out) -> bool{
    if (!rules.has(key))
      return false;
    const JsonValue& v = rules[key];
    if (v.isArray()){
      out = {v[0].getFloat(), v[1].getFloat(), v[2].getFloat(), v.size() > 3 ? v[3].getFloat() : 1.0f};
      return true;
    }
    auto found = p.vectors.find(v.getString());
    if (found == p.vectors.end()){
      note(material, std::string("the mapping's ") + key + " \"" + v.getString() + "\" isn't a vector parameter of it");
      return false;
    }
    out = found->second;
    out[3] = 1;
    d.used.insert(found->first);
    return true;
  };
  texture("baseColorTexture", d.baseColor);
  texture("normalTexture", d.normal);
  if (rules.has("ormTexture")){
    std::string orm;
    bool had = !d.metallicRoughness.empty();
    texture("ormTexture", orm);
    if (!rules["ormTexture"].isNull() && orm.empty())
      orm = d.metallicRoughness;
    d.occlusion = orm;
    d.metallicRoughness = orm;
    if (!orm.empty() && !had){
      d.metallic = 1;
      d.roughness = 1;
    }
  }
  texture("occlusionTexture", d.occlusion);
  {
    bool had = !d.metallicRoughness.empty();
    texture("metallicRoughnessTexture", d.metallicRoughness);
    if (!d.metallicRoughness.empty() && !had){
      d.metallic = 1;
      d.roughness = 1;
    }
  }
  texture("emissiveTexture", d.emissive);
  texture("opacityTexture", d.opacity);
  if (rules.has("opacityChannel")){
    const char* at = strchr(kChannelNames, rules["opacityChannel"].getString().empty() ? 'x' : rules["opacityChannel"].getString()[0]);
    if (at)
      d.opacityChannel = (int)(at - kChannelNames);
    else
      note(material, "the mapping's opacityChannel isn't r, g, b or a");
  }
  color("baseColorFactor", d.baseColorFactor);
  Color4 tint;
  if (color("tint", tint)){
    for (int i = 0; i < 4; ++i)
      d.baseColorFactor[i] *= tint[i];
  }
  Color4 emissive;
  if (color("emissiveFactor", emissive))
    d.emissiveFactor = emissive;
  number("metallic", d.metallic);
  number("roughness", d.roughness);
  number("occlusionStrength", d.occlusionStrength);
  number("normalScale", d.normalScale);
  number("emissiveStrength", d.emissiveStrength);
  number("alphaCutoff", d.cutoff);
  if (rules.has("alphaMode")){
    std::string mode = lower(rules["alphaMode"].getString());
    if (mode == "opaque")
      d.alphaMode = Material::AlphaMode::Opaque;
    else if (mode == "mask")
      d.alphaMode = Material::AlphaMode::Mask;
    else if (mode == "blend")
      d.alphaMode = Material::AlphaMode::Blend;
    else
      note(material, "the mapping's alphaMode \"" + mode + "\" isn't opaque, mask or blend");
  }
  if (rules.has("doubleSided"))
    d.doubleSided = rules["doubleSided"].getBool();
  for (const JsonValue& variant : rules["variants"].getElements()){
    bool match = true;
    for (const auto& when : variant["when"].getMembers()){
      auto found = p.switches.find(when.first);
      if (found == p.switches.end()){
        note(material, "the mapping's switch \"" + when.first + "\" isn't a static switch of it");
        match = false;
        continue;
      }
      d.used.insert(when.first);
      if (found->second != when.second.getBool())
        match = false;
    }
    if (match)
      applyRules(variant, p, d, material);
  }
}

const MaterialDesc& Importer::desc(const std::string& material){
  auto found = descs_.find(material);
  if (found != descs_.end())
    return found->second;
  MaterialDesc d;
  const MaterialParams& p = params(material);
  if (p.ok){
    guess(p, d);
    if (const JsonValue* rules = mappingFor("masters", p.master))
      applyRules(*rules, p, d, material);
    if (const JsonValue* rules = mappingFor("materials", material))
      applyRules(*rules, p, d, material);
    // a colour that gives no light leaves the emissive texture and strength out
    if (d.emissiveStrength == 0 || (d.emissiveFactor[0] == 0 && d.emissiveFactor[1] == 0 && d.emissiveFactor[2] == 0)){
      d.emissive.clear();
      d.emissiveFactor[0] = d.emissiveFactor[1] = d.emissiveFactor[2] = 0;
      d.emissiveStrength = 1;
    }
    // an occlusion channel left empty would make it black where Unreal only darkens indirect light
    if (!d.occlusion.empty() && inspected(d.occlusion).blackRed){
      d.notes.push_back("its occlusion (" + nameOf(d.occlusion) + "'s red) is black throughout: left out");
      d.occlusion.clear();
    }
    if (d.alphaMode == Material::AlphaMode::Opaque)
      d.opacity.clear();
    else if (d.opacity.empty())
      d.notes.push_back("it is masked or translucent, but none of its textures has an alpha");
    for (const std::string& name : p.setByInstance){
      if (!d.used.count(name) && p.masterHas.count(name))
        d.notes.push_back("its parameter \"" + name + "\" isn't used");
    }
  }
  return descs_[material] = std::move(d);
}

std::string Importer::variantFile(const TextureVariant& v) const{
  std::string base = project_.fileOf(v.texture, "");
  base = base.substr(base.find("Content/") + 8);
  if (v.srgb)
    base += "_srgb";
  const TextureInfo& info = textures_.at(v.texture);
  switch (v.kind){
    case TextureVariant::Plain:
      return base + (info.compression == "TC_Normalmap" ? "_plain.png" : ".png");
    case TextureVariant::Normal:
      return base + (info.compression == "TC_Normalmap" ? ".png" : "_normal.png");
    case TextureVariant::WithAlpha:
      return base + "_alpha_" + nameOf(v.alphaTexture) + "_" + kChannelNames[v.alphaChannel] + ".png";
    case TextureVariant::AlphaOnly:
      return base + "_" + kChannelNames[v.alphaChannel] + "_opacity.png";
  }
  return base + ".png";
}

std::shared_ptr<MaterialTexture> Importer::use(const TextureVariant& variant){
  auto found = variants_.find(variant);
  if (found != variants_.end())
    return found->second;
  std::shared_ptr<MaterialTexture> texture = MaterialTexture::fromFile(utf8String(target_ / utf8Path(variantFile(variant))));
  variants_[variant] = texture;
  return texture;
}

std::unique_ptr<Material> Importer::makeMaterial(const std::string& material){
  std::unique_ptr<Material> m(new Material(nameOf(material)));
  m->setShading(Material::Shading::MetallicRoughness);
  m->setAmbient(Color(0.2f, 0.2f, 0.2f, 1));
  const MaterialParams& p = params(material);
  if (!p.ok){
    if (p.outside)
      note(material, p.error);
    else
      fail(material, p.error.empty() ? "can't be read" : p.error);
    m->setDiffuse(Color(0.8f, 0.8f, 0.8f, 1));
    m->setRoughness(0.5f);
    return m;
  }
  const MaterialDesc& d = desc(material);
  for (const std::string& n : d.notes)
    note(material, n);
  materialsWritten_.insert(material);
  auto usable = [&](const std::string& texture, const char* role) -> bool{
    if (texture.empty())
      return false;
    const TextureInfo& info = textureInfo(texture);
    if (!info.ok){
      fail(texture, info.error);
      note(material, std::string("its ") + role + " texture " + nameOf(texture) + " is left out");
      return false;
    }
    return true;
  };
  const Color4& b = d.baseColorFactor;
  m->setDiffuse(Color(linearToSrgb(b[0]), linearToSrgb(b[1]), linearToSrgb(b[2]), b[3]));
  // drawing, the glTF writer and the levels take the alpha from the opacity
  m->setOpacity(b[3]);
  m->setMetallic(d.metallic);
  m->setRoughness(d.roughness);
  m->setNormalScale(d.normalScale);
  m->setOcclusionStrength(d.occlusionStrength);
  m->setAlphaMode(d.alphaMode);
  m->setAlphaCutoff(d.cutoff);
  m->setDoubleSided(d.doubleSided);
  bool alpha = d.alphaMode != Material::AlphaMode::Opaque && !d.opacity.empty() && textureInfo(d.opacity).ok;
  if (usable(d.baseColor, "base colour")){
    TextureVariant v;
    v.texture = d.baseColor;
    v.srgb = !textureInfo(d.baseColor).srgb;
    if (alpha && !(d.opacity == d.baseColor && d.opacityChannel == 3)){
      v.kind = TextureVariant::WithAlpha;
      v.alphaTexture = d.opacity;
      v.alphaChannel = d.opacityChannel;
    }
    m->setDiffuseTexture(use(v));
  }
  else if (alpha){
    // the alpha alone: white with the opacity texture's channel
    TextureVariant v;
    v.texture = d.opacity;
    v.kind = TextureVariant::AlphaOnly;
    v.alphaChannel = d.opacityChannel;
    m->setDiffuseTexture(use(v));
  }
  if (usable(d.normal, "normal")){
    TextureVariant v;
    v.texture = d.normal;
    v.kind = TextureVariant::Normal;
    m->setNormalTexture(use(v));
  }
  if (usable(d.occlusion, "occlusion")){
    TextureVariant v;
    v.texture = d.occlusion;
    m->setOcclusionTexture(use(v));
  }
  if (usable(d.metallicRoughness, "metallic-roughness")){
    TextureVariant v;
    v.texture = d.metallicRoughness;
    m->setMetallicRoughnessTexture(use(v));
  }
  if (d.emissive.empty() || usable(d.emissive, "emissive")){
    const Color4& e = d.emissiveFactor;
    m->setEmissive(Color(linearToSrgb(e[0]), linearToSrgb(e[1]), linearToSrgb(e[2]), 1));
    m->setEmissiveStrength(d.emissiveStrength);
    if (!d.emissive.empty()){
      TextureVariant v;
      v.texture = d.emissive;
      v.srgb = !textureInfo(d.emissive).srgb;
      m->setEmissiveTexture(use(v));
    }
  }
  return m;
}

// --- textures ---

bool Importer::writeTexture(const TextureVariant& v, std::string& error){
  LoadedPackage pkg;
  std::string file = project_.find(project_.fileOf(v.texture, ".uasset"));
  if (!project_.load(file, pkg, error))
    return false;
  std::unique_ptr<Image> image = readTextureImage(pkg, error);
  if (!image)
    return false;
  pkg = LoadedPackage();
  const TextureInfo& info = textures_.at(v.texture);
  if (std::unique_ptr<Image> fitted = image->fittedTo(options_.maxTextureSize))
    image = std::move(fitted);
  size_t n = (size_t)image->getWidth() * image->getHeight();
  std::unique_ptr<Image> out;
  bool grey = image->getNumChannels() <= 2;
  switch (v.kind){
    case TextureVariant::Plain:{
      bool alpha = !info.noAlpha && usesAlpha(*image);
      out = withChannels(*image, grey ? (alpha ? 2 : 1) : (alpha ? 4 : 3));
      if (out->getNumChannels() == 2){
        // grey with alpha isn't one of the PNG writer's layouts here: RGBA
        out = withChannels(*image, 4);
      }
      break;
    }
    case TextureVariant::Normal:{
      out = withChannels(*image, 3);
      if (!info.flipGreen){
        unsigned char* p = out->getData();
        for (size_t i = 0; i < n; ++i)
          p[3*i+1] = (unsigned char)(255 - p[3*i+1]);
      }
      break;
    }
    case TextureVariant::AlphaOnly:{
      out.reset(new Image(4, (int)image->getWidth(), (int)image->getHeight()));
      out->allocateData();
      unsigned char* p = out->getData();
      for (size_t i = 0; i < n; ++i){
        p[4*i] = p[4*i+1] = p[4*i+2] = 255;
        p[4*i+3] = channelAt(*image, i, v.alphaChannel);
      }
      break;
    }
    case TextureVariant::WithAlpha:{
      std::unique_ptr<Image> alphaImage;
      if (v.alphaTexture == v.texture)
        alphaImage = withChannels(*image, 4);
      else{
        LoadedPackage alphaPkg;
        std::string alphaFile = project_.find(project_.fileOf(v.alphaTexture, ".uasset"));
        if (!project_.load(alphaFile, alphaPkg, error))
          return false;
        alphaImage = readTextureImage(alphaPkg, error);
        if (!alphaImage)
          return false;
      }
      out.reset(new Image(4, (int)image->getWidth(), (int)image->getHeight()));
      out->allocateData();
      unsigned char* p = out->getData();
      int w = (int)image->getWidth(), h = (int)image->getHeight();
      int aw = (int)alphaImage->getWidth(), ah = (int)alphaImage->getHeight();
      for (int y = 0; y < h; ++y){
        for (int x = 0; x < w; ++x){
          size_t i = (size_t)y * w + x;
          size_t ai = (size_t)((int64_t)y * ah / h) * aw + (size_t)((int64_t)x * aw / w);
          for (int k = 0; k < 3; ++k)
            p[4*i+k] = channelAt(*image, i, k);
          p[4*i+3] = channelAt(*alphaImage, ai, v.alphaChannel);
        }
      }
      break;
    }
  }
  if (v.srgb){
    if (out->getNumChannels() < 3)
      out = withChannels(*out, 3);
    int c = (int)out->getNumChannels();
    unsigned char table[256];
    for (int i = 0; i < 256; ++i)
      table[i] = (unsigned char)std::lround(linearToSrgb(i / 255.0f) * 255);
    unsigned char* p = out->getData();
    for (size_t i = 0; i < n; ++i){
      for (int k = 0; k < 3; ++k)
        p[i*c+k] = table[p[i*c+k]];
    }
  }
  fs::path path = target_ / utf8Path(variantFile(v));
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  if (!out->savePng(utf8String(path))){
    error = "can't be written to " + utf8String(path);
    return false;
  }
  return true;
}

// --- meshes ---

namespace{

//! a triangle corner: position, normal, texture coordinates (v from the top) and colour (sRGB)
struct Corner{
  float p[3];
  float n[3];
  float uv[2];
  float c[4];
};

//! the transformation of a point and of a normal by a matrix (column-major)
void transformPoint(const Matrix& m, const float in[3], float out[3]){
  for (int r = 0; r < 3; ++r)
    out[r] = m.at(r) * in[0] + m.at(4 + r) * in[1] + m.at(8 + r) * in[2] + m.at(12 + r);
}

void normalize(float v[3]){
  float len = std::sqrt(v[0]*v[0] + v[1]*v[1] + v[2]*v[2]);
  if (len > 0){
    for (int i = 0; i < 3; ++i)
      v[i] /= len;
  }
}

//! the face normal of three points; zero for a degenerate triangle
void faceNormal(const float a[3], const float b[3], const float c[3], float out[3]){
  float u[3] = {b[0]-a[0], b[1]-a[1], b[2]-a[2]};
  float v[3] = {c[0]-a[0], c[1]-a[1], c[2]-a[2]};
  out[0] = u[1]*v[2] - u[2]*v[1];
  out[1] = u[2]*v[0] - u[0]*v[2];
  out[2] = u[0]*v[1] - u[1]*v[0];
  normalize(out);
}

//! Triangles per material slot, joined into a mesh with each distinct corner one vertex
class MeshBuilder{
public:
  explicit MeshBuilder(size_t slots) : triangles_(slots) {}

  void add(size_t slot, const Corner& a, const Corner& b, const Corner& c){
    if (slot >= triangles_.size())
      triangles_.resize(slot + 1);
    std::vector<Corner>& list = triangles_[slot];
    list.push_back(a);
    list.push_back(b);
    list.push_back(c);
    // a corner without a normal gets the triangle's
    for (size_t i = list.size() - 3; i < list.size(); ++i){
      Corner& corner = list[i];
      if (corner.n[0] == 0 && corner.n[1] == 0 && corner.n[2] == 0)
        faceNormal(list[list.size()-3].p, list[list.size()-2].p, list[list.size()-1].p, corner.n);
    }
  }

  void setColors(bool colors) {colors_ = colors;}
  size_t slots() const {return triangles_.size();}
  size_t triangles(size_t slot) const {return slot < triangles_.size() ? triangles_[slot].size() / 3 : 0;}

  std::unique_ptr<Mesh> build(const std::string& name, const std::vector<Material*>& materials){
    std::unique_ptr<Mesh> mesh(new Mesh());
    mesh->setName(name);
    std::map<std::string, int> vertexOf;
    std::vector<std::vector<int>> indices(triangles_.size());
    for (size_t s = 0; s < triangles_.size(); ++s){
      for (const Corner& corner : triangles_[s]){
        std::string key((const char*)&corner, colors_ ? sizeof(Corner) : sizeof(Corner) - sizeof(corner.c));
        auto found = vertexOf.find(key);
        int vertex;
        if (found == vertexOf.end()){
          vertex = mesh->getNumVertices();
          mesh->addVertex(corner.p[0], corner.p[1], corner.p[2]);
          mesh->addNormal(corner.n[0], corner.n[1], corner.n[2]);
          // addTexCoord takes v from the bottom
          mesh->addTexCoord(corner.uv[0], 1 - corner.uv[1]);
          if (colors_)
            mesh->addColor(corner.c[0], corner.c[1], corner.c[2], corner.c[3]);
          vertexOf[key] = vertex;
        }
        else
          vertex = found->second;
        indices[s].push_back(vertex);
      }
    }
    for (size_t s = 0; s < triangles_.size(); ++s){
      if (indices[s].empty())
        continue;
      int material = mesh->addMaterial(s < materials.size() ? materials[s] : nullptr, false);
      int first = mesh->getNumTriangles();
      const std::vector<int>& list = indices[s];
      for (size_t t = 0; t + 2 < list.size(); t += 3)
        mesh->addTriangle(list[t], list[t+1], list[t+2], list[t], list[t+1], list[t+2], list[t], list[t+1], list[t+2]);
      mesh->addSubMesh(first, mesh->getNumTriangles() - first, material);
    }
    return mesh;
  }

private:
  std::vector<std::vector<Corner>> triangles_;
  bool colors_ = false;
};

//! the slot of a material's name: the slot imported with that name, else the slot of that name; -1 for none
/*! Unreal leaves a Maya namespace out ("Bark:bark_Mat1" is "bark_Mat1"). */
int slotNamed(const std::vector<std::string>& importedNames, const std::vector<std::string>& names, const std::string& name){
  size_t colon = name.rfind(':');
  std::string bare = colon == std::string::npos ? name : name.substr(colon + 1);
  const std::string* both[2] = {&name, &bare};
  for (const std::string* wanted : both){
    for (size_t i = 0; i < importedNames.size(); ++i){
      if (importedNames[i] == *wanted)
        return (int)i;
    }
    for (size_t i = 0; i < names.size(); ++i){
      if (names[i] == *wanted)
        return (int)i;
    }
  }
  return -1;
}

}

// whether a static mesh has Unreal make its lightmap coordinates (its first LOD's bGenerateLightmapUVs, on by default)
static bool generateLightmapUVs(const Object& o){
  const Value& models = o["SourceModels"];
  if (models.elements().empty())
    return true;
  return models[0]["BuildSettings"]["bGenerateLightmapUVs"].getBool(true);
}

void Importer::importMesh(const std::string& file, const LoadedPackage& pkg){
  std::string asset = project_.assetOfFile(file);
  std::string name = nameOf(asset);
  if (!meshesDone_.insert(asset).second)
    return;
  const Object& o = pkg.object;

  // the material slots
  std::vector<std::string> slotMaterials, slotNames, importedNames;
  for (const Value& slot : o["StaticMaterials"].elements()){
    int32_t ref = slot["MaterialInterface"].object();
    slotMaterials.push_back(ref == 0 ? std::string() : assetOf(pkg.package.getObjectPath(ref)));
    slotNames.push_back(slot["MaterialSlotName"].getString());
    importedNames.push_back(slot["ImportedMaterialSlotName"].getString());
  }
  // the sections' slots (LOD 0)
  std::map<int, int> sectionSlots;
  const std::vector<Value>& map = o["SectionInfoMap"]["Map"].elements();
  for (size_t i = 0; i + 1 < map.size(); i += 2){
    int64_t key = map[i].getInt();
    if ((key >> 16) == 0)
      sectionSlots[(int)(key & 0xFFFF)] = (int)map[i+1]["MaterialIndex"].getInt();
  }

  MeshBuilder builder(slotMaterials.size());
  bool fromFbx = false;

  // the FBX file it was imported from, if it is there unchanged
  std::string fbxName, fbxMd5;
  int32_t importData = o["AssetImportData"].object();
  if (importData > 0){
    Object data;
    pkg.package.readObject((size_t)importData - 1, data);
    JsonValue sources;
    if (JsonValue::parse(data["SourceData"].getString(), sources) && sources.size() > 0){
      fbxName = sources[0]["RelativeFilename"].getString();
      fbxMd5 = lower(sources[0]["FileMD5"].getString());
    }
  }
  std::string folder = Project::folderOf(file);
  std::vector<std::string> candidates;
  if (!fbxName.empty()){
    std::string slashed = fbxName;
    std::replace(slashed.begin(), slashed.end(), '\\', '/');
    bool absolute = slashed[0] == '/' || (slashed.size() > 1 && slashed[1] == ':');
    if (!absolute)
      candidates.push_back(folder + slashed);
    candidates.push_back(folder + nameOf(slashed));
  }
  candidates.push_back(folder + name + ".fbx");
  std::string fbxFile;
  for (const std::string& c : candidates){
    // "Folder/../x.fbx" as the archive names it
    std::string normalized = MaterialTexture::normalizePath(c);
    std::string present = project_.find(normalized);
    if (!present.empty()){
      fbxFile = present;
      break;
    }
  }
  if (!fbxFile.empty() && !options_.meshDescriptionsOnly){
    std::vector<uint8_t> bytes;
    project_.read(fbxFile, bytes);
    if (!fbxMd5.empty() && md5Hex(bytes) != fbxMd5)
      note(asset, nameOf(fbxFile) + " isn't the file it was imported from (its MD5 differs): read from its package");
    else{
      std::string fbxError;
      std::unique_ptr<ModelFile> model = ModelFile::load(fbxFile, std::move(bytes), &fbxError);
      if (!model)
        note(asset, nameOf(fbxFile) + " can't be read (" + fbxError + "): read from its package");
      else{
        fromFbx = true;
        for (const std::string& w : model->getWarnings()){
          // the FBX's materials and their textures are replaced by the Unreal materials
          if (w.compare(0, 9, "material ") != 0 && w.compare(0, 6, "image ") != 0)
            note(asset, nameOf(fbxFile) + ": " + w);
        }
        std::vector<SceneNode*> stack = {model->getRoot()};
        std::set<std::string> unknown;
        while (!stack.empty()){
          SceneNode* node = stack.back();
          stack.pop_back();
          for (auto it = node->getChildren().rbegin(); it != node->getChildren().rend(); ++it)
            stack.push_back(*it);
          Model* m = dynamic_cast<Model*>(node);
          Mesh* mesh = m ? m->getMesh() : nullptr;
          if (!mesh)
            continue;
          Matrix world = node->getWorldTrafo();
          Matrix normalMatrix = world.inverse().transpose();
          // a mirroring transformation turns the triangles
          float det = world.at(0) * (world.at(5) * world.at(10) - world.at(9) * world.at(6))
                    - world.at(4) * (world.at(1) * world.at(10) - world.at(9) * world.at(2))
                    + world.at(8) * (world.at(1) * world.at(6) - world.at(5) * world.at(2));
          for (const Mesh::SubMesh& sub : mesh->getSubMeshes()){
            Material* material = sub.material >= 0 && sub.material < (int)mesh->getMaterials().size() ? mesh->getMaterials()[(size_t)sub.material] : nullptr;
            std::string materialName = material ? material->getName() : std::string();
            int slot = slotNamed(importedNames, slotNames, materialName);
            if (slot < 0){
              unknown.insert(materialName);
              slot = 0;
            }
            for (int t = sub.offset / 3; t < (sub.offset + sub.count) / 3; ++t){
              const Triangle* tri = mesh->getTriangleIndices(t);
              Corner corners[3];
              for (int k = 0; k < 3; ++k){
                Corner& c = corners[k];
                memset(&c, 0, sizeof(c));
                Vec3f p = mesh->getVertex(tri->data[k]);
                float in[3] = {p.x, p.y, p.z};
                transformPoint(world, in, c.p);
                if (tri->normdata[k] >= 0 && tri->normdata[k] < mesh->getNumNormals()){
                  Vec3f n = mesh->getStoredNormal(tri->normdata[k]);
                  float nin[3] = {n.x, n.y, n.z};
                  for (int r = 0; r < 3; ++r)
                    c.n[r] = normalMatrix.at(r) * nin[0] + normalMatrix.at(4 + r) * nin[1] + normalMatrix.at(8 + r) * nin[2];
                  normalize(c.n);
                }
                if (tri->texdata[k] >= 0 && tri->texdata[k] < mesh->getNumTexCoords()){
                  Vec3f uv = mesh->getTexCoord(tri->texdata[k]);
                  c.uv[0] = uv.x;
                  c.uv[1] = uv.y;
                }
                Vec4f color = tri->data[k] < mesh->getNumColors() ? mesh->getColor(tri->data[k]) : Vec4f(1, 1, 1, 1);
                c.c[0] = color.x;
                c.c[1] = color.y;
                c.c[2] = color.z;
                c.c[3] = color.w;
              }
              if (mesh->getNumColors() > 0)
                builder.setColors(true);
              if (det < 0)
                builder.add((size_t)slot, corners[0], corners[2], corners[1]);
              else
                builder.add((size_t)slot, corners[0], corners[1], corners[2]);
            }
          }
        }
        for (const std::string& u : unknown)
          note(asset, nameOf(fbxFile) + "'s material \"" + u + "\" has no slot of that name: its triangles are in the first slot");
      }
    }
  }

  if (!fromFbx){
    // the package's own source geometry
    const BulkData* bulk = o.bulkData.empty() ? nullptr : &o.bulkData[0];
    std::vector<uint8_t> data;
    MeshDescription md;
    std::string mdError;
    if (!bulk){
      fail(asset, "has no source geometry (and no FBX file)");
      return;
    }
    if (!pkg.package.readBulkData(*bulk, data, &mdError) || !readMeshDescription(data, md, mdError)){
      fail(asset, "its source geometry can't be read: " + mdError);
      return;
    }
    // each group's slot: by the section info, else by the slot's name, else its own index
    std::vector<int> groupSlots((size_t)md.groupCount, 0);
    std::vector<bool> groupUsed((size_t)md.groupCount, false);
    for (const MeshDescription::Polygon& polygon : md.polygons)
      groupUsed[(size_t)polygon.group] = true;
    int section = 0;
    for (int32_t g = 0; g < md.groupCount; ++g){
      int slot = -1;
      if (groupUsed[(size_t)g]){
        auto found = sectionSlots.find(section++);
        if (found != sectionSlots.end())
          slot = found->second;
      }
      if (slot < 0 && (size_t)g < md.groupSlotNames.size())
        slot = slotNamed(importedNames, slotNames, md.groupSlotNames[(size_t)g]);
      if (slot < 0)
        slot = g;
      groupSlots[(size_t)g] = slot;
    }
    bool colors = false;
    for (float c : md.colors)
      colors = colors || c != 1.0f;
    builder.setColors(colors);
    if (md.uvs.size() > 1 && !generateLightmapUVs(o))
      note(asset, "its second UV set (for lightmaps) is left out");
    // Unreal's space to the engine's: x, z, y in metres; that mirrors, and Unreal keeps its
    // polygons' corners in the other order, so the corners stay in their order
    auto corner = [&](int32_t instance) -> Corner{
      Corner c;
      memset(&c, 0, sizeof(c));
      const float* p = &md.positions[(size_t)md.instanceVertices[(size_t)instance] * 3];
      c.p[0] = p[0] * 0.01f;
      c.p[1] = p[2] * 0.01f;
      c.p[2] = p[1] * 0.01f;
      if (!md.normals.empty()){
        const float* n = &md.normals[(size_t)instance * 3];
        c.n[0] = n[0];
        c.n[1] = n[2];
        c.n[2] = n[1];
        normalize(c.n);
      }
      if (!md.uvs.empty()){
        c.uv[0] = md.uvs[0][(size_t)instance * 2];
        c.uv[1] = md.uvs[0][(size_t)instance * 2 + 1];
      }
      for (int k = 0; k < 4; ++k)
        c.c[k] = md.colors.empty() ? 1.0f : (k < 3 ? linearToSrgb(md.colors[(size_t)instance * 4 + k]) : md.colors[(size_t)instance * 4 + k]);
      return c;
    };
    for (const MeshDescription::Polygon& polygon : md.polygons){
      size_t slot = (size_t)groupSlots[(size_t)polygon.group];
      // a fan from the first corner
      for (size_t i = 1; i + 1 < polygon.corners.size(); ++i)
        builder.add(slot, corner(polygon.corners[0]), corner(polygon.corners[i]), corner(polygon.corners[i + 1]));
    }
  }

  // the materials, a model, the file
  std::unique_ptr<ModelFile> model = ModelFile::create();
  std::vector<Material*> materials;
  size_t slots = (std::max)(builder.slots(), slotMaterials.size());
  for (size_t s = 0; s < slots; ++s){
    std::unique_ptr<Material> material;
    if (s < slotMaterials.size() && !slotMaterials[s].empty())
      material = makeMaterial(slotMaterials[s]);
    else{
      std::string slotName = s < slotNames.size() && !slotNames[s].empty() ? slotNames[s] : "slot" + std::to_string(s);
      if (builder.triangles(s) > 0)
        note(asset, "its slot " + slotName + " has no material: grey");
      material.reset(new Material(slotName));
      material->setShading(Material::Shading::MetallicRoughness);
      material->setDiffuse(Color(0.8f, 0.8f, 0.8f, 1));
      material->setAmbient(Color(0.2f, 0.2f, 0.2f, 1));
      material->setRoughness(0.5f);
    }
    materials.push_back(model->addMaterial(std::move(material)));
  }
  std::vector<int> levelSlots;
  int used = 0;
  for (size_t s = 0; s < slots; ++s)
    levelSlots.push_back(builder.triangles(s) > 0 ? used++ : -1);
  std::unique_ptr<Mesh> mesh = builder.build(name, materials);
  if (mesh->getNumTriangles() == 0){
    fail(asset, "has no triangles");
    return;
  }
  // lightmap coordinates where Unreal makes its own (as the baker would, at its default density)
  if (generateLightmapUVs(o)){
    std::string unwrapError;
    if (!mesh->unwrapLightmapCoords(10, 2, &unwrapError))
      note(asset, "no lightmap coordinates: " + unwrapError);
  }
  Mesh* added = model->addMesh(std::move(mesh));
  Model* node = new Model(added);
  node->setName(name);
  model->getRoot()->addChild(node);
  std::string out = project_.fileOf(asset, ".gltf");
  addPending(asset, std::move(model), out.substr(out.find("Content/") + 8), slotMaterials, levelSlots);
}

void Importer::addPending(const std::string& asset, std::unique_ptr<ModelFile> model, const std::string& file,
                          const std::vector<std::string>& slotMaterials, const std::vector<int>& levelSlots){
  // written once the textures it names are (run)
  Pending pending;
  pending.asset = asset;
  pending.model = std::move(model);
  pending.path = target_ / utf8Path(file);
  pending_.push_back(std::move(pending));
  LevelModel& levelModel = levelModels_[asset];
  levelModel.file = assetFolder_ + file;
  levelModel.slotMaterials = slotMaterials;
  levelModel.levelSlots = levelSlots;
}

// --- Unreal's basic shapes ---

namespace{

//! a triangle facing outward (its corners turned if they don't)
void addFacing(MeshBuilder& builder, Corner a, Corner b, Corner c, const float outward[3]){
  float n[3];
  faceNormal(a.p, b.p, c.p, n);
  if (n[0] * outward[0] + n[1] * outward[1] + n[2] * outward[2] < 0)
    std::swap(b, c);
  builder.add(0, a, b, c);
}

Corner cornerAt(float x, float y, float z, const float n[3], float u, float v){
  Corner c;
  memset(&c, 0, sizeof(c));
  c.p[0] = x;
  c.p[1] = y;
  c.p[2] = z;
  memcpy(c.n, n, sizeof(c.n));
  c.uv[0] = u;
  c.uv[1] = v;
  for (float& k : c.c)
    k = 1;
  return c;
}

//! a round shape's corner on a ring (radius r at height y) at angle a, with its normal
Corner ringCorner(float r, float y, float a, float ny, float u, float v){
  float n[3] = {std::cos(a), ny, std::sin(a)};
  normalize(n);
  return cornerAt(r * std::cos(a), y, r * std::sin(a), n, u, v);
}

}

bool Importer::basicShape(const std::string& asset){
  // made in the engine's space (metres, y up) as Unreal shows them: 1 m wide, the pivot in the middle
  std::string name = nameOf(asset);
  if (asset.compare(0, 20, "/Engine/BasicShapes/") != 0)
    return false;
  MeshBuilder builder(1);
  const float kTwoPi = 6.28318530718f;
  const int segments = 32, rings = 16;
  if (name == "Plane"){
    float up[3] = {0, 1, 0};
    // u along Unreal's x, v along its y (the engine's z)
    Corner c[4] = {cornerAt(-0.5f, 0, -0.5f, up, 0, 0), cornerAt(0.5f, 0, -0.5f, up, 1, 0),
                   cornerAt(0.5f, 0, 0.5f, up, 1, 1), cornerAt(-0.5f, 0, 0.5f, up, 0, 1)};
    addFacing(builder, c[0], c[1], c[2], up);
    addFacing(builder, c[0], c[2], c[3], up);
  }
  else if (name == "Cube"){
    for (int axis = 0; axis < 3; ++axis){
      for (int side = -1; side <= 1; side += 2){
        float n[3] = {0, 0, 0};
        n[axis] = (float)side;
        int a1 = (axis + 1) % 3, a2 = (axis + 2) % 3;
        Corner c[4];
        for (int k = 0; k < 4; ++k){
          float p[3];
          float s = (k == 1 || k == 2) ? 0.5f : -0.5f, t = k >= 2 ? 0.5f : -0.5f;
          p[axis] = 0.5f * side;
          p[a1] = s;
          p[a2] = t;
          c[k] = cornerAt(p[0], p[1], p[2], n, s + 0.5f, t + 0.5f);
        }
        addFacing(builder, c[0], c[1], c[2], n);
        addFacing(builder, c[0], c[2], c[3], n);
      }
    }
  }
  else if (name == "Sphere"){
    for (int i = 0; i < rings; ++i){
      for (int j = 0; j < segments; ++j){
        Corner c[4];
        for (int k = 0; k < 4; ++k){
          int ri = i + (k >= 2 ? 1 : 0), sj = j + ((k == 1 || k == 2) ? 1 : 0);
          float lat = 3.14159265f * ri / rings - 1.57079633f, lon = kTwoPi * sj / segments;
          float n[3] = {std::cos(lat) * std::cos(lon), std::sin(lat), std::cos(lat) * std::sin(lon)};
          c[k] = cornerAt(0.5f * n[0], 0.5f * n[1], 0.5f * n[2], n, (float)sj / segments, 1 - (float)ri / rings);
        }
        float out[3] = {c[0].n[0] + c[2].n[0], c[0].n[1] + c[2].n[1], c[0].n[2] + c[2].n[2]};
        if (i > 0)
          addFacing(builder, c[0], c[1], c[2], out);
        if (i < rings - 1)
          addFacing(builder, c[0], c[2], c[3], out);
      }
    }
  }
  else if (name == "Cylinder" || name == "Cone"){
    bool cone = name == "Cone";
    // the side's normal leans up on the cone (its slope: 0.5 out for 1 up)
    float ny = cone ? 0.5f : 0;
    for (int j = 0; j < segments; ++j){
      float a0 = kTwoPi * j / segments, a1 = kTwoPi * (j + 1) / segments;
      float u0 = (float)j / segments, u1 = (float)(j + 1) / segments;
      Corner b0 = ringCorner(0.5f, -0.5f, a0, ny, u0, 1), b1 = ringCorner(0.5f, -0.5f, a1, ny, u1, 1);
      Corner t0 = ringCorner(cone ? 0 : 0.5f, 0.5f, a0, ny, u0, 0), t1 = ringCorner(cone ? 0 : 0.5f, 0.5f, a1, ny, u1, 0);
      float mid = (a0 + a1) / 2;
      float out[3] = {std::cos(mid), 0, std::sin(mid)};
      addFacing(builder, b0, b1, t1, out);
      if (!cone)
        addFacing(builder, b0, t1, t0, out);
      // the caps
      float down[3] = {0, -1, 0}, up[3] = {0, 1, 0};
      Corner bc = cornerAt(0, -0.5f, 0, down, 0.5f, 0.5f);
      addFacing(builder, bc, cornerAt(b0.p[0], b0.p[1], b0.p[2], down, 0.5f + b0.p[0], 0.5f + b0.p[2]),
                cornerAt(b1.p[0], b1.p[1], b1.p[2], down, 0.5f + b1.p[0], 0.5f + b1.p[2]), down);
      if (!cone){
        Corner tc = cornerAt(0, 0.5f, 0, up, 0.5f, 0.5f);
        addFacing(builder, tc, cornerAt(t0.p[0], t0.p[1], t0.p[2], up, 0.5f + t0.p[0], 0.5f + t0.p[2]),
                  cornerAt(t1.p[0], t1.p[1], t1.p[2], up, 0.5f + t1.p[0], 0.5f + t1.p[2]), up);
      }
    }
  }
  else
    return false;
  std::string slotMaterial = "/Engine/BasicShapes/BasicShapeMaterial";
  std::unique_ptr<ModelFile> model = ModelFile::create();
  Material* material = model->addMaterial(makeMaterial(slotMaterial));
  std::unique_ptr<Mesh> mesh = builder.build(name, {material});
  Model* node = new Model(model->addMesh(std::move(mesh)));
  node->setName(name);
  model->getRoot()->addChild(node);
  note(asset, "Unreal's basic shape, made by the importer");
  addPending(asset, std::move(model), "Engine/BasicShapes/" + name + ".gltf", {slotMaterial}, {0});
  return true;
}

// --- levels ---

bool Importer::importMeshOfLevel(const std::string& asset){
  if (meshesDone_.count(asset))
    return false;
  std::string file = project_.fileOf(asset, ".uasset");
  file = file.empty() ? file : project_.find(file);
  if (file.empty())
    return false;
  LoadedPackage pkg;
  std::string error;
  if (!project_.load(file, pkg, error)){
    meshesDone_.insert(asset);
    fail(asset, error);
    return false;
  }
  if (pkg.className != "StaticMesh")
    return false;
  importMesh(file, pkg);
  advance();
  return true;
}

bool Importer::model(const std::string& mesh, LevelModel& out, std::string& why){
  auto found = levelModels_.find(mesh);
  // a mesh that wasn't chosen comes with the level
  if (found == levelModels_.end() && importMeshOfLevel(mesh))
    found = levelModels_.find(mesh);
  if (found == levelModels_.end() && basicShape(mesh))
    found = levelModels_.find(mesh);
  if (found == levelModels_.end()){
    if (project_.fileOf(mesh, "").empty())
      why = "it is outside the project's content";
    else if (errors_.count(mesh))
      why = "it couldn't be imported";
    else
      why = "it isn't in the project";
    return false;
  }
  out = found->second;
  return true;
}

JsonValue Importer::material(const std::string& asset){
  std::unique_ptr<Material> m = makeMaterial(asset);
  // as Level::materialToJson writes it
  auto color = [](const Color& c, bool alpha, float a){
    JsonValue json = JsonValue::array();
    json.append(c.r);
    json.append(c.g);
    json.append(c.b);
    if (alpha)
      json.append(a);
    return json;
  };
  JsonValue json = JsonValue::object();
  json.set("name", m->getName());
  json.set("shading", "metallicRoughness");
  json.set("baseColor", color(m->getDiffuse(), true, m->getOpacity()));
  json.set("ambient", color(m->getAmbient(), false, 1));
  json.set("metallic", m->getMetallic());
  json.set("roughness", m->getRoughness());
  json.set("emissive", color(m->getEmissive(), false, 1));
  json.set("emissiveStrength", m->getEmissiveStrength());
  json.set("normalScale", m->getNormalScale());
  json.set("occlusionStrength", m->getOcclusionStrength());
  Material::AlphaMode mode = m->getAlphaMode();
  json.set("alphaMode", mode == Material::AlphaMode::Mask ? "mask" : mode == Material::AlphaMode::Blend ? "blend" : "opaque");
  if (mode == Material::AlphaMode::Mask)
    json.set("alphaCutoff", m->getAlphaCutoff());
  json.set("doubleSided", m->isDoubleSided());
  JsonValue textures = JsonValue::object();
  const std::pair<const char*, const std::shared_ptr<MaterialTexture>*> kinds[] = {
    {"baseColor", &m->getDiffuseTexture()}, {"metallicRoughness", &m->getMetallicRoughnessTexture()},
    {"normal", &m->getNormalTexture()}, {"occlusion", &m->getOcclusionTexture()}, {"emissive", &m->getEmissiveTexture()}};
  for (const auto& kind : kinds){
    if (!*kind.second)
      continue;
    for (const auto& entry : variants_){
      if (entry.second == *kind.second){
        textures.set(kind.first, assetFolder_ + variantFile(entry.first));
        break;
      }
    }
  }
  if (textures.size() > 0)
    json.set("textures", textures);
  return json;
}

void Importer::importLevel(const std::string& file){
  std::string asset = project_.assetOfFile(file);
  std::vector<uint8_t> data;
  Package package;
  if (!project_.read(file, data)){
    fail(asset, "can't be read");
    return;
  }
  if (!package.load(std::move(data), file)){
    fail(asset, package.getError());
    return;
  }
  JsonValue level;
  LevelReport levelReport;
  std::string error;
  if (!Unreal::importLevel(package, *this, options_, level, levelReport, error)){
    fail(asset, error);
    return;
  }
  for (const std::string& n : levelReport.notes)
    note(asset, n);
  std::string out = project_.fileOf(asset, ".json");
  levels_.push_back({target_ / utf8Path(out.substr(out.find("Content/") + 8)), level});
}

void Importer::written(const fs::path& file){
  std::error_code ec;
  fs::path rel = fs::relative(file, target_, ec);
  std::lock_guard<std::mutex> lock(writtenMutex_);
  report_.files.push_back(utf8String(ec ? file : rel));
}

bool Importer::run(const std::string& source, const std::string& target, std::string& error){
  if (!project_.open(source, error))
    return false;
  target_ = utf8Path(target);
  std::error_code ec;
  fs::create_directories(target_, ec);
  if (!fs::is_directory(target_, ec)){
    error = "can't make the folder " + target;
    return false;
  }
  target_ = fs::absolute(target_, ec);
  assetFolder_ = options_.assetFolder.empty() ? target : options_.assetFolder;
  std::replace(assetFolder_.begin(), assetFolder_.end(), '\\', '/');
  while (!assetFolder_.empty() && assetFolder_.back() == '/')
    assetFolder_.pop_back();
  if (!assetFolder_.empty())
    assetFolder_ += '/';

  // what is chosen: every package and level, or the selection's
  std::vector<std::string> packageFiles, levelFiles;
  if (options_.selection.empty()){
    packageFiles = project_.packages();
    levelFiles = project_.levels();
  }
  else{
    std::set<std::string> chosen;
    for (const std::string& asset : options_.selection){
      std::string file = project_.fileOf(asset, ".uasset");
      std::string present = file.empty() ? std::string() : project_.find(file);
      if (present.empty()){
        file = project_.fileOf(asset, ".umap");
        present = file.empty() ? std::string() : project_.find(file);
        if (present.empty())
          fail(asset, "isn't in the project");
        else
          levelFiles.push_back(present);
      }
      else
        chosen.insert(present);
    }
    packageFiles.assign(chosen.begin(), chosen.end());
    std::sort(levelFiles.begin(), levelFiles.end());
    levelFiles.erase(std::unique(levelFiles.begin(), levelFiles.end()), levelFiles.end());
  }

  // the report, also when the import is cancelled (stopped)
  bool modelsDone = false;
  auto finish = [&](bool stopped){
    // the materials are written in the models: counted once all models are
    report_.materials = modelsDone ? (int)materialsWritten_.size() : 0;
    for (const auto& entry : notes_){
      for (const std::string& text : entry.second)
        report_.notes.push_back(entry.first + ": " + text);
    }
    for (const auto& entry : errors_){
      for (const std::string& text : entry.second)
        report_.errors.push_back(entry.first + ": " + text);
    }
    std::sort(report_.files.begin(), report_.files.end());
    report_.cancelled = stopped;
    error.clear();
    return true;
  };
  // the static meshes (each package is read; the asset's class says what it is)
  begin("Reading the packages", packageFiles.size());
  for (const std::string& file : packageFiles){
    if (cancelled())
      return finish(true);
    LoadedPackage pkg;
    std::string loadError;
    if (!project_.load(file, pkg, loadError))
      fail(project_.assetOfFile(file), loadError);
    else if (pkg.className == "StaticMesh"){
      meshes_.push_back(file);
      importMesh(file, pkg);
    }
    else if (!options_.selection.empty())
      fail(project_.assetOfFile(file), "isn't a static mesh (" + pkg.className + ")");
    advance();
  }
  // each level, counting the models it brings (their number isn't known before)
  for (const std::string& file : levelFiles){
    if (cancelled())
      return finish(true);
    begin(("Reading the level " + nameOf(project_.assetOfFile(file)) + ", models brought").c_str(), 0);
    importLevel(file);
  }

  // the textures, in threads (reading the project is serialised in Project::read)
  std::vector<TextureVariant> todo;
  for (const auto& entry : variants_)
    todo.push_back(entry.first);
  begin("Writing the textures", todo.size());
  std::vector<std::string> textureErrors(todo.size());
  std::vector<char> textureDone(todo.size(), 0);
  std::atomic<size_t> next(0);
  auto work = [&](){
    for (size_t i = next++; i < todo.size() && !cancelled(); i = next++){
      std::string e;
      if (!writeTexture(todo[i], e))
        textureErrors[i] = e.empty() ? std::string("can't be written") : e;
      else
        written(target_ / utf8Path(variantFile(todo[i])));
      textureDone[i] = 1;
      advance();
    }
  };
  int threads = options_.threads > 0 ? options_.threads : (int)std::thread::hardware_concurrency();
#ifdef __EMSCRIPTEN__
  threads = 1;
#endif
  threads = (std::max)(1, (std::min)(threads, (int)todo.size()));
  std::vector<std::thread> pool;
  for (int i = 1; i < threads; ++i)
    pool.emplace_back(work);
  work();
  for (std::thread& t : pool)
    t.join();
  for (size_t i = 0; i < todo.size(); ++i){
    if (!textureDone[i])
      continue;
    if (!textureErrors[i].empty())
      fail(todo[i].texture, textureErrors[i]);
    else
      ++report_.textures;
  }
  if (cancelled())
    return finish(true);

  // the models
  ModelFile::SaveOptions saveOptions;
  saveOptions.referenceImageFiles = true;
  begin("Writing the models", pending_.size());
  for (Pending& p : pending_){
    if (cancelled())
      return finish(true);
    fs::create_directories(p.path.parent_path(), ec);
    std::string saveError;
    std::vector<std::string> warnings;
    if (!p.model->save(utf8String(p.path), saveOptions, &saveError, &warnings))
      fail(p.asset, saveError);
    else{
      for (const std::string& w : warnings)
        note(p.asset, w);
      ++report_.models;
      written(p.path);
      fs::path bin = p.path;
      bin.replace_extension(".bin");
      if (fs::exists(bin, ec))
        written(bin);
    }
    advance();
  }
  modelsDone = true;
  // the levels
  begin("Writing the levels", levels_.size());
  for (const auto& level : levels_){
    if (cancelled())
      return finish(true);
    fs::create_directories(level.first.parent_path(), ec);
    std::ofstream out(level.first, std::ios::binary);
    out << level.second.write(2);
    out.close();
    if (!out)
      fail(utf8String(level.first), "can't be written");
    else{
      ++report_.levels;
      written(level.first);
    }
    advance();
  }
  if (meshes_.empty() && levelFiles.empty() && options_.selection.empty())
    notes_[source].insert("has no static meshes and no levels");
  return finish(false);
}

bool importProject(const std::string& source, const std::string& target, const ImportOptions& options, ImportReport& report, std::string& error,
                   ImportProgress* progress){
  report = ImportReport();
  Importer importer(options, report, progress);
  return importer.run(source, target, error);
}

bool ProjectImporter::canImport(const std::string& source) const{
  fs::path path = utf8Path(source);
  std::error_code ec;
  if (fs::is_directory(path, ec)){
    // the project's folder: its .uproject or its Content folder at the top
    if (fs::is_directory(path / "Content", ec))
      return true;
    for (const auto& entry : fs::directory_iterator(path, ec)){
      if (entry.is_regular_file(ec) && lower(utf8String(entry.path().extension())) == ".uproject")
        return true;
    }
    return false;
  }
  std::string ext = lower(utf8String(path.extension()));
  if (ext == ".uproject")
    return fs::is_regular_file(path, ec);
  if (ext != ".zip")
    return false;
  // a zip: its list of entries says
  Project project;
  std::string error;
  return project.open(source, error);
}

bool ProjectImporter::scan(const std::string& source, ImportContents& contents, std::string& error, ImportProgress* progress){
  contents = ImportContents();
  Project project;
  if (!project.open(source, error))
    return false;
  contents.kind = "Unreal Engine 4 project";
  std::vector<std::string> packages = project.packages();
  if (progress)
    progress->begin("Reading the packages", packages.size());
  for (const std::string& file : packages){
    if (progress && progress->cancelled())
      break;
    LoadedPackage pkg;
    std::string loadError;
    std::string asset = project.assetOfFile(file);
    if (!project.load(file, pkg, loadError, false))
      contents.notes.push_back(asset + ": " + loadError);
    else if (pkg.className == "StaticMesh")
      contents.models.push_back(asset);
    else if (pkg.className == "Material" || pkg.className == "MaterialInstanceConstant")
      contents.materials.push_back(asset);
    else if (pkg.className.compare(0, 7, "Texture") == 0)
      contents.textures.push_back(asset);
    if (progress)
      progress->advance();
  }
  for (const std::string& file : project.levels())
    contents.levels.push_back(project.assetOfFile(file));
  error.clear();
  return true;
}

}
}
