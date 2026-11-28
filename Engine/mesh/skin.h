#ifndef CGE_SKIN_H
#define CGE_SKIN_H

#include <cge_export.h>

#include <string>
#include <vector>

#include "../math/matrix.h"

namespace CGE{

class SceneNode;

//! the joints a skinned draw can have (the CGE_Skin block, Gfx::JointUniforms)
/*! WebGL 2's uniform blocks hold 64 matrices with room to spare; enough for a humanoid. */
const int MAX_JOINTS = 64;

//! The way from one node to another in the same hierarchy
/*! Up to the nearest common ancestor, then down by child indices. It stays
    valid in a copy (SceneNode::clone) of any node above both. */
struct CGE_API NodePath{
  //! the steps up from the start node
  int up = -1;
  //! the child indices down from there
  std::vector<int> down;
  //! the way from one node to another; invalid (up < 0) if they're in different hierarchies
  static NodePath between(const SceneNode* from, const SceneNode* to);
  bool isValid() const {return up >= 0;}
  //! the node the way leads to from start; nullptr if it doesn't exist there
  SceneNode* resolve(const SceneNode* start) const;
};

//! A skin: the joints that move a mesh's vertices, and their inverse bind matrices
/*! The joints are nodes of the hierarchy (glTF's skins). A vertex follows
    up to four joints, with weights (Mesh::addSkinWeights). Joint j moves a
    vertex v of the bind pose to world*inverseBind[j]*v, where world is the
    joint node's transformation into the root's space; the skinned draw
    then is independent of the mesh node's own transformation (as glTF
    says). A Skin is shared by the models that use it (Model::setSkin);
    a ModelFile owns its skins. */
class CGE_API Skin{
public:
  explicit Skin(const std::string& name = "") : mName(name) {}
  const std::string& getName() const {return mName;}
  //! adds a joint: its name (for showing) and its inverse bind matrix
  void addJoint(const std::string& name, const Matrix& inverseBind);
  int getNumJoints() const {return (int)mInverseBind.size();}
  const std::string& getJointName(int joint) const {return mJointNames[joint];}
  const Matrix& getInverseBind(int joint) const {return mInverseBind[joint];}
  //! the joint matrices: meshWorld⁻¹ * jointWorld[j] * inverseBind[j]
  /*! meshWorld and jointWorld are in the same space (e.g. the root's).
      The matrices take a vertex of the bind pose into the mesh node's
      space, so the draw's model matrix stays the mesh node's. */
  void computeJointMatrices(const Matrix& meshWorld, const std::vector<Matrix>& jointWorld,
    std::vector<Matrix>& result) const;
  //! a vertex skinned by up to four joints and their weights (as the skinned shaders do)
  static Vec3f skinPoint(const Vec3f& point, const std::vector<Matrix>& joints, const float jointIndices[4],
    const float weights[4]);
private:
  std::string mName;
  std::vector<std::string> mJointNames;
  std::vector<Matrix> mInverseBind;
};

}

#endif
