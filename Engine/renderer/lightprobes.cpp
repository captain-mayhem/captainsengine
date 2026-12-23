#include "lightprobes.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>

#include "../platform/assets.h"

using namespace CGE;

namespace{

const char MAGIC[4] = {'C', 'G', 'E', 'P'};
//! 2: the occlusion (2026-12-23)
const uint32_t VERSION = 2;
//! the header: the magic, the version, the counts, the origin and the spacing
const size_t HEADER_SIZE = 4+4+3*4+6*4;
//! per probe: the light and the reach (version 1), then the occlusion
const size_t PROBE_FLOATS_1 = SphericalLight::COUNT*3+6;
const size_t PROBE_FLOATS = PROBE_FLOATS_1+LightProbeGrid::OCCLUSION_CHANNELS;

//! the share of the spacing over which a probe's weight goes at the end of its reach
const float FADE = 0.1f;
//! what a probe that doesn't see the point still counts, for points that none sees
const float UNSEEN = 1e-3f;

void basis(const Vec3f& d, float out[SphericalLight::COUNT]){
  out[0] = 1;
  out[1] = d.y;
  out[2] = d.z;
  out[3] = d.x;
  out[4] = d.x*d.y;
  out[5] = d.y*d.z;
  out[6] = 3*d.z*d.z-1;
  out[7] = d.x*d.z;
  out[8] = d.x*d.x-d.y*d.y;
}

//! the harmonics' constants squared times the clamped cosine's share of their band (pi, 2 pi/3, pi/4)
const float SCALE[SphericalLight::COUNT] = {1.0f/4, 1.0f/2, 1.0f/2, 1.0f/2, 15.0f/16, 15.0f/16, 5.0f/64, 15.0f/16, 15.0f/64};

void putInt(std::vector<char>& out, uint32_t value){
  for (int i = 0; i < 4; ++i)
    out.push_back((char)((value >> (8*i)) & 0xff));
}

void putFloat(std::vector<char>& out, float value){
  uint32_t bits;
  memcpy(&bits, &value, sizeof(bits));
  putInt(out, bits);
}

uint32_t takeInt(const unsigned char*& in){
  uint32_t value = in[0] | ((uint32_t)in[1] << 8) | ((uint32_t)in[2] << 16) | ((uint32_t)in[3] << 24);
  in += 4;
  return value;
}

float takeFloat(const unsigned char*& in){
  uint32_t bits = takeInt(in);
  float value;
  memcpy(&value, &bits, sizeof(value));
  return value;
}

}

SphericalLight::SphericalLight(){
  for (Vec3f& c : coefficients)
    c = Vec3f(0, 0, 0);
}

SphericalLight::SphericalLight(const Vec3f& light) : SphericalLight(){
  coefficients[0] = light;
}

void SphericalLight::addLight(const Vec3f& direction, const Vec3f& light){
  float b[COUNT];
  basis(direction, b);
  for (int i = 0; i < COUNT; ++i)
    coefficients[i] = coefficients[i]+light*(b[i]*SCALE[i]);
}

void SphericalLight::add(const SphericalLight& other, float weight){
  for (int i = 0; i < COUNT; ++i)
    coefficients[i] = coefficients[i]+other.coefficients[i]*weight;
}

Vec3f SphericalLight::evaluate(const Vec3f& normal) const{
  float b[COUNT];
  basis(normal, b);
  Vec3f light(0, 0, 0);
  for (int i = 0; i < COUNT; ++i)
    light = light+coefficients[i]*b[i];
  return Vec3f((std::max)(light.x, 0.0f), (std::max)(light.y, 0.0f), (std::max)(light.z, 0.0f));
}

LightProbeGrid::LightProbeGrid() : mOrigin(0, 0, 0), mSpacing(1, 1, 1), mCount{0, 0, 0}{
}

LightProbeGrid::LightProbeGrid(const Vec3f& origin, const Vec3f& spacing, int countX, int countY, int countZ) :
  mOrigin(origin), mSpacing(spacing), mCount{countX, countY, countZ}{
  if (countX <= 0 || countY <= 0 || countZ <= 0){
    mCount[0] = mCount[1] = mCount[2] = 0;
    return;
  }
  Probe probe;
  for (int i = 0; i < 6; ++i)
    probe.reach[i] = 2*mSpacing[i/2];
  mProbes.assign((size_t)countX*countY*countZ, probe);
}

Vec3f LightProbeGrid::getPosition(int index) const{
  int x = index%mCount[0];
  int y = index/mCount[0]%mCount[1];
  int z = index/mCount[0]/mCount[1];
  return Vec3f(mOrigin.x+x*mSpacing.x, mOrigin.y+y*mSpacing.y, mOrigin.z+z*mSpacing.z);
}

SphericalLight LightProbeGrid::sample(const Vec3f& position) const{
  float occlusion[OCCLUSION_CHANNELS];
  return sample(position, occlusion);
}

SphericalLight LightProbeGrid::sample(const Vec3f& position, float occlusion[OCCLUSION_CHANNELS]) const{
  SphericalLight light;
  for (int c = 0; c < OCCLUSION_CHANNELS; ++c)
    occlusion[c] = 1;
  if (mProbes.empty())
    return light;
  float occluded[OCCLUSION_CHANNELS] = {0, 0, 0, 0};
  int cell[3];
  float at[3];
  for (int a = 0; a < 3; ++a){
    float g = mSpacing[a] > 0 ? (position[a]-mOrigin[a])/mSpacing[a] : 0;
    g = (std::max)(0.0f, (std::min)(g, (float)(mCount[a]-1)));
    cell[a] = (std::max)(0, (std::min)((int)g, mCount[a]-2));
    at[a] = g-cell[a];
  }
  float weights = 0;
  for (int corner = 0; corner < 8; ++corner){
    float weight = 1, seen = 1;
    int index[3];
    for (int a = 0; a < 3; ++a){
      int upper = (corner >> a) & 1;
      weight *= upper ? at[a] : 1-at[a];
      index[a] = cell[a]+upper;
    }
    if (weight <= 0)
      continue;
    const Probe& probe = mProbes[getIndex(index[0], index[1], index[2])];
    for (int a = 0; a < 3; ++a){
      int upper = (corner >> a) & 1;
      //the lower probe looks up the axis at the point, the upper one down
      float distance = (upper ? 1-at[a] : at[a])*mSpacing[a];
      float reach = probe.reach[2*a+upper];
      if (distance > 0)
        seen *= (std::max)(0.0f, (std::min)(1.0f, (reach-distance)/(FADE*mSpacing[a])));
    }
    weight *= (std::max)(seen, UNSEEN);
    light.add(probe.light, weight);
    for (int c = 0; c < OCCLUSION_CHANNELS; ++c)
      occluded[c] += probe.occlusion[c]*weight;
    weights += weight;
  }
  SphericalLight result;
  if (weights > 0){
    result.add(light, 1/weights);
    for (int c = 0; c < OCCLUSION_CHANNELS; ++c)
      occlusion[c] = occluded[c]/weights;
  }
  return result;
}

bool LightProbeGrid::save(const std::string& path) const{
  std::vector<char> bytes;
  bytes.reserve(HEADER_SIZE+mProbes.size()*PROBE_FLOATS*4);
  bytes.insert(bytes.end(), MAGIC, MAGIC+4);
  putInt(bytes, VERSION);
  for (int count : mCount)
    putInt(bytes, (uint32_t)count);
  for (const Vec3f& v : {mOrigin, mSpacing}){
    for (int a = 0; a < 3; ++a)
      putFloat(bytes, v[a]);
  }
  for (const Probe& probe : mProbes){
    for (const Vec3f& c : probe.light.coefficients){
      for (int a = 0; a < 3; ++a)
        putFloat(bytes, c[a]);
    }
    for (float reach : probe.reach)
      putFloat(bytes, reach);
    for (float occlusion : probe.occlusion)
      putFloat(bytes, occlusion);
  }
  std::ofstream out(path.c_str(), std::ios::binary);
  if (!out)
    return false;
  out.write(bytes.data(), (std::streamsize)bytes.size());
  out.close();
  return (bool)out;
}

bool LightProbeGrid::load(const std::string& path, std::string* error){
  auto fail = [&](const std::string& why){
    if (error)
      *error = path+": "+why;
    return false;
  };
  std::vector<uint8> bytes;
  if (!Assets::load(path, bytes))
    return fail("cannot be read");
  if (bytes.size() < HEADER_SIZE || memcmp(bytes.data(), MAGIC, 4) != 0)
    return fail("not a file of light probes");
  const unsigned char* in = bytes.data()+4;
  uint32_t version = takeInt(in);
  if (version != VERSION && version != 1)
    return fail("light probes of another version ("+std::to_string(version)+")");
  const size_t probeFloats = version == 1 ? PROBE_FLOATS_1 : PROBE_FLOATS;
  uint32_t count[3];
  uint64_t total = 1;
  const uint64_t inFile = (bytes.size()-HEADER_SIZE)/(probeFloats*4);
  for (uint32_t& c : count){
    c = takeInt(in);
    //checked at each step, so that the product can't overflow
    if (c == 0 || c > inFile || (total *= c) > inFile)
      return fail("damaged: its probes aren't all there");
  }
  if (bytes.size() != HEADER_SIZE+total*probeFloats*4)
    return fail("damaged: its probes aren't all there");
  Vec3f placed[2];
  for (Vec3f& v : placed){
    for (int a = 0; a < 3; ++a)
      v[a] = takeFloat(in);
  }
  LightProbeGrid grid(placed[0], placed[1], (int)count[0], (int)count[1], (int)count[2]);
  for (Probe& probe : grid.mProbes){
    for (Vec3f& c : probe.light.coefficients){
      for (int a = 0; a < 3; ++a)
        c[a] = takeFloat(in);
    }
    for (float& reach : probe.reach)
      reach = takeFloat(in);
    if (version >= 2){
      for (float& occlusion : probe.occlusion)
        occlusion = takeFloat(in);
    }
  }
  *this = grid;
  return true;
}
