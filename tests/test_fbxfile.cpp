// ModelFile: binary FBX files (tests/data/fbx, written by make_fixtures.py)
// read into meshes, materials and a node hierarchy, and files with errors.

#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <image/image.h>
#include <mesh/mesh.h>
#include <mesh/model.h>
#include <mesh/modelfile.h>
#include <renderer/material.h>
#include <renderer/scenenode.h>

using namespace CGE;

namespace{

::testing::AssertionResult isNear(const Vec3f& v, float x, float y, float z, float tolerance = 1e-4f){
  if (fabs(v.x-x) <= tolerance && fabs(v.y-y) <= tolerance && fabs(v.z-z) <= tolerance)
    return ::testing::AssertionSuccess();
  return ::testing::AssertionFailure() << "(" << v.x << ", " << v.y << ", " << v.z << ") instead of ("
    << x << ", " << y << ", " << z << ")";
}

std::unique_ptr<ModelFile> load(const std::string& name, std::string* error = nullptr){
  //the files are assets below tests/data (main.cpp sets the root)
  return ModelFile::load("fbx/"+name, error);
}

::testing::AssertionResult hasTriangle(const Mesh& mesh, int index, int v0, int v1, int v2){
  const Triangle* tri = mesh.getTriangleIndices(index);
  if (tri->v0 == v0 && tri->v1 == v1 && tri->v2 == v2)
    return ::testing::AssertionSuccess();
  return ::testing::AssertionFailure() << "triangle " << index << " is (" << tri->v0 << ", " << tri->v1 << ", "
    << tri->v2 << ") instead of (" << v0 << ", " << v1 << ", " << v2 << ")";
}

//! where the node's transformation (in its parent) takes a direction
Vec3f direction(const SceneNode* node, const Vec3f& v){
  return node->getTrafo()*v-node->getTrafo()*Vec3f(0, 0, 0);
}

//! the triangle's normal from its corners (counter-clockwise is the front)
Vec3f faceNormal(const Mesh& mesh, int index){
  const Triangle* tri = mesh.getTriangleIndices(index);
  Vec3f a = mesh.getVertex(tri->v0), b = mesh.getVertex(tri->v1), c = mesh.getVertex(tri->v2);
  return (b-a).cross(c-a);
}

}

TEST(FbxFiles, AQuadWithItsNodeAndMaterial){
  std::string error;
  std::unique_ptr<ModelFile> model = load("quad.fbx", &error);
  ASSERT_NE(model, nullptr) << error;
  EXPECT_TRUE(model->getWarnings().empty());
  SceneNode* root = model->getRoot();
  ASSERT_EQ(root->getChildren().size(), 1u);
  SceneNode* quad = root->getChildren()[0];
  EXPECT_EQ(quad->getName(), "quad");
  ASSERT_EQ(quad->getType(), SceneNode::MESH);
  //centimetres become metres
  EXPECT_TRUE(isNear(quad->getTrafo()*Vec3f(0, 0, 0), 1, 0, 0));

  ASSERT_EQ(model->getMeshes().size(), 1u);
  const Mesh& mesh = *model->getMeshes()[0];
  EXPECT_EQ(static_cast<Model*>(quad)->getMesh(), &mesh);
  //the geometry has no name: the model's
  EXPECT_EQ(mesh.getName(), "quad");
  ASSERT_EQ(mesh.getNumVertices(), 4);
  EXPECT_TRUE(isNear(mesh.getVertex(2), 2, 1, 0));
  //a fan around the first corner
  ASSERT_EQ(mesh.getNumTriangles(), 2);
  EXPECT_TRUE(hasTriangle(mesh, 0, 0, 1, 2));
  EXPECT_TRUE(hasTriangle(mesh, 1, 0, 2, 3));
  ASSERT_EQ(mesh.getNumNormals(), 4);
  EXPECT_TRUE(isNear(mesh.getStoredNormal(3), 0, 0, 1));
  //FBX's v is from the bottom of the image (as OBJ's); the mesh keeps it from the top
  ASSERT_EQ(mesh.getNumTexCoords(), 4);
  EXPECT_TRUE(isNear(mesh.getTexCoord(2), 1, 0, -1));
  EXPECT_TRUE(isNear(mesh.getTexCoord(0), 0, 1, -1));
  EXPECT_EQ(mesh.getNumColors(), 0);

  ASSERT_EQ(mesh.getSubMeshes().size(), 1u);
  EXPECT_EQ(mesh.getSubMeshes()[0].count, 6);
  const Material& red = *mesh.getMaterials()[mesh.getSubMeshes()[0].material];
  EXPECT_EQ(red.getName(), "red");
  EXPECT_EQ(red.getShading(), Material::Shading::Phong);
  //the diffuse colour times its factor; Lambert has no highlight
  EXPECT_FLOAT_EQ(red.getDiffuse().r, 0.5f);
  EXPECT_FLOAT_EQ(red.getDiffuse().g, 0);
  EXPECT_FLOAT_EQ(red.getSpecular().r, 0);
  EXPECT_FLOAT_EQ(red.getOpacity(), 1);
  EXPECT_FALSE(red.isTransparent());
  EXPECT_EQ(red.getDiffuseTexture(), nullptr);
}

class FbxScene : public ::testing::Test{
protected:
  void SetUp() override{
    std::string error;
    model_ = load("scene.fbx", &error);
    ASSERT_NE(model_, nullptr) << error;
    EXPECT_EQ(error, "");
  }
  std::unique_ptr<ModelFile> model_;
};

TEST_F(FbxScene, HasTheNodesOfTheFile){
  EXPECT_TRUE(model_->getWarnings().empty());
  SceneNode* root = model_->getRoot();
  ASSERT_EQ(root->getChildren().size(), 3u);
  EXPECT_EQ(root->getChildren()[0]->getName(), "box");
  EXPECT_EQ(root->getChildren()[1]->getName(), "instance");
  EXPECT_EQ(root->getChildren()[2]->getName(), "moved");
  SceneNode* box = model_->findNode("box");
  ASSERT_EQ(box->getChildren().size(), 5u);
  EXPECT_EQ(box->getChildren()[0]->getName(), "pivot");
  EXPECT_EQ(box->getChildren()[4]->getName(), "zyx");
  EXPECT_EQ(model_->findNode("pivot")->getType(), SceneNode::GROUP);
  EXPECT_EQ(model_->findNode("tip")->getParent(), model_->findNode("pivot"));
}

TEST_F(FbxScene, NodesHaveFbxsTransformations){
  //a rotation of 90 degrees around y about a pivot at x = 1 m
  EXPECT_TRUE(isNear(model_->findNode("pivot")->getTrafo()*Vec3f(0, 0, 0), 1, 0, 1));
  EXPECT_TRUE(isNear(direction(model_->findNode("pivot"), Vec3f(1, 0, 0)), 0, 0, -1));
  EXPECT_TRUE(isNear(model_->findNode("tip")->getWorldTrafo()*Vec3f(0, 0, 0), 1, 2, 1));
  //scaled by 2 about a pivot at y = 0.5 m, then moved by the scaling offset
  EXPECT_TRUE(isNear(model_->findNode("scaled")->getTrafo()*Vec3f(0, 0, 0), 0.1f, -0.5f, 0));
  EXPECT_TRUE(isNear(direction(model_->findNode("scaled"), Vec3f(1, 0, 0)), 2, 0, 0));
  //the pre-rotation (z) after the rotation (x)
  EXPECT_TRUE(isNear(direction(model_->findNode("pre"), Vec3f(1, 0, 0)), 0, 1, 0));
  //without RotationActive, no pre-rotation and the order XYZ: y turns x to -z
  EXPECT_TRUE(isNear(direction(model_->findNode("inactive"), Vec3f(1, 0, 0)), 0, 0, -1));
  //the order ZYX: x after y
  EXPECT_TRUE(isNear(direction(model_->findNode("zyx"), Vec3f(1, 0, 0)), 0, 1, 0));
}

TEST_F(FbxScene, PolygonsBecomeSubmeshesByMaterial){
  ASSERT_EQ(model_->getMeshes().size(), 2u);
  const Mesh& box = *model_->getMeshes()[0];
  EXPECT_EQ(box.getName(), "box");
  //normals by polygon: each face's four corners are vertices of their own
  EXPECT_EQ(box.getNumVertices(), 24);
  EXPECT_EQ(box.getNumNormals(), 24);
  EXPECT_EQ(box.getNumTexCoords(), 0);
  ASSERT_EQ(box.getNumTriangles(), 12);
  ASSERT_EQ(box.getSubMeshes().size(), 2u);
  EXPECT_EQ(box.getSubMeshes()[0].offset, 0);
  EXPECT_EQ(box.getSubMeshes()[0].count, 24);
  EXPECT_EQ(box.getSubMeshes()[1].offset, 24);
  EXPECT_EQ(box.getSubMeshes()[1].count, 12);
  EXPECT_TRUE(isNear(box.getVertex(2), 1, 1, 0));
  EXPECT_TRUE(isNear(box.getStoredNormal(0), 0, 0, -1));
  //each triangle faces as its normal says
  for (int t = 0; t < box.getNumTriangles(); ++t){
    Vec3f n = faceNormal(box, t);
    n.normalize();
    EXPECT_TRUE(isNear(n, box.getStoredNormal(box.getTriangleIndices(t)->v0).x,
      box.getStoredNormal(box.getTriangleIndices(t)->v0).y, box.getStoredNormal(box.getTriangleIndices(t)->v0).z)) << t;
  }
  //colours by control point: corner 0 is red
  ASSERT_EQ(box.getNumColors(), 24);
  Vec4f red = box.getColor(0);
  EXPECT_FLOAT_EQ(red.x, 1);
  EXPECT_FLOAT_EQ(red.y, 0);
  EXPECT_FLOAT_EQ(box.getColor(1).y, 1);
}

TEST_F(FbxScene, ModelsShareTheirMeshUnlessTheGeometryMoves){
  Model* box = static_cast<Model*>(model_->findNode("box"));
  Model* instance = static_cast<Model*>(model_->findNode("instance"));
  Model* moved = static_cast<Model*>(model_->findNode("moved"));
  EXPECT_EQ(box->getMesh(), model_->getMeshes()[0].get());
  EXPECT_EQ(instance->getMesh(), box->getMesh());
  EXPECT_TRUE(isNear(instance->getTrafo()*Vec3f(0, 0, 0), 3, 0, 0));
  //the geometric translation moves the mesh, not the node
  EXPECT_EQ(moved->getMesh(), model_->getMeshes()[1].get());
  EXPECT_TRUE(isNear(moved->getTrafo()*Vec3f(0, 0, 0), 0, 0, 0));
  EXPECT_TRUE(isNear(moved->getMesh()->getVertex(0), 0, 1, 0));
  //the materials are shared too
  EXPECT_EQ(moved->getMesh()->getMaterials()[0], box->getMesh()->getMaterials()[0]);
  EXPECT_EQ(model_->getMaterials().size(), 2u);
}

TEST_F(FbxScene, MaterialsAreMappedOntoPhong){
  const Mesh& box = *model_->getMeshes()[0];
  const Material& shiny = *box.getMaterials()[box.getSubMeshes()[0].material];
  EXPECT_EQ(shiny.getName(), "shiny");
  EXPECT_EQ(shiny.getShading(), Material::Shading::Phong);
  EXPECT_FLOAT_EQ(shiny.getDiffuse().b, 1);
  EXPECT_FLOAT_EQ(shiny.getSpecular().r, 0.5f);
  EXPECT_FLOAT_EQ(shiny.getPower(), 32);
  EXPECT_FLOAT_EQ(shiny.getOpacity(), 0.25f);
  EXPECT_TRUE(shiny.isTransparent());
  //the texture embedded in the file
  ASSERT_NE(shiny.getDiffuseTexture(), nullptr);
  const Image* picture = shiny.getDiffuseTexture()->getImage();
  ASSERT_NE(picture, nullptr);
  EXPECT_EQ(picture->getWidth(), 3u);
  EXPECT_EQ(picture->getHeight(), 2u);
  EXPECT_EQ(picture->getData()[0], 255);
  EXPECT_EQ(picture->getData()[1], 0);

  const Material& templated = *box.getMaterials()[box.getSubMeshes()[1].material];
  EXPECT_EQ(templated.getName(), "templated");
  //the diffuse colour from the template in Definitions
  EXPECT_FLOAT_EQ(templated.getDiffuse().r, 0);
  EXPECT_FLOAT_EQ(templated.getDiffuse().g, 1);
  //without Opacity: 1 minus the transparency factor times the transparent colour
  EXPECT_FLOAT_EQ(templated.getOpacity(), 0.5f);
  //the file next to the model, found by its relative path (with backslashes)
  ASSERT_NE(templated.getDiffuseTexture(), nullptr);
  EXPECT_EQ(templated.getDiffuseTexture()->getImage()->getWidth(), 3u);
}

TEST_F(FbxScene, BoundsCoverTheTransformedMeshes){
  BBox bounds = model_->getBounds();
  EXPECT_TRUE(isNear(bounds.getMin(), 0, 0, 0));
  EXPECT_TRUE(isNear(bounds.getMax(), 4, 2, 1));
}

TEST(FbxFiles, OtherAxesAreConverted){
  std::string error;
  std::unique_ptr<ModelFile> model = load("zup.fbx", &error);
  ASSERT_NE(model, nullptr) << error;
  EXPECT_TRUE(model->getWarnings().empty());
  SceneNode* up = model->findNode("up");
  ASSERT_NE(up, nullptr);
  //z up, y to the back, in metres: (0, 1, 3) is 3 m up and 1 m back
  EXPECT_TRUE(isNear(up->getTrafo()*Vec3f(0, 0, 0), 0, 3, -1));
  //turned 90 degrees around the file's z, the engine's y
  EXPECT_TRUE(isNear(direction(up, Vec3f(1, 0, 0)), 0, 0, -1));
  const Mesh& tri = *model->getMeshes()[0];
  EXPECT_TRUE(isNear(tri.getVertex(2), 0, 2, 0));
  //without normals: flat ones, facing the front
  ASSERT_EQ(tri.getNumNormals(), 1);
  EXPECT_TRUE(isNear(tri.getStoredNormal(0), 0, 0, 1));
  EXPECT_EQ(tri.getTriangleIndices(0)->normdata[0], 0);
}

TEST(FbxFiles, MirroredFilesKeepTheirTrianglesFacingOut){
  std::string error;
  std::unique_ptr<ModelFile> model = load("mirrored.fbx", &error);
  ASSERT_NE(model, nullptr) << error;
  const Mesh& tri = *model->getMeshes()[0];
  EXPECT_TRUE(isNear(tri.getVertex(1), -1, 0, 0));
  //turned, so that the front still faces +z
  EXPECT_TRUE(hasTriangle(tri, 0, 0, 2, 1));
  EXPECT_TRUE(isNear(tri.getStoredNormal(0), 0, 0, 1));
}

TEST(FbxFiles, LayersAreReadInEachMapping){
  std::string error;
  std::unique_ptr<ModelFile> model = load("mappings.fbx", &error);
  ASSERT_NE(model, nullptr) << error;
  EXPECT_TRUE(model->getWarnings().empty());
  ASSERT_EQ(model->getMeshes().size(), 3u);
  //by control point and by corner; the corners the two triangles share are one vertex
  const Mesh& byVertex = *model->getMeshes()[0];
  ASSERT_EQ(byVertex.getNumVertices(), 4);
  EXPECT_TRUE(hasTriangle(byVertex, 0, 0, 1, 2));
  EXPECT_TRUE(hasTriangle(byVertex, 1, 0, 2, 3));
  EXPECT_TRUE(isNear(byVertex.getStoredNormal(2), 0, 0, 1));
  //(0, 1) from the bottom
  EXPECT_TRUE(isNear(byVertex.getTexCoord(3), 0, 0, -1));
  Vec4f blue = byVertex.getColor(3);
  EXPECT_FLOAT_EQ(blue.x, 0);
  EXPECT_FLOAT_EQ(blue.z, 1);
  EXPECT_FLOAT_EQ(blue.w, 0.5f);
  EXPECT_FLOAT_EQ(byVertex.getColor(0).x, 1);

  const Mesh& allSame = *model->getMeshes()[1];
  ASSERT_EQ(allSame.getNumNormals(), 3);
  EXPECT_TRUE(isNear(allSame.getStoredNormal(1), 0, 1, 0));

  //a concave hexagon (an L of 3 square metres): four triangles inside it, all facing +z
  const Mesh& ell = *model->getMeshes()[2];
  ASSERT_EQ(ell.getNumTriangles(), 4);
  float area = 0;
  for (int t = 0; t < 4; ++t){
    Vec3f n = faceNormal(ell, t);
    EXPECT_GT(n.z, 0) << t;
    area += n.length()/2;
  }
  EXPECT_NEAR(area, 3, 1e-4);
}

TEST(FbxFiles, WhatIsLeftOutIsListed){
  std::string error;
  std::unique_ptr<ModelFile> model = load("problems.fbx", &error);
  ASSERT_NE(model, nullptr) << error;
  std::vector<std::string> expected = {
    "cameras are left out",
    "animations are left out",
    "skins are left out",
    "mesh bad: LayerElementNormal mapped ByEdge is left out",
    "mesh bad: polygons with corners past the vertices use the first vertex",
    "image gone.png was not found",
    "material missing: its Bump texture is left out (diffuse textures are read)",
    "mesh bad: polygons without a material get a grey one",
  };
  EXPECT_EQ(model->getWarnings(), expected);
  const Mesh& bad = *model->getMeshes()[0];
  EXPECT_EQ(bad.getNumTriangles(), 2);
  ASSERT_EQ(bad.getSubMeshes().size(), 2u);
  const Material& grey = *bad.getMaterials()[bad.getSubMeshes()[1].material];
  EXPECT_EQ(grey.getName(), "default");
  EXPECT_EQ(bad.getMaterials()[bad.getSubMeshes()[0].material]->getDiffuseTexture(), nullptr);
}

TEST(FbxFiles, ErrorsGiveAReason){
  std::string error;
  EXPECT_EQ(load("nothere.fbx", &error), nullptr);
  EXPECT_EQ(error, "file not found");
  EXPECT_EQ(load("ascii.fbx", &error), nullptr);
  EXPECT_EQ(error, "ASCII FBX is not supported (binary FBX 7.x is read)");
  EXPECT_EQ(load("old.fbx", &error), nullptr);
  EXPECT_EQ(error, "FBX version 6100 is not supported (binary FBX 7.x is read)");
  EXPECT_EQ(load("truncated.fbx", &error), nullptr);
  EXPECT_EQ(error.compare(0, 23, "the file is damaged (a "), 0) << error;
  EXPECT_EQ(ModelFile::load("image.png", &error), nullptr);
  EXPECT_NE(error.find("FBX"), std::string::npos);
}
