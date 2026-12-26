// Model files: glTF 2.0 read with cgltf, binary FBX (fbxfile.cpp), and the formats Mesh reads.

#include "modelfile.h"

#include <cfloat>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <algorithm>
#include <map>
#include <set>

#define CGLTF_IMPLEMENTATION
#include <cgltf.h>

#include "fbxfile.h"
#include "model.h"
#include "../image/image.h"
#include "../image/loader.h"
#include "../io/Tracing.h"
#include "../io/json.h"
#include "../platform/assets.h"
#include "../renderer/drawcontext.h"
#include "../renderer/material.h"
#include "../renderer/scenenode.h"
#include "../system/file.h"

TR_CHANNEL(CGE_ModelFile);

namespace CGE{

namespace{

//! glTF's colours are linear; the engine's (like the textures') are sRGB
float linearToSrgb(float c){
  if (c <= 0.0f)
    return 0.0f;
  if (c >= 1.0f)
    return 1.0f;
  if (c <= 0.0031308f)
    return 12.92f*c;
  return 1.055f*powf(c, 1.0f/2.4f) - 0.055f;
}

//! the extensions the reader handles (the specular-glossiness material as far as its diffuse part)
bool isSupported(const char* name){
  return strcmp(name, "KHR_mesh_quantization") == 0 || strcmp(name, "KHR_materials_pbrSpecularGlossiness") == 0 ||
    strcmp(name, "KHR_materials_emissive_strength") == 0;
}

//! the extensions without which the meshes can't be read (compressed geometry)
/*! Files that require other extensions are read without them: they change
    how things look (materials, lights, texture formats), which the engine's
    mapping of the materials only approximates anyway. */
bool isNeeded(const char* name){
  return strcmp(name, "KHR_draco_mesh_compression") == 0 || strcmp(name, "KHR_meshopt_compression") == 0 ||
    strcmp(name, "EXT_meshopt_compression") == 0;
}

//! files for cgltf (the external buffers) are read as assets
cgltf_result readAsset(const cgltf_memory_options* memory, const cgltf_file_options* file, const char* path,
  cgltf_size* size, void** data){
  std::vector<uint8> bytes;
  if (!Assets::load(path, bytes))
    return cgltf_result_file_not_found;
  if (*size != 0 && bytes.size() < *size)
    return cgltf_result_data_too_short;
  void* copy = malloc(bytes.empty() ? 1 : bytes.size());
  if (!copy)
    return cgltf_result_out_of_memory;
  if (!bytes.empty())
    memcpy(copy, bytes.data(), bytes.size());
  *size = bytes.size();
  *data = copy;
  return cgltf_result_success;
}

void releaseAsset(const cgltf_memory_options* memory, const cgltf_file_options* file, void* data){
  free(data);
}

const char* resultText(cgltf_result result){
  switch (result){
    case cgltf_result_success: return "success";
    case cgltf_result_data_too_short: return "the data is too short";
    case cgltf_result_unknown_format: return "unknown format";
    case cgltf_result_invalid_json: return "invalid JSON";
    case cgltf_result_invalid_gltf: return "invalid glTF";
    case cgltf_result_invalid_options: return "invalid options";
    case cgltf_result_file_not_found: return "a file was not found";
    case cgltf_result_io_error: return "a file could not be read";
    case cgltf_result_out_of_memory: return "out of memory";
    case cgltf_result_legacy_gltf: return "glTF 1.0 is not supported";
    default: return "unknown error";
  }
}

//! the image type from the first bytes (glTF's images are PNG or JPEG)
ImageLoader::Type imageType(const uint8* data, size_t size){
  if (size >= 4 && data[0] == 0x89 && data[1] == 'P' && data[2] == 'N' && data[3] == 'G')
    return ImageLoader::PNG;
  if (size >= 3 && data[0] == 0xFF && data[1] == 0xD8 && data[2] == 0xFF)
    return ImageLoader::JPG;
  return ImageLoader::UNKNOWN;
}

}

//! reads a glTF file into a ModelFile
class GltfReader{
public:
  GltfReader(ModelFile& model, const std::string& path) : mModel(model), mPath(path), mData(nullptr){
    memset(&mOptions, 0, sizeof(mOptions));
    mOptions.file.read = readAsset;
    mOptions.file.release = releaseAsset;
  }

  ~GltfReader(){
    if (mData)
      cgltf_free(mData);
  }

  //! bytes: the file's, if they are read already (else they are loaded from the path)
  bool read(std::string& error, std::vector<uint8>* preloaded = nullptr){
    if (preloaded)
      mBytes.swap(*preloaded);
    else if (!Assets::load(mPath, mBytes)){
      error = "file not found";
      return false;
    }
    //the data of a .glb stays in mBytes, which outlives mData
    cgltf_result result = cgltf_parse(&mOptions, mBytes.data(), mBytes.size(), &mData);
    if (result == cgltf_result_success)
      result = cgltf_load_buffers(&mOptions, mData, mPath.c_str());
    if (result != cgltf_result_success){
      error = resultText(result);
      return false;
    }
    //e.g. indices past the vertices, accessors past their buffers
    result = cgltf_validate(mData);
    if (result != cgltf_result_success){
      error = std::string("invalid glTF: ")+resultText(result);
      return false;
    }
    for (cgltf_size i = 0; i < mData->extensions_required_count; ++i){
      const char* name = mData->extensions_required[i];
      if (isNeeded(name)){
        error = std::string("the extension ")+name+" is required, which is not supported";
        return false;
      }
    }
    for (cgltf_size i = 0; i < mData->extensions_used_count; ++i){
      const char* name = mData->extensions_used[i];
      if (!isSupported(name))
        warn(std::string("the extension ")+name+" is left out");
    }
    if (mData->cameras_count > 0)
      warn("cameras are left out");

    for (cgltf_size i = 0; i < mData->meshes_count; ++i)
      mModel.mMeshes.push_back(readMesh(mData->meshes[i]));

    mModel.mRoot.reset(new SceneNode(SceneNode::GROUP));
    const cgltf_scene* scene = mData->scene;
    if (!scene && mData->scenes_count > 0)
      scene = &mData->scenes[0];
    if (scene){
      for (cgltf_size i = 0; i < scene->nodes_count; ++i)
        mModel.mRoot->addChild(readNode(scene->nodes[i]));
    }
    else{
      //no scene: the nodes without a parent
      for (cgltf_size i = 0; i < mData->nodes_count; ++i){
        if (!mData->nodes[i].parent)
          mModel.mRoot->addChild(readNode(&mData->nodes[i]));
      }
    }
    readSkins();
    for (cgltf_size i = 0; i < mData->animations_count; ++i)
      mModel.mAnimations.push_back(readAnimation(mData->animations[i]));
    return true;
  }

private:
  //! a message once per file
  void warn(const std::string& message){
    TR_USE(CGE_ModelFile);
    if (mWarned.insert(message).second){
      TR_WARN("%s: %s", mPath.c_str(), message.c_str());
      mModel.mWarnings.push_back(message);
    }
  }

  //! cgltf keeps a string's JSON escapes (\" \\ ä ...)
  static std::string unescaped(const char* text){
    std::string result = text;
    result.resize(cgltf_decode_string(&result[0]));
    return result;
  }

  std::string nameOf(const char* name, const char* kind, size_t index){
    if (name && name[0])
      return unescaped(name);
    return std::string(kind)+" "+std::to_string(index);
  }

  //! the floats of an accessor, components per element; empty if it can't be read
  std::vector<float> unpack(const cgltf_accessor* accessor, size_t components){
    std::vector<float> values;
    if (cgltf_num_components(accessor->type) != components)
      return values;
    values.resize(accessor->count*components);
    if (cgltf_accessor_unpack_floats(accessor, values.data(), values.size()) != values.size())
      values.clear();
    return values;
  }

  const cgltf_accessor* attribute(const cgltf_primitive& prim, cgltf_attribute_type type, int index = 0){
    for (cgltf_size i = 0; i < prim.attributes_count; ++i){
      if (prim.attributes[i].type == type && prim.attributes[i].index == index)
        return prim.attributes[i].data;
    }
    return nullptr;
  }

  //! the image as a texture source shared by the materials, or nullptr if it can't be read
  std::shared_ptr<MaterialTexture> texture(const cgltf_texture* tex){
    const cgltf_image* image = tex->image;
    if (!image){
      warn("texture "+nameOf(tex->name, "texture", tex-mData->textures)+" has no image in PNG or JPEG (KTX2 and WebP are not supported)");
      return nullptr;
    }
    size_t index = image-mData->images;
    auto found = mImages.find(index);
    if (found != mImages.end())
      return found->second;
    std::shared_ptr<MaterialTexture> result;
    std::string name = nameOf(image->name ? image->name : image->uri, "image", index);
    if (name.compare(0, 5, "data:") == 0)
      name = nameOf(nullptr, "image", index);
    std::vector<uint8> bytes;
    const uint8* data = nullptr;
    size_t size = 0;
    std::string assetPath;
    if (image->buffer_view){
      const cgltf_buffer_view* view = image->buffer_view;
      if (view->buffer->data && view->offset+view->size <= view->buffer->size){
        data = (const uint8*)view->buffer->data+view->offset;
        size = view->size;
      }
    }
    else if (image->uri && strncmp(image->uri, "data:", 5) == 0){
      const char* comma = strchr(image->uri, ',');
      if (comma && comma-image->uri >= 7 && strncmp(comma-7, ";base64", 7) == 0){
        const char* base64 = comma+1;
        size_t length = strlen(base64);
        size_t padding = 0;
        while (padding < 2 && length > padding && base64[length-1-padding] == '=')
          ++padding;
        size = length*3/4-padding;
        void* decoded = nullptr;
        if (size > 0 && cgltf_load_buffer_base64(&mOptions, size, base64, &decoded) == cgltf_result_success){
          bytes.assign((uint8*)decoded, (uint8*)decoded+size);
          free(decoded);
          data = bytes.data();
        }
      }
    }
    else if (image->uri){
      std::string uri = unescaped(image->uri);
      cgltf_decode_uri(&uri[0]);
      uri.resize(strlen(uri.c_str()));
      std::string dir = mPath.substr(0, mPath.find_last_of("/\\")+1);
      //an image file: shared with the other model files that use it
      assetPath = dir+uri;
      result = MaterialTexture::findShared(assetPath);
      if (result){
        mImages[index] = result;
        return result;
      }
      if (Assets::load(assetPath, bytes)){
        data = bytes.data();
        size = bytes.size();
      }
      else
        warn("image "+name+" was not found");
    }
    if (data){
      ImageLoader::Type type = imageType(data, size);
      std::unique_ptr<Image> decoded;
      if (type != ImageLoader::UNKNOWN)
        decoded.reset(ImageLoader::load((void*)data, (unsigned)size, type));
      if (decoded && decoded->getWidth() > 0 && decoded->getHeight() > 0){
        if (!assetPath.empty())
          result = MaterialTexture::addShared(assetPath, std::move(decoded));
        else
          result = std::make_shared<MaterialTexture>(std::move(decoded), mPath+": "+name);
      }
      else
        warn("image "+name+" could not be decoded (PNG and JPEG are supported)");
    }
    mImages[index] = result;
    return result;
  }

  //! a material's texture, or nullptr if it has none or it can't be read
  std::shared_ptr<MaterialTexture> texture(const cgltf_texture_view& view, const std::string& material, const char* kind){
    if (!view.texture)
      return nullptr;
    if (view.texcoord != 0){
      warn("material "+material+": the "+kind+" texture uses texture coordinates "+std::to_string(view.texcoord)+"; textures use only the first (the second are the lightmap's)");
      return nullptr;
    }
    return texture(view.texture);
  }

  //! the material (nullptr: glTF's default material)
  Material* readMaterial(const cgltf_material* mat){
    Material* result = new Material(mat ? nameOf(mat->name, "material", mat-mData->materials) : "default");
    float base[4] = {1, 1, 1, 1};
    float metallic = 1;
    float roughness = 1;
    const cgltf_texture_view* baseTexture = nullptr;
    if (mat && mat->has_pbr_metallic_roughness){
      memcpy(base, mat->pbr_metallic_roughness.base_color_factor, sizeof(base));
      metallic = mat->pbr_metallic_roughness.metallic_factor;
      roughness = mat->pbr_metallic_roughness.roughness_factor;
      baseTexture = &mat->pbr_metallic_roughness.base_color_texture;
    }
    else if (mat && mat->has_pbr_specular_glossiness){
      memcpy(base, mat->pbr_specular_glossiness.diffuse_factor, sizeof(base));
      metallic = 0;
      roughness = 1-mat->pbr_specular_glossiness.glossiness_factor;
      baseTexture = &mat->pbr_specular_glossiness.diffuse_texture;
    }
    Color diffuse(linearToSrgb(base[0]), linearToSrgb(base[1]), linearToSrgb(base[2]), 1);
    result->setDiffuse(diffuse);
    result->setOpacity(base[3]);
    //a little light from all sides, so that the sides away from the lights aren't black
    result->setAmbient(Color(0.2f, 0.2f, 0.2f, 1));
    //the specular colour of metals is their colour, that of other materials 4% grey
    Color specular;
    float dielectric = linearToSrgb(0.04f);
    specular.r = dielectric+(diffuse.r-dielectric)*metallic;
    specular.g = dielectric+(diffuse.g-dielectric)*metallic;
    specular.b = dielectric+(diffuse.b-dielectric)*metallic;
    result->setSpecular(specular);
    //the roughness as a Phong exponent: Blinn-Phong's equivalent of GGX's
    //alpha = roughness^2 (2/alpha^2 - 2), a quarter of it for Phong
    float alpha = roughness*roughness;
    float shininess = alpha > 0.001f ? (2.0f/(alpha*alpha)-2.0f)/4.0f : 128.0f;
    if (shininess < 1.0f)
      shininess = 1.0f;
    if (shininess > 128.0f)
      shininess = 128.0f;
    result->setPower(shininess);
    if (mat){
      switch (mat->alpha_mode){
        case cgltf_alpha_mode_mask:
          result->setAlphaMode(Material::AlphaMode::Mask);
          result->setAlphaCutoff(mat->alpha_cutoff);
          break;
        case cgltf_alpha_mode_blend:
          result->setAlphaMode(Material::AlphaMode::Blend);
          break;
        default:
          result->setAlphaMode(Material::AlphaMode::Opaque);
          break;
      }
      result->setDoubleSided(mat->double_sided != 0);
    }
    else
      result->setAlphaMode(Material::AlphaMode::Opaque);
    if (baseTexture)
      result->setDiffuseTexture(texture(*baseTexture, result->getName(), "base colour"));
    //the metallic-roughness material itself, for the Pbr shader
    result->setShading(Material::Shading::MetallicRoughness);
    result->setMetallic(metallic);
    result->setRoughness(roughness);
    if (mat){
      JsonValue extras;
      if (mat->extras.data && JsonValue::parse(mat->extras.data, extras) && extras["diffuseModel"].getString() == "burley")
        result->setDiffuseModel(Material::DiffuseModel::Burley);
      if (mat->has_pbr_metallic_roughness)
        result->setMetallicRoughnessTexture(texture(mat->pbr_metallic_roughness.metallic_roughness_texture, result->getName(), "metallic-roughness"));
      result->setNormalTexture(texture(mat->normal_texture, result->getName(), "normal"));
      if (mat->normal_texture.texture)
        result->setNormalScale(mat->normal_texture.scale);
      result->setOcclusionTexture(texture(mat->occlusion_texture, result->getName(), "occlusion"));
      if (mat->occlusion_texture.texture)
        result->setOcclusionStrength(mat->occlusion_texture.scale);
      const float* e = mat->emissive_factor;
      result->setEmissive(Color(linearToSrgb(e[0]), linearToSrgb(e[1]), linearToSrgb(e[2]), 1));
      if (mat->has_emissive_strength)
        result->setEmissiveStrength(mat->emissive_strength.emissive_strength);
      result->setEmissiveTexture(texture(mat->emissive_texture, result->getName(), "emissive"));
    }
    return result;
  }

  //! the triangles' indices of a primitive, or false if it has none
  bool triangles(const cgltf_primitive& prim, size_t count, std::vector<uint32_t>& result){
    std::vector<uint32_t> indices;
    if (prim.indices){
      indices.resize(prim.indices->count);
      if (cgltf_accessor_unpack_indices(prim.indices, indices.data(), sizeof(uint32_t), indices.size()) != indices.size())
        return false;
    }
    else{
      indices.resize(count);
      for (size_t i = 0; i < count; ++i)
        indices[i] = (uint32_t)i;
    }
    for (uint32_t index : indices){
      if (index >= count)
        return false;
    }
    result.clear();
    switch (prim.type){
      case cgltf_primitive_type_triangles:
        for (size_t i = 0; i+2 < indices.size(); i += 3)
          result.insert(result.end(), {indices[i], indices[i+1], indices[i+2]});
        break;
      case cgltf_primitive_type_triangle_strip:
        //every other triangle turned, so that all face the same way
        for (size_t i = 0; i+2 < indices.size(); ++i){
          if (i%2 == 0)
            result.insert(result.end(), {indices[i], indices[i+1], indices[i+2]});
          else
            result.insert(result.end(), {indices[i+1], indices[i], indices[i+2]});
        }
        break;
      case cgltf_primitive_type_triangle_fan:
        for (size_t i = 1; i+1 < indices.size(); ++i)
          result.insert(result.end(), {indices[i], indices[i+1], indices[0]});
        break;
      default:
        return false;
    }
    return true;
  }

  //! the joints and weights of a primitive's vertices, four each: the strongest four, normalised; false if it has none
  bool skinWeights(const cgltf_primitive& prim, size_t count, const std::string& mesh, std::vector<float>& joints,
    std::vector<float>& weights){
    joints.assign(count*4, 0.0f);
    weights.assign(count*4, 0.0f);
    //JOINTS_0 and WEIGHTS_0, JOINTS_1 and WEIGHTS_1, ...: all influences, by vertex
    std::vector<std::vector<std::pair<float, float>>> influences(count);
    int sets = 0;
    for (int set = 0; ; ++set){
      const cgltf_accessor* jointAcc = attribute(prim, cgltf_attribute_type_joints, set);
      const cgltf_accessor* weightAcc = attribute(prim, cgltf_attribute_type_weights, set);
      if (!jointAcc || !weightAcc)
        break;
      std::vector<float> j = unpack(jointAcc, 4);
      std::vector<float> w = unpack(weightAcc, 4);
      if (j.size() != count*4 || w.size() != count*4){
        warn("mesh "+mesh+": joints or weights that can't be read are left out");
        break;
      }
      for (size_t v = 0; v < count; ++v){
        for (int k = 0; k < 4; ++k){
          if (w[4*v+k] > 0)
            influences[v].push_back(std::make_pair(w[4*v+k], j[4*v+k]));
        }
      }
      ++sets;
    }
    if (sets == 0)
      return false;
    if (sets > 1)
      warn("mesh "+mesh+": vertices with more than four joints follow their strongest four");
    bool unweighted = false;
    for (size_t v = 0; v < count; ++v){
      std::vector<std::pair<float, float>>& list = influences[v];
      std::stable_sort(list.begin(), list.end(), [](const std::pair<float, float>& a, const std::pair<float, float>& b){
        return a.first > b.first;
      });
      if (list.size() > 4)
        list.resize(4);
      float total = 0;
      for (const auto& influence : list)
        total += influence.first;
      if (total <= 0){
        unweighted = true;
        continue;
      }
      for (size_t k = 0; k < list.size(); ++k){
        weights[4*v+k] = list[k].first/total;
        joints[4*v+k] = list[k].second;
      }
    }
    if (unweighted)
      warn("mesh "+mesh+": vertices without weights follow no joint");
    return true;
  }

  std::unique_ptr<Mesh> readMesh(const cgltf_mesh& gmesh){
    std::unique_ptr<Mesh> mesh(new Mesh());
    std::string name = nameOf(gmesh.name, "mesh", &gmesh-mData->meshes);
    mesh->setName(name);
    mesh->setFilename(mPath);
    //texture coordinates, colours and joints for all primitives if one has them
    bool hasTexCoords = false;
    bool hasColors = false;
    bool hasJoints = false;
    bool hasLightmapCoords = false;
    for (cgltf_size p = 0; p < gmesh.primitives_count; ++p){
      hasTexCoords |= attribute(gmesh.primitives[p], cgltf_attribute_type_texcoord) != nullptr;
      hasLightmapCoords |= attribute(gmesh.primitives[p], cgltf_attribute_type_texcoord, 1) != nullptr;
      hasColors |= attribute(gmesh.primitives[p], cgltf_attribute_type_color) != nullptr;
      hasJoints |= attribute(gmesh.primitives[p], cgltf_attribute_type_joints) != nullptr &&
        attribute(gmesh.primitives[p], cgltf_attribute_type_weights) != nullptr;
    }
    int maxJoint = -1;
    std::map<const cgltf_material*, int> materials;
    int noTexCoord = -1;
    for (cgltf_size p = 0; p < gmesh.primitives_count; ++p){
      const cgltf_primitive& prim = gmesh.primitives[p];
      if (prim.type != cgltf_primitive_type_triangles && prim.type != cgltf_primitive_type_triangle_strip &&
        prim.type != cgltf_primitive_type_triangle_fan){
        warn("mesh "+name+": points and lines are left out");
        continue;
      }
      if (prim.targets_count > 0)
        warn("morph targets are left out");
      const cgltf_accessor* positionAcc = attribute(prim, cgltf_attribute_type_position);
      std::vector<float> positions;
      if (positionAcc)
        positions = unpack(positionAcc, 3);
      std::vector<uint32_t> tris;
      size_t count = positions.size()/3;
      if (positions.empty() || !triangles(prim, count, tris)){
        warn("mesh "+name+": a primitive without readable positions or indices is left out");
        continue;
      }
      std::vector<float> normals, texCoords, colors, lightmapCoords;
      int colorComponents = 4;
      if (const cgltf_accessor* acc = attribute(prim, cgltf_attribute_type_normal))
        normals = unpack(acc, 3);
      if (const cgltf_accessor* acc = attribute(prim, cgltf_attribute_type_texcoord))
        texCoords = unpack(acc, 2);
      //the second set is the lightmap's
      if (const cgltf_accessor* acc = attribute(prim, cgltf_attribute_type_texcoord, 1))
        lightmapCoords = unpack(acc, 2);
      if (const cgltf_accessor* acc = attribute(prim, cgltf_attribute_type_color)){
        colorComponents = (int)cgltf_num_components(acc->type);
        colors = unpack(acc, colorComponents);
      }
      if (normals.size() != count*3)
        normals.clear();
      if (texCoords.size() != count*2)
        texCoords.clear();
      if (colors.size() != count*colorComponents)
        colors.clear();
      if (lightmapCoords.size() != count*2)
        lightmapCoords.clear();

      std::vector<float> joints, weights;
      if (hasJoints && !skinWeights(prim, count, name, joints, weights)){
        warn("mesh "+name+": a primitive without joints follows no joint");
        joints.assign(count*4, 0.0f);
        weights.assign(count*4, 0.0f);
      }

      int vertexBase = mesh->getNumVertices();
      int normalBase = mesh->getNumNormals();
      int texBase = mesh->getNumTexCoords();
      for (size_t i = 0; i < count; ++i)
        mesh->addVertex(positions[3*i], positions[3*i+1], positions[3*i+2]);
      if (hasColors){
        for (size_t i = 0; i < count; ++i){
          if (colors.empty())
            mesh->addColor(1, 1, 1, 1);
          else{
            const float* c = &colors[colorComponents*i];
            mesh->addColor(linearToSrgb(c[0]), linearToSrgb(c[1]), linearToSrgb(c[2]), colorComponents == 4 ? c[3] : 1.0f);
          }
        }
      }
      if (hasLightmapCoords){
        for (size_t i = 0; i < count; ++i){
          if (lightmapCoords.empty())
            mesh->addLightmapCoord(0, 0);
          else
            mesh->addLightmapCoord(lightmapCoords[2*i], lightmapCoords[2*i+1]);
        }
      }
      if (hasJoints){
        for (size_t i = 0; i < count; ++i){
          mesh->addSkinWeights(&joints[4*i], &weights[4*i]);
          for (int k = 0; k < 4; ++k){
            if (weights[4*i+k] > 0 && joints[4*i+k] > maxJoint)
              maxJoint = (int)joints[4*i+k];
          }
        }
      }
      //glTF's v starts at the top of the image; addTexCoord takes it from the bottom (as OBJ)
      for (size_t i = 0; i < texCoords.size()/2; ++i)
        mesh->addTexCoord(texCoords[2*i], 1.0f-texCoords[2*i+1]);
      if (hasTexCoords && texCoords.empty() && noTexCoord < 0){
        noTexCoord = mesh->getNumTexCoords();
        mesh->addTexCoord(0, 1);
      }
      //without normals, each triangle gets its own (flat shading)
      if (!normals.empty()){
        for (size_t i = 0; i < count; ++i)
          mesh->addNormal(normals[3*i], normals[3*i+1], normals[3*i+2]);
      }
      else{
        for (size_t t = 0; t < tris.size(); t += 3){
          Vec3f a(&positions[3*tris[t]]), b(&positions[3*tris[t+1]]), c(&positions[3*tris[t+2]]);
          Vec3f n = (b-a).cross(c-a);
          if (n.length() > 0)
            n.normalize();
          mesh->addNormal(n.x, n.y, n.z);
        }
      }
      auto found = materials.find(prim.material);
      int materialIndex;
      if (found == materials.end()){
        //one material for all meshes, owned by the model file, so a change shows on all of them
        auto shared = mMaterials.find(prim.material);
        if (shared == mMaterials.end()){
          mModel.mMaterials.emplace_back(readMaterial(prim.material));
          shared = mMaterials.emplace(prim.material, mModel.mMaterials.back().get()).first;
        }
        materialIndex = mesh->addMaterial(shared->second, false);
        materials[prim.material] = materialIndex;
      }
      else
        materialIndex = found->second;
      int firstTriangle = mesh->getNumTriangles();
      for (size_t t = 0; t < tris.size(); t += 3){
        int v[3], tc[3], n[3];
        for (int k = 0; k < 3; ++k){
          v[k] = vertexBase+(int)tris[t+k];
          tc[k] = texCoords.empty() ? noTexCoord : texBase+(int)tris[t+k];
          n[k] = normals.empty() ? normalBase+(int)(t/3) : normalBase+(int)tris[t+k];
        }
        mesh->addTriangle(v[0], v[1], v[2], tc[0], tc[1], tc[2], n[0], n[1], n[2]);
      }
      mesh->addSubMesh(firstTriangle, mesh->getNumTriangles()-firstTriangle, materialIndex);
    }
    mMaxJoint[mesh.get()] = maxJoint;
    return mesh;
  }

  //! the skins, shared by the nodes using them, and the skinned models
  void readSkins(){
    std::map<const cgltf_skin*, Skin*> skins;
    for (const auto& entry : mNodes){
      const cgltf_node* gnode = entry.first;
      if (!gnode->skin || !gnode->mesh)
        continue;
      const cgltf_skin* gskin = gnode->skin;
      std::string name = nameOf(gskin->name, "skin", gskin-mData->skins);
      Model* model = static_cast<Model*>(entry.second);
      Mesh* mesh = model->getMesh();
      if (!mesh->isSkinned()){
        warn("mesh "+mesh->getName()+" has no joints and weights; it isn't skinned by skin "+name);
        continue;
      }
      if (gskin->joints_count > (cgltf_size)MAX_JOINTS){
        warn("skin "+name+" has "+std::to_string(gskin->joints_count)+" joints; more than "+
          std::to_string(MAX_JOINTS)+" aren't supported, so its mesh isn't skinned");
        continue;
      }
      if (mMaxJoint[mesh] >= (int)gskin->joints_count){
        warn("mesh "+mesh->getName()+" follows joints that skin "+name+" doesn't have; it isn't skinned");
        continue;
      }
      std::vector<SceneNode*> joints;
      for (cgltf_size j = 0; j < gskin->joints_count; ++j){
        auto found = mNodes.find(gskin->joints[j]);
        if (found == mNodes.end())
          break;
        joints.push_back(found->second);
      }
      if (joints.size() != gskin->joints_count){
        warn("skin "+name+" has joints that aren't in the scene; its mesh isn't skinned");
        continue;
      }
      Skin*& skin = skins[gskin];
      if (!skin){
        std::vector<float> matrices;
        if (gskin->inverse_bind_matrices){
          matrices = unpack(gskin->inverse_bind_matrices, 16);
          if (matrices.size() != gskin->joints_count*16){
            warn("skin "+name+": inverse bind matrices that can't be read are taken as identities");
            matrices.clear();
          }
        }
        std::unique_ptr<Skin> made(new Skin(name));
        for (cgltf_size j = 0; j < gskin->joints_count; ++j){
          Matrix inverseBind(Matrix::Identity);
          if (!matrices.empty())
            inverseBind = Matrix(&matrices[16*j]);
          made->addJoint(joints[j]->getName(), inverseBind);
        }
        skin = made.get();
        mModel.mSkins.push_back(std::move(made));
      }
      model->setSkin(skin, joints);
    }
  }

  SceneNode* readNode(const cgltf_node* gnode){
    SceneNode* node;
    if (gnode->mesh)
      node = new Model(mModel.mMeshes[gnode->mesh-mData->meshes].get());
    else
      node = new SceneNode(SceneNode::GROUP);
    if (gnode->name)
      node->setName(unescaped(gnode->name));
    if (gnode->light)
      warn("lights are left out");
    float matrix[16];
    cgltf_node_transform_local(gnode, matrix);
    node->setTrafo(Matrix(matrix));
    mNodes[gnode] = node;
    for (cgltf_size i = 0; i < gnode->children_count; ++i)
      node->addChild(readNode(gnode->children[i]));
    return node;
  }

  //! an animation; channels that can't be read are left out with a warning
  AnimationClip readAnimation(const cgltf_animation& ganim){
    std::string name = nameOf(ganim.name, "animation", &ganim-mData->animations);
    AnimationClip clip(name);
    for (cgltf_size i = 0; i < ganim.channels_count; ++i){
      const cgltf_animation_channel& gchannel = ganim.channels[i];
      AnimationChannel channel;
      switch (gchannel.target_path){
        case cgltf_animation_path_type_translation: channel.path = AnimationPath::Translation; break;
        case cgltf_animation_path_type_rotation: channel.path = AnimationPath::Rotation; break;
        case cgltf_animation_path_type_scale: channel.path = AnimationPath::Scale; break;
        case cgltf_animation_path_type_weights:
          warn("animation "+name+": the morph targets' weights are left out");
          continue;
        default:
          warn("animation "+name+": a channel without a known target is left out");
          continue;
      }
      auto found = mNodes.find(gchannel.target_node);
      if (found == mNodes.end()){
        warn("animation "+name+": a channel moving a node that isn't in the scene is left out");
        continue;
      }
      channel.targetPath = AnimationChannel::pathTo(mModel.mRoot.get(), found->second);
      channel.targetName = found->second->getName();
      const cgltf_animation_sampler* sampler = gchannel.sampler;
      switch (sampler->interpolation){
        case cgltf_interpolation_type_step: channel.interpolation = Interpolation::Step; break;
        case cgltf_interpolation_type_cubic_spline: channel.interpolation = Interpolation::CubicSpline; break;
        default: channel.interpolation = Interpolation::Linear; break;
      }
      //the times are floats; the values may be normalized integers (KHR_mesh_quantization)
      channel.times = unpack(sampler->input, 1);
      channel.values = unpack(sampler->output, channel.components());
      if (!clip.addChannel(channel))
        warn("animation "+name+": a channel whose keys can't be read is left out");
    }
    return clip;
  }

  ModelFile& mModel;
  std::string mPath;
  std::vector<uint8> mBytes;
  cgltf_options mOptions;
  cgltf_data* mData;
  std::map<size_t, std::shared_ptr<MaterialTexture>> mImages;
  //! the materials made, shared by the meshes (nullptr: glTF's default material)
  std::map<const cgltf_material*, Material*> mMaterials;
  //! the scene's nodes made from the file's (a node in two scenes would be read twice; the last is kept)
  std::map<const cgltf_node*, SceneNode*> mNodes;
  //! the highest joint index of a skinned mesh's vertices (-1: none)
  std::map<const Mesh*, int> mMaxJoint;
  std::set<std::string> mWarned;
};

ModelFile::ModelFile(){
}

ModelFile::~ModelFile(){
  //the nodes refer to the meshes, the meshes to the materials
  mRoot.reset();
  mMeshes.clear();
  mMaterials.clear();
}

std::unique_ptr<ModelFile> ModelFile::load(const std::string& path, std::string* error){
  return loadFrom(path, nullptr, error);
}

std::unique_ptr<ModelFile> ModelFile::load(const std::string& path, std::vector<uint8_t> bytes, std::string* error){
  return loadFrom(path, &bytes, error);
}

void ModelFile::addAnimation(const AnimationClip& clip){
  mAnimations.push_back(clip);
}

std::unique_ptr<ModelFile> ModelFile::create(){
  std::unique_ptr<ModelFile> model(new ModelFile());
  model->mRoot.reset(new SceneNode(SceneNode::GROUP));
  return model;
}

Mesh* ModelFile::addMesh(std::unique_ptr<Mesh> mesh){
  mMeshes.push_back(std::move(mesh));
  return mMeshes.back().get();
}

Material* ModelFile::addMaterial(std::unique_ptr<Material> material){
  mMaterials.push_back(std::move(material));
  return mMaterials.back().get();
}

std::unique_ptr<ModelFile> ModelFile::loadFrom(const std::string& path, std::vector<uint8>* bytes, std::string* error){
  TR_USE(CGE_ModelFile);
  std::unique_ptr<ModelFile> model(new ModelFile());
  std::string ext = Filesystem::getExtension(path);
  for (char& c : ext)
    c = (char)tolower((unsigned char)c);
  std::string message;
  bool ok = false;
  if (ext == "gltf" || ext == "glb"){
    GltfReader reader(*model, path);
    ok = reader.read(message, bytes);
  }
  else if (ext == "fbx")
    ok = readFbx(*model, path, message, bytes);
  else if (bytes && (ext == "obj" || ext == "off"))
    message = "OBJ and OFF files are read from files, not from memory";
  else if (ext == "obj" || ext == "off"){
    //Mesh reads plain files
    std::string file = Assets::isAbsolute(path) ? path : Assets::getFilePath(path);
    std::unique_ptr<Mesh> mesh(new Mesh());
    if (!file.empty() && mesh->loadFromFile(file)){
      mesh->setFilename(path);
      model->mRoot.reset(new SceneNode(SceneNode::GROUP));
      Model* node = new Model(mesh.get());
      std::string name = Filesystem::getFileComponent(path);
      node->setName(name.substr(0, name.find_last_of('.')));
      model->mRoot->addChild(node);
      model->mMeshes.push_back(std::move(mesh));
      ok = true;
    }
    else
      message = "file not found";
  }
  else
    message = "unknown file type (glTF, GLB, FBX, OBJ and OFF are read)";
  if (!ok){
    TR_ERROR("cannot load model %s: %s", path.c_str(), message.c_str());
    if (error)
      *error = message;
    return nullptr;
  }
  if (error)
    error->clear();
  return model;
}

SceneNode* ModelFile::findNode(const std::string& name) const{
  return mRoot->findNode(name);
}

const AnimationClip* ModelFile::findAnimation(const std::string& name) const{
  for (const AnimationClip& clip : mAnimations){
    if (clip.getName() == name)
      return &clip;
  }
  return nullptr;
}

bool ModelFile::buildBuffers(Gfx::RenderDevice& device){
  bool ok = true;
  for (auto& mesh : mMeshes){
    if (!mesh->getSubMeshes().empty())
      ok &= mesh->buildBuffers(device);
  }
  return ok;
}

void ModelFile::render(Gfx::DrawContext& ctx, Mesh::DrawPart part){
  mRoot->render(ctx, part);
}

namespace{

void addBounds(const SceneNode* node, const Matrix& parent, BBox& box){
  Matrix trafo = parent*node->getTrafo();
  if (node->getType() == SceneNode::MESH){
    const Model* model = static_cast<const Model*>(node);
    Mesh* mesh = model->getMesh();
    if (mesh && mesh->getNumVertices() > 0){
      //a skinned mesh in its current pose
      BBox extents = model->getExtents();
      Vec3f lo = extents.getMin(), hi = extents.getMax();
      for (int i = 0; i < 8; ++i){
        Vec3f corner(i&1 ? hi.x : lo.x, i&2 ? hi.y : lo.y, i&4 ? hi.z : lo.z);
        box.addPoint(trafo*corner);
      }
    }
  }
  for (const SceneNode* child : node->getChildren())
    addBounds(child, trafo, box);
}

}

BBox ModelFile::getBounds() const{
  BBox box;
  addBounds(mRoot.get(), Matrix(Matrix::Identity), box);
  return box;
}

}
