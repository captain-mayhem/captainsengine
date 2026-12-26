#include "environment.h"

#include <algorithm>
#include <cmath>

#include "light.h"
#include "../image/image.h"
#include "../io/json.h"

using namespace CGE;

namespace{

const float PI = 3.14159265358979f;

const char* const BACKGROUNDS[] = {"clear", "color", "sky", "panorama"};
const char* const TONE_MAPPINGS[] = {"linear", "reinhard", "filmic", "aces"};

float clamp01(float v){
  return (std::min)(1.0f, (std::max)(0.0f, v));
}

bool same(const Color& a, const Color& b){
  return a.r == b.r && a.g == b.g && a.b == b.b;
}

bool same(const Vec3f& a, const Vec3f& b){
  return a.x == b.x && a.y == b.y && a.z == b.z;
}

Vec3f mix(const Vec3f& a, const Vec3f& b, float t){
  return a*(1-t)+b*t;
}

JsonValue colorJson(const Color& c){
  JsonValue json = JsonValue::array();
  json.append(c.r);
  json.append(c.g);
  json.append(c.b);
  return json;
}

void readColor(const JsonValue& json, Color& c){
  const std::vector<JsonValue>& e = json.getElements();
  if (e.size() >= 3)
    c = Color(e[0].getFloat(), e[1].getFloat(), e[2].getFloat(), 1);
}

//! the index of the name in names; def if it isn't one
template <int N> int indexOf(const char* const (&names)[N], const std::string& name, int def){
  for (int i = 0; i < N; ++i){
    if (name == names[i])
      return i;
  }
  return def;
}

//! Hable's curve (Uncharted 2), with an exposure of 2
float filmic(float c){
  const float A = 0.22f*4, B = 0.30f*2, C = 0.10f, D = 0.20f, E = 0.01f, F = 0.30f;
  return (c*(A*c+C*B)+D*E)/(c*(A*c+B)+D*F)-E/F;
}

//! Stephen Hill's fit of the ACES curve
float aces(float c){
  return (c*(c+0.0245786f)-0.000090537f)/(c*(0.983729f*c+0.432951f)+0.238081f);
}

}

bool ProceduralSky::operator==(const ProceduralSky& o) const{
  return same(top, o.top) && same(horizon, o.horizon) && curve == o.curve && energy == o.energy &&
    same(groundBottom, o.groundBottom) && same(groundHorizon, o.groundHorizon) && groundCurve == o.groundCurve &&
    groundEnergy == o.groundEnergy && sunAngle == o.sunAngle && sunCurve == o.sunCurve;
}

bool Environment::operator==(const Environment& o) const{
  return enabled == o.enabled && background == o.background && same(color, o.color) && backgroundEnergy == o.backgroundEnergy &&
    sky == o.sky && panorama == o.panorama && skyShare == o.skyShare && toneMapping == o.toneMapping && exposure == o.exposure &&
    white == o.white && fog == o.fog && same(fogColor, o.fogColor) && fogEnergy == o.fogEnergy && fogDensity == o.fogDensity &&
    fogSkyAffect == o.fogSkyAffect;
}

JsonValue Environment::toJson() const{
  JsonValue json = JsonValue::object();
  json.set("background", BACKGROUNDS[(int)background]);
  if (background == Background::Color)
    json.set("color", colorJson(color));
  json.set("energy", backgroundEnergy);
  if (background == Background::Sky){
    JsonValue s = JsonValue::object();
    s.set("top", colorJson(sky.top));
    s.set("horizon", colorJson(sky.horizon));
    s.set("curve", sky.curve);
    s.set("energy", sky.energy);
    s.set("groundBottom", colorJson(sky.groundBottom));
    s.set("groundHorizon", colorJson(sky.groundHorizon));
    s.set("groundCurve", sky.groundCurve);
    s.set("groundEnergy", sky.groundEnergy);
    s.set("sunAngle", sky.sunAngle);
    s.set("sunCurve", sky.sunCurve);
    json.set("sky", s);
  }
  if (background == Background::Panorama)
    json.set("panorama", panorama);
  if (background == Background::Sky || background == Background::Panorama)
    json.set("skyShare", skyShare);
  json.set("toneMapping", TONE_MAPPINGS[(int)toneMapping]);
  json.set("exposure", exposure);
  json.set("white", white);
  if (fog){
    JsonValue f = JsonValue::object();
    f.set("color", colorJson(fogColor));
    f.set("energy", fogEnergy);
    f.set("density", fogDensity);
    f.set("skyAffect", fogSkyAffect);
    json.set("fog", f);
  }
  return json;
}

Environment Environment::fromJson(const JsonValue& json){
  Environment env;
  if (!json.isObject())
    return env;
  env.enabled = true;
  env.background = (Background)indexOf(BACKGROUNDS, json["background"].getString(), 0);
  readColor(json["color"], env.color);
  env.backgroundEnergy = json["energy"].getFloat(env.backgroundEnergy);
  const JsonValue& s = json["sky"];
  readColor(s["top"], env.sky.top);
  readColor(s["horizon"], env.sky.horizon);
  env.sky.curve = s["curve"].getFloat(env.sky.curve);
  env.sky.energy = s["energy"].getFloat(env.sky.energy);
  readColor(s["groundBottom"], env.sky.groundBottom);
  readColor(s["groundHorizon"], env.sky.groundHorizon);
  env.sky.groundCurve = s["groundCurve"].getFloat(env.sky.groundCurve);
  env.sky.groundEnergy = s["groundEnergy"].getFloat(env.sky.groundEnergy);
  env.sky.sunAngle = s["sunAngle"].getFloat(env.sky.sunAngle);
  env.sky.sunCurve = s["sunCurve"].getFloat(env.sky.sunCurve);
  env.panorama = json["panorama"].getString();
  env.skyShare = clamp01(json["skyShare"].getFloat(env.skyShare));
  env.toneMapping = (ToneMapping)indexOf(TONE_MAPPINGS, json["toneMapping"].getString(), 0);
  env.exposure = json["exposure"].getFloat(env.exposure);
  env.white = json["white"].getFloat(env.white);
  const JsonValue& f = json["fog"];
  env.fog = f.isObject();
  readColor(f["color"], env.fogColor);
  env.fogEnergy = f["energy"].getFloat(env.fogEnergy);
  env.fogDensity = f["density"].getFloat(env.fogDensity);
  env.fogSkyAffect = clamp01(f["skyAffect"].getFloat(env.fogSkyAffect));
  return env;
}

Vec3f Environment::toneMap(const Vec3f& light) const{
  //the same as cge_toneMap in environment.glsl
  Vec3f c((std::max)(light.x*exposure, 0.0f), (std::max)(light.y*exposure, 0.0f), (std::max)(light.z*exposure, 0.0f));
  float w = (std::max)(white, 0.01f);
  switch (toneMapping){
    case ToneMapping::Linear:
      break;
    case ToneMapping::Reinhard:
      c = Vec3f(c.x*(1+c.x/(w*w))/(1+c.x), c.y*(1+c.y/(w*w))/(1+c.y), c.z*(1+c.z/(w*w))/(1+c.z));
      break;
    case ToneMapping::Filmic:
      c = Vec3f(filmic(c.x), filmic(c.y), filmic(c.z))*(1/filmic(w));
      break;
    case ToneMapping::Aces:{
      c = c*1.8f;
      c = Vec3f(0.59719f*c.x+0.35458f*c.y+0.04823f*c.z, 0.07600f*c.x+0.90834f*c.y+0.01566f*c.z, 0.02840f*c.x+0.13383f*c.y+0.83777f*c.z);
      c = Vec3f(aces(c.x), aces(c.y), aces(c.z));
      c = Vec3f(1.60475f*c.x-0.53108f*c.y-0.07367f*c.z, -0.10208f*c.x+1.10813f*c.y-0.00605f*c.z, -0.00327f*c.x-0.07276f*c.y+1.07602f*c.z);
      c = c*(1/aces(w*1.8f));
      break;
    }
  }
  return Vec3f(clamp01(c.x), clamp01(c.y), clamp01(c.z));
}

float Environment::fogAmount(float distance) const{
  return enabled && fog ? 1-std::exp((std::min)(0.0f, -distance*fogDensity)) : 0.0f;
}

Vec3f CGE::linearColor(const Color& color){
  auto linear = [](float c){
    return c <= 0.04045f ? (std::max)(c, 0.0f)/12.92f : std::pow((c+0.055f)/1.055f, 2.4f);
  };
  return Vec3f(linear(color.r), linear(color.g), linear(color.b));
}

bool SkySun::operator==(const SkySun& o) const{
  return same(direction, o.direction) && same(color, o.color) && size == o.size;
}

std::vector<SkySun> CGE::skySuns(const std::vector<Light*>& lights){
  std::vector<SkySun> suns;
  for (const Light* light : lights){
    if (light->getType() != Light::Directional || (int)suns.size() >= MAX_SKY_SUNS)
      continue;
    SkySun sun;
    const Vec4f& p = light->getPosition();
    sun.direction = Vec3f(p.x, p.y, p.z);
    float length = sun.direction.length();
    if (length <= 0)
      continue;
    sun.direction = sun.direction*(1/length);
    sun.color = linearColor(light->getColor());
    sun.size = light->getSourceRadius()/180*PI;
    suns.push_back(sun);
  }
  return suns;
}

Vec3f CGE::proceduralSkyLight(const ProceduralSky& sky, const std::vector<SkySun>& suns, const Vec3f& d){
  //the same as cge_skyLight in sky.frag
  float y = (std::min)(1.0f, (std::max)(-1.0f, d.y));
  if (y < 0){
    float t = clamp01(std::pow(1+y, 0.6f/(std::max)(sky.groundCurve, 1e-4f)));
    return mix(linearColor(sky.groundBottom), linearColor(sky.groundHorizon), t)*sky.groundEnergy;
  }
  float t = clamp01(std::pow(1-y, 0.6f/(std::max)(sky.curve, 1e-4f)));
  Vec3f light = mix(linearColor(sky.top), linearColor(sky.horizon), t)*sky.energy;
  float outer = std::cos(sky.sunAngle/180*PI);
  float fall = 1.6f/std::pow((std::max)(sky.sunCurve, 1e-4f), 1.4f);
  for (const SkySun& sun : suns){
    float angle = sun.direction.x*d.x+sun.direction.y*d.y+sun.direction.z*d.z;
    float inner = std::cos(sun.size);
    if (angle > inner)
      light = sun.color;
    else if (angle > outer)
      light = mix(light, sun.color, clamp01(std::pow(1-(inner-angle)/(inner-outer), fall)));
  }
  return light;
}

SkyMap::SkyMap() : mColors((size_t)WIDTH*HEIGHT, Vec3f(0, 0, 0)){
}

namespace{

//! the direction of a texel's middle
Vec3f texelDirection(int x, int y){
  float around = (x+0.5f)/SkyMap::WIDTH*2*PI;
  float down = (y+0.5f)/SkyMap::HEIGHT*PI;
  return Vec3f(std::sin(down)*std::sin(around), std::cos(down), -std::sin(down)*std::cos(around));
}

}

SkyMap::SkyMap(const ProceduralSky& sky, const std::vector<SkySun>& suns) : SkyMap(){
  for (int y = 0; y < HEIGHT; ++y){
    for (int x = 0; x < WIDTH; ++x)
      mColors[(size_t)y*WIDTH+x] = proceduralSkyLight(sky, suns, texelDirection(x, y));
  }
}

SkyMap::SkyMap(const Image& image) : SkyMap(){
  const int width = (int)image.getWidth(), height = (int)image.getHeight();
  const int channels = (int)image.getNumChannels();
  if (width <= 0 || height <= 0 || channels <= 0)
    return;
  float table[256];
  for (int i = 0; i < 256; ++i)
    table[i] = linearColor(Color(i/255.0f, 0, 0, 1)).x;
  for (int y = 0; y < HEIGHT; ++y){
    int y0 = y*height/HEIGHT, y1 = (std::max)(y0+1, (y+1)*height/HEIGHT);
    for (int x = 0; x < WIDTH; ++x){
      int x0 = x*width/WIDTH, x1 = (std::max)(x0+1, (x+1)*width/WIDTH);
      Vec3f sum(0, 0, 0);
      for (int py = y0; py < y1; ++py){
        for (int px = x0; px < x1; ++px){
          float r = table[image.getPixelChannel(px, py, 0)];
          sum = sum+(channels < 3 ? Vec3f(r, r, r) : Vec3f(r, table[image.getPixelChannel(px, py, 1)], table[image.getPixelChannel(px, py, 2)]));
        }
      }
      mColors[(size_t)y*WIDTH+x] = sum*(1.0f/((x1-x0)*(y1-y0)));
    }
  }
}

void SkyMap::scale(float factor){
  for (Vec3f& color : mColors)
    color = color*factor;
}

const Vec3f& SkyMap::at(const Vec3f& d) const{
  float around = std::atan2(d.x, -d.z)/(2*PI);
  if (around < 0)
    around += 1;
  float down = std::acos((std::min)(1.0f, (std::max)(-1.0f, d.y)))/PI;
  int x = (std::min)(WIDTH-1, (int)(around*WIDTH));
  int y = (std::min)(HEIGHT-1, (int)(down*HEIGHT));
  return mColors[(size_t)y*WIDTH+x];
}

SphericalLight SkyMap::getLight() const{
  SphericalLight light;
  for (int y = 0; y < HEIGHT; ++y){
    //the texels' solid angle over pi
    float angle = 2.0f/WIDTH*(std::cos(PI*y/HEIGHT)-std::cos(PI*(y+1)/HEIGHT));
    for (int x = 0; x < WIDTH; ++x)
      light.addLight(texelDirection(x, y), mColors[(size_t)y*WIDTH+x]*angle);
  }
  return light;
}
