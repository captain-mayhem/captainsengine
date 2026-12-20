// Lit by the engine's lights with the engine's material (lighting.glsl), in
// view space. Also the vertex shader of the light-prepass G-buffer. With
// CGE_VERTEX_COLOR defined (BuiltinShader::LitVertexColor), the vertices
// have colours, which multiply the surface's. With CGE_SKINNED defined
// (BuiltinShader::LitSkinned and the other skinned variants), the vertices
// follow their joints (skinning.glsl). With CGE_LIGHTMAP defined
// (BuiltinShader::LitLightmap and the other lightmap variants), the
// vertices have lightmap coordinates, which go into the lightmap's place in
// its atlas (cge_lightmapTransform).
#include "engine/common.glsl"
#ifdef CGE_SKINNED
#include "engine/skinning.glsl"
#endif

layout(location = 0) in vec3 a_position;
layout(location = 1) in vec3 a_normal;
#ifdef CGE_VERTEX_COLOR
layout(location = 2) in vec4 a_color;
#endif
layout(location = 3) in vec2 a_texcoord;
#ifdef CGE_LIGHTMAP
layout(location = 6) in vec2 a_lightmapCoord;
#endif

out vec3 v_position;
out vec3 v_normal;
out vec2 v_texcoord;
#ifdef CGE_LIGHTMAP
out vec2 v_lightmapCoord;
#endif
#ifdef CGE_VERTEX_COLOR
out vec4 v_color;
#endif

void main(){
  vec4 local = vec4(a_position, 1.0);
  vec4 normal = vec4(a_normal, 0.0);
#ifdef CGE_SKINNED
  // the joints' scales are assumed uniform, so the normals turn as the points do
  mat4 skin = cge_skinMatrix();
  local = skin*local;
  normal = skin*normal;
#endif
  vec4 position = cge_view*cge_model*local;
  v_position = position.xyz;
  v_normal = (cge_normalMatrix*normal).xyz;
  v_texcoord = a_texcoord;
#ifdef CGE_LIGHTMAP
  // v from the top of the image, as the engine's textures have their rows
  v_lightmapCoord = a_lightmapCoord*cge_lightmapTransform.xy + cge_lightmapTransform.zw;
#endif
#ifdef CGE_VERTEX_COLOR
  v_color = a_color;
#endif
  gl_Position = cge_projection*position;
}
