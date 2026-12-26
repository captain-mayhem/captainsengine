#include "drawcontext.h"

#include <cstring>
#include <map>
#include <tuple>

#include "light.h"
#include "renderdevice.h"
#include "uniformstream.h"
#include "../io/Tracing.h"
#include "../math/matrixstack.h"

using namespace CGE;
using namespace CGE::Gfx;

TR_CHANNEL(CGE_DrawContext);

namespace{

const int BUILTIN_COUNT = (int)BuiltinShader::PbrVertexColorLightmap+1;

//! the metallic-roughness textures' slots, in the order of MaterialTextureBit
const int MATERIAL_SLOTS[] = {SLOT_METALLIC_ROUGHNESS, SLOT_NORMAL_MAP, SLOT_OCCLUSION, SLOT_EMISSIVE};
const int MATERIAL_TEXTURES = 4;

//! what a cached pipeline was made for
struct PipelineKey{
  Shader* shader;
  //! the vertex layout's numbers
  std::vector<int> layout;
  PrimitiveType primitive;
  BlendMode blend;
  bool depthTest;
  bool depthWrite;
  CompareFunc depthCompare;
  bool colorWrite;
  CullMode cull;
  FrontFace frontFace;

  bool operator<(const PipelineKey& other) const{
    return std::tie(shader, layout, primitive, blend, depthTest, depthWrite, depthCompare, colorWrite, cull, frontFace) <
      std::tie(other.shader, other.layout, other.primitive, other.blend, other.depthTest, other.depthWrite,
        other.depthCompare, other.colorWrite, other.cull, other.frontFace);
  }
};

std::vector<int> layoutKey(const VertexLayout& layout){
  std::vector<int> key;
  for (const VertexAttribute& attr : layout.attributes){
    key.push_back(attr.location);
    key.push_back((int)attr.format);
    key.push_back(attr.bufferSlot);
    key.push_back(attr.offset);
  }
  key.push_back(-1);
  for (const VertexBufferLayout& buffer : layout.buffers){
    key.push_back(buffer.stride);
    key.push_back(buffer.perInstance ? 1 : 0);
  }
  return key;
}

void copy4(float* dest, float x, float y, float z, float w){
  dest[0] = x;
  dest[1] = y;
  dest[2] = z;
  dest[3] = w;
}

}

struct DrawContext::Impl{
  explicit Impl(RenderDevice& dev) : device(dev), stream(dev){}

  //! a range of the stream, valid while the stream's generation is the same
  struct Bound{
    UniformRange range;
    uint64_t generation = 0;
    bool valid(const UniformStream& stream) const {return range.buffer && generation == stream.getGeneration();}
  };

  //! pushes data unless it is unchanged and still in the stream
  bool bind(int slot, const void* data, size_t size, bool& dirty, Bound& bound){
    if (dirty || !bound.valid(stream)){
      bound.range = stream.push(data, size);
      bound.generation = stream.getGeneration();
      if (!bound.range.buffer)
        return false;
      dirty = false;
    }
    device.setUniformBuffer(slot, bound.range.buffer, bound.range.offset, bound.range.size);
    return true;
  }

  //! the chosen lights and their shadows in view space
  void updateLightData(){
    lightData = LightUniforms();
    int count = (int)chosen.size();
    lightData.count[0] = count;
    std::vector<const LightShadow*> lightShadows;
    for (int i = 0; i < count; ++i){
      DrawContext::setLightUniforms(lightData, i, lights[chosen[i]], frame.view);
      lightShadows.push_back(shadowsOn ? shadows.find(lightSources[chosen[i]]) : nullptr);
    }
    DrawContext::setShadowUniforms(shadowData, lightShadows, shadows, frame.view);
  }

  //! chooses the lights of the next draw; true if they changed
  bool chooseLights(){
    std::vector<int> next;
    if ((int)lights.size() > MAX_LIGHTS)
      next = CGE::chooseLights(lights, boundsCenter, boundsRadius, MAX_LIGHTS);
    else{
      for (int i = 0; i < (int)lights.size(); ++i)
        next.push_back(i);
    }
    if (next == chosen)
      return false;
    chosen.swap(next);
    return true;
  }

  //! the light from everywhere at the next draw
  void updateAmbient(){
    Vec3f point(0, 0, 0);
    if (probes){
      point = boundsCenter;
      if (boundsRadius < 0){
        Vec4f origin = model.top()*Vec4f(0, 0, 0, 1);
        point = Vec3f(origin.x, origin.y, origin.z);
      }
      if (point.x != probePoint.x || point.y != probePoint.y || point.z != probePoint.z)
        ambientStale = true;
    }
    if (!ambientStale)
      return;
    ambientStale = false;
    ambientDirty = true;
    probePoint = point;
    ambientData = AmbientUniforms();
    ambientData.flags[3] = (int32_t)lightingView;
    if (!probes && !ambientOn)
      return;
    ambientData.flags[0] = 1;
    ambientData.flags[1] = probes ? 1 : 0;
    ambientData.flags[2] = probes ? 1 : 0;
    SphericalLight light = probes ? probes->sample(point, ambientData.occlusion) : ambientLight;
    for (int i = 0; i < SphericalLight::COUNT; ++i){
      const Vec3f& c = light.coefficients[i];
      copy4(ambientData.light[i], c.x, c.y, c.z, 0);
      const Vec3f& r = reflectedLight.coefficients[i];
      if (reflectedOn && !probes)
        copy4(ambientData.reflected[i], r.x, r.y, r.z, 1);
    }
  }

  RenderDevice& device;
  UniformStream stream;

  FrameUniforms frame;
  bool frameDirty = true;
  Bound frameBound;

  MatrixStack model;
  Color color;

  MaterialUniforms material;
  bool materialDirty = true;
  Bound materialBound;

  std::vector<Light> lights;
  //! the lights as they were given, which shadows are found by
  std::vector<const Light*> lightSources;
  //! the lights the draws use: all, or the MAX_LIGHTS that reach the draw's bounds most
  std::vector<int> chosen;
  //! the next draws' bounds in world space (a radius below 0: none)
  Vec3f boundsCenter;
  float boundsRadius = -1;
  LightUniforms lightData;
  //! the lights or the view changed
  bool lightsDirty = true;
  Bound lightsBound;
  ShadowData shadows;
  bool shadowsOn = false;
  ShadowUniforms shadowData;
  //! pushed with the lights (lightsDirty)
  bool shadowsDirty = true;
  Bound shadowsBound;
  bool drawingShadows = false;
  //! the light from everywhere, unless there are probes
  SphericalLight ambientLight;
  bool ambientOn = false;
  SphericalLight reflectedLight;
  bool reflectedOn = false;
  const LightProbeGrid* probes = nullptr;
  //! where probePoint's light in ambientData was taken
  Vec3f probePoint;
  AmbientUniforms ambientData;
  //! what ambientData is made of changed (besides the point)
  bool ambientStale = true;
  bool ambientDirty = true;
  Bound ambientBound;
  EnvironmentUniforms environmentData;
  bool environmentDirty = true;
  Bound environmentBound;
  //! bound in SLOT_SHADOW_MAP without shadows, so the lit shaders' cge_shadowMap always has a depth texture
  std::unique_ptr<Texture> noShadowTexture;
  std::unique_ptr<Sampler> noShadowSampler;
  Shader* litShader = nullptr;
  Shader* litVertexColorShader = nullptr;
  Shader* litSkinnedShader = nullptr;
  Shader* litSkinnedVertexColorShader = nullptr;

  //! the lightmap and the place of the lightmap coordinates in it (scale, offset)
  Texture* lightmap = nullptr;
  Texture* shadowMask = nullptr;
  bool leaveOutBakedCasters = false;
  DrawContext::LightingView lightingView = DrawContext::LightingView::Lit;
  float lightmapTransform[4] = {1, 1, 0, 0};
  std::unique_ptr<Sampler> lightmapSampler;

  JointUniforms joints;
  int jointCount = 0;
  bool jointsDirty = true;
  Bound jointsBound;

  Texture* texture = nullptr;
  Sampler* sampler = nullptr;
  std::unique_ptr<Sampler> defaultSampler;
  //! the metallic-roughness textures, in the order of MaterialTextureBit
  Texture* materialTextures[MATERIAL_TEXTURES] = {};
  //! bound where a Pbr shader's texture is missing, so no slot of it keeps a texture of another pass
  std::unique_ptr<Texture> whiteTexture;
  BlendMode blend = BlendMode::Opaque;
  bool depthTest = false;
  bool depthWrite = false;
  CompareFunc depthCompare = CompareFunc::LessEqual;
  bool colorWrite = true;
  CullMode cull = CullMode::Off;
  FrontFace frontFace = FrontFace::CounterClockwise;

  std::unique_ptr<Shader> builtins[BUILTIN_COUNT];
  std::map<PipelineKey, std::unique_ptr<Pipeline>> pipelines;
};

DrawContext::DrawContext(RenderDevice& device) : impl_(std::make_unique<Impl>(device)){
}

DrawContext::~DrawContext(){
  //the pipelines refer to the shaders
  impl_->pipelines.clear();
}

RenderDevice& DrawContext::getDevice() const{
  return impl_->device;
}

UniformStream& DrawContext::getUniformStream(){
  return impl_->stream;
}

void DrawContext::setProjection(const Matrix& projection){
  impl_->frame.projection = projection;
  impl_->frameDirty = true;
}

const Matrix& DrawContext::getProjection() const{
  return impl_->frame.projection;
}

void DrawContext::setView(const Matrix& view){
  impl_->frame.view = view;
  impl_->frameDirty = true;
  impl_->lightsDirty = true;
}

const Matrix& DrawContext::getView() const{
  return impl_->frame.view;
}

void DrawContext::setTime(float seconds){
  impl_->frame.time[0] = seconds;
  impl_->frameDirty = true;
}

MatrixStack& DrawContext::model(){
  return impl_->model;
}

void DrawContext::setColor(float r, float g, float b, float a){
  impl_->color = Color(r, g, b, a);
}

void DrawContext::setColor(const Color& color){
  impl_->color = color;
}

const Color& DrawContext::getColor() const{
  return impl_->color;
}

void DrawContext::setMaterial(const Material& material){
  MaterialUniforms uniforms;
  const Color& diffuse = material.getDiffuse();
  copy4(uniforms.diffuse, diffuse.r, diffuse.g, diffuse.b, material.getOpacity());
  const Color& ambient = material.getAmbient();
  copy4(uniforms.ambient, ambient.r, ambient.g, ambient.b, ambient.a);
  const Color& specular = material.getSpecular();
  copy4(uniforms.specular, specular.r, specular.g, specular.b, material.getPower());
  Material::AlphaMode mode = material.getAlphaMode();
  uniforms.params[0] = mode == Material::AlphaMode::Mask ? material.getAlphaCutoff() : 0.0f;
  uniforms.params[1] = material.isDoubleSided() ? 1.0f : 0.0f;
  uniforms.params[2] = mode == Material::AlphaMode::Opaque || mode == Material::AlphaMode::Mask ? 1.0f : 0.0f;
  uniforms.flags[2] = (int32_t)material.getDiffuseModel();
  uniforms.pbr[0] = material.getMetallic();
  uniforms.pbr[1] = material.getRoughness();
  uniforms.pbr[2] = material.getNormalScale();
  uniforms.pbr[3] = material.getOcclusionStrength();
  const Color& emissive = material.getEmissive();
  copy4(uniforms.emissive, emissive.r, emissive.g, emissive.b, material.getEmissiveStrength());
  setMaterial(uniforms);
}

void DrawContext::setMaterial(const MaterialUniforms& material){
  impl_->material = material;
  impl_->materialDirty = true;
}

void DrawContext::resetMaterial(){
  setMaterial(MaterialUniforms());
  setMaterialTextures(nullptr, nullptr, nullptr, nullptr);
}

void DrawContext::setMaterialTextures(Texture* metallicRoughness, Texture* normal, Texture* occlusion, Texture* emissive){
  Texture* textures[MATERIAL_TEXTURES] = {metallicRoughness, normal, occlusion, emissive};
  for (int i = 0; i < MATERIAL_TEXTURES; ++i){
    if (impl_->materialTextures[i] != textures[i]){
      impl_->materialTextures[i] = textures[i];
      impl_->materialDirty = true;
    }
  }
}

void DrawContext::setLights(const std::vector<Light*>& lights){
  impl_->lights.clear();
  impl_->lightSources.clear();
  for (Light* light : lights){
    impl_->lights.push_back(*light);
    impl_->lightSources.push_back(light);
  }
  impl_->chosen.clear();
  impl_->lightsDirty = true;
}

void DrawContext::clearLights(){
  impl_->lights.clear();
  impl_->lightSources.clear();
  impl_->chosen.clear();
  impl_->lightsDirty = true;
}

int DrawContext::getNumLights() const{
  return (int)impl_->lights.size();
}

void DrawContext::setDrawBounds(const Vec3f& center, float radius){
  impl_->boundsCenter = center;
  impl_->boundsRadius = radius;
}

void DrawContext::clearDrawBounds(){
  impl_->boundsRadius = -1;
}

std::vector<int> DrawContext::getChosenLights(){
  if (impl_->chooseLights())
    impl_->lightsDirty = true;
  return impl_->chosen;
}

void DrawContext::setLightUniforms(LightUniforms& uniforms, int index, const Light& light, const Matrix& view){
  //positions with the view, directions with its inverse transpose, as the old renderers did
  Matrix normalView = view.inverse().transpose();
  Vec4f pos = light.getPosition();
  if (light.getType() == Light::Directional){
    //a direction stays one (the inverse transpose would add the view's translation as w)
    pos = normalView*Vec4f(pos.x, pos.y, pos.z, 0);
    pos.w = 0;
  }
  else
    pos = view*pos;
  copy4(uniforms.position[index], pos.x, pos.y, pos.z, pos.w);
  Vec3f dir = light.getDirection();
  Vec4f viewDir = normalView*Vec4f(dir.x, dir.y, dir.z, 0);
  //only a spot light has a cone (a point light's cutoff is left from a spot light it was, or Level::addLight's)
  float cutoff = light.getType() == Light::Spot ? light.getCutoff() : 180.0f;
  copy4(uniforms.direction[index], viewDir.x, viewDir.y, viewDir.z, cutoff/180.0f*3.14159265358979f);
  const Color& col = light.getColor();
  copy4(uniforms.color[index], col.r, col.g, col.b, col.a);
  copy4(uniforms.attenuation[index], light.getAttenuation(), light.getRadius(), light.getMobility() == Light::Static ? 1.0f : 0.0f,
    light.hasBakedShadow() ? (float)(light.getShadowMaskChannel()+1) : 0.0f);
}

void DrawContext::setAmbientLight(const SphericalLight& light, const SphericalLight* reflected){
  impl_->reflectedOn = reflected != nullptr;
  if (reflected)
    impl_->reflectedLight = *reflected;
  impl_->ambientLight = light;
  impl_->ambientOn = true;
  impl_->ambientStale = true;
}

void DrawContext::clearAmbientLight(){
  impl_->ambientOn = false;
  impl_->ambientStale = true;
}

bool DrawContext::hasAmbientLight() const{
  return impl_->ambientOn;
}

void DrawContext::setLightProbes(const LightProbeGrid* probes){
  impl_->probes = probes && !probes->isEmpty() ? probes : nullptr;
  impl_->ambientStale = true;
}

const LightProbeGrid* DrawContext::getLightProbes() const{
  return impl_->probes;
}

void DrawContext::setEnvironment(const EnvironmentUniforms& environment){
  impl_->environmentData = environment;
  impl_->environmentDirty = true;
}

void DrawContext::clearEnvironment(){
  setEnvironment(EnvironmentUniforms());
}

const EnvironmentUniforms& DrawContext::getEnvironment() const{
  return impl_->environmentData;
}

bool DrawContext::bindEnvironment(){
  Impl& d = *impl_;
  return d.bind(SLOT_ENVIRONMENT, &d.environmentData, sizeof(d.environmentData), d.environmentDirty, d.environmentBound);
}

void DrawContext::setShadows(const ShadowData& shadows){
  impl_->shadows = shadows;
  impl_->shadowsOn = shadows.atlas && shadows.sampler && shadows.atlasSize > 0;
  impl_->lightsDirty = true;
}

void DrawContext::clearShadows(){
  impl_->shadows = ShadowData();
  impl_->shadowsOn = false;
  impl_->lightsDirty = true;
}

bool DrawContext::hasShadows() const{
  return impl_->shadowsOn;
}

const ShadowData& DrawContext::getShadows() const{
  return impl_->shadows;
}

void DrawContext::setLightmap(Texture* lightmap, const Vec2f& scale, const Vec2f& offset){
  impl_->lightmap = lightmap;
  copy4(impl_->lightmapTransform, scale.x, scale.y, offset.x, offset.y);
}

void DrawContext::clearLightmap(){
  setLightmap(nullptr);
}

Texture* DrawContext::getLightmap() const{
  return impl_->lightmap;
}

void DrawContext::setShadowMask(Texture* mask){
  impl_->shadowMask = mask;
}

Texture* DrawContext::getShadowMask() const{
  return impl_->shadowMask;
}

void DrawContext::setLeaveOutBakedCasters(bool leaveOut){
  impl_->leaveOutBakedCasters = leaveOut;
}

bool DrawContext::isLeavingOutBakedCasters() const{
  return impl_->leaveOutBakedCasters;
}

void DrawContext::setLightingView(LightingView view){
  if (impl_->lightingView == view)
    return;
  impl_->lightingView = view;
  impl_->ambientStale = true;
}

DrawContext::LightingView DrawContext::getLightingView() const{
  return impl_->lightingView;
}

void DrawContext::bindShadowMap(){
  Impl& d = *impl_;
  if (d.shadowsOn){
    d.device.setTexture(SLOT_SHADOW_MAP, d.shadows.atlas, d.shadows.sampler);
    return;
  }
  if (!d.noShadowTexture){
    TextureDesc desc;
    desc.width = desc.height = 1;
    desc.format = Format::Depth24;
    d.noShadowTexture = d.device.createTexture(desc);
    SamplerDesc sampler;
    sampler.compare = true;
    sampler.addressU = sampler.addressV = AddressMode::ClampToEdge;
    d.noShadowSampler = d.device.createSampler(sampler);
  }
  if (d.noShadowTexture && d.noShadowSampler)
    d.device.setTexture(SLOT_SHADOW_MAP, d.noShadowTexture.get(), d.noShadowSampler.get());
}

void DrawContext::setDrawingShadows(bool drawing){
  impl_->drawingShadows = drawing;
}

bool DrawContext::isDrawingShadows() const{
  return impl_->drawingShadows;
}

void DrawContext::setShadowUniforms(ShadowUniforms& uniforms, const std::vector<const LightShadow*>& lights,
  const ShadowData& data, const Matrix& view){
  uniforms = ShadowUniforms();
  float size = (float)(data.atlasSize > 0 ? data.atlasSize : 1);
  uniforms.atlas[0] = 1.0f/size;
  uniforms.atlas[1] = (float)data.filter;
  uniforms.viewToWorld = view.inverse();
  int next = 0;
  for (int i = 0; i < (int)lights.size() && i < MAX_LIGHTS; ++i){
    const LightShadow* shadow = lights[i];
    uniforms.light[i][0] = -1;
    if (!shadow || shadow->viewCount <= 0 || next+shadow->viewCount > MAX_SHADOW_VIEWS ||
      shadow->firstView+shadow->viewCount > (int)data.views.size())
      continue;
    uniforms.light[i][0] = next;
    uniforms.light[i][1] = shadow->viewCount;
    uniforms.light[i][2] = (int)shadow->kind;
    uniforms.params[i][0] = shadow->bias;
    uniforms.params[i][1] = shadow->normalOffset;
    for (int s = 0; s < 4; ++s)
      uniforms.splits[i][s] = shadow->splits[s];
    for (int v = 0; v < shadow->viewCount; ++v, ++next){
      const ShadowView& sv = data.views[shadow->firstView+v];
      uniforms.toAtlas[next] = sv.toAtlas*uniforms.viewToWorld;
      copy4(uniforms.texel[next], sv.texelSize, sv.perspective ? 1.0f : 0.0f, 0, 0);
      //half a texel inside, so the filter's bilinear lookups stay in the tile
      copy4(uniforms.rect[next], (sv.tile.x+0.5f)/size, (sv.tile.y+0.5f)/size,
        (sv.tile.x+sv.tile.width-0.5f)/size, (sv.tile.y+sv.tile.height-0.5f)/size);
    }
  }
}

void DrawContext::setLitShader(Shader* shader, Shader* vertexColorShader, Shader* skinnedShader,
  Shader* skinnedVertexColorShader){
  impl_->litShader = shader;
  impl_->litVertexColorShader = vertexColorShader;
  impl_->litSkinnedShader = skinnedShader;
  impl_->litSkinnedVertexColorShader = skinnedVertexColorShader;
}

void DrawContext::setJointMatrices(const Matrix* joints, int count){
  Impl& d = *impl_;
  if (count > MAX_JOINTS)
    count = MAX_JOINTS;
  if (!joints || count < 0)
    count = 0;
  d.jointCount = count;
  if (count == 0)
    return;
  for (int i = 0; i < count; ++i)
    d.joints.joints[i] = joints[i];
  d.jointsDirty = true;
}

int DrawContext::getNumJoints() const{
  return impl_->jointCount;
}

void DrawContext::setTexture(Texture* texture, Sampler* sampler){
  impl_->texture = texture;
  impl_->sampler = sampler;
  impl_->materialDirty = true;
}

Gfx::Texture* DrawContext::getTexture() const{
  return impl_->texture;
}

Gfx::Sampler* DrawContext::getSampler() const{
  return impl_->sampler;
}

void DrawContext::setBlend(BlendMode mode){
  impl_->blend = mode;
}

BlendMode DrawContext::getBlend() const{
  return impl_->blend;
}

void DrawContext::setDepth(bool test, bool write, CompareFunc compare){
  impl_->depthTest = test;
  impl_->depthWrite = write;
  impl_->depthCompare = compare;
}

bool DrawContext::getDepthTest() const{
  return impl_->depthTest;
}

bool DrawContext::getDepthWrite() const{
  return impl_->depthWrite;
}

CompareFunc DrawContext::getDepthCompare() const{
  return impl_->depthCompare;
}

void DrawContext::setColorWrite(bool write){
  impl_->colorWrite = write;
}

bool DrawContext::getColorWrite() const{
  return impl_->colorWrite;
}

void DrawContext::setCull(CullMode cull){
  impl_->cull = cull;
}

CullMode DrawContext::getCull() const{
  return impl_->cull;
}

void DrawContext::setFrontFace(FrontFace face){
  impl_->frontFace = face;
}

FrontFace DrawContext::getFrontFace() const{
  return impl_->frontFace;
}

Shader* DrawContext::getShader(BuiltinShader shader){
  //the replacements of the skinned variants, or else of the unskinned ones
  if (impl_->litShader){
    bool vertexColor = shader == BuiltinShader::LitVertexColorSkinned || shader == BuiltinShader::PbrVertexColorSkinned;
    if (shader == BuiltinShader::LitSkinned || shader == BuiltinShader::PbrSkinned || vertexColor){
      Impl& d = *impl_;
      if (d.litSkinnedShader)
        return vertexColor && d.litSkinnedVertexColorShader ? d.litSkinnedVertexColorShader : d.litSkinnedShader;
      shader = vertexColor ? BuiltinShader::LitVertexColor : BuiltinShader::Lit;
    }
  }
  //the replacements draw without the lightmap
  if (impl_->litShader){
    if (shader == BuiltinShader::LitLightmap)
      shader = BuiltinShader::Lit;
    else if (shader == BuiltinShader::PbrLightmap)
      shader = BuiltinShader::Pbr;
    else if (shader == BuiltinShader::LitVertexColorLightmap)
      shader = BuiltinShader::LitVertexColor;
    else if (shader == BuiltinShader::PbrVertexColorLightmap)
      shader = BuiltinShader::PbrVertexColor;
  }
  if (shader == BuiltinShader::Lit && impl_->litShader)
    return impl_->litShader;
  if ((shader == BuiltinShader::LitVertexColor || shader == BuiltinShader::PbrVertexColor) && impl_->litShader)
    return impl_->litVertexColorShader ? impl_->litVertexColorShader : impl_->litShader;
  if (shader == BuiltinShader::Pbr && impl_->litShader)
    return impl_->litShader;
  int idx = (int)shader;
  if (idx < 0 || idx >= BUILTIN_COUNT)
    return nullptr;
  if (!impl_->builtins[idx])
    impl_->builtins[idx] = ShaderLibrary::createBuiltin(impl_->device, shader);
  return impl_->builtins[idx].get();
}

Pipeline* DrawContext::getPipeline(Shader* shader, const VertexLayout& layout, PrimitiveType primitive){
  if (!shader)
    return nullptr;
  Impl& d = *impl_;
  PipelineKey key{shader, layoutKey(layout), primitive, d.blend, d.depthTest, d.depthWrite, d.depthCompare, d.colorWrite, d.cull, d.frontFace};
  auto iter = d.pipelines.find(key);
  if (iter != d.pipelines.end())
    return iter->second.get();

  PipelineDesc desc;
  desc.shader = shader;
  desc.vertexLayout = layout;
  desc.primitive = primitive;
  switch (d.blend){
    case BlendMode::Opaque:
      break;
    case BlendMode::Alpha:
      desc.blend.enabled = true;
      desc.blend.srcColor = desc.blend.srcAlpha = BlendFactor::SrcAlpha;
      desc.blend.dstColor = desc.blend.dstAlpha = BlendFactor::OneMinusSrcAlpha;
      break;
    case BlendMode::Additive:
      desc.blend.enabled = true;
      desc.blend.srcColor = desc.blend.srcAlpha = BlendFactor::SrcAlpha;
      desc.blend.dstColor = desc.blend.dstAlpha = BlendFactor::One;
      break;
    case BlendMode::PremultipliedAlpha:
      desc.blend.enabled = true;
      desc.blend.srcColor = desc.blend.srcAlpha = BlendFactor::One;
      desc.blend.dstColor = desc.blend.dstAlpha = BlendFactor::OneMinusSrcAlpha;
      break;
    case BlendMode::Multiply:
      desc.blend.enabled = true;
      desc.blend.srcColor = desc.blend.srcAlpha = BlendFactor::DstColor;
      desc.blend.dstColor = desc.blend.dstAlpha = BlendFactor::Zero;
      break;
  }
  desc.blend.writeMask = d.colorWrite ? COLOR_ALL : 0;
  desc.depth.test = d.depthTest;
  desc.depth.write = d.depthWrite;
  desc.depth.compare = d.depthCompare;
  desc.raster.cull = d.cull;
  desc.raster.frontFace = d.frontFace;
  desc.name = "DrawContext " + shader->getName();
  std::unique_ptr<Pipeline> pipeline = d.device.createPipeline(desc);
  //a failed pipeline is cached too, so the error is reported once
  Pipeline* result = pipeline.get();
  d.pipelines[key] = std::move(pipeline);
  return result;
}

void DrawContext::forgetShader(Shader* shader){
  auto& pipelines = impl_->pipelines;
  for (auto iter = pipelines.begin(); iter != pipelines.end();){
    if (iter->first.shader == shader)
      iter = pipelines.erase(iter);
    else
      ++iter;
  }
  if (impl_->litShader == shader)
    impl_->litShader = nullptr;
  if (impl_->litVertexColorShader == shader)
    impl_->litVertexColorShader = nullptr;
  if (impl_->litSkinnedShader == shader)
    impl_->litSkinnedShader = nullptr;
  if (impl_->litSkinnedVertexColorShader == shader)
    impl_->litSkinnedVertexColorShader = nullptr;
}

bool DrawContext::prepare(Shader* shader, const VertexLayout& layout, PrimitiveType primitive){
  TR_USE(CGE_DrawContext);
  Impl& d = *impl_;
  if (!d.device.isInPass()){
    TR_ERROR("prepare: not in a pass");
    return false;
  }
  Pipeline* pipeline = getPipeline(shader, layout, primitive);
  if (!pipeline)
    return false;
  d.device.setPipeline(pipeline);

  if (!d.bind(SLOT_FRAME, &d.frame, sizeof(d.frame), d.frameDirty, d.frameBound))
    return false;

  DrawUniforms draw;
  draw.model = d.model.top();
  copy4(draw.color, d.color.r, d.color.g, d.color.b, d.color.a);
  draw.normalMatrix = (d.frame.view*draw.model).inverse().transpose();
  memcpy(draw.lightmap, d.lightmapTransform, sizeof(draw.lightmap));
  if (!d.stream.bind(SLOT_DRAW, draw))
    return false;

  d.material.flags[0] = d.texture ? 1 : 0;
  int materialBits = 0;
  for (int i = 0; i < MATERIAL_TEXTURES; ++i){
    if (d.materialTextures[i])
      materialBits |= 1 << i;
  }
  d.material.flags[1] = materialBits;
  if (!d.bind(SLOT_MATERIAL, &d.material, sizeof(d.material), d.materialDirty, d.materialBound))
    return false;
  if (d.chooseLights())
    d.lightsDirty = true;
  if (d.lightsDirty){
    d.updateLightData();
    d.shadowsDirty = true;
  }
  if (!d.bind(SLOT_LIGHTS, &d.lightData, sizeof(d.lightData), d.lightsDirty, d.lightsBound))
    return false;
  if (!d.bind(SLOT_SHADOWS, &d.shadowData, sizeof(d.shadowData), d.shadowsDirty, d.shadowsBound))
    return false;
  bindShadowMap();
  d.updateAmbient();
  if (!d.bind(SLOT_AMBIENT, &d.ambientData, sizeof(d.ambientData), d.ambientDirty, d.ambientBound))
    return false;
  if (!bindEnvironment())
    return false;
  //a skinned shader reads the whole block; the matrices past jointCount are left as they were
  if (d.jointCount > 0 && !d.bind(SLOT_SKIN, &d.joints, sizeof(d.joints), d.jointsDirty, d.jointsBound))
    return false;

  //the metallic-roughness shaders sample all their slots
  bool pbr = false;
  for (BuiltinShader builtin : {BuiltinShader::Pbr, BuiltinShader::PbrVertexColor, BuiltinShader::PbrSkinned,
    BuiltinShader::PbrVertexColorSkinned, BuiltinShader::PbrLightmap, BuiltinShader::PbrVertexColorLightmap}){
    if (shader && shader == d.builtins[(int)builtin].get())
      pbr = true;
  }
  if ((pbr || d.lightmap) && !d.whiteTexture){
    TextureDesc desc;
    desc.width = desc.height = 1;
    const uint8_t white[4] = {255, 255, 255, 255};
    d.whiteTexture = d.device.createTexture(desc, white);
  }
  if (d.lightmap){
    if (!d.lightmapSampler){
      SamplerDesc desc;
      desc.mipFilter = MipFilter::Linear;
      desc.addressU = desc.addressV = AddressMode::ClampToEdge;
      d.lightmapSampler = d.device.createSampler(desc);
    }
    d.device.setTexture(SLOT_LIGHTMAP, d.lightmap, d.lightmapSampler.get());
    //without a mask no baked shadow: white
    Texture* mask = d.shadowMask ? d.shadowMask : d.whiteTexture.get();
    if (mask)
      d.device.setTexture(SLOT_SHADOW_MASK, mask, d.lightmapSampler.get());
  }
  if (d.texture || pbr){
    Sampler* sampler = d.sampler;
    if (!sampler){
      if (!d.defaultSampler){
        SamplerDesc desc;
        desc.mipFilter = MipFilter::Linear;
        d.defaultSampler = d.device.createSampler(desc);
      }
      sampler = d.defaultSampler.get();
    }
    if (d.texture)
      d.device.setTexture(SLOT_TEXTURE, d.texture, sampler);
    else if (d.whiteTexture)
      d.device.setTexture(SLOT_TEXTURE, d.whiteTexture.get(), sampler);
    if (pbr){
      for (int i = 0; i < MATERIAL_TEXTURES; ++i){
        Texture* texture = d.materialTextures[i] ? d.materialTextures[i] : d.whiteTexture.get();
        if (texture)
          d.device.setTexture(MATERIAL_SLOTS[i], texture, sampler);
      }
    }
  }
  return true;
}

bool DrawContext::prepare(BuiltinShader shader, const VertexLayout& layout, PrimitiveType primitive){
  return prepare(getShader(shader), layout, primitive);
}

void DrawContext::draw(BuiltinShader shader, Buffer* vertices, const VertexLayout& layout, PrimitiveType primitive,
  int vertexCount, int firstVertex){
  if (!vertices || !prepare(shader, layout, primitive))
    return;
  impl_->device.setVertexBuffer(0, vertices);
  impl_->device.draw(vertexCount, 1, firstVertex);
}

void DrawContext::drawIndexed(BuiltinShader shader, Buffer* vertices, const VertexLayout& layout, Buffer* indices,
  IndexType indexType, PrimitiveType primitive, int indexCount, int firstIndex){
  if (!vertices || !indices || !prepare(shader, layout, primitive))
    return;
  impl_->device.setVertexBuffer(0, vertices);
  impl_->device.setIndexBuffer(indices, indexType);
  impl_->device.drawIndexed(indexCount, 1, firstIndex);
}
