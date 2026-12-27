#include "soundsource.h"

#include <algorithm>
#include <cmath>

using namespace CGE;

float SoundSource::gainOf(float db){
  return std::pow(10.0f, db/20);
}

//as Godot 4's AudioStreamPlayer3D on stereo output (_get_attenuation_db, _update_panning)
SoundSource::Mix SoundSource::getMix(const Vec3f& place) const{
  Mix mix;
  if (!spatial){
    mix.left = mix.right = gainOf(volumeDb);
    return mix;
  }
  const float tiny = 1e-5f;
  float distance = place.length();
  float units = distance/(std::max)(unitSize, tiny);
  float gain = 1;
  if (falloff == Falloff::Inverse)
    gain = 1/(units+tiny);
  else if (falloff == Falloff::InverseSquare)
    gain = 1/(units*units+tiny);
  else if (falloff == Falloff::Logarithmic)
    gain = gainOf(-20*std::log(units+tiny));
  gain = (std::min)(gain*gainOf(volumeDb), gainOf(maxDb));
  if (maxDistance > 0)
    gain *= (std::max)(0.0f, 1-distance/maxDistance);
  //twice: Godot's shelf filter has the square of the gain it is given
  mix.highs = gainOf(2*filterDb*(1-(std::min)(gain, 1.0f)));
  //the loudness of both sides together stays the same
  float open = 1-0.5f*panning;
  float same = (std::min)(open*open, 1.0f);
  float flat = std::sqrt(place.x*place.x+place.z*place.z);
  float side = flat > 0 ? place.x/flat*(1-same)/(1+same) : 0;
  mix.left = gain*std::sqrt((1-side)/2);
  mix.right = gain*std::sqrt((1+side)/2);
  return mix;
}
