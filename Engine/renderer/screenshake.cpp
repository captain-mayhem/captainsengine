#include "screenshake.h"

#include <algorithm>
#include <cmath>

using namespace CGE;
using namespace CGE::Gfx;

namespace{

//! a value from -1 to 1 for each seed, channel and step (a hash)
float lattice(uint32_t seed, int channel, int32_t step){
  uint32_t h = seed*0x9E3779B1u ^ (uint32_t)channel*0x85EBCA77u ^ (uint32_t)step*0xC2B2AE3Du;
  h ^= h >> 16;
  h *= 0x7FEB352Du;
  h ^= h >> 15;
  h *= 0x846CA68Bu;
  h ^= h >> 16;
  return (float)(h & 0xFFFFFF)/(float)0xFFFFFF*2.0f - 1.0f;
}

}

ScreenShake::ScreenShake(uint32_t seed) : seed_(seed){
}

void ScreenShake::add(float trauma){
  trauma_ = (std::min)(1.0f, (std::max)(0.0f, trauma_ + (std::max)(0.0f, trauma)));
}

void ScreenShake::reset(){
  trauma_ = 0;
}

void ScreenShake::update(float seconds){
  if (seconds <= 0)
    return;
  time_ += seconds*settings_.frequency;
  //the noise's time stays small enough for float steps
  if (time_ > 1.0e6f)
    time_ = std::fmod(time_, 1.0e6f);
  trauma_ = (std::max)(0.0f, trauma_ - seconds*settings_.decay);
}

float ScreenShake::getShake() const{
  if (trauma_ <= 0)
    return 0;
  return std::pow(trauma_, (std::max)(0.0f, settings_.exponent));
}

Vec2f ScreenShake::getOffset() const{
  const float shake = getShake();
  if (shake <= 0)
    return Vec2f(0, 0);
  return Vec2f(settings_.maxOffset*shake*noise(seed_, 0, time_), settings_.maxOffset*shake*noise(seed_, 1, time_));
}

float ScreenShake::getAngle() const{
  const float shake = getShake();
  if (shake <= 0 || settings_.maxAngle == 0)
    return 0;
  return settings_.maxAngle*shake*noise(seed_, 2, time_);
}

float ScreenShake::noise(uint32_t seed, int channel, float time){
  //value noise: the lattice's values between the steps, smoothly
  const float floor = std::floor(time);
  const int32_t step = (int32_t)floor;
  float t = time - floor;
  t = t*t*(3 - 2*t);
  const float a = lattice(seed, channel, step);
  const float b = lattice(seed, channel, step + 1);
  return a + (b - a)*t;
}
