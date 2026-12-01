// The glow, step 1: the bright parts of the picture at half its size. What
// is brighter than the threshold (its luminance) glows, with a soft knee
// below it; the part above the threshold is stretched to the whole
// range, so white glows fully (the picture has no colours brighter than it).
#include "engine/glow.glsl"

out vec4 o_color;

void main(){
  vec3 color = glowDown(glowCoord());
  float threshold = cge_glowParams.x;
  float knee = max(cge_glowParams.y, 0.0001);
  // the luminance: saturated colours don't glow as white does
  float brightness = dot(color, vec3(0.2126, 0.7152, 0.0722));
  float soft = clamp(brightness - threshold + knee, 0.0, 2.0*knee);
  soft = soft*soft/(4.0*knee);
  float part = max(soft, brightness - threshold)/max(brightness, 0.0001)/max(1.0 - threshold, 0.01);
  o_color = vec4(color*part, 1.0);
}
