#ifndef CGE_LIGHT_H
#define CGE_LIGHT_H

#include <cge_export.h>

#include <vector>

#include "../math/vector.h"
#include "material.h"

namespace CGE{

//! A directional, point or spot light
/*! Point and spot lights fall off with the distance d as 1/(1 + a d^2), a
    the attenuation; with a radius r, that is also windowed to zero at the
    radius by saturate(1 - (d/r)^4)^2, as Unreal's lights do (a radius of 0:
    no window, the light reaches everywhere). */
class CGE_API Light{
public:
  enum Type{
    Directional,
    Point,
    Spot
  };
  //! whether the light is baked into lightmaps (renderer/lightmap.h)
  enum Mobility{
    //! drawn in real time only (the default)
    Movable,
    //! its bounced light is baked, its shadows of what doesn't move too (setShadowMaskChannel); its direct light is drawn in real time everywhere
    Mixed,
    //! baked: lightmapped surfaces take only its specular light in real time, the rest from the lightmap
    Static
  };
  Light(Type t, const Vec3f val);
  Light(const Vec3f& pos, const Vec3f& dir, float cutoff);
  ~Light();
  Type getType() const {return mType;}
  void setPosition(Vec4f const& pos) { mPosition = pos; }
  const Vec4f& getPosition() const { return mPosition; }
  void setDirection(Vec3f const& dir) { mSpotDirection = dir; }
  const Vec3f& getDirection() const { return mSpotDirection; }
  void setCutoff(float cutoff) { mSpotCutoff = cutoff; }
  float getCutoff() const { return mSpotCutoff; }
  void setAttenuation(float att) { mAttenuation = att; }
  float getAttenuation() const { return mAttenuation; }
  //! the distance where a point or spot light ends (its falloff windowed to zero); 0 for none
  void setRadius(float radius) { mRadius = radius > 0 ? radius : 0; }
  float getRadius() const { return mRadius; }
  void setColor(Color const& col) { mColor = col; }
  Color const& getColor() const { return mColor; }
  //! whether the light casts shadows (ShadowMaps); off by default
  void setCastShadows(bool cast) { mCastShadows = cast; }
  bool getCastShadows() const { return mCastShadows; }
  //! whether the light is in the lightmaps; Movable by default
  void setMobility(Mobility mobility) { mMobility = mobility; }
  Mobility getMobility() const { return mMobility; }
  //! a mixed light's channel of the level's shadow masks (0 to 3), which hold its shadows of what doesn't move; -1: none
  /*! Set by the bake (bakeLevel). Drawn with one, a lightmapped surface
      takes the light's shadow from its shadow mask and a model that isn't
      lightmapped from the light probes' occlusion, and the real-time
      shadow map only has what isn't baked (ShadowMaps). */
  void setShadowMaskChannel(int channel) { mShadowMaskChannel = channel >= 0 && channel < 4 ? channel : -1; }
  int getShadowMaskChannel() const { return mShadowMaskChannel; }
  //! whether the light's baked shadow is in the shadow masks: a mixed light with a channel
  bool hasBakedShadow() const { return mMobility == Mixed && mShadowMaskChannel >= 0; }
  //! the size of the light's source, for the lightmaps' soft shadows
  /*! A point or spot light's bulb radius, in world units; a directional
      light's angular radius, in degrees (the sun's, kDefaultSunRadius, by
      default). 0: hard shadows. */
  void setSourceRadius(float radius) { mSourceRadius = radius > 0 ? radius : 0; }
  float getSourceRadius() const { return mSourceRadius; }
  //! the sun's angular radius in degrees, a directional light's default source radius
  static constexpr float kDefaultSunRadius = 0.27f;
  //! the default source radius of a light of that type
  static float defaultSourceRadius(Type type) { return type == Directional ? kDefaultSunRadius : 0.0f; }
  //! how far a surface's point is moved towards the light before its shadow is looked up, in shadow-map texels
  /*! Against shadow acne (a surface shadowing itself); too much lets
      shadows start away from their casters (peter-panning). */
  void setShadowBias(float texels) { mShadowBias = texels; }
  float getShadowBias() const { return mShadowBias; }
  //! how far a surface's point is moved along its normal before its shadow is looked up, in shadow-map texels
  /*! Against acne on surfaces at a grazing angle to the light. */
  void setShadowNormalOffset(float texels) { mShadowNormalOffset = texels; }
  float getShadowNormalOffset() const { return mShadowNormalOffset; }
  //! the defaults of the shadow bias and the normal offset
  static constexpr float kDefaultShadowBias = 1.0f;
  static constexpr float kDefaultShadowNormalOffset = 1.5f;
  //! the falloff at distance d (1 at the light): the attenuation and the radius' window
  float falloff(float distance) const;
  //! how much of the light reaches a sphere (in world space): its brightest colour channel times the falloff at the sphere's nearest point
  /*! 0 where it doesn't reach (beyond the radius, outside a spot light's
      cone); a directional light reaches everything, as kDirectionalReach. */
  float reach(const Vec3f& center, float radius) const;
  //! the reach of directional lights, above any point or spot light's
  static constexpr float kDirectionalReach = 1e30f;
protected:
  Type mType;
  Vec4f mPosition;
  Vec3f mSpotDirection;
  float mSpotCutoff;
  float mAttenuation;
  float mRadius = 0;
  Color mColor;
  bool mCastShadows = false;
  Mobility mMobility = Movable;
  int mShadowMaskChannel = -1;
  float mSourceRadius = 0;
  float mShadowBias = kDefaultShadowBias;
  float mShadowNormalOffset = kDefaultShadowNormalOffset;
};

//! the lights (at most max) that reach a sphere most (Light::reach), by their indices, in their order
/*! Lights that don't reach it aren't taken; equal reaches keep the
    lights' order. A negative sphere radius: no bounds known, the first max
    lights. */
CGE_API std::vector<int> chooseLights(const std::vector<Light>& lights, const Vec3f& center, float radius, int max);

}

#endif

