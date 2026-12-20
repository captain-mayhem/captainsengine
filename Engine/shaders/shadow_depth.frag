// Shadow maps (ShadowMaps, with lit.vert): only the depth is written; alpha
// masks leave out their pixels, so masked leaves cast leaf shadows.
#include "engine/lighting.glsl"

in vec3 v_position;
in vec3 v_normal;
in vec2 v_texcoord;
#ifdef CGE_VERTEX_COLOR
in vec4 v_color;
#endif

void main(){
  vec4 color = cge_surfaceColor(v_texcoord);
#ifdef CGE_VERTEX_COLOR
  color *= v_color;
#endif
  if (color.a < cge_materialParams.x)
    discard;
}
