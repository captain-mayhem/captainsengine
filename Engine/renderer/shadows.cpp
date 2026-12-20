#include "shadows.h"

#include <algorithm>
#include <cmath>

#include "light.h"

using namespace CGE;

namespace{

const float kPi = 3.14159265358979f;

Vec3f transformPoint(const Matrix& m, const Vec3f& p){
  Vec4f r = m*Vec4f(p.x, p.y, p.z, 1);
  return Vec3f(r.x, r.y, r.z);
}

//! a view from eye looking along forward, as Camera's
Matrix lookAlong(const Vec3f& eye, const Vec3f& forward){
  Vec3f f = forward.normalized();
  //an up that isn't along the view
  Vec3f up = std::fabs(f.y) < 0.99f ? Vec3f(0, 1, 0) : Vec3f(0, 0, 1);
  Vec3f side = f.cross(up).normalized();
  up = side.cross(f);
  return Matrix(side, up, f*-1, Vec3f())*Matrix(Matrix::Translation, eye*-1);
}

//! the largest power of two at most size, and at least 1
int floorPowerOfTwo(int size){
  int p = 1;
  while (p*2 <= size)
    p *= 2;
  return p;
}

//! a perspective projection with a square view whose half-angle has the tangent tanHalf
Matrix squarePerspective(float tanHalf, float nearDist, float farDist){
  float t = nearDist*tanHalf;
  return Matrix(Matrix::Perspective, -t, t, -t, t, nearDist, farDist);
}

//! the tangent of a half-angle widened by margin texels on each side of a tile
float widen(float tanHalf, int tileSize, int filter){
  //the filter reaches filter/2 texels and the bilinear lookup one more
  float margin = (float)(std::max(filter, 1)/2 + 1);
  return tanHalf*(1.0f + 2.0f*margin/(float)std::max(tileSize, 1));
}

}

const LightShadow* ShadowData::find(const Light* light) const{
  for (const LightShadow& shadow : lights){
    if (shadow.light == light)
      return &shadow;
  }
  return nullptr;
}

ShadowAtlas::ShadowAtlas(int size) : size_(floorPowerOfTwo(std::max(size, 1))){
  clear();
}

void ShadowAtlas::clear(){
  free_.clear();
  free_.resize(1);
  Gfx::Rect all;
  all.width = all.height = size_;
  free_[0].push_back(all);
}

bool ShadowAtlas::allocateOne(int size, Gfx::Rect& tile){
  size = floorPowerOfTwo(std::min(std::max(size, 1), size_));
  int level = 0;
  while ((size_ >> level) > size)
    ++level;
  //the smallest free block that holds it
  int from = level;
  while (from >= 0 && (from >= (int)free_.size() || free_[from].empty()))
    --from;
  if (from < 0)
    return false;
  if ((int)free_.size() <= level)
    free_.resize(level+1);
  Gfx::Rect block = free_[from].back();
  free_[from].pop_back();
  //split it down: the first quarter goes on, the other three are free
  for (int l = from; l < level; ++l){
    int half = block.width/2;
    std::vector<Gfx::Rect>& next = free_[l+1];
    Gfx::Rect quarter = block;
    quarter.width = quarter.height = half;
    for (int i = 3; i >= 1; --i){
      Gfx::Rect q = quarter;
      q.x += (i & 1) ? half : 0;
      q.y += (i & 2) ? half : 0;
      next.push_back(q);
    }
    block = quarter;
  }
  tile = block;
  return true;
}

bool ShadowAtlas::allocate(const std::vector<int>& sizes, std::vector<Gfx::Rect>& tiles){
  std::vector<std::vector<Gfx::Rect>> saved = free_;
  std::vector<Gfx::Rect> taken;
  for (int size : sizes){
    Gfx::Rect tile;
    if (!allocateOne(size, tile)){
      free_ = saved;
      return false;
    }
    taken.push_back(tile);
  }
  tiles = taken;
  return true;
}

std::vector<float> CGE::cascadeSplits(float nearDist, float farDist, int count, float lambda){
  std::vector<float> splits;
  count = std::max(count, 1);
  nearDist = std::max(nearDist, 1e-4f);
  farDist = std::max(farDist, nearDist);
  for (int i = 1; i <= count; ++i){
    float f = (float)i/(float)count;
    float logSplit = nearDist*std::pow(farDist/nearDist, f);
    float evenSplit = nearDist + (farDist - nearDist)*f;
    splits.push_back(lambda*logSplit + (1.0f - lambda)*evenSplit);
  }
  splits.back() = farDist;
  return splits;
}

ShadowView CGE::fitCascade(const Matrix& cameraView, float fovy, float aspect, float sliceNear, float sliceFar,
  const Vec3f& toLight, int tileSize, float casterDistance){
  //the slice's bounding sphere: its centre is on the view's axis, so it
  //stays when the camera turns
  float tanY = std::tan(fovy*kPi/360.0f);
  float tanX = tanY*aspect;
  float diagonal2 = tanX*tanX + tanY*tanY;
  //the centre c on the axis that is as far from the near as from the far corners
  float c = 0.5f*(sliceNear + sliceFar)*(1.0f + diagonal2);
  c = std::min(c, sliceFar);
  float farRadius2 = (sliceFar - c)*(sliceFar - c) + sliceFar*sliceFar*diagonal2;
  float nearRadius2 = (c - sliceNear)*(c - sliceNear) + sliceNear*sliceNear*diagonal2;
  float radius = std::sqrt(std::max(farRadius2, nearRadius2));
  //rounded up, so float noise doesn't change it from frame to frame
  radius = std::ceil(radius*16.0f)/16.0f;
  Matrix toWorld = cameraView.inverse();
  Vec3f center = transformPoint(toWorld, Vec3f(0, 0, -c));

  ShadowView view;
  view.view = lookAlong(Vec3f(), toLight*-1);
  //the centre in the light's view, moved to whole texels
  float texel = 2.0f*radius/(float)std::max(tileSize, 1);
  Vec3f lc = transformPoint(view.view, center);
  lc.x = std::floor(lc.x/texel)*texel;
  lc.y = std::floor(lc.y/texel)*texel;
  float depth = -lc.z;
  view.projection = Matrix(Matrix::Ortho, lc.x - radius, lc.x + radius, lc.y - radius, lc.y + radius,
    depth - radius - casterDistance, depth + radius);
  view.texelSize = texel;
  view.perspective = false;
  return view;
}

float CGE::shadowRange(const Light& light, float fallback){
  if (light.getRadius() > 0)
    return light.getRadius();
  if (light.getAttenuation() > 0)
    return std::sqrt(255.0f/light.getAttenuation());
  return fallback;
}

ShadowView CGE::spotShadowView(const Light& light, float range, int tileSize, int filter){
  Vec4f p = light.getPosition();
  Vec3f dir = light.getDirection();
  if (dir.length() <= 0)
    dir = Vec3f(0, 0, -1);
  ShadowView view;
  view.view = lookAlong(Vec3f(p.x, p.y, p.z), dir);
  float cutoff = std::min(std::max(light.getCutoff(), 1.0f), 85.0f);
  float tanHalf = widen(std::tan(cutoff*kPi/180.0f), tileSize, filter);
  float nearDist = std::max(range*0.002f, 0.01f);
  view.projection = squarePerspective(tanHalf, nearDist, range);
  view.texelSize = 2.0f*tanHalf/(float)std::max(tileSize, 1);
  view.perspective = true;
  return view;
}

void CGE::cubeShadowViews(const Vec3f& position, float range, int tileSize, int filter, std::vector<ShadowView>& views){
  const Vec3f directions[6] = {Vec3f(1, 0, 0), Vec3f(-1, 0, 0), Vec3f(0, 1, 0), Vec3f(0, -1, 0), Vec3f(0, 0, 1), Vec3f(0, 0, -1)};
  float tanHalf = widen(1.0f, tileSize, filter);
  float nearDist = std::max(range*0.002f, 0.01f);
  for (const Vec3f& dir : directions){
    ShadowView view;
    view.view = lookAlong(position, dir);
    view.projection = squarePerspective(tanHalf, nearDist, range);
    view.texelSize = 2.0f*tanHalf/(float)std::max(tileSize, 1);
    view.perspective = true;
    views.push_back(view);
  }
}

Matrix CGE::shadowAtlasMatrix(const ShadowView& view, int atlasSize){
  //clip space to the tile: x, y and z from -1..1 to 0..1, then into the
  //tile. A device with depth from 0 stores (z+w)/2 (adjustProjection),
  //which is the same; y down there also has the rows from the top.
  float size = (float)std::max(atlasSize, 1);
  Matrix toTile(Matrix::Identity);
  toTile.at(0) = 0.5f*view.tile.width/size;
  toTile.at(5) = 0.5f*view.tile.height/size;
  toTile.at(10) = 0.5f;
  toTile.at(12) = (view.tile.x + 0.5f*view.tile.width)/size;
  toTile.at(13) = (view.tile.y + 0.5f*view.tile.height)/size;
  toTile.at(14) = 0.5f;
  return toTile*view.projection*view.view;
}

std::vector<int> CGE::chooseShadowLights(const std::vector<Light*>& lights, const Vec3f& center, float radius, int max){
  std::vector<std::pair<float, int>> reaches;
  for (int i = 0; i < (int)lights.size(); ++i){
    if (!lights[i] || !lights[i]->getCastShadows())
      continue;
    float r = lights[i]->reach(center, radius);
    if (r > 0)
      reaches.push_back({r, i});
  }
  std::stable_sort(reaches.begin(), reaches.end(), [](const std::pair<float, int>& a, const std::pair<float, int>& b){
    return a.first > b.first;
  });
  std::vector<int> chosen;
  for (int i = 0; i < (int)reaches.size() && i < max; ++i)
    chosen.push_back(reaches[i].second);
  return chosen;
}

void CGE::planShadows(const std::vector<Light*>& lights, const Matrix& cameraView, float fovy, float aspect,
  float nearDist, float farDist, const ShadowSettings& settings, ShadowAtlas& atlas, ShadowData& out){
  out.views.clear();
  out.lights.clear();
  out.atlasSize = atlas.getSize();
  out.filter = std::min(std::max(settings.filter, 1), 4);
  atlas.clear();
  Vec3f cameraPos = transformPoint(cameraView.inverse(), Vec3f());
  std::vector<int> chosen = chooseShadowLights(lights, cameraPos, settings.distance, settings.maxLights);
  float shadowFar = std::min(farDist, settings.distance);
  int cascades = std::min(std::max(settings.cascades, 1), 4);
  for (int index : chosen){
    const Light& light = *lights[index];
    LightShadow shadow;
    shadow.light = &light;
    shadow.bias = light.getShadowBias();
    shadow.normalOffset = light.getShadowNormalOffset();
    int count = 1;
    int size = settings.spotSize;
    if (light.getType() == Light::Directional){
      shadow.kind = LightShadow::Cascades;
      count = cascades;
      size = settings.directionalSize;
    }
    else if (light.getType() == Light::Point || light.getCutoff() > settings.maxSpotCutoff){
      shadow.kind = LightShadow::Cube;
      count = 6;
      size = settings.pointSize;
    }
    std::vector<Gfx::Rect> tiles;
    bool placed = false;
    for (; size >= settings.minSize && size >= 1; size /= 2){
      if (atlas.allocate(std::vector<int>(count, size), tiles)){
        placed = true;
        break;
      }
    }
    if (!placed)
      continue;
    std::vector<ShadowView> views;
    if (shadow.kind == LightShadow::Cascades){
      Vec4f p = light.getPosition();
      Vec3f toLight = Vec3f(p.x, p.y, p.z);
      if (toLight.length() <= 0)
        toLight = Vec3f(0, 1, 0);
      toLight = toLight.normalized();
      std::vector<float> splits = cascadeSplits(nearDist, shadowFar, count, settings.splitLambda);
      float sliceNear = nearDist;
      for (int i = 0; i < count; ++i){
        views.push_back(fitCascade(cameraView, fovy, aspect, sliceNear, splits[i], toLight, tiles[i].width,
          settings.casterDistance));
        shadow.splits[i] = splits[i];
        sliceNear = splits[i];
      }
    }
    else{
      float range = shadowRange(light, settings.distance);
      if (shadow.kind == LightShadow::Single)
        views.push_back(spotShadowView(light, range, tiles[0].width, out.filter));
      else{
        Vec4f p = light.getPosition();
        cubeShadowViews(Vec3f(p.x, p.y, p.z), range, tiles[0].width, out.filter, views);
      }
    }
    shadow.firstView = (int)out.views.size();
    shadow.viewCount = count;
    for (int i = 0; i < count; ++i){
      views[i].tile = tiles[i];
      views[i].toAtlas = shadowAtlasMatrix(views[i], out.atlasSize);
      out.views.push_back(views[i]);
    }
    out.lights.push_back(shadow);
  }
}
