#ifndef CGE_SOUNDSOURCE_H
#define CGE_SOUNDSOURCE_H

#include <cge_export.h>

#include <string>

#include "../math/vector.h"
#include "audio.h"

namespace CGE{

//! A sound that something has (e.g. a level's node); the numbers mean what they mean in Godot
/*! Plain, it is heard as it is: music, the interface's sounds. In space, it
    is quieter and duller the farther it is, and comes from its side. */
struct CGE_API SoundSource{
  //! how the sound gets quieter with the distance
  enum class Falloff{
    //! half as loud (6 dB less) at twice the distance
    Inverse,
    //! 12 dB less at twice the distance
    InverseSquare,
    //! 6 dB less at 1.35 times the distance: Godot's "logarithmic", with the natural logarithm
    Logarithmic,
    //! as loud everywhere (until maxDistance)
    None,
  };
  //! how it is heard at a place
  struct Mix{
    float left = 1;
    float right = 1;
    //! the gain of what is above filterCutoff, on top of left and right
    float highs = 1;
  };

  //! the sound file (an asset); empty: no sound
  std::string file;
  //! it is at a place; else only volumeDb counts
  bool spatial = false;
  AudioGroup group = AudioGroup::Sound;
  //! in decibels: 0 as the file is, -6 half as loud
  float volumeDb = 0;
  //! a factor of speed and pitch
  float pitch = 1;
  bool loop = false;
  //! it starts by itself
  bool autoplay = false;

  // --- spatial ---
  Falloff falloff = Falloff::Inverse;
  //! the distance at which it is as loud as volumeDb says
  float unitSize = 10;
  //! the most it gets near by, in decibels
  float maxDb = 3;
  //! from there on it isn't heard, and it fades towards it; 0: no end
  float maxDistance = 0;
  //! how much it comes from its side; 0: from the middle
  float panning = 1;
  //! what is above filterCutoff (Hz) gets duller, by up to filterDb decibels (twice) far away; 0: not
  float filterDb = -24;
  float filterCutoff = 5000;

  //! what it has for volumeDb and maxDb as a gain
  static float gainOf(float db);
  //! how it is heard; place: where it is as the listener has it (x to the right, y up, looking along -z)
  Mix getMix(const Vec3f& place) const;
};

}

#endif
