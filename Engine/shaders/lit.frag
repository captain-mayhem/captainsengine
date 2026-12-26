#include "engine/lighting.glsl"

in vec3 v_position;
in vec3 v_normal;
in vec2 v_texcoord;
#ifdef CGE_LIGHTMAP
in vec2 v_lightmapCoord;
#endif
#ifdef CGE_VERTEX_COLOR
in vec4 v_color;
#endif

out vec4 o_color;

void main(){
  vec4 color = cge_surfaceColor(v_texcoord);
#ifdef CGE_VERTEX_COLOR
  color *= v_color;
#endif
  color = cge_alphaMode(color);
#ifdef CGE_LIGHTMAP
  vec3 baked = cge_lightmapLight(v_lightmapCoord);
  if (cge_ambientFlags.w != 0){
    o_color = vec4(cge_lightingView(baked, v_lightmapCoord, true), 1.0);
    return;
  }
  cge_useShadowMask(v_lightmapCoord);
  o_color = cge_writeSrgbSurface(cge_shadeLightmapped(color, cge_surfaceNormal(v_normal), v_position, baked), v_position);
#else
  o_color = cge_writeSrgbSurface(cge_shade(color, cge_surfaceNormal(v_normal), v_position), v_position);
#endif
}
