// The glow, step 2: each smaller level from the one before (half its size)
#include "engine/glow.glsl"

out vec4 o_color;

void main(){
  o_color = vec4(glowDown(glowCoord()), 1.0);
}
