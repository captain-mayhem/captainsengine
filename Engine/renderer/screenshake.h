#ifndef CGE_SCREENSHAKE_H
#define CGE_SCREENSHAKE_H

#include <cge_export.h>

#include <cstdint>

#include "../math/vector.h"

namespace CGE{
namespace Gfx{

//! how a ScreenShake moves
struct ScreenShakeSettings{
  //! the largest offset (at full trauma), in the units it is drawn in
  float maxOffset = 24;
  //! the largest rotation (at full trauma), in degrees
  float maxAngle = 0;
  //! how fast it moves: the noise's steps per second
  float frequency = 20;
  //! the trauma lost per second
  float decay = 1.5f;
  //! the shake is the trauma to this power: small knocks stay subtle
  float exponent = 2;
};

//! A shake of the screen, or of a part of it, for impacts and explosions
/*! Knocks add trauma (0 to 1), which decays over time. The offset and the
    rotation follow smooth noise that is the same for the same seed, scaled
    by the trauma to the settings' power. Apply getOffset() (and getAngle())
    to the projection or the drawing of what shakes. */
class CGE_API ScreenShake{
public:
  explicit ScreenShake(uint32_t seed = 1);

  ScreenShakeSettings& getSettings() {return settings_;}
  const ScreenShakeSettings& getSettings() const {return settings_;}

  //! a knock: adds the trauma (the total stays at most 1)
  void add(float trauma);
  float getTrauma() const {return trauma_;}
  //! whether it moves at all
  bool isShaking() const {return trauma_ > 0;}
  //! stops it at once
  void reset();
  //! advances by the seconds: the noise moves on and the trauma decays
  void update(float seconds);

  //! the offset now (at most maxOffset on each axis)
  Vec2f getOffset() const;
  //! the rotation now in degrees (at most maxAngle)
  float getAngle() const;

  //! smooth noise from -1 to 1 at the time, one of the channels of the seed
  static float noise(uint32_t seed, int channel, float time);

private:
  //! the trauma to the power, the shake's size from 0 to 1
  float getShake() const;

  ScreenShakeSettings settings_;
  uint32_t seed_;
  float trauma_ = 0;
  //! the noise's time in steps
  float time_ = 0;
};

}
}

#endif
