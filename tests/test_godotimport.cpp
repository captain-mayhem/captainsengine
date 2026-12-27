// Godot::importProject: a Godot 4 project, written by these tests into a
// temporary folder (its glTF file made with ModelFile, its scenes as text),
// imported as glTF models and CGE levels; the same from a zip, with a
// selection and with a texture limit; and, if CGE_GODOT_SAMPLES names a
// Godot project, that project imported.

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <image/image.h>
#include <image/loader.h>
#include <game/project.h>
#include <import/godot/importer.h>
#include <io/json.h>
#include <io/ZipWriter.h>
#include <mesh/mesh.h>
#include <mesh/model.h>
#include <mesh/modelfile.h>
#include <renderer/level.h>
#include <renderer/material.h>
#include <renderer/scenenode.h>

using namespace CGE;
namespace fs = std::filesystem;

namespace{

std::string utf8(const fs::path& p){
  std::u8string s = p.generic_u8string();
  return std::string(s.begin(), s.end());
}

void writeText(const fs::path& file, const std::string& text){
  fs::create_directories(file.parent_path());
  std::ofstream out(file, std::ios::binary);
  out << text;
}

std::string readText(const fs::path& file){
  std::ifstream in(file, std::ios::binary);
  return std::string((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

//! a mesh of one triangle per submesh, each with a material of its own
void addMesh(ModelFile& model, const std::string& name, int submeshes){
  std::unique_ptr<Mesh> mesh(new Mesh());
  mesh->setName(name);
  for (int s = 0; s < submeshes; ++s){
    int base = mesh->getNumVertices();
    mesh->addVertex((float)s, 0, 0);
    mesh->addVertex((float)s + 1, 0, 0);
    mesh->addVertex((float)s, 1, 0);
    for (int k = 0; k < 3; ++k)
      mesh->addNormal(0, 0, 1);
    // v from the top
    mesh->addTexCoord(0.25f, 1 - 0.125f);
    mesh->addTexCoord(0.75f, 1 - 0.125f);
    mesh->addTexCoord(0.25f, 1 - 0.875f);
    mesh->addTriangle(base, base + 1, base + 2, base, base + 1, base + 2, base, base + 1, base + 2);
    std::unique_ptr<Material> m(new Material("GltfMaterial" + std::to_string(s)));
    m->setShading(Material::Shading::MetallicRoughness);
    int index = mesh->addMaterial(model.addMaterial(std::move(m)), false);
    mesh->addSubMesh(s, 1, index);
  }
  Model* node = new Model(model.addMesh(std::move(mesh)));
  node->setName(name);
  model.getRoot()->addChild(node);
}

//! the Godot project of these tests, in a folder below the temporary folder
fs::path makeProject(const std::string& name){
  fs::path dir = fs::temp_directory_path() / "cge_test_godotimport" / name;
  fs::remove_all(dir);
  fs::create_directories(dir);
  writeText(dir / "project.godot",
    "; Engine configuration file.\n"
    "config_version=5\n"
    "\n"
    "[application]\n"
    "config/name=\"Fixture\"\n"
    "config/features=PackedStringArray(\"4.3\", \"Forward Plus\")\n");
  // the art: a glTF file with two meshes, one that no scene uses, an image
  {
    std::unique_ptr<ModelFile> kit = ModelFile::create();
    addMesh(*kit, "Rock.001", 2);
    addMesh(*kit, "Crate", 1);
    fs::create_directories(dir / "art");
    EXPECT_TRUE(kit->save(utf8(dir / "art/kit.glb")));
    std::unique_ptr<ModelFile> extra = ModelFile::create();
    addMesh(*extra, "Extra", 1);
    EXPECT_TRUE(extra->save(utf8(dir / "art/extra.glb")));
  }
  Image moss(4, 8, 8);
  for (int i = 0; i < 8 * 8 * 4; ++i)
    moss.getData()[i] = (unsigned char)(i % 4 == 3 ? 255 : 40 * (i % 4));
  EXPECT_TRUE(moss.savePng(utf8(dir / "art/moss.png")));
  writeText(dir / "art/moss.png.import", "[remap]\n\nimporter=\"texture\"\nuid=\"uid://mosspng\"\n");
  writeText(dir / "sounds/ping.wav", "RIFF....WAVE");
  writeText(dir / "scripts/walker.gd", "extends Node3D\n");
  writeText(dir / ".godot/imported/kit.glb-123.scn", "binary");
  // the kit's meshes get lightmap coordinates ("Static Lightmaps")
  writeText(dir / "art/kit.glb.import", "[remap]\n\nimporter=\"scene\"\n\n[params]\n\nmeshes/light_baking=2\n");

  writeText(dir / "materials/moss.tres",
    "[gd_resource type=\"StandardMaterial3D\" load_steps=2 format=3 uid=\"uid://mossmat\"]\n"
    "\n"
    "[ext_resource type=\"Texture2D\" uid=\"uid://mosspng\" path=\"res://art/moss.png\" id=\"1_moss\"]\n"
    "\n"
    "[resource]\n"
    "resource_name = \"Moss\"\n"
    "albedo_texture = ExtResource(\"1_moss\")\n"
    "roughness = 0.6\n"
    "uv1_scale = Vector3(2, 2, 2)\n");

  // the models: a mesh with two surfaces, one found by the mesh's name alone, one without its glTF
  writeText(dir / "props/rock.tscn",
    "[gd_scene load_steps=4 format=4 uid=\"uid://rock\"]\n"
    "\n"
    "[sub_resource type=\"StandardMaterial3D\" id=\"Mat_A\"]\n"
    "resource_name = \"Bark\"\n"
    "cull_mode = 2\n"
    "albedo_color = Color(0.5, 0.25, 0.125, 1)\n"
    "metallic = 0.2\n"
    "roughness = 0.7\n"
    "\n"
    "[sub_resource type=\"StandardMaterial3D\" id=\"Mat_B\"]\n"
    "resource_name = \"Leaves\"\n"
    "transparency = 2\n"
    "alpha_scissor_threshold = 0.3\n"
    "albedo_color = Color(0.2, 0.6, 0.1, 0.5)\n"
    "emission_enabled = true\n"
    "emission = Color(1, 0, 0, 1)\n"
    "emission_energy_multiplier = 2.0\n"
    "\n"
    "[sub_resource type=\"ArrayMesh\" id=\"ArrayMesh_1\"]\n"
    "resource_name = \"kit_Rock_001\"\n"
    "_surfaces = [{\n"
    "\"format\": 34896613399,\n"
    "\"index_count\": 3,\n"
    "\"material\": SubResource(\"Mat_A\"),\n"
    "\"name\": \"Bark\",\n"
    "\"primitive\": 3,\n"
    "\"vertex_count\": 3\n"
    "}, {\n"
    "\"format\": 34896613399,\n"
    "\"index_count\": 3,\n"
    "\"material\": SubResource(\"Mat_B\"),\n"
    "\"name\": \"Leaves\",\n"
    "\"primitive\": 3,\n"
    "\"vertex_count\": 3\n"
    "}]\n"
    "\n"
    "[node name=\"Rock\" type=\"MeshInstance3D\"]\n"
    "mesh = SubResource(\"ArrayMesh_1\")\n"
    "\n"
    "[node name=\"Body\" type=\"Marker3D\" parent=\".\"]\n");
  // the material by its uid only
  writeText(dir / "props/crate.tscn",
    "[gd_scene load_steps=3 format=3 uid=\"uid://crate\"]\n"
    "\n"
    "[ext_resource type=\"Material\" uid=\"uid://mossmat\" id=\"1_moss\"]\n"
    "\n"
    "[sub_resource type=\"ArrayMesh\" id=\"ArrayMesh_2\"]\n"
    "resource_name = \"Crate\"\n"
    "_surfaces = [{\n"
    "\"material\": ExtResource(\"1_moss\"),\n"
    "\"primitive\": 3\n"
    "}]\n"
    "\n"
    "[node name=\"Crate\" type=\"MeshInstance3D\"]\n"
    "mesh = SubResource(\"ArrayMesh_2\")\n");
  writeText(dir / "props/lost.tscn",
    "[gd_scene load_steps=2 format=3]\n"
    "\n"
    "[sub_resource type=\"ArrayMesh\" id=\"ArrayMesh_3\"]\n"
    "resource_name = \"nothing_Here\"\n"
    "\n"
    "[node name=\"Lost\" type=\"MeshInstance3D\"]\n"
    "mesh = SubResource(\"ArrayMesh_3\")\n");
  writeText(dir / "ui/menu.tscn",
    "[gd_scene format=3]\n"
    "\n"
    "[node name=\"Menu\" type=\"Control\"]\n");
  // a scene that is instanced and taken in: a walker with its camera
  writeText(dir / "actors/walker.tscn",
    "[gd_scene load_steps=2 format=3]\n"
    "\n"
    "[ext_resource type=\"Script\" path=\"res://scripts/walker.gd\" id=\"1_walk\"]\n"
    "\n"
    "[node name=\"Walker\" type=\"CharacterBody3D\"]\n"
    "script = ExtResource(\"1_walk\")\n"
    "\n"
    "[node name=\"Head\" type=\"Node3D\" parent=\".\"]\n"
    "transform = Transform3D(1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 1.5, 0)\n"
    "\n"
    "[node name=\"Camera3D\" type=\"Camera3D\" parent=\"Head\"]\n"
    "fov = 60.0\n");
  // the level
  writeText(dir / "levels/main.tscn",
    "[gd_scene load_steps=9 format=3]\n"
    "\n"
    "[ext_resource type=\"PackedScene\" path=\"res://props/rock.tscn\" id=\"1_rock\"]\n"
    "[ext_resource type=\"PackedScene\" path=\"res://props/crate.tscn\" id=\"2_crate\"]\n"
    "[ext_resource type=\"PackedScene\" path=\"res://actors/walker.tscn\" id=\"3_walker\"]\n"
    "\n"
    "[sub_resource type=\"StandardMaterial3D\" id=\"Water\"]\n"
    "resource_name = \"Water\"\n"
    "transparency = 1\n"
    "albedo_color = Color(0.2, 0.4, 1, 0.5)\n"
    "\n"
    "[sub_resource type=\"PlaneMesh\" id=\"PlaneMesh_1\"]\n"
    "material = SubResource(\"Water\")\n"
    "size = Vector2(4, 6)\n"
    "\n"
    "[sub_resource type=\"BoxMesh\" id=\"BoxMesh_1\"]\n"
    "\n"
    "[sub_resource type=\"SphereMesh\" id=\"Sphere\"]\n"
    "radius = 1.0\n"
    "height = 2.0\n"
    "radial_segments = 16\n"
    "rings = 8\n"
    "\n"
    "[sub_resource type=\"CylinderMesh\" id=\"Cylinder\"]\n"
    "top_radius = 0.25\n"
    "radial_segments = 12\n"
    "\n"
    "[sub_resource type=\"CapsuleMesh\" id=\"Capsule\"]\n"
    "radius = 0.25\n"
    "height = 1.5\n"
    "\n"
    "[sub_resource type=\"Environment\" id=\"Env\"]\n"
    "ambient_light_source = 2\n"
    "ambient_light_color = Color(0.1, 0.2, 0.3, 1)\n"
    "ambient_light_energy = 2.0\n"
    "\n"
    "[node name=\"Main\" type=\"Node3D\"]\n"
    "\n"
    "[node name=\"Rock\" parent=\".\" instance=ExtResource(\"1_rock\")]\n"
    "transform = Transform3D(0, 0, 1, 0, 1, 0, -1, 0, 0, 1, 2, 3)\n"
    "\n"
    "[node name=\"Marker\" type=\"Node3D\" parent=\"Rock\"]\n"
    "\n"
    "[node name=\"Crate\" parent=\".\" instance=ExtResource(\"2_crate\")]\n"
    "\n"
    "[node name=\"Ground\" type=\"Node3D\" parent=\".\"]\n"
    "\n"
    "[node name=\"Floor\" type=\"MeshInstance3D\" parent=\"Ground\"]\n"
    "mesh = SubResource(\"PlaneMesh_1\")\n"
    "\n"
    "[node name=\"Box\" type=\"MeshInstance3D\" parent=\".\"]\n"
    "mesh = SubResource(\"BoxMesh_1\")\n"
    "\n"
    "[node name=\"Ball\" type=\"MeshInstance3D\" parent=\".\"]\n"
    "mesh = SubResource(\"Sphere\")\n"
    "\n"
    "[node name=\"Pipe\" type=\"MeshInstance3D\" parent=\".\"]\n"
    "mesh = SubResource(\"Cylinder\")\n"
    "\n"
    "[node name=\"Pill\" type=\"MeshInstance3D\" parent=\".\"]\n"
    "mesh = SubResource(\"Capsule\")\n"
    "\n"
    "[node name=\"Sun\" type=\"DirectionalLight3D\" parent=\".\"]\n"
    "light_color = Color(1, 0.5, 0.25, 1)\n"
    "light_energy = 2.0\n"
    "shadow_enabled = true\n"
    "\n"
    "[node name=\"Bulb\" type=\"OmniLight3D\" parent=\".\"]\n"
    "omni_range = 8.0\n"
    "light_size = 0.2\n"
    "\n"
    "[node name=\"Spot\" type=\"SpotLight3D\" parent=\".\"]\n"
    "spot_angle = 30.0\n"
    "\n"
    "[node name=\"Env\" type=\"WorldEnvironment\" parent=\".\"]\n"
    "environment = SubResource(\"Env\")\n"
    "\n"
    "[node name=\"Hero\" parent=\".\" instance=ExtResource(\"3_walker\")]\n"
    "transform = Transform3D(1, 0, 0, 0, 1, 0, 0, 0, 1, 5, 0, 0)\n"
    "\n"
    "[node name=\"Lamp\" type=\"Node3D\" parent=\"Hero/Head\"]\n");
  return dir;
}

fs::path targetFolder(const std::string& name){
  fs::path dir = fs::temp_directory_path() / "cge_test_godotimport" / ("out_" + name);
  fs::remove_all(dir);
  return dir;
}

bool hasLine(const std::vector<std::string>& lines, const std::string& part){
  for (const std::string& line : lines){
    if (line.find(part) != std::string::npos)
      return true;
  }
  return false;
}

std::string joined(const std::vector<std::string>& lines){
  std::string out;
  for (const std::string& line : lines)
    out += line + "\n";
  return out;
}

//! a level's node by its name, depth first; nullptr if there is none
const JsonValue* findNode(const JsonValue& nodes, const std::string& name){
  for (const JsonValue& node : nodes.getElements()){
    if (node["name"].getString() == name)
      return &node;
    if (const JsonValue* found = findNode(node["children"], name))
      return found;
  }
  return nullptr;
}

std::vector<float> numbers(const JsonValue& v){
  std::vector<float> out;
  for (const JsonValue& e : v.getElements())
    out.push_back(e.getFloat());
  return out;
}

}

TEST(GodotImport, ImportsModelsAndLevels){
  fs::path project = makeProject("full");
  fs::path target = targetFolder("full");
  ImportOptions options;
  options.assetFolder = "assets/fixture";
  ImportReport report;
  std::string error;
  ASSERT_TRUE(Godot::importProject(utf8(project), utf8(target), options, report, error)) << error;
  EXPECT_FALSE(report.cancelled);

  // the files: the models of the scenes and of the level's own meshes, the levels, the copies
  std::vector<std::string> expected = {
    "actors/walker.json", "art/extra.glb", "art/moss.png",
    "levels/main.json", "levels/main_Box.gltf", "levels/main_Box.bin", "levels/main_Ground_Floor.gltf", "levels/main_Ground_Floor.bin",
    "levels/main_Ball.gltf", "levels/main_Ball.bin", "levels/main_Pipe.gltf", "levels/main_Pipe.bin", "levels/main_Pill.gltf", "levels/main_Pill.bin",
    "props/crate.bin", "props/crate.gltf", "props/rock.bin", "props/rock.gltf", "sounds/ping.wav"};
  std::sort(expected.begin(), expected.end());
  EXPECT_EQ(expected, report.files) << joined(report.files);
  EXPECT_EQ(8, report.models);
  EXPECT_EQ(2, report.levels);
  EXPECT_EQ(1, report.textures);
  // Bark, Leaves, Moss, Water (the box's default material isn't counted)
  EXPECT_EQ(4, report.materials);

  EXPECT_TRUE(hasLine(report.errors, "res://props/lost.tscn: the mesh nothing_Here isn't in a glTF file")) << joined(report.errors);
  EXPECT_TRUE(hasLine(report.errors, "res://props/lost.tscn: has no mesh that can be imported")) << joined(report.errors);
  EXPECT_EQ(2u, report.errors.size()) << joined(report.errors);
  EXPECT_TRUE(hasLine(report.notes, "res://ui/menu.tscn: has no 3D nodes: left out")) << joined(report.notes);
  EXPECT_TRUE(hasLine(report.notes, "res://materials/moss.tres: its UV scale and offset are left out")) << joined(report.notes);
  EXPECT_TRUE(hasLine(report.notes, "res://props/rock.tscn: plain nodes in place of: Marker3D (1)")) << joined(report.notes);
  EXPECT_TRUE(hasLine(report.notes, "res://levels/main.tscn: the light Sun is brighter than the engine's lights go")) << joined(report.notes);
  EXPECT_TRUE(hasLine(report.notes, "res://levels/main.tscn: plain nodes with their class in place of: WorldEnvironment (1)"))
    << joined(report.notes);

  // the rock: the glTF mesh's geometry with the scene's materials
  std::string loadError;
  std::unique_ptr<ModelFile> rock = ModelFile::load(utf8(target / "props/rock.gltf"), &loadError);
  ASSERT_TRUE(rock) << loadError;
  ASSERT_EQ(1u, rock->getMeshes().size());
  const Mesh& mesh = *rock->getMeshes()[0];
  EXPECT_EQ(2, mesh.getNumTriangles());
  std::unique_ptr<ModelFile> kit = ModelFile::load(utf8(project / "art/kit.glb"));
  ASSERT_TRUE(kit);
  const Mesh& source = *kit->getMeshes()[0];
  // the same corners (the vertices split at the lightmap's seams)
  for (int t = 0; t < 2; ++t){
    for (int k = 0; k < 3; ++k){
      const Triangle* from = source.getTriangleIndices(t);
      const Triangle* to = mesh.getTriangleIndices(t);
      EXPECT_EQ(source.getVertex(from->data[k]).x, mesh.getVertex(to->data[k]).x);
      EXPECT_EQ(source.getVertex(from->data[k]).y, mesh.getVertex(to->data[k]).y);
      EXPECT_FLOAT_EQ(source.getTexCoord(from->texdata[k]).x, mesh.getTexCoord(to->texdata[k]).x);
      EXPECT_FLOAT_EQ(source.getTexCoord(from->texdata[k]).y, mesh.getTexCoord(to->texdata[k]).y);
    }
  }
  // the import settings' "Static Lightmaps": Godot's lightmap coordinates, here made by the importer
  EXPECT_FALSE(source.hasLightmapCoords());
  EXPECT_TRUE(mesh.hasLightmapCoords());
  ASSERT_EQ(2u, mesh.getSubMeshes().size());
  const Material* bark = mesh.getMaterials()[(size_t)mesh.getSubMeshes()[0].material];
  const Material* leaves = mesh.getMaterials()[(size_t)mesh.getSubMeshes()[1].material];
  EXPECT_EQ("Bark", bark->getName());
  EXPECT_NEAR(0.5f, bark->getDiffuse().r, 0.01f);
  EXPECT_NEAR(0.25f, bark->getDiffuse().g, 0.01f);
  EXPECT_NEAR(0.7f, bark->getRoughness(), 1e-4f);
  EXPECT_NEAR(0.2f, bark->getMetallic(), 1e-4f);
  EXPECT_TRUE(bark->isDoubleSided());
  EXPECT_EQ(Material::AlphaMode::Opaque, bark->getAlphaMode());
  EXPECT_EQ("Leaves", leaves->getName());
  EXPECT_EQ(Material::AlphaMode::Mask, leaves->getAlphaMode());
  EXPECT_NEAR(0.3f, leaves->getAlphaCutoff(), 1e-4f);
  EXPECT_NEAR(0.5f, leaves->getOpacity(), 1e-4f);
  EXPECT_FALSE(leaves->isDoubleSided());
  EXPECT_NEAR(1.0f, leaves->getEmissive().r, 0.01f);
  EXPECT_NEAR(2.0f, leaves->getEmissiveStrength(), 1e-4f);
  // Godot's default roughness
  EXPECT_NEAR(1.0f, leaves->getRoughness(), 1e-4f);
  // and its default diffuse light, through the glTF file
  EXPECT_EQ(Material::DiffuseModel::Burley, leaves->getDiffuseModel());

  // the crate: its material from the .tres, found by its uid, with the image
  std::unique_ptr<ModelFile> crate = ModelFile::load(utf8(target / "props/crate.gltf"), &loadError);
  ASSERT_TRUE(crate) << loadError;
  const Mesh& crateMesh = *crate->getMeshes()[0];
  const Material* moss = crateMesh.getMaterials()[(size_t)crateMesh.getSubMeshes()[0].material];
  EXPECT_EQ("Moss", moss->getName());
  EXPECT_NEAR(0.6f, moss->getRoughness(), 1e-4f);
  ASSERT_TRUE(moss->getDiffuseTexture());
  EXPECT_NE(std::string::npos, moss->getDiffuseTexture()->getPath().find("art/moss.png"));
  EXPECT_NE(std::string::npos, readText(target / "props/crate.gltf").find("\"../art/moss.png\""));

  // the floor: Godot's plane, 4 by 6, facing up
  std::unique_ptr<ModelFile> floor = ModelFile::load(utf8(target / "levels/main_Ground_Floor.gltf"), &loadError);
  ASSERT_TRUE(floor) << loadError;
  BBox bounds = floor->getBounds();
  EXPECT_NEAR(4.0f, bounds.getMax().x - bounds.getMin().x, 1e-4f);
  EXPECT_NEAR(0.0f, bounds.getMax().y - bounds.getMin().y, 1e-4f);
  EXPECT_NEAR(6.0f, bounds.getMax().z - bounds.getMin().z, 1e-4f);
  ASSERT_EQ(1u, floor->getMeshes().size());
  EXPECT_EQ(2, floor->getMeshes()[0]->getNumTriangles());
  EXPECT_NEAR(1.0f, floor->getMeshes()[0]->getStoredNormal(0).y, 1e-4f);
  std::unique_ptr<ModelFile> box = ModelFile::load(utf8(target / "levels/main_Box.gltf"), &loadError);
  ASSERT_TRUE(box) << loadError;
  EXPECT_EQ(12, box->getMeshes()[0]->getNumTriangles());
  EXPECT_NEAR(1.0f, box->getBounds().getMax().y - box->getBounds().getMin().y, 1e-4f);

  // the round shapes: their sizes, and normals facing outward
  struct Shape{
    const char* file;
    float width, height;
  };
  for (const Shape& shape : {Shape{"levels/main_Ball.gltf", 2, 2}, Shape{"levels/main_Pipe.gltf", 1, 2}, Shape{"levels/main_Pill.gltf", 0.5f, 1.5f}}){
    std::unique_ptr<ModelFile> round = ModelFile::load(utf8(target / shape.file), &loadError);
    ASSERT_TRUE(round) << loadError;
    BBox b = round->getBounds();
    // faceted: a little narrower where no ring or segment is at the widest
    EXPECT_NEAR(shape.width, b.getMax().x - b.getMin().x, 0.05f) << shape.file;
    EXPECT_NEAR(shape.width, b.getMax().z - b.getMin().z, 0.05f) << shape.file;
    EXPECT_NEAR(shape.height, b.getMax().y - b.getMin().y, 1e-4f) << shape.file;
    const Mesh& m = *round->getMeshes()[0];
    int inward = 0, slivers = 0;
    for (int t = 0; t < m.getNumTriangles(); ++t){
      const Triangle* tri = m.getTriangleIndices(t);
      Vec3f a = m.getVertex(tri->v0), bb = m.getVertex(tri->v1), cc = m.getVertex(tri->v2);
      Vec3f centre = (a + bb + cc) * (1.0f / 3);
      // no triangles without area (at the poles), whose facing would be rounding
      if ((bb - a).cross(cc - a).length() < 1e-6f){
        // where the first one is, for a failure on another compiler
        if (slivers++ == 0)
          ADD_FAILURE() << shape.file << ": a sliver at (" << a.x << ", " << a.y << ", " << a.z << "), (" << bb.x << ", " << bb.y << ", "
                        << bb.z << "), (" << cc.x << ", " << cc.y << ", " << cc.z << ")";
        continue;
      }
      // the face's winding and its normal both away from the middle
      if ((bb - a).cross(cc - a).dot(centre) <= 0 || m.getStoredNormal(tri->n0).dot(a) <= 0)
        ++inward;
    }
    EXPECT_EQ(0, slivers) << shape.file;
    EXPECT_EQ(0, inward) << shape.file;
  }

  // the level
  JsonValue level;
  ASSERT_TRUE(JsonValue::parse(readText(target / "levels/main.json"), level, &loadError)) << loadError;
  EXPECT_EQ("CGE level", level["format"].getString());
  ASSERT_EQ(1u, level["nodes"].getElements().size());
  const JsonValue& main = level["nodes"].getElements()[0];
  EXPECT_EQ("Main", main["name"].getString());
  EXPECT_EQ("empty", main["type"].getString());
  const JsonValue& nodes = level["nodes"];

  const JsonValue* r = findNode(nodes, "Rock");
  ASSERT_NE(nullptr, r);
  EXPECT_EQ("model", (*r)["type"].getString());
  EXPECT_EQ("assets/fixture/props/rock.gltf", (*r)["model"].getString());
  EXPECT_EQ((std::vector<float>{1, 2, 3}), numbers((*r)["translation"]));
  // a quarter turn about y
  std::vector<float> q = numbers((*r)["rotation"]);
  ASSERT_EQ(4u, q.size());
  EXPECT_NEAR(0, q[0], 1e-5f);
  EXPECT_NEAR(0.707107f, q[1], 1e-5f);
  EXPECT_NEAR(0, q[2], 1e-5f);
  EXPECT_NEAR(0.707107f, q[3], 1e-5f);
  ASSERT_EQ(1u, (*r)["children"].getElements().size());
  EXPECT_EQ("Marker", (*r)["children"].getElements()[0]["name"].getString());
  const JsonValue* c = findNode(nodes, "Crate");
  ASSERT_NE(nullptr, c);
  EXPECT_EQ("assets/fixture/props/crate.gltf", (*c)["model"].getString());
  EXPECT_EQ((std::vector<float>{0, 0, 0}), numbers((*c)["translation"]));

  const JsonValue* fl = findNode(nodes, "Floor");
  ASSERT_NE(nullptr, fl);
  EXPECT_EQ("assets/fixture/levels/main_Ground_Floor.gltf", (*fl)["model"].getString());
  ASSERT_NE(nullptr, findNode(nodes, "Ground"));
  EXPECT_EQ(1u, (*findNode(nodes, "Ground"))["children"].getElements().size());

  const JsonValue* sun = findNode(nodes, "Sun");
  ASSERT_NE(nullptr, sun);
  EXPECT_EQ("light", (*sun)["type"].getString());
  EXPECT_EQ("directional", (*sun)["light"]["type"].getString());
  // light_color times light_energy, at most white
  EXPECT_EQ((std::vector<float>{1, 0.5f, 0.25f}), numbers((*sun)["light"]["color"]));
  EXPECT_EQ("true", (*sun)["properties"]["castShadows"].getString());
  EXPECT_TRUE((*sun)["light"]["castShadows"].getBool(false));
  EXPECT_EQ("2", (*sun)["properties"]["energy"].getString());
  // no angular distance: a sharp sun
  EXPECT_EQ(0.0f, (*sun)["light"]["sourceRadius"].getFloat(-1));
  const JsonValue* bulb = findNode(nodes, "Bulb");
  ASSERT_NE(nullptr, bulb);
  EXPECT_EQ("point", (*bulb)["light"]["type"].getString());
  EXPECT_FALSE((*bulb)["light"]["castShadows"].getBool(false));
  EXPECT_EQ(8.0f, (*bulb)["light"]["radius"].getFloat());
  EXPECT_EQ(1.0f, (*bulb)["light"]["attenuation"].getFloat());
  // light_size is the bulb's diameter
  EXPECT_NEAR(0.1f, (*bulb)["light"]["sourceRadius"].getFloat(), 1e-6f);
  const JsonValue* spot = findNode(nodes, "Spot");
  ASSERT_NE(nullptr, spot);
  EXPECT_EQ("spot", (*spot)["light"]["type"].getString());
  EXPECT_EQ(30.0f, (*spot)["light"]["cutoff"].getFloat());
  EXPECT_EQ(5.0f, (*spot)["light"]["radius"].getFloat());

  const JsonValue* env = findNode(nodes, "Env");
  ASSERT_NE(nullptr, env);
  EXPECT_EQ("empty", (*env)["type"].getString());
  EXPECT_EQ("WorldEnvironment", (*env)["properties"]["godotClass"].getString());
  EXPECT_EQ("0.1 0.2 0.3", (*env)["properties"]["ambientColor"].getString());
  // the level's sky light: the brightest channel (0.3 is 0.07324 linear) at full, the energy in the strength
  const JsonValue& sky = level["sky"];
  EXPECT_NEAR(1, sky["color"][2].getFloat(), 1e-4f);
  EXPECT_NEAR(0.1465f, sky["strength"].getFloat(), 1e-3f);
  EXPECT_NEAR(0.03310f, std::pow((sky["color"][1].getFloat()+0.055f)/1.055f, 2.4f)*sky["strength"].getFloat()/2, 1e-4f);

  // the walker, taken in under the instancing node's name and place, with the node added below its head
  const JsonValue* hero = findNode(nodes, "Hero");
  ASSERT_NE(nullptr, hero);
  EXPECT_EQ("empty", (*hero)["type"].getString());
  EXPECT_EQ((std::vector<float>{5, 0, 0}), numbers((*hero)["translation"]));
  EXPECT_EQ("character", (*hero)["body"]["type"].getString());
  EXPECT_FALSE((*hero)["properties"].has("godotClass"));
  EXPECT_EQ("res://scripts/walker.gd", (*hero)["properties"]["script"].getString());
  // the Lua file it is ported to
  EXPECT_EQ("assets/fixture/scripts/walker.lua", (*hero)["script"].getString());
  const JsonValue* head = findNode((*hero)["children"], "Head");
  ASSERT_NE(nullptr, head);
  EXPECT_EQ((std::vector<float>{0, 1.5f, 0}), numbers((*head)["translation"]));
  ASSERT_EQ(2u, (*head)["children"].getElements().size());
  const JsonValue& camera = (*head)["children"].getElements()[0];
  EXPECT_EQ("camera", camera["type"].getString());
  EXPECT_EQ(60.0f, camera["camera"]["fov"].getFloat());
  EXPECT_TRUE(camera["camera"]["start"].getBool(false));
  EXPECT_EQ("Lamp", (*head)["children"].getElements()[1]["name"].getString());

  // the walker on its own is a level too
  JsonValue walker;
  ASSERT_TRUE(JsonValue::parse(readText(target / "actors/walker.json"), walker, &loadError)) << loadError;
  EXPECT_EQ("Walker", walker["nodes"].getElements()[0]["name"].getString());

  // the same project gives the same files
  fs::path again = targetFolder("full_again");
  ImportReport report2;
  ASSERT_TRUE(Godot::importProject(utf8(project), utf8(again), options, report2, error)) << error;
  ASSERT_EQ(report.files, report2.files);
  for (const std::string& f : report.files)
    EXPECT_EQ(readText(target / f), readText(again / f)) << f;
}

TEST(GodotImport, ImportsAZipAndASelection){
  fs::path project = makeProject("zip");
  fs::path zipPath = fs::temp_directory_path() / "cge_test_godotimport" / "project.zip";
  {
    ZipWriter zip(utf8(zipPath));
    ASSERT_TRUE(zip.isWorking());
    for (const auto& entry : fs::recursive_directory_iterator(project)){
      if (!entry.is_regular_file())
        continue;
      std::string data = readText(entry.path());
      ASSERT_TRUE(zip.addEntry("fixture/" + utf8(fs::relative(entry.path(), project)), data.data(), data.size()));
    }
  }
  Godot::ProjectImporter importer;
  EXPECT_TRUE(importer.canImport(utf8(zipPath)));
  EXPECT_TRUE(importer.canImport(utf8(project)));
  EXPECT_TRUE(importer.canImport(utf8(project / "project.godot")));
  EXPECT_FALSE(importer.canImport(utf8(project / "art")));
  EXPECT_FALSE(importer.canImport(utf8(project / "art/kit.glb")));
  EXPECT_EQ("Godot 4", findImporter(utf8(project))->getName());
  EXPECT_FALSE(importer.takesMapping());

  // the zip gives what the folder gives
  ImportOptions options;
  options.assetFolder = "assets";
  ImportReport fromZip, fromFolder;
  std::string error;
  fs::path zipTarget = targetFolder("zip"), folderTarget = targetFolder("folder");
  ASSERT_TRUE(importer.run(utf8(zipPath), utf8(zipTarget), options, fromZip, error)) << error;
  ASSERT_TRUE(importer.run(utf8(project), utf8(folderTarget), options, fromFolder, error)) << error;
  EXPECT_EQ(fromFolder.files, fromZip.files);
  EXPECT_EQ(fromFolder.errors, fromZip.errors);
  for (const std::string& f : fromFolder.files)
    EXPECT_EQ(readText(folderTarget / f), readText(zipTarget / f)) << f;

  // a level chosen brings its models, no other files
  ImportOptions chosen;
  chosen.selection = {"res://levels/main.tscn", "res://art/extra.glb", "res://nothing.tscn"};
  ImportReport selected;
  fs::path selTarget = targetFolder("selection");
  ASSERT_TRUE(importer.run(utf8(project), utf8(selTarget), chosen, selected, error)) << error;
  std::vector<std::string> expected = {
    "art/extra.glb", "art/moss.png", "levels/main.json", "levels/main_Ball.bin", "levels/main_Ball.gltf", "levels/main_Box.bin",
    "levels/main_Box.gltf", "levels/main_Ground_Floor.bin", "levels/main_Ground_Floor.gltf", "levels/main_Pill.bin", "levels/main_Pill.gltf",
    "levels/main_Pipe.bin", "levels/main_Pipe.gltf",
    "props/crate.bin", "props/crate.gltf", "props/rock.bin", "props/rock.gltf"};
  EXPECT_EQ(expected, selected.files) << joined(selected.files);
  EXPECT_EQ((std::vector<std::string>{"res://nothing.tscn: isn't in the project"}), selected.errors);

  // the scan
  ImportContents contents;
  ASSERT_TRUE(importer.scan(utf8(zipPath), contents, error)) << error;
  EXPECT_EQ("Godot 4.3 project", contents.kind);
  EXPECT_EQ((std::vector<std::string>{"res://art/extra.glb", "res://art/kit.glb", "res://props/crate.tscn", "res://props/lost.tscn",
                                      "res://props/rock.tscn"}), contents.models);
  EXPECT_EQ((std::vector<std::string>{"res://actors/walker.tscn", "res://levels/main.tscn"}), contents.levels);
  EXPECT_EQ((std::vector<std::string>{"res://levels/main.tscn::Water", "res://materials/moss.tres", "res://props/rock.tscn::Bark",
                                      "res://props/rock.tscn::Leaves"}), contents.materials);
  EXPECT_EQ((std::vector<std::string>{"res://art/moss.png"}), contents.textures);
  EXPECT_TRUE(contents.notes.empty()) << joined(contents.notes);

  EXPECT_FALSE(importer.scan(utf8(project / "art"), contents, error));
  EXPECT_NE(std::string::npos, error.find("no Godot project")) << error;
}

TEST(GodotImport, BodiesAndCollisionShapes){
  fs::path project = fs::temp_directory_path() / "cge_test_godotimport" / "bodies";
  fs::remove_all(project);
  writeText(project / "project.godot",
    "config_version=5\n\n[application]\nconfig/name=\"Bodies\"\n\n[physics]\n3d/default_gravity=3.7\n3d/default_linear_damp=0.25\n");
  // a prop with a body: a level, so that it brings its body along
  writeText(project / "crate.tscn",
    "[gd_scene format=3]\n\n"
    "[sub_resource type=\"BoxMesh\" id=\"Mesh_1\"]\n\n"
    "[sub_resource type=\"StandardMaterial3D\" id=\"Mat_1\"]\nresource_name = \"Planks\"\n\n"
    "[sub_resource type=\"BoxShape3D\" id=\"Box_1\"]\nsize = Vector3(1, 2, 3)\n\n"
    "[sub_resource type=\"PhysicsMaterial\" id=\"Ice\"]\nfriction = 0.1\nbounce = 0.5\n\n"
    "[node name=\"Crate\" type=\"RigidBody3D\"]\ncollision_layer = 4\ncollision_mask = 5\nmass = 20.0\nphysics_material_override = SubResource(\"Ice\")\n"
    "angular_damp_mode = 1\nangular_damp = 0.5\ncontinuous_cd = true\n\n"
    "[node name=\"Mesh\" type=\"MeshInstance3D\" parent=\".\"]\nmesh = SubResource(\"Mesh_1\")\nmaterial_override = SubResource(\"Mat_1\")\n\n"
    "[node name=\"Shape\" type=\"CollisionShape3D\" parent=\".\"]\nshape = SubResource(\"Box_1\")\n");
  // a floor of two triangles, clockwise from above as Godot has them, shared by two bodies
  writeText(project / "main.tscn",
    "[gd_scene format=3]\n\n"
    "[ext_resource type=\"PackedScene\" path=\"res://crate.tscn\" id=\"1\"]\n\n"
    "[sub_resource type=\"ConcavePolygonShape3D\" id=\"Concave_1\"]\n"
    "data = PackedVector3Array(-5, 0, -5, 5, 0, -5, 5, 0, 5, -5, 0, -5, 5, 0, 5, -5, 0, 5)\n\n"
    "[sub_resource type=\"CapsuleShape3D\" id=\"Capsule_1\"]\nradius = 0.25\nheight = 1.8\n\n"
    "[sub_resource type=\"ConvexPolygonShape3D\" id=\"Convex_1\"]\npoints = PackedVector3Array(0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1)\n\n"
    "[sub_resource type=\"WorldBoundaryShape3D\" id=\"World_1\"]\n\n"
    "[node name=\"Main\" type=\"Node3D\"]\n\n"
    "[node name=\"Floor\" type=\"StaticBody3D\" parent=\".\"]\n\n"
    "[node name=\"FloorShape\" type=\"CollisionShape3D\" parent=\"Floor\"]\nshape = SubResource(\"Concave_1\")\n\n"
    "[node name=\"Lift\" type=\"AnimatableBody3D\" parent=\".\"]\ntransform = Transform3D(1, 0, 0, 0, 1, 0, 0, 0, 1, 20, 0, 0)\n\n"
    "[node name=\"LiftShape\" type=\"CollisionShape3D\" parent=\"Lift\"]\nshape = SubResource(\"Concave_1\")\n\n"
    "[node name=\"Player\" type=\"CharacterBody3D\" parent=\".\"]\nfloor_max_angle = 0.872665\nfloor_snap_length = 0.2\n\n"
    "[node name=\"PlayerShape\" type=\"CollisionShape3D\" parent=\"Player\"]\ntransform = Transform3D(1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0.9, 0)\nshape = SubResource(\"Capsule_1\")\n\n"
    "[node name=\"Off\" type=\"CollisionShape3D\" parent=\"Player\"]\nshape = SubResource(\"Capsule_1\")\ndisabled = true\n\n"
    "[node name=\"Door\" type=\"Area3D\" parent=\".\"]\n\n"
    "[node name=\"DoorShape\" type=\"CollisionShape3D\" parent=\"Door\"]\nshape = SubResource(\"Convex_1\")\n\n"
    "[node name=\"Edge\" type=\"CollisionShape3D\" parent=\"Door\"]\nshape = SubResource(\"World_1\")\n\n"
    "[node name=\"Stray\" type=\"CollisionShape3D\" parent=\".\"]\nshape = SubResource(\"Capsule_1\")\n\n"
    "[node name=\"Frozen\" type=\"RigidBody3D\" parent=\".\"]\nfreeze = true\n\n"
    "[node name=\"Crate2\" parent=\".\" instance=ExtResource(\"1\")]\ntransform = Transform3D(1, 0, 0, 0, 1, 0, 0, 0, 1, 3, 4, 0)\nmass = 7.0\n");
  fs::path target = targetFolder("bodies");
  ImportOptions options;
  options.assetFolder = utf8(target);
  ImportReport report;
  std::string error;
  Godot::ProjectImporter importer;
  ASSERT_TRUE(importer.run(utf8(project), utf8(target), options, report, error)) << error;
  EXPECT_TRUE(report.errors.empty()) << joined(report.errors);
  EXPECT_EQ((std::vector<std::string>{"crate.json", "crate_Mesh.bin", "crate_Mesh.gltf", "main.json", "main_Concave_1.bin", "main_Concave_1.gltf"}), report.files);
  EXPECT_EQ((std::vector<std::string>{
    "res://main.tscn: the collision shape Edge is a WorldBoundaryShape3D that can't be imported: left out",
    "res://main.tscn: the collision shape Off is disabled: left out",
    "res://main.tscn: the collision shape Stray isn't right below a body: it does nothing",
    "res://main.tscn: the rigid body Frozen is frozen in Godot: a static one here"}), report.notes) << joined(report.notes);

  // the node's own material in place of the mesh's
  std::unique_ptr<ModelFile> mesh = ModelFile::load(utf8(target / "crate_Mesh.gltf"), &error);
  ASSERT_TRUE(mesh) << error;
  ASSERT_EQ(1u, mesh->getMaterials().size());
  EXPECT_EQ("Planks", mesh->getMaterials()[0]->getName());

  Level level;
  ASSERT_TRUE(level.load(utf8(target / "main.json"), &error)) << error;
  EXPECT_TRUE(level.getWarnings().empty()) << joined(level.getWarnings());
  auto info = [&](const char* name) -> const Level::NodeInfo&{
    static const Level::NodeInfo none;
    const Level::NodeInfo* found = level.getInfo(level.findNode(name));
    EXPECT_TRUE(found) << name;
    return found ? *found : none;
  };
  EXPECT_EQ(PhysicsBody::Type::Static, info("Floor").body.type);
  EXPECT_EQ(PhysicsBody::Type::Kinematic, info("Lift").body.type);
  EXPECT_EQ(PhysicsBody::Type::Area, info("Door").body.type);
  EXPECT_EQ(PhysicsBody::Type::Static, info("Frozen").body.type);
  const PhysicsBody& player = info("Player").body;
  EXPECT_EQ(PhysicsBody::Type::Character, player.type);
  EXPECT_FALSE(level.findNode("Player")->isStatic());
  EXPECT_TRUE(level.findNode("Floor")->isStatic());
  EXPECT_NEAR(50, player.maxSlope, 1e-3);
  EXPECT_FLOAT_EQ(0.2f, player.snap);
  const Collider& capsule = info("PlayerShape").collider;
  EXPECT_EQ(Collider::Shape::Capsule, capsule.shape);
  EXPECT_FLOAT_EQ(0.25f, capsule.radius);
  EXPECT_FLOAT_EQ(1.8f, capsule.height);
  EXPECT_EQ(Collider::Shape::None, info("Off").collider.shape);
  EXPECT_EQ(Collider::Shape::None, info("Stray").collider.shape);
  EXPECT_EQ(Collider::Shape::Hull, info("DoorShape").collider.shape);
  EXPECT_EQ(4u, info("DoorShape").collider.points.size());
  // the crate with its instancing node's mass
  const PhysicsBody& crate = info("Crate2").body;
  EXPECT_EQ(PhysicsBody::Type::Rigid, crate.type);
  EXPECT_FLOAT_EQ(7, crate.mass);
  EXPECT_EQ(4u, crate.layer);
  EXPECT_EQ(5u, crate.mask);
  EXPECT_FLOAT_EQ(0.1f, crate.friction);
  EXPECT_FLOAT_EQ(0.5f, crate.bounce);
  EXPECT_FLOAT_EQ(0.25f, crate.linearDamp);
  EXPECT_FLOAT_EQ(0.5f, crate.angularDamp);
  EXPECT_TRUE(crate.continuous);
  EXPECT_FLOAT_EQ(2, info("Shape").collider.size.y);
  // the floor's triangles, counter-clockwise from above, from one file for both
  EXPECT_EQ(Collider::Shape::Mesh, info("FloorShape").collider.shape);
  EXPECT_EQ(info("FloorShape").collider.model, info("LiftShape").collider.model);
  std::vector<Vec3f> points;
  ASSERT_TRUE(level.getColliderPoints(level.findNode("FloorShape"), points, &error)) << error;
  ASSERT_EQ(6u, points.size());
  for (size_t i = 0; i < 6; i += 3)
    EXPECT_GT((points[i+1]-points[i]).cross(points[i+2]-points[i]).y, 0);

  ProjectSettings settings;
  std::vector<std::string> notes;
  ASSERT_TRUE(importer.readSettings(utf8(project), settings, notes));
  EXPECT_FLOAT_EQ(3.7f, settings.gravity);
}

TEST(GodotImport, EnvironmentsBecomeTheLevels){
  fs::path project = fs::temp_directory_path() / "cge_test_godotimport" / "environments";
  fs::remove_all(project);
  writeText(project / "project.godot",
    "config_version=5\n\n[application]\nconfig/name=\"Skies\"\n\n[rendering]\nenvironment/defaults/default_clear_color=Color(0.1, 0.2, 0.3, 1)\n");
  auto scene = [&](const char* name, const std::string& environment){
    writeText(project / (std::string(name) + ".tscn"),
      "[gd_scene format=3]\n\n"
      "[sub_resource type=\"ProceduralSkyMaterial\" id=\"Mat\"]\nsky_top_color = Color(0.2, 0.3, 0.8, 1)\nsky_curve = 0.25\n"
      "sky_energy_multiplier = 2.0\nenergy_multiplier = 1.5\nground_bottom_color = Color(0.1, 0.1, 0.1, 1)\nsun_angle_max = 10.0\n\n"
      "[sub_resource type=\"PhysicalSkyMaterial\" id=\"Physical\"]\n\n"
      "[sub_resource type=\"Sky\" id=\"Sky\"]\nsky_material = SubResource(\"Mat\")\n\n"
      "[sub_resource type=\"Sky\" id=\"Sky2\"]\nsky_material = SubResource(\"Physical\")\n\n"
      "[sub_resource type=\"Environment\" id=\"Env\"]\n" + environment +
      "\n[node name=\"Main\" type=\"Node3D\"]\n\n[node name=\"World\" type=\"WorldEnvironment\" parent=\".\"]\nenvironment = SubResource(\"Env\")\n");
  };
  scene("sky", "background_mode = 2\nsky = SubResource(\"Sky\")\nambient_light_color = Color(1, 1, 1, 1)\nambient_light_sky_contribution = 0.75\n"
    "ambient_light_energy = 0.5\ntonemap_mode = 2\ntonemap_exposure = 1.2\ntonemap_white = 6.0\nfog_enabled = true\n"
    "fog_light_color = Color(0.5, 0.6, 0.7, 1)\nfog_light_energy = 0.9\nfog_density = 0.03\nfog_sky_affect = 0.25\n");
  scene("clear", "tonemap_mode = 4\nglow_enabled = true\nssao_enabled = true\nfog_enabled = true\nfog_height_density = 0.5\n");
  scene("color", "background_mode = 1\nbackground_color = Color(1, 0, 0, 1)\nbackground_energy_multiplier = 0.5\nambient_light_source = 1\n");
  scene("physical", "background_mode = 2\nsky = SubResource(\"Sky2\")\nsky_rotation = Vector3(0, 1, 0)\n");
  fs::path target = targetFolder("environments");
  ImportOptions options;
  options.assetFolder = utf8(target);
  ImportReport report;
  std::string error;
  Godot::ProjectImporter importer;
  ASSERT_TRUE(importer.run(utf8(project), utf8(target), options, report, error)) << error;
  auto load = [&](Level& level, const char* name){
    ASSERT_TRUE(level.load(utf8(target / name), &error)) << error;
  };
  Level level;
  load(level, "sky.json");
  Environment env = level.getEnvironment();
  EXPECT_TRUE(env.enabled);
  EXPECT_EQ(Environment::Background::Sky, env.background);
  EXPECT_NEAR(0.8f, env.sky.top.b, 1e-6f);
  // Godot's defaults where nothing is set
  EXPECT_NEAR(0.6463f, env.sky.horizon.r, 1e-6f);
  EXPECT_FLOAT_EQ(0.25f, env.sky.curve);
  EXPECT_FLOAT_EQ(3, env.sky.energy);
  EXPECT_FLOAT_EQ(1.5f, env.sky.groundEnergy);
  EXPECT_FLOAT_EQ(10, env.sky.sunAngle);
  EXPECT_FLOAT_EQ(0.75f, env.skyShare);
  EXPECT_EQ(Environment::ToneMapping::Filmic, env.toneMapping);
  EXPECT_FLOAT_EQ(1.2f, env.exposure);
  EXPECT_FLOAT_EQ(6, env.white);
  EXPECT_TRUE(env.fog);
  EXPECT_NEAR(0.6f, env.fogColor.g, 1e-6f);
  EXPECT_FLOAT_EQ(0.9f, env.fogEnergy);
  EXPECT_FLOAT_EQ(0.03f, env.fogDensity);
  EXPECT_FLOAT_EQ(0.25f, env.fogSkyAffect);
  // the ambient colour's quarter, at half its energy
  EXPECT_NEAR(0.125f, level.getScene().getPlainSkyLight().x, 1e-4f);

  Level clear;
  load(clear, "clear.json");
  env = clear.getEnvironment();
  EXPECT_EQ(Environment::Background::Color, env.background);
  EXPECT_NEAR(0.3f, env.color.b, 1e-6f);
  EXPECT_EQ(Environment::ToneMapping::Filmic, env.toneMapping);
  // the background lights
  EXPECT_NEAR(linearColor(env.color).z, clear.getScene().getPlainSkyLight().z, 1e-4f);
  Level color;
  load(color, "color.json");
  EXPECT_FLOAT_EQ(1, color.getEnvironment().color.r);
  EXPECT_FLOAT_EQ(0.5f, color.getEnvironment().backgroundEnergy);
  EXPECT_FALSE(color.getScene().hasAmbientLight());
  Level physical;
  load(physical, "physical.json");
  EXPECT_EQ(Environment::Background::Sky, physical.getEnvironment().background);
  for (const char* note : {"the tone mapping of World is AgX: filmic here", "taken without its glow, ssao", "fog_height_density, which is left out",
                           "is a PhysicalSkyMaterial", "is turned in Godot"})
    EXPECT_TRUE(hasLine(report.notes, note)) << note << "\n" << joined(report.notes);
}

TEST(GodotImport, HalvesTexturesToTheLimit){
  fs::path project = makeProject("limit");
  fs::path target = targetFolder("limit");
  ImportOptions options;
  options.maxTextureSize = 4;
  ImportReport report;
  std::string error;
  ASSERT_TRUE(Godot::importProject(utf8(project), utf8(target), options, report, error)) << error;
  std::unique_ptr<Image> image(ImageLoader::load(utf8(target / "art/moss.png").c_str()));
  ASSERT_TRUE(image);
  EXPECT_EQ(4u, image->getWidth());
  EXPECT_EQ(4u, image->getHeight());
}

TEST(GodotImport, RefusesWhatIsntAProject){
  fs::path dir = fs::temp_directory_path() / "cge_test_godotimport" / "empty";
  fs::remove_all(dir);
  fs::create_directories(dir);
  ImportOptions options;
  ImportReport report;
  std::string error;
  EXPECT_FALSE(Godot::importProject(utf8(dir), utf8(targetFolder("empty")), options, report, error));
  EXPECT_NE(std::string::npos, error.find("no Godot project")) << error;
  EXPECT_FALSE(Godot::importProject(utf8(dir / "missing"), utf8(targetFolder("empty")), options, report, error));
}

//! the Godot project in the environment variable CGE_GODOT_SAMPLES, imported into a temporary folder
TEST(GodotImport, SamplesImportOrSayWhy){
  const char* samples = getenv("CGE_GODOT_SAMPLES");
  if (!samples)
    GTEST_SKIP() << "CGE_GODOT_SAMPLES isn't set";
  ImportOptions options;
  ImportReport report;
  std::string error;
  ASSERT_TRUE(Godot::importProject(samples, utf8(targetFolder("samples")), options, report, error)) << error;
  for (const std::string& line : report.notes)
    std::cout << "note    " << line << "\n";
  for (const std::string& line : report.errors)
    std::cout << "ERROR   " << line << "\n";
  std::cout << report.models << " models, " << report.materials << " materials, " << report.textures << " textures, " << report.levels
            << " levels; " << report.files.size() << " files\n";
}

TEST(GodotImport, SoundsAndTheWindow){
  fs::path project = fs::temp_directory_path() / "cge_test_godotimport" / "sounds";
  fs::remove_all(project);
  writeText(project / "project.godot",
    "config_version=5\n\n[application]\nconfig/name=\"Sounds\"\n\n[audio]\ngeneral/3d_panning_strength=0.25\n\n[display]\nwindow/size/viewport_width=640\n"
    "window/size/viewport_height=360\nwindow/size/window_width_override=1280\nwindow/size/window_height_override=720\n"
    "window/stretch/mode=\"viewport\"\nwindow/stretch/aspect=\"expand\"\nwindow/stretch/scale=2.0\n");
  writeText(project / "tune.ogg", "tune");
  writeText(project / "tune.ogg.import", "[remap]\n\nimporter=\"oggvorbisstr\"\n\n[params]\n\nloop=true\nloop_offset=1.5\n");
  writeText(project / "step.wav", "step");
  writeText(project / "step.wav.import", "[remap]\n\nimporter=\"wav\"\n\n[params]\n\nedit/loop_mode=0\n");
  std::string loops = std::string("RIFF\0\0\0\0WAVEfmt \x03\0\0\0abc\0smpl\x24\0\0\0", 32) + std::string(28, '\0') + std::string("\1\0\0\0\0\0\0\0", 8);
  writeText(project / "fire.wav", loops);
  writeText(project / "fire.wav.import", "[remap]\n\nimporter=\"wav\"\n\n[params]\n\nedit/loop_mode=0\n");
  writeText(project / "unused.wav", "unused");
  // sounds alone, which other scenes have
  writeText(project / "jukebox.tscn",
    "[gd_scene format=3]\n\n[ext_resource type=\"AudioStream\" path=\"res://tune.ogg\" id=\"1\"]\n\n"
    "[node name=\"Jukebox\" type=\"AudioStreamPlayer\"]\nstream = ExtResource(\"1\")\nvolume_db = -3.5\nautoplay = true\nbus = &\"Music\"\n");
  writeText(project / "button.tscn",
    "[gd_scene format=3]\n\n[ext_resource type=\"AudioStream\" path=\"res://step.wav\" id=\"1\"]\n\n"
    "[node name=\"Button\" type=\"Button\"]\n\n[node name=\"Click\" type=\"AudioStreamPlayer\" parent=\".\"]\nstream = ExtResource(\"1\")\n");
  writeText(project / "main.tscn",
    "[gd_scene format=3]\n\n"
    "[ext_resource type=\"AudioStream\" path=\"res://step.wav\" id=\"1\"]\n"
    "[ext_resource type=\"AudioStream\" path=\"res://fire.wav\" id=\"2\"]\n"
    "[ext_resource type=\"PackedScene\" path=\"res://jukebox.tscn\" id=\"3\"]\n\n"
    "[sub_resource type=\"AudioStreamRandomizer\" id=\"Random\"]\n\n"
    "[node name=\"Main\" type=\"Node3D\"]\n\n"
    "[node name=\"Step\" type=\"AudioStreamPlayer3D\" parent=\".\"]\ntransform = Transform3D(1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 2, 0)\nstream = ExtResource(\"1\")\n"
    "attenuation_model = 2\nunit_size = 4.0\nmax_db = 1.0\nmax_distance = 30.0\npitch_scale = 1.2\npanning_strength = 3.0\nattenuation_filter_cutoff_hz = 20500.0\n"
    "max_polyphony = 3\nbus = &\"Steps\"\n\n"
    "[node name=\"Fire\" type=\"AudioStreamPlayer3D\" parent=\".\"]\nstream = ExtResource(\"2\")\nemission_angle_enabled = true\ndoppler_tracking = 1\n\n"
    "[node name=\"Any\" type=\"AudioStreamPlayer3D\" parent=\".\"]\nstream = SubResource(\"Random\")\n\n"
    "[node name=\"None\" type=\"AudioStreamPlayer\" parent=\".\"]\n\n"
    "[node name=\"Box\" parent=\".\" instance=ExtResource(\"3\")]\nvolume_db = -9.0\n");
  fs::path target = targetFolder("sounds");
  ImportOptions options;
  options.assetFolder = "game";
  options.selection = {"res://main.tscn"};
  ImportReport report;
  std::string error;
  Godot::ProjectImporter importer;
  ASSERT_TRUE(importer.run(utf8(project), utf8(target), options, report, error)) << error;
  EXPECT_TRUE(report.errors.empty()) << joined(report.errors);
  // the sounds of the chosen scene come with it
  EXPECT_EQ((std::vector<std::string>{"fire.wav", "main.json", "step.wav", "tune.ogg"}), report.files) << joined(report.files);
  EXPECT_EQ((std::vector<std::string>{
    "res://main.tscn: the sound Any plays a AudioStreamRandomizer, not a sound file: left out",
    "res://main.tscn: the sound Fire changes its pitch with its speed in Godot (Doppler): not here",
    "res://main.tscn: the sound Fire goes into one direction in Godot: into all here",
    "res://main.tscn: the sound None has no stream: left out",
    "res://main.tscn: the sound Step can play several times at once in Godot: once here",
    "res://main.tscn: the sound Step is on the bus Steps: with the other sounds here, without the bus's effects",
    "res://tune.ogg: loops from a later place in Godot: from its start here"}), report.notes) << joined(report.notes);

  Level level;
  ASSERT_TRUE(level.load(utf8(target / "main.json"), &error)) << error;
  auto sound = [&](const char* name){
    const Level::NodeInfo* info = level.getInfo(level.findNode(name));
    EXPECT_TRUE(info) << name;
    return info ? info->sound : SoundSource();
  };
  SoundSource step = sound("Step");
  EXPECT_EQ("game/step.wav", step.file);
  EXPECT_TRUE(step.spatial);
  EXPECT_FALSE(step.loop);
  EXPECT_FALSE(step.autoplay);
  EXPECT_EQ(SoundSource::Falloff::Logarithmic, step.falloff);
  EXPECT_FLOAT_EQ(4, step.unitSize);
  EXPECT_FLOAT_EQ(1, step.maxDb);
  EXPECT_FLOAT_EQ(30, step.maxDistance);
  EXPECT_FLOAT_EQ(1.2f, step.pitch);
  EXPECT_FLOAT_EQ(1.5f, step.panning);
  EXPECT_FLOAT_EQ(20500, step.filterCutoff);
  EXPECT_TRUE(sound("Fire").loop);
  SoundSource box = sound("Box");
  EXPECT_EQ("game/tune.ogg", box.file);
  EXPECT_FALSE(box.spatial);
  EXPECT_TRUE(box.loop);
  EXPECT_TRUE(box.autoplay);
  EXPECT_FLOAT_EQ(-9, box.volumeDb);
  EXPECT_EQ(AudioGroup::Music, box.group);
  EXPECT_EQ("", sound("Any").file);

  // everything: also the scene of sounds and the unused file, but no interface
  fs::path all = targetFolder("sounds_all");
  options.selection.clear();
  ASSERT_TRUE(importer.run(utf8(project), utf8(all), options, report, error)) << error;
  EXPECT_EQ((std::vector<std::string>{"fire.wav", "jukebox.json", "main.json", "step.wav", "tune.ogg", "unused.wav"}), report.files) << joined(report.files);

  ProjectSettings settings;
  std::vector<std::string> notes;
  ASSERT_TRUE(importer.readSettings(utf8(project), settings, notes));
  EXPECT_EQ(1280, settings.window.width);
  EXPECT_EQ(720, settings.window.height);
  EXPECT_EQ(640, settings.window.baseWidth);
  EXPECT_EQ(360, settings.window.baseHeight);
  EXPECT_EQ("viewport", settings.window.stretch);
  EXPECT_EQ("expand", settings.window.aspect);
  EXPECT_EQ((std::vector<std::string>{"project.godot: the window's stretch scale is left out"}), notes) << joined(notes);
}
