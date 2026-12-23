#ifndef CGE_MODELFILE_H
#define CGE_MODELFILE_H

#include <cge_export.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "animation.h"
#include "mesh.h"
#include "skin.h"
#include "../math/bbox.h"

namespace CGE{

class Material;
class SceneNode;
namespace Gfx{
class DrawContext;
class RenderDevice;
}

//! A model loaded from a file: its meshes with their materials, and its node hierarchy
/*! Reads glTF 2.0 (.gltf with external or embedded buffers and images, and
    .glb), binary FBX 7.x (.fbx), and the formats Mesh reads (.obj, .off)
    as a single node. Files
    are assets (see Assets), so the same code works on every platform.
    create makes an empty model to be filled in code (addMesh, addMaterial)
    and written with save, as an importer does.

    glTF: each mesh becomes a Mesh, its primitives submeshes with their
    materials. The nodes become SceneNodes with their names and
    transformations (Model for nodes with a mesh), below a root node, so a
    game can find a node by its name and attach things to it (a socket).
    Positions, normals (as they are; flat normals for primitives without),
    the first texture coordinates, the first vertex colours and the indices
    (8, 16 and 32 bit) are read; quantized attributes
    (KHR_mesh_quantization) and sparse accessors too. The materials are
    metallic-roughness materials (Material::Shading::MetallicRoughness):
    the base colour (factor and texture) as the diffuse colour, the
    metalness, the roughness, the emissive colour (with
    KHR_materials_emissive_strength) and the metallic-roughness, normal,
    occlusion and emissive textures, all with the first texture
    coordinates; the alpha modes and double-sided materials are kept. For
    what draws them with Phong (the light prepass), the roughness is also a
    shininess and the metalness a specular colour. The colour factors and
    vertex colours, which glTF keeps linear, are converted to sRGB like the
    textures' colours. The animations become AnimationClips (translations,
    rotations and scales of the nodes, with each interpolation), whose
    channels find their nodes by their paths from the root, so they play
    on copies of the nodes too (AnimationPlayer). Skins become Skins of
    the skinned Models (Model::setSkin): the joints' inverse bind matrices,
    and each vertex's strongest four joints (JOINTS_n, WEIGHTS_n) with
    their weights normalised; a skin with more than MAX_JOINTS joints is
    left out. The joints are nodes, so animations move the skinned meshes.
    Cameras, lights,
    morph targets and their weights' animations, tangents (the Pbr shader
    makes its own), samplers and texture transforms are left out;
    getWarnings lists what a file had of them.
    glTF's coordinate system (y up, front faces counter-clockwise) and
    column-major matrices are the engine's.

    Binary FBX 7.x (.fbx; ASCII FBX is refused): the models become
    SceneNodes with their names and transformations (FBX's translation,
    rotation with its order, pre- and post-rotation, scale, and their
    offsets and pivots); a model with a mesh geometry becomes a Model, its
    geometric transformation (which moves the geometry but not the
    children) applied to the mesh's vertices. Polygons are triangulated (ear
    clipping). The first normals, texture coordinates and colours are read
    with each of FBX's mappings (by polygon corner, by control point, by
    polygon, all the same; direct or indexed); without normals the triangles
    get flat ones. Each distinct corner becomes a vertex. The polygons'
    materials become submeshes, in the order of the model's material slots.
    The materials (Lambert, Phong, and others as far as they have these
    properties) are Phong materials: the diffuse colour and factor, the
    specular colour, factor and shininess, the emissive colour, the opacity
    (from Opacity, or the transparency colour and factor); the property
    templates' defaults apply. The diffuse texture is read from the file
    (embedded) or as a file next to the model (its relative path, then its
    file name), PNG, JPEG, TIFF, BMP or GIF; other textures are left out with
    a warning. The file's axes and unit are converted into the engine's
    (y up, z to the front, metres): the nodes' transformations and the
    vertices, and the triangles turned where that mirrors. Skins, morph
    targets, animations, cameras and lights are left out with a warning.

    A glTF material is one Material for all meshes using it, as is an FBX material.
    The meshes, materials and skins belong to the model file. The nodes refer to them,
    so copies of the nodes (SceneNode::clone) must not outlive it. */
class CGE_API ModelFile{
public:
  ~ModelFile();
  ModelFile(const ModelFile&) = delete;
  ModelFile& operator=(const ModelFile&) = delete;
  //! loads a model file (an asset); nullptr if it can't, with the reason in error
  static std::unique_ptr<ModelFile> load(const std::string& path, std::string* error = nullptr);
  //! reads a model file from its bytes (glTF, GLB or FBX; e.g. read from an archive); nullptr if it can't, with the reason in error
  /*! path is the file's asset path: it gives the type, names the file in
      messages, and the files a model names (a .gltf's buffers and images,
      an FBX's textures) are looked up next to it. */
  static std::unique_ptr<ModelFile> load(const std::string& path, std::vector<uint8_t> bytes, std::string* error = nullptr);
  //! an empty model file (the root without children), to be filled (addMesh, addMaterial, nodes below the root) and saved, e.g. by an importer
  static std::unique_ptr<ModelFile> create();
  //! takes over a mesh, for the nodes below the root to show; returns it
  Mesh* addMesh(std::unique_ptr<Mesh> mesh);
  //! takes over a material, for the meshes to use (Mesh::addMaterial with owned false); returns it
  Material* addMaterial(std::unique_ptr<Material> material);
  //! adds an animation (e.g. made in code) to the file's; its channels name their nodes below the root
  void addAnimation(const AnimationClip& clip);
  //! how save writes
  struct SaveOptions{
    //! .gltf: images from files in the file system (an absolute MaterialTexture::getPath) are referred to by their path relative to the model, not copied next to it
    /*! For models that share image files, e.g. a project's textures in a
        folder of their own. Images in memory are still written next to the
        model; a .glb holds its images in any case. */
    bool referenceImageFiles = false;
  };
  //! writes the model as glTF 2.0: .gltf with a .bin and image files next to it, or one .glb; false if it can't, with the reason in error
  /*! path is a file in the file system (UTF-8), not an asset; files of the
      same names are overwritten. Written are the node hierarchy (names and
      transformations; a root that was moved or named is a node of its own),
      the meshes (positions, normals, the texture coordinates and the vertex
      colours; each distinct corner a vertex, each submesh a primitive), the
      materials and their textures. Metallic-roughness materials are written
      as they are; Phong materials as dielectrics with the base colour from
      the diffuse colour and the roughness from the shininess (the inverse of
      what reading does). Colours are converted to linear. An image from a
      PNG or JPEG file is written with its file's bytes; other images are
      written as PNG. A texture whose image is only on the render device
      (MaterialTexture::getImage is nullptr) and not in a file is left out.
      In a .gltf, the images are files named after their files or textures.
      Skins are written with the joints and weights of the vertices (four
      each), the joint nodes and their inverse bind matrices; a skin whose
      joints aren't nodes of the file is left out. Animations are written
      with their channels' keys and interpolation, and the nodes they move
      with translation, rotation and scale (glTF allows no matrix there); a
      channel whose node isn't found is left out. Left out, with a warning
      each: models' own materials (Model::setMaterial) and opacity texture
      files. warnings: what was left out, one message each. */
  bool save(const std::string& path, std::string* error = nullptr, std::vector<std::string>* warnings = nullptr) const;
  //! writes the model as glTF 2.0 with options (see SaveOptions and the other save)
  bool save(const std::string& path, const SaveOptions& options, std::string* error = nullptr, std::vector<std::string>* warnings = nullptr) const;
  //! the root: a plain node (SceneNode::GROUP) without a name, with the file's top nodes as children
  SceneNode* getRoot() const {return mRoot.get();}
  //! the first node of that name (SceneNode::findNode); nullptr if there is none
  SceneNode* findNode(const std::string& name) const;
  //! the meshes, in the file's order
  const std::vector<std::unique_ptr<Mesh>>& getMeshes() const {return mMeshes;}
  //! the materials, each once, in the order the meshes use them; the meshes share them
  const std::vector<std::unique_ptr<Material>>& getMaterials() const {return mMaterials;}
  //! the skins, used by the skinned models (Model::getSkin) of the hierarchy and its copies
  const std::vector<std::unique_ptr<Skin>>& getSkins() const {return mSkins;}
  //! the animations, in the file's order, to be played on the root or a copy of it
  const std::vector<AnimationClip>& getAnimations() const {return mAnimations;}
  //! the first animation of that name; nullptr if there is none
  const AnimationClip* findAnimation(const std::string& name) const;
  //! what the file had that was left out or couldn't be read, one message each
  const std::vector<std::string>& getWarnings() const {return mWarnings;}
  //! builds the meshes' buffers and textures on a device; otherwise that happens when they're first drawn
  bool buildBuffers(Gfx::RenderDevice& device);
  //! renders the node hierarchy in the context's model matrix (see SceneNode::render)
  void render(Gfx::DrawContext& ctx, Mesh::DrawPart part = Mesh::DRAW_ALL);
  //! the bounds of the meshes in the root's space (the boxes of the meshes, transformed)
  BBox getBounds() const;
private:
  ModelFile();
  //! load, from bytes if they are given
  static std::unique_ptr<ModelFile> loadFrom(const std::string& path, std::vector<uint8_t>* bytes, std::string* error);
  friend class GltfReader;
  friend class FbxReader;
  std::unique_ptr<SceneNode> mRoot;
  std::vector<std::unique_ptr<Mesh>> mMeshes;
  std::vector<std::unique_ptr<Material>> mMaterials;
  std::vector<std::unique_ptr<Skin>> mSkins;
  std::vector<AnimationClip> mAnimations;
  std::vector<std::string> mWarnings;
};

}

#endif
