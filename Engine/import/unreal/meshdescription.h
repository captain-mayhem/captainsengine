#ifndef CGE_UNREAL_MESHDESCRIPTION_H
#define CGE_UNREAL_MESHDESCRIPTION_H

#include <cge_export.h>

#include <cstdint>
#include <string>
#include <vector>

namespace CGE{

namespace Unreal{

//! A static mesh's source geometry, as Unreal Engine 4 keeps it in a package (its mesh description)
/*! In Unreal's space and units: left-handed, z up, centimetres. Vertices
    have positions; vertex instances (the polygons' corners) refer to a
    vertex and have the normal, the texture coordinates and the colour;
    polygons list their corners and belong to a polygon group, which is a
    material section of the mesh. */
struct MeshDescription{
  //! the vertices' positions: x, y, z per vertex
  std::vector<float> positions;
  //! each vertex instance's vertex
  std::vector<int32_t> instanceVertices;
  //! x, y, z per vertex instance; empty if the mesh has none
  std::vector<float> normals;
  //! the texture coordinates: per UV channel, u and v per vertex instance (v from the top)
  std::vector<std::vector<float>> uvs;
  //! r, g, b, a per vertex instance (linear); empty if the mesh has none
  std::vector<float> colors;
  struct Polygon{
    //! the vertex instances around it
    std::vector<int32_t> corners;
    //! its polygon group
    int32_t group = 0;
  };
  std::vector<Polygon> polygons;
  //! each polygon group's material slot name (ImportedMaterialSlotName); empty if the mesh doesn't name them
  std::vector<std::string> groupSlotNames;
  //! the number of polygon groups
  int32_t groupCount = 0;
};

//! reads a mesh description from a static mesh's bulk data (Package::readBulkData); false with the reason in error if it can't
/*! The layout is the one Unreal Engine 4.22 writes: the vertices,
    vertex instances, edges, polygons and polygon groups (each a bit array
    of the elements in use and what an element stores), then the attributes
    of each (by name and type: "Position ", "Normal", "TextureCoordinate",
    "Color", "ImportedMaterialSlotName", ...). Meshes with removed elements
    (gaps in the arrays) aren't read. */
CGE_API bool readMeshDescription(const std::vector<uint8_t>& data, MeshDescription& mesh, std::string& error);

}

}

#endif
