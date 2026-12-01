// The glow, step 4: the picture with its glow added (cge_glowSource is the
// glow at half the picture's size, cge_glowPicture the picture itself)
#include "engine/glow.glsl"

// texture slot 1
uniform sampler2D cge_glowPicture;

out vec4 o_color;

void main(){
  vec3 picture = texelFetch(cge_glowPicture, ivec2(gl_FragCoord.xy), 0).rgb;
  vec3 glow = texture(cge_glowSource, glowCoord()).rgb;
  o_color = vec4(picture + glow*cge_glowParams.z, 1.0);
}
