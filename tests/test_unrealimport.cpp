// Unreal::importProject: the small project in tests/data/unreal_import
// (written by make_fixtures.py, ue_import_project) imported as glTF models
// and PNG textures: the geometry (from the FBX and from the mesh
// description, converted to the engine's axes and metres), the material
// slots, the materials (the parameters along an instance chain, the
// mapping), the textures (channels, normal maps, 16 bits, the size cap,
// alpha from another texture), the report; and readMeshDescription on good
// and damaged data. CGE_UNREAL_SAMPLES (a project folder or zip) imports a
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
#include <renderer/material.h>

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
  EXPECT_EQ(report.models, 3);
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

TEST(UnrealImport, TheSameProjectGivesTheSameFiles){
  ImportOptions options;
  options.threads = 1;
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
  EXPECT_EQ(files, 3u * 2 + 5);
}

TEST(UnrealImport, WhatCantBeImportedIsSaid){
  ImportOptions options;
  ImportReport report;
  std::string error;
  EXPECT_FALSE(importProject(TestEnv::dataFile("unreal_import/nothing-here"), utf8(freshDir("missing")), options, report, error));
  EXPECT_FALSE(error.empty());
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
