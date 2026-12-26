// glTF's metallic-roughness material (pbr.glsl) with lit.vert. With
// CGE_VERTEX_COLOR defined (BuiltinShader::PbrVertexColor), the vertices'
// colours multiply the base colour. With CGE_LIGHTMAP defined
// (BuiltinShader::PbrLightmap, PbrVertexColorLightmap), the lightmap gives
// the light from everywhere and the static lights' diffuse light.
#include "engine/pbr.glsl"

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
  CGE_PbrSurface surface;
  // the derivatives before a pixel is left out
  surface.normal = cge_pbrNormal(v_normal, v_position, v_texcoord);
  color = cge_alphaMode(color);
  surface.baseColor = cge_srgbToLinear(color.rgb);
  cge_pbrMaterial(surface, v_texcoord);
#ifdef CGE_LIGHTMAP
  vec3 baked = cge_lightmapLight(v_lightmapCoord);
  if (cge_ambientFlags.w != 0){
    o_color = vec4(cge_lightingView(baked, v_lightmapCoord, true), 1.0);
    return;
  }
  cge_useShadowMask(v_lightmapCoord);
  o_color = cge_writeSurface(cge_pbrShadeLightmapped(surface, v_position, baked), color.a, v_position);
#else
  if (cge_ambientFlags.w != 0){
    o_color = vec4(cge_lightingView(cge_ambientFlags.x != 0 ? cge_ambientAt(surface.normal) : vec3(0.0), vec2(0.0), false), 1.0);
    return;
  }
  o_color = cge_writeSurface(cge_pbrShade(surface, v_position), color.a, v_position);
#endif
}
