#ifndef CGE_LIGHTBAKER_H
#define CGE_LIGHTBAKER_H

#include <cge_export.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "environment.h"
#include "light.h"
#include "lightprobes.h"
#include "material.h"
#include "../image/image.h"
#include "../math/matrix.h"
#include "../math/vector.h"

namespace CGE{

class Level;
class Mesh;
class Model;

//! how lightmaps are baked (bakeLightmaps, bakeLevel)
struct LightBakeSettings{
  //! the lightmap's texels per world unit
  float texelsPerUnit = 10;
  //! the texels left free around each chart (Mesh::unwrapLightmapCoords) and each mesh's place in an atlas
  int padding = 2;
  //! the largest atlas' width and height; more atlases are made if the meshes don't fit into one
  int maxAtlasSize = 2048;
  //! the rays per texel and light towards points on the light's source (Light::setSourceRadius); 1 for a source of size 0
  int shadowSamples = 16;
  //! the light's bounces off surfaces; 0: the lights' direct light only
  /*! Each bounce gathers at every texel the light from around it: the
      light the surfaces it sees had after the bounce before (their colour
      times their light), what they give off (emissive) and the sky's light
      (sky). So the sky's and emissive surfaces' light comes with the
      first bounce, and has one bounce less than the lights' light. */
  int bounces = 3;
  //! the rays per texel and bounce
  int bounceSamples = 64;
  //! the sky's light where a bounce's ray leaves the scene (linear, as the lightmaps hold it); black by default
  Vec3f sky = Vec3f(0, 0, 0);
  //! more light of the sky, by direction (Scene::getSkyMap); nullptr for none
  std::shared_ptr<const SkyMap> skyMap;
  //! bakeLevel takes the level's sky light and its environment's sky (Level::setSkyLight, setEnvironment) in place of sky and skyMap
  bool levelSky = true;
  //! the passes of the edge-aware filter over each bounce's light (each reaches twice as far as the one before: 2, 6, 14, 30 texels); 0: none
  int denoise = 3;
  //! the distance between the light probes in world units, about (the grid fits the instances' extents); 0: no probes
  float probeSpacing = 1;
  //! the rays per light probe
  int probeSamples = 256;
  //! the most light probes: the spacing grows until there are at most as many
  int maxProbes = 32768;
  //! the random numbers' seed: the same seed gives the same lightmaps
  unsigned seed = 1;
  //! the threads that bake; 0: as many as the machine has cores
  int threads = 0;
};

//! a mesh placed in the world for the baker
struct LightBakeInstance{
  //! must outlive the bake; read only (its normals may be worked out)
  Mesh* mesh = nullptr;
  //! from the mesh's space to the world
  Matrix world = Matrix(Matrix::Identity);
  //! by the mesh's material index (Model::getMaterial); a missing one is opaque
  std::vector<const Material*> materials;
  //! whether it gets a place in the lightmaps (it needs lightmap coordinates); false: it only casts shadows
  bool receives = true;
};

//! the mixed lights' shadows that a texel of a shadow mask holds: one per channel (red, green, blue, alpha)
const int SHADOW_MASK_CHANNELS = 4;

//! what bakeLightmaps makes
struct LightBakeResult{
  //! an instance's place in the atlases (Model::setLightmap)
  struct Place{
    //! -1: none (it doesn't receive, or has no lightmap coordinates)
    int atlas = -1;
    Vec2f scale = Vec2f(1, 1);
    Vec2f offset = Vec2f(0, 0);
  };
  //! by the instances' order
  std::vector<Place> places;
  //! the atlases' sizes
  std::vector<int> widths, heights;
  //! each atlas' light, linear, row by row from the top (as encodeRgbmImage takes it)
  std::vector<std::vector<Vec3f>> light;
  //! per atlas and texel: 1 where a triangle covers the texel but it is inside other geometry (its light is its neighbours')
  std::vector<std::vector<uint8_t>> inside;
  //! the texels the instances' triangles cover
  long long texels = 0;
  //! the atlases in RGBM (encodeRgbmImage)
  std::vector<std::unique_ptr<Image>> images;
  //! by the lights' order: the shadow masks' channel of a mixed light (Light::Mixed), -1 for none
  /*! Mixed lights that reach each other get different channels; one that
      finds none free (more than SHADOW_MASK_CHANNELS overlap) gets none. */
  std::vector<int> shadowMaskChannels;
  //! per atlas: how much of each channel's light reaches each texel (0 to 1), four in a row per texel; empty without mixed lights
  std::vector<std::vector<float>> shadowMasks;
  //! the shadow masks as RGBA images (0 to 255 per channel; channels without a light are 255), as the atlases; empty without mixed lights
  std::vector<std::unique_ptr<Image>> shadowMaskImages;
  //! the light probes (LightBakeSettings::probeSpacing); empty without
  LightProbeGrid probes;
  //! the probes inside geometry, which have their neighbours' light
  int insideProbes = 0;
  //! what was left out or taken as it is, and why (e.g. a mask texture that can't be read)
  std::vector<std::string> warnings;
};

//! called now and then while baking with how much is done (0 to 1) and what is being done; false cancels the bake
using LightBakeProgress = std::function<bool(float done, const std::string& what)>;

//! bakes the light of lights, its bounces, emissive surfaces and the sky into lightmaps for instances
/*! Every light given is baked (the level's part takes its static and mixed ones): a
    light's colour (sRGB, made linear) times the cosine to the surface,
    the falloff (Light::falloff), a spot light's cone and the share of the
    rays to points on the light's source (its source radius) that nothing
    blocks; a double-sided material's surface on the side that faces the
    light. Then the bounces (LightBakeSettings::bounces): rays from each
    texel (cosine-weighted, around its normal) take the light of what they
    hit: its lightmap's light of the bounce before, or, for a surface
    without a place in the lightmaps, its direct light; times its diffuse
    colour (the material's diffuse colour, texture and the vertices'
    colours, made linear, without a metal's share: the metalness times the
    metallic-roughness texture's blue channel), plus its emissive light
    (colour, strength and texture). A ray that hits the back of a surface
    that isn't double-sided brings no light; one that hits nothing brings
    the sky's. A missing material is white. Each bounce's light is
    filtered (LightBakeSettings::denoise) by texels that are near in the
    world and face the same way. All instances block light from both sides; a material with an
    alpha mask (or blended) lets light through where its base texture's
    alpha is below the cutoff (0.5 for a blended one). Each receiving
    instance gets a square in an atlas as large as its mesh's surface
    takes at texelsPerUnit. Texels inside other geometry (a ray along the
    surface within a texel, or straight off it, meets a back face that
    isn't double-sided) and those no triangle covers take the light of
    the texels next to them. Light probes (LightBakeSettings::probeSpacing)
    in a grid within the instances' extents (where they are flat, a layer
    on each side) take the same light from all directions: the lights' and
    with bounces what their rays bring, as a texel's of the last bounce. A
    probe that sees the backs of surfaces that aren't double-sided in more
    than a quarter of the directions is inside geometry and takes its
    neighbours' light.

    Mixed lights (Light::Mixed) are drawn in real time, so their direct
    light isn't in the lightmaps or the probes, only their bounces. Their
    shadows are: each gets a channel of the shadow masks
    (shadowMaskChannels), which holds the share of the rays to its source
    that nothing blocks (as for a light's direct light, without the
    cosine and the falloff), and the probes' occlusion the same share at
    the probes. The other lights given (static or movable) are baked as
    static ones. False (with the reason) if cancelled, or if nothing
    receives light. */
CGE_API bool bakeLightmaps(const std::vector<LightBakeInstance>& instances, const std::vector<const Light*>& lights,
  const LightBakeSettings& settings, LightBakeResult& result, const LightBakeProgress& progress = LightBakeProgress(),
  std::string* error = nullptr);

//! what bakeLevel did
struct LevelBakeReport{
  //! the lightmap files written
  std::vector<std::string> files;
  //! the shadow mask files written, one per lightmap; empty without mixed lights in them
  std::vector<std::string> shadowMaskFiles;
  //! the mixed lights, and of them those that got a channel of the shadow masks
  int mixedLights = 0;
  int maskedLights = 0;
  //! the light probes' file; empty if there are none
  std::string probesFile;
  int probes = 0;
  //! of them the ones inside geometry (LightBakeResult::insideProbes)
  int insideProbes = 0;
  //! the model files that were given lightmap coordinates and written again
  std::vector<std::string> rewritten;
  //! meshes baked and static lights used
  int meshes = 0;
  int lights = 0;
  //! the texels the meshes cover, and of them the ones inside other geometry (LightBakeResult::inside)
  long long texels = 0;
  long long insideTexels = 0;
  //! what was left out, and why
  std::vector<std::string> warnings;
};

//! a level's bake between its steps (prepareLevelBake, runLevelBake, finishLevelBake)
/*! It keeps copies of what the bake reads of the level (the materials with
    their images, the lights), so the run can go on in another thread while
    the level is drawn; only the meshes are the level's, and they must
    stay as they are until the run is done. */
struct LevelBake{
  LevelBake() = default;
  LevelBake(const LevelBake&) = delete;
  LevelBake& operator=(const LevelBake&) = delete;
  std::string prefix;
  LightBakeSettings settings;
  //! the static Model nodes baked, by the instances' order
  std::vector<Model*> models;
  std::vector<LightBakeInstance> instances;
  //! copies of the level's static and mixed lights, and the level's lights they are of
  std::vector<std::unique_ptr<Light>> lights;
  std::vector<Light*> levelLights;
  std::vector<std::unique_ptr<Material>> materials;
  LightBakeResult result;
  LevelBakeReport report;
};

//! bakes a level's lightmaps: its static model copies, lit by its static and mixed lights, their emissive materials and its sky light (bakeLightmaps)
/*! Static copies are the level's model copies that are static, with all
    nodes above (SceneNode::setStatic); others neither receive nor block
    light, nor do skinned meshes. Meshes of glTF files (.gltf, .glb)
    without lightmap coordinates get them (Mesh::unwrapLightmapCoords),
    and their files are written again (as loaded, with the coordinates;
    images from files stay references), unless the file would lose
    something: what reading it left out (e.g. morph targets, a missing
    image) or what the glTF writer would leave out (a warning each, and
    the file stays as it is). Meshes that get no coordinates only block
    light. The atlases are written as prefix_lightmap0.png, ... in the file
    system and set (Level::setLightmaps, Level::setLightmap); with mixed
    lights the shadow masks as prefix_shadowmask0.png, ...
    (Level::setShadowMasks) and each mixed light's channel
    (Light::setShadowMaskChannel; -1 for the level's other lights); the
    light probes as prefix_probes.bin (Level::setLightProbes; without
    probes, the level has none afterwards); the level itself isn't saved.
    False (with the reason) if cancelled, if nothing can be baked, or if a
    file can't be written. The same as prepareLevelBake, runLevelBake and
    finishLevelBake in a row. */
CGE_API bool bakeLevel(Level& level, const std::string& prefix, const LightBakeSettings& settings,
  LevelBakeReport& report, const LightBakeProgress& progress = LightBakeProgress(), std::string* error = nullptr);
//! bakeLevel's first step, in the thread the level is used in: the model files given lightmap coordinates, what the bake reads copied
CGE_API bool prepareLevelBake(Level& level, const std::string& prefix, const LightBakeSettings& settings, LevelBake& bake,
  const LightBakeProgress& progress = LightBakeProgress(), std::string* error = nullptr);
//! bakeLevel's second step, in any thread: the bake (bakeLightmaps); the level's meshes must stay as they are meanwhile
CGE_API bool runLevelBake(LevelBake& bake, const LightBakeProgress& progress = LightBakeProgress(), std::string* error = nullptr);
//! bakeLevel's last step, in the level's thread: the files written and set in the level; bake.report says what was done
CGE_API bool finishLevelBake(Level& level, LevelBake& bake, std::string* error = nullptr);

}

#endif
