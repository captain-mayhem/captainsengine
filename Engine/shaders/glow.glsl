// The glow's passes (renderer/glow.cpp, Gfx::Glow): fullscreen.vert, and
// fragment shaders that read their source with texture() at the target's
// pixel centres. The source and the target cover the same picture, at
// different sizes.

// uniform buffer slot 5
layout(std140) uniform CGE_Glow{
  // xy: half a texel of the source (in texture coordinates), times the
  // radius; zw: one over the target's size in pixels
  vec4 cge_glowTexel;
  // x: the threshold, y: its soft knee, z: the glow's strength
  vec4 cge_glowParams;
};

// texture slot 0
uniform sampler2D cge_glowSource;

// the target pixel's place in texture coordinates
vec2 glowCoord(){
  return gl_FragCoord.xy*cge_glowTexel.zw;
}

// the dual filter's downsample: the pixel and four diagonal taps, each
// averaging four source texels
vec3 glowDown(vec2 uv){
  vec2 h = cge_glowTexel.xy;
  vec3 sum = texture(cge_glowSource, uv).rgb*4.0;
  sum += texture(cge_glowSource, uv - h).rgb;
  sum += texture(cge_glowSource, uv + h).rgb;
  sum += texture(cge_glowSource, uv + vec2(h.x, -h.y)).rgb;
  sum += texture(cge_glowSource, uv + vec2(-h.x, h.y)).rgb;
  return sum/8.0;
}
