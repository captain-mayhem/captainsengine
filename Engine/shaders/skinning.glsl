// Skinning: the joints a vertex follows, by weight. Include it in a vertex
// shader with CGE_SKINNED defined (lit.vert does); Gfx::JointUniforms has
// the block's layout, DrawContext::setJointMatrices fills it.

#define CGE_MAX_JOINTS 64

layout(location = 4) in vec4 a_joints;
layout(location = 5) in vec4 a_weights;

// uniform buffer slot 4 (Gfx::SLOT_SKIN): set per skinned draw
layout(std140) uniform CGE_Skin{
  // each takes a vertex of the bind pose into the mesh node's space
  mat4 cge_joints[CGE_MAX_JOINTS];
};

// the vertex's skin matrix; a vertex without weights stays where it is
mat4 cge_skinMatrix(){
  if (dot(a_weights, vec4(1.0)) <= 0.0)
    return mat4(1.0);
  return a_weights.x*cge_joints[int(a_joints.x)] + a_weights.y*cge_joints[int(a_joints.y)] +
    a_weights.z*cge_joints[int(a_joints.z)] + a_weights.w*cge_joints[int(a_joints.w)];
}
