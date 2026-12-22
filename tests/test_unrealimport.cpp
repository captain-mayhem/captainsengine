// Unreal::importProject: the small project in tests/data/unreal_import
// (written by make_fixtures.py, ue_import_project) imported as glTF models
// and PNG textures: the geometry (from the FBX and from the mesh
// description, converted to the engine's axes and metres), the material
// slots, the materials (the parameters along an instance chain, the
// mapping), the textures (channels, normal maps, 16 bits, the size cap,
// alpha from another texture), the report, the level (L_Test.umap: actors,
// folders, attachments, materials put in place of a mesh's, Unreal's basic
// shapes, lights, cameras, foliage, read back by Level); and
// readMeshDescription on good and damaged data; the Importer interface
// (finding it by the source, the scan, the selection, the progress and
// cancelling, the files in the report). CGE_UNREAL_SAMPLES (a project folder or zip) imports a
// real project both ways and compares the geometry.

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <image/image.h>
#include <image/loader.h>
#include <import/unreal/importer.h>
#include <import/unreal/meshdescription.h>
#include <import/unreal/package.h>
#include <mesh/mesh.h>
#include <mesh/model.h>
#include <mesh/modelfile.h>
#include <math/vector.h>
#include <mesh/animation.h>
#include <renderer/level.h>
#include <renderer/light.h>
#include <renderer/material.h>
#include <renderer/scenenode.h>

#include "testenv.h"

using namespace CGE;
using namespace CGE::Unreal;
namespace fs = std::filesystem;

namespace{

std::string utf8(const fs::path& path){
  std::u8string text = path.generic_u8string();
  return std::string(text.begin(), text.end());
}

//! an empty folder for a test's files
fs::path freshDir(const std::string& name){
  fs::path dir = fs::temp_directory_path()/"cge_test_unrealimport"/name;
  fs::remove_all(dir);
  fs::create_directories(dir);
  return dir;
}

std::string project(){
  return TestEnv::dataFile("unreal_import");
}

JsonValue mapping(){
  std::ifstream in(TestEnv::dataFile("unreal_import/mapping.json"), std::ios::binary);
  std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  JsonValue value;
  EXPECT_TRUE(JsonValue::parse(text, value));
  return value;
}

//! imports the project into a fresh folder
fs::path imported(const std::string& name, const ImportOptions& options, ImportReport& report){
  fs::path dir = freshDir(name);
  std::string error;
  EXPECT_TRUE(importProject(project(), utf8(dir), options, report, error)) << error;
  return dir;
}

std::unique_ptr<ModelFile> model(const fs::path& file){
  std::string error;
  std::unique_ptr<ModelFile> m = ModelFile::load(utf8(file), &error);
  EXPECT_NE(m, nullptr) << utf8(file) << ": " << error;
  if (m)
    EXPECT_EQ(m->getMeshes().size(), 1u) << utf8(file);
  return m;
}

bool has(const std::vector<std::string>& lines, const std::string& text){
  for (const std::string& line : lines){
    if (line.find(text) != std::string::npos)
      return true;
  }
  return false;
}

std::string fileOf(const std::shared_ptr<MaterialTexture>& texture){
  if (!texture)
    return std::string();
  const std::string& path = texture->getPath().empty() ? texture->getName() : texture->getPath();
  return path.substr(path.find_last_of('/') + 1);
}

std::unique_ptr<Image> image(const fs::path& file){
  return std::unique_ptr<Image>(ImageLoader::load(utf8(file).c_str()));
}

std::vector<int> pixel(const Image& image, int x, int y){
  const unsigned char* p = image.getData() + ((size_t)y * image.getWidth() + x) * image.getNumChannels();
  return std::vector<int>(p, p + image.getNumChannels());
}

float srgb(float linear){
  return linear <= 0.0031308f ? linear * 12.92f : 1.055f * powf(linear, 1 / 2.4f) - 0.055f;
}

::testing::AssertionResult closeTo(const Vec3f& a, const Vec3f& b, float tolerance = 1e-4f){
  if (fabs(a.x - b.x) <= tolerance && fabs(a.y - b.y) <= tolerance && fabs(a.z - b.z) <= tolerance)
    return ::testing::AssertionSuccess();
  return ::testing::AssertionFailure() << "(" << a.x << ", " << a.y << ", " << a.z << ") and (" << b.x << ", " << b.y << ", " << b.z << ")";
}

::testing::AssertionResult sameUv(const Vec3f& uv, float u, float v){
  if (fabs(uv.x - u) <= 1e-4f && fabs(uv.y - v) <= 1e-4f)
    return ::testing::AssertionSuccess();
  return ::testing::AssertionFailure() << "(" << uv.x << ", " << uv.y << ") and (" << u << ", " << v << ")";
}

Vec3f cross(const Vec3f& a, const Vec3f& b){
  return Vec3f(a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x);
}

float dot(const Vec3f& a, const Vec3f& b){
  return a.x * b.x + a.y * b.y + a.z * b.z;
}

//! a submesh's corners: position, normal and texture coordinate, rounded; and whether its triangles face their normals
struct Corners{
  std::multiset<std::vector<long>> corners;
  int facing = 0;
  int triangles = 0;
};

Corners cornersOf(const Mesh& mesh, const Mesh::SubMesh& sub){
  Corners c;
  for (int t = sub.offset / 3; t < (sub.offset + sub.count) / 3; ++t){
    const Triangle* tri = mesh.getTriangleIndices(t);
    Vec3f p[3];
    Vec3f n(0, 0, 0);
    for (int k = 0; k < 3; ++k){
      p[k] = mesh.getVertex(tri->data[k]);
      Vec3f normal = mesh.getNumNormals() > 0 ? mesh.getStoredNormal(tri->normdata[k]) : Vec3f(0, 0, 0);
      Vec3f uv = mesh.getNumTexCoords() > 0 ? mesh.getTexCoord(tri->texdata[k]) : Vec3f(0, 0, 0);
      n = n + normal;
      auto r = [](float v){ return std::lround(v * 1000); };
      c.corners.insert({r(p[k].x), r(p[k].y), r(p[k].z), r(normal.x), r(normal.y), r(normal.z), r(uv.x), r(uv.y)});
    }
    ++c.triangles;
    if (dot(cross(p[1] - p[0], p[2] - p[0]), n) > 0)
      ++c.facing;
  }
  return c;
}

//! a submesh's corners unrounded: position, normal, texture coordinate; sorted
std::vector<std::array<float, 8>> rawCorners(const Mesh& mesh, const Mesh::SubMesh& sub){
  std::vector<std::array<float, 8>> corners;
  for (int t = sub.offset / 3; t < (sub.offset + sub.count) / 3; ++t){
    const Triangle* tri = mesh.getTriangleIndices(t);
    for (int k = 0; k < 3; ++k){
      Vec3f p = mesh.getVertex(tri->data[k]);
      Vec3f n = mesh.getNumNormals() > 0 ? mesh.getStoredNormal(tri->normdata[k]) : Vec3f(0, 0, 0);
      Vec3f uv = mesh.getNumTexCoords() > 0 ? mesh.getTexCoord(tri->texdata[k]) : Vec3f(0, 0, 0);
      corners.push_back({p.x, p.y, p.z, n.x, n.y, n.z, uv.x, uv.y});
    }
  }
  std::sort(corners.begin(), corners.end());
  return corners;
}

//! the corners of a without one in b within a tenth of a millimetre, 0.002 of a normal and of a texture coordinate
size_t unmatched(const std::vector<std::array<float, 8>>& a, const std::vector<std::array<float, 8>>& b){
  const float tolerance[8] = {1e-4f, 1e-4f, 1e-4f, 2e-3f, 2e-3f, 2e-3f, 2e-3f, 2e-3f};
  size_t missing = 0;
  for (const auto& c : a){
    std::array<float, 8> low = c;
    low[0] -= tolerance[0];
    bool found = false;
    for (auto it = std::lower_bound(b.begin(), b.end(), low); it != b.end() && (*it)[0] <= c[0] + tolerance[0] && !found; ++it){
      found = true;
      for (int k = 0; k < 8 && found; ++k)
        found = fabs((*it)[k] - c[k]) <= tolerance[k];
    }
    if (!found)
      ++missing;
  }
  return missing;
}

//! the corner of a submesh at a position: its texture coordinate and colour
bool cornerAt(const Mesh& mesh, const Vec3f& at, Vec3f& uv, Vec4f& color){
  for (int t = 0; t < mesh.getNumTriangles(); ++t){
    const Triangle* tri = mesh.getTriangleIndices(t);
    for (int k = 0; k < 3; ++k){
      if (closeTo(mesh.getVertex(tri->data[k]), at)){
        uv = mesh.getNumTexCoords() > 0 ? mesh.getTexCoord(tri->texdata[k]) : Vec3f(0, 0, 0);
        color = tri->data[k] < mesh.getNumColors() ? mesh.getColor(tri->data[k]) : Vec4f(1, 1, 1, 1);
        return true;
      }
    }
  }
  return false;
}

Material* materialOf(const Mesh& mesh, size_t sub){
  int index = mesh.getSubMeshes()[sub].material;
  return index >= 0 && index < (int)mesh.getMaterials().size() ? mesh.getMaterials()[(size_t)index] : nullptr;
}

//! a static mesh's mesh description from its package
std::vector<uint8_t> descriptionBytes(const std::string& name){
  Package package;
  EXPECT_TRUE(package.loadFile(TestEnv::dataFile("unreal_import/Content/Meshes/" + name))) << package.getError();
  Object object;
  package.readObject(0, object);
  std::vector<uint8_t> data;
  if (object.bulkData.empty()){
    ADD_FAILURE() << name << " has no bulk data";
    return data;
  }
  std::string error;
  EXPECT_TRUE(package.readBulkData(object.bulkData[0], data, &error)) << error;
  return data;
}

}

TEST(UnrealImport, MeshDescriptionsAreRead){
  std::vector<uint8_t> data = descriptionBytes("SM_Quads.uasset");
  MeshDescription md;
  std::string error;
  ASSERT_TRUE(readMeshDescription(data, md, error)) << error;
  ASSERT_EQ(md.positions.size(), 7u * 3);
  EXPECT_FLOAT_EQ(md.positions[3 * 6], 100);
  EXPECT_FLOAT_EQ(md.positions[3 * 6 + 1], 100);
  EXPECT_FLOAT_EQ(md.positions[3 * 6 + 2], 50);
  EXPECT_EQ(md.instanceVertices.size(), 7u);
  ASSERT_EQ(md.polygons.size(), 2u);
  EXPECT_EQ(md.polygons[0].corners, (std::vector<int32_t>{0, 1, 2, 3}));
  EXPECT_EQ(md.polygons[0].group, 0);
  EXPECT_EQ(md.polygons[1].corners, (std::vector<int32_t>{4, 5, 6}));
  EXPECT_EQ(md.polygons[1].group, 1);
  EXPECT_EQ(md.groupCount, 2);
  EXPECT_EQ(md.groupSlotNames, (std::vector<std::string>{"First", "Second"}));
  ASSERT_EQ(md.uvs.size(), 2u);
  EXPECT_FLOAT_EQ(md.uvs[0][2 * 2], 1);
  EXPECT_FLOAT_EQ(md.uvs[1][0], 0.5f);
  ASSERT_EQ(md.normals.size(), 7u * 3);
  EXPECT_FLOAT_EQ(md.normals[2], 1);
  ASSERT_EQ(md.colors.size(), 7u * 4);
  EXPECT_FLOAT_EQ(md.colors[4 + 1], 0.5f);
}

TEST(UnrealImport, DamagedMeshDescriptionsAreRefusedWithTheReason){
  std::vector<uint8_t> good = descriptionBytes("SM_Quads.uasset");
  auto refused = [](std::vector<uint8_t> data, const std::string& reason){
    MeshDescription md;
    std::string error;
    EXPECT_FALSE(readMeshDescription(data, md, error)) << reason;
    EXPECT_NE(error.find(reason), std::string::npos) << error;
    EXPECT_TRUE(md.positions.empty());
  };
  refused(std::vector<uint8_t>(good.begin(), good.end() - 4), "shorter than it says");
  std::vector<uint8_t> longer = good;
  longer.push_back(0);
  refused(longer, "1 bytes more than it says");
  // the vertices' bit array: 7 bits in one word at byte 4
  std::vector<uint8_t> removed = good;
  removed[4] &= ~1;
  refused(removed, "removed vertices");
  // the first vertex instance's vertex, after the instances' count and word (bytes 8 to 15)
  std::vector<uint8_t> badVertex = good;
  badVertex[16] = 99;
  refused(badVertex, "refers to vertex 99 of 7");
  refused(std::vector<uint8_t>(), "shorter than it says");
}

TEST(UnrealImport, ModelsTexturesAndTheReport){
  ImportOptions options;
  ImportReport report;
  fs::path dir = imported("plain", options, report);
  // the three meshes and Unreal's basic plane, which the level uses
  EXPECT_EQ(report.models, 4);
  EXPECT_EQ(report.materials, 3);
  EXPECT_EQ(report.textures, 5);
  ASSERT_EQ(report.errors.size(), 1u);
  EXPECT_NE(report.errors[0].find("/Game/Meshes/SM_Broken: its source geometry can't be read: the mesh description is shorter than it says"), std::string::npos) << report.errors[0];
  EXPECT_TRUE(has(report.notes, "/Engine/EngineMaterials/WorldGridMaterial: is outside the project's content"));
  EXPECT_TRUE(has(report.notes, "/Game/Materials/MI_Wall: its parameter \"Color\" isn't used"));
  EXPECT_TRUE(has(report.notes, "/Game/Meshes/SM_Quads: its second UV set (for lightmaps) is left out"));
  EXPECT_TRUE(has(report.notes, "/Game/Meshes/SM_Stale: SM_Panel.fbx isn't the file it was imported from (its MD5 differs)"));
  EXPECT_TRUE(has(report.notes, "/Game/Meshes/SM_Stale: its slot Only has no material: grey"));
  // a parameter the master doesn't have is Unreal's leftover, not worth a note
  EXPECT_FALSE(has(report.notes, "Not In Master"));
  EXPECT_TRUE(std::is_sorted(report.notes.begin(), report.notes.end()));

  EXPECT_TRUE(fs::exists(dir/"Meshes/SM_Panel.gltf"));
  EXPECT_TRUE(fs::exists(dir/"Meshes/SM_Panel.bin"));
  EXPECT_TRUE(fs::exists(dir/"Meshes/SM_Quads.gltf"));
  EXPECT_TRUE(fs::exists(dir/"Meshes/SM_Stale.gltf"));
  EXPECT_FALSE(fs::exists(dir/"Meshes/SM_Broken.gltf"));
  // only the textures the materials use
  EXPECT_FALSE(fs::exists(dir/"Textures/T_Unused_B.png"));
  EXPECT_FALSE(fs::exists(dir/"Textures/T_Leaf_A.png"));

  // stored blue first: red and blue swapped back; no alpha (CompressionNoAlpha)
  std::unique_ptr<Image> base = image(dir/"Textures/T_Wall_B.png");
  ASSERT_NE(base, nullptr);
  EXPECT_EQ(base->getWidth(), 4);
  EXPECT_EQ(base->getHeight(), 2);
  EXPECT_EQ(pixel(*base, 0, 0), (std::vector<int>{10, 20, 30}));
  EXPECT_EQ(pixel(*base, 3, 1), (std::vector<int>{200, 100, 50}));
  // the normal map with green turned over
  std::unique_ptr<Image> normal = image(dir/"Textures/T_Wall_N.png");
  ASSERT_NE(normal, nullptr);
  EXPECT_EQ(pixel(*normal, 1, 1), (std::vector<int>{128, 55, 255}));
  // occlusion, roughness, metalness and its alpha
  std::unique_ptr<Image> orm = image(dir/"Textures/T_Wall_ORM.png");
  ASSERT_NE(orm, nullptr);
  EXPECT_EQ(pixel(*orm, 0, 0), (std::vector<int>{255, 128, 0, 255}));
  EXPECT_EQ(pixel(*orm, 3, 0), (std::vector<int>{255, 128, 0, 0}));
  // 16 bits to 8, no cap
  std::unique_ptr<Image> big = image(dir/"Textures/T_Big_B.png");
  ASSERT_NE(big, nullptr);
  EXPECT_EQ(big->getWidth(), 8);
  EXPECT_EQ(pixel(*big, 7, 7), (std::vector<int>{128, 64, 32}));
  // a base colour with the alpha of the alpha mask (a raw G8 source)
  std::unique_ptr<Image> leaf = image(dir/"Textures/T_Wall_B_alpha_T_Leaf_A_r.png");
  ASSERT_NE(leaf, nullptr);
  EXPECT_EQ(pixel(*leaf, 1, 0), (std::vector<int>{200, 100, 50, 255}));
  EXPECT_EQ(pixel(*leaf, 2, 1), (std::vector<int>{200, 100, 50, 0}));
}

TEST(UnrealImport, GeometryInTheEnginesAxesAndSlotsInUnrealsOrder){
  ImportOptions options;
  ImportReport report;
  fs::path dir = imported("geometry", options, report);

  // SM_Panel from its FBX: the quad in slot Wall, the triangle in slot Leaf (the FBX's ns:Leaf, its first material)
  std::unique_ptr<ModelFile> panel = model(dir/"Meshes/SM_Panel.gltf");
  ASSERT_TRUE(panel && panel->getMeshes().size() == 1);
  const Mesh& p = *panel->getMeshes()[0];
  // Unreal makes its lightmap coordinates (bGenerateLightmapUVs by default), and so does the importer
  EXPECT_TRUE(p.hasLightmapCoords());
  ASSERT_EQ(p.getSubMeshes().size(), 2u);
  ASSERT_NE(materialOf(p, 0), nullptr);
  ASSERT_NE(materialOf(p, 1), nullptr);
  EXPECT_EQ(materialOf(p, 0)->getName(), "MI_WallChild");
  EXPECT_EQ(materialOf(p, 1)->getName(), "M_Leaf");
  Corners wall = cornersOf(p, p.getSubMeshes()[0]);
  Corners leaf = cornersOf(p, p.getSubMeshes()[1]);
  EXPECT_EQ(wall.triangles, 2);
  EXPECT_EQ(wall.facing, 2);
  EXPECT_EQ(leaf.triangles, 1);
  EXPECT_EQ(leaf.facing, 1);
  Vec3f uv;
  Vec4f color;
  // the FBX's texture coordinates count from the bottom; the model's, read back, from the top (glTF's)
  ASSERT_TRUE(cornerAt(p, Vec3f(2, 1, 0), uv, color));
  EXPECT_TRUE(sameUv(uv, 1, 0));
  ASSERT_TRUE(cornerAt(p, Vec3f(2, 0, 0), uv, color));
  EXPECT_TRUE(sameUv(uv, 1, 1));
  ASSERT_TRUE(cornerAt(p, Vec3f(0, 1, 1), uv, color));

  // SM_Quads from its mesh description: Unreal's (x, y, z) in cm is the engine's (x, z, y) in metres;
  // the sections put the quad (group 0) into slot Second and the triangle into slot First
  std::unique_ptr<ModelFile> quads = model(dir/"Meshes/SM_Quads.gltf");
  ASSERT_TRUE(quads && quads->getMeshes().size() == 1);
  const Mesh& q = *quads->getMeshes()[0];
  ASSERT_EQ(q.getSubMeshes().size(), 2u);
  // bGenerateLightmapUVs off: no lightmap coordinates
  EXPECT_FALSE(q.hasLightmapCoords());
  EXPECT_EQ(materialOf(q, 0)->getName(), "MI_Wall");
  EXPECT_EQ(materialOf(q, 1)->getName(), "WorldGridMaterial");
  Corners triangle = cornersOf(q, q.getSubMeshes()[0]);
  Corners quad = cornersOf(q, q.getSubMeshes()[1]);
  EXPECT_EQ(triangle.triangles, 1);
  EXPECT_EQ(quad.triangles, 2);
  EXPECT_EQ(quad.facing, 2);
  EXPECT_EQ(triangle.facing, 1);
  // the quad's normal is up
  EXPECT_TRUE(closeTo(q.getStoredNormal(q.getTriangleIndices(q.getSubMeshes()[1].offset / 3)->normdata[0]), Vec3f(0, 1, 0)));
  ASSERT_TRUE(cornerAt(q, Vec3f(1, 0.5f, 1), uv, color));
  // Unreal's texture coordinates count from the top, like the model's read back
  ASSERT_TRUE(cornerAt(q, Vec3f(1, 0, 0), uv, color));
  EXPECT_TRUE(sameUv(uv, 1, 0));
  // the vertex colours, linear in Unreal, sRGB in the engine
  EXPECT_FLOAT_EQ(color.w, 0.5f);
  ASSERT_TRUE(cornerAt(q, Vec3f(0, 0, 1), uv, color));
  EXPECT_NEAR(color.y, srgb(0.5f), 0.002f);
  EXPECT_NEAR(color.x, 0, 0.002f);
  EXPECT_TRUE(sameUv(uv, 0, 1));

  // the grey stand-in materials
  EXPECT_NEAR(materialOf(q, 1)->getDiffuse().r, 0.8f, 0.01f);
  std::unique_ptr<ModelFile> stale = model(dir/"Meshes/SM_Stale.gltf");
  ASSERT_TRUE(stale && stale->getMeshes().size() == 1);
  EXPECT_EQ(materialOf(*stale->getMeshes()[0], 0)->getName(), "Only");
}

TEST(UnrealImport, TheFbxAndTheMeshDescriptionGiveTheSameGeometry){
  ImportOptions options;
  ImportReport fromFbx, fromDescription;
  fs::path a = imported("fbx", options, fromFbx);
  options.meshDescriptionsOnly = true;
  fs::path b = imported("descriptions", options, fromDescription);
  EXPECT_FALSE(has(fromDescription.notes, "MD5"));
  std::unique_ptr<ModelFile> ma = model(a/"Meshes/SM_Panel.gltf");
  std::unique_ptr<ModelFile> mb = model(b/"Meshes/SM_Panel.gltf");
  ASSERT_TRUE(ma && mb && ma->getMeshes().size() == 1 && mb->getMeshes().size() == 1);
  const Mesh& pa = *ma->getMeshes()[0];
  const Mesh& pb = *mb->getMeshes()[0];
  ASSERT_EQ(pa.getSubMeshes().size(), pb.getSubMeshes().size());
  for (size_t s = 0; s < pa.getSubMeshes().size(); ++s){
    Corners ca = cornersOf(pa, pa.getSubMeshes()[s]);
    Corners cb = cornersOf(pb, pb.getSubMeshes()[s]);
    EXPECT_EQ(ca.corners, cb.corners) << "slot " << s;
    EXPECT_EQ(ca.facing, cb.facing) << "slot " << s;
    EXPECT_EQ(materialOf(pa, s)->getName(), materialOf(pb, s)->getName());
  }
}

TEST(UnrealImport, MaterialsAlongTheInstanceChain){
  ImportOptions options;
  ImportReport report;
  fs::path dir = imported("materials", options, report);
  std::unique_ptr<ModelFile> panel = model(dir/"Meshes/SM_Panel.gltf");
  ASSERT_TRUE(panel && panel->getMeshes().size() == 1);
  const Mesh& p = *panel->getMeshes()[0];
  // MI_WallChild: its own base colour, its parent's switch, the master's other textures
  Material* child = materialOf(p, 0);
  ASSERT_NE(child, nullptr);
  EXPECT_EQ(fileOf(child->getDiffuseTexture()), "T_Big_B.png");
  EXPECT_EQ(fileOf(child->getNormalTexture()), "T_Wall_N.png");
  EXPECT_EQ(fileOf(child->getMetallicRoughnessTexture()), "T_Wall_ORM.png");
  EXPECT_EQ(fileOf(child->getOcclusionTexture()), "T_Wall_ORM.png");
  EXPECT_FLOAT_EQ(child->getMetallic(), 1);
  EXPECT_FLOAT_EQ(child->getRoughness(), 1);
  // without a mapping the tint isn't known to be one
  EXPECT_NEAR(child->getDiffuse().r, 1, 0.01f);
  EXPECT_NEAR(child->getDiffuse().g, 1, 0.01f);
  EXPECT_EQ(child->getAlphaMode(), Material::AlphaMode::Opaque);
  EXPECT_FALSE(child->isDoubleSided());
  // M_Leaf: masked, two-sided, its alpha from the alpha mask
  Material* leaf = materialOf(p, 1);
  ASSERT_NE(leaf, nullptr);
  EXPECT_EQ(leaf->getAlphaMode(), Material::AlphaMode::Mask);
  EXPECT_FLOAT_EQ(leaf->getAlphaCutoff(), 0.4f);
  EXPECT_TRUE(leaf->isDoubleSided());
  EXPECT_EQ(fileOf(leaf->getDiffuseTexture()), "T_Wall_B_alpha_T_Leaf_A_r.png");
  // the textures are named after their files (no folders of this machine)
  std::ifstream in(dir/"Meshes/SM_Panel.gltf", std::ios::binary);
  std::string gltf((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  EXPECT_NE(gltf.find("\"uri\": \"../Textures/T_Big_B.png\""), std::string::npos);
  EXPECT_EQ(gltf.find(utf8(dir)), std::string::npos);
  EXPECT_EQ(gltf.find(utf8(fs::temp_directory_path())), std::string::npos);
}

TEST(UnrealImport, TheMappingAndTheTextureCap){
  ImportOptions options;
  options.mapping = mapping();
  options.maxTextureSize = 4;
  ImportReport report;
  fs::path dir = imported("mapping", options, report);
  // Color Overlay (MI_Wall's switch, also MI_WallChild's) tints with Color (linear (0.5, 0.25, 1))
  std::unique_ptr<ModelFile> panel = model(dir/"Meshes/SM_Panel.gltf");
  ASSERT_TRUE(panel && panel->getMeshes().size() == 1);
  Material* child = materialOf(*panel->getMeshes()[0], 0);
  ASSERT_NE(child, nullptr);
  EXPECT_NEAR(child->getDiffuse().r, srgb(0.5f), 0.01f);
  EXPECT_NEAR(child->getDiffuse().g, srgb(0.25f), 0.01f);
  EXPECT_NEAR(child->getDiffuse().b, 1, 0.01f);
  EXPECT_FALSE(has(report.notes, "MI_Wall: its parameter \"Color\" isn't used"));
  // a material's own rule, by its path
  Material* leaf = materialOf(*panel->getMeshes()[0], 1);
  ASSERT_NE(leaf, nullptr);
  EXPECT_FLOAT_EQ(leaf->getAlphaCutoff(), 0.25f);
  // its base colour's alpha, kept in the written file
  EXPECT_NEAR(leaf->getOpacity(), 0.6f, 1e-5f);
  // halved until it fits; the smaller ones stay
  std::unique_ptr<Image> big = image(dir/"Textures/T_Big_B.png");
  ASSERT_NE(big, nullptr);
  EXPECT_EQ(big->getWidth(), 4);
  EXPECT_EQ(big->getHeight(), 4);
  EXPECT_EQ(pixel(*big, 3, 3), (std::vector<int>{128, 64, 32}));
  std::unique_ptr<Image> base = image(dir/"Textures/T_Wall_B.png");
  ASSERT_NE(base, nullptr);
  EXPECT_EQ(base->getWidth(), 4);
}

//! the first node of that name in a level's JSON, depth first; nullptr if there is none
const JsonValue* nodeNamed(const JsonValue& nodes, const std::string& name){
  for (const JsonValue& node : nodes.getElements()){
    if (node["name"].getString() == name)
      return &node;
    if (const JsonValue* found = nodeNamed(node["children"], name))
      return found;
  }
  return nullptr;
}

std::vector<float> numbers(const JsonValue& array){
  std::vector<float> out;
  for (const JsonValue& v : array.getElements())
    out.push_back(v.getFloat());
  return out;
}

void expectNumbers(const JsonValue& array, const std::vector<float>& expected, const std::string& what){
  std::vector<float> got = numbers(array);
  ASSERT_EQ(got.size(), expected.size()) << what;
  for (size_t i = 0; i < got.size(); ++i)
    EXPECT_NEAR(got[i], expected[i], 1e-5f) << what << " [" << i << "]";
}

//! where a level node's -z axis points in the level (lights shine and cameras look along it)
Vec3f forwardOf(const SceneNode* node){
  Matrix m = node->getWorldTrafo();
  Vec3f a = m * Vec3f(0, 0, 0);
  Vec3f b = m * Vec3f(0, 0, -1);
  return b - a;
}

void expectNear(const Vec3f& got, const Vec3f& expected, const std::string& what){
  EXPECT_NEAR(got.x, expected.x, 1e-4f) << what;
  EXPECT_NEAR(got.y, expected.y, 1e-4f) << what;
  EXPECT_NEAR(got.z, expected.z, 1e-4f) << what;
}

TEST(UnrealImport, LevelsBecomeCgeLevels){
  fs::path dir = freshDir("level");
  ImportOptions options;
  // the models and textures by their paths in the file system, so Level loads them
  options.assetFolder = utf8(dir);
  // the lights' values below are worked out at 0.1 per lux
  options.lightScale = 0.1;
  ImportReport report;
  std::string error;
  ASSERT_TRUE(importProject(project(), utf8(dir), options, report, error)) << error;
  EXPECT_EQ(report.levels, 1);
  EXPECT_TRUE(has(report.notes, "/Game/Maps/L_Test: copies mirrored by a negative scale: 1"));
  EXPECT_TRUE(has(report.notes, "/Game/Maps/L_Test: rect lights made spot lights: 1"));
  EXPECT_TRUE(has(report.notes, "/Game/Maps/L_Test: its mesh /Engine/MapTemplates/SM_Template_Map_Floor is left out: it is outside the project's content"));
  EXPECT_TRUE(has(report.notes, "/Game/Maps/L_Test: left out: DecalActor (1), copies of meshes that aren't imported (1)"));
  EXPECT_TRUE(has(report.notes, "/Game/Maps/L_Test: the sky light Sky is the level's sky light"));
  EXPECT_TRUE(has(report.notes, "/Engine/BasicShapes/Plane: Unreal's basic shape, made by the importer"));
  EXPECT_TRUE(fs::exists(dir/"Engine/BasicShapes/Plane.gltf"));

  std::ifstream in(dir/"Maps/L_Test.json", std::ios::binary);
  std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
  JsonValue json;
  ASSERT_TRUE(JsonValue::parse(text, json));
  EXPECT_EQ(json["format"].getString(), "CGE level");
  const JsonValue& nodes = json["nodes"];
  // the top: the folders and the actors in the level's order; Floor (its mesh isn't
  // imported), Dirt (a decal) left out, Lamp below the actor it is attached to
  std::vector<std::string> top;
  for (const JsonValue& node : nodes.getElements())
    top.push_back(node["name"].getString());
  EXPECT_EQ(top, (std::vector<std::string>{"Props", "Mirror", "Sheet", "Bulb", "Spot", "Window", "Sun", "Sky", "Cameras", "Other", "Foliage", "Start"}));
  std::string root = utf8(dir) + "/";

  // a copy: (100, 200, 50) cm is (1, 0.5, 2) m, a turn of 90 degrees about Unreal's z (from
  // x to y) one of -90 about y, Unreal's (1, 2, 1) scale (1, 1, 2)
  const JsonValue& smallFolder = nodes[0]["children"][0];
  EXPECT_EQ(smallFolder["name"].getString(), "Small");
  const JsonValue& panel = smallFolder["children"][0];
  EXPECT_EQ(panel["name"].getString(), "Panel");
  EXPECT_EQ(panel["type"].getString(), "model");
  EXPECT_EQ(panel["model"].getString(), root + "Meshes/SM_Panel.gltf");
  expectNumbers(panel["translation"], {1, 0.5f, 2}, "Panel");
  expectNumbers(panel["rotation"], {0, -0.707107f, 0, 0.707107f}, "Panel");
  expectNumbers(panel["scale"], {1, 1, 2}, "Panel");
  // MI_Wall in its slot 0; its own M_Leaf in slot 1 isn't a change
  ASSERT_EQ(panel["materials"].size(), 1u);
  EXPECT_EQ(panel["materials"][0]["slot"].getInt(), 0);
  EXPECT_EQ(panel["materials"][0]["material"].getString(), "MI_Wall");
  // attached 100 cm above Panel's component: 1 m along Panel's y
  const JsonValue& lamp = panel["children"][0];
  EXPECT_EQ(lamp["name"].getString(), "Lamp");
  expectNumbers(lamp["translation"], {0, 1, 0}, "Lamp");
  expectNumbers(nodeNamed(nodes, "Mirror")->operator[]("scale"), {-1, 1, 1}, "Mirror");
  const JsonValue* sheet = nodeNamed(nodes, "Sheet");
  EXPECT_EQ((*sheet)["model"].getString(), root + "Engine/BasicShapes/Plane.gltf");
  EXPECT_EQ((*sheet)["materials"][0]["material"].getString(), "MI_Wall");

  // the level's material, MI_Wall as the meshes have it
  ASSERT_EQ(json["materials"].size(), 1u);
  const JsonValue& wall = json["materials"][0];
  EXPECT_EQ(wall["name"].getString(), "MI_Wall");
  EXPECT_EQ(wall["shading"].getString(), "metallicRoughness");
  EXPECT_EQ(wall["textures"]["baseColor"].getString(), root + "Textures/T_Wall_B.png");
  EXPECT_EQ(wall["textures"]["normal"].getString(), root + "Textures/T_Wall_N.png");

  // lights: 20 candelas at 0.1 per lux reach 2: a falloff of 1/(1 + 0.5 d^2); orange
  const JsonValue& bulb = *nodeNamed(nodes, "Bulb");
  EXPECT_EQ(bulb["light"]["type"].getString(), "point");
  expectNumbers(bulb["light"]["color"], {1, 0.501961f, 0}, "Bulb");
  EXPECT_NEAR(bulb["light"]["attenuation"].getFloat(), 0.5f, 1e-6f);
  expectNumbers(bulb["translation"], {0, 3, 0}, "Bulb");
  EXPECT_EQ(bulb["properties"]["intensity"].getString(), "20");
  EXPECT_NEAR(bulb["light"]["radius"].getFloat(), 5.0f, 1e-6f);
  EXPECT_TRUE(bulb["properties"]["radius"].isNull());
  EXPECT_EQ(bulb["properties"]["mobility"].getString(), "movable");
  EXPECT_EQ(bulb["properties"]["castShadows"].getString(), "false");
  EXPECT_FALSE(bulb["light"]["castShadows"].getBool(false));
  // 6250 unitless are 10 candelas; Unreal's defaults: stationary, casting shadows
  const JsonValue& spot = *nodeNamed(nodes, "Spot");
  EXPECT_EQ(spot["light"]["type"].getString(), "spot");
  EXPECT_NEAR(spot["light"]["attenuation"].getFloat(), 1.0f, 1e-6f);
  EXPECT_NEAR(spot["light"]["cutoff"].getFloat(), 30.0f, 1e-6f);
  EXPECT_EQ(spot["properties"]["intensity"].getString(), "10");
  EXPECT_EQ(spot["properties"]["mobility"].getString(), "stationary");
  EXPECT_EQ(spot["properties"]["castShadows"].getString(), "true");
  EXPECT_TRUE(spot["light"]["castShadows"].getBool(false));
  const JsonValue& window = *nodeNamed(nodes, "Window");
  EXPECT_EQ(window["light"]["type"].getString(), "spot");
  EXPECT_NEAR(window["light"]["cutoff"].getFloat(), 45.0f, 1e-6f);
  EXPECT_NEAR(window["light"]["attenuation"].getFloat(), 2.0f, 1e-6f);
  EXPECT_EQ(window["properties"]["sourceWidth"].getString(), "1");
  EXPECT_EQ(window["properties"]["sourceHeight"].getString(), "0.5");
  // a rect light's source: the radius of a disc of its area, 1 m by 0.5 m
  EXPECT_NEAR(window["light"]["sourceRadius"].getFloat(), std::sqrt(0.5f / 3.14159265f), 1e-5f);
  // the sun: Unreal's default 10 lux at 0.1 per lux, its colour; its scale left out
  const JsonValue& sun = *nodeNamed(nodes, "Sun");
  EXPECT_EQ(sun["light"]["type"].getString(), "directional");
  expectNumbers(sun["light"]["color"], {1, 0.501961f, 0}, "Sun");
  expectNumbers(sun["scale"], {1, 1, 1}, "Sun");
  // Unreal's sun is 0.5357 degrees across
  EXPECT_NEAR(sun["light"]["sourceRadius"].getFloat(), 0.26785f, 1e-5f);
  // a point light without a source size has none
  EXPECT_FALSE((*nodeNamed(nodes, "Bulb"))["light"].has("sourceRadius"));
  const JsonValue& sky = *nodeNamed(nodes, "Sky");
  EXPECT_EQ(sky["type"].getString(), "empty");
  EXPECT_EQ(sky["properties"]["light"].getString(), "sky");
  EXPECT_EQ(sky["properties"]["intensity"].getString(), "2");
  EXPECT_EQ(sky["properties"]["mobility"].getString(), "static");
  //the level's sky light: white, pi times the light scale (0.1) times its intensity
  EXPECT_NEAR(json["sky"]["color"][0].getFloat(), 1, 1e-5f);
  EXPECT_NEAR(json["sky"]["strength"].getFloat(), 0.62832f, 1e-4f);

  // cameras: 90 degrees across at an aspect of 2 are 2 atan(1/2) up; the first the start camera
  const JsonValue& shot = *nodeNamed(nodes, "Shot");
  EXPECT_EQ(shot["type"].getString(), "camera");
  EXPECT_NEAR(shot["camera"]["fov"].getFloat(), 53.1301f, 1e-3f);
  EXPECT_TRUE(shot["camera"]["start"].getBool());
  expectNumbers(shot["translation"], {-5, 1.7f, 0}, "Shot");
  const JsonValue& other = *nodeNamed(nodes, "Other");
  EXPECT_NEAR(other["camera"]["fov"].getFloat(), 35.9834f, 1e-3f);
  EXPECT_FALSE(other["camera"].has("start"));

  // the foliage's instances below a node of their mesh
  const JsonValue& foliage = *nodeNamed(nodes, "Foliage");
  ASSERT_EQ(foliage["children"].size(), 1u);
  const JsonValue& instances = foliage["children"][0];
  EXPECT_EQ(instances["name"].getString(), "SM_Panel");
  ASSERT_EQ(instances["children"].size(), 2u);
  expectNumbers(instances["children"][0]["translation"], {1, 0, 0}, "instance 0");
  expectNumbers(instances["children"][1]["translation"], {0, 0, 1}, "instance 1");
  expectNumbers(nodeNamed(nodes, "Start")->operator[]("translation"), {0, 0.9f, 0}, "Start");

  // Level reads it and writes it as it is
  Level level;
  ASSERT_TRUE(level.load(utf8(dir/"Maps/L_Test.json"), &error)) << error;
  EXPECT_TRUE(level.getWarnings().empty()) << level.getWarnings()[0];
  EXPECT_EQ(level.toJson().write(2), text);
  EXPECT_EQ(level.getModelFile(level.findNode("Panel"))->getMaterials().size(), 2u);
  EXPECT_EQ(level.getMaterial(level.findNode("Panel"), 0)->getName(), "MI_Wall");
  EXPECT_EQ(level.getMaterial(level.findNode("Panel"), 1)->getName(), "M_Leaf");
  EXPECT_NE(level.getMaterial(level.findNode("Sheet"), 0)->getDiffuseTexture(), nullptr);
  // where the lights shine and the cameras look: Unreal's x is the engine's x, its z the engine's y
  expectNear(forwardOf(level.findNode("Spot")), Vec3f(0, -1, 0), "Spot, pitched down");
  expectNear(forwardOf(level.findNode("Sun")), Vec3f(0.707107f, -0.707107f, 0), "Sun, 45 degrees down");
  expectNear(forwardOf(level.findNode("Shot")), Vec3f(1, 0, 0), "Shot, along x");
  expectNear(forwardOf(level.findNode("Window")), Vec3f(1, 0, 0), "Window, along x");
  Light* spotLight = level.getInfo(level.findNode("Spot"))->light;
  expectNear(spotLight->getDirection(), Vec3f(0, -1, 0), "the spot light's direction");
  EXPECT_EQ(level.getStartCamera(), level.findNode("Shot"));
}

TEST(UnrealImport, TheSameProjectGivesTheSameFiles){
  ImportOptions options;
  options.threads = 1;
  // the levels name the models by this folder, not by the target
  options.assetFolder = "imported";
  ImportReport ra, rb;
  fs::path a = imported("same_a", options, ra);
  options.threads = 4;
  fs::path b = imported("same_b", options, rb);
  EXPECT_EQ(ra.notes, rb.notes);
  EXPECT_EQ(ra.errors, rb.errors);
  size_t files = 0;
  for (const auto& entry : fs::recursive_directory_iterator(a)){
    if (!entry.is_regular_file())
      continue;
    ++files;
    fs::path other = b/fs::relative(entry.path(), a);
    std::ifstream fa(entry.path(), std::ios::binary), fb(other, std::ios::binary);
    std::string da((std::istreambuf_iterator<char>(fa)), std::istreambuf_iterator<char>());
    std::string db((std::istreambuf_iterator<char>(fb)), std::istreambuf_iterator<char>());
    EXPECT_TRUE(da == db) << utf8(entry.path());
  }
  // the models (with Unreal's plane) with their .bin, the textures, the level
  EXPECT_EQ(files, 4u * 2 + 5 + 1);
}

TEST(UnrealImport, WhatCantBeImportedIsSaid){
  ImportOptions options;
  ImportReport report;
  std::string error;
  EXPECT_FALSE(importProject(TestEnv::dataFile("unreal_import/nothing-here"), utf8(freshDir("missing")), options, report, error));
  EXPECT_FALSE(error.empty());
}

namespace{

std::string fileText(const fs::path& file){
  std::ifstream in(file, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

//! the files below a folder, relative to it, with '/', sorted
std::vector<std::string> filesBelow(const fs::path& dir){
  std::vector<std::string> files;
  for (const auto& entry : fs::recursive_directory_iterator(dir)){
    if (entry.is_regular_file())
      files.push_back(utf8(fs::relative(entry.path(), dir)));
  }
  std::sort(files.begin(), files.end());
  return files;
}

}

TEST(Importers, TheImporterIsFoundByTheSource){
  // the project's folder, its .uproject, a zip of a project
  Importer* importer = findImporter(project());
  ASSERT_NE(importer, nullptr);
  EXPECT_EQ(importer->getName(), "Unreal Engine 4");
  EXPECT_EQ(findImporter(TestEnv::dataFile("unreal_import/Test.uproject")), importer);
  EXPECT_EQ(findImporter(TestEnv::dataFile("unreal/project.zip")), importer);
  // not a project
  EXPECT_EQ(findImporter(TestEnv::dataFile("gltf")), nullptr);
  EXPECT_EQ(findImporter(TestEnv::dataFile("archive.zip")), nullptr);
  EXPECT_EQ(findImporter(TestEnv::dataFile("unreal_import/mapping.json")), nullptr);
  EXPECT_EQ(findImporter(TestEnv::dataFile("unreal_import/nothing-here")), nullptr);
  ASSERT_FALSE(getImporters().empty());
  EXPECT_EQ(getImporters()[0], importer);
  // the editor offers a mapping file for Unreal's importer only
  EXPECT_TRUE(importer->takesMapping());
}

TEST(UnrealImport, TheScanListsWhatTheProjectHolds){
  Importer* importer = findImporter(project());
  ASSERT_NE(importer, nullptr);
  ImportContents contents;
  ImportProgress progress;
  std::string error;
  ASSERT_TRUE(importer->scan(project(), contents, error, &progress)) << error;
  EXPECT_EQ(contents.kind, "Unreal Engine 4 project");
  EXPECT_EQ(contents.models, (std::vector<std::string>{"/Game/Meshes/SM_Broken", "/Game/Meshes/SM_Panel", "/Game/Meshes/SM_Quads",
                                                       "/Game/Meshes/SM_Stale"}));
  EXPECT_EQ(contents.materials, (std::vector<std::string>{"/Game/Materials/MI_Wall", "/Game/Materials/MI_WallChild",
                                                          "/Game/Materials/M_Leaf", "/Game/Materials/M_Master"}));
  EXPECT_EQ(contents.textures, (std::vector<std::string>{"/Game/Textures/T_Big_B", "/Game/Textures/T_Leaf_A", "/Game/Textures/T_Unused_B",
                                                         "/Game/Textures/T_Wall_B", "/Game/Textures/T_Wall_N", "/Game/Textures/T_Wall_ORM"}));
  EXPECT_EQ(contents.levels, (std::vector<std::string>{"/Game/Maps/L_Test"}));
  EXPECT_TRUE(contents.notes.empty());
  ImportProgress::State state = progress.get();
  EXPECT_EQ(state.done, state.total);
  EXPECT_EQ(state.total, 14u);

  // the .uproject gives the same
  ImportContents fromFile;
  ASSERT_TRUE(importer->scan(TestEnv::dataFile("unreal_import/Test.uproject"), fromFile, error)) << error;
  EXPECT_EQ(fromFile.models, contents.models);
  EXPECT_EQ(fromFile.levels, contents.levels);
  EXPECT_FALSE(importer->scan(TestEnv::dataFile("unreal_import/nothing-here"), fromFile, error));
  EXPECT_FALSE(error.empty());
}

TEST(UnrealImport, TheReportListsTheFilesWritten){
  ImportOptions options;
  ImportReport report;
  ImportProgress progress;
  fs::path dir = freshDir("files");
  std::string error;
  ASSERT_TRUE(findImporter(project())->run(project(), utf8(dir), options, report, error, &progress)) << error;
  EXPECT_FALSE(report.cancelled);
  EXPECT_EQ(report.files, filesBelow(dir));
  EXPECT_EQ(report.files.size(), (size_t)(report.models * 2 + report.textures + report.levels));
  ImportProgress::State state = progress.get();
  EXPECT_EQ(state.stage, "Writing the levels");
  EXPECT_EQ(state.done, 1u);
  EXPECT_EQ(state.total, 1u);
}

TEST(UnrealImport, TheSelectionChoosesModelsAndLevels){
  ImportOptions options;
  options.assetFolder = "imported";
  ImportReport all;
  fs::path full = imported("selection_all", options, all);

  // one model: with its materials' textures, without the level
  options.selection = {"/Game/Meshes/SM_Panel"};
  ImportReport one;
  fs::path dir = imported("selection_model", options, one);
  EXPECT_EQ(one.models, 1);
  EXPECT_EQ(one.levels, 0);
  EXPECT_TRUE(one.errors.empty());
  EXPECT_EQ(one.files, filesBelow(dir));
  EXPECT_TRUE(fs::exists(dir/"Meshes/SM_Panel.gltf"));
  EXPECT_FALSE(fs::exists(dir/"Meshes/SM_Quads.gltf"));
  EXPECT_FALSE(fs::exists(dir/"Maps/L_Test.json"));
  for (const std::string& file : one.files)
    EXPECT_TRUE(fileText(dir/file) == fileText(full/file)) << file;

  // the level: with the models it places (SM_Panel, SM_Quads, Unreal's plane), not SM_Stale; the same level as from the whole project
  options.selection = {"/Game/Maps/L_Test"};
  ImportReport level;
  dir = imported("selection_level", options, level);
  EXPECT_EQ(level.levels, 1);
  EXPECT_EQ(level.models, 3);
  EXPECT_TRUE(fs::exists(dir/"Meshes/SM_Panel.gltf"));
  EXPECT_TRUE(fs::exists(dir/"Meshes/SM_Quads.gltf"));
  EXPECT_TRUE(fs::exists(dir/"Engine/BasicShapes/Plane.gltf"));
  EXPECT_FALSE(fs::exists(dir/"Meshes/SM_Stale.gltf"));
  EXPECT_EQ(level.files, filesBelow(dir));
  for (const std::string& file : level.files)
    EXPECT_TRUE(fileText(dir/file) == fileText(full/file)) << file;

  // what isn't a model or level of the project is said
  options.selection = {"/Game/Materials/MI_Wall", "/Game/Meshes/SM_Missing", "/Game/Meshes/SM_Stale"};
  ImportReport wrong;
  dir = imported("selection_wrong", options, wrong);
  EXPECT_EQ(wrong.models, 1);
  EXPECT_TRUE(has(wrong.errors, "/Game/Materials/MI_Wall: isn't a static mesh (MaterialInstanceConstant)"));
  EXPECT_TRUE(has(wrong.errors, "/Game/Meshes/SM_Missing: isn't in the project"));
}

TEST(UnrealImport, ACancelledImportStops){
  ImportOptions options;
  ImportReport report;
  ImportProgress progress;
  progress.cancel();
  fs::path dir = freshDir("cancelled");
  std::string error;
  ASSERT_TRUE(importProject(project(), utf8(dir), options, report, error, &progress)) << error;
  EXPECT_TRUE(report.cancelled);
  EXPECT_EQ(report.models, 0);
  EXPECT_EQ(report.materials, 0);
  EXPECT_TRUE(report.files.empty());
  EXPECT_TRUE(filesBelow(dir).empty());
}

TEST(UnrealImport, SamplesImportOrSayWhy){
  // CGE_UNREAL_SAMPLES: a project folder or a zip of one; imported from the
  // FBX files and from the mesh descriptions, the two compared
  const char* samples = getenv("CGE_UNREAL_SAMPLES");
  if (!samples)
    GTEST_SKIP() << "CGE_UNREAL_SAMPLES isn't set";
  ImportOptions options;
  ImportReport fromFbx, fromDescription;
  fs::path a = freshDir("samples_fbx");
  fs::path b = freshDir("samples_descriptions");
  std::string error;
  ASSERT_TRUE(importProject(samples, utf8(a), options, fromFbx, error)) << error;
  options.meshDescriptionsOnly = true;
  ASSERT_TRUE(importProject(samples, utf8(b), options, fromDescription, error)) << error;
  for (const std::string& e : fromFbx.errors)
    printf("not imported: %s\n", e.c_str());
  printf("%d models, %d materials, %d textures; %zu notes, %zu not imported\n", fromFbx.models, fromFbx.materials, fromFbx.textures,
         fromFbx.notes.size(), fromFbx.errors.size());
  EXPECT_EQ(fromFbx.models, fromDescription.models);
  // the same corners (position, normal, texture coordinate) in the same slots;
  // the triangles may differ where a quad was cut along the other diagonal,
  // and the FBX may have a few more: zero-area and sliver triangles of its
  // polygons that Unreal's own triangulation left out (under 1%)
  size_t compared = 0, differing = 0;
  for (const auto& entry : fs::recursive_directory_iterator(a)){
    if (entry.path().extension() != ".gltf")
      continue;
    fs::path other = b/fs::relative(entry.path(), a);
    std::unique_ptr<ModelFile> ma = ModelFile::load(utf8(entry.path()));
    std::unique_ptr<ModelFile> mb = ModelFile::load(utf8(other));
    ASSERT_TRUE(ma && mb) << utf8(entry.path());
    const Mesh& pa = *ma->getMeshes()[0];
    const Mesh& pb = *mb->getMeshes()[0];
    ++compared;
    bool same = pa.getSubMeshes().size() == pb.getSubMeshes().size();
    for (size_t s = 0; same && s < pa.getSubMeshes().size(); ++s){
      Corners ca = cornersOf(pa, pa.getSubMeshes()[s]);
      Corners cb = cornersOf(pb, pb.getSubMeshes()[s]);
      if (ca.triangles != cb.triangles)
        printf("%s, slot %zu: %d triangles from the FBX, %d from the description\n", utf8(entry.path().filename()).c_str(), s, ca.triangles, cb.triangles);
      int extra = ca.triangles - cb.triangles;
      std::vector<std::array<float, 8>> ra = rawCorners(pa, pa.getSubMeshes()[s]), rb = rawCorners(pb, pb.getSubMeshes()[s]);
      same = extra >= 0 && extra * 100 <= ca.triangles && materialOf(pa, s)->getName() == materialOf(pb, s)->getName() &&
             unmatched(rb, ra) == 0 && unmatched(ra, rb) <= (size_t)extra * 3;
    }
    if (!same){
      printf("differs: %s\n", utf8(entry.path().filename()).c_str());
      ++differing;
    }
  }
  printf("%zu models compared, %zu differ\n", compared, differing);
  EXPECT_EQ(differing, 0u);
}
