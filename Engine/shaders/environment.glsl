// The scene's environment (CGE::Environment): fog, tone mapping and how the
// lit shaders write their colours. Gfx::EnvironmentUniforms
// (renderer/shaderlibrary.h) has the same layout.

#define CGE_MAX_SUNS 4

// uniform buffer slot 7 (Gfx::SLOT_ENVIRONMENT), DrawContext::setEnvironment
layout(std140) uniform CGE_Environment{
  // x: what is written: 0 sRGB colours without an environment, 1 linear ones
  // of any brightness (tone-mapped later), 2 tone-mapped at once; y: the tone
  // mapping (0 linear, 1 Reinhard, 2 filmic, 3 ACES), z: 1 with fog,
  // w: 1 if clip-space depth runs from 0 to 1 instead of -1 to 1
  ivec4 cge_envFlags;
  // x: the exposure, y: the light that becomes white
  vec4 cge_envTone;
  // rgb: the fog's linear colour, a: its density
  vec4 cge_envFog;
  // x: how much of the background the fog hides, zw: 2 over the target's size in pixels
  vec4 cge_envFogParams;
  // from clip space back to view space
  mat4 cge_envClipToView;
  // x: the background: 0 cge_skyColor, 1 the procedural sky, 2 a panorama; y: the suns
  ivec4 cge_skyFlags;
  // linear; a panorama's is multiplied with it
  vec4 cge_skyColor;
  // the procedural sky's linear colours
  vec4 cge_skyTop;
  vec4 cge_skyHorizon;
  vec4 cge_skyGroundBottom;
  vec4 cge_skyGroundHorizon;
  // the exponents of x: the upper half, y: the lower half, w: the suns' glow; z: the cosine of the glow's angle
  vec4 cge_skyCurves;
  // xyz: towards the sun in the world, w: the cosine of its radius
  vec4 cge_sunDirection[CGE_MAX_SUNS];
  vec4 cge_sunColor[CGE_MAX_SUNS];
};

vec3 cge_srgbToLinear(vec3 c){
  c = clamp(c, 0.0, 1.0);
  return mix(c/12.92, pow((c + 0.055)/1.055, vec3(2.4)), step(0.04045, c));
}

vec3 cge_linearToSrgb(vec3 c){
  c = clamp(c, 0.0, 1.0);
  return mix(c*12.92, 1.055*pow(c, vec3(1.0/2.4)) - 0.055, step(0.0031308, c));
}

// cge_srgbToLinear for colours brighter than white, too
vec3 cge_brightToLinear(vec3 c){
  c = max(c, 0.0);
  return mix(c/12.92, pow((c + 0.055)/1.055, vec3(2.4)), step(0.04045, c));
}

vec3 cge_toneFilmic(vec3 c){
  return (c*(0.88*c + 0.06) + 0.002)/(c*(0.88*c + 0.6) + 0.06) - 0.01/0.30;
}

vec3 cge_toneAces(vec3 c){
  return (c*(c + 0.0245786) - 0.000090537)/(c*(0.983729*c + 0.432951) + 0.238081);
}

// linear light to a linear colour of the screen (CGE::Environment::toneMap)
vec3 cge_toneMap(vec3 c){
  c = max(c*cge_envTone.x, vec3(0.0));
  float white = max(cge_envTone.y, 0.01);
  if (cge_envFlags.y == 1)
    c = c*(1.0 + c/(white*white))/(1.0 + c);
  else if (cge_envFlags.y == 2)
    c = cge_toneFilmic(c)/cge_toneFilmic(vec3(white)).x;
  else if (cge_envFlags.y == 3){
    c *= 1.8;
    c = vec3(dot(c, vec3(0.59719, 0.35458, 0.04823)), dot(c, vec3(0.07600, 0.90834, 0.01566)), dot(c, vec3(0.02840, 0.13383, 0.83777)));
    c = cge_toneAces(c);
    c = vec3(dot(c, vec3(1.60475, -0.53108, -0.07367)), dot(c, vec3(-0.10208, 1.10813, -0.00605)), dot(c, vec3(-0.00327, -0.07276, 1.07602)));
    c /= cge_toneAces(vec3(white*1.8)).x;
  }
  return clamp(c, 0.0, 1.0);
}

// light (linear) as it is written into the target
vec3 cge_writeLight(vec3 light){
  if (cge_envFlags.x == 1)
    return light;
  if (cge_envFlags.x == 2)
    light = cge_toneMap(light);
  return cge_linearToSrgb(light);
}

// a surface's light (linear) as it is written, behind the fog; position in view space
vec4 cge_writeSurface(vec3 light, float alpha, vec3 position){
  if (cge_envFlags.z != 0)
    light = mix(light, cge_envFog.rgb, 1.0 - exp(min(0.0, -length(position)*cge_envFog.a)));
  return vec4(cge_writeLight(light), alpha);
}

// the same for a surface shaded with sRGB colours
vec4 cge_writeSrgbSurface(vec4 color, vec3 position){
  if (cge_envFlags.x == 0)
    return color;
  return cge_writeSurface(cge_brightToLinear(color.rgb), color.a, position);
}
