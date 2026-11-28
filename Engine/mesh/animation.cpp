#include "animation.h"

#include <cmath>

#include "../renderer/scenenode.h"

namespace CGE{

// --- NodePose ---

Matrix NodePose::toMatrix() const{
  return Matrix(Matrix::Translation, translation)*Matrix(rotation)*Matrix(Matrix::Scale, scale);
}

NodePose NodePose::fromMatrix(const Matrix& matrix){
  const float* d = matrix.getData();
  NodePose pose;
  pose.translation = Vec3f(d[12], d[13], d[14]);
  Vec3f columns[3] = {Vec3f(d[0], d[1], d[2]), Vec3f(d[4], d[5], d[6]), Vec3f(d[8], d[9], d[10])};
  pose.scale = Vec3f(columns[0].length(), columns[1].length(), columns[2].length());
  //a mirroring matrix: the x axis turned round
  if (columns[0].dot(columns[1].cross(columns[2])) < 0)
    pose.scale.x = -pose.scale.x;
  float s[3] = {pose.scale.x, pose.scale.y, pose.scale.z};
  //m[row][col] of the rotation
  float m[3][3];
  for (int c = 0; c < 3; ++c){
    for (int r = 0; r < 3; ++r)
      m[r][c] = s[c] != 0 ? d[c*4+r]/s[c] : (r == c ? 1.0f : 0.0f);
  }
  //the largest of w, x, y, z first, so that the division is safe
  float trace = m[0][0]+m[1][1]+m[2][2];
  Quaternion q;
  if (trace > 0){
    float f = 0.5f/sqrtf(trace+1.0f);
    q = Quaternion((m[2][1]-m[1][2])*f, (m[0][2]-m[2][0])*f, (m[1][0]-m[0][1])*f, 0.25f/f);
  }
  else if (m[0][0] > m[1][1] && m[0][0] > m[2][2]){
    float f = 2.0f*sqrtf(1.0f+m[0][0]-m[1][1]-m[2][2]);
    q = Quaternion(0.25f*f, (m[0][1]+m[1][0])/f, (m[0][2]+m[2][0])/f, (m[2][1]-m[1][2])/f);
  }
  else if (m[1][1] > m[2][2]){
    float f = 2.0f*sqrtf(1.0f+m[1][1]-m[0][0]-m[2][2]);
    q = Quaternion((m[0][1]+m[1][0])/f, 0.25f*f, (m[1][2]+m[2][1])/f, (m[0][2]-m[2][0])/f);
  }
  else{
    float f = 2.0f*sqrtf(1.0f+m[2][2]-m[0][0]-m[1][1]);
    q = Quaternion((m[0][2]+m[2][0])/f, (m[1][2]+m[2][1])/f, 0.25f*f, (m[1][0]-m[0][1])/f);
  }
  pose.rotation = q.normalized();
  return pose;
}

NodePose NodePose::blend(const NodePose& a, const NodePose& b, float weight){
  if (weight <= 0)
    return a;
  if (weight >= 1)
    return b;
  NodePose pose;
  pose.translation = a.translation+(b.translation-a.translation)*weight;
  pose.rotation = Quaternion::slerp(a.rotation, b.rotation, weight);
  pose.scale = a.scale+(b.scale-a.scale)*weight;
  return pose;
}

// --- AnimationChannel ---

bool AnimationChannel::isValid() const{
  if (times.empty())
    return false;
  for (size_t i = 0; i < times.size(); ++i){
    if (!std::isfinite(times[i]) || (i > 0 && times[i] <= times[i-1]))
      return false;
  }
  size_t perKey = components()*(interpolation == Interpolation::CubicSpline ? 3 : 1);
  if (values.size() != times.size()*perKey)
    return false;
  for (float value : values){
    if (!std::isfinite(value))
      return false;
  }
  return true;
}

void AnimationChannel::sample(float time, float* out) const{
  const size_t c = components();
  const size_t n = times.size();
  const bool spline = interpolation == Interpolation::CubicSpline;
  //the value of key k (the middle one of three with splines)
  auto value = [&](size_t k){return &values[(spline ? 3*k+1 : k)*c];};
  size_t k = 0;
  float t = 0;
  if (n == 1 || time <= times[0])
    k = 0;
  else if (time >= times[n-1])
    k = n-1;
  else{
    //the last key at or before time
    size_t lo = 0, hi = n-1;
    while (hi-lo > 1){
      size_t mid = (lo+hi)/2;
      if (times[mid] <= time)
        lo = mid;
      else
        hi = mid;
    }
    k = lo;
    t = (time-times[k])/(times[k+1]-times[k]);
  }
  if (t <= 0 || interpolation == Interpolation::Step){
    for (size_t i = 0; i < c; ++i)
      out[i] = value(k)[i];
  }
  else if (spline){
    //glTF's Hermite spline; the tangents are per second, so scaled by the keys' distance
    float span = times[k+1]-times[k];
    const float* v0 = value(k);
    const float* out0 = &values[(3*k+2)*c];
    const float* in1 = &values[(3*(k+1))*c];
    const float* v1 = value(k+1);
    float t2 = t*t, t3 = t2*t;
    float h00 = 2*t3-3*t2+1, h10 = t3-2*t2+t, h01 = -2*t3+3*t2, h11 = t3-t2;
    for (size_t i = 0; i < c; ++i)
      out[i] = h00*v0[i]+h10*span*out0[i]+h01*v1[i]+h11*span*in1[i];
  }
  else if (path == AnimationPath::Rotation){
    const float* a = value(k);
    const float* b = value(k+1);
    Quaternion q = Quaternion::slerp(Quaternion(a[0], a[1], a[2], a[3]).normalized(),
      Quaternion(b[0], b[1], b[2], b[3]).normalized(), t);
    out[0] = q.x; out[1] = q.y; out[2] = q.z; out[3] = q.w;
    return;
  }
  else{
    const float* a = value(k);
    const float* b = value(k+1);
    for (size_t i = 0; i < c; ++i)
      out[i] = a[i]+(b[i]-a[i])*t;
  }
  if (path == AnimationPath::Rotation){
    Quaternion q = Quaternion(out[0], out[1], out[2], out[3]).normalized();
    out[0] = q.x; out[1] = q.y; out[2] = q.z; out[3] = q.w;
  }
}

void AnimationChannel::sample(float time, NodePose& pose) const{
  float v[4];
  sample(time, v);
  switch (path){
    case AnimationPath::Translation: pose.translation = Vec3f(v[0], v[1], v[2]); break;
    case AnimationPath::Rotation: pose.rotation = Quaternion(v[0], v[1], v[2], v[3]); break;
    case AnimationPath::Scale: pose.scale = Vec3f(v[0], v[1], v[2]); break;
  }
}

SceneNode* AnimationChannel::findTarget(SceneNode* root) const{
  if (!root)
    return nullptr;
  SceneNode* node = root;
  for (int index : targetPath){
    const std::vector<SceneNode*>& children = node->getChildren();
    if (index < 0 || index >= (int)children.size()){
      node = nullptr;
      break;
    }
    node = children[index];
  }
  if (node && (targetName.empty() || node->getName() == targetName))
    return node;
  //the name: a clip made in code, or a hierarchy that changed
  return targetName.empty() ? nullptr : root->findNode(targetName);
}

std::vector<int> AnimationChannel::pathTo(const SceneNode* root, const SceneNode* node){
  std::vector<int> path;
  while (node && node != root){
    const SceneNode* parent = node->getParent();
    if (!parent)
      return std::vector<int>();
    const std::vector<SceneNode*>& children = parent->getChildren();
    for (size_t i = 0; i < children.size(); ++i){
      if (children[i] == node){
        path.insert(path.begin(), (int)i);
        break;
      }
    }
    node = parent;
  }
  if (node != root)
    return std::vector<int>();
  return path;
}

// --- AnimationClip ---

bool AnimationClip::addChannel(const AnimationChannel& channel){
  if (!channel.isValid())
    return false;
  mChannels.push_back(channel);
  if (channel.times.back() > mDuration)
    mDuration = channel.times.back();
  return true;
}

namespace{

AnimationChannel namedChannel(const std::string& node, AnimationPath path, const std::vector<float>& times,
  Interpolation interpolation){
  AnimationChannel channel;
  channel.path = path;
  channel.interpolation = interpolation;
  channel.times = times;
  channel.targetName = node;
  return channel;
}

}

bool AnimationClip::addTranslation(const std::string& node, const std::vector<float>& times,
  const std::vector<Vec3f>& values, Interpolation interpolation){
  AnimationChannel channel = namedChannel(node, AnimationPath::Translation, times, interpolation);
  for (const Vec3f& v : values)
    channel.values.insert(channel.values.end(), {v.x, v.y, v.z});
  return addChannel(channel);
}

bool AnimationClip::addRotation(const std::string& node, const std::vector<float>& times,
  const std::vector<Quaternion>& values, Interpolation interpolation){
  AnimationChannel channel = namedChannel(node, AnimationPath::Rotation, times, interpolation);
  for (const Quaternion& q : values)
    channel.values.insert(channel.values.end(), {q.x, q.y, q.z, q.w});
  return addChannel(channel);
}

bool AnimationClip::addScale(const std::string& node, const std::vector<float>& times,
  const std::vector<Vec3f>& values, Interpolation interpolation){
  AnimationChannel channel = namedChannel(node, AnimationPath::Scale, times, interpolation);
  for (const Vec3f& v : values)
    channel.values.insert(channel.values.end(), {v.x, v.y, v.z});
  return addChannel(channel);
}

// --- AnimationPlayer ---

AnimationPlayer::AnimationPlayer(SceneNode* root) : mRoot(root), mSpeed(1){
}

void AnimationPlayer::setRoot(SceneNode* root){
  mRoot = root;
  mTracks.clear();
  mRest.clear();
}

void AnimationPlayer::play(const AnimationClip* clip, Mode mode, float fade){
  if (!clip){
    stop(fade);
    return;
  }
  Track track;
  track.clip = clip;
  track.mode = mode;
  track.time = mSpeed < 0 ? clip->getDuration() : 0;
  if (fade > 0 && !mTracks.empty())
    track.fade = fade;
  else
    mTracks.clear();
  mTracks.push_back(track);
}

void AnimationPlayer::stop(float fade){
  if (fade <= 0 || mTracks.empty()){
    mTracks.clear();
    resetPose();
    return;
  }
  Track track;
  track.fade = fade;
  mTracks.push_back(track);
}

float AnimationPlayer::getTime() const{
  return mTracks.empty() ? 0 : mTracks.back().time;
}

void AnimationPlayer::setTime(float time){
  if (mTracks.empty() || !mTracks.back().clip)
    return;
  Track& track = mTracks.back();
  track.time = time;
  float duration = track.clip->getDuration();
  track.ended = track.mode == Mode::Once && (mSpeed >= 0 ? time >= duration : time <= 0);
}

const AnimationClip* AnimationPlayer::getClip() const{
  return mTracks.empty() ? nullptr : mTracks.back().clip;
}

bool AnimationPlayer::isPlaying() const{
  return !mTracks.empty() && mTracks.back().clip && !mTracks.back().ended;
}

float AnimationPlayer::getFadeWeight() const{
  return mTracks.empty() ? 1.0f : mTracks.back().weight();
}

void AnimationPlayer::dropHiddenTracks(){
  for (size_t i = mTracks.size(); i > 1; --i){
    if (mTracks[i-1].weight() >= 1){
      mTracks.erase(mTracks.begin(), mTracks.begin()+(i-1));
      return;
    }
  }
}

void AnimationPlayer::update(float dt){
  std::vector<std::pair<Event, const AnimationClip*>> events;
  for (size_t i = 0; i < mTracks.size(); ++i){
    Track& track = mTracks[i];
    track.faded += fabsf(dt);
    if (!track.clip || track.ended)
      continue;
    bool newest = i+1 == mTracks.size();
    float duration = track.clip->getDuration();
    track.time += dt*mSpeed;
    if (track.mode == Mode::Loop){
      if (duration <= 0)
        track.time = 0;
      else if (track.time > duration || track.time < 0){
        track.time = fmodf(track.time, duration);
        if (track.time < 0)
          track.time += duration;
        if (newest)
          events.push_back(std::make_pair(Event::Looped, track.clip));
      }
    }
    else if (track.time >= duration || track.time <= 0){
      //the end in the direction it plays
      bool atEnd = mSpeed >= 0 ? track.time >= duration : track.time <= 0;
      if (atEnd){
        track.time = mSpeed >= 0 ? duration : 0;
        track.ended = true;
        if (newest)
          events.push_back(std::make_pair(Event::Ended, track.clip));
      }
    }
  }
  dropHiddenTracks();
  apply();
  //a stop that has faded in fully: everything is back at rest
  if (mTracks.size() == 1 && !mTracks[0].clip && mTracks[0].weight() >= 1)
    mTracks.clear();
  for (const auto& event : events){
    if (mHandler)
      mHandler(event.first, event.second);
  }
}

void AnimationPlayer::apply(){
  if (!mRoot)
    return;
  //the nodes the tracks move, and what each track does with them
  std::vector<std::map<SceneNode*, std::vector<const AnimationChannel*>>> moved(mTracks.size());
  std::map<SceneNode*, bool> active;
  for (size_t i = 0; i < mTracks.size(); ++i){
    if (!mTracks[i].clip)
      continue;
    for (const AnimationChannel& channel : mTracks[i].clip->getChannels()){
      SceneNode* node = channel.findTarget(mRoot);
      if (!node)
        continue;
      moved[i][node].push_back(&channel);
      active[node] = true;
      //the rest pose: the node as it was when first moved
      if (mRest.find(node) == mRest.end())
        mRest[node] = NodePose::fromMatrix(node->getTrafo());
    }
  }
  for (auto iter = mRest.begin(); iter != mRest.end();){
    SceneNode* node = iter->first;
    const NodePose& rest = iter->second;
    NodePose pose = rest;
    for (size_t i = 0; i < mTracks.size(); ++i){
      NodePose target = rest;
      auto found = moved[i].find(node);
      if (found != moved[i].end()){
        for (const AnimationChannel* channel : found->second)
          channel->sample(mTracks[i].time, target);
      }
      pose = NodePose::blend(pose, target, mTracks[i].weight());
    }
    node->setTrafo(pose.toMatrix());
    //no track moves it any more: it's at rest and the game's again
    if (active.find(node) == active.end())
      iter = mRest.erase(iter);
    else
      ++iter;
  }
}

void AnimationPlayer::resetPose(){
  for (const auto& entry : mRest)
    entry.first->setTrafo(entry.second.toMatrix());
  mRest.clear();
}

}
