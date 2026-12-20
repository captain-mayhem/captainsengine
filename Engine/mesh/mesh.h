//  ==================================================================
// |                         Captains Engine                          |
// |------------------------------------------------------------------|
// |             The simple but powerful game engine                  |
// |                                                                  |
// | Marco Staginski                                                  |
// | captain@captain-online.de                                        |
// | 2007-03-15                                                       |
// |------------------------------------------------------------------|
// | File: mesh.h                                                     |
//  ==================================================================
// based on:
//  ==================================================================
// | Medalyvis                                                        |
// |------------------------------------------------------------------|
// | Medical Data Analysis and Visualization                          |
// |------------------------------------------------------------------|
// | (c) Copyright Marco Staginski 2006-2007                          |
// |------------------------------------------------------------------|
// | File: MDAVmesh.hh                                                |
// | Created on: 15/03/2007                                           |
// |------------------------------------------------------------------|
// | Description:                                                     |
// | A render component for rendering meshes                          |
//  ==================================================================

#ifndef MESH_H
#define MESH_H

#include <cge_export.h>

#ifdef WIN32
#include <windows.h>
#endif

#include <array>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "triangle.h"
#include "../math/bbox.h"
#include "../math/matrix.h"
#include "../renderer/gfxtypes.h"

namespace CGE{
class Material;
namespace Gfx{
class Buffer;
class DrawContext;
class RenderDevice;
class Texture;
}
}

namespace CGE{

//! Mesh provides storage and loading for meshes
class CGE_API Mesh{ 
public:
  enum DrawPart{
    DRAW_ALL,
    DRAW_OPAQUE,
    DRAW_TRANSPARENT,
  };
  struct CGE_API SubMesh{
    SubMesh(int off, int cnt, int mat, Material* dfltMat) : offset(off), count(cnt), material(mat), dfltMaterial(dfltMat) {}
    int offset;
    int count;
    int material;
    Material* dfltMaterial;
  };
	//! Default constructor
	Mesh();
	//! Destructor
	virtual ~Mesh();
  //! add vertex
  void addVertex(float x, float y, float z);
  //! add vertex
  void addVertex(CGE::Vec3f v);
  //! add texture coordinates
  void addTexCoord(float x, float y, float z = -1);
  //! add normal
  /*! A mesh with normals uses them as the triangles give them; one without
      gets each vertex's normal averaged from its triangles. Add the normals
      before the triangles. */
  void addNormal(float x, float y, float z);
  //! add the colour of the vertex with the same index
  /*! Vertices without one are white, if other vertices have colours. */
  void addColor(float r, float g, float b, float a = 1);
  //! add the joints and weights of the vertex with the same index, for skinning
  /*! Up to four joints (indices into the skin's joints, Skin) with their
      weights, which should add up to 1. A mesh with them is skinned when
      it's drawn with joint matrices (DrawContext::setJointMatrices, which
      Model does for a model with a Skin); vertices without them follow
      no joint. */
  void addSkinWeights(const float joints[4], const float weights[4]);
  //! add the lightmap's texture coordinates of the vertex with the same index (the second UV set, glTF's TEXCOORD_1)
  /*! u to the right and v from the top of the image, as glTF has them,
      over the mesh's place in a lightmap (Model::setLightmap scales and
      moves them into the atlas). Vertices without them get (0, 0), if
      other vertices have them. */
  void addLightmapCoord(float u, float v);
  //! gives the mesh lightmap coordinates: unwrapped into charts and packed into the square from (0, 0) to (1, 1) (xatlas)
  /*! In place of any it had. Vertices are split at the charts' seams (their
      colours and joints go with them); the triangles, texture coordinates,
      normals and submeshes stay. Normals worked out from the triangles are
      stored first, so they stay as they were. texelsPerUnit: the density
      the charts are packed for, with padding texels around each (scaled
      with the mesh's size in a lightmap). False (with the reason) if the
      mesh has no triangles or xatlas makes no charts. */
  bool unwrapLightmapCoords(float texelsPerUnit = 10, int padding = 2, std::string* error = nullptr);
  //! a layout of lightmap coordinates that computeLightmapUnwrap works out, for applyLightmapUnwrap
  struct LightmapUnwrap{
    //! per vertex after the split: the vertex before it is a copy of
    std::vector<uint32_t> xref;
    //! per vertex after the split: its lightmap coordinates
    std::vector<Vec2f> coords;
    //! per triangle's corner: its vertex after the split
    std::vector<uint32_t> indices;
  };
  //! unwrapLightmapCoords' first half: the layout, with the mesh unchanged
  /*! Applied to this mesh or to another copy of it (the same vertices and
      triangles), e.g. one loaded again from its file to be saved. */
  bool computeLightmapUnwrap(LightmapUnwrap& unwrap, float texelsPerUnit = 10, int padding = 2, std::string* error = nullptr) const;
  //! unwrapLightmapCoords' second half; false (nothing changed) if the layout is of a mesh with other vertex or triangle counts
  bool applyLightmapUnwrap(const LightmapUnwrap& unwrap);
  //! add a material; the mesh owns it unless owned is false (e.g. shared with other meshes). Returns its index for addSubMesh
  int addMaterial(Material* material, bool owned = true);
  //! add edge
  Edge* addEdge(int v0, int v1);
  //! add triangle
  Triangle* addTriangle(int v0, int v1, int v2, int t0 = -1, int t1 = -1, int t2 = -1, int n0 = -1, int n1 = -1, int n2 = -1);
  //! add submesh
  void addSubMesh(int triangleFrom, int triangleCount, int materialIdx);
  //! loads a mesh from a file
  bool loadFromFile(std::string filename);
  //! builds the buffers on a render device
  /*! Also loads the materials' textures onto the device. A mesh that isn't
      built gets its buffers when it is first drawn. */
  bool buildBuffers(Gfx::RenderDevice& device);
  //! draws the mesh through a render device with the context's lit shader
  /*! BuiltinShader::Lit, or Pbr for metallic-roughness materials (with
      LitVertexColor, PbrVertexColor for meshes with vertex colours; their
      skinned variants for meshes with joints while the context has joint
      matrices; their lightmap variants for meshes with lightmap
      coordinates while the context has a lightmap, DrawContext::setLightmap).
      Sets the context's material and textures per submesh. Submeshes
      without a material are drawn white with the texture the context had,
      and that texture is the context's again afterwards.
      materials: replacements of the mesh's materials by index (nullptr
      entries and indices beyond it keep the mesh's), e.g. a model's own
      materials (Model::setMaterial); their textures are their images in
      memory (Material::setDiffuseTexture and the others), not texture
      files. A material's images are looked up at each draw, so changing
      them shows at once. */
  void draw(Gfx::DrawContext& ctx, DrawPart part, const std::vector<Material*>* materials = nullptr);
  //! get the name of the mesh
  std::string getName() const {return name_;}
  //! set the name of the mesh
  void setName(const std::string& name) {name_ = name;}
  //! get the filename of the mesh
  std::string getFilename() const {return filename_;}
  //! the file name a scene saves for the mesh
  void setFilename(const std::string& filename) {filename_ = filename;}

  //! is the mesh visible
  bool isVisible() {return m_visible;}

  //! get the normal of a vertex (averaged over its adjacent triangles)
  CGE::Vector3D getNormal(int i);

  //! get the center of the mesh
  CGE::Vector3D getCenter() {return center_;}

  //! get the extent
  CGE::BBox getExtents() {return CGE::BBox(min_,max_);}

  //! intersects a ray and a triangle
  /*! With joint matrices, the triangles of a skinned mesh are skinned
      first (as drawn with them). */
  float intersect(const CGE::Ray& r, const std::vector<Matrix>* joints = nullptr) const;

  //! the box around the vertices skinned with the joint matrices (Skin::computeJointMatrices)
  CGE::BBox getSkinnedExtents(const std::vector<Matrix>& joints) const;

  //! the vertex's position skinned with the joint matrices (unchanged without joints)
  Vec3f getSkinnedVertex(int i, const std::vector<Matrix>& joints) const;

  //! get a triangle from the mesh
  bool getTriangle(int i, CGE::Vector3D** result) const;

  //! get number of triangles
  int getNumTriangles() const {return numTriangles_;}

  //! get number of vertices
  int getNumVertices() const {return numVertices_;}

  //! the vertices' positions, texture coordinates, normals and colours as added
  /*! Texture coordinates are stored with v from the top of the image. */
  Vec3f getVertex(int i) const {return Vec3f(vertices_[i].data[0], vertices_[i].data[1], vertices_[i].data[2]);}
  int getNumTexCoords() const {return numTexCoords_;}
  Vec3f getTexCoord(int i) const {return texCoords_[i];}
  int getNumNormals() const {return mNumNormals;}
  Vec3f getStoredNormal(int i) const {return mNormals[i];}
  int getNumColors() const {return (int)mColors.size();}
  Vec4f getColor(int i) const {return mColors[i];}
  //! the vertices' joints and weights (addSkinWeights); a mesh without has none
  int getNumSkinWeights() const {return (int)mJoints.size();}
  Vec4f getJoints(int i) const {return mJoints[i];}
  Vec4f getWeights(int i) const {return mWeights[i];}
  bool isSkinned() const {return !mJoints.empty();}
  //! the vertices' lightmap coordinates (addLightmapCoord); a mesh without has none
  int getNumLightmapCoords() const {return (int)mLightmapCoords.size();}
  Vec2f getLightmapCoord(int i) const {return mLightmapCoords[i];}
  bool hasLightmapCoords() const {return !mLightmapCoords.empty();}

  //! a triangle's indices of the vertices, texture coordinates and normals
  const Triangle* getTriangleIndices(int i) const {return triangles_[i];}

  //! the submeshes: ranges of triangle indices (offset and count in indices, 3 per triangle) with a material
  const std::vector<SubMesh>& getSubMeshes() const {return mSubmeshes;}

  //! the materials by index; index 0 is no material (nullptr) in a new mesh
  const std::vector<Material*>& getMaterials() const {return mMaterials;}

  //! clear an existing mesh
  void clear();

  //! sort submeshes according to material
  void materialSort();
protected:
  //! load obj-files
  bool loadOBJ(std::string filename);

  //! load off-files
  bool loadOFF(std::string filename);

  //! the submesh compare function
  static int submeshCompare(const void* p1, const void* p2);

  //! the interleaved vertices (position, texture coordinates if any, normal, colour if any) and the indices
  void buildDrawData(std::vector<float>& vdata, std::vector<int>& idata);
  //! the buffers and textures on a render device
  bool createDeviceResources(Gfx::RenderDevice& device, const std::vector<float>& vdata, const std::vector<int>& idata);
  
  //! the number of vertices
  int numVertices_;

  //! the number of triangles
  int numTriangles_;

  //! the number of texture coordinates
  int numTexCoords_;

  //! the number of normals
  int mNumNormals;

  //! the vertices
  std::vector<Vertex> vertices_;

  //! the texture coordinates
  std::vector<CGE::Vector3D> texCoords_;

  //! the normals
  std::vector<Vec3f> mNormals;

  //! the colours, by vertex
  std::vector<Vec4f> mColors;

  //! the joints and their weights, by vertex
  std::vector<Vec4f> mJoints;
  std::vector<Vec4f> mWeights;

  //! the lightmap's texture coordinates, by vertex
  std::vector<Vec2f> mLightmapCoords;

  //! the edges
  EdgeList edges_;
  
  //! the triangles
  TriangleList triangles_;

  //! Extent of the mesh
  CGE::Vector3D min_, max_;

  //! The center of the mesh
  CGE::Vector3D center_;

  //! the indices
  std::vector<unsigned short> indices_;

  //! the name of the mesh
  std::string name_;

  //! the filename
  std::string filename_;

  //! should it be visible
  bool m_visible;

  //! compute edges
  bool mComputeEdges;

  //! the materials
  std::vector<Material*> mMaterials;
  //! the materials the mesh doesn't own (addMaterial)
  std::vector<Material*> mSharedMaterials;

  //! the sub meshes
  std::vector<SubMesh> mSubmeshes;

  //! draw list
  std::vector<SubMesh> mDrawList;

  //! the vertex and index buffer on a render device
  std::unique_ptr<Gfx::Buffer> mVertices;
  std::unique_ptr<Gfx::Buffer> mIndices;
  //! the layout of the vertices in the buffer
  Gfx::VertexLayout mLayout;
  //! the materials' textures on the render device, by material index (nullptr: untextured)
  std::vector<Gfx::Texture*> mMaterialTextures;
  std::vector<std::unique_ptr<Gfx::Texture>> mDeviceTextures;
  //! the device resources were created (or failed)
  bool mDeviceTried;
};

}

#endif
