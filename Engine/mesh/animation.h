#ifndef CGE_ANIMATION_H
#define CGE_ANIMATION_H

#include <cge_export.h>

#include <functional>
#include <map>
#include <string>
#include <vector>

#include "../math/matrix.h"
#include "../math/quaternion.h"
#include "../math/vector.h"

namespace CGE{

class SceneNode;

//! A node's transformation as translation, rotation and scale (glTF's TRS)
struct CGE_API NodePose{
  Vec3f translation = Vec3f(0, 0, 0);
  Quaternion rotation = Quaternion::identity();
  Vec3f scale = Vec3f(1, 1, 1);
  //! translation * rotation * scale
  Matrix toMatrix() const;
  //! the pose of a matrix made of a translation, a rotation and a scale
  /*! A matrix that mirrors gets a negative x scale. Shears are lost. */
  static NodePose fromMatrix(const Matrix& matrix);
  //! from a (weight 0) to b (weight 1): translation and scale straight, rotation by slerp
  static NodePose blend(const NodePose& a, const NodePose& b, float weight);
};

//! what an animation channel changes of its node
enum class AnimationPath{
  Translation,
  Rotation,
  Scale,
};

//! how a channel's values go from one key to the next (glTF's samplers)
enum class Interpolation{
  //! the key's value until the next key
  Step,
  //! straight, and slerp (the shorter way round) for rotations
  Linear,
  //! glTF's cubic Hermite spline: an in-tangent, the value and an out-tangent per key
  CubicSpline,
};

//! The keys of one path of one node
/*! The values are 3 floats per key (translation, scale) or 4 (a
    rotation's x, y, z and w); with CubicSpline, three times as many
    (in-tangent, value, out-tangent per key, the tangents per second). */
struct CGE_API AnimationChannel{
  AnimationPath path = AnimationPath::Translation;
  Interpolation interpolation = Interpolation::Linear;
  //! the keys' times in seconds, increasing
  std::vector<float> times;
  std::vector<float> values;
  //! the node: by the child indices from the node the clip plays on (model files)
  std::vector<int> targetPath;
  //! the node by name (clips made in code), if the path doesn't find a node of this name
  std::string targetName;

  //! the floats of a value: 4 for rotations, 3 otherwise
  size_t components() const {return path == AnimationPath::Rotation ? 4 : 3;}
  //! times increasing, and as many values as they need
  bool isValid() const;
  //! the value at a time into out (components() floats); rotations have length 1
  /*! Before the first key, the first value; after the last, the last. */
  void sample(float time, float* out) const;
  //! sets the channel's path of pose to the value at a time
  void sample(float time, NodePose& pose) const;
  //! the node the channel moves below root (or root itself); nullptr if there is none
  SceneNode* findTarget(SceneNode* root) const;
  //! the child indices from root down to node; empty if node is root or isn't below it
  static std::vector<int> pathTo(const SceneNode* root, const SceneNode* node);
};

//! An animation: channels that move nodes, from 0 to its duration
/*! Clips come from model files (ModelFile::getAnimations) or are made in
    code. They play on a node hierarchy with an AnimationPlayer. */
class CGE_API AnimationClip{
public:
  explicit AnimationClip(const std::string& name = "") : mName(name) {}
  const std::string& getName() const {return mName;}
  //! the time of the last key of all channels
  float getDuration() const {return mDuration;}
  const std::vector<AnimationChannel>& getChannels() const {return mChannels;}
  //! adds a channel; false (and not added) if it isn't valid
  bool addChannel(const AnimationChannel& channel);
  //! adds a channel moving the node of that name
  bool addTranslation(const std::string& node, const std::vector<float>& times, const std::vector<Vec3f>& values,
    Interpolation interpolation = Interpolation::Linear);
  //! adds a channel turning the node of that name
  bool addRotation(const std::string& node, const std::vector<float>& times, const std::vector<Quaternion>& values,
    Interpolation interpolation = Interpolation::Linear);
  //! adds a channel scaling the node of that name
  bool addScale(const std::string& node, const std::vector<float>& times, const std::vector<Vec3f>& values,
    Interpolation interpolation = Interpolation::Linear);
private:
  std::string mName;
  float mDuration = 0;
  std::vector<AnimationChannel> mChannels;
};

//! Plays clips on a node hierarchy, with cross-fades between them
/*! The time goes on only by update(dt); the player has no clock of its
    own, so a run is the same every time. A node's rest pose is its
    transformation when the player first moved it; a node no clip moves any
    more gets it back and belongs to the game again. A cross-fade is a list
    of tracks: each one blends over the result of the ones before it, and
    one that has faded in fully drops them, so an interrupted fade goes on
    from where it was. The clips aren't owned; they have to outlive their
    playing. */
class CGE_API AnimationPlayer{
public:
  enum class Mode{
    //! from the end back to the start, until another clip or stop
    Loop,
    //! up to the end, which is held
    Once,
  };
  enum class Event{
    //! a clip played once reached its end (its start when playing backwards)
    Ended,
    //! a looping clip started again
    Looped,
  };
  //! called after the nodes moved, so it may play another clip
  typedef std::function<void(Event event, const AnimationClip* clip)> EventHandler;

  explicit AnimationPlayer(SceneNode* root = nullptr);
  //! the hierarchy the clips play on; forgets the clips and rest poses and leaves the nodes as they are
  /*! Call it with nullptr before the nodes go. */
  void setRoot(SceneNode* root);
  SceneNode* getRoot() const {return mRoot;}
  //! plays a clip from its start (its end when the speed is negative), fading in over fade seconds
  /*! nullptr stops. */
  void play(const AnimationClip* clip, Mode mode = Mode::Loop, float fade = 0);
  //! fades back to the rest poses over fade seconds
  void stop(float fade = 0);
  //! the speed of the time: 1 normal, negative backwards
  void setSpeed(float speed) {mSpeed = speed;}
  float getSpeed() const {return mSpeed;}
  //! the time in the current clip
  float getTime() const;
  //! sets the time in the current clip; apply shows it
  void setTime(float time);
  //! the clip played last; nullptr when stopped
  const AnimationClip* getClip() const;
  //! a clip plays and hasn't reached its end
  bool isPlaying() const;
  //! how far the last play or stop has faded in (1: fully)
  float getFadeWeight() const;
  //! advances the time by dt seconds, moves the nodes and reports events
  void update(float dt);
  //! moves the nodes to the poses of the current time
  void apply();
  //! puts the nodes back in their rest poses (and takes their poses as rest poses when they move again)
  void resetPose();
  void setEventHandler(const EventHandler& handler) {mHandler = handler;}
private:
  struct Track{
    //! nullptr: the rest poses (stop)
    const AnimationClip* clip = nullptr;
    Mode mode = Mode::Loop;
    float time = 0;
    float fade = 0;
    float faded = 0;
    bool ended = false;
    float weight() const {return fade > 0 && faded < fade ? faded/fade : 1.0f;}
  };
  //! keeps the tracks from the last fully faded in one on
  void dropHiddenTracks();
  SceneNode* mRoot;
  std::vector<Track> mTracks;
  std::map<SceneNode*, NodePose> mRest;
  float mSpeed;
  EventHandler mHandler;
};

}

#endif
