#include "light.h"

#include <algorithm>
#include <cmath>

using namespace CGE;

Light::Light(Type t, const Vec3f val) : mSpotDirection(0,0,1), mSpotCutoff(180), mAttenuation(0.1f), mColor(){
  mType = t;
  mPosition = val;
  mSourceRadius = defaultSourceRadius(t);
  if (t == Directional)
    mPosition.w = 0.0f;
  else if (t == Point)
    mPosition.w = 1.0f;
}

Light::Light(const Vec3f& pos, const Vec3f& dir, float cutoff) : mType(Spot), mPosition(pos),
mSpotDirection(dir), mSpotCutoff(cutoff), mAttenuation(0.1f), mColor()
{

}

Light::~Light(){

}

float Light::falloff(float distance) const{
  float att = 1.0f/(1.0f + mAttenuation*distance*distance);
  if (mRadius > 0){
    //Unreal's window: saturate(1 - (d/r)^4)^2
    float q = distance/mRadius;
    q = q*q;
    float w = std::min(std::max(1.0f - q*q, 0.0f), 1.0f);
    att *= w*w;
  }
  return att;
}

float Light::reach(const Vec3f& center, float radius) const{
  if (mType == Directional)
    return kDirectionalReach;
  float brightest = std::max(mColor.r, std::max(mColor.g, mColor.b));
  Vec3f toCenter = center - Vec3f(mPosition.x, mPosition.y, mPosition.z);
  float distance = toCenter.length();
  float nearest = std::max(distance - radius, 0.0f);
  if (mRadius > 0 && nearest >= mRadius)
    return 0;
  //a spot light's cone misses the sphere when the sphere is beside it
  if (mType == Spot && distance > radius){
    float dirLength = mSpotDirection.length();
    if (dirLength > 0){
      float cosAngle = toCenter.dot(mSpotDirection)/(distance*dirLength);
      float angle = std::acos(std::min(std::max(cosAngle, -1.0f), 1.0f));
      float widening = std::asin(radius/distance);
      if (angle - widening > mSpotCutoff/180.0f*3.14159265358979f)
        return 0;
    }
  }
  return brightest*falloff(nearest);
}

std::vector<int> CGE::chooseLights(const std::vector<Light>& lights, const Vec3f& center, float radius, int max){
  std::vector<int> chosen;
  if (max <= 0)
    return chosen;
  if (radius < 0){
    for (int i = 0; i < (int)lights.size() && i < max; ++i)
      chosen.push_back(i);
    return chosen;
  }
  std::vector<std::pair<float, int>> reaches;
  for (int i = 0; i < (int)lights.size(); ++i){
    float r = lights[i].reach(center, radius);
    if (r > 0)
      reaches.push_back({r, i});
  }
  //the most first; equal ones in the lights' order
  std::stable_sort(reaches.begin(), reaches.end(), [](const std::pair<float, int>& a, const std::pair<float, int>& b){
    return a.first > b.first;
  });
  for (int i = 0; i < (int)reaches.size() && i < max; ++i)
    chosen.push_back(reaches[i].second);
  std::sort(chosen.begin(), chosen.end());
  return chosen;
}
