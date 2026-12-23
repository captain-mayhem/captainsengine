// ModelFile::save: model files (tests/data/gltf and fbx) written as glTF and
// GLB and read back; and textures shared by the model files and levels that
// name the same image (MaterialTexture::findShared).

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <image/image.h>
#include <mesh/mesh.h>
#include <mesh/model.h>
#include <mesh/modelfile.h>
#include <renderer/level.h>
#include <renderer/material.h>
#include <renderer/scenenode.h>

#include "testenv.h"

using namespace CGE;

namespace{

std::string utf8(const std::filesystem::path& path){
  std::u8string text = path.generic_u8string();
  return std::string(text.begin(), text.end());
}

//! an empty folder for a test's files
std::filesystem::path freshDir(const std::string& name){
  std::filesystem::path dir = std::filesystem::temp_directory_path()/"cge_test_modelwriter"/name;
  std::filesystem::remove_all(dir);
  std::filesystem::create_directories(dir);
  return dir;
}

std::vector<char> readFile(const std::filesystem::path& path){
  std::ifstream in(path, std::ios::binary);
  return std::vector<char>((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
}

bool isClose(float a, float b, float tolerance){
  return fabs(a-b) <= tolerance;
}

::testing::AssertionResult sameVector(const Vec3f& a, const Vec3f& b, float tolerance = 1e-5f){
  if (isClose(a.x, b.x, tolerance) && isClose(a.y, b.y, tolerance) && isClose(a.z, b.z, tolerance))
    return ::testing::AssertionSuccess();
  return ::testing::AssertionFailure() << "(" << a.x << ", " << a.y << ", " << a.z << ") and ("
    << b.x << ", " << b.y << ", " << b.z << ")";
}

//! a triangle corner's normal as drawn: the stored one, or the averaged one
Vec3f cornerNormal(Mesh& mesh, const Triangle* tri, int k){
  if (mesh.getNumNormals() > 0)
    return mesh.getStoredNormal(tri->normdata[k]);
  Vector3D n = mesh.getNormal(tri->data[k]);
  return Vec3f(n.x, n.y, n.z);
}

void expectSameImages(const std::shared_ptr<MaterialTexture>& a, const std::shared_ptr<MaterialTexture>& b, const std::string& what){
  ASSERT_EQ(a == nullptr, b == nullptr) << what;
  if (!a)
    return;
  const Image* ia = a->getImage();
  const Image* ib = b->getImage();
  ASSERT_NE(ia, nullptr) << what;
  ASSERT_NE(ib, nullptr) << what;
  ASSERT_EQ(ia->getWidth(), ib->getWidth()) << what;
  ASSERT_EQ(ia->getHeight(), ib->getHeight()) << what;
  ASSERT_EQ(ia->getNumChannels(), ib->getNumChannels()) << what;
  EXPECT_EQ(memcmp(ia->getData(), ib->getData(), ia->getImageSize()), 0) << what;
}

void expectSameMaterials(const Material& a, const Material& b){
  std::string what = "material "+a.getName();
  EXPECT_EQ(b.getName(), a.getName());
  //glTF's materials are metallic-roughness materials
  EXPECT_TRUE(b.isMetallicRoughness()) << what;
  const float colorTolerance = 1e-4f;
  EXPECT_TRUE(isClose(b.getDiffuse().r, a.getDiffuse().r, colorTolerance)) << what;
  EXPECT_TRUE(isClose(b.getDiffuse().g, a.getDiffuse().g, colorTolerance)) << what;
  EXPECT_TRUE(isClose(b.getDiffuse().b, a.getDiffuse().b, colorTolerance)) << what;
  EXPECT_FLOAT_EQ(b.getOpacity(), a.getOpacity()) << what;
  EXPECT_TRUE(isClose(b.getEmissive().r, a.getEmissive().r, colorTolerance)) << what;
  EXPECT_TRUE(isClose(b.getEmissive().g, a.getEmissive().g, colorTolerance)) << what;
  EXPECT_TRUE(isClose(b.getEmissive().b, a.getEmissive().b, colorTolerance)) << what;
  EXPECT_FLOAT_EQ(b.getEmissiveStrength(), a.getEmissiveStrength()) << what;
  EXPECT_EQ(b.isTransparent(), a.isTransparent()) << what;
  EXPECT_EQ(b.isDoubleSided(), a.isDoubleSided()) << what;
  if (a.getAlphaMode() == Material::AlphaMode::Mask){
    EXPECT_EQ(b.getAlphaMode(), Material::AlphaMode::Mask) << what;
    EXPECT_FLOAT_EQ(b.getAlphaCutoff(), a.getAlphaCutoff()) << what;
  }
  if (a.isMetallicRoughness()){
    EXPECT_FLOAT_EQ(b.getMetallic(), a.getMetallic()) << what;
    EXPECT_FLOAT_EQ(b.getRoughness(), a.getRoughness()) << what;
    EXPECT_FLOAT_EQ(b.getNormalScale(), a.getNormalScale()) << what;
    EXPECT_FLOAT_EQ(b.getOcclusionStrength(), a.getOcclusionStrength()) << what;
    expectSameImages(a.getMetallicRoughnessTexture(), b.getMetallicRoughnessTexture(), what+" metallic-roughness");
    expectSameImages(a.getNormalTexture(), b.getNormalTexture(), what+" normal");
    expectSameImages(a.getOcclusionTexture(), b.getOcclusionTexture(), what+" occlusion");
  }
  else{
    //a dielectric with the roughness that gives the shininess back
    EXPECT_FLOAT_EQ(b.getMetallic(), 0) << what;
    float shininess = (std::min)((std::max)(a.getPower(), 1.0f), 128.0f);
    EXPECT_NEAR(b.getPower(), shininess, shininess*1e-3f) << what;
  }
  expectSameImages(a.getDiffuseTexture(), b.getDiffuseTexture(), what+" base colour");
  expectSameImages(a.getEmissiveTexture(), b.getEmissiveTexture(), what+" emissive");
}

//! the same triangles with the same corners, in submeshes with the same materials
void expectSameMeshes(Mesh& a, Mesh& b){
  std::string what = "mesh "+a.getName();
  EXPECT_EQ(b.getName(), a.getName());
  ASSERT_EQ(b.getNumTriangles(), a.getNumTriangles()) << what;
  ASSERT_EQ(b.getSubMeshes().size(), a.getSubMeshes().size()) << what;
  EXPECT_EQ(b.getNumTexCoords() > 0, a.getNumTexCoords() > 0) << what;
  EXPECT_EQ(b.getNumColors() > 0, a.getNumColors() > 0) << what;
  for (size_t s = 0; s < a.getSubMeshes().size(); ++s){
    const Mesh::SubMesh& sa = a.getSubMeshes()[s];
    const Mesh::SubMesh& sb = b.getSubMeshes()[s];
    ASSERT_EQ(sb.count, sa.count) << what;
    const Material* ma = a.getMaterials()[sa.material];
    const Material* mb = b.getMaterials()[sb.material];
    if (ma){
      ASSERT_NE(mb, nullptr) << what;
      expectSameMaterials(*ma, *mb);
    }
    for (int t = 0; t < sa.count/3; ++t){
      const Triangle* ta = a.getTriangleIndices(sa.offset/3+t);
      const Triangle* tb = b.getTriangleIndices(sb.offset/3+t);
      for (int k = 0; k < 3; ++k){
        std::string corner = what+", triangle "+std::to_string(sa.offset/3+t)+", corner "+std::to_string(k);
        EXPECT_TRUE(sameVector(b.getVertex(tb->data[k]), a.getVertex(ta->data[k]))) << corner;
        EXPECT_TRUE(sameVector(cornerNormal(b, tb, k), cornerNormal(a, ta, k))) << corner;
        if (a.getNumTexCoords() > 0 && b.getNumTexCoords() > 0)
          EXPECT_TRUE(sameVector(b.getTexCoord(tb->texdata[k]), a.getTexCoord(ta->texdata[k]))) << corner;
        if (a.getNumColors() > 0 && b.getNumColors() > 0){
          Vec4f ca = ta->data[k] < a.getNumColors() ? a.getColor(ta->data[k]) : Vec4f(1, 1, 1, 1);
          Vec4f cb = b.getColor(tb->data[k]);
          EXPECT_TRUE(isClose(cb.x, ca.x, 1e-4f) && isClose(cb.y, ca.y, 1e-4f) && isClose(cb.z, ca.z, 1e-4f) && isClose(cb.w, ca.w, 1e-6f)) << corner;
        }
      }
    }
  }
}

int meshIndex(const ModelFile& model, const SceneNode* node){
  if (node->getType() != SceneNode::MESH)
    return -1;
  const Mesh* mesh = static_cast<const Model*>(node)->getMesh();
  for (size_t i = 0; i < model.getMeshes().size(); ++i){
    if (model.getMeshes()[i].get() == mesh)
      return (int)i;
  }
  return -2;
}

void expectSameNodes(const ModelFile& ma, const SceneNode* a, const ModelFile& mb, const SceneNode* b){
  std::string what = "node "+a->getName();
  EXPECT_EQ(b->getName(), a->getName());
  EXPECT_EQ(b->getType(), a->getType()) << what;
  EXPECT_EQ(meshIndex(mb, b), meshIndex(ma, a)) << what;
  for (int i = 0; i < 16; ++i)
    EXPECT_NEAR(b->getTrafo().at(i), a->getTrafo().at(i), 1e-6f) << what;
  ASSERT_EQ(b->getChildren().size(), a->getChildren().size()) << what;
  for (size_t i = 0; i < a->getChildren().size(); ++i)
    expectSameNodes(ma, a->getChildren()[i], mb, b->getChildren()[i]);
}

void expectSameModels(const ModelFile& a, const ModelFile& b){
  expectSameNodes(a, a.getRoot(), b, b.getRoot());
  ASSERT_EQ(b.getMeshes().size(), a.getMeshes().size());
  for (size_t i = 0; i < a.getMeshes().size(); ++i)
    expectSameMeshes(*a.getMeshes()[i], *b.getMeshes()[i]);
}

}

//! a model file (an asset below tests/data) written as .gltf or .glb
class ModelWriter : public ::testing::TestWithParam<std::tuple<const char*, const char*>>{
};

INSTANTIATE_TEST_SUITE_P(Files, ModelWriter, ::testing::Combine(
  ::testing::Values("gltf/parts.gltf", "gltf/parts.glb", "gltf/pbr.gltf", "gltf/quad_picture.gltf", "gltf/quad_picture_file.gltf", "gltf/quad_colors.gltf",
    "gltf/quad_mask.gltf", "gltf/quad_emissive.gltf", "gltf/quad_metal_texture.gltf", "gltf/quad_back.gltf",
    "fbx/quad.fbx", "fbx/scene.fbx", "fbx/mappings.fbx"),
  ::testing::Values("gltf", "glb")));

TEST_P(ModelWriter, WrittenAndReadBackTheSame){
  std::string source = std::get<0>(GetParam());
  std::string ext = std::get<1>(GetParam());
  std::string error;
  std::unique_ptr<ModelFile> original = ModelFile::load(source, &error);
  ASSERT_NE(original, nullptr) << error;
  std::string name = source.substr(0, source.find('/'))+"_"+source.substr(source.find('/')+1)+"_"+ext;
  std::filesystem::path dir = freshDir(name);
  std::string path = utf8(dir/("model."+ext));
  std::vector<std::string> warnings;
  ASSERT_TRUE(original->save(path, &error, &warnings)) << error;
  EXPECT_EQ(error, "");
  EXPECT_TRUE(warnings.empty()) << warnings[0];
  std::unique_ptr<ModelFile> written = ModelFile::load(path, &error);
  ASSERT_NE(written, nullptr) << error;
  EXPECT_TRUE(written->getWarnings().empty()) << written->getWarnings()[0];
  expectSameModels(*original, *written);
  //the same model gives the same file
  std::vector<char> first = readFile(path);
  std::filesystem::path again = freshDir(name+"_again")/("model."+ext);
  ASSERT_TRUE(original->save(utf8(again), &error)) << error;
  EXPECT_EQ(readFile(again), first);
}

TEST(ModelWriters, GltfFilesHaveTheirBufferAndImagesNextToThem){
  std::string error;
  std::unique_ptr<ModelFile> model = ModelFile::load("gltf/quad_picture_file.gltf", &error);
  ASSERT_NE(model, nullptr) << error;
  std::filesystem::path dir = freshDir("files");
  ASSERT_TRUE(model->save(utf8(dir/"quad.gltf"), &error)) << error;
  EXPECT_TRUE(std::filesystem::exists(dir/"quad.bin"));
  //the image file as it was
  ASSERT_TRUE(std::filesystem::exists(dir/"picture.png"));
  EXPECT_EQ(readFile(dir/"picture.png"), readFile(TestEnv::dataFile("gltf/picture.png")));
  std::vector<char> json = readFile(dir/"quad.gltf");
  std::string text(json.begin(), json.end());
  EXPECT_NE(text.find("\"uri\": \"picture.png\""), std::string::npos);
  EXPECT_NE(text.find("\"uri\": \"quad.bin\""), std::string::npos);
  EXPECT_NE(text.find("\"generator\": \"Captain's Game Engine\""), std::string::npos);
  //GLB: one file with everything
  std::filesystem::path glbDir = freshDir("glb");
  ASSERT_TRUE(model->save(utf8(glbDir/"quad.glb"), &error)) << error;
  int files = 0;
  for (const auto& entry : std::filesystem::directory_iterator(glbDir)){
    (void)entry;
    ++files;
  }
  EXPECT_EQ(files, 1);
  std::vector<char> glb = readFile(glbDir/"quad.glb");
  ASSERT_GE(glb.size(), 12u);
  EXPECT_EQ(std::string(glb.data(), 4), "glTF");
  EXPECT_EQ(glb.size()%4, 0u);
}

TEST(ModelWriters, NamesAndFileNamesAreEscaped){
  std::string error;
  std::unique_ptr<ModelFile> model = ModelFile::load("fbx/quad.fbx", &error);
  ASSERT_NE(model, nullptr) << error;
  std::string odd = "a \"quoted\" name\\ with\ta tab and \xC3\xA4";
  model->findNode("quad")->setName(odd);
  Material* material = model->getMaterials()[0].get();
  material->setName(odd);
  //an image in memory, named like no file
  std::unique_ptr<Image> image(new Image(3, 2, 2));
  image->allocateData();
  for (unsigned i = 0; i < image->getImageSize(); ++i)
    image->getData()[i] = (unsigned char)(i*20);
  material->setDiffuseTexture(std::make_shared<MaterialTexture>(std::move(image), "my picture #1"));
  std::filesystem::path dir = freshDir("names");
  ASSERT_TRUE(model->save(utf8(dir/"named model.gltf"), &error)) << error;
  EXPECT_TRUE(std::filesystem::exists(dir/"named model.bin"));
  EXPECT_TRUE(std::filesystem::exists(dir/"my picture #1.png"));
  std::unique_ptr<ModelFile> written = ModelFile::load(utf8(dir/"named model.gltf"), &error);
  ASSERT_NE(written, nullptr) << error;
  EXPECT_TRUE(written->getWarnings().empty()) << written->getWarnings()[0];
  ASSERT_EQ(written->getRoot()->getChildren().size(), 1u);
  EXPECT_EQ(written->getRoot()->getChildren()[0]->getName(), odd);
  const Material& read = *written->getMaterials()[0];
  EXPECT_EQ(read.getName(), odd);
  expectSameImages(material->getDiffuseTexture(), read.getDiffuseTexture(), "picture");
}

TEST(ModelWriters, SkinsAndAnimationsAreWrittenAndReadBack){
  std::string error;
  std::unique_ptr<ModelFile> skinned = ModelFile::load("gltf/skinned.gltf", &error);
  ASSERT_NE(skinned, nullptr) << error;
  std::filesystem::path dir = freshDir("skins");
  for (const char* name : {"skinned.glb", "skinned.gltf"}){
    SCOPED_TRACE(name);
    std::vector<std::string> warnings;
    ASSERT_TRUE(skinned->save(utf8(dir/name), &error, &warnings)) << error;
    EXPECT_TRUE(warnings.empty()) << warnings[0];
    std::unique_ptr<ModelFile> written = ModelFile::load(utf8(dir/name), &error);
    ASSERT_NE(written, nullptr) << error;
    EXPECT_TRUE(written->getWarnings().empty()) << written->getWarnings()[0];
    //the skin: its joints by name and their inverse bind matrices
    ASSERT_EQ(written->getSkins().size(), 1u);
    const Skin& skin = *written->getSkins()[0];
    const Skin& original = *skinned->getSkins()[0];
    EXPECT_EQ(skin.getName(), original.getName());
    ASSERT_EQ(skin.getNumJoints(), original.getNumJoints());
    for (int j = 0; j < skin.getNumJoints(); ++j){
      EXPECT_EQ(skin.getJointName(j), original.getJointName(j));
      for (int k = 0; k < 16; ++k)
        EXPECT_FLOAT_EQ(skin.getInverseBind(j).at(k), original.getInverseBind(j).at(k)) << j << " " << k;
    }
    //the vertices' joints and weights
    const Mesh& mesh = *written->getMeshes()[0];
    const Mesh& source = *skinned->getMeshes()[0];
    ASSERT_TRUE(mesh.isSkinned());
    ASSERT_EQ(mesh.getNumVertices(), source.getNumVertices());
    //the writer orders the vertices by their first use: the same vertex by its place (the cylinder's are distinct)
    for (int v = 0; v < mesh.getNumVertices(); ++v){
      int same = -1;
      for (int u = 0; u < source.getNumVertices() && same < 0; ++u){
        if (sameVector(mesh.getVertex(v), source.getVertex(u)))
          same = u;
      }
      ASSERT_GE(same, 0) << v;
      for (int k = 0; k < 4; ++k){
        EXPECT_EQ(mesh.getJoints(v).data[k], source.getJoints(same).data[k]) << v;
        EXPECT_NEAR(mesh.getWeights(v).data[k], source.getWeights(same).data[k], 1e-6f) << v;
      }
    }
    //the animation, and the same pose halfway through it
    ASSERT_EQ(written->getAnimations().size(), 1u);
    const AnimationClip& bend = written->getAnimations()[0];
    EXPECT_EQ(bend.getName(), "bend");
    EXPECT_FLOAT_EQ(bend.getDuration(), 1);
    ASSERT_EQ(bend.getChannels().size(), 1u);
    EXPECT_EQ(bend.getChannels()[0].path, AnimationPath::Rotation);
    EXPECT_EQ(bend.getChannels()[0].targetName, "middle");
    std::vector<Matrix> poses[2];
    ModelFile* files[2] = {skinned.get(), written.get()};
    for (int f = 0; f < 2; ++f){
      AnimationPlayer player(files[f]->getRoot());
      player.play(files[f]->findAnimation("bend"), AnimationPlayer::Mode::Once);
      player.setTime(0.5f);
      player.apply();
      Model* model = static_cast<Model*>(files[f]->findNode("cylinder"));
      ASSERT_NE(model, nullptr);
      ASSERT_TRUE(model->computeJointMatrices(poses[f]));
    }
    ASSERT_EQ(poses[0].size(), poses[1].size());
    for (size_t j = 0; j < poses[0].size(); ++j){
      for (int k = 0; k < 16; ++k)
        EXPECT_NEAR(poses[0][j].at(k), poses[1][j].at(k), 1e-5f) << j << " " << k;
    }
    //the mesh node keeps its place
    EXPECT_TRUE(sameVector(Vec3f(written->findNode("cylinder")->getTrafo().at(12), written->findNode("cylinder")->getTrafo().at(13),
      written->findNode("cylinder")->getTrafo().at(14)), Vec3f(5, 0, 0)));
  }
}

TEST(ModelWriters, AnimationsOfCubicSplinesAndStepsKeepTheirKeys){
  //a clip made in code: a node moved by a cubic spline and scaled in steps
  std::unique_ptr<ModelFile> model = ModelFile::create();
  SceneNode* box = new SceneNode(SceneNode::GROUP);
  box->setName("box");
  model->getRoot()->addChild(box);
  AnimationClip clip("hop");
  AnimationChannel move;
  move.path = AnimationPath::Translation;
  move.interpolation = Interpolation::CubicSpline;
  move.targetPath = {0};
  move.targetName = "box";
  move.times = {0, 2};
  //in-tangent, value, out-tangent per key
  move.values = {0, 0, 0, 0, 0, 0, 0, 3, 0, 0, -3, 0, 0, 1, 0, 0, 0, 0};
  ASSERT_TRUE(clip.addChannel(move));
  ASSERT_TRUE(clip.addScale("box", {0, 1}, {Vec3f(1, 1, 1), Vec3f(2, 2, 2)}, Interpolation::Step));
  model->addAnimation(clip);
  std::filesystem::path dir = freshDir("splines");
  std::string error;
  std::vector<std::string> warnings;
  ASSERT_TRUE(model->save(utf8(dir/"hop.glb"), &error, &warnings)) << error;
  EXPECT_TRUE(warnings.empty()) << warnings[0];
  std::unique_ptr<ModelFile> written = ModelFile::load(utf8(dir/"hop.glb"), &error);
  ASSERT_NE(written, nullptr) << error;
  ASSERT_EQ(written->getAnimations().size(), 1u);
  const AnimationClip& read = written->getAnimations()[0];
  ASSERT_EQ(read.getChannels().size(), 2u);
  for (int c = 0; c < 2; ++c){
    const AnimationChannel& a = clip.getChannels()[c];
    const AnimationChannel& b = read.getChannels()[c];
    EXPECT_EQ(a.path, b.path);
    EXPECT_EQ(a.interpolation, b.interpolation);
    EXPECT_EQ(a.times, b.times);
    EXPECT_EQ(a.values, b.values);
    EXPECT_EQ(b.targetName, "box");
  }
}

TEST(ModelWriters, WhatIsLeftOutIsListed){
  std::string error;
  std::filesystem::path dir = freshDir("leftout");
  std::vector<std::string> warnings;
  std::unique_ptr<ModelFile> quad = ModelFile::load("fbx/quad.fbx", &error);
  ASSERT_NE(quad, nullptr) << error;
  Material other("other");
  static_cast<Model*>(quad->findNode("quad"))->setMaterial(1, &other);
  ASSERT_TRUE(quad->save(utf8(dir/"quad.glb"), &error, &warnings)) << error;
  ASSERT_EQ(warnings.size(), 1u);
  EXPECT_EQ(warnings[0], "node quad: its own materials (Model::setMaterial) are left out; the mesh's are written");
}

TEST(ModelWriters, ErrorsGiveAReason){
  std::string error;
  std::unique_ptr<ModelFile> model = ModelFile::load("fbx/quad.fbx", &error);
  ASSERT_NE(model, nullptr) << error;
  std::filesystem::path dir = freshDir("errors");
  EXPECT_FALSE(model->save(utf8(dir/"quad.obj"), &error));
  EXPECT_EQ(error, "unknown file type (glTF and GLB are written)");
  EXPECT_FALSE(model->save(utf8(dir/"missing"/"quad.glb"), &error));
  EXPECT_EQ(error, "cannot write "+utf8(dir/"missing"/"quad.glb"));
}

//! every .gltf and .glb below CGE_GLTF_SAMPLES (as ModelFiles.SampleModelsLoadOrSayWhy) written as GLB and read
//! back: the same nodes, meshes, triangles and textures; the counts and warnings are printed
TEST(ModelWriters, SampleModelsWrittenAndReadBack){
  const char* samples = getenv("CGE_GLTF_SAMPLES");
  if (!samples)
    GTEST_SKIP() << "CGE_GLTF_SAMPLES isn't set";
  std::filesystem::path dir = freshDir("samples");
  int written = 0, same = 0, notLoaded = 0;
  std::vector<std::string> different;
  auto count = [](const SceneNode* node, auto& self) -> int{
    int n = 1;
    for (const SceneNode* child : node->getChildren())
      n += self(child, self);
    return n;
  };
  auto summary = [&count](const ModelFile& model){
    int triangles = 0;
    for (const auto& mesh : model.getMeshes())
      triangles += mesh->getNumTriangles();
    int textures = 0;
    for (const auto& material : model.getMaterials()){
      for (const auto* texture : {&material->getDiffuseTexture(), &material->getMetallicRoughnessTexture(),
          &material->getNormalTexture(), &material->getOcclusionTexture(), &material->getEmissiveTexture()})
        textures += *texture ? 1 : 0;
    }
    return std::to_string(count(model.getRoot(), count))+" nodes, "+std::to_string(model.getMeshes().size())+" meshes, "+
      std::to_string(triangles)+" triangles, "+std::to_string(textures)+" textures";
  };
  for (const auto& entry : std::filesystem::recursive_directory_iterator(samples)){
    std::string ext = entry.path().extension().string();
    for (char& c : ext)
      c = (char)tolower((unsigned char)c);
    if (ext != ".gltf" && ext != ".glb")
      continue;
    std::string error;
    std::unique_ptr<ModelFile> model = ModelFile::load(utf8(entry.path()), &error);
    if (!model){
      ++notLoaded;
      continue;
    }
    std::string name = utf8(std::filesystem::relative(entry.path(), samples));
    std::string path = utf8(dir/"sample.glb");
    std::vector<std::string> warnings;
    ASSERT_TRUE(model->save(path, &error, &warnings)) << name << ": " << error;
    ++written;
    std::unique_ptr<ModelFile> read = ModelFile::load(path, &error);
    ASSERT_NE(read, nullptr) << name << ": " << error;
    std::string before = summary(*model), after = summary(*read);
    std::cout << name << ": " << before;
    for (const std::string& warning : warnings)
      std::cout << "; " << warning;
    std::cout << "\n";
    if (before == after)
      ++same;
    else
      different.push_back(name+": "+before+" became "+after);
  }
  std::cout << written << " written, " << same << " read back the same, " << notLoaded << " not loaded\n";
  for (const std::string& d : different)
    std::cout << "DIFFERENT " << d << "\n";
  EXPECT_TRUE(different.empty());
}

TEST(SharedTextures, ModelFilesNamingTheSameImageShareItsTexture){
  std::string error;
  std::unique_ptr<ModelFile> parts = ModelFile::load("gltf/parts.gltf", &error);
  ASSERT_NE(parts, nullptr) << error;
  std::unique_ptr<ModelFile> quad = ModelFile::load("gltf/quad_picture_file.gltf", &error);
  ASSERT_NE(quad, nullptr) << error;
  auto pictureOf = [](const ModelFile& model){
    for (const auto& material : model.getMaterials()){
      if (material->getDiffuseTexture())
        return material->getDiffuseTexture();
    }
    return std::shared_ptr<MaterialTexture>();
  };
  std::shared_ptr<MaterialTexture> a = pictureOf(*parts);
  std::shared_ptr<MaterialTexture> b = pictureOf(*quad);
  ASSERT_NE(a, nullptr);
  EXPECT_EQ(a, b);
  EXPECT_EQ(a->getPath(), "gltf/picture.png");
  EXPECT_EQ(a->getName(), "gltf/picture.png");
  EXPECT_EQ(MaterialTexture::findShared("gltf/./sub/../picture.png"), a);
  //a level's texture of the image too
  Level level;
  EXPECT_EQ(level.loadTexture("gltf/picture.png", &error), a);
  //embedded images aren't shared
  std::unique_ptr<ModelFile> embedded = ModelFile::load("gltf/parts_embedded.gltf", &error);
  ASSERT_NE(embedded, nullptr) << error;
  EXPECT_NE(pictureOf(*embedded), a);
  EXPECT_EQ(pictureOf(*embedded)->getPath(), "");
  //an FBX file's texture, found as ..\image.png next to it, and a level's
  std::unique_ptr<ModelFile> fbx = ModelFile::load("fbx/scene.fbx", &error);
  ASSERT_NE(fbx, nullptr) << error;
  std::shared_ptr<MaterialTexture> image = MaterialTexture::findShared("image.png");
  ASSERT_NE(image, nullptr);
  EXPECT_EQ(level.loadTexture("image.png", &error), image);
  bool used = false;
  for (const auto& material : fbx->getMaterials())
    used |= material->getDiffuseTexture() == image;
  EXPECT_TRUE(used);
}

TEST(SharedTextures, ATextureUnusedIsLoadedAgain){
  std::string error;
  std::unique_ptr<ModelFile> quad = ModelFile::load("gltf/quad_picture_file.gltf", &error);
  ASSERT_NE(quad, nullptr) << error;
  ASSERT_NE(MaterialTexture::findShared("gltf/picture.png"), nullptr);
  quad.reset();
  EXPECT_EQ(MaterialTexture::findShared("gltf/picture.png"), nullptr);
  quad = ModelFile::load("gltf/quad_picture_file.gltf", &error);
  ASSERT_NE(quad, nullptr) << error;
  std::shared_ptr<MaterialTexture> texture = MaterialTexture::findShared("gltf/picture.png");
  ASSERT_NE(texture, nullptr);
  ASSERT_NE(texture->getImage(), nullptr);
}

TEST(SharedTextures, PathsAreMadeComparable){
  EXPECT_EQ(MaterialTexture::normalizePath("a\\b\\c.png"), "a/b/c.png");
  EXPECT_EQ(MaterialTexture::normalizePath("./a//b/../c.png"), "a/c.png");
  EXPECT_EQ(MaterialTexture::normalizePath("../a/c.png"), "../a/c.png");
  EXPECT_EQ(MaterialTexture::normalizePath("/x/./y.png"), "/x/y.png");
  EXPECT_EQ(MaterialTexture::normalizePath("C:\\x\\y.png"), "C:/x/y.png");
}
