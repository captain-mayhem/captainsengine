// The background of a scene with an environment (EnvironmentPass), with
// fullscreen.vert: a colour, a procedural sky with its suns, or a panorama
#include "engine/common.glsl"
#include "engine/environment.glsl"

// texture slot 0: the panorama
uniform sampler2D cge_texture;

out vec4 o_color;

// the procedural sky's light in a direction (CGE::proceduralSkyLight)
vec3 cge_skyLight(vec3 d){
  float y = clamp(d.y, -1.0, 1.0);
  if (y < 0.0)
    return mix(cge_skyGroundBottom.rgb, cge_skyGroundHorizon.rgb, clamp(pow(1.0 + y, cge_skyCurves.y), 0.0, 1.0));
  vec3 light = mix(cge_skyTop.rgb, cge_skyHorizon.rgb, clamp(pow(1.0 - y, cge_skyCurves.x), 0.0, 1.0));
  for (int i = 0; i < min(cge_skyFlags.y, CGE_MAX_SUNS); ++i){
    float angle = dot(cge_sunDirection[i].xyz, d);
    float inner = cge_sunDirection[i].w;
    float outer = cge_skyCurves.z;
    if (angle > inner)
      light = cge_sunColor[i].rgb;
    else if (angle > outer)
      light = mix(light, cge_sunColor[i].rgb, clamp(pow(1.0 - (inner - angle)/(inner - outer), cge_skyCurves.w), 0.0, 1.0));
  }
  return light;
}

void main(){
  vec3 light = cge_skyColor.rgb;
  if (cge_skyFlags.x != 0){
    // the pixel in clip space (the target starts at 0, 0), at any depth
    vec4 view = cge_envClipToView*vec4(gl_FragCoord.xy*cge_envFogParams.zw - 1.0, 0.0, 1.0);
    // the view's turn undone (its transpose)
    vec3 d = normalize((view.xyz/view.w)*mat3(cge_view));
    if (cge_skyFlags.x == 1)
      light = cge_skyLight(d);
    else{
      float around = atan(d.x, -d.z)/6.28318530717959;
      vec2 uv = vec2(around < 0.0 ? around + 1.0 : around, acos(clamp(d.y, -1.0, 1.0))/3.14159265358979);
      light *= cge_srgbToLinear(textureLod(cge_texture, uv, 0.0).rgb);
    }
  }
  if (cge_envFlags.z != 0)
    light = mix(light, cge_envFog.rgb, cge_envFogParams.x);
  o_color = vec4(cge_writeLight(light), 1.0);
}
