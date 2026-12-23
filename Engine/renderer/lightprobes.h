#ifndef CGE_LIGHTPROBES_H
#define CGE_LIGHTPROBES_H

#include <cge_export.h>

#include <string>
#include <vector>

#include "../math/vector.h"

namespace CGE{

//! the light that reaches a point from all directions, as a surface there takes it, by its normal
/*! Spherical harmonics of the second order (nine colours), of the light
    already gathered over the half space before a surface (weighted by the
    cosine). Linear, in the units of the lights' colours as a lightmap's
    texel (renderer/lightmap.h): a white light shining straight onto a
    surface gives about 1. The directions are in world space. Light from
    one direction comes out softer than it is (17/16 facing it, and 1/16
    left on the side away from it). */
struct CGE_API SphericalLight{
  //! what a direction (x, y, z) multiplies: 1, y, z, x, xy, yz, 3z^2-1, xz, x^2-y^2
  static const int COUNT = 9;
  Vec3f coefficients[COUNT];

  //! no light
  SphericalLight();
  //! the same light from everywhere
  explicit SphericalLight(const Vec3f& light);
  //! adds a light that shines from a direction (normalised, towards the light)
  /*! light: what a surface facing it takes. Light of the radiance l from
      a small part of the sphere, of the solid angle w, is l*w/pi. */
  void addLight(const Vec3f& direction, const Vec3f& light);
  //! adds another light times weight
  void add(const SphericalLight& other, float weight = 1);
  //! the light a surface with this normal (normalised) takes; at least 0
  Vec3f evaluate(const Vec3f& normal) const;
};

//! Light probes: the baked light at points of a grid over a level, for what isn't in its lightmaps
/*! Baked with the lightmaps (renderer/lightbaker.h): the static lights'
    light, its bounces, emissive surfaces and the sky. A model that moves
    takes the light between the probes around its middle
    (DrawContext::setLightProbes), so it is as bright as its surroundings.

    Each probe knows how far it sees along the axes: beyond a wall it
    counts for nearly nothing, so light doesn't leak through walls that
    lie along the axes. */
class CGE_API LightProbeGrid{
public:
  //! the mixed lights a probe knows the shadows of (as SHADOW_MASK_CHANNELS in lightbaker.h)
  static const int OCCLUSION_CHANNELS = 4;
  struct Probe{
    SphericalLight light;
    //! how far it sees towards +x, -x, +y, -y, +z, -z (at most to the next probe matters); 0 inside geometry
    float reach[6] = {0, 0, 0, 0, 0, 0};
    //! how much of the mixed lights' light reaches it, by their channel of the shadow masks (LightBakeResult::shadowMaskChannels); 1: all
    float occlusion[OCCLUSION_CHANNELS] = {1, 1, 1, 1};
  };
  //! no probes
  LightProbeGrid();
  //! countX*countY*countZ probes without light that see as far as the next ones; the first at origin
  LightProbeGrid(const Vec3f& origin, const Vec3f& spacing, int countX, int countY, int countZ);

  bool isEmpty() const {return mProbes.empty();}
  const Vec3f& getOrigin() const {return mOrigin;}
  //! the distances between the probes along the axes
  const Vec3f& getSpacing() const {return mSpacing;}
  //! the probes along an axis (0: x, 1: y, 2: z)
  int getCount(int axis) const {return mCount[axis];}
  int getNumProbes() const {return (int)mProbes.size();}
  //! a probe by its number: x+countX*(y+countY*z)
  Probe& getProbe(int index) {return mProbes[index];}
  const Probe& getProbe(int index) const {return mProbes[index];}
  int getIndex(int x, int y, int z) const {return x+mCount[0]*(y+mCount[1]*z);}
  Vec3f getPosition(int index) const;
  //! the light at a point: between the eight probes around it that see it; outside the grid that of its border
  SphericalLight sample(const Vec3f& position) const;
  //! the same, and the occlusion there (Probe::occlusion, OCCLUSION_CHANNELS of them), weighted as the light
  SphericalLight sample(const Vec3f& position, float occlusion[OCCLUSION_CHANNELS]) const;

  //! writes the probes into a file (binary, little endian); false if it can't
  bool save(const std::string& path) const;
  //! reads a file (an asset) that save wrote; false (with the reason; the probes stay) if it isn't one
  /*! Files of version 1 (before the occlusion) are read with the occlusion 1. */
  bool load(const std::string& path, std::string* error = nullptr);
private:
  Vec3f mOrigin;
  Vec3f mSpacing;
  int mCount[3];
  std::vector<Probe> mProbes;
};

}

#endif
