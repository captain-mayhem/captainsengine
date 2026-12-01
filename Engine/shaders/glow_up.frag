// The glow, step 3: back up from the smallest level, each larger one from
// the one below with the dual filter's upsample (a tent of eight taps)
#include "engine/glow.glsl"

out vec4 o_color;

void main(){
  vec2 uv = glowCoord();
  vec2 h = cge_glowTexel.xy;
  vec3 sum = texture(cge_glowSource, uv + vec2(-2.0*h.x, 0.0)).rgb;
  sum += texture(cge_glowSource, uv + vec2(2.0*h.x, 0.0)).rgb;
  sum += texture(cge_glowSource, uv + vec2(0.0, -2.0*h.y)).rgb;
  sum += texture(cge_glowSource, uv + vec2(0.0, 2.0*h.y)).rgb;
  sum += texture(cge_glowSource, uv + vec2(-h.x, h.y)).rgb*2.0;
  sum += texture(cge_glowSource, uv + vec2(h.x, h.y)).rgb*2.0;
  sum += texture(cge_glowSource, uv + vec2(h.x, -h.y)).rgb*2.0;
  sum += texture(cge_glowSource, uv + vec2(-h.x, -h.y)).rgb*2.0;
  o_color = vec4(sum/12.0, 1.0);
}
