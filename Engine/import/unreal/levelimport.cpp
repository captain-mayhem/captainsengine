// An Unreal level (.umap) as a CGE level (Level's JSON). Written from the
// levels' files and public descriptions of Unreal's conventions, without
// Unreal's code.
//
// Unreal's space is left-handed, z up, in centimetres; the engine's is
// right-handed, y up, in metres. A point (x, y, z) becomes (x, z, y)/100, as
// the meshes' vertices do (importer.cpp), so a transformation M becomes
// P M P, with P swapping y and z, and its translation in metres: a rotation
// stays a rotation, a scale (sx, sy, sz) becomes (sx, sz, sy). The level's
// transformations are composed in Unreal's space (a component's relative
// transformation times its parent's) and converted at the end.

#include "levelimport.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <map>
#include <set>

#include "importer.h"
#include "package.h"
#include "../../mesh/animation.h"
#include "../../renderer/level.h"

namespace CGE{
namespace Unreal{

namespace{

const double kPi = 3.14159265358979323846;
const size_t kNone = (size_t)-1;

//! "/Game/Folder/Asset" of an object path ("/Game/Folder/Asset.Asset")
std::string assetPath(const std::string& objectPath){
  size_t slash = objectPath.rfind('/');
  size_t dot = objectPath.find_first_of(".:", slash == std::string::npos ? 0 : slash);
  return dot == std::string::npos ? objectPath : objectPath.substr(0, dot);
}

std::string lastPart(const std::string& path){
  size_t slash = path.rfind('/');
  return slash == std::string::npos ? path : path.substr(slash + 1);
}

//! an enum value without its enum ("EComponentMobility::Movable" is "Movable")
std::string bareEnum(const Value& v){
  const std::string& s = v.getString();
  size_t colons = s.rfind("::");
  return colons == std::string::npos ? s : s.substr(colons + 2);
}

//! a number to 6 digits, as Level writes transformations, so the editor saves the level as it is
float tidy(double value){
  if (std::fabs(value) < 1e-6)
    return 0;
  char text[32];
  snprintf(text, sizeof(text), "%.6g", value);
  for (char* c = text; *c; ++c){
    if (*c == ',')
      *c = '.';
  }
  JsonValue number;
  JsonValue::parse(text, number);
  return number.getFloat((float)value);
}

//! a number as a property's text
std::string numberText(double value){
  return JsonValue(tidy(value)).write(0);
}

float srgbOf(double linear){
  if (linear <= 0)
    return 0;
  if (linear >= 1)
    return 1;
  return (float)(linear <= 0.0031308 ? linear * 12.92 : 1.055 * std::pow(linear, 1 / 2.4) - 0.055);
}

double linearOf(double srgb){
  return srgb <= 0.04045 ? srgb / 12.92 : std::pow((srgb + 0.055) / 1.055, 2.4);
}

//! the linear colour of a black body of a temperature (Kelvin), of luminance 1
/*! The Planckian locus after Kang et al. (2002), in sRGB's primaries. */
void temperatureColor(double kelvin, double rgb[3]){
  double t = kelvin < 1667 ? 1667 : kelvin > 25000 ? 25000 : kelvin;
  double t2 = t * t, t3 = t2 * t;
  double x = t <= 4000 ? -0.2661239e9 / t3 - 0.2343589e6 / t2 + 0.8776956e3 / t + 0.179910
                       : -3.0258469e9 / t3 + 2.1070379e6 / t2 + 0.2226347e3 / t + 0.240390;
  double x2 = x * x, x3 = x2 * x;
  double y = t <= 2222 ? -1.1063814 * x3 - 1.34811020 * x2 + 2.18555832 * x - 0.20219683
           : t <= 4000 ? -0.9549476 * x3 - 1.37418593 * x2 + 2.09137015 * x - 0.16748867
                       : 3.0817580 * x3 - 5.87338670 * x2 + 3.75112997 * x - 0.37001483;
  double X = x / y, Y = 1, Z = (1 - x - y) / y;
  rgb[0] = 3.2406 * X - 1.5372 * Y - 0.4986 * Z;
  rgb[1] = -0.9689 * X + 1.8758 * Y + 0.0415 * Z;
  rgb[2] = 0.0557 * X - 0.2040 * Y + 1.0570 * Z;
  for (int i = 0; i < 3; ++i)
    rgb[i] = rgb[i] < 0 ? 0 : rgb[i];
}

//! A transformation: 4x4, column-major
struct Mat{
  double m[16];

  static Mat identity(){
    Mat r;
    memset(r.m, 0, sizeof(r.m));
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1;
    return r;
  }
  double& at(int row, int col) {return m[col * 4 + row];}
  double at(int row, int col) const {return m[col * 4 + row];}

  Mat operator*(const Mat& o) const{
    Mat r;
    for (int c = 0; c < 4; ++c){
      for (int row = 0; row < 4; ++row){
        double s = 0;
        for (int k = 0; k < 4; ++k)
          s += at(row, k) * o.at(k, c);
        r.at(row, c) = s;
      }
    }
    return r;
  }

  double det3() const{
    return at(0, 0) * (at(1, 1) * at(2, 2) - at(1, 2) * at(2, 1))
         - at(0, 1) * (at(1, 0) * at(2, 2) - at(1, 2) * at(2, 0))
         + at(0, 2) * (at(1, 0) * at(2, 1) - at(1, 1) * at(2, 0));
  }

  //! the inverse of an affine transformation (the identity if it can't be inverted)
  Mat inverse() const{
    double d = det3();
    Mat r = identity();
    if (d == 0)
      return r;
    for (int i = 0; i < 3; ++i){
      for (int j = 0; j < 3; ++j){
        int i1 = (j + 1) % 3, i2 = (j + 2) % 3, j1 = (i + 1) % 3, j2 = (i + 2) % 3;
        r.at(i, j) = (at(i1, j1) * at(i2, j2) - at(i1, j2) * at(i2, j1)) / d;
      }
    }
    for (int i = 0; i < 3; ++i)
      r.at(i, 3) = -(r.at(i, 0) * at(0, 3) + r.at(i, 1) * at(1, 3) + r.at(i, 2) * at(2, 3));
    return r;
  }
};

//! Unreal's rotator (degrees: pitch about y, yaw about z, roll about x) as a matrix
/*! Its columns are where Unreal's x (forward), y (right) and z (up) axes go. */
Mat rotatorMatrix(double pitch, double yaw, double roll){
  double p = pitch * kPi / 180, y = yaw * kPi / 180, r = roll * kPi / 180;
  double sp = std::sin(p), cp = std::cos(p), sy = std::sin(y), cy = std::cos(y), sr = std::sin(r), cr = std::cos(r);
  Mat m = Mat::identity();
  m.at(0, 0) = cp * cy;
  m.at(1, 0) = cp * sy;
  m.at(2, 0) = sp;
  m.at(0, 1) = sr * sp * cy - cr * sy;
  m.at(1, 1) = sr * sp * sy + cr * cy;
  m.at(2, 1) = -sr * cp;
  m.at(0, 2) = -(cr * sp * cy + sr * sy);
  m.at(1, 2) = cy * sr - cr * sp * sy;
  m.at(2, 2) = cr * cp;
  return m;
}

//! a component's transformation relative to its parent: translation, rotation, scale (Unreal's space)
Mat relativeOf(const Object& component){
  const Value& location = component["RelativeLocation"];
  const Value& rotation = component["RelativeRotation"];
  const Value& scale = component["RelativeScale3D"];
  Mat m = rotatorMatrix(rotation["Pitch"].getFloat(), rotation["Yaw"].getFloat(), rotation["Roll"].getFloat());
  double s[3] = {scale.isNull() ? 1 : scale["X"].getFloat(1), scale.isNull() ? 1 : scale["Y"].getFloat(1), scale.isNull() ? 1 : scale["Z"].getFloat(1)};
  for (int c = 0; c < 3; ++c){
    for (int r = 0; r < 3; ++r)
      m.at(r, c) *= s[c];
  }
  m.at(0, 3) = location["X"].getFloat();
  m.at(1, 3) = location["Y"].getFloat();
  m.at(2, 3) = location["Z"].getFloat();
  return m;
}

//! Unreal's transformation in the engine's space
Mat toEngine(const Mat& u){
  static const int swap[3] = {0, 2, 1};
  Mat e = Mat::identity();
  for (int r = 0; r < 3; ++r){
    for (int c = 0; c < 3; ++c)
      e.at(r, c) = u.at(swap[r], swap[c]);
    e.at(r, 3) = u.at(swap[r], 3) * 0.01;
  }
  return e;
}

//! the transformation without its scale (a mirroring one keeps it in x)
Mat unscaled(const Mat& m){
  Mat r = m;
  bool mirrored = m.det3() < 0;
  for (int c = 0; c < 3; ++c){
    double len = std::sqrt(m.at(0, c) * m.at(0, c) + m.at(1, c) * m.at(1, c) + m.at(2, c) * m.at(2, c));
    double f = len > 0 ? 1 / len : 1;
    if (c == 0 && mirrored)
      f = -f;
    for (int row = 0; row < 3; ++row)
      r.at(row, c) = m.at(row, c) * f;
  }
  return r;
}

//! a light or camera node looks along its -z axis, up along y; Unreal's along x, up along z
Mat lookAlongX(){
  // a turn of -90 degrees about y: -z to x
  Mat m = Mat::identity();
  m.at(0, 0) = 0;
  m.at(2, 0) = 1;
  m.at(0, 2) = -1;
  m.at(2, 2) = 0;
  return m;
}

JsonValue vec3(double x, double y, double z){
  JsonValue v = JsonValue::array();
  v.append(tidy(x));
  v.append(tidy(y));
  v.append(tidy(z));
  return v;
}

//! sets a node's translation, rotation (a quaternion, w positive) and scale, as Level writes them (a mirror is a negative x scale)
void setTransform(JsonValue& node, const Mat& m){
  double s[3];
  for (int c = 0; c < 3; ++c)
    s[c] = std::sqrt(m.at(0, c) * m.at(0, c) + m.at(1, c) * m.at(1, c) + m.at(2, c) * m.at(2, c));
  if (m.det3() < 0)
    s[0] = -s[0];
  double r[3][3];
  for (int c = 0; c < 3; ++c){
    for (int row = 0; row < 3; ++row)
      r[row][c] = s[c] != 0 ? m.at(row, c) / s[c] : (row == c ? 1 : 0);
  }
  double q[4];
  double trace = r[0][0] + r[1][1] + r[2][2];
  if (trace > 0){
    double f = 0.5 / std::sqrt(trace + 1);
    q[0] = (r[2][1] - r[1][2]) * f;
    q[1] = (r[0][2] - r[2][0]) * f;
    q[2] = (r[1][0] - r[0][1]) * f;
    q[3] = 0.25 / f;
  }
  else if (r[0][0] > r[1][1] && r[0][0] > r[2][2]){
    double f = 2 * std::sqrt(1 + r[0][0] - r[1][1] - r[2][2]);
    q[0] = 0.25 * f;
    q[1] = (r[0][1] + r[1][0]) / f;
    q[2] = (r[0][2] + r[2][0]) / f;
    q[3] = (r[2][1] - r[1][2]) / f;
  }
  else if (r[1][1] > r[2][2]){
    double f = 2 * std::sqrt(1 + r[1][1] - r[0][0] - r[2][2]);
    q[0] = (r[0][1] + r[1][0]) / f;
    q[1] = 0.25 * f;
    q[2] = (r[1][2] + r[2][1]) / f;
    q[3] = (r[0][2] - r[2][0]) / f;
  }
  else{
    double f = 2 * std::sqrt(1 + r[2][2] - r[0][0] - r[1][1]);
    q[0] = (r[0][2] + r[2][0]) / f;
    q[1] = (r[1][2] + r[2][1]) / f;
    q[2] = 0.25 * f;
    q[3] = (r[1][0] - r[0][1]) / f;
  }
  double len = std::sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
  // as Level reads the numbers (a node's matrix of the pose) and writes them again (the pose
  // of that matrix), so the editor saves the level as it is
  NodePose pose;
  pose.translation = Vec3f(tidy(m.at(0, 3)), tidy(m.at(1, 3)), tidy(m.at(2, 3)));
  pose.rotation = Quaternion(tidy(q[0] / len), tidy(q[1] / len), tidy(q[2] / len), tidy(q[3] / len)).normalized();
  pose.scale = Vec3f(tidy(s[0]), tidy(s[1]), tidy(s[2]));
  pose = NodePose::fromMatrix(pose.toMatrix());
  Quaternion turn = pose.rotation;
  // q and -q are the same: the first part that isn't 0 (w, x, y, z) positive, as Level writes it
  float parts[4] = {tidy(turn.w), tidy(turn.x), tidy(turn.y), tidy(turn.z)};
  float first = 0;
  for (float part : parts){
    if (part != 0){
      first = part;
      break;
    }
  }
  if (first < 0)
    turn = Quaternion(-turn.x, -turn.y, -turn.z, -turn.w);
  node.set("translation", vec3(pose.translation.x, pose.translation.y, pose.translation.z));
  JsonValue& rotation = node.set("rotation", JsonValue::array());
  rotation.append(tidy(turn.x));
  rotation.append(tidy(turn.y));
  rotation.append(tidy(turn.z));
  rotation.append(tidy(turn.w));
  node.set("scale", vec3(pose.scale.x, pose.scale.y, pose.scale.z));
}

//! A level node being made
struct Node{
  JsonValue json;
  //! in the engine's space
  Mat world = Mat::identity();
  std::vector<size_t> children;
  bool camera = false;
};

//! The import of one level
class LevelImport{
public:
  LevelImport(const Package& package, LevelAssets& assets, const ImportOptions& options, LevelReport& report)
    : package_(package), assets_(assets), options_(options), report_(report) {}

  bool run(JsonValue& level, std::string& error);

private:
  //! an export's object (0-based), read once
  const Object& object(size_t index){
    auto found = objects_.find(index);
    if (found != objects_.end())
      return found->second;
    Object& o = objects_[index];
    package_.readObject(index, o);
    return o;
  }
  //! the object of a reference to an export; nullptr for others
  const Object* objectOf(int32_t ref){
    if (ref <= 0 || (size_t)ref > package_.getExports().size())
      return nullptr;
    return &object((size_t)ref - 1);
  }
  std::string classOf(int32_t ref) const{
    const Export* e = package_.getExport(ref);
    return e ? package_.getClassName(*e) : std::string();
  }
  //! a component's transformation in the level (Unreal's space), along its parents
  Mat worldOf(int32_t component, int depth = 0){
    const Object* o = objectOf(component);
    if (!o || depth > 64)
      return Mat::identity();
    Mat relative = relativeOf(*o);
    int32_t parent = (*o)["AttachParent"].object();
    if (parent > 0 && parent != component)
      return worldOf(parent, depth + 1) * relative;
    return relative;
  }
  size_t add(Node node){
    nodes_.push_back(std::move(node));
    return nodes_.size() - 1;
  }
  //! the folder node of an outliner path ("Lights/Rect"); kNone for none (the top)
  size_t folder(const std::string& path);
  void place(size_t node, const std::string& folderPath);
  void note(const std::string& text) {notes_.insert(text);}
  void leftOut(const std::string& what) {++leftOut_[what];}
  //! a model node of a static mesh component (or a foliage instance of it); false if its mesh isn't imported
  bool meshNode(const Object& component, const std::string& name, const Mat& world, Node& node);
  std::string materialName(const std::string& material);
  void light(const std::string& cls, const Object& component, const std::string& name, const Mat& world, Node& node);
  void foliage(size_t actor, const std::string& name, const Mat& world, Node& node);
  JsonValue write(size_t node, const Mat& parentWorld);

  const Package& package_;
  LevelAssets& assets_;
  const ImportOptions& options_;
  LevelReport& report_;
  std::map<size_t, Object> objects_;
  std::vector<Node> nodes_;
  std::vector<size_t> top_;
  std::map<std::string, size_t> folders_;
  std::map<std::string, LevelModel> models_;
  std::map<std::string, std::string> materialNames_;
  std::set<std::string> usedNames_;
  JsonValue materials_ = JsonValue::array();
  std::set<std::string> notes_;
  std::map<std::string, int> leftOut_;
  int mirrored_ = 0;
  int rectLights_ = 0;
  //! the level's sky light (the first one's); null: none
  JsonValue sky_;
};

size_t LevelImport::folder(const std::string& path){
  if (path.empty() || path == "None")
    return kNone;
  auto found = folders_.find(path);
  if (found != folders_.end())
    return found->second;
  size_t slash = path.rfind('/');
  size_t parent = slash == std::string::npos ? kNone : folder(path.substr(0, slash));
  Node node;
  node.json = JsonValue::object();
  node.json.set("name", slash == std::string::npos ? path : path.substr(slash + 1));
  node.json.set("type", "empty");
  size_t index = add(std::move(node));
  if (parent == kNone)
    top_.push_back(index);
  else
    nodes_[parent].children.push_back(index);
  folders_[path] = index;
  return index;
}

void LevelImport::place(size_t node, const std::string& folderPath){
  size_t parent = folder(folderPath);
  if (parent == kNone)
    top_.push_back(node);
  else
    nodes_[parent].children.push_back(node);
}

std::string LevelImport::materialName(const std::string& material){
  auto found = materialNames_.find(material);
  if (found != materialNames_.end())
    return found->second;
  JsonValue json = assets_.material(material);
  // unique among the level's materials, as Level::renameMaterial makes them
  std::string base = json["name"].getString().empty() ? std::string("Material") : json["name"].getString();
  std::string name = base;
  for (int n = 2; usedNames_.count(name); ++n)
    name = base + " " + std::to_string(n);
  usedNames_.insert(name);
  json.set("name", name);
  materials_.append(json);
  return materialNames_[material] = name;
}

bool LevelImport::meshNode(const Object& component, const std::string& name, const Mat& world, Node& node){
  int32_t meshRef = component["StaticMesh"].object();
  if (meshRef == 0){
    leftOut("static mesh actors without a mesh");
    return false;
  }
  std::string mesh = assetPath(package_.getObjectPath(meshRef));
  auto found = models_.find(mesh);
  if (found == models_.end()){
    LevelModel model;
    std::string why;
    if (!assets_.model(mesh, model, why))
      model.file.clear();
    if (model.file.empty())
      note("its mesh " + mesh + " is left out: " + (why.empty() ? std::string("it isn't imported") : why));
    found = models_.emplace(mesh, model).first;
  }
  const LevelModel& model = found->second;
  if (model.file.empty()){
    leftOut("copies of meshes that aren't imported");
    return false;
  }
  node.json = JsonValue::object();
  node.json.set("name", name);
  node.json.set("type", "model");
  node.json.set("model", model.file);
  node.world = toEngine(world);
  if (node.world.det3() < 0)
    ++mirrored_;
  // the materials put in place of the mesh's
  JsonValue slots = JsonValue::array();
  const std::vector<Value>& overrides = component["OverrideMaterials"].elements();
  for (size_t i = 0; i < overrides.size(); ++i){
    int32_t ref = overrides[i].object();
    if (ref == 0)
      continue;
    std::string material = assetPath(package_.getObjectPath(ref));
    if (i < model.slotMaterials.size() && model.slotMaterials[i] == material)
      continue;
    if (i >= model.levelSlots.size() || model.levelSlots[i] < 0){
      note("a copy of " + lastPart(mesh) + " puts " + lastPart(material) + " into its slot " + std::to_string(i) + ", which has no triangles");
      continue;
    }
    JsonValue slot = JsonValue::object();
    slot.set("slot", model.levelSlots[i]);
    slot.set("material", materialName(material));
    slots.append(slot);
  }
  JsonValue properties = JsonValue::object();
  if (!component["Mobility"].isNull() && bareEnum(component["Mobility"]) != "Static"){
    std::string mobility = bareEnum(component["Mobility"]);
    for (char& c : mobility)
      c = (char)tolower((unsigned char)c);
    properties.set("mobility", mobility);
  }
  if (slots.size() > 0)
    node.json.set("materials", slots);
  if (properties.size() > 0)
    node.json.set("properties", properties);
  return true;
}

void LevelImport::light(const std::string& cls, const Object& c, const std::string& name, const Mat& world, Node& node){
  bool directional = cls == "DirectionalLightComponent";
  bool spot = cls == "SpotLightComponent";
  bool rect = cls == "RectLightComponent";
  bool sky = cls == "SkyLightComponent";
  // the colour: an sRGB colour (255 each by default) times a black body's
  double color[3] = {1, 1, 1};
  const Value& lightColor = c["LightColor"];
  if (!lightColor.isNull()){
    color[0] = linearOf(lightColor["R"].getInt(255) / 255.0);
    color[1] = linearOf(lightColor["G"].getInt(255) / 255.0);
    color[2] = linearOf(lightColor["B"].getInt(255) / 255.0);
  }
  if (c["bUseTemperature"].getBool()){
    double t[3];
    temperatureColor(c["Temperature"].getFloat(6500), t);
    for (int i = 0; i < 3; ++i)
      color[i] *= t[i];
  }
  double brightest = (std::max)(color[0], (std::max)(color[1], color[2]));
  if (brightest > 0){
    for (double& v : color)
      v /= brightest;
  }
  // Unreal's defaults: 10 lux for the sun, 1 for the sky, 5000 unitless for the others
  double intensity = c["Intensity"].getFloat(directional ? 10 : sky ? 1 : 5000);
  std::string mobility = c["Mobility"].isNull() ? std::string("Stationary") : bareEnum(c["Mobility"]);
  for (char& ch : mobility)
    ch = (char)tolower((unsigned char)ch);
  JsonValue properties = JsonValue::object();
  node.json = JsonValue::object();
  node.json.set("name", name);
  if (sky){
    // the level's sky light; a plain node keeps Unreal's values. The sky's radiance in the units the
    // lights have: a sun of pi lux lights a surface as a sky of radiance 1 does
    double lit = intensity * brightest * options_.lightScale * kPi;
    if (sky_.isNull() && lit > 0){
      sky_ = JsonValue::object();
      sky_.set("color", vec3(srgbOf(color[0]), srgbOf(color[1]), srgbOf(color[2])));
      sky_.set("strength", tidy(lit));
      note("the sky light " + name + " is the level's sky light, as from an evenly white sky: what it captured isn't taken");
    }
    else if (lit > 0)
      note("more than one sky light: " + name + " only keeps its values");
    node.json.set("type", "empty");
    node.world = toEngine(world);
    properties.set("light", "sky");
    properties.set("intensity", numberText(intensity));
    properties.set("color", numberText(srgbOf(color[0])) + " " + numberText(srgbOf(color[1])) + " " + numberText(srgbOf(color[2])));
    properties.set("mobility", mobility);
    node.json.set("properties", properties);
    return;
  }
  node.json.set("type", "light");
  node.world = unscaled(toEngine(world)) * lookAlongX();
  JsonValue desc = JsonValue::object();
  desc.set("type", directional ? "directional" : spot || rect ? "spot" : "point");
  double scale = options_.lightScale;
  if (directional){
    // lux
    double lit = intensity * brightest * scale;
    if (lit > 1)
      note("the light " + name + " is brighter (" + numberText(lit) + ") than the engine's lights go: white");
    double f = lit > 1 ? 1 : lit;
    desc.set("color", vec3(srgbOf(color[0] * f), srgbOf(color[1] * f), srgbOf(color[2] * f)));
    properties.set("intensity", numberText(intensity));
  }
  else{
    // candelas: from unitless (625 to a candela) or lumens (spread over the sphere, or the half space of a rect light)
    std::string units = c["IntensityUnits"].isNull() ? std::string("Unitless") : bareEnum(c["IntensityUnits"]);
    double candelas = units == "Candelas" ? intensity : units == "Lumens" ? intensity / (rect ? kPi : 4 * kPi) : intensity / 625;
    // the engine's falloff 1/(1 + a d^2) with the colour at most white: far from the light it is
    // the inverse square of the candelas at lightScale's brightness of a lux
    double reach = candelas * brightest * scale;
    if (reach <= 0){
      note("the light " + name + " has no intensity: black");
      desc.set("color", vec3(0, 0, 0));
      desc.set("attenuation", 1.0f);
    }
    else{
      desc.set("color", vec3(srgbOf(color[0]), srgbOf(color[1]), srgbOf(color[2])));
      desc.set("attenuation", tidy(1 / reach));
    }
    // where it ends, with Unreal's window on the falloff
    desc.set("radius", tidy(c["AttenuationRadius"].getFloat(1000) * 0.01));
    if (spot)
      desc.set("cutoff", tidy(c["OuterConeAngle"].getFloat(44)));
    else if (rect){
      // the barn doors narrow the light; without them it fills the half space before it
      double doors = c["BarnDoorLength"].getFloat(20) > 0 ? c["BarnDoorAngle"].getFloat(88) : 90;
      desc.set("cutoff", tidy(doors < 1 ? 1 : doors > 90 ? 90 : doors));
      ++rectLights_;
    }
    properties.set("intensity", numberText(candelas));
    if (rect){
      properties.set("sourceWidth", numberText(c["SourceWidth"].getFloat(64) * 0.01));
      properties.set("sourceHeight", numberText(c["SourceHeight"].getFloat(64) * 0.01));
    }
  }
  bool castShadows = c["CastShadows"].getBool(true);
  if (castShadows)
    desc.set("castShadows", true);
  // static lights are baked; stationary ones bake their bounced light, their direct light stays real-time
  if (mobility == "static")
    desc.set("mobility", "static");
  else if (mobility == "stationary")
    desc.set("mobility", "mixed");
  // the source's size, for the baked shadows' softness: the sun's angular radius in degrees, a bulb's radius
  double source;
  if (directional)
    source = c["LightSourceAngle"].getFloat(0.5357f) / 2;
  else if (rect)
    source = std::sqrt(c["SourceWidth"].getFloat(64) * 0.01 * c["SourceHeight"].getFloat(64) * 0.01 / kPi);
  else
    source = c["SourceRadius"].getFloat(0) * 0.01;
  double defaultSource = directional ? CGE::Light::kDefaultSunRadius : 0;
  if (std::fabs(source - defaultSource) > 1e-3)
    desc.set("sourceRadius", tidy(source));
  node.json.set("light", desc);
  properties.set("mobility", mobility);
  properties.set("castShadows", castShadows ? "true" : "false");
  node.json.set("properties", properties);
}

void LevelImport::foliage(size_t actor, const std::string& name, const Mat& world, Node& node){
  node.json = JsonValue::object();
  node.json.set("name", name);
  node.json.set("type", "empty");
  node.world = toEngine(world);
  const std::vector<Export>& exports = package_.getExports();
  const std::vector<uint8_t>& data = package_.getData();
  for (size_t i = 0; i < exports.size(); ++i){
    if (exports[i].outer != (int32_t)actor + 1)
      continue;
    std::string cls = package_.getClassName(exports[i]);
    if (cls.find("InstancedStaticMeshComponent") == std::string::npos)
      continue;
    const Object& c = object(i);
    Mat componentWorld = worldOf((int32_t)i + 1);
    // the instances' transformations, in the class's own data: the element size (a
    // 4x4 matrix of floats, 64 bytes) and the count, then the matrices
    int64_t start = c.nativeOffset, end = c.nativeOffset + c.nativeSize;
    if (start < 0 || end > (int64_t)data.size())
      continue;
    auto i32 = [&](int64_t at){
      int32_t v;
      memcpy(&v, &data[(size_t)at], 4);
      return v;
    };
    auto f32 = [&](int64_t at){
      float v;
      memcpy(&v, &data[(size_t)at], 4);
      return (double)v;
    };
    int64_t found = -1;
    int32_t count = 0;
    for (int64_t at = start; at + 8 <= end && found < 0; ++at){
      int32_t n = i32(at + 4);
      if (i32(at) != 64 || n <= 0 || at + 8 + (int64_t)n * 64 > end)
        continue;
      bool matrices = true;
      for (int32_t k = 0; k < n && matrices; ++k){
        int64_t m = at + 8 + (int64_t)k * 64;
        matrices = f32(m + 12) == 0 && f32(m + 28) == 0 && f32(m + 44) == 0 && f32(m + 60) == 1;
      }
      if (matrices){
        found = at + 8;
        count = n;
      }
    }
    std::string mesh = lastPart(assetPath(package_.getObjectPath(c["StaticMesh"].object())));
    if (found < 0){
      if (c["NumBuiltInstances"].getInt() > 0 || c["InstanceReorderTable"].elements().size() > 0)
        note("the foliage of " + mesh + ": its instances can't be read");
      continue;
    }
    Node group;
    group.json = JsonValue::object();
    group.json.set("name", mesh);
    group.json.set("type", "empty");
    group.world = toEngine(componentWorld);
    for (int32_t k = 0; k < count; ++k){
      // Unreal's matrices are row-major for row vectors: the same numbers column-major for column vectors
      Mat instance;
      for (int e = 0; e < 16; ++e)
        instance.m[e] = f32(found + (int64_t)k * 64 + e * 4);
      Node copy;
      if (meshNode(c, mesh, componentWorld * instance, copy))
        group.children.push_back(add(std::move(copy)));
    }
    if (!group.children.empty())
      node.children.push_back(add(std::move(group)));
  }
}

JsonValue LevelImport::write(size_t index, const Mat& parentWorld){
  Node& node = nodes_[index];
  JsonValue json = JsonValue::object();
  // Level's order of the members
  const JsonValue& j = node.json;
  json.set("name", j["name"]);
  json.set("type", j["type"]);
  if (j.has("model"))
    json.set("model", j["model"]);
  setTransform(json, parentWorld.inverse() * node.world);
  for (const char* member : {"light", "camera", "materials", "properties"}){
    if (j.has(member))
      json.set(member, j[member]);
  }
  if (!node.children.empty()){
    JsonValue& children = json.set("children", JsonValue::array());
    for (size_t child : node.children)
      children.append(write(child, node.world));
  }
  return json;
}

bool LevelImport::run(JsonValue& level, std::string& error){
  const std::vector<Export>& exports = package_.getExports();
  int32_t persistent = 0;
  for (size_t i = 0; i < exports.size() && persistent == 0; ++i){
    if (package_.getClassName(exports[i]) == "Level")
      persistent = (int32_t)i + 1;
  }
  if (persistent == 0){
    error = "has no level";
    return false;
  }
  const Object& levelObject = object((size_t)persistent - 1);
  std::map<size_t, size_t> actorNodes;
  std::vector<std::pair<size_t, int32_t>> attached;
  for (size_t i = 0; i < exports.size(); ++i){
    if (exports[i].outer != persistent)
      continue;
    const Object& actor = object(i);
    int32_t root = actor["RootComponent"].object();
    if (root <= 0)
      continue;
    std::string cls = package_.getClassName(exports[i]);
    std::string name = actor["ActorLabel"].getString().empty() ? exports[i].name : actor["ActorLabel"].getString();
    Node node;
    // the component that is the actor: its mesh, light or camera
    int32_t main = root;
    for (const char* member : {"StaticMeshComponent", "LightComponent", "CameraComponent"}){
      if (actor[member].object() > 0){
        main = actor[member].object();
        break;
      }
    }
    std::string mainClass = classOf(main);
    const Object* component = objectOf(main);
    if (!component)
      continue;
    Mat world = worldOf(main);
    bool made = false;
    if (cls == "StaticMeshActor" && mainClass.find("StaticMeshComponent") != std::string::npos)
      made = meshNode(*component, name, world, node);
    else if (mainClass == "PointLightComponent" || mainClass == "SpotLightComponent" || mainClass == "RectLightComponent" ||
             mainClass == "DirectionalLightComponent" || mainClass == "SkyLightComponent"){
      light(mainClass, *component, name, world, node);
      made = true;
    }
    else if (mainClass == "CineCameraComponent" || mainClass == "CameraComponent"){
      // Unreal's field of view is the horizontal one
      double horizontal = (*component)["CurrentHorizontalFOV"].getFloat((*component)["FieldOfView"].getFloat(90));
      double aspect = (*component)["AspectRatio"].getFloat(16.0 / 9.0);
      if (bareEnum((*component)["ProjectionMode"]) == "Orthographic")
        note("the camera " + name + " is orthographic: perspective");
      double vertical = 2 * std::atan(std::tan(horizontal * kPi / 360) / (aspect > 0 ? aspect : 16.0 / 9.0)) * 180 / kPi;
      node.json = JsonValue::object();
      node.json.set("name", name);
      node.json.set("type", "camera");
      JsonValue desc = JsonValue::object();
      desc.set("fov", tidy(vertical));
      desc.set("near", 0.1f);
      desc.set("far", 1000.0f);
      node.json.set("camera", desc);
      node.world = unscaled(toEngine(world)) * lookAlongX();
      node.camera = true;
      made = true;
    }
    else if (cls == "InstancedFoliageActor"){
      foliage(i, name, world, node);
      made = true;
    }
    else if (cls == "PlayerStart" || cls == "TargetPoint" || cls == "Note"){
      // markers of places
      node.json = JsonValue::object();
      node.json.set("name", name);
      node.json.set("type", "empty");
      node.world = unscaled(toEngine(world));
      made = true;
    }
    else
      leftOut(cls);
    if (!made)
      continue;
    size_t index = add(std::move(node));
    actorNodes[i] = index;
    // an actor attached to another goes below it
    const Object* rootObject = objectOf(root);
    int32_t parentComponent = rootObject ? (*rootObject)["AttachParent"].object() : 0;
    const Export* parentExport = package_.getExport(parentComponent);
    if (parentExport && parentExport->outer > 0 && parentExport->outer != (int32_t)i + 1)
      attached.push_back({index, parentExport->outer});
    else
      place(index, actor["FolderPath"].getString());
  }
  for (const auto& entry : attached){
    auto parent = actorNodes.find((size_t)entry.second - 1);
    if (parent != actorNodes.end())
      nodes_[parent->second].children.push_back(entry.first);
    else
      top_.push_back(entry.first);
  }

  // the first camera, depth first, is the start camera
  std::vector<size_t> stack(top_.rbegin(), top_.rend());
  while (!stack.empty()){
    size_t n = stack.back();
    stack.pop_back();
    if (nodes_[n].camera){
      JsonValue desc = nodes_[n].json["camera"];
      desc.set("start", true);
      nodes_[n].json.set("camera", desc);
      break;
    }
    for (auto it = nodes_[n].children.rbegin(); it != nodes_[n].children.rend(); ++it)
      stack.push_back(*it);
  }

  level = JsonValue::object();
  level.set("format", "CGE level");
  level.set("version", CGE::Level::FILE_VERSION);
  level.set("materials", materials_);
  level.set("models", JsonValue::array());
  if (!sky_.isNull())
    level.set("sky", sky_);
  JsonValue& list = level.set("nodes", JsonValue::array());
  for (size_t n : top_)
    list.append(write(n, Mat::identity()));

  if (rectLights_ > 0)
    note("rect lights made spot lights: " + std::to_string(rectLights_));
  if (mirrored_ > 0)
    note("copies mirrored by a negative scale: " + std::to_string(mirrored_));
  if (levelObject["MapBuildData"].object() != 0)
    note("its baked lighting (lightmaps, shadow maps) is left out");
  std::string counts;
  for (const auto& entry : leftOut_)
    counts += (counts.empty() ? "" : ", ") + entry.first + " (" + std::to_string(entry.second) + ")";
  if (!counts.empty())
    note("left out: " + counts);
  report_.notes.assign(notes_.begin(), notes_.end());
  return true;
}

}

bool importLevel(const Package& package, LevelAssets& assets, const ImportOptions& options, JsonValue& level, LevelReport& report, std::string& error){
  report = LevelReport();
  LevelImport import(package, assets, options, report);
  return import.run(level, error);
}

}
}
