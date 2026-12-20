#ifndef CGE_SHADOWS_H
#define CGE_SHADOWS_H

#include <cge_export.h>

#include <vector>

#include "gfxtypes.h"
#include "../math/matrix.h"
#include "../math/vector.h"

namespace CGE{

class Light;

namespace Gfx{
class Sampler;
class Texture;
}

// The planning of real-time shadows without a render device: which lights
// cast shadows this frame, where their shadow maps go in the shared atlas,
// and the views they are drawn from. ShadowMaps (renderpass/ShadowMaps.h)
// draws them and gives them to the DrawContext.

//! the settings of the shadow maps
struct ShadowSettings{
  //! the width and height of the shared depth texture, in texels (a power of two)
  int atlasSize = 4096;
  //! a cascade's tile of a directional light, in texels
  int directionalSize = 1024;
  //! the cascades of a directional light (1 to 4), each covering a part of the view's depth
  int cascades = 3;
  //! how far in front of the camera directional lights' shadows reach; also
  //! how far from the camera spot and point lights are taken (with their radius)
  float distance = 50;
  //! where the cascades split: 0 evenly over the distance, 1 logarithmically (finer near the camera)
  float splitLambda = 0.75f;
  //! how far behind a cascade, towards the light, casters are still drawn
  float casterDistance = 100;
  //! a spot light's tile, in texels
  int spotSize = 1024;
  //! a point light's six tiles (one per cube face), in texels
  int pointSize = 512;
  //! the smallest tile: when the atlas is full, a light's tiles are halved down to this, then it casts none
  int minSize = 128;
  //! the most lights that cast shadows at once
  int maxLights = 8;
  //! percentage-closer filtering: the shadow lookups per axis (1 to 4), each blending 2x2 texels
  int filter = 2;
  //! spot lights with a wider cone (the angle from the axis, in degrees) get a point light's six tiles
  float maxSpotCutoff = 60;
};

//! a view of a light into a tile of the shadow atlas
struct ShadowView{
  //! from world space into the light's view
  Matrix view = Matrix(Matrix::Identity);
  //! the projection in OpenGL's clip space (RenderDevice::adjustProjection for the device's)
  Matrix projection = Matrix(Matrix::Identity);
  //! from world space to the atlas: x, y its texture coordinates, z the depth (0 to 1) stored there
  Matrix toAtlas = Matrix(Matrix::Identity);
  //! the tile in the atlas, in texels from its bottom left corner
  Gfx::Rect tile;
  //! the size of a texel in the world; for perspective views at the distance 1 from the light
  float texelSize = 0;
  bool perspective = false;
};

//! a light's shadow: its views in ShadowData::views
struct LightShadow{
  enum Kind{
    //! one perspective view (a spot light)
    Single,
    //! a directional light's cascades, nearest first
    Cascades,
    //! six perspective views, +x, -x, +y, -y, +z, -z (a point light, or a wide spot light)
    Cube,
  };
  //! the light the shadow is of; lit draws find it by this pointer
  const Light* light = nullptr;
  Kind kind = Single;
  int firstView = 0;
  int viewCount = 0;
  //! Cascades: the distance in front of the camera (view-space -z) at which each cascade ends
  float splits[4] = {0, 0, 0, 0};
  //! the light's shadow bias and normal offset, in texels
  float bias = 0;
  float normalOffset = 0;
};

//! the shadows of a frame, for the lit draws (DrawContext::setShadows)
struct CGE_API ShadowData{
  //! the depth texture and a comparing sampler (SamplerDesc::compare)
  Gfx::Texture* atlas = nullptr;
  Gfx::Sampler* sampler = nullptr;
  int atlasSize = 0;
  //! ShadowSettings::filter
  int filter = 2;
  std::vector<ShadowView> views;
  std::vector<LightShadow> lights;
  //! the shadow of a light, nullptr if it has none
  const LightShadow* find(const Light* light) const;
};

//! square tiles of power-of-two sizes in a square atlas (a quadtree of free blocks)
class CGE_API ShadowAtlas{
public:
  //! size: a power of two
  explicit ShadowAtlas(int size = 4096);
  int getSize() const {return size_;}
  //! frees all tiles
  void clear();
  //! tiles of the sizes (rounded down to powers of two, at most the atlas'), all of them or none
  /*! False if they don't all fit; then nothing is taken. */
  bool allocate(const std::vector<int>& sizes, std::vector<Gfx::Rect>& tiles);
private:
  bool allocateOne(int size, Gfx::Rect& tile);
  int size_;
  //! the free blocks by level: level l has blocks of size_ >> l
  std::vector<std::vector<Gfx::Rect>> free_;
};

//! the distances in front of the camera where count cascades between nearDist and farDist end
/*! lambda blends even splits (0) with logarithmic ones (1). The last one is farDist. */
CGE_API std::vector<float> cascadeSplits(float nearDist, float farDist, int count, float lambda);

//! an orthographic view along a directional light around a slice of the camera's view
/*! cameraView: from world to the camera's view; fovy in degrees; the slice
    lies between sliceNear and sliceFar in front of the camera. The view
    covers the slice's bounding sphere, which doesn't change when the camera
    turns, and its centre moves in whole texels, so shadows don't shimmer.
    toLight: the direction towards the light. Casters up to casterDistance
    behind the sphere are in the view's depth range. toAtlas isn't set. */
CGE_API ShadowView fitCascade(const Matrix& cameraView, float fovy, float aspect, float sliceNear, float sliceFar,
  const Vec3f& toLight, int tileSize, float casterDistance);

//! how far a point or spot light's shadow map reaches: its radius; without one, where its falloff drops below 1/256; else fallback
CGE_API float shadowRange(const Light& light, float fallback);

//! the perspective view of a spot light, widened a little for the filter at its edges; toAtlas isn't set
CGE_API ShadowView spotShadowView(const Light& light, float range, int tileSize, int filter);

//! the six views of a light at position (+x, -x, +y, -y, +z, -z), widened a little for the filter at their edges; toAtlas isn't set
CGE_API void cubeShadowViews(const Vec3f& position, float range, int tileSize, int filter, std::vector<ShadowView>& views);

//! the world-to-atlas matrix of a view drawn into its tile
/*! The same for clip spaces with depth from -1 or 0 and y up or down. */
CGE_API Matrix shadowAtlasMatrix(const ShadowView& view, int atlasSize);

//! the lights (at most max) that cast shadows and reach the sphere most (Light::reach), most first; equal ones in their order
CGE_API std::vector<int> chooseShadowLights(const std::vector<Light*>& lights, const Vec3f& center, float radius, int max);

//! the shadows of a frame: the lights that cast, their tiles and views
/*! cameraView, fovy (degrees), aspect, nearDist and farDist: the camera's
    view. Lights are taken by chooseShadowLights around the camera, within
    settings.distance; each gets its kind's tile size, halved down to
    settings.minSize while the atlas is full, or no shadow. Fills
    out.views and out.lights (with the views' toAtlas), out.atlasSize and
    out.filter; out.atlas and out.sampler are left as they are. */
CGE_API void planShadows(const std::vector<Light*>& lights, const Matrix& cameraView, float fovy, float aspect,
  float nearDist, float farDist, const ShadowSettings& settings, ShadowAtlas& atlas, ShadowData& out);

}

#endif
