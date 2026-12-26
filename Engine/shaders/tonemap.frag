// The picture of a scene with an environment (EnvironmentPass), with
// fullscreen.vert: its linear light tone-mapped to the output's sRGB
// colours, and its depth, so that what is drawn afterwards is hidden behind it
#include "engine/environment.glsl"

// texture slots 0 and 1
uniform sampler2D cge_picture;
uniform sampler2D cge_pictureDepth;

out vec4 o_color;

void main(){
  ivec2 pixel = ivec2(gl_FragCoord.xy);
  o_color = vec4(cge_linearToSrgb(cge_toneMap(texelFetch(cge_picture, pixel, 0).rgb)), 1.0);
  gl_FragDepth = texelFetch(cge_pictureDepth, pixel, 0).r;
}
