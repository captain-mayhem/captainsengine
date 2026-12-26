#ifndef CGE_DRAW_CONTEXT_H
#define CGE_DRAW_CONTEXT_H

#include <cge_export.h>

#include <memory>
#include <vector>

#include "gfxtypes.h"
#include "lightprobes.h"
#include "material.h"
#include "shaderlibrary.h"
#include "shadows.h"

namespace CGE{

class Light;
class MatrixStack;

namespace Gfx{

class Buffer;
class Pipeline;
class RenderDevice;
class Sampler;
class Shader;
class Texture;
class UniformStream;

enum class BlendMode{
  //! no blending
  Opaque,
  //! src*alpha + dst*(1-alpha)
  Alpha,
  //! src*alpha + dst
  Additive,
  //! src + dst*(1-alpha), for colours already multiplied by their alpha
  PremultipliedAlpha,
  //! src*dst, e.g. darkening or masking what is drawn
  Multiply,
};

//! What the engine's drawing code draws with on a render device
/*! Keeps the state the old renderers kept (projection, view, a model matrix
    stack, colour, material, lights, texture, blending and depth testing)
    and turns it into what the device needs: the engine's uniform blocks
    (CGE_Frame, CGE_Draw, CGE_Material, CGE_Lights) in a UniformStream, and
    pipelines, which are created on first use and kept.
    Forms, Mesh, Model, Scene and the render techniques draw through it.
    It doesn't begin or end passes; prepare and draw need a pass. */
class CGE_API DrawContext{
public:
  explicit DrawContext(RenderDevice& device);
  //! deletes the pipelines, shaders and buffers it made; before the device goes
  ~DrawContext();
  DrawContext(const DrawContext&) = delete;
  DrawContext& operator=(const DrawContext&) = delete;

  RenderDevice& getDevice() const;
  //! per-draw uniform data, e.g. for further blocks of own shaders
  UniformStream& getUniformStream();

  // --- CGE_Frame ---

  //! a projection for the device's clip space (RenderDevice::ortho, perspective)
  void setProjection(const Matrix& projection);
  const Matrix& getProjection() const;
  void setView(const Matrix& view);
  const Matrix& getView() const;
  void setTime(float seconds);

  // --- CGE_Draw ---

  //! the model matrix stack; its top is the model matrix of the draws
  MatrixStack& model();
  void setColor(float r, float g, float b, float a = 1);
  void setColor(const Color& color);
  const Color& getColor() const;

  // --- CGE_Material and CGE_Lights, for lit draws ---

  //! the material's colours, opacity, shininess and metallic-roughness factors (not its textures)
  void setMaterial(const Material& material);
  void setMaterial(const MaterialUniforms& material);
  //! white, unlit by ambient light, not shiny; also no metallic-roughness textures
  void resetMaterial();
  //! the textures of a metallic-roughness material (BuiltinShader::Pbr); nullptr for none
  /*! In SLOT_METALLIC_ROUGHNESS, SLOT_NORMAL_MAP, SLOT_OCCLUSION and
      SLOT_EMISSIVE, with the sampler of setTexture. The base colour is the
      texture of setTexture. */
  void setMaterialTextures(Texture* metallicRoughness, Texture* normal, Texture* occlusion, Texture* emissive);
  //! the lights in world space, any number of them
  /*! They're copied, and taken into view space with the view at the next
      draw. A draw uses all of them while there are at most MAX_LIGHTS;
      with more, the MAX_LIGHTS that reach the draw's bounds most
      (setDrawBounds, chooseLights in light.h), or the first MAX_LIGHTS
      without bounds. Without setAmbientLight or setLightProbes, the light
      from everywhere is the materials' ambient colour times the colours
      of the lights used. */
  void setLights(const std::vector<Light*>& lights);
  void clearLights();
  int getNumLights() const;
  //! the bounds of the next draws, a sphere in world space; Model sets its own around its draws
  void setDrawBounds(const Vec3f& center, float radius);
  //! the next draws have no bounds: with more than MAX_LIGHTS lights, the first ones are used
  void clearDrawBounds();
  //! the indices of the lights the next draw uses, in their order
  std::vector<int> getChosenLights();
  //! writes a light into entry index of uniforms, in the view space of view
  static void setLightUniforms(LightUniforms& uniforms, int index, const Light& light, const Matrix& view);
  //! the shaders that lit draws use instead of BuiltinShader::Lit and LitVertexColor (and Pbr, PbrVertexColor and the lightmap variants); nullptr for those
  /*! They have to take the same vertex inputs and blocks; render techniques
      use them, e.g. for the light prepass's G-buffer. Without a
      vertexColorShader, draws with vertex colours use shader too (without
      the colours). The skinned shaders replace the skinned variants
      (LitSkinned ...); without them, skinned draws use the unskinned
      replacements, and the meshes stay in their bind pose. */
  void setLitShader(Shader* shader, Shader* vertexColorShader = nullptr, Shader* skinnedShader = nullptr,
    Shader* skinnedVertexColorShader = nullptr);

  // --- CGE_Ambient, for lit draws ---

  //! the light from everywhere (e.g. the sky's) of the next lit draws, in world space
  /*! In place of the materials' ambient colour times the lights' colours;
      without lights, surfaces are lit by it alone. Lightmapped draws
      (setLightmap) take the lightmap's light instead. reflected: what
      metallic-roughness surfaces reflect, e.g. the sky; nullptr: light. */
  void setAmbientLight(const SphericalLight& light, const SphericalLight* reflected = nullptr);
  void clearAmbientLight();
  bool hasAmbientLight() const;
  //! light probes for the next lit draws; nullptr (or an empty grid) for none
  /*! In place of setAmbientLight's light: a draw takes the probes' light at
      the middle of its bounds (setDrawBounds, which Model sets), or without
      bounds at the origin of its model matrix. It has the static lights'
      diffuse light (Light::Static), so they add only their highlights.
      The probes aren't copied: they must stay as they are until the draws
      are done. */
  void setLightProbes(const LightProbeGrid* probes);
  const LightProbeGrid* getLightProbes() const;

  // --- CGE_Environment, for lit draws ---

  //! fog, tone mapping and what the next lit draws write (EnvironmentPass sets it); copied
  void setEnvironment(const EnvironmentUniforms& environment);
  //! the next lit draws write their colours as they are
  void clearEnvironment();
  const EnvironmentUniforms& getEnvironment() const;
  //! binds the block, for own passes outside prepare
  bool bindEnvironment();

  // --- CGE_Shadows, for lit draws ---

  //! the shadows of the next lit draws (ShadowMaps sets them); copied
  /*! A light given to setLights has the shadow whose LightShadow::light
      is the pointer it was given by; lights without one are lit
      everywhere. The atlas is bound in SLOT_SHADOW_MAP with its sampler. */
  void setShadows(const ShadowData& shadows);
  //! the next lit draws have no shadows
  void clearShadows();
  bool hasShadows() const;
  //! the shadows set (empty without)
  const ShadowData& getShadows() const;
  //! binds the shadow atlas, or else an unused depth texture, in SLOT_SHADOW_MAP
  /*! prepare does it; for own shaders that sample cge_shadowMap
      outside prepare. Every shader that samples it needs a depth texture
      with a comparing sampler there. */
  void bindShadowMap();
  //! the shadow maps are being drawn: scene nodes that don't cast shadows leave themselves out
  void setDrawingShadows(bool drawing);
  bool isDrawingShadows() const;
  //! writes the shadows of lights into uniforms, in the view space of view
  /*! lights[i]: the shadow of entry i of the CGE_Lights block, nullptr
      for none; views past MAX_SHADOW_VIEWS are left out (no shadow). */
  static void setShadowUniforms(ShadowUniforms& uniforms, const std::vector<const LightShadow*>& lights,
    const ShadowData& data, const Matrix& view);

  // --- lightmaps, for lit draws ---

  //! the lightmap of the next lit draws of meshes with lightmap coordinates; nullptr for none
  /*! An RGBM texture (renderer/lightmap.h), bound in SLOT_LIGHTMAP with a
      linear sampler that clamps. The mesh's lightmap coordinates are
      scaled by scale and moved by offset into it (its place in an atlas;
      v from the top of the image). Meshes draw with the lightmap
      variants of the lit shaders while there is one (Mesh::draw). */
  void setLightmap(Texture* lightmap, const Vec2f& scale = Vec2f(1, 1), const Vec2f& offset = Vec2f(0, 0));
  void clearLightmap();
  Texture* getLightmap() const;
  //! the shadow mask of the next lightmapped draws: the mixed lights' baked shadows at the lightmap's coordinates; nullptr for none
  /*! An RGBA texture, a light's shadow in its channel
      (Light::setShadowMaskChannel), bound in SLOT_SHADOW_MASK with the
      lightmap's sampler; without one, a white texture (no baked shadow).
      Lit draws that aren't lightmapped take the mixed lights' baked
      shadows from the light probes' occlusion (setLightProbes). */
  void setShadowMask(Texture* mask);
  Texture* getShadowMask() const;
  //! while the shadow maps are drawn: the casters whose shadows are baked (lightmapped models with a shadow mask) leave themselves out
  /*! ShadowMaps sets it for the views of a light with a baked shadow
      (Light::hasBakedShadow), when its shadow masks are drawn. */
  void setLeaveOutBakedCasters(bool leaveOut);
  bool isLeavingOutBakedCasters() const;
  //! what lit draws show: the lit surfaces, or for looking at a bake
  enum class LightingView{
    //! lit as they are
    Lit,
    //! the baked light alone, on white: the lightmaps' light, else the light probes' or the sky's
    BakedLight,
    //! the lightmaps' texels as a checker of light and dark squares; what isn't lightmapped flat purple
    TexelDensity,
  };
  void setLightingView(LightingView view);
  LightingView getLightingView() const;

  // --- CGE_Skin, for skinned draws ---

  //! the joint matrices of the next skinned draws (Skin::computeJointMatrices); count 0 for none
  /*! The first MAX_JOINTS are used; they're copied. */
  void setJointMatrices(const Matrix* joints, int count);
  //! the number of joint matrices set; 0 when draws aren't skinned
  int getNumJoints() const;

  // --- texture and pipeline state ---

  //! the texture in SLOT_TEXTURE; nullptr for none (untextured lit draws)
  /*! Without a sampler, a linear one that repeats is used. */
  void setTexture(Texture* texture, Sampler* sampler = nullptr);
  Texture* getTexture() const;
  //! the sampler given with the texture; nullptr for the default one
  Sampler* getSampler() const;
  void setBlend(BlendMode mode);
  BlendMode getBlend() const;
  //! depth testing and writing; both off by default
  void setDepth(bool test, bool write, CompareFunc compare = CompareFunc::LessEqual);
  bool getDepthTest() const;
  bool getDepthWrite() const;
  CompareFunc getDepthCompare() const;
  //! writes to the colour attachments; on by default (off: depth only)
  void setColorWrite(bool write);
  bool getColorWrite() const;
  void setCull(CullMode cull);
  CullMode getCull() const;
  //! the winding of the triangles seen from the front; counter-clockwise by default
  void setFrontFace(FrontFace face);
  FrontFace getFrontFace() const;

  // --- drawing, inside a pass ---

  //! the built-in shader (Lit: the one setLitShader set), created on first use
  Shader* getShader(BuiltinShader shader);
  //! the pipeline of a shader and a vertex layout with the current blend, depth and cull state
  /*! Created on first use and kept until forgetShader or the context's end. */
  Pipeline* getPipeline(Shader* shader, const VertexLayout& layout, PrimitiveType primitive);
  //! deletes the pipelines made for shader; call it before deleting a shader used here
  void forgetShader(Shader* shader);
  //! sets the pipeline and binds the engine's uniform blocks and the texture
  /*! For own shaders: bind further resources, then draw on the device. */
  bool prepare(Shader* shader, const VertexLayout& layout, PrimitiveType primitive);
  bool prepare(BuiltinShader shader, const VertexLayout& layout, PrimitiveType primitive);
  //! draws vertex buffer slot 0 with a built-in shader
  void draw(BuiltinShader shader, Buffer* vertices, const VertexLayout& layout, PrimitiveType primitive,
    int vertexCount, int firstVertex = 0);
  void drawIndexed(BuiltinShader shader, Buffer* vertices, const VertexLayout& layout, Buffer* indices,
    IndexType indexType, PrimitiveType primitive, int indexCount, int firstIndex = 0);

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}
}

#endif
