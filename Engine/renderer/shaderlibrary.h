#ifndef CGE_SHADER_LIBRARY_H
#define CGE_SHADER_LIBRARY_H

#include <cge_export.h>

#include <memory>
#include <string>
#include <vector>

#include "gfxtypes.h"
#include "../math/matrix.h"
#include "../mesh/skin.h"

namespace CGE{
namespace Gfx{

class RenderDevice;
class Shader;

// The conventions of the built-in shaders (Engine/shaders/). Shaders of the
// projects can use them too by including "engine/common.glsl".

//! vertex attribute locations
enum BuiltinAttribute{
  ATTR_POSITION = 0,
  ATTR_NORMAL = 1,
  ATTR_COLOR = 2,
  ATTR_TEXCOORD = 3,
  //! a skinned vertex's four joints (Float4, the joints' indices in the skin)
  ATTR_JOINTS = 4,
  //! a skinned vertex's four weights (Float4, adding up to 1)
  ATTR_WEIGHTS = 5,
  //! the lightmap's texture coordinates (Float2, the second UV set; Mesh::addLightmapCoord)
  ATTR_LIGHTMAP_COORD = 6,
};

//! uniform buffer slot of the CGE_Frame block (FrameUniforms)
const int SLOT_FRAME = 0;
//! uniform buffer slot of the CGE_Draw block (DrawUniforms)
const int SLOT_DRAW = 1;
//! uniform buffer slot of the CGE_Material block (MaterialUniforms)
const int SLOT_MATERIAL = 2;
//! uniform buffer slot of the CGE_Lights block (LightUniforms)
const int SLOT_LIGHTS = 3;
//! uniform buffer slot of the CGE_Skin block (JointUniforms) of skinned shaders
const int SLOT_SKIN = 4;
//! uniform buffer slot of the CGE_Shadows block (ShadowUniforms) of lit shaders
const int SLOT_SHADOWS = 5;
//! uniform buffer slot of the CGE_Ambient block (AmbientUniforms) of lit shaders
const int SLOT_AMBIENT = 6;
//! uniform buffer slot of the CGE_Environment block (EnvironmentUniforms) of lit shaders
const int SLOT_ENVIRONMENT = 7;
//! the lights a lit draw takes into account
const int MAX_LIGHTS = 8;
//! the shadow views (ShadowView) a lit draw takes: six for each of its lights
const int MAX_SHADOW_VIEWS = 6*MAX_LIGHTS;
//! texture slot of the cge_texture sampler
const int SLOT_TEXTURE = 0;
//! texture slots of the metallic-roughness material's textures (pbr.glsl)
const int SLOT_METALLIC_ROUGHNESS = 1;
const int SLOT_NORMAL_MAP = 2;
const int SLOT_OCCLUSION = 3;
const int SLOT_EMISSIVE = 4;
//! texture slot of the cge_shadowMap sampler (a depth texture with a comparing sampler) of lit shaders
const int SLOT_SHADOW_MAP = 5;
//! texture slot of the cge_lightmap sampler (RGBM, renderer/lightmap.h) of the lightmap variants of the lit shaders
const int SLOT_LIGHTMAP = 6;
//! texture slot of the cge_shadowMask sampler (the mixed lights' baked shadows) of the lightmap variants of the lit shaders
const int SLOT_SHADOW_MASK = 7;

//! the bits of MaterialUniforms::flags[1]: which of the metallic-roughness textures are bound
enum MaterialTextureBit{
  TEX_METALLIC_ROUGHNESS = 1,
  TEX_NORMAL_MAP = 2,
  TEX_OCCLUSION = 4,
  TEX_EMISSIVE = 8,
};

//! the CGE_Frame uniform block (std140)
struct FrameUniforms{
  Matrix projection = Matrix(Matrix::Identity);
  Matrix view = Matrix(Matrix::Identity);
  //! x: seconds since the start
  float time[4] = {0, 0, 0, 0};
};
static_assert(sizeof(FrameUniforms) == 144, "FrameUniforms must match CGE_Frame");

//! the CGE_Draw uniform block (std140)
struct DrawUniforms{
  Matrix model = Matrix(Matrix::Identity);
  //! multiplied with the vertex colour
  float color[4] = {1, 1, 1, 1};
  //! the inverse transpose of view*model, for normals in view space
  Matrix normalMatrix = Matrix(Matrix::Identity);
  //! the lightmap variants: xy the scale and zw the offset of the lightmap coordinates into the lightmap (DrawContext::setLightmap)
  float lightmap[4] = {1, 1, 0, 0};
};
static_assert(sizeof(DrawUniforms) == 160, "DrawUniforms must match CGE_Draw");

//! the CGE_Material block (std140) of lit shaders (lighting.glsl)
struct MaterialUniforms{
  //! rgb, a: the opacity
  float diffuse[4] = {1, 1, 1, 1};
  float ambient[4] = {0, 0, 0, 1};
  //! rgb, w: the shininess (specular exponent)
  float specular[4] = {0, 0, 0, 10};
  //! x: 1 if the surface is textured, y: the MaterialTextureBits of the
  //! bound metallic-roughness textures (both set by DrawContext::prepare),
  //! z: the Material::DiffuseModel
  int32_t flags[4] = {0, 0, 0, 0};
  //! x: the alpha cutoff (0: none), y: 1 if double-sided (the back is lit
  //! as the front), z: 1 if opaque (the alpha is ignored)
  float params[4] = {0, 0, 0, 0};
  //! the metallic-roughness material (pbr.glsl): x: the metalness,
  //! y: the roughness, z: the normal map's scale, w: the occlusion's strength
  float pbr[4] = {0, 1, 1, 1};
  //! rgb: the emissive colour (sRGB), w: its strength (on the linear colour)
  float emissive[4] = {0, 0, 0, 1};
};
static_assert(sizeof(MaterialUniforms) == 112, "MaterialUniforms must match CGE_Material");

//! the CGE_Lights block (std140) of lit shaders (lighting.glsl), in view space
struct LightUniforms{
  //! x: the number of lights; without lights, surfaces are drawn unlit
  int32_t count[4] = {0, 0, 0, 0};
  //! w = 0: a directional light shining from the direction xyz
  float position[MAX_LIGHTS][4] = {};
  //! xyz: the spot direction, w: the cutoff angle in radians
  float direction[MAX_LIGHTS][4] = {};
  float color[MAX_LIGHTS][4] = {};
  //! x: the quadratic attenuation, y: the radius where the light ends (0: none),
  //! z: 1 if its direct light is in the lightmaps (Light::Static), so lightmapped surfaces take only its specular light
  float attenuation[MAX_LIGHTS][4] = {};
};
static_assert(sizeof(LightUniforms) == 16+4*MAX_LIGHTS*16, "LightUniforms must match CGE_Lights");

//! the CGE_Shadows block (std140) of lit shaders (lighting.glsl): the shadows of the lights of CGE_Lights
struct ShadowUniforms{
  //! x: 1 over the atlas' size in texels, y: the filter's lookups per axis
  float atlas[4] = {0, 0, 0, 0};
  //! per light: x: its first view (-1: no shadow), y: its views, z: the kind (LightShadow::Kind)
  int32_t light[MAX_LIGHTS][4] = {};
  //! per light: x: the bias, y: the normal offset, in texels
  float params[MAX_LIGHTS][4] = {};
  //! per light with cascades: the distances in front of the camera where they end
  float splits[MAX_LIGHTS][4] = {};
  //! from view space to world space
  Matrix viewToWorld = Matrix(Matrix::Identity);
  //! per view: from view space to the atlas (x, y the texture coordinates, z the depth)
  Matrix toAtlas[MAX_SHADOW_VIEWS];
  //! per view: x: the size of a texel in the world (at distance 1 if perspective), y: 1 if perspective
  float texel[MAX_SHADOW_VIEWS][4] = {};
  //! per view: its tile in texture coordinates, xy the lower and zw the upper corner (half a texel inside)
  float rect[MAX_SHADOW_VIEWS][4] = {};
};
static_assert(sizeof(ShadowUniforms) == 16+3*16*MAX_LIGHTS+64+(64+32)*MAX_SHADOW_VIEWS, "ShadowUniforms must match CGE_Shadows");

//! the CGE_Ambient block (std140) of lit shaders (lighting.glsl): the light from everywhere (DrawContext::setAmbientLight, setLightProbes)
struct AmbientUniforms{
  //! x: 1 if there is one (else it is the material's ambient colour times the lights' colours),
  //! y: 1 if it has the static lights' diffuse light (from light probes), so that surfaces take only their specular light,
  //! z: 1 if occlusion holds the probes' shadows of the mixed lights, w: the DrawContext::LightingView
  int32_t flags[4] = {0, 0, 0, 0};
  //! SphericalLight's coefficients (renderer/lightprobes.h), linear, for normals in world space
  float light[9][4] = {};
  //! the probes' occlusion of the mixed lights, by their channel of the shadow masks
  float occlusion[4] = {1, 1, 1, 1};
  //! what surfaces reflect of a sky; the first one's fourth number is 1 if there is one
  float reflected[9][4] = {};
};
static_assert(sizeof(AmbientUniforms) == 320, "AmbientUniforms must match CGE_Ambient");

//! the CGE_Environment block (std140) of lit shaders and the background (environment.glsl); EnvironmentPass fills it
struct EnvironmentUniforms{
  //! what the lit shaders write
  enum Output{
    //! sRGB colours, without an environment
    Srgb = 0,
    //! linear light of any brightness, tone-mapped later
    LinearLight = 1,
    //! tone-mapped at once, for devices without floating-point targets
    ToneMapped = 2,
  };
  //! x: the Output, y: the tone mapping (Environment::ToneMapping), z: 1 with fog, w: 1 if clip-space depth runs from 0 to 1
  int32_t flags[4] = {0, 0, 0, 0};
  //! x: the exposure, y: the light that becomes white
  float tone[4] = {1, 1, 0, 0};
  //! rgb: the fog's linear colour, a: its density
  float fog[4] = {0, 0, 0, 0};
  //! x: how much of the background the fog hides, zw: 2 over the target's size
  float fogParams[4] = {0, 0, 0, 0};
  Matrix clipToView = Matrix(Matrix::Identity);
  //! x: 0 skyColor, 1 the procedural sky, 2 a panorama; y: the suns
  int32_t skyFlags[4] = {0, 0, 0, 0};
  float skyColor[4] = {0, 0, 0, 1};
  float skyTop[4] = {0, 0, 0, 1};
  float skyHorizon[4] = {0, 0, 0, 1};
  float skyGroundBottom[4] = {0, 0, 0, 1};
  float skyGroundHorizon[4] = {0, 0, 0, 1};
  //! the exponents of x: the upper half, y: the lower half, w: the suns' glow; z: the cosine of the glow's angle
  float skyCurves[4] = {1, 1, 1, 1};
  //! xyz: towards the sun, w: the cosine of its radius
  float sunDirection[4][4] = {};
  float sunColor[4][4] = {};
};
static_assert(sizeof(EnvironmentUniforms) == 368, "EnvironmentUniforms must match CGE_Environment");

//! the CGE_Skin block (std140) of skinned shaders (skinning.glsl): the joint matrices
/*! Each takes a vertex of the bind pose into the mesh node's space
    (Skin::computeJointMatrices); the block always has all MAX_JOINTS. */
struct JointUniforms{
  Matrix joints[MAX_JOINTS];
};
static_assert(sizeof(JointUniforms) == 64*MAX_JOINTS, "JointUniforms must match CGE_Skin");

//! a shader file compiled into a program (cge_embed_shaders in CMake)
struct ShaderFile{
  //! the path it is loaded by, e.g. "engine/common.glsl"
  const char* path;
  const char* source;
};

enum class BuiltinShader{
  //! position and colour
  Color,
  //! position, colour and texture coordinates, with the texture in SLOT_TEXTURE
  Textured,
  //! position, normal and texture coordinates, lit with the material and lights
  /*! Unlit (the material's diffuse colour) without lights. The texture in
      SLOT_TEXTURE is used if the material's flags say so. */
  Lit,
  //! Dear ImGui's vertices: 2D position in pixels, texture coordinates and
  //! colour, with ImGui's texture in SLOT_TEXTURE (ui/imgui_impl_cge_render.h)
  ImGui,
  //! SpriteBatch's instanced quads (renderer/spritebatch.h), with the
  //! texture in SLOT_TEXTURE
  Sprite,
  //! SpriteBatch's quads with a distance field in the texture's alpha and
  //! the edge in cge_color.x (SpriteBatch::setDistanceField)
  SpriteDistanceField,
  //! Lit with a colour per vertex (ATTR_COLOR, multiplied with the surface's):
  //! lit.vert and lit.frag with CGE_VERTEX_COLOR defined
  LitVertexColor,
  //! position, normal and texture coordinates, lit with glTF's metallic-roughness material
  /*! lit.vert and pbr.frag. The material's textures are in SLOT_TEXTURE (the
      base colour) and SLOT_METALLIC_ROUGHNESS to SLOT_EMISSIVE
      (DrawContext::setMaterialTextures). Lit in linear colours and written
      as sRGB. Unlit (the base and the emissive colour) without lights. */
  Pbr,
  //! Pbr with a colour per vertex (ATTR_COLOR, multiplied with the base colour)
  PbrVertexColor,
  //! the skinned variants of Lit, LitVertexColor, Pbr and PbrVertexColor
  /*! lit.vert with CGE_SKINNED defined: each vertex has four joints and
      weights (ATTR_JOINTS, ATTR_WEIGHTS), and the joint matrices are in
      the CGE_Skin block (SLOT_SKIN, DrawContext::setJointMatrices). */
  LitSkinned,
  LitVertexColorSkinned,
  PbrSkinned,
  PbrVertexColorSkinned,
  //! the lightmap variants of Lit, LitVertexColor, Pbr and PbrVertexColor
  /*! lit.vert, lit.frag and pbr.frag with CGE_LIGHTMAP defined: the
      vertices have lightmap coordinates (ATTR_LIGHTMAP_COORD), and the
      lightmap in SLOT_LIGHTMAP gives the light from everywhere in place
      of the ambient light, and the static lights' direct light
      (DrawContext::setLightmap). */
  LitLightmap,
  LitVertexColorLightmap,
  PbrLightmap,
  PbrVertexColorLightmap,
};

//! Shader sources and the built-in shaders
/*! Shader files are GLSL in the common subset of GLSL 3.30 and GLSL ES 3.00,
    or of GLSL 4.30 and GLSL ES 3.10 for ShaderLevel::Compute and compute
    shaders (*.comp), without a #version line (the backend adds it). They can include other
    files with #include "path". Paths starting with "engine/" name the
    engine's built-in files from Engine/shaders/, which are compiled into the
    engine library. Applications can compile their own files in the same
    way (addFiles, cge_embed_shaders); other paths are assets (see Assets). */
class CGE_API ShaderLibrary{
public:
  //! makes files compiled into the application loadable by their paths
  /*! They're found before assets of the same path. The array isn't copied;
      it has to stay valid (cge_embed_shaders generates a static one). Adding
      the same array again does nothing. */
  static void addFiles(const ShaderFile* files, int count);
  //! the source of a shader file with its #include lines resolved
  static bool loadSource(const std::string& path, std::string& source);
  //! a shader description from a vertex and a fragment shader file
  /*! The description binds the engine's blocks and sampler (CGE_Frame,
      CGE_Draw, CGE_Material, CGE_Lights, CGE_Skin, CGE_Shadows, CGE_Ambient, CGE_Environment,
      cge_texture, cge_shadowMap and the samplers of pbr.glsl); add more bindings
      before creating the shader. */
  /*! defines: names #defined at the start of both sources, for variants of
      a shader (e.g. CGE_VERTEX_COLOR for lit.vert and lit.frag, CGE_SKINNED
      for lit.vert). */
  static bool loadDesc(const std::string& vertexPath, const std::string& fragmentPath, ShaderDesc& desc,
    const std::vector<std::string>& defines = {});
  //! a shader description from a compute shader file (*.comp), with the
  //! level ShaderLevel::Compute; it binds CGE_Frame, CGE_Draw and cge_texture
  /*! Storage blocks name their slots in the source (layout(std430, binding = n)).
      Compute shaders need Caps::compute. */
  static bool loadComputeDesc(const std::string& computePath, ShaderDesc& desc, const std::vector<std::string>& defines = {});
  //! the description of a built-in shader
  static ShaderDesc getBuiltinDesc(BuiltinShader shader);
  //! creates a built-in shader on a device; nullptr if that fails
  static std::unique_ptr<Shader> createBuiltin(RenderDevice& device, BuiltinShader shader);
};

}
}

#endif
