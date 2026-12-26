// ModelFile::save: glTF 2.0 written with cgltf_write.

#include "modelfile.h"

#include <algorithm>
#include <cctype>
#include <cfloat>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <deque>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>

#define CGLTF_WRITE_IMPLEMENTATION
#include <cgltf_write.h>

#include "animation.h"
#include "model.h"
#include "skin.h"
#include "../image/image.h"
#include "../image/loader.h"
#include "../platform/assets.h"
#include "../renderer/material.h"
#include "../renderer/scenenode.h"
#include "../system/file.h"

namespace CGE{

namespace{

//! the engine's colours are sRGB; glTF's are linear
float srgbToLinear(float c){
  if (c <= 0.0f)
    return 0.0f;
  if (c >= 1.0f)
    return 1.0f;
  if (c <= 0.04045f)
    return c/12.92f;
  return powf((c+0.055f)/1.055f, 2.4f);
}

//! a string as the inside of a JSON string (cgltf_write writes strings as they are)
std::string jsonEscape(const std::string& text){
  std::string result;
  for (char c : text){
    unsigned char u = (unsigned char)c;
    if (c == '"' || c == '\\'){
      result += '\\';
      result += c;
    }
    else if (u < 0x20){
      char buf[8];
      snprintf(buf, sizeof(buf), "\\u%04x", u);
      result += buf;
    }
    else
      result += c;
  }
  return result;
}

//! a file name as a URI: characters other than letters, digits and -._~ percent-encoded
std::string uriEncode(const std::string& name){
  static const char* hex = "0123456789ABCDEF";
  std::string result;
  for (char c : name){
    unsigned char u = (unsigned char)c;
    if (isalnum(u) || c == '-' || c == '.' || c == '_' || c == '~')
      result += c;
    else{
      result += '%';
      result += hex[u >> 4];
      result += hex[u & 15];
    }
  }
  return result;
}

//! the MIME type of PNG and JPEG files; nullptr for other bytes
const char* imageMimeType(const std::vector<uint8>& bytes){
  static const uint8 png[] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  if (bytes.size() >= 8 && memcmp(bytes.data(), png, 8) == 0)
    return "image/png";
  if (bytes.size() >= 3 && bytes[0] == 0xFF && bytes[1] == 0xD8 && bytes[2] == 0xFF)
    return "image/jpeg";
  return nullptr;
}

bool writeFile(const std::string& path, const void* data, size_t size){
  std::ofstream out(std::filesystem::path((const char8_t*)path.c_str()), std::ios::binary);
  if (!out)
    return false;
  out.write((const char*)data, (std::streamsize)size);
  return (bool)out;
}

bool isIdentity(const Matrix& m){
  for (int i = 0; i < 16; ++i){
    if (m.at(i) != (i % 5 == 0 ? 1.0f : 0.0f))
      return false;
  }
  return true;
}

}

class GltfWriter{
public:
  GltfWriter(const ModelFile& model, const std::string& path, const ModelFile::SaveOptions& options) : mModel(model), mPath(path), mOptions(options){
    std::string ext = Filesystem::getExtension(path);
    for (char& c : ext)
      c = (char)tolower((unsigned char)c);
    mGlb = ext == "glb";
    std::filesystem::path fsPath((const char8_t*)path.c_str());
    std::u8string stem = fsPath.stem().u8string();
    mStem = std::string(stem.begin(), stem.end());
    std::u8string dir = fsPath.parent_path().u8string();
    mDir = std::string(dir.begin(), dir.end());
    if (!mDir.empty())
      mDir += '/';
    memset(&mData, 0, sizeof(mData));
  }

  bool write(std::string& error){
    std::string ext = Filesystem::getExtension(mPath);
    for (char& c : ext)
      c = (char)tolower((unsigned char)c);
    if (ext != "gltf" && ext != "glb"){
      error = "unknown file type (glTF and GLB are written)";
      return false;
    }
    collect();
    if (!mGlb && !writeImageFiles(error))
      return false;
    assemble();
    cgltf_options options;
    memset(&options, 0, sizeof(options));
    //the size first, with no buffer (a smaller buffer would be overrun)
    cgltf_size size = cgltf_write(&options, nullptr, 0, &mData);
    std::string json(size, '\0');
    cgltf_write(&options, &json[0], size, &mData);
    //without the terminating zero
    json.resize(strlen(json.c_str()));
    if (!mGlb){
      if (!mBin.empty() && !writeFile(mDir+mBinName, mBin.data(), mBin.size())){
        error = "cannot write "+mDir+mBinName;
        return false;
      }
      if (!writeFile(mPath, json.data(), json.size())){
        error = "cannot write "+mPath;
        return false;
      }
      return true;
    }
    //GLB: the header, the JSON chunk padded with spaces, the binary chunk padded with zeros
    while (json.size() % 4 != 0)
      json += ' ';
    std::vector<uint8> bin = mBin;
    while (bin.size() % 4 != 0)
      bin.push_back(0);
    std::vector<uint8> glb;
    auto u32 = [&glb](uint32_t v){
      for (int i = 0; i < 4; ++i)
        glb.push_back((uint8)(v >> (8*i)));
    };
    uint32_t total = 12+8+(uint32_t)json.size()+(bin.empty() ? 0 : 8+(uint32_t)bin.size());
    u32(0x46546C67);
    u32(2);
    u32(total);
    u32((uint32_t)json.size());
    u32(0x4E4F534A);
    glb.insert(glb.end(), json.begin(), json.end());
    if (!bin.empty()){
      u32((uint32_t)bin.size());
      u32(0x004E4942);
      glb.insert(glb.end(), bin.begin(), bin.end());
    }
    if (!writeFile(mPath, glb.data(), glb.size())){
      error = "cannot write "+mPath;
      return false;
    }
    return true;
  }

  const std::vector<std::string>& getWarnings() const {return mWarnings;}

private:
  struct View{
    size_t offset;
    size_t size;
  };
  struct Accessor{
    int view;
    cgltf_component_type component;
    cgltf_type type;
    size_t count;
    bool bounds;
    int components;
    float min[16];
    float max[16];
  };
  struct Primitive{
    int position = -1;
    int normal = -1;
    int texCoord = -1;
    int lightmapCoord = -1;
    int color = -1;
    int joints = -1;
    int weights = -1;
    int indices = -1;
    int material = -1;
  };
  struct MeshEntry{
    std::string name;
    std::vector<Primitive> primitives;
  };
  struct NodeEntry{
    std::string name;
    int mesh = -1;
    bool hasMatrix = false;
    float matrix[16];
    //! translation, rotation and scale instead of the matrix: an animated node (glTF allows no matrix there)
    bool hasTrs = false;
    NodePose pose;
    //! the skinned model, whose skin the node gets; nullptr: none
    const Model* skinned = nullptr;
    int skin = -1;
    std::vector<int> children;
  };
  struct SkinEntry{
    std::string name;
    std::vector<int> joints;
    int inverseBind = -1;
  };
  struct SamplerEntry{
    int input = -1;
    int output = -1;
    Interpolation interpolation = Interpolation::Linear;
  };
  struct ChannelEntry{
    int sampler = -1;
    int node = -1;
    AnimationPath path = AnimationPath::Translation;
  };
  struct AnimationEntry{
    std::string name;
    std::vector<SamplerEntry> samplers;
    std::vector<ChannelEntry> channels;
  };
  struct TextureEntry{
    //the texture, or nullptr for an image file a material names (Material::getDiffuseTexFile)
    const MaterialTexture* texture;
    std::string path;
    std::string name;
    std::vector<uint8> bytes;
    const char* mimeType = nullptr;
    std::string uri;
    int view = -1;
    bool ok = false;
    //! an image file referred to by its path (SaveOptions::referenceImageFiles), not written
    bool referenced = false;
  };
  struct TextureRef{
    int texture = -1;
    float scale = 1;
  };
  struct MaterialEntry{
    const Material* material;
    TextureRef base, metallicRoughness, normal, occlusion, emissive;
  };

  void warn(const std::string& message){
    if (mWarned.insert(message).second)
      mWarnings.push_back(message);
  }

  //! the bytes added to the binary buffer as a view of their own, aligned to 4 bytes
  int addView(const void* data, size_t size){
    while (mBin.size() % 4 != 0)
      mBin.push_back(0);
    View view = {mBin.size(), size};
    mBin.insert(mBin.end(), (const uint8*)data, (const uint8*)data+size);
    mViews.push_back(view);
    return (int)mViews.size()-1;
  }

  int addAccessor(const std::vector<float>& values, cgltf_type type, int components, bool bounds){
    Accessor acc;
    acc.view = addView(values.data(), values.size()*sizeof(float));
    acc.component = cgltf_component_type_r_32f;
    acc.type = type;
    acc.count = values.size()/components;
    acc.bounds = bounds;
    acc.components = components;
    if (bounds){
      for (int c = 0; c < components; ++c){
        acc.min[c] = FLT_MAX;
        acc.max[c] = -FLT_MAX;
      }
      for (size_t i = 0; i < acc.count; ++i){
        for (int c = 0; c < components; ++c){
          acc.min[c] = (std::min)(acc.min[c], values[components*i+c]);
          acc.max[c] = (std::max)(acc.max[c], values[components*i+c]);
        }
      }
    }
    mAccessors.push_back(acc);
    return (int)mAccessors.size()-1;
  }

  //! unsigned shorts, four per vertex (a skin's joints)
  int addJointAccessor(const std::vector<uint16_t>& values){
    Accessor acc;
    acc.view = addView(values.data(), values.size()*sizeof(uint16_t));
    acc.component = cgltf_component_type_r_16u;
    acc.type = cgltf_type_vec4;
    acc.count = values.size()/4;
    acc.bounds = false;
    acc.components = 4;
    mAccessors.push_back(acc);
    return (int)mAccessors.size()-1;
  }

  int addIndices(const std::vector<uint32_t>& indices, size_t vertexCount){
    Accessor acc;
    if (vertexCount <= 65535){
      std::vector<uint16_t> shorts(indices.begin(), indices.end());
      acc.view = addView(shorts.data(), shorts.size()*sizeof(uint16_t));
      acc.component = cgltf_component_type_r_16u;
    }
    else{
      acc.view = addView(indices.data(), indices.size()*sizeof(uint32_t));
      acc.component = cgltf_component_type_r_32u;
    }
    acc.type = cgltf_type_scalar;
    acc.count = indices.size();
    acc.bounds = false;
    acc.components = 1;
    mAccessors.push_back(acc);
    return (int)mAccessors.size()-1;
  }

  //! the textures by their image file, or by themselves for images in memory
  TextureRef texture(const std::shared_ptr<MaterialTexture>& tex, float scale = 1){
    TextureRef ref;
    ref.scale = scale;
    if (!tex)
      return ref;
    std::string key = tex->getPath().empty() ? "#"+std::to_string((uintptr_t)tex.get()) : tex->getPath();
    ref.texture = textureFor(key, tex.get(), tex->getPath(), tex->getName());
    return ref;
  }

  int textureFor(const std::string& key, const MaterialTexture* tex, const std::string& path, const std::string& name){
    auto found = mTextureIndex.find(key);
    if (found != mTextureIndex.end())
      return found->second;
    TextureEntry entry;
    entry.texture = tex;
    entry.path = path;
    entry.name = name;
    readImage(entry);
    int index = -1;
    if (entry.ok){
      mTextures.push_back(std::move(entry));
      index = (int)mTextures.size()-1;
    }
    mTextureIndex[key] = index;
    return index;
  }

  //! the image's file as it is if it's PNG or JPEG, otherwise the image as PNG
  void readImage(TextureEntry& entry){
    if (!mGlb && mOptions.referenceImageFiles && isReferable(entry.path)){
      std::string ext = Filesystem::getExtension(entry.path);
      for (char& c : ext)
        c = (char)tolower((unsigned char)c);
      entry.mimeType = ext == "png" ? "image/png" : "image/jpeg";
      entry.referenced = true;
      entry.ok = true;
      return;
    }
    std::vector<uint8> bytes;
    if (!entry.path.empty() && Assets::load(entry.path, bytes)){
      entry.mimeType = imageMimeType(bytes);
      if (entry.mimeType){
        entry.bytes = std::move(bytes);
        entry.ok = true;
        return;
      }
    }
    const Image* image = entry.texture ? entry.texture->getImage() : nullptr;
    std::unique_ptr<Image> decoded;
    if (!image && !bytes.empty()){
      decoded.reset(ImageLoader::load(bytes.data(), (unsigned)bytes.size(), ImageLoader::determineType(entry.path)));
      image = decoded.get();
    }
    if (image && image->encodePng(entry.bytes)){
      entry.mimeType = "image/png";
      entry.ok = true;
      return;
    }
    warn("texture "+entry.name+" is left out: its image is no longer in memory (it is on the render device) and not in a file");
  }

  int material(const Material* mat){
    auto found = mMaterialIndex.find(mat);
    if (found != mMaterialIndex.end())
      return found->second;
    MaterialEntry entry;
    entry.material = mat;
    entry.base = texture(mat->getDiffuseTexture());
    if (!mat->getDiffuseTexture() && !mat->getDiffuseTexFile().empty()){
      std::string path = MaterialTexture::normalizePath(mat->getDiffuseTexFile());
      std::string name = Filesystem::getFileComponent(path);
      entry.base.texture = textureFor(path, nullptr, path, name);
    }
    if (!mat->getOpacityTexFile().empty())
      warn("material "+mat->getName()+": the opacity texture is left out");
    if (mat->isMetallicRoughness()){
      entry.metallicRoughness = texture(mat->getMetallicRoughnessTexture());
      entry.normal = texture(mat->getNormalTexture(), mat->getNormalScale());
      entry.occlusion = texture(mat->getOcclusionTexture(), mat->getOcclusionStrength());
    }
    entry.emissive = texture(mat->getEmissiveTexture());
    mMaterials.push_back(entry);
    int index = (int)mMaterials.size()-1;
    mMaterialIndex[mat] = index;
    return index;
  }

  int mesh(Mesh* mesh){
    auto found = mMeshIndex.find(mesh);
    if (found != mMeshIndex.end())
      return found->second;
    MeshEntry entry;
    entry.name = mesh->getName();
    //one vertex per distinct corner (position, texture coordinates, normal), shared by the primitives
    std::map<Vec3i, uint32_t> distinct;
    std::vector<float> positions, normals, texCoords, colors, lightmapCoords, weights;
    std::vector<uint16_t> joints;
    bool skinned = mesh->isSkinned();
    bool hasTexCoords = mesh->getNumTexCoords() > 0;
    bool hasColors = mesh->getNumColors() > 0;
    bool hasLightmapCoords = mesh->hasLightmapCoords();
    std::vector<std::vector<uint32_t>> indices;
    for (const Mesh::SubMesh& sub : mesh->getSubMeshes()){
      indices.emplace_back();
      for (int t = sub.offset/3; t < (sub.offset+sub.count)/3; ++t){
        const Triangle* tri = mesh->getTriangleIndices(t);
        for (int k = 0; k < 3; ++k){
          Vec3i key(tri->data[k], hasTexCoords ? tri->texdata[k] : -1, mesh->getNumNormals() > 0 ? tri->normdata[k] : -1);
          auto it = distinct.find(key);
          if (it == distinct.end()){
            it = distinct.emplace(key, (uint32_t)(positions.size()/3)).first;
            Vec3f p = mesh->getVertex(key.x);
            positions.insert(positions.end(), {p.x, p.y, p.z});
            Vec3f n = mesh->getNumNormals() > 0 ? mesh->getStoredNormal(key.z) : mesh->getNormal(key.x);
            normals.insert(normals.end(), {n.x, n.y, n.z});
            if (hasTexCoords){
              Vec3f tc = key.y >= 0 && key.y < mesh->getNumTexCoords() ? mesh->getTexCoord(key.y) : Vec3f(0, 0, 0);
              texCoords.insert(texCoords.end(), {tc.x, tc.y});
            }
            if (hasColors){
              Vec4f c = key.x < mesh->getNumColors() ? mesh->getColor(key.x) : Vec4f(1, 1, 1, 1);
              colors.insert(colors.end(), {srgbToLinear(c.x), srgbToLinear(c.y), srgbToLinear(c.z), c.w});
            }
            if (hasLightmapCoords){
              Vec2f lc = key.x < mesh->getNumLightmapCoords() ? mesh->getLightmapCoord(key.x) : Vec2f(0, 0);
              lightmapCoords.insert(lightmapCoords.end(), {lc.x, lc.y});
            }
            if (skinned){
              Vec4f j = key.x < mesh->getNumSkinWeights() ? mesh->getJoints(key.x) : Vec4f(0, 0, 0, 0);
              Vec4f w = key.x < mesh->getNumSkinWeights() ? mesh->getWeights(key.x) : Vec4f(0, 0, 0, 0);
              for (int c = 0; c < 4; ++c){
                //a joint without weight is joint 0, as glTF asks
                joints.push_back(w.data[c] > 0 ? (uint16_t)(std::max)(0.0f, j.data[c]) : 0);
                weights.push_back(w.data[c] > 0 ? w.data[c] : 0.0f);
              }
            }
          }
          indices.back().push_back(it->second);
        }
      }
    }
    Primitive shared;
    if (!positions.empty()){
      shared.position = addAccessor(positions, cgltf_type_vec3, 3, true);
      shared.normal = addAccessor(normals, cgltf_type_vec3, 3, false);
      if (hasTexCoords)
        shared.texCoord = addAccessor(texCoords, cgltf_type_vec2, 2, false);
      if (hasColors)
        shared.color = addAccessor(colors, cgltf_type_vec4, 4, false);
      if (hasLightmapCoords){
        shared.lightmapCoord = addAccessor(lightmapCoords, cgltf_type_vec2, 2, false);
        //glTF's sets are numbered from 0 without gaps: without texture coordinates, the lightmap's are the first set too
        if (!hasTexCoords)
          shared.texCoord = shared.lightmapCoord;
      }
      if (skinned){
        shared.joints = addJointAccessor(joints);
        shared.weights = addAccessor(weights, cgltf_type_vec4, 4, false);
      }
    }
    size_t vertexCount = positions.size()/3;
    for (size_t s = 0; s < mesh->getSubMeshes().size(); ++s){
      if (indices[s].empty())
        continue;
      const Mesh::SubMesh& sub = mesh->getSubMeshes()[s];
      Primitive prim = shared;
      prim.indices = addIndices(indices[s], vertexCount);
      const Material* mat = sub.material >= 0 && sub.material < (int)mesh->getMaterials().size() ? mesh->getMaterials()[sub.material] : nullptr;
      prim.material = mat ? material(mat) : -1;
      entry.primitives.push_back(prim);
    }
    mMeshes.push_back(entry);
    int index = (int)mMeshes.size()-1;
    mMeshIndex[mesh] = index;
    return index;
  }

  int node(const SceneNode* sceneNode){
    NodeEntry entry;
    entry.name = sceneNode->getName();
    if (mAnimated.count(sceneNode)){
      entry.hasTrs = true;
      entry.pose = NodePose::fromMatrix(sceneNode->getTrafo());
    }
    else if (!isIdentity(sceneNode->getTrafo())){
      entry.hasMatrix = true;
      memcpy(entry.matrix, sceneNode->getTrafo().getData(), sizeof(entry.matrix));
    }
    if (sceneNode->getType() == SceneNode::MESH){
      const Model* model = static_cast<const Model*>(sceneNode);
      if (model->getMesh())
        entry.mesh = mesh(model->getMesh());
      for (Material* own : model->getOwnMaterials()){
        if (own){
          warn("node "+model->getName()+": its own materials (Model::setMaterial) are left out; the mesh's are written");
          break;
        }
      }
      if (model->getSkin())
        entry.skinned = model;
    }
    int index = (int)mNodes.size();
    mNodeIndex[sceneNode] = index;
    mNodes.push_back(entry);
    for (const SceneNode* child : sceneNode->getChildren()){
      int c = node(child);
      mNodes[index].children.push_back(c);
    }
    return index;
  }

  //! a skinned model's skin: its joints (nodes written) and inverse bind matrices; -1 if its joints aren't written
  int skin(const Model* model){
    const Skin* own = model->getSkin();
    auto found = mSkinIndex.find(own);
    if (found != mSkinIndex.end())
      return found->second;
    std::vector<SceneNode*> jointNodes;
    SkinEntry entry;
    entry.name = own->getName();
    bool complete = model->getJointNodes(jointNodes) && (int)jointNodes.size() == own->getNumJoints();
    for (size_t j = 0; complete && j < jointNodes.size(); ++j){
      auto node = mNodeIndex.find(jointNodes[j]);
      if (node == mNodeIndex.end())
        complete = false;
      else
        entry.joints.push_back(node->second);
    }
    int index = -1;
    if (!complete || entry.joints.empty())
      warn("node "+model->getName()+": its skin is left out (its joints aren't in the file's hierarchy)");
    else{
      std::vector<float> matrices;
      for (int j = 0; j < own->getNumJoints(); ++j){
        const float* m = own->getInverseBind(j).getData();
        matrices.insert(matrices.end(), m, m+16);
      }
      entry.inverseBind = addAccessor(matrices, cgltf_type_mat4, 16, false);
      mSkins.push_back(entry);
      index = (int)mSkins.size()-1;
    }
    mSkinIndex[own] = index;
    return index;
  }

  //! an animation's channels, each with a sampler of its own; channels whose node isn't written are left out
  void animation(const AnimationClip& clip){
    AnimationEntry entry;
    entry.name = clip.getName();
    for (const AnimationChannel& channel : clip.getChannels()){
      SceneNode* target = channel.findTarget(mModel.getRoot());
      auto node = target ? mNodeIndex.find(target) : mNodeIndex.end();
      if (node == mNodeIndex.end()){
        warn("animation "+clip.getName()+": a channel whose node isn't in the file's hierarchy is left out");
        continue;
      }
      SamplerEntry sampler;
      //the times need their bounds (glTF asks for them)
      sampler.input = addAccessor(channel.times, cgltf_type_scalar, 1, true);
      int components = (int)channel.components();
      sampler.output = addAccessor(channel.values, components == 4 ? cgltf_type_vec4 : cgltf_type_vec3, components, false);
      sampler.interpolation = channel.interpolation;
      ChannelEntry out;
      out.sampler = (int)entry.samplers.size();
      out.node = node->second;
      out.path = channel.path;
      entry.samplers.push_back(sampler);
      entry.channels.push_back(out);
    }
    if (entry.channels.empty()){
      warn("animation "+clip.getName()+" is left out: none of its channels can be written");
      return;
    }
    mAnimations.push_back(entry);
  }

  //! the model's content as entries, the binary buffer filled
  void collect(){
    //the materials and meshes in the file's order, then those only the nodes use
    for (const auto& mat : mModel.getMaterials())
      material(mat.get());
    for (const auto& m : mModel.getMeshes())
      mesh(m.get());
    const SceneNode* root = mModel.getRoot();
    //the nodes the animations move are written with translation, rotation and scale
    for (const AnimationClip& clip : mModel.getAnimations()){
      for (const AnimationChannel& channel : clip.getChannels()){
        SceneNode* target = channel.findTarget(mModel.getRoot());
        if (target)
          mAnimated.insert(target);
      }
    }
    if (root){
      //the root has no transformation of its own in a file; one that was moved is written as a node
      if (!isIdentity(root->getTrafo()) || !root->getName().empty())
        mSceneNodes.push_back(node(root));
      else{
        for (const SceneNode* child : root->getChildren())
          mSceneNodes.push_back(node(child));
      }
    }
    for (NodeEntry& entry : mNodes){
      if (entry.skinned)
        entry.skin = skin(entry.skinned);
    }
    for (const AnimationClip& clip : mModel.getAnimations())
      animation(clip);
    //GLB: the images in the binary buffer
    if (mGlb){
      for (TextureEntry& tex : mTextures)
        tex.view = addView(tex.bytes.data(), tex.bytes.size());
    }
    mBinName = mStem+".bin";
  }

  //! a PNG or JPEG file in the file system (an absolute path), which a .gltf can refer to
  static bool isReferable(const std::string& path){
    if (path.empty() || !Assets::isAbsolute(path))
      return false;
    std::string ext = Filesystem::getExtension(path);
    for (char& c : ext)
      c = (char)tolower((unsigned char)c);
    if (ext != "png" && ext != "jpg" && ext != "jpeg")
      return false;
    std::error_code ec;
    return std::filesystem::is_regular_file(std::filesystem::path((const char8_t*)path.c_str()), ec);
  }

  //! the image file's path relative to the model's folder, as a URI (each part percent-encoded)
  std::string relativeUri(const std::string& path) const{
    namespace fs = std::filesystem;
    std::error_code ec;
    // normal: absolute keeps a path's ".." on some systems
    fs::path dir = fs::absolute(fs::path((const char8_t*)(mDir.empty() ? std::string(".") : mDir).c_str()), ec).lexically_normal();
    fs::path file = fs::absolute(fs::path((const char8_t*)path.c_str()), ec).lexically_normal();
    fs::path rel = file.lexically_relative(dir);
    // another drive: no relative path, the absolute one as a file URI
    bool absolute = rel.empty();
    std::u8string text = (absolute ? file : rel).generic_u8string();
    std::string generic(text.begin(), text.end());
    std::string uri = absolute ? "file:///" : "";
    size_t start = 0;
    if (absolute && !generic.empty() && generic[0] == '/')
      start = 1;
    while (start <= generic.size()){
      size_t end = generic.find('/', start);
      if (end == std::string::npos)
        end = generic.size();
      std::string part = generic.substr(start, end - start);
      // a drive's colon stays as it is
      if (absolute && start == 0 && part.size() == 2 && part[1] == ':')
        uri += part;
      else
        uri += uriEncode(part);
      if (end < generic.size())
        uri += '/';
      start = end + 1;
    }
    return uri;
  }

  //! .gltf: the images as files next to it, named after their files or textures; referred image files by their paths
  bool writeImageFiles(std::string& error){
    std::set<std::string> used;
    used.insert(mBinName);
    for (TextureEntry& tex : mTextures){
      if (tex.referenced){
        tex.uri = relativeUri(tex.path);
        continue;
      }
      std::string name = tex.path.empty() ? tex.name : Filesystem::getFileComponent(tex.path);
      //without characters file systems don't allow
      for (char& c : name){
        if (c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' || c == '>' || c == '|' || (unsigned char)c < 0x20)
          c = '_';
      }
      std::string ext = strcmp(tex.mimeType, "image/png") == 0 ? ".png" : ".jpg";
      std::string base = name;
      size_t dot = name.find_last_of('.');
      if (dot != std::string::npos){
        std::string own = name.substr(dot);
        for (char& c : own)
          c = (char)tolower((unsigned char)c);
        if (own == ext || (ext == ".jpg" && own == ".jpeg")){
          ext = name.substr(dot);
          base = name.substr(0, dot);
        }
      }
      if (base.empty())
        base = "image";
      std::string file = base+ext;
      for (int n = 2; used.count(file) != 0; ++n)
        file = base+"_"+std::to_string(n)+ext;
      used.insert(file);
      if (!writeFile(mDir+file, tex.bytes.data(), tex.bytes.size())){
        error = "cannot write "+mDir+file;
        return false;
      }
      tex.uri = uriEncode(file);
    }
    return true;
  }

  char* str(const std::string& text){
    mStrings.push_back(text);
    return &mStrings.back()[0];
  }

  char* name(const std::string& text){
    return text.empty() ? nullptr : str(jsonEscape(text));
  }

  void textureView(cgltf_texture_view& view, const TextureRef& ref){
    if (ref.texture < 0)
      return;
    view.texture = &mGTextures[ref.texture];
    view.scale = ref.scale;
  }

  //! the entries as cgltf's structures, which point into each other's arrays
  void assemble(){
    mData.asset.version = str("2.0");
    mData.asset.generator = str("Captain's Game Engine");
    if (!mBin.empty()){
      mGBuffers.resize(1);
      memset(&mGBuffers[0], 0, sizeof(cgltf_buffer));
      mGBuffers[0].size = mBin.size();
      if (!mGlb)
        mGBuffers[0].uri = str(uriEncode(mBinName));
    }
    mGViews.resize(mViews.size());
    for (size_t i = 0; i < mViews.size(); ++i){
      cgltf_buffer_view& v = mGViews[i];
      memset(&v, 0, sizeof(v));
      v.buffer = &mGBuffers[0];
      v.offset = mViews[i].offset;
      v.size = mViews[i].size;
    }
    mGAccessors.resize(mAccessors.size());
    for (size_t i = 0; i < mAccessors.size(); ++i){
      const Accessor& a = mAccessors[i];
      cgltf_accessor& g = mGAccessors[i];
      memset(&g, 0, sizeof(g));
      g.buffer_view = &mGViews[a.view];
      g.component_type = a.component;
      g.type = a.type;
      g.count = a.count;
      if (a.bounds){
        g.has_min = g.has_max = true;
        memcpy(g.min, a.min, sizeof(float)*a.components);
        memcpy(g.max, a.max, sizeof(float)*a.components);
      }
    }
    mGImages.resize(mTextures.size());
    mGTextures.resize(mTextures.size());
    for (size_t i = 0; i < mTextures.size(); ++i){
      const TextureEntry& t = mTextures[i];
      cgltf_image& img = mGImages[i];
      memset(&img, 0, sizeof(img));
      img.name = name(t.name);
      if (mGlb){
        img.buffer_view = &mGViews[t.view];
        img.mime_type = str(t.mimeType);
      }
      else
        img.uri = str(t.uri);
      cgltf_texture& tex = mGTextures[i];
      memset(&tex, 0, sizeof(tex));
      tex.image = &img;
    }
    mGMaterials.resize(mMaterials.size());
    for (size_t i = 0; i < mMaterials.size(); ++i){
      const MaterialEntry& e = mMaterials[i];
      const Material* m = e.material;
      cgltf_material& g = mGMaterials[i];
      memset(&g, 0, sizeof(g));
      g.name = name(m->getName());
      g.has_pbr_metallic_roughness = true;
      cgltf_pbr_metallic_roughness& pbr = g.pbr_metallic_roughness;
      const Color& d = m->getDiffuse();
      pbr.base_color_factor[0] = srgbToLinear(d.r);
      pbr.base_color_factor[1] = srgbToLinear(d.g);
      pbr.base_color_factor[2] = srgbToLinear(d.b);
      pbr.base_color_factor[3] = m->getOpacity();
      if (m->isMetallicRoughness()){
        pbr.metallic_factor = m->getMetallic();
        pbr.roughness_factor = m->getRoughness();
        if (m->getDiffuseModel() == Material::DiffuseModel::Burley)
          g.extras.data = str("{\"diffuseModel\": \"burley\"}");
      }
      else{
        //a dielectric with the roughness whose Phong exponent is the shininess (the inverse of the reader's mapping)
        pbr.metallic_factor = 0;
        float shininess = (std::max)(m->getPower(), 1.0f);
        pbr.roughness_factor = (std::min)(sqrtf(sqrtf(2.0f/(4.0f*shininess+2.0f))), 1.0f);
      }
      textureView(pbr.base_color_texture, e.base);
      textureView(pbr.metallic_roughness_texture, e.metallicRoughness);
      textureView(g.normal_texture, e.normal);
      textureView(g.occlusion_texture, e.occlusion);
      textureView(g.emissive_texture, e.emissive);
      const Color& em = m->getEmissive();
      g.emissive_factor[0] = srgbToLinear(em.r);
      g.emissive_factor[1] = srgbToLinear(em.g);
      g.emissive_factor[2] = srgbToLinear(em.b);
      if (m->getEmissiveStrength() != 1.0f){
        g.has_emissive_strength = true;
        g.emissive_strength.emissive_strength = m->getEmissiveStrength();
      }
      switch (m->getAlphaMode()){
        case Material::AlphaMode::Mask:
          g.alpha_mode = cgltf_alpha_mode_mask;
          g.alpha_cutoff = m->getAlphaCutoff();
          break;
        case Material::AlphaMode::Opaque:
          g.alpha_mode = cgltf_alpha_mode_opaque;
          break;
        default:
          g.alpha_mode = m->isTransparent() ? cgltf_alpha_mode_blend : cgltf_alpha_mode_opaque;
          break;
      }
      g.double_sided = m->isDoubleSided();
    }
    size_t primitiveCount = 0;
    for (const MeshEntry& e : mMeshes)
      primitiveCount += e.primitives.size();
    mGPrimitives.resize(primitiveCount);
    const size_t kAttributes = 7;
    mGAttributes.resize(primitiveCount*kAttributes);
    mGMeshes.resize(mMeshes.size());
    size_t p = 0;
    for (size_t i = 0; i < mMeshes.size(); ++i){
      cgltf_mesh& g = mGMeshes[i];
      memset(&g, 0, sizeof(g));
      g.name = name(mMeshes[i].name);
      g.primitives = mMeshes[i].primitives.empty() ? nullptr : &mGPrimitives[p];
      g.primitives_count = mMeshes[i].primitives.size();
      for (const Primitive& prim : mMeshes[i].primitives){
        cgltf_primitive& gp = mGPrimitives[p];
        memset(&gp, 0, sizeof(gp));
        gp.type = cgltf_primitive_type_triangles;
        gp.indices = &mGAccessors[prim.indices];
        gp.material = prim.material >= 0 ? &mGMaterials[prim.material] : nullptr;
        gp.attributes = &mGAttributes[kAttributes*p];
        auto attribute = [&](const char* label, int accessor){
          if (accessor < 0)
            return;
          cgltf_attribute& attr = gp.attributes[gp.attributes_count++];
          memset(&attr, 0, sizeof(attr));
          attr.name = str(label);
          attr.data = &mGAccessors[accessor];
        };
        attribute("POSITION", prim.position);
        attribute("NORMAL", prim.normal);
        attribute("TEXCOORD_0", prim.texCoord);
        attribute("TEXCOORD_1", prim.lightmapCoord);
        attribute("COLOR_0", prim.color);
        attribute("JOINTS_0", prim.joints);
        attribute("WEIGHTS_0", prim.weights);
        ++p;
      }
    }
    size_t childCount = 0;
    for (const NodeEntry& e : mNodes)
      childCount += e.children.size();
    mGChildren.resize(childCount+mSceneNodes.size());
    mGNodes.resize(mNodes.size());
    size_t c = 0;
    for (size_t i = 0; i < mNodes.size(); ++i){
      const NodeEntry& e = mNodes[i];
      cgltf_node& g = mGNodes[i];
      memset(&g, 0, sizeof(g));
      g.name = name(e.name);
      g.mesh = e.mesh >= 0 ? &mGMeshes[e.mesh] : nullptr;
      if (e.hasMatrix){
        g.has_matrix = true;
        memcpy(g.matrix, e.matrix, sizeof(e.matrix));
      }
      if (e.hasTrs){
        g.has_translation = g.has_rotation = g.has_scale = true;
        const NodePose& pose = e.pose;
        float trs[10] = {pose.translation.x, pose.translation.y, pose.translation.z, pose.rotation.x, pose.rotation.y,
          pose.rotation.z, pose.rotation.w, pose.scale.x, pose.scale.y, pose.scale.z};
        memcpy(g.translation, trs, 3*sizeof(float));
        memcpy(g.rotation, trs+3, 4*sizeof(float));
        memcpy(g.scale, trs+7, 3*sizeof(float));
      }
      if (!e.children.empty()){
        g.children = &mGChildren[c];
        g.children_count = e.children.size();
        for (int child : e.children)
          mGChildren[c++] = &mGNodes[child];
      }
    }
    //the skins' joints after the children
    size_t jointCount = 0;
    for (const SkinEntry& e : mSkins)
      jointCount += e.joints.size();
    mGJoints.resize(jointCount);
    mGSkins.resize(mSkins.size());
    size_t j = 0;
    for (size_t i = 0; i < mSkins.size(); ++i){
      const SkinEntry& e = mSkins[i];
      cgltf_skin& g = mGSkins[i];
      memset(&g, 0, sizeof(g));
      g.name = name(e.name);
      g.inverse_bind_matrices = &mGAccessors[e.inverseBind];
      g.joints = &mGJoints[j];
      g.joints_count = e.joints.size();
      for (int joint : e.joints)
        mGJoints[j++] = &mGNodes[joint];
    }
    for (size_t i = 0; i < mNodes.size(); ++i){
      if (mNodes[i].skin >= 0)
        mGNodes[i].skin = &mGSkins[mNodes[i].skin];
    }
    size_t samplerCount = 0, channelCount = 0;
    for (const AnimationEntry& e : mAnimations){
      samplerCount += e.samplers.size();
      channelCount += e.channels.size();
    }
    mGSamplers.resize(samplerCount);
    mGChannels.resize(channelCount);
    mGAnimations.resize(mAnimations.size());
    size_t s = 0, ch = 0;
    for (size_t i = 0; i < mAnimations.size(); ++i){
      const AnimationEntry& e = mAnimations[i];
      cgltf_animation& g = mGAnimations[i];
      memset(&g, 0, sizeof(g));
      g.name = name(e.name);
      g.samplers = &mGSamplers[s];
      g.samplers_count = e.samplers.size();
      for (const SamplerEntry& sampler : e.samplers){
        cgltf_animation_sampler& gs = mGSamplers[s++];
        memset(&gs, 0, sizeof(gs));
        gs.input = &mGAccessors[sampler.input];
        gs.output = &mGAccessors[sampler.output];
        gs.interpolation = sampler.interpolation == Interpolation::Step ? cgltf_interpolation_type_step :
          sampler.interpolation == Interpolation::CubicSpline ? cgltf_interpolation_type_cubic_spline : cgltf_interpolation_type_linear;
      }
      g.channels = &mGChannels[ch];
      g.channels_count = e.channels.size();
      for (const ChannelEntry& channel : e.channels){
        cgltf_animation_channel& gc = mGChannels[ch++];
        memset(&gc, 0, sizeof(gc));
        gc.sampler = &g.samplers[channel.sampler];
        gc.target_node = &mGNodes[channel.node];
        gc.target_path = channel.path == AnimationPath::Rotation ? cgltf_animation_path_type_rotation :
          channel.path == AnimationPath::Scale ? cgltf_animation_path_type_scale : cgltf_animation_path_type_translation;
      }
    }
    mGScenes.resize(1);
    cgltf_scene& scene = mGScenes[0];
    memset(&scene, 0, sizeof(scene));
    if (!mSceneNodes.empty()){
      scene.nodes = &mGChildren[c];
      scene.nodes_count = mSceneNodes.size();
      for (int n : mSceneNodes)
        mGChildren[c++] = &mGNodes[n];
    }
    mData.buffers = mGBuffers.data();
    mData.buffers_count = mGBuffers.size();
    mData.buffer_views = mGViews.data();
    mData.buffer_views_count = mGViews.size();
    mData.accessors = mGAccessors.data();
    mData.accessors_count = mGAccessors.size();
    mData.images = mGImages.data();
    mData.images_count = mGImages.size();
    mData.textures = mGTextures.data();
    mData.textures_count = mGTextures.size();
    mData.materials = mGMaterials.data();
    mData.materials_count = mGMaterials.size();
    mData.meshes = mGMeshes.data();
    mData.meshes_count = mGMeshes.size();
    mData.nodes = mGNodes.data();
    mData.nodes_count = mGNodes.size();
    mData.skins = mGSkins.data();
    mData.skins_count = mGSkins.size();
    mData.animations = mGAnimations.data();
    mData.animations_count = mGAnimations.size();
    mData.scenes = mGScenes.data();
    mData.scenes_count = mGScenes.size();
    mData.scene = &mGScenes[0];
  }

  const ModelFile& mModel;
  std::string mPath;
  std::string mDir;
  std::string mStem;
  std::string mBinName;
  bool mGlb;
  ModelFile::SaveOptions mOptions;
  std::vector<std::string> mWarnings;
  std::set<std::string> mWarned;
  //the entries
  std::vector<uint8> mBin;
  std::vector<View> mViews;
  std::vector<Accessor> mAccessors;
  std::vector<MeshEntry> mMeshes;
  std::map<const Mesh*, int> mMeshIndex;
  std::vector<MaterialEntry> mMaterials;
  std::map<const Material*, int> mMaterialIndex;
  std::vector<TextureEntry> mTextures;
  std::map<std::string, int> mTextureIndex;
  std::vector<NodeEntry> mNodes;
  std::map<const SceneNode*, int> mNodeIndex;
  std::set<const SceneNode*> mAnimated;
  std::vector<int> mSceneNodes;
  std::vector<SkinEntry> mSkins;
  std::map<const Skin*, int> mSkinIndex;
  std::vector<AnimationEntry> mAnimations;
  //cgltf's structures
  std::deque<std::string> mStrings;
  cgltf_data mData;
  std::vector<cgltf_buffer> mGBuffers;
  std::vector<cgltf_buffer_view> mGViews;
  std::vector<cgltf_accessor> mGAccessors;
  std::vector<cgltf_image> mGImages;
  std::vector<cgltf_texture> mGTextures;
  std::vector<cgltf_material> mGMaterials;
  std::vector<cgltf_attribute> mGAttributes;
  std::vector<cgltf_primitive> mGPrimitives;
  std::vector<cgltf_mesh> mGMeshes;
  std::vector<cgltf_node*> mGChildren;
  std::vector<cgltf_node> mGNodes;
  std::vector<cgltf_node*> mGJoints;
  std::vector<cgltf_skin> mGSkins;
  std::vector<cgltf_animation_sampler> mGSamplers;
  std::vector<cgltf_animation_channel> mGChannels;
  std::vector<cgltf_animation> mGAnimations;
  std::vector<cgltf_scene> mGScenes;
};

bool ModelFile::save(const std::string& path, std::string* error, std::vector<std::string>* warnings) const{
  return save(path, SaveOptions(), error, warnings);
}

bool ModelFile::save(const std::string& path, const SaveOptions& options, std::string* error, std::vector<std::string>* warnings) const{
  GltfWriter writer(*this, path, options);
  std::string message;
  bool ok = writer.write(message);
  if (error)
    *error = message;
  if (warnings)
    *warnings = writer.getWarnings();
  return ok;
}

}
