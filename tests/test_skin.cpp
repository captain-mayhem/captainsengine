// Skins: the ways to the joints (NodePath), the joint matrices (Skin), the
// skins of glTF files (tests/data/gltf, written by make_fixtures.py) on
// their models, and their copies. The skinned drawing is tested in
// test_drawing.cpp.

#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <math/ray.h>
#include <mesh/animation.h>
#include <mesh/mesh.h>
#include <mesh/model.h>
#include <mesh/modelfile.h>
#include <mesh/skin.h>
#include <renderer/scenenode.h>

using namespace CGE;

namespace{

const float kPi = 3.14159265358979f;

::testing::AssertionResult isNear(const Vec3f& v, float x, float y, float z, float tolerance = 1e-4f){
  if (fabs(v.x-x) <= tolerance && fabs(v.y-y) <= tolerance && fabs(v.z-z) <= tolerance)
    return ::testing::AssertionSuccess();
  return ::testing::AssertionFailure() << "(" << v.x << ", " << v.y << ", " << v.z << ") instead of ("
    << x << ", " << y << ", " << z << ")";
}

std::unique_ptr<ModelFile> load(const std::string& name){
  std::string error;
  std::unique_ptr<ModelFile> model = ModelFile::load("gltf/"+name, &error);
  EXPECT_NE(model, nullptr) << error;
  return model;
}

Model* modelNamed(SceneNode* root, const std::string& name){
  SceneNode* node = root->findNode(name);
  if (!node || node->getType() != SceneNode::MESH)
    return nullptr;
  return static_cast<Model*>(node);
}

bool hasWarning(const ModelFile& model, const std::string& text){
  for (const std::string& warning : model.getWarnings()){
    if (warning == text)
      return true;
  }
  return false;
}

std::string warningsOf(const ModelFile& model){
  std::string text;
  for (const std::string& warning : model.getWarnings())
    text += "\n  "+warning;
  return text;
}

//! the vertex of the cylinder's ring (0 at the bottom, 8 at the top) and side (0 at +x, 2 at +z)
int cylinderVertex(int ring, int side){
  return ring*8+side;
}

//! where a vertex of a skinned model is drawn, in the space of the hierarchy's top
Vec3f drawnAt(const Model& model, int vertex){
  std::vector<Matrix> joints;
  EXPECT_TRUE(model.computeJointMatrices(joints));
  return model.getWorldTrafo()*model.getMesh()->getSkinnedVertex(vertex, joints);
}

}

TEST(NodePaths, LeadUpToTheCommonAncestorAndDown){
  SceneNode root(SceneNode::GROUP);
  SceneNode* a = new SceneNode(SceneNode::GROUP);
  SceneNode* b = new SceneNode(SceneNode::GROUP);
  SceneNode* c = new SceneNode(SceneNode::GROUP);
  SceneNode* d = new SceneNode(SceneNode::GROUP);
  root.addChild(a);
  root.addChild(b);
  b->addChild(c);
  b->addChild(d);
  NodePath path = NodePath::between(a, d);
  ASSERT_TRUE(path.isValid());
  EXPECT_EQ(path.up, 1);
  EXPECT_EQ(path.down, (std::vector<int>{1, 1}));
  EXPECT_EQ(path.resolve(a), d);
  //to itself, to a child and to a parent
  EXPECT_EQ(NodePath::between(b, b).up, 0);
  EXPECT_TRUE(NodePath::between(b, b).down.empty());
  EXPECT_EQ(NodePath::between(b, c).resolve(b), c);
  EXPECT_EQ(NodePath::between(c, b).up, 1);
  EXPECT_EQ(NodePath::between(c, b).resolve(c), b);
  //in a copy, the way leads to the copy's nodes
  std::unique_ptr<SceneNode> copy(root.clone());
  SceneNode* copyA = copy->getChildren()[0];
  SceneNode* copyD = copy->getChildren()[1]->getChildren()[1];
  EXPECT_EQ(path.resolve(copyA), copyD);
  //nodes in different hierarchies have no way between them
  SceneNode other(SceneNode::GROUP);
  EXPECT_FALSE(NodePath::between(a, &other).isValid());
  EXPECT_EQ(NodePath().resolve(a), nullptr);
  //a way past the hierarchy finds nothing
  EXPECT_EQ(path.resolve(&other), nullptr);
  EXPECT_EQ(path.resolve(c), nullptr);
}

TEST(Skins, JointMatricesTakeTheBindPoseIntoTheMeshNodesSpace){
  //a joint bound at (0, 1, 0), now turned a quarter round z there; the mesh
  //node at (5, 0, 0)
  Skin skin("arm");
  skin.addJoint("elbow", Matrix(Matrix::Translation, Vec3f(0, -1, 0)));
  EXPECT_EQ(skin.getNumJoints(), 1);
  EXPECT_EQ(skin.getJointName(0), "elbow");
  Matrix joint = Matrix(Matrix::Translation, Vec3f(0, 1, 0))*Matrix(Matrix::Rotation, Vec3f(0, 0, 1), kPi/2);
  std::vector<Matrix> matrices;
  skin.computeJointMatrices(Matrix(Matrix::Translation, Vec3f(5, 0, 0)), {joint}, matrices);
  ASSERT_EQ(matrices.size(), 1u);
  //(0.25, 1.5, 0): 0.5 above the joint, so 0.5 left of it, in the mesh node's space
  EXPECT_TRUE(isNear(matrices[0]*Vec3f(0.25f, 1.5f, 0), -5.5f, 1.25f, 0));
  //missing joint transformations give fewer matrices
  skin.computeJointMatrices(Matrix(Matrix::Identity), {}, matrices);
  EXPECT_TRUE(matrices.empty());
}

TEST(Skins, PointsFollowTheirJointsByWeight){
  std::vector<Matrix> joints = {Matrix(Matrix::Translation, Vec3f(2, 0, 0)), Matrix(Matrix::Translation, Vec3f(0, 4, 0))};
  const float both[4] = {0, 1, 0, 0};
  const float quarter[4] = {0.75f, 0.25f, 0, 0};
  EXPECT_TRUE(isNear(Skin::skinPoint(Vec3f(1, 1, 1), joints, both, quarter), 2.5f, 2, 1));
  //no weights: the point stays
  const float none[4] = {0, 0, 0, 0};
  EXPECT_TRUE(isNear(Skin::skinPoint(Vec3f(1, 1, 1), joints, both, none), 1, 1, 1));
  //joints the matrices don't have are left out
  const float beyond[4] = {5, 0, 0, 0};
  const float firstOnly[4] = {1, 0, 0, 0};
  EXPECT_TRUE(isNear(Skin::skinPoint(Vec3f(1, 1, 1), joints, beyond, firstOnly), 1, 1, 1));
}

TEST(ModelFiles, SkinsKeepTheirJointsAndInverseBindMatrices){
  for (const char* name : {"skinned.gltf", "skinned.glb"}){
    SCOPED_TRACE(name);
    std::unique_ptr<ModelFile> file = load(name);
    ASSERT_NE(file, nullptr);
    EXPECT_TRUE(file->getWarnings().empty()) << warningsOf(*file);
    ASSERT_EQ(file->getSkins().size(), 1u);
    const Skin& skin = *file->getSkins()[0];
    EXPECT_EQ(skin.getName(), "body");
    ASSERT_EQ(skin.getNumJoints(), 3);
    const char* joints[] = {"root", "middle", "top"};
    for (int j = 0; j < 3; ++j){
      EXPECT_EQ(skin.getJointName(j), joints[j]);
      //the joints stand at the heights 0, 1 and 2
      EXPECT_TRUE(isNear(skin.getInverseBind(j)*Vec3f(0, (float)j, 0), 0, 0, 0));
    }
    Model* model = modelNamed(file->getRoot(), "cylinder");
    ASSERT_NE(model, nullptr);
    EXPECT_EQ(model->getSkin(), &skin);
    std::vector<SceneNode*> nodes;
    ASSERT_TRUE(model->getJointNodes(nodes));
    ASSERT_EQ(nodes.size(), 3u);
    for (int j = 0; j < 3; ++j)
      EXPECT_EQ(nodes[j], file->findNode(joints[j]));
  }
}

TEST(ModelFiles, SkinnedVerticesHaveTheirJointsAndNormalisedWeights){
  std::unique_ptr<ModelFile> file = load("skinned.gltf");
  ASSERT_NE(file, nullptr);
  const Mesh& mesh = *file->getMeshes()[0];
  EXPECT_TRUE(mesh.isSkinned());
  ASSERT_EQ(mesh.getNumVertices(), 72);
  ASSERT_EQ(mesh.getNumSkinWeights(), 72);
  for (int ring = 0; ring <= 8; ++ring){
    float y = ring*0.25f;
    //the joint below and the one above; the third ring's weights were stored doubled
    int below = y <= 1 ? 0 : 1;
    float upper = y <= 1 ? y : y-1;
    Vec4f joints = mesh.getJoints(cylinderVertex(ring, 3));
    Vec4f weights = mesh.getWeights(cylinderVertex(ring, 3));
    float total = weights.x+weights.y+weights.z+weights.w;
    EXPECT_NEAR(total, 1, 1e-5f) << "ring " << ring;
    //the stronger joint comes first
    float lower = 1-upper;
    if (lower >= upper){
      EXPECT_EQ(joints.x, (float)below) << "ring " << ring;
      EXPECT_NEAR(weights.x, lower, 1e-5f) << "ring " << ring;
    }
    else{
      EXPECT_EQ(joints.x, (float)below+1) << "ring " << ring;
      EXPECT_NEAR(weights.x, upper, 1e-5f) << "ring " << ring;
    }
  }
}

TEST(ModelFiles, SkinnedMeshesStandInTheirBindPoseWhereverTheirNodeIs){
  //the mesh node stands at x 5; the skin puts the cylinder where it was bound
  std::unique_ptr<ModelFile> file = load("skinned.gltf");
  ASSERT_NE(file, nullptr);
  Model* model = modelNamed(file->getRoot(), "cylinder");
  ASSERT_NE(model, nullptr);
  EXPECT_TRUE(isNear(drawnAt(*model, cylinderVertex(8, 0)), 0.25f, 2, 0));
  EXPECT_TRUE(isNear(drawnAt(*model, cylinderVertex(4, 2)), 0, 1, 0.25f));
  BBox bounds = file->getBounds();
  EXPECT_TRUE(isNear(bounds.getMin(), -0.25f, 0, -0.25f, 1e-3f));
  EXPECT_TRUE(isNear(bounds.getMax(), 0.25f, 2, 0.25f, 1e-3f));
}

TEST(ModelFiles, AnimatedJointsBendTheSkinnedMesh){
  //"bend" turns the middle joint (at the height 1) a quarter round z
  std::unique_ptr<ModelFile> file = load("skinned.gltf");
  ASSERT_NE(file, nullptr);
  const AnimationClip* bend = file->findAnimation("bend");
  ASSERT_NE(bend, nullptr);
  AnimationPlayer player(file->getRoot());
  player.play(bend, AnimationPlayer::Mode::Once);
  player.setTime(1);
  player.apply();
  Model* model = modelNamed(file->getRoot(), "cylinder");
  ASSERT_NE(model, nullptr);
  //the top ring lies on its side 1 left of the middle; the bottom ring stays
  EXPECT_TRUE(isNear(drawnAt(*model, cylinderVertex(8, 0)), -1, 1.25f, 0));
  EXPECT_TRUE(isNear(drawnAt(*model, cylinderVertex(8, 2)), -1, 1, 0.25f));
  EXPECT_TRUE(isNear(drawnAt(*model, cylinderVertex(0, 0)), 0.25f, 0, 0));
  //halfway up the lower half, its weights blend the root and the middle
  //joint: 0.5 of it stays, 0.5 turns round the middle
  Vec3f half = drawnAt(*model, cylinderVertex(2, 0));
  EXPECT_TRUE(isNear(half, 0.5f*0.25f+0.5f*0.5f, 0.5f*0.5f+0.5f*(1+0.25f), 0));
  BBox bounds = file->getBounds();
  EXPECT_NEAR(bounds.getMin().x, -1.0f, 1e-3f);
  EXPECT_NEAR(bounds.getMax().y, 1.25f, 1e-3f);
}

TEST(ModelFiles, CopiesAreSkinnedByTheirOwnJoints){
  std::unique_ptr<ModelFile> file = load("skinned.gltf");
  ASSERT_NE(file, nullptr);
  std::unique_ptr<SceneNode> copy(file->getRoot()->clone());
  Model* original = modelNamed(file->getRoot(), "cylinder");
  Model* model = modelNamed(copy.get(), "cylinder");
  ASSERT_NE(model, nullptr);
  EXPECT_EQ(model->getSkin(), original->getSkin());
  std::vector<SceneNode*> nodes;
  ASSERT_TRUE(model->getJointNodes(nodes));
  EXPECT_EQ(nodes[1], copy->findNode("middle"));
  //moving the copy's joint moves the copy only
  copy->findNode("top")->setTrafo(Matrix(Matrix::Translation, Vec3f(0, 2, 0)));
  EXPECT_TRUE(isNear(drawnAt(*model, cylinderVertex(8, 0)), 0.25f, 3, 0));
  EXPECT_TRUE(isNear(drawnAt(*original, cylinderVertex(8, 0)), 0.25f, 2, 0));
  //a copy of the model without its joints isn't skinned
  std::unique_ptr<Model> alone(original->clone());
  std::vector<Matrix> joints;
  EXPECT_FALSE(alone->computeJointMatrices(joints));
  EXPECT_FALSE(alone->getJointNodes(nodes));
}

TEST(ModelFiles, SkinnedMeshesArePickedInTheirPose){
  //the quad from (0, 0) to (1, 2), its top edge on the joint "tip" at 1
  std::unique_ptr<ModelFile> file = load("skinned_quad.gltf");
  ASSERT_NE(file, nullptr);
  Model* model = modelNamed(file->getRoot(), "quad");
  ASSERT_NE(model, nullptr);
  std::vector<Matrix> joints;
  ASSERT_TRUE(model->computeJointMatrices(joints));
  Ray left(Vec3f(0.5f, 1.9f, 5), Vec3f(0, 0, -1));
  Ray right(Vec3f(2.3f, 1.9f, 5), Vec3f(0, 0, -1));
  EXPECT_NEAR(model->getMesh()->intersect(left, &joints), 5, 1e-4f);
  EXPECT_EQ(model->getMesh()->intersect(right, &joints), FLT_MAX);
  //the top edge 2 to the right: the upper half leans over
  file->findNode("tip")->setTrafo(Matrix(Matrix::Translation, Vec3f(2, 1, 0)));
  ASSERT_TRUE(model->computeJointMatrices(joints));
  EXPECT_EQ(model->getMesh()->intersect(left, &joints), FLT_MAX);
  EXPECT_NEAR(model->getMesh()->intersect(right, &joints), 5, 1e-4f);
  //without the joints, the bind pose
  EXPECT_NEAR(model->getMesh()->intersect(left), 5, 1e-4f);
}

TEST(ModelFiles, SkinsTheEngineCantDrawAreLeftOutWithAWarning){
  std::unique_ptr<ModelFile> file = load("skinned_problems.gltf");
  ASSERT_NE(file, nullptr);
  EXPECT_TRUE(hasWarning(*file, "skin big has 65 joints; more than 64 aren't supported, so its mesh isn't skinned"))
    << warningsOf(*file);
  EXPECT_TRUE(hasWarning(*file, "mesh eight: vertices with more than four joints follow their strongest four"))
    << warningsOf(*file);
  EXPECT_TRUE(hasWarning(*file, "mesh eight: vertices without weights follow no joint")) << warningsOf(*file);
  EXPECT_TRUE(hasWarning(*file, "mesh beyond follows joints that skin small doesn't have; it isn't skinned"))
    << warningsOf(*file);
  EXPECT_EQ(modelNamed(file->getRoot(), "many")->getSkin(), nullptr);
  EXPECT_EQ(modelNamed(file->getRoot(), "beyond")->getSkin(), nullptr);
  Model* eight = modelNamed(file->getRoot(), "eight");
  ASSERT_NE(eight->getSkin(), nullptr);
  //the strongest four of 1..8, normalised
  const Mesh& mesh = *eight->getMesh();
  Vec4f joints = mesh.getJoints(0);
  Vec4f weights = mesh.getWeights(0);
  EXPECT_EQ(joints.x, 7);
  EXPECT_EQ(joints.y, 6);
  EXPECT_EQ(joints.z, 5);
  EXPECT_EQ(joints.w, 4);
  EXPECT_NEAR(weights.x, 8.0f/26, 1e-5f);
  EXPECT_NEAR(weights.w, 5.0f/26, 1e-5f);
  //a vertex without weights has none, and stays where it is
  weights = mesh.getWeights(1);
  EXPECT_EQ(weights.x+weights.y+weights.z+weights.w, 0);
}
