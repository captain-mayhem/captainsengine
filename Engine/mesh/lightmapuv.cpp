// Mesh::unwrapLightmapCoords: the lightmap's texture coordinates by xatlas

#include "mesh.h"
#include "../renderer/renderdevice.h"

#include <algorithm>
#include <cstdint>

#include <xatlas.h>

using namespace CGE;

bool Mesh::unwrapLightmapCoords(float texelsPerUnit, int padding, std::string* error){
  LightmapUnwrap unwrap;
  if (!computeLightmapUnwrap(unwrap, texelsPerUnit, padding, error))
    return false;
  return applyLightmapUnwrap(unwrap);
}

bool Mesh::computeLightmapUnwrap(LightmapUnwrap& unwrap, float texelsPerUnit, int padding, std::string* error) const{
  auto fail = [&](const std::string& why){
    if (error)
      *error = name_+": "+why;
    return false;
  };
  if (triangles_.empty() || numVertices_ <= 0)
    return fail("no triangles to unwrap");
  std::vector<float> positions(numVertices_*3);
  for (int i = 0; i < numVertices_; ++i){
    positions[3*i] = vertices_[i].data[0];
    positions[3*i+1] = vertices_[i].data[1];
    positions[3*i+2] = vertices_[i].data[2];
  }
  std::vector<uint32_t> indices;
  indices.reserve(triangles_.size()*3);
  for (const Triangle* tri : triangles_){
    for (int k = 0; k < 3; ++k)
      indices.push_back((uint32_t)tri->data[k]);
  }
  xatlas::Atlas* atlas = xatlas::Create();
  xatlas::MeshDecl decl;
  decl.vertexPositionData = positions.data();
  decl.vertexPositionStride = 3*sizeof(float);
  decl.vertexCount = (uint32_t)numVertices_;
  decl.indexData = indices.data();
  decl.indexCount = (uint32_t)indices.size();
  decl.indexFormat = xatlas::IndexFormat::UInt32;
  xatlas::AddMeshError added = xatlas::AddMesh(atlas, decl);
  if (added != xatlas::AddMeshError::Success){
    xatlas::Destroy(atlas);
    return fail(std::string("xatlas: ")+xatlas::StringForEnum(added));
  }
  xatlas::PackOptions pack;
  pack.texelsPerUnit = texelsPerUnit;
  pack.padding = (uint32_t)(std::max)(padding, 0);
  pack.bilinear = true;
  xatlas::Generate(atlas, xatlas::ChartOptions(), pack);
  if (atlas->meshCount != 1 || atlas->meshes[0].indexCount != indices.size() || atlas->width == 0 || atlas->height == 0){
    xatlas::Destroy(atlas);
    return fail("xatlas made no charts");
  }
  const xatlas::Mesh& out = atlas->meshes[0];
  //the charts in the square from (0, 0) to (1, 1), the same scale both ways
  float size = (float)(std::max)(atlas->width, atlas->height);
  unwrap.xref.resize(out.vertexCount);
  unwrap.coords.resize(out.vertexCount);
  for (uint32_t i = 0; i < out.vertexCount; ++i){
    const xatlas::Vertex& v = out.vertexArray[i];
    unwrap.xref[i] = v.xref;
    //faces that xatlas left out (degenerate ones) have no place
    unwrap.coords[i] = v.atlasIndex < 0 ? Vec2f(0, 0) : Vec2f(v.uv[0]/size, v.uv[1]/size);
  }
  unwrap.indices.assign(out.indexArray, out.indexArray+out.indexCount);
  xatlas::Destroy(atlas);
  return true;
}

bool Mesh::applyLightmapUnwrap(const LightmapUnwrap& unwrap){
  if (unwrap.indices.size() != triangles_.size()*3 || unwrap.xref.size() != unwrap.coords.size())
    return false;
  for (uint32_t ref : unwrap.xref){
    if ((int)ref >= numVertices_)
      return false;
  }
  for (uint32_t index : unwrap.indices){
    if (index >= unwrap.xref.size())
      return false;
  }
  //normals worked out from the triangles stay as they are: stored per vertex before the vertices split
  if (mNumNormals == 0){
    for (int i = 0; i < numVertices_; ++i)
      mNormals.push_back(getNormal(i));
    mNumNormals = numVertices_;
    for (Triangle* tri : triangles_){
      for (int k = 0; k < 3; ++k)
        tri->normdata[k] = tri->data[k];
    }
  }
  std::vector<Vertex> vertices;
  std::vector<Vec4f> colors, joints, weights;
  vertices.reserve(unwrap.xref.size());
  for (uint32_t ref : unwrap.xref){
    vertices.push_back(vertices_[ref]);
    //the edges belong to the vertices before the split
    vertices.back().eList.clear();
    if (ref < mColors.size())
      colors.push_back(mColors[ref]);
    if (ref < mJoints.size()){
      joints.push_back(mJoints[ref]);
      weights.push_back(mWeights[ref]);
    }
  }
  for (size_t f = 0; f < triangles_.size(); ++f){
    for (int k = 0; k < 3; ++k)
      triangles_[f]->data[k] = (int)unwrap.indices[3*f+k];
  }
  vertices_.swap(vertices);
  numVertices_ = (int)vertices_.size();
  if (!mColors.empty())
    mColors.swap(colors);
  if (!mJoints.empty()){
    mJoints.swap(joints);
    mWeights.swap(weights);
  }
  mLightmapCoords = unwrap.coords;
  //the edges and the device's buffers are of the vertices before
  mComputeEdges = false;
  mVertices.reset();
  mIndices.reset();
  mDeviceTried = false;
  return true;
}
