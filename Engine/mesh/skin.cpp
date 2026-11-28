#include "skin.h"

#include "../renderer/scenenode.h"

namespace CGE{

NodePath NodePath::between(const SceneNode* from, const SceneNode* to){
  NodePath result;
  if (!from || !to)
    return result;
  //the ancestors of to, nearest first, with the child index taken from each
  std::vector<const SceneNode*> ancestors;
  for (const SceneNode* node = to; node; node = node->getParent())
    ancestors.push_back(node);
  int up = 0;
  for (const SceneNode* node = from; node; node = node->getParent(), ++up){
    for (size_t i = 0; i < ancestors.size(); ++i){
      if (ancestors[i] != node)
        continue;
      //down from node to to: the indices of ancestors[i-1] ... ancestors[0]
      for (size_t k = i; k > 0; --k){
        const SceneNode* child = ancestors[k-1];
        const std::vector<SceneNode*>& children = ancestors[k]->getChildren();
        for (size_t c = 0; c < children.size(); ++c){
          if (children[c] == child){
            result.down.push_back((int)c);
            break;
          }
        }
      }
      result.up = up;
      return result;
    }
  }
  return result;
}

SceneNode* NodePath::resolve(const SceneNode* start) const{
  if (!start || up < 0)
    return nullptr;
  const SceneNode* node = start;
  for (int i = 0; i < up; ++i){
    node = node->getParent();
    if (!node)
      return nullptr;
  }
  for (int index : down){
    const std::vector<SceneNode*>& children = node->getChildren();
    if (index < 0 || index >= (int)children.size())
      return nullptr;
    node = children[index];
  }
  return const_cast<SceneNode*>(node);
}

void Skin::addJoint(const std::string& name, const Matrix& inverseBind){
  mJointNames.push_back(name);
  mInverseBind.push_back(inverseBind);
}

void Skin::computeJointMatrices(const Matrix& meshWorld, const std::vector<Matrix>& jointWorld,
  std::vector<Matrix>& result) const{
  Matrix toMesh = meshWorld.inverse();
  size_t count = jointWorld.size() < mInverseBind.size() ? jointWorld.size() : mInverseBind.size();
  result.resize(count);
  for (size_t j = 0; j < count; ++j)
    result[j] = toMesh*jointWorld[j]*mInverseBind[j];
}

Vec3f Skin::skinPoint(const Vec3f& point, const std::vector<Matrix>& joints, const float jointIndices[4],
  const float weights[4]){
  Vec3f result(0, 0, 0);
  float total = 0;
  for (int i = 0; i < 4; ++i){
    int joint = (int)jointIndices[i];
    if (weights[i] == 0 || joint < 0 || joint >= (int)joints.size())
      continue;
    result += (joints[joint]*point)*weights[i];
    total += weights[i];
  }
  //no joint at all: the vertex stays (the skinned shaders do the same)
  return total > 0 ? result : point;
}

}
