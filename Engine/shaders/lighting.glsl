// The engine's material, lights and shadows (std140) for lit shaders, and
// the lighting of the old renderers. Includes common.glsl and environment.glsl.
// Gfx::MaterialUniforms, Gfx::LightUniforms, Gfx::ShadowUniforms and Gfx::AmbientUniforms
// (renderer/shaderlibrary.h) have the same layout.
#include "engine/common.glsl"
#include "engine/environment.glsl"

#define CGE_MAX_LIGHTS 8
#define CGE_MAX_SHADOW_VIEWS 48

// uniform buffer slot 2 (Gfx::SLOT_MATERIAL): set per draw
layout(std140) uniform CGE_Material{
  // rgb, a: the opacity
  vec4 cge_diffuse;
  vec4 cge_ambient;
  // rgb, w: the shininess (specular exponent)
  vec4 cge_specular;
  // x: 1 if the surface is textured with cge_texture, y: the bits of the
  // metallic-roughness textures that are bound, z: 1 for Burley's diffuse
  // light, 0 for Lambert's (pbr.glsl)
  ivec4 cge_materialFlags;
  // x: the alpha cutoff (0: none), y: 1 if double-sided, z: 1 if opaque
  vec4 cge_materialParams;
  // the metallic-roughness material (pbr.glsl): x: the metalness, y: the
  // roughness, z: the normal map's scale, w: the occlusion's strength
  vec4 cge_pbr;
  // rgb: the emissive colour (sRGB), w: its strength (on the linear colour)
  vec4 cge_emissive;
};

// uniform buffer slot 3 (Gfx::SLOT_LIGHTS): the lights in view space
layout(std140) uniform CGE_Lights{
  // x: the number of lights; without lights, surfaces are drawn unlit
  ivec4 cge_lightCount;
  // w = 0: a directional light shining from the direction xyz
  vec4 cge_lightPosition[CGE_MAX_LIGHTS];
  // xyz: the spot direction, w: the cutoff angle in radians
  vec4 cge_lightDirection[CGE_MAX_LIGHTS];
  vec4 cge_lightColor[CGE_MAX_LIGHTS];
  // x: the quadratic attenuation, y: the radius where the light ends (0: none),
  // z: 1 if its direct light is in the lightmaps (a static light), so
  // lightmapped surfaces take only its specular light, w: a mixed light's
  // channel of the shadow masks plus 1 (0: none), whose baked shadow
  // (cge_bakedShadow) joins its real-time one
  vec4 cge_lightAttenuation[CGE_MAX_LIGHTS];
};

// uniform buffer slot 5 (Gfx::SLOT_SHADOWS): the shadows of the lights of
// CGE_Lights, in view space (DrawContext::setShadows)
layout(std140) uniform CGE_Shadows{
  // x: 1 over the atlas' size in texels, y: the filter's lookups per axis
  vec4 cge_shadowAtlas;
  // per light: x: its first view (-1: no shadow), y: its views, z: the
  // kind (0: one view, 1: cascades, 2: six cube faces)
  ivec4 cge_shadowLight[CGE_MAX_LIGHTS];
  // per light: x: the bias, y: the normal offset, in texels
  vec4 cge_shadowParams[CGE_MAX_LIGHTS];
  // per light with cascades: the distances in front of the camera where they end
  vec4 cge_shadowSplits[CGE_MAX_LIGHTS];
  mat4 cge_shadowViewToWorld;
  // per view: from view space to the atlas (xy the texture coordinates, z the depth)
  mat4 cge_shadowMatrix[CGE_MAX_SHADOW_VIEWS];
  // per view: x: a texel's size in the world (at distance 1 if y is 1: perspective)
  vec4 cge_shadowTexel[CGE_MAX_SHADOW_VIEWS];
  // per view: its tile, xy the lower and zw the upper corner
  vec4 cge_shadowRect[CGE_MAX_SHADOW_VIEWS];
};

// uniform buffer slot 6 (Gfx::SLOT_AMBIENT): the light from everywhere, from
// the sky or light probes (DrawContext::setAmbientLight, setLightProbes)
layout(std140) uniform CGE_Ambient{
  // x: 1 if there is one (else it is the material's ambient colour times the
  // lights' colours), y: 1 if it has the static lights' diffuse light (from
  // light probes), so surfaces take only their specular light, z: 1 if
  // cge_probeOcclusion holds the probes' shadows of the mixed lights, w: what
  // is drawn (DrawContext::LightingView): 0 the lit surfaces, 1 the baked
  // light alone, 2 the lightmaps' texels as a checker
  ivec4 cge_ambientFlags;
  // spherical harmonics (CGE::SphericalLight), for normals in world space
  vec4 cge_ambientLight[9];
  // the light probes' occlusion of the mixed lights, by their channel
  vec4 cge_probeOcclusion;
  // what surfaces reflect of a sky (as cge_ambientLight); the first one's w: 1 if there is one, else
  // they reflect cge_ambientLight's light
  vec4 cge_reflectedLight[9];
};

// the baked shadows of the mixed lights at the surface being drawn, by their
// channel: a lightmapped surface's shadow mask (cge_useShadowMask), else the
// light probes' occlusion; 1 where there is none
vec4 cge_bakedShadow = vec4(1.0);

// texture slot 0 (Gfx::SLOT_TEXTURE)
uniform sampler2D cge_texture;
// texture slot 5 (Gfx::SLOT_SHADOW_MAP): the shadow atlas, compared with the depth
uniform highp sampler2DShadow cge_shadowMap;
#ifdef CGE_LIGHTMAP
// texture slot 6 (Gfx::SLOT_LIGHTMAP): the lightmap, RGBM (renderer/lightmap.h)
uniform sampler2D cge_lightmap;
// texture slot 7 (Gfx::SLOT_SHADOW_MASK): the mixed lights' baked shadows, one
// per channel, at the lightmap's coordinates (white without)
uniform sampler2D cge_shadowMask;

// the shadow mask at coord gives the mixed lights' baked shadows
void cge_useShadowMask(vec2 coord){
  cge_bakedShadow = texture(cge_shadowMask, coord);
}

// the largest light a lightmap's texel holds (CGE::LIGHTMAP_RANGE)
#define CGE_LIGHTMAP_RANGE 8.0

// the light the lightmap has at coord: linear, in the units of the
// lights' colours (a white light shining straight onto the surface gives 1)
vec3 cge_lightmapLight(vec2 coord){
  vec4 rgbm = texture(cge_lightmap, coord);
  return rgbm.rgb*rgbm.a*CGE_LIGHTMAP_RANGE;
}
#endif

// the material's diffuse colour and texture times cge_color
vec4 cge_surfaceColor(vec2 texcoord){
  vec4 color = cge_diffuse*cge_color;
  if (cge_materialFlags.x != 0)
    color *= texture(cge_texture, texcoord);
  return color;
}

// the material's alpha mode: leaves out pixels below the alpha cutoff, and
// opaque materials ignore the alpha (call it in fragment shaders)
vec4 cge_alphaMode(vec4 color){
  if (color.a < cge_materialParams.x)
    discard;
  if (cge_materialParams.z != 0.0)
    color.a = 1.0;
  return color;
}

// the surface normal (normalised) facing the viewer on the back of
// double-sided materials (call it in fragment shaders)
vec3 cge_surfaceNormal(vec3 normal){
  normal = normalize(normal);
  if (cge_materialParams.y != 0.0 && !gl_FrontFacing)
    normal = -normal;
  return normal;
}

// CGE_Ambient's light on a surface with a normal in view space (normalised):
// linear, in the units of the lights' colours, as the lightmap's
vec3 cge_ambientAt(vec3 normal){
  // the view's turn undone (its transpose)
  vec3 n = normalize(normal*mat3(cge_view));
  vec3 light = cge_ambientLight[0].rgb + cge_ambientLight[1].rgb*n.y + cge_ambientLight[2].rgb*n.z +
    cge_ambientLight[3].rgb*n.x + cge_ambientLight[4].rgb*(n.x*n.y) + cge_ambientLight[5].rgb*(n.y*n.z) +
    cge_ambientLight[6].rgb*(3.0*n.z*n.z - 1.0) + cge_ambientLight[7].rgb*(n.x*n.z) +
    cge_ambientLight[8].rgb*(n.x*n.x - n.y*n.y);
  return max(light, vec3(0.0));
}

// the sky's light from around a direction in view space (normalised), softly: cge_reflectedLight
vec3 cge_reflectedAt(vec3 direction){
  vec3 n = normalize(direction*mat3(cge_view));
  vec3 light = cge_reflectedLight[0].rgb + cge_reflectedLight[1].rgb*n.y + cge_reflectedLight[2].rgb*n.z +
    cge_reflectedLight[3].rgb*n.x + cge_reflectedLight[4].rgb*(n.x*n.y) + cge_reflectedLight[5].rgb*(n.y*n.z) +
    cge_reflectedLight[6].rgb*(3.0*n.z*n.z - 1.0) + cge_reflectedLight[7].rgb*(n.x*n.z) +
    cge_reflectedLight[8].rgb*(n.x*n.x - n.y*n.y);
  return max(light, vec3(0.0));
}

// a light's direction from position (normalised) and its attenuation
// (0 outside a spot light's cone); attenuation: x the quadratic
// attenuation, y the radius where the light ends (0: none), with Unreal's
// window saturate(1 - (d/r)^4)^2 on the falloff
vec3 cge_lightVector(vec4 lightPos, vec4 spot, vec4 attenuation, vec3 position, out float att){
  att = 1.0;
  if (lightPos.w == 0.0)
    return normalize(lightPos.xyz);
  vec3 lightvec = normalize(lightPos.xyz - position);
  float angle = acos(dot(-lightvec, normalize(spot.xyz)));
  if (angle > spot.w)
    att = 0.0;
  else{
    float dist = length(lightPos.xyz - position);
    att = 1.0/(1.0 + attenuation.x*dist*dist);
    if (attenuation.y > 0.0){
      float q = dist/attenuation.y;
      q *= q;
      float window = clamp(1.0 - q*q, 0.0, 1.0);
      att *= window*window;
    }
  }
  return lightvec;
}

// the same without a radius
vec3 cge_lightVector(vec4 lightPos, vec4 spot, float attenuation, vec3 position, out float att){
  return cge_lightVector(lightPos, spot, vec4(attenuation, 0.0, 0.0, 0.0), position, att);
}

// how much of a view's light reaches position (view space): 1 lit, 0 in
// shadow, filtered over cge_shadowAtlas.y^2 lookups
float cge_shadowLookup(int view, vec3 position){
  vec4 clip = cge_shadowMatrix[view]*vec4(position, 1.0);
  if (clip.w <= 0.0)
    return 1.0;
  vec3 coord = clip.xyz/clip.w;
  // beyond the view's far plane nothing casts
  if (coord.z >= 1.0)
    return 1.0;
  vec4 rect = cge_shadowRect[view];
  int taps = int(cge_shadowAtlas.y);
  float start = -0.5*float(taps - 1);
  float sum = 0.0;
  for (int y = 0; y < taps; ++y){
    for (int x = 0; x < taps; ++x){
      vec2 uv = coord.xy + (vec2(float(x), float(y)) + start)*cge_shadowAtlas.x;
      sum += texture(cge_shadowMap, vec3(clamp(uv, rect.xy, rect.zw), coord.z));
    }
  }
  return sum/float(taps*taps);
}

// how much of light's light reaches position through the shadows (1 where
// it has none); lightPos as in CGE_Lights, position, normal (normalised,
// towards the viewer) and lightvec (towards the light) in view space
float cge_shadow(int light, vec4 lightPos, vec3 position, vec3 normal, vec3 lightvec){
  ivec4 info = cge_shadowLight[light];
  if (info.x < 0)
    return 1.0;
  int view = info.x;
  float fade = 0.0;
  if (info.z == 1){
    // the nearest cascade that holds the point; beyond the last one no shadow
    float depth = -position.z;
    vec4 splits = cge_shadowSplits[light];
    float last = splits[info.y - 1];
    if (depth >= last)
      return 1.0;
    int cascade = 0;
    while (cascade < info.y - 1 && depth > splits[cascade])
      ++cascade;
    view += cascade;
    // the shadows fade out over the last tenth
    fade = clamp((depth - 0.9*last)/(0.1*last), 0.0, 1.0);
  }
  else if (info.z == 2){
    // the cube face the point is in, by the world direction from the light
    vec3 d = mat3(cge_shadowViewToWorld)*(position - lightPos.xyz);
    vec3 a = abs(d);
    int face;
    if (a.x >= a.y && a.x >= a.z)
      face = d.x >= 0.0 ? 0 : 1;
    else if (a.y >= a.z)
      face = d.y >= 0.0 ? 2 : 3;
    else
      face = d.z >= 0.0 ? 4 : 5;
    view += face;
  }
  // the bias and the normal offset in the world: texels at the point's distance
  vec4 texel = cge_shadowTexel[view];
  float size = texel.x;
  if (texel.y != 0.0)
    size *= length(lightPos.xyz - position);
  vec4 params = cge_shadowParams[light];
  vec3 p = position + normal*params.y*size + lightvec*params.x*size;
  return mix(cge_shadowLookup(view, p), 1.0, fade);
}

// how much of light's light reaches position: its real-time shadow and, for a
// mixed light with a channel, the baked one (the shadows of what doesn't move,
// which the real-time one leaves out); in view space as cge_shadow
float cge_lightShadow(int light, vec3 position, vec3 normal, vec3 lightvec){
  float shadow = cge_shadow(light, cge_lightPosition[light], position, normal, lightvec);
  int channel = int(cge_lightAttenuation[light].w + 0.5);
  if (channel > 0)
    shadow = min(shadow, cge_bakedShadow[channel - 1]);
  return shadow;
}

// a draw that isn't lit: the lightmaps' or the probes' light alone, or the
// lightmap's texels (cge_ambientFlags.w), as a colour to show
vec3 cge_lightingView(vec3 baked, vec2 lightmapCoord, bool lightmapped){
  if (cge_ambientFlags.w == 1)
    return pow(clamp(baked, 0.0, 1.0), vec3(1.0/2.2));
  // not in the lightmaps: a flat purple
  vec3 color = vec3(0.45, 0.25, 0.45);
#ifdef CGE_LIGHTMAP
  if (lightmapped){
    vec2 texel = floor(lightmapCoord*vec2(textureSize(cge_lightmap, 0)));
    color = mod(texel.x + texel.y, 2.0) < 0.5 ? vec3(0.85) : vec3(0.3);
  }
#endif
  return color;
}

// colour lit by the lights (Phong, per pixel); normal and position in view
// space. given: surrounding is the light from everywhere (linear), in place
// of the ambient light; baked: the static lights' diffuse light is in it.
vec4 cge_shadeIn(vec4 color, vec3 normal, vec3 position, bool given, bool baked, vec3 surrounding){
  int count = min(cge_lightCount.x, CGE_MAX_LIGHTS);
  if (count == 0 && !given)
    return color;
  vec3 eye = normalize(-position);
  vec3 diffuse = vec3(0.0);
  vec3 specular = vec3(0.0);
  vec3 ambient = vec3(0.0);
  for (int i = 0; i < count; ++i){
    float att;
    vec3 lightvec = cge_lightVector(cge_lightPosition[i], cge_lightDirection[i], cge_lightAttenuation[i], position, att);
    vec3 refl = normalize(reflect(-lightvec, normal));
    float NL = max(dot(normal, lightvec), 0.0);
    float spec = 0.0;
    if (NL > 0.0){
      spec = pow(max(dot(refl, eye), 0.0), cge_specular.w);
      if (att > 0.0)
        att *= cge_lightShadow(i, position, normal, lightvec);
    }
    specular += cge_lightColor[i].rgb*spec*att;
    if (baked && cge_lightAttenuation[i].z != 0.0)
      continue;
    diffuse += cge_lightColor[i].rgb*NL*att;
    ambient += cge_lightColor[i].rgb*cge_ambient.rgb;
  }
  // Phong's colours aren't linear: the light is taken into them as sRGB roughly is
  if (given)
    ambient = pow(max(surrounding, vec3(0.0)), vec3(1.0/2.2));
  return vec4(color.rgb*(ambient + diffuse) + specular*cge_specular.rgb, color.a);
}

// colour lit by the lights and CGE_Ambient's light (Phong, per pixel);
// normal and position in view space
vec4 cge_shade(vec4 color, vec3 normal, vec3 position){
  bool given = cge_ambientFlags.x != 0;
  if (cge_ambientFlags.z != 0)
    cge_bakedShadow = cge_probeOcclusion;
  if (cge_ambientFlags.w != 0)
    return vec4(cge_lightingView(given ? cge_ambientAt(normal) : vec3(0.0), vec2(0.0), false), 1.0);
  return cge_shadeIn(color, normal, position, given, cge_ambientFlags.y != 0, given ? cge_ambientAt(normal) : vec3(0.0));
}

// colour lit by the lights and the lightmap's light baked (cge_lightmapLight)
vec4 cge_shadeLightmapped(vec4 color, vec3 normal, vec3 position, vec3 baked){
  return cge_shadeIn(color, normal, position, true, true, baked);
}
