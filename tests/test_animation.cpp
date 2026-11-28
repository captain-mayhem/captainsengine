// Animations: quaternions, node poses, the channels' sampling, clips made in
// code and read from glTF (tests/data/gltf/animated.gltf, written by
// make_fixtures.py), and the player with its loops, events and cross-fades.

#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <math/quaternion.h>
#include <mesh/animation.h>
#include <mesh/modelfile.h>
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

//! the same rotation (q and -q are one)
::testing::AssertionResult isNear(const Quaternion& q, const Quaternion& expected, float tolerance = 1e-4f){
  if (fabs(fabs(q.dot(expected))-1) <= tolerance)
    return ::testing::AssertionSuccess();
  return ::testing::AssertionFailure() << "(" << q.x << ", " << q.y << ", " << q.z << ", " << q.w << ") instead of ("
    << expected.x << ", " << expected.y << ", " << expected.z << ", " << expected.w << ")";
}

Vec3f translationOf(const SceneNode* node){
  const float* d = node->getTrafo().getData();
  return Vec3f(d[12], d[13], d[14]);
}

//! a hierarchy root > arm > hand, the arm at (1, 0, 0)
struct Arm{
  Arm() : root(SceneNode::GROUP){
    arm = new SceneNode(SceneNode::GROUP);
    arm->setName("arm");
    arm->setTrafo(Matrix(Matrix::Translation, Vec3f(1, 0, 0)));
    hand = new SceneNode(SceneNode::GROUP);
    hand->setName("hand");
    root.addChild(arm);
    arm->addChild(hand);
  }
  SceneNode root;
  SceneNode* arm;
  SceneNode* hand;
};

//! the arm from x 0 to 2 in 2 s
AnimationClip slide(const std::string& name = "slide"){
  AnimationClip clip(name);
  EXPECT_TRUE(clip.addTranslation("arm", {0, 2}, {Vec3f(0, 0, 0), Vec3f(2, 0, 0)}));
  return clip;
}

AnimationChannel channel(AnimationPath path, Interpolation interpolation, std::vector<float> times,
  std::vector<float> values){
  AnimationChannel result;
  result.path = path;
  result.interpolation = interpolation;
  result.times = times;
  result.values = values;
  return result;
}

}

TEST(Quaternions, RotateAndCombine){
  Quaternion quarter = Quaternion::fromAxisAngle(0, 0, 1, kPi/2);
  //x turns to y
  EXPECT_TRUE(isNear(Matrix(quarter)*Vec3f(1, 0, 0), 0, 1, 0));
  //two quarters are a half
  EXPECT_TRUE(isNear(quarter*quarter, Quaternion::fromAxisAngle(0, 0, 1, kPi)));
  EXPECT_NEAR(quarter.length(), 1, 1e-6f);
  EXPECT_TRUE(isNear(Quaternion(0, 0, 0, 0).normalized(), Quaternion::identity()));
  EXPECT_TRUE(isNear(Quaternion::slerp(Quaternion::identity(), quarter, 0.5f), Quaternion::fromAxisAngle(0, 0, 1, kPi/4)));
}

TEST(NodePoses, MatricesRoundTrip){
  //each branch of the matrix-to-quaternion conversion: w, x, y and z the largest
  Quaternion rotations[] = {Quaternion::fromAxisAngle(0, 1, 0, 0.3f), Quaternion::fromAxisAngle(1, 0, 0, 2.9f),
    Quaternion::fromAxisAngle(0, 1, 0, 2.9f), Quaternion::fromAxisAngle(0, 0, 1, 2.9f)};
  for (const Quaternion& rotation : rotations){
    NodePose pose;
    pose.translation = Vec3f(1, 2, 3);
    pose.rotation = rotation;
    pose.scale = Vec3f(2, 3, 4);
    NodePose back = NodePose::fromMatrix(pose.toMatrix());
    EXPECT_TRUE(isNear(back.translation, 1, 2, 3));
    EXPECT_TRUE(isNear(back.rotation, rotation));
    EXPECT_TRUE(isNear(back.scale, 2, 3, 4));
  }
  //a mirror becomes a negative x scale
  NodePose mirror = NodePose::fromMatrix(Matrix(Matrix::Scale, Vec3f(1, -1, 1)));
  Vec3f p = mirror.toMatrix()*Vec3f(1, 2, 3);
  EXPECT_TRUE(isNear(p, 1, -2, 3));
}

TEST(NodePoses, BlendStraightAndBySlerp){
  NodePose a, b;
  b.translation = Vec3f(2, 0, 0);
  b.rotation = Quaternion::fromAxisAngle(0, 1, 0, kPi/2);
  b.scale = Vec3f(3, 3, 3);
  NodePose half = NodePose::blend(a, b, 0.5f);
  EXPECT_TRUE(isNear(half.translation, 1, 0, 0));
  EXPECT_TRUE(isNear(half.rotation, Quaternion::fromAxisAngle(0, 1, 0, kPi/4)));
  EXPECT_TRUE(isNear(half.scale, 2, 2, 2));
  EXPECT_TRUE(isNear(NodePose::blend(a, b, 0).translation, 0, 0, 0));
  EXPECT_TRUE(isNear(NodePose::blend(a, b, 1).translation, 2, 0, 0));
}

TEST(AnimationChannels, StepHoldsEachKey){
  AnimationChannel c = channel(AnimationPath::Scale, Interpolation::Step, {0, 1}, {1, 1, 1, 2, 2, 2});
  float v[3];
  c.sample(0.99f, v);
  EXPECT_EQ(v[0], 1);
  c.sample(1, v);
  EXPECT_EQ(v[0], 2);
}

TEST(AnimationChannels, LinearInterpolatesAndHoldsTheEnds){
  AnimationChannel c = channel(AnimationPath::Translation, Interpolation::Linear, {1, 3}, {0, 0, 0, 4, 2, 0});
  float v[3];
  c.sample(2, v);
  EXPECT_TRUE(isNear(Vec3f(v[0], v[1], v[2]), 2, 1, 0));
  //before the first key and after the last
  c.sample(-5, v);
  EXPECT_TRUE(isNear(Vec3f(v[0], v[1], v[2]), 0, 0, 0));
  c.sample(10, v);
  EXPECT_TRUE(isNear(Vec3f(v[0], v[1], v[2]), 4, 2, 0));
  //a single key everywhere
  AnimationChannel one = channel(AnimationPath::Translation, Interpolation::Linear, {1}, {7, 8, 9});
  one.sample(0, v);
  EXPECT_EQ(v[2], 9);
  one.sample(5, v);
  EXPECT_EQ(v[0], 7);
}

TEST(AnimationChannels, RotationsTakeTheShorterWay){
  //from +90 to -90 degrees round z, given as the quaternion's negative: the
  //shorter way passes through no turn at all
  Quaternion a = Quaternion::fromAxisAngle(0, 0, 1, kPi/3);
  Quaternion b = Quaternion::fromAxisAngle(0, 0, 1, -kPi/3);
  AnimationChannel c = channel(AnimationPath::Rotation, Interpolation::Linear, {0, 1},
    {a.x, a.y, a.z, a.w, -b.x, -b.y, -b.z, -b.w});
  float v[4];
  c.sample(0.5f, v);
  EXPECT_TRUE(isNear(Quaternion(v[0], v[1], v[2], v[3]), Quaternion::identity()));
}

TEST(AnimationChannels, CubicSplinesUseTheirTangentsPerSecond){
  //0 to 2 in 2 s, leaving at 1 unit per second, arriving at 0: 1.25 at 1 s
  AnimationChannel c = channel(AnimationPath::Translation, Interpolation::CubicSpline, {0, 2},
    {0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 2, 0, 0, 0, 0, 0});
  float v[3];
  c.sample(1, v);
  EXPECT_NEAR(v[0], 1.25f, 1e-5f);
  c.sample(2, v);
  EXPECT_NEAR(v[0], 2, 1e-5f);
}

TEST(AnimationChannels, InvalidChannelsAreRefused){
  AnimationClip clip;
  //too few values, times going back, no keys, not a number
  EXPECT_FALSE(clip.addChannel(channel(AnimationPath::Translation, Interpolation::Linear, {0, 1}, {0, 0, 0})));
  EXPECT_FALSE(clip.addChannel(channel(AnimationPath::Translation, Interpolation::Linear, {1, 0}, {0, 0, 0, 1, 1, 1})));
  EXPECT_FALSE(clip.addChannel(channel(AnimationPath::Scale, Interpolation::Linear, {}, {})));
  EXPECT_FALSE(clip.addChannel(channel(AnimationPath::Scale, Interpolation::Linear, {0}, {NAN, 1, 1})));
  //a spline needs three values per key
  EXPECT_FALSE(clip.addChannel(channel(AnimationPath::Translation, Interpolation::CubicSpline, {0}, {0, 0, 0})));
  EXPECT_TRUE(clip.getChannels().empty());
  EXPECT_EQ(clip.getDuration(), 0);
}

TEST(AnimationChannels, FindTheirNodesByPathOrByName){
  Arm arm;
  AnimationChannel c;
  c.targetPath = AnimationChannel::pathTo(&arm.root, arm.hand);
  EXPECT_EQ(c.targetPath, (std::vector<int>{0, 0}));
  EXPECT_EQ(c.findTarget(&arm.root), arm.hand);
  //in a copy, the copy's node
  std::unique_ptr<SceneNode> copy(arm.root.clone());
  EXPECT_EQ(c.findTarget(copy.get()), copy->getChildren()[0]->getChildren()[0]);
  //by name when the path doesn't lead to it
  AnimationChannel named;
  named.targetName = "hand";
  EXPECT_EQ(named.findTarget(&arm.root), arm.hand);
  named.targetName = "nothere";
  EXPECT_EQ(named.findTarget(&arm.root), nullptr);
  SceneNode other(SceneNode::GROUP);
  EXPECT_TRUE(AnimationChannel::pathTo(&arm.root, &other).empty());
}

TEST(AnimationClips, MadeInCodeHaveTheirLastKeyAsDuration){
  AnimationClip clip("wave");
  EXPECT_TRUE(clip.addRotation("arm", {0, 0.5f, 1.5f}, {Quaternion::identity(), Quaternion::fromAxisAngle(0, 0, 1, 0.5f),
    Quaternion::identity()}));
  EXPECT_TRUE(clip.addScale("hand", {0, 3}, {Vec3f(1, 1, 1), Vec3f(2, 2, 2)}, Interpolation::Step));
  EXPECT_EQ(clip.getName(), "wave");
  EXPECT_EQ(clip.getChannels().size(), 2u);
  EXPECT_FLOAT_EQ(clip.getDuration(), 3);
  EXPECT_EQ(clip.getChannels()[1].targetName, "hand");
}

TEST(AnimationPlayers, LoopAndSayWhen){
  Arm arm;
  AnimationClip clip = slide();
  AnimationPlayer player(&arm.root);
  std::vector<AnimationPlayer::Event> events;
  player.setEventHandler([&](AnimationPlayer::Event event, const AnimationClip* played){
    EXPECT_EQ(played, &clip);
    events.push_back(event);
  });
  player.play(&clip);
  player.update(1);
  EXPECT_TRUE(isNear(translationOf(arm.arm), 1, 0, 0));
  player.update(1.5f);
  EXPECT_NEAR(player.getTime(), 0.5f, 1e-5f);
  EXPECT_TRUE(isNear(translationOf(arm.arm), 0.5f, 0, 0));
  ASSERT_EQ(events.size(), 1u);
  EXPECT_EQ(events[0], AnimationPlayer::Event::Looped);
  EXPECT_TRUE(player.isPlaying());
}

TEST(AnimationPlayers, PlayOnceAndHoldTheEnd){
  Arm arm;
  AnimationClip clip = slide();
  AnimationPlayer player(&arm.root);
  int ended = 0;
  player.setEventHandler([&](AnimationPlayer::Event event, const AnimationClip*){
    if (event == AnimationPlayer::Event::Ended)
      ++ended;
  });
  player.play(&clip, AnimationPlayer::Mode::Once);
  player.update(3);
  EXPECT_TRUE(isNear(translationOf(arm.arm), 2, 0, 0));
  EXPECT_FALSE(player.isPlaying());
  EXPECT_EQ(player.getClip(), &clip);
  player.update(1);
  EXPECT_EQ(ended, 1);
  EXPECT_TRUE(isNear(translationOf(arm.arm), 2, 0, 0));
}

TEST(AnimationPlayers, PlayAtASpeedAndBackwards){
  Arm arm;
  AnimationClip clip = slide();
  AnimationPlayer player(&arm.root);
  player.setSpeed(2);
  EXPECT_EQ(player.getSpeed(), 2);
  player.play(&clip, AnimationPlayer::Mode::Once);
  player.update(0.25f);
  EXPECT_TRUE(isNear(translationOf(arm.arm), 0.5f, 0, 0));
  //backwards from the end
  player.setSpeed(-1);
  player.play(&clip, AnimationPlayer::Mode::Once);
  player.update(0.5f);
  EXPECT_TRUE(isNear(translationOf(arm.arm), 1.5f, 0, 0));
  player.update(5);
  EXPECT_TRUE(isNear(translationOf(arm.arm), 0, 0, 0));
  EXPECT_FALSE(player.isPlaying());
}

TEST(AnimationPlayers, SetTimeShowsAPoseWhenApplied){
  Arm arm;
  AnimationClip clip = slide();
  AnimationPlayer player(&arm.root);
  player.play(&clip);
  player.setTime(1.5f);
  EXPECT_FLOAT_EQ(player.getTime(), 1.5f);
  EXPECT_TRUE(isNear(translationOf(arm.arm), 1, 0, 0));
  player.apply();
  EXPECT_TRUE(isNear(translationOf(arm.arm), 1.5f, 0, 0));
}

TEST(AnimationPlayers, CrossFadeTranslationsAndRotations){
  Arm arm;
  AnimationClip slideClip = slide();
  AnimationClip turn("turn");
  Quaternion quarter = Quaternion::fromAxisAngle(0, 1, 0, kPi/2);
  ASSERT_TRUE(turn.addRotation("arm", {0}, {quarter}));
  ASSERT_TRUE(turn.addTranslation("arm", {0}, {Vec3f(4, 0, 0)}));
  AnimationPlayer player(&arm.root);
  player.play(&slideClip, AnimationPlayer::Mode::Loop);
  player.update(0);
  player.play(&turn, AnimationPlayer::Mode::Loop, 1);
  player.update(0.5f);
  //halfway: from the slide at 0.5 s (x 0.5) to x 4, and an eighth turn
  EXPECT_NEAR(player.getFadeWeight(), 0.5f, 1e-5f);
  EXPECT_TRUE(isNear(translationOf(arm.arm), 2.25f, 0, 0));
  NodePose pose = NodePose::fromMatrix(arm.arm->getTrafo());
  EXPECT_TRUE(isNear(pose.rotation, Quaternion::fromAxisAngle(0, 1, 0, kPi/4)));
  player.update(0.5f);
  EXPECT_EQ(player.getFadeWeight(), 1);
  EXPECT_TRUE(isNear(translationOf(arm.arm), 4, 0, 0));
}

TEST(AnimationPlayers, AnInterruptedFadeGoesOnFromWhereItWas){
  Arm arm;
  AnimationClip a("a"), b("b"), c("c");
  ASSERT_TRUE(a.addTranslation("arm", {0}, {Vec3f(0, 0, 0)}));
  ASSERT_TRUE(b.addTranslation("arm", {0}, {Vec3f(4, 0, 0)}));
  ASSERT_TRUE(c.addTranslation("arm", {0}, {Vec3f(0, 8, 0)}));
  AnimationPlayer player(&arm.root);
  player.play(&a);
  player.play(&b, AnimationPlayer::Mode::Loop, 1);
  player.update(0.5f);
  EXPECT_TRUE(isNear(translationOf(arm.arm), 2, 0, 0));
  //c fades in over the half-done fade: halfway, between (2, 0) and (0, 8)
  player.play(&c, AnimationPlayer::Mode::Loop, 1);
  player.update(0.5f);
  //b went on fading meanwhile: (4, 0) below c's half
  EXPECT_TRUE(isNear(translationOf(arm.arm), 2, 4, 0));
  player.update(0.5f);
  EXPECT_TRUE(isNear(translationOf(arm.arm), 0, 8, 0));
}

TEST(AnimationPlayers, StopGoesBackToTheRestPoses){
  Arm arm;
  AnimationClip clip = slide();
  AnimationPlayer player(&arm.root);
  player.play(&clip);
  player.update(1);
  EXPECT_TRUE(isNear(translationOf(arm.arm), 1, 0, 0));
  //at once: the arm stood at x 1 before it was first moved, at (1, 0, 0)
  player.stop();
  EXPECT_EQ(player.getClip(), nullptr);
  EXPECT_FALSE(player.isPlaying());
  EXPECT_TRUE(isNear(translationOf(arm.arm), 1, 0, 0));
  //with a fade: from the slide's x 2 back to 1, halfway at 1.5
  player.play(&clip);
  player.update(1.5f);
  player.stop(1);
  player.update(0.5f);
  EXPECT_LT(player.getFadeWeight(), 1);
  EXPECT_TRUE(isNear(translationOf(arm.arm), 1.5f, 0, 0));
  player.update(0.5f);
  EXPECT_TRUE(isNear(translationOf(arm.arm), 1, 0, 0));
  EXPECT_EQ(player.getFadeWeight(), 1);
}

TEST(AnimationPlayers, NodesNoClipMovesBelongToTheGameAgain){
  Arm arm;
  AnimationClip handClip("hand");
  ASSERT_TRUE(handClip.addTranslation("hand", {0}, {Vec3f(0, 1, 0)}));
  AnimationClip clip = slide();
  AnimationPlayer player(&arm.root);
  player.play(&clip);
  player.update(1);
  //the hand clip doesn't move the arm: it goes back to its rest pose, then the game moves it
  player.play(&handClip);
  player.update(0);
  EXPECT_TRUE(isNear(translationOf(arm.arm), 1, 0, 0));
  arm.arm->setTrafo(Matrix(Matrix::Translation, Vec3f(7, 0, 0)));
  player.update(0.1f);
  EXPECT_TRUE(isNear(translationOf(arm.arm), 7, 0, 0));
  EXPECT_TRUE(isNear(translationOf(arm.hand), 0, 1, 0));
  //resetPose puts the hand back
  player.resetPose();
  EXPECT_TRUE(isNear(translationOf(arm.hand), 0, 0, 0));
}

TEST(AnimationPlayers, TheEventHandlerMayPlayAnotherClip){
  Arm arm;
  AnimationClip first = slide("first");
  AnimationClip second("second");
  ASSERT_TRUE(second.addTranslation("arm", {0, 1}, {Vec3f(5, 0, 0), Vec3f(6, 0, 0)}));
  AnimationPlayer player(&arm.root);
  player.setEventHandler([&](AnimationPlayer::Event event, const AnimationClip* clip){
    if (event == AnimationPlayer::Event::Ended && clip == &first)
      player.play(&second, AnimationPlayer::Mode::Once);
  });
  player.play(&first, AnimationPlayer::Mode::Once);
  player.update(2.5f);
  //the first clip's end was shown, and the second one is next
  EXPECT_TRUE(isNear(translationOf(arm.arm), 2, 0, 0));
  EXPECT_EQ(player.getClip(), &second);
  player.update(0.5f);
  EXPECT_TRUE(isNear(translationOf(arm.arm), 5.5f, 0, 0));
}

TEST(AnimationPlayers, SetRootForgetsTheClipsAndLeavesTheNodes){
  Arm arm;
  AnimationClip clip = slide();
  AnimationPlayer player;
  player.update(1);
  player.setRoot(&arm.root);
  EXPECT_EQ(player.getRoot(), &arm.root);
  player.play(&clip);
  player.update(1);
  player.setRoot(nullptr);
  EXPECT_EQ(player.getClip(), nullptr);
  //nothing to move: no crash, the arm stays
  player.update(1);
  EXPECT_TRUE(isNear(translationOf(arm.arm), 1, 0, 0));
}

TEST(AnimationPlayers, GltfAnimationsPlayOnACopyOfTheNodes){
  std::string error;
  std::unique_ptr<ModelFile> file = ModelFile::load("gltf/animated.gltf", &error);
  ASSERT_NE(file, nullptr) << error;
  ASSERT_EQ(file->getAnimations().size(), 4u);
  EXPECT_EQ(file->getAnimations()[3].getName(), "animation 3");
  //the morph target's weights are left out with a warning
  EXPECT_TRUE(file->getAnimations()[3].getChannels().empty());
  bool warned = false;
  for (const std::string& warning : file->getWarnings())
    warned |= warning == "animation animation 3: the morph targets' weights are left out";
  EXPECT_TRUE(warned);
  const AnimationClip* move = file->findAnimation("move");
  const AnimationClip* turn = file->findAnimation("turn");
  const AnimationClip* spline = file->findAnimation("spline");
  ASSERT_NE(move, nullptr);
  ASSERT_NE(turn, nullptr);
  ASSERT_NE(spline, nullptr);
  EXPECT_FLOAT_EQ(move->getDuration(), 2);
  std::unique_ptr<SceneNode> copy(file->getRoot()->clone());
  SceneNode* base = copy->findNode("base");
  SceneNode* arm = copy->findNode("arm");
  SceneNode* hand = copy->findNode("hand");
  AnimationPlayer player(copy.get());
  player.play(move, AnimationPlayer::Mode::Once);
  player.update(1.5f);
  EXPECT_TRUE(isNear(translationOf(base), 1, 1, 0));
  //the original's nodes stay
  EXPECT_TRUE(isNear(translationOf(file->findNode("base")), 0, 0, 0));
  //the arm's quarter turn as normalized shorts, the hand's scale by step
  player.play(turn, AnimationPlayer::Mode::Once);
  player.update(1);
  NodePose armPose = NodePose::fromMatrix(arm->getTrafo());
  EXPECT_TRUE(isNear(armPose.rotation, Quaternion::fromAxisAngle(0, 1, 0, kPi/2), 1e-3f));
  EXPECT_TRUE(isNear(armPose.translation, 1, 0, 0));
  EXPECT_TRUE(isNear(NodePose::fromMatrix(hand->getTrafo()).scale, 2, 2, 2));
  player.play(spline, AnimationPlayer::Mode::Once);
  player.update(1);
  EXPECT_TRUE(isNear(translationOf(hand), 1.25f, 0, 0));
}
