#ifndef CGE_ENVIRONMENT_H
#define CGE_ENVIRONMENT_H

#include <cge_export.h>

#include <string>
#include <vector>

#include "../math/vector.h"
#include "lightprobes.h"
#include "material.h"

namespace CGE{

class Image;
class JsonValue;
class Light;

//! a sky made of a few colours, as Godot's ProceduralSkyMaterial makes it
/*! The colours are sRGB; each half goes from its colour at the horizon to
    the one straight up or down. The directional lights shine in it as suns
    (SkySun). */
struct ProceduralSky{
  Color top = Color(0.385f, 0.454f, 0.55f, 1);
  Color horizon = Color(0.6463f, 0.6558f, 0.6708f, 1);
  //! how far the horizon's colour reaches up (above 0; small: only near the horizon)
  float curve = 0.15f;
  //! multiplies the upper half's light
  float energy = 1;
  Color groundBottom = Color(0.2f, 0.169f, 0.133f, 1);
  Color groundHorizon = Color(0.6463f, 0.6558f, 0.6708f, 1);
  float groundCurve = 0.02f;
  float groundEnergy = 1;
  //! how far a sun's glow reaches from its middle, in degrees
  float sunAngle = 30;
  //! how the glow falls off (above 0; small: a narrow one)
  float sunCurve = 0.15f;

  bool operator==(const ProceduralSky& other) const;
};

//! The look around a level: its background, its share of the light, tone mapping and fog
/*! One per scene (Scene::setEnvironment), like Godot's WorldEnvironment;
    the numbers mean what they mean there. While it is enabled, the scene is
    drawn with linear colours that may be brighter than white, into a
    floating-point target, and then tone-mapped to the output (see
    EnvironmentPass). Without one, a scene is drawn as before, straight into
    the output. */
struct CGE_API Environment{
  enum class Background{
    //! the colour the output is cleared with
    Clear,
    //! color
    Color,
    //! sky
    Sky,
    //! panorama
    Panorama,
  };
  enum class ToneMapping{
    //! cut off at white
    Linear,
    Reinhard,
    Filmic,
    Aces,
  };

  bool enabled = false;
  Background background = Background::Clear;
  //! the background's colour (sRGB)
  CGE::Color color = CGE::Color(0, 0, 0, 1);
  //! multiplies the background's light, also what the sky lights the scene with
  float backgroundEnergy = 1;
  ProceduralSky sky;
  //! an image of everything around (an asset, equirectangular: twice as wide as high, its left edge towards -z, from there on around by +x)
  std::string panorama;
  //! the sky's share (0 to 1) of the light from everywhere; the rest is the scene's sky light (Scene::setSkyLight)
  /*! Only with a sky or a panorama as the background. */
  float skyShare = 1;

  ToneMapping toneMapping = ToneMapping::Linear;
  //! multiplies the light before the tone mapping
  float exposure = 1;
  //! the light that becomes white (Reinhard, Filmic, Aces)
  float white = 1;

  bool fog = false;
  //! sRGB
  CGE::Color fogColor = CGE::Color(0.518f, 0.553f, 0.608f, 1);
  float fogEnergy = 1;
  //! at the distance d, 1-e^(-density d) of a surface is hidden
  float fogDensity = 0.01f;
  //! how much of the background is hidden (0 to 1)
  float fogSkyAffect = 1;

  bool operator==(const Environment& other) const;
  bool operator!=(const Environment& other) const {return !(*this == other);}

  //! whether the background is a sky that can light the scene
  bool hasSky() const {return enabled && (background == Background::Sky || background == Background::Panorama);}

  //! as a level's and the project file's "environment"
  JsonValue toJson() const;
  //! what is missing gets its default; enabled if json is an object
  static Environment fromJson(const JsonValue& json);

  //! linear light (a colour of the picture before its exposure) tone-mapped, as the shaders do it; linear, 0 to 1
  Vec3f toneMap(const Vec3f& light) const;
  //! how much of a surface at a distance the fog hides, 0 to 1
  float fogAmount(float distance) const;
};

//! an sRGB colour as linear light; above 1 the curve goes on
CGE_API Vec3f linearColor(const Color& color);

//! a directional light as it is seen in a procedural sky
struct SkySun{
  //! towards it, normalised
  Vec3f direction;
  //! linear
  Vec3f color;
  //! its angular radius in radians
  float size = 0;

  bool operator==(const SkySun& other) const;
};

//! the suns a sky shows
const int MAX_SKY_SUNS = 4;

//! the first MAX_SKY_SUNS directional lights
CGE_API std::vector<SkySun> skySuns(const std::vector<Light*>& lights);

//! the procedural sky's light in a direction (normalised), linear, as the shader draws it
CGE_API Vec3f proceduralSkyLight(const ProceduralSky& sky, const std::vector<SkySun>& suns, const Vec3f& direction);

//! The light of a sky in all directions, coarsely: what lights a scene and what the light baker's rays find outside
/*! WIDTH*HEIGHT linear colours, laid out as a panorama (Environment::panorama). */
class CGE_API SkyMap{
public:
  static const int WIDTH = 128;
  static const int HEIGHT = 64;
  //! black
  SkyMap();
  SkyMap(const ProceduralSky& sky, const std::vector<SkySun>& suns);
  //! the image (sRGB) averaged
  explicit SkyMap(const Image& panorama);
  void scale(float factor);
  //! the light from a direction (normalised)
  const Vec3f& at(const Vec3f& direction) const;
  //! the light a surface takes from it, by its normal
  SphericalLight getLight() const;
private:
  std::vector<Vec3f> mColors;
};

}

#endif
