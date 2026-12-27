// Importing a Godot 4 project's 3D scenes as glTF models and CGE levels
// (importer.h says what is done how). Written from Godot's documentation of
// its file formats and the files themselves, without Godot's code.
//
// The order: the project's scenes are read and sorted into models and
// levels; each chosen model scene is written as a glTF model (its meshes from
// the glTF files they were imported from, or made for Godot's primitive
// meshes, with the scene's materials, whose images are copied when a
// material first uses them); each chosen level is written as a CGE level,
// bringing the models it places; then the other files are copied.

#include "importer.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <memory>
#include <set>

#include "resource.h"
#include "../unreal/package.h"
#include "../../image/image.h"
#include "../../image/loader.h"
#include "../../io/json.h"
#include "../../math/matrix.h"
#include "../../mesh/animation.h"
#include "../../mesh/mesh.h"
#include "../../mesh/model.h"
#include "../../mesh/modelfile.h"
#include "../../renderer/level.h"
#include "../../renderer/material.h"
#include "../../renderer/scenenode.h"

namespace CGE{
namespace Godot{

namespace{

namespace fs = std::filesystem;

const double kPi = 3.14159265358979323846;

double linearOf(double srgb){
  return srgb <= 0.04045 ? srgb / 12.92 : std::pow((srgb + 0.055) / 1.055, 2.4);
}

double srgbOf(double linear){
  return linear <= 0.0031308 ? linear * 12.92 : 1.055 * std::pow(linear, 1 / 2.4) - 0.055;
}

fs::path utf8Path(const std::string& s){
  return fs::path(std::u8string(s.begin(), s.end()));
}

std::string utf8String(const fs::path& p){
  std::u8string s = p.generic_u8string();
  return std::string(s.begin(), s.end());
}

std::string lower(std::string s){
  for (char& c : s)
    c = (char)tolower((unsigned char)c);
  return s;
}

//! a file's extension in lower case, with its dot ("x/a.PNG" is ".png"); empty if there is none
std::string extOf(const std::string& file){
  size_t slash = file.rfind('/');
  size_t dot = file.rfind('.');
  if (dot == std::string::npos || (slash != std::string::npos && dot < slash))
    return std::string();
  return lower(file.substr(dot));
}

//! a file without its extension ("x/a.tscn" is "x/a")
std::string withoutExt(const std::string& file){
  std::string ext = extOf(file);
  return file.substr(0, file.size() - ext.size());
}

//! a file's name without its folder and extension
std::string stemOf(const std::string& file){
  std::string base = withoutExt(file);
  size_t slash = base.rfind('/');
  return slash == std::string::npos ? base : base.substr(slash + 1);
}

//! a file's folder, with '/' at the end (or empty)
std::string folderOf(const std::string& file){
  size_t slash = file.rfind('/');
  return slash == std::string::npos ? std::string() : file.substr(0, slash + 1);
}

//! a name as Godot makes resource and node names of a glTF file's: '.', ':', '@', '/', '"' and '%' are '_'
std::string godotName(std::string name){
  for (char& c : name){
    if (c == '.' || c == ':' || c == '@' || c == '/' || c == '"' || c == '%')
      c = '_';
  }
  return name;
}

//! a name as a part of a file name: letters, digits, '-' and '_'; others are '_'
std::string fileName(std::string name){
  for (char& c : name){
    unsigned char u = (unsigned char)c;
    if (!(isalnum(u) || c == '-' || c == '_' || u >= 0x80))
      c = '_';
  }
  return name.empty() ? std::string("node") : name;
}

bool isImage(const std::string& ext){
  return ext == ".png" || ext == ".jpg" || ext == ".jpeg";
}

bool isGltf(const std::string& ext){
  return ext == ".gltf" || ext == ".glb";
}

//! the files copied as they are (without a selection)
bool isCopied(const std::string& ext){
  return isImage(ext) || ext == ".wav" || ext == ".ogg" || ext == ".mp3" || ext == ".flac" || ext == ".ttf" || ext == ".otf";
}

//! a number with six digits, as the levels keep them (and 0 for tiny ones)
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

std::string numberText(double value){
  return JsonValue(tidy(value)).write(0);
}

JsonValue vec3(double x, double y, double z){
  JsonValue v = JsonValue::array();
  v.append(tidy(x));
  v.append(tidy(y));
  v.append(tidy(z));
  return v;
}

//! a Transform3D's matrix (its basis row by row, then the origin); identity if it isn't one
Matrix matrixOf(const Value& transform){
  std::vector<double> n;
  if (!transform.isConstruct("Transform3D") || !transform.getNumbers(n) || n.size() != 12)
    return Matrix(Matrix::Identity);
  float e[16] = {0};
  for (int r = 0; r < 3; ++r){
    for (int c = 0; c < 3; ++c)
      e[c * 4 + r] = (float)n[(size_t)(r * 3 + c)];
    e[12 + r] = (float)n[(size_t)(9 + r)];
  }
  e[15] = 1;
  return Matrix(e);
}

//! the translation, rotation and scale of a level node (as Level writes them)
void setTransform(JsonValue& node, const Matrix& m){
  NodePose pose = NodePose::fromMatrix(m);
  Quaternion q = pose.rotation.normalized();
  // q and -q are the same: the first part that isn't 0 (w, x, y, z) positive
  float parts[4] = {tidy(q.w), tidy(q.x), tidy(q.y), tidy(q.z)};
  for (float part : parts){
    if (part != 0){
      if (part < 0)
        q = Quaternion(-q.x, -q.y, -q.z, -q.w);
      break;
    }
  }
  node.set("translation", vec3(pose.translation.x, pose.translation.y, pose.translation.z));
  JsonValue& rotation = node.set("rotation", JsonValue::array());
  rotation.append(tidy(q.x));
  rotation.append(tidy(q.y));
  rotation.append(tidy(q.z));
  rotation.append(tidy(q.w));
  node.set("scale", vec3(pose.scale.x, pose.scale.y, pose.scale.z));
}

//! a colour's numbers (r, g, b, a); def where it isn't a Color
std::vector<double> colorOf(const Value& v, std::vector<double> def){
  std::vector<double> n;
  if (v.isConstruct("Color") && v.getNumbers(n) && (n.size() == 3 || n.size() == 4)){
    if (n.size() == 3)
      n.push_back(1);
    return n;
  }
  return def;
}

// ---------------------------------------------------------------------------
// the project's files

//! A Godot project: its files below the folder of its project.godot, in a folder or a zip
class Project{
public:
  bool open(const std::string& source, std::string& error){
    std::string src = source;
    fs::path path = utf8Path(source);
    std::error_code ec;
    if (!fs::is_directory(path, ec) && lower(utf8String(path.filename())) == "project.godot")
      src = utf8String(path.parent_path());
    if (!files_.open(src)){
      error = source + " is neither a folder nor a zip archive";
      return false;
    }
    // the project.godot nearest the top, at most one folder down
    bool found = false;
    for (const std::string& f : files_.getFiles()){
      size_t slash = f.rfind('/');
      std::string name = slash == std::string::npos ? f : f.substr(slash + 1);
      if (lower(name) != "project.godot" || std::count(f.begin(), f.end(), '/') > 1)
        continue;
      std::string dir = f.substr(0, f.size() - name.size());
      if (!found || dir.size() < root_.size()){
        root_ = dir;
        projectFile_ = f;
        found = true;
      }
    }
    if (!found){
      error = source + " has no Godot project (no project.godot)";
      return false;
    }
    for (const std::string& f : files_.getFiles()){
      if (f.compare(0, root_.size(), root_) != 0 || f.size() == root_.size())
        continue;
      std::string rel = f.substr(root_.size());
      // Godot's cache (.godot), and other folders and files starting with '.'
      if (rel[0] == '.' || rel.find("/.") != std::string::npos)
        continue;
      files_by_rel_.push_back(rel);
    }
    std::sort(files_by_rel_.begin(), files_by_rel_.end());
    if (fs::is_directory(utf8Path(src), ec))
      folder_ = utf8String(utf8Path(src) / utf8Path(root_));
    return true;
  }

  //! the project's files, relative to its folder ("props/rock.tscn"), sorted
  const std::vector<std::string>& files() const {return files_by_rel_;}

  bool has(const std::string& rel) const{
    return std::binary_search(files_by_rel_.begin(), files_by_rel_.end(), rel);
  }

  bool read(const std::string& rel, std::vector<uint8_t>& data){
    return files_.read(root_ + rel, data);
  }

  //! the project's folder in the file system ('/' at the end); empty for a zip
  const std::string& folder() const {return folder_;}

  //! project.godot's text
  bool readProjectFile(TextResource& res, std::string& error){
    std::vector<uint8_t> data;
    if (!files_.read(projectFile_, data)){
      error = "can't be read";
      return false;
    }
    return res.parse(std::string(data.begin(), data.end()), error);
  }

private:
  Unreal::ProjectFiles files_;
  std::string root_;
  std::string projectFile_;
  std::vector<std::string> files_by_rel_;
  std::string folder_;
};

//! res://path as a project file ("props/rock.tscn"); empty if it isn't a res:// path
std::string relOf(const std::string& res){
  if (res.compare(0, 6, "res://") != 0)
    return std::string();
  return res.substr(6);
}

std::string resOf(const std::string& rel){
  return "res://" + rel;
}

// ---------------------------------------------------------------------------
// Godot's primitive meshes

//! Triangles of one surface, each corner a vertex of its own position, normal and texture coordinates
class ShapeBuilder{
public:
  int vertex(const Vec3f& p, Vec3f n, float u, float v){
    if (n.length() > 0)
      n.normalize();
    positions_.push_back(p);
    normals_.push_back(n);
    uvs_.push_back(u);
    uvs_.push_back(v);
    return (int)positions_.size() - 1;
  }

  //! a triangle facing along its corners' normals (turned if it doesn't); none if its corners are (nearly) in a line
  void triangle(int a, int b, int c){
    Vec3f ab = positions_[(size_t)b] - positions_[(size_t)a];
    Vec3f ac = positions_[(size_t)c] - positions_[(size_t)a];
    Vec3f face = ab.cross(ac);
    // the sine of the angle at a, so the size of the shape doesn't matter: a
    // sliver's facing would be rounding (a pole's ring, two corners at one place)
    if (face.length() <= 1e-5f * ab.length() * ac.length())
      return;
    Vec3f n = normals_[(size_t)a] + normals_[(size_t)b] + normals_[(size_t)c];
    if (face.dot(n) < 0)
      std::swap(b, c);
    indices_.push_back(a);
    indices_.push_back(b);
    indices_.push_back(c);
  }

  //! a quad of four corners in order around it
  void quad(int a, int b, int c, int d){
    triangle(a, b, c);
    triangle(a, c, d);
  }

  //! the mesh, without materials or submeshes
  std::unique_ptr<Mesh> build(const std::string& name) const{
    std::unique_ptr<Mesh> mesh(new Mesh());
    mesh->setName(name);
    for (size_t i = 0; i < positions_.size(); ++i){
      mesh->addVertex(positions_[i].x, positions_[i].y, positions_[i].z);
      mesh->addNormal(normals_[i].x, normals_[i].y, normals_[i].z);
      // v from the top, as glTF has it; addTexCoord takes it from the bottom
      mesh->addTexCoord(uvs_[2 * i], 1 - uvs_[2 * i + 1]);
    }
    for (size_t t = 0; t + 2 < indices_.size(); t += 3){
      int a = indices_[t], b = indices_[t + 1], c = indices_[t + 2];
      mesh->addTriangle(a, b, c, a, b, c, a, b, c);
    }
    return mesh;
  }

  bool empty() const {return indices_.empty();}

private:
  std::vector<Vec3f> positions_;
  std::vector<Vec3f> normals_;
  std::vector<float> uvs_;
  std::vector<int> indices_;
};

//! a flat rectangle: centre, the axes along its width (u) and height (v, from the top), its normal
void addRect(ShapeBuilder& b, const Vec3f& centre, const Vec3f& uAxis, const Vec3f& vAxis, const Vec3f& normal){
  int a = b.vertex(centre - uAxis - vAxis, normal, 0, 0);
  int c = b.vertex(centre + uAxis - vAxis, normal, 1, 0);
  int d = b.vertex(centre + uAxis + vAxis, normal, 1, 1);
  int e = b.vertex(centre - uAxis + vAxis, normal, 0, 1);
  b.quad(a, c, d, e);
}

//! rings of a round shape: radius and height per ring (top first), normals' y slope, from v0 to v1
void addRings(ShapeBuilder& b, int segments, const std::vector<float>& radii, const std::vector<float>& heights,
              const std::vector<Vec3f>& ringNormals, float v0, float v1){
  // ringNormals: (radial part, y) per ring, x the radial factor
  size_t rings = radii.size();
  std::vector<std::vector<int>> ids(rings);
  for (size_t r = 0; r < rings; ++r){
    float v = rings > 1 ? v0 + (v1 - v0) * (float)r / (float)(rings - 1) : v0;
    for (int s = 0; s <= segments; ++s){
      double a = 2 * kPi * s / segments;
      float x = (float)std::sin(a), z = (float)std::cos(a);
      Vec3f n(x * ringNormals[r].x, ringNormals[r].y, z * ringNormals[r].x);
      ids[r].push_back(b.vertex(Vec3f(x * radii[r], heights[r], z * radii[r]), n, (float)s / segments, v));
    }
  }
  for (size_t r = 0; r + 1 < rings; ++r){
    for (int s = 0; s < segments; ++s)
      b.quad(ids[r][(size_t)s], ids[r + 1][(size_t)s], ids[r + 1][(size_t)s + 1], ids[r][(size_t)s + 1]);
  }
}

//! a flat round cap at height y, facing up or down
void addCap(ShapeBuilder& b, int segments, float radius, float y, bool up){
  if (radius <= 0)
    return;
  Vec3f n(0, up ? 1.0f : -1.0f, 0);
  int centre = b.vertex(Vec3f(0, y, 0), n, 0.5f, 0.5f);
  std::vector<int> ring;
  for (int s = 0; s <= segments; ++s){
    double a = 2 * kPi * s / segments;
    float x = (float)std::sin(a), z = (float)std::cos(a);
    ring.push_back(b.vertex(Vec3f(x * radius, y, z * radius), n, 0.5f + x * 0.5f, 0.5f + z * 0.5f));
  }
  for (int s = 0; s < segments; ++s)
    b.triangle(centre, ring[(size_t)s], ring[(size_t)s + 1]);
}

//! the part of an ellipsoid (radius, half height) between the angles from the top, a0 to a1, moved up by y
void addEllipsoid(ShapeBuilder& b, int segments, int rings, float radius, float half, double a0, double a1, float y, float v0, float v1){
  std::vector<float> radii, heights;
  std::vector<Vec3f> normals;
  for (int r = 0; r <= rings; ++r){
    double a = a0 + (a1 - a0) * r / rings;
    float s = (float)std::sin(a), c = (float)std::cos(a);
    // sin(pi) isn't quite 0: a pole's ring must be a point, or its slivers face by rounding
    if (std::abs(s) < 1e-6f)
      s = 0;
    radii.push_back(s * radius);
    heights.push_back(y + c * half);
    // the normal of an ellipsoid: (x / radius^2, y / half^2)
    Vec3f n(radius > 0 ? s / radius : 0, half > 0 ? c / half : 0, 0);
    if (n.length() > 0)
      n.normalize();
    normals.push_back(n);
  }
  addRings(b, segments, radii, heights, normals, v0, v1);
}

int clampInt(int64_t v, int lo, int hi){
  return (int)(v < lo ? lo : v > hi ? hi : v);
}

//! a primitive mesh's geometry by its class and properties; false if it isn't one
bool makePrimitive(const std::string& cls, const Section& s, ShapeBuilder& b){
  auto number = [&](const char* name, double def){
    return s.property(name).getNumber(def);
  };
  auto vec = [&](const char* name, std::vector<double> def){
    std::vector<double> n;
    if (s.property(name).getNumbers(n) && n.size() == def.size())
      return n;
    return def;
  };
  if (cls == "PlaneMesh" || cls == "QuadMesh"){
    bool plane = cls == "PlaneMesh";
    std::vector<double> size = vec("size", plane ? std::vector<double>{2, 2} : std::vector<double>{1, 1});
    // FACE_X 0, FACE_Y 1, FACE_Z 2
    int64_t orientation = s.property("orientation").getInt(plane ? 1 : 2);
    std::vector<double> offset = vec("center_offset", {0, 0, 0});
    Vec3f centre((float)offset[0], (float)offset[1], (float)offset[2]);
    float w = (float)size[0] / 2, h = (float)size[1] / 2;
    if (orientation == 0)
      addRect(b, centre, Vec3f(0, 0, -w), Vec3f(0, -h, 0), Vec3f(1, 0, 0));
    else if (orientation == 1)
      addRect(b, centre, Vec3f(w, 0, 0), Vec3f(0, 0, h), Vec3f(0, 1, 0));
    else
      addRect(b, centre, Vec3f(w, 0, 0), Vec3f(0, -h, 0), Vec3f(0, 0, 1));
    return true;
  }
  if (cls == "BoxMesh"){
    std::vector<double> size = vec("size", {1, 1, 1});
    float x = (float)size[0] / 2, y = (float)size[1] / 2, z = (float)size[2] / 2;
    addRect(b, Vec3f(0, 0, z), Vec3f(x, 0, 0), Vec3f(0, -y, 0), Vec3f(0, 0, 1));
    addRect(b, Vec3f(0, 0, -z), Vec3f(-x, 0, 0), Vec3f(0, -y, 0), Vec3f(0, 0, -1));
    addRect(b, Vec3f(x, 0, 0), Vec3f(0, 0, -z), Vec3f(0, -y, 0), Vec3f(1, 0, 0));
    addRect(b, Vec3f(-x, 0, 0), Vec3f(0, 0, z), Vec3f(0, -y, 0), Vec3f(-1, 0, 0));
    addRect(b, Vec3f(0, y, 0), Vec3f(x, 0, 0), Vec3f(0, 0, z), Vec3f(0, 1, 0));
    addRect(b, Vec3f(0, -y, 0), Vec3f(x, 0, 0), Vec3f(0, 0, -z), Vec3f(0, -1, 0));
    return true;
  }
  if (cls == "SphereMesh"){
    float radius = (float)number("radius", 0.5), height = (float)number("height", 1);
    int segments = clampInt(s.property("radial_segments").getInt(64), 3, 256);
    int rings = clampInt(s.property("rings").getInt(32), 1, 256) + 1;
    if (s.property("is_hemisphere").getBool(false)){
      addEllipsoid(b, segments, rings, radius, height, 0, kPi / 2, 0, 0, 1);
      addCap(b, segments, radius, 0, false);
    }
    else
      addEllipsoid(b, segments, rings, radius, height / 2, 0, kPi, 0, 0, 1);
    return true;
  }
  if (cls == "CylinderMesh"){
    float top = (float)number("top_radius", 0.5), bottom = (float)number("bottom_radius", 0.5), height = (float)number("height", 2);
    int segments = clampInt(s.property("radial_segments").getInt(64), 3, 256);
    int rings = clampInt(s.property("rings").getInt(4), 0, 256) + 1;
    std::vector<float> radii, heights;
    std::vector<Vec3f> normals;
    Vec3f n(height, bottom - top, 0);
    if (n.length() > 0)
      n.normalize();
    for (int r = 0; r <= rings; ++r){
      float f = (float)r / rings;
      radii.push_back(top + (bottom - top) * f);
      heights.push_back(height / 2 - height * f);
      normals.push_back(n);
    }
    addRings(b, segments, radii, heights, normals, 0, 1);
    if (s.property("cap_top").getBool(true))
      addCap(b, segments, top, height / 2, true);
    if (s.property("cap_bottom").getBool(true))
      addCap(b, segments, bottom, -height / 2, false);
    return true;
  }
  if (cls == "CapsuleMesh"){
    float radius = (float)number("radius", 0.5), height = (float)number("height", 2);
    int segments = clampInt(s.property("radial_segments").getInt(64), 3, 256);
    int rings = clampInt(s.property("rings").getInt(8), 1, 256) + 1;
    // the height includes both half spheres
    float middle = height / 2 - radius;
    if (middle < 0)
      middle = 0;
    addEllipsoid(b, segments, rings, radius, radius, 0, kPi / 2, middle, 0, 0.25f);
    std::vector<float> radii = {radius, radius}, heights = {middle, -middle};
    std::vector<Vec3f> normals = {Vec3f(1, 0, 0), Vec3f(1, 0, 0)};
    if (middle > 0)
      addRings(b, segments, radii, heights, normals, 0.25f, 0.75f);
    addEllipsoid(b, segments, rings, radius, radius, kPi / 2, kPi, -middle, 0.75f, 1);
    return true;
  }
  return false;
}

// ---------------------------------------------------------------------------
// the import

//! a resource as a value names it: a section of a text resource, or a file of the project
struct Ref{
  //! the text resource with the section (the scene or .tres); nullptr for a file that isn't one
  const TextResource* res = nullptr;
  //! the resource's section (a sub_resource, or a .tres's [resource]); nullptr if there is none
  const Section* section = nullptr;
  //! the project file of res, or the file named (an image, a scene)
  std::string file;

  //! the resource's class ("StandardMaterial3D")
  std::string type() const{
    if (section && section->tag == "sub_resource")
      return section->attribute("type").getString();
    if (res && res->getHeader())
      return res->getHeader()->attribute("type").getString();
    return std::string();
  }
  //! a key that names the resource in the project ("props/rock.tscn::Mat_1")
  std::string key() const{
    if (section && section->tag == "sub_resource")
      return file + "::" + section->attribute("id").getString();
    return file;
  }
};

//! the nodes that take part in the physics
PhysicsBody::Type bodyType(const std::string& cls){
  if (cls == "StaticBody3D")
    return PhysicsBody::Type::Static;
  if (cls == "AnimatableBody3D")
    return PhysicsBody::Type::Kinematic;
  if (cls == "CharacterBody3D")
    return PhysicsBody::Type::Character;
  if (cls == "RigidBody3D")
    return PhysicsBody::Type::Rigid;
  if (cls == "Area3D")
    return PhysicsBody::Type::Area;
  return PhysicsBody::Type::None;
}

//! how a scene is imported
enum class SceneKind{
  //! not a scene, or one that can't be read
  None,
  //! its MeshInstance3D nodes as a glTF model
  Model,
  //! a CGE level
  Level,
  //! no 3D nodes: left out
  Flat,
};

//! a mesh's triangles by surface, with the surfaces' materials
struct Surfaces{
  std::unique_ptr<Mesh> mesh;
  //! the triangles of each surface: the first and the count
  std::vector<std::pair<int, int>> ranges;
  std::vector<Ref> materials;
};

//! a node of a level being made
struct LevelNode{
  JsonValue json;
  Matrix local = Matrix(Matrix::Identity);
  std::vector<size_t> children;
};

//! A node's properties: its own, and those its instancing node sets (which win), each in its resource
struct NodeView{
  const Section* section = nullptr;
  const TextResource* res = nullptr;
  std::string file;
  //! the instancing node in the scene above (nullptr for none)
  const Section* over = nullptr;
  const TextResource* overRes = nullptr;
  std::string overFile;

  //! the property's value, with the resource and file it is in
  const Value& property(const std::string& name, const TextResource** in = nullptr, std::string* inFile = nullptr) const{
    if (over && over->hasProperty(name)){
      if (in)
        *in = overRes;
      if (inFile)
        *inFile = overFile;
      return over->property(name);
    }
    if (in)
      *in = res;
    if (inFile)
      *inFile = file;
    return section->property(name);
  }
  bool has(const std::string& name) const{
    return (over && over->hasProperty(name)) || section->hasProperty(name);
  }
  std::string type() const {return section->attribute("type").getString();}
};

class ProjectImport{
public:
  ProjectImport(const ImportOptions& options, ImportReport& report, ImportProgress* progress)
      : options_(options), report_(report), progress_(progress) {}

  bool open(const std::string& source, std::string& error){
    return project_.open(source, error);
  }
  bool run(const std::string& source, const std::string& target, std::string& error);
  bool scan(ImportContents& contents);
  bool settings(ProjectSettings& settings, std::vector<std::string>& notes);

private:
  void note(const std::string& asset, const std::string& text) {notes_[asset].insert(text);}
  void fail(const std::string& asset, const std::string& text) {errors_[asset].insert(text);}
  void begin(const char* stage, size_t total){
    if (progress_)
      progress_->begin(stage, total);
  }
  void advance(){
    if (progress_)
      progress_->advance();
  }
  bool cancelled() const {return progress_ && progress_->cancelled();}

  // reading
  const TextResource* text(const std::string& rel);
  SceneKind kindOf(const std::string& rel);
  std::string relOfExt(const Section& ext);
  Ref resolve(const Value& v, const TextResource* in, const std::string& inFile);
  void indexGltf();
  ModelFile* gltf(const std::string& rel);

  // writing
  bool writeFile(const std::string& rel, const void* data, size_t size, const std::string& asset);
  bool copyFile(const std::string& rel, const std::string& asset);
  void written(const std::string& rel);

  // models
  std::shared_ptr<MaterialTexture> texture(const Value& v, const TextResource* in, const std::string& inFile, const std::string& asset,
                                           const std::string& role);
  Material* material(const Ref& ref, ModelFile& model, std::map<std::string, Material*>& made, const std::string& asset);
  bool surfacesOf(const NodeView& node, Surfaces& out, const std::string& asset);
  //! a MeshInstance3D's model node (with its mesh and materials in model); nullptr if it has no mesh that can be imported
  Model* meshNode(const NodeView& node, ModelFile& model, std::map<std::string, Material*>& made, const std::string& asset);
  bool saveModel(ModelFile& model, const std::string& rel, const std::string& asset);

  // bodies and colliders
  PhysicsBody bodyOf(const NodeView& node, PhysicsBody::Type type);
  //! an AudioStreamPlayer's or AudioStreamPlayer3D's sound, its file copied; without a file if it can't be imported (noted)
  CGE::SoundSource soundOf(const NodeView& node);
  //! whether Godot plays a sound file in a loop: its .import file's setting
  bool isLooped(const std::string& rel);
  //! a CollisionShape3D's collider; without a shape if it can't be imported (noted)
  Collider colliderOf(const NodeView& node);
  //! the model file with a ConcavePolygonShape3D's triangles (written once); empty if it couldn't be written
  std::string colliderModel(const Ref& shape);
  //! the model file of a model scene (imported once); empty if it couldn't be imported
  std::string modelOf(const std::string& rel);
  void importModelScene(const std::string& rel);

  // levels
  void importLevel(const std::string& rel);
  //! the nodes of a scene below parent (the level's top for SIZE_MAX); returns the scene's root node (SIZE_MAX if none)
  size_t addScene(const std::string& rel, const Section* over, const TextResource* overRes, const std::string& overFile,
                  size_t parent, std::map<std::string, size_t>* paths, std::vector<std::string>& stack);
  size_t addNode(const NodeView& node, size_t parent, const std::string& scene, const std::string& path);
  //! an Environment resource; light: the light from everywhere that isn't its sky's; copy: a panorama's image goes into the target
  CGE::Environment environment(const Ref& ref, const std::string& name, const std::string& asset, bool copy,
                               std::vector<std::string>& notes, double light[3]);
  JsonValue writeLevelNode(size_t index);

  const ImportOptions& options_;
  ImportReport& report_;
  ImportProgress* progress_;
  Project project_;
  fs::path target_;
  std::string assetFolder_;
  std::map<std::string, std::unique_ptr<TextResource>> texts_;
  std::map<std::string, SceneKind> kinds_;
  std::map<std::string, std::string> uids_;
  bool uidsRead_ = false;
  std::map<std::string, std::unique_ptr<ModelFile>> gltfs_;
  //! the glTF meshes by the names Godot gives them: the file and the mesh's index
  std::map<std::string, std::pair<std::string, size_t>> gltfMeshes_;
  bool indexed_ = false;
  std::set<std::string> gltfUsed_;
  //! the images written: the project's file and the file written
  std::map<std::string, std::string> images_;
  std::map<std::string, std::string> models_;
  std::set<std::string> modelsTried_;
  std::set<std::string> materialsWritten_;
  std::set<std::string> written_;
  std::map<std::string, std::set<std::string>> notes_;
  std::map<std::string, std::set<std::string>> errors_;
  // the level being made
  std::vector<LevelNode> nodes_;
  std::vector<size_t> top_;
  std::map<std::string, int> leftOut_;
  //! the level's first WorldEnvironment, and its sky light (the light from everywhere besides its sky's; null: none)
  CGE::Environment environment_;
  JsonValue sky_;
  std::string level_;
  std::set<std::string> levelModelFiles_;
  //! the colliders' model files by their shapes' keys
  std::map<std::string, std::string> colliderModels_;
  //! the project's damping of rigid bodies, linear and angular; below 0: not read yet
  double damping_[2] = {-1, -1};
  //! the project's panning of 3D sounds; below 0: not read yet
  double panning_ = -1;
};

// --- reading ---

const TextResource* ProjectImport::text(const std::string& rel){
  auto found = texts_.find(rel);
  if (found != texts_.end())
    return found->second.get();
  std::unique_ptr<TextResource> res(new TextResource());
  std::vector<uint8_t> data;
  std::string error;
  if (!project_.read(rel, data))
    error = "can't be read";
  else if (!res->parse(std::string(data.begin(), data.end()), error))
    error = "isn't Godot's text format (" + error + ")";
  if (!error.empty()){
    fail(resOf(rel), error);
    res.reset();
  }
  const TextResource* out = res.get();
  texts_[rel] = std::move(res);
  return out;
}

SceneKind ProjectImport::kindOf(const std::string& rel){
  auto found = kinds_.find(rel);
  if (found != kinds_.end())
    return found->second;
  SceneKind kind = SceneKind::None;
  const TextResource* res = extOf(rel) == ".tscn" ? text(rel) : nullptr;
  if (res && !res->getNodes().empty()){
    bool meshes = false, other = false, any3D = false, sounds = false, onlySounds = true;
    for (const Section* node : res->getNodes()){
      std::string type = node->attribute("type").getString();
      if (!node->attribute("instance").isNull()){
        other = true;
        any3D = true;
      }
      if (type == "MeshInstance3D")
        meshes = true;
      if (type == "Camera3D" || type == "DirectionalLight3D" || type == "OmniLight3D" || type == "SpotLight3D")
        other = true;
      if (type == "AudioStreamPlayer" || type == "AudioStreamPlayer3D")
        other = sounds = true;
      else if (type != "Node" && node->attribute("instance").isNull())
        onlySounds = false;
      // a model has no bodies
      if (type == "CollisionShape3D" || bodyType(type) != PhysicsBody::Type::None)
        other = true;
      if (type.size() > 2 && type.compare(type.size() - 2, 2, "3D") == 0)
        any3D = true;
    }
    // a scene of sounds is nowhere, but it isn't an interface either
    kind = meshes && !other ? SceneKind::Model : any3D || (sounds && onlySounds) ? SceneKind::Level : SceneKind::Flat;
  }
  kinds_[rel] = kind;
  return kind;
}

std::string ProjectImport::relOfExt(const Section& ext){
  std::string rel = relOf(ext.attribute("path").getString());
  if (!rel.empty())
    return rel;
  // only a uid: the scenes' and resources' headers and the .import files name theirs
  std::string uid = ext.attribute("uid").getString();
  if (uid.empty())
    return std::string();
  if (!uidsRead_){
    uidsRead_ = true;
    for (const std::string& f : project_.files()){
      std::string ext = extOf(f);
      if (ext != ".tscn" && ext != ".tres" && ext != ".import")
        continue;
      const TextResource* res = text(f);
      if (!res)
        continue;
      if (ext == ".import"){
        for (const Section& s : res->getSections()){
          if (s.tag == "remap" && !s.property("uid").getString().empty())
            uids_[s.property("uid").getString()] = withoutExt(f);
        }
      }
      else if (res->getHeader() && !res->getHeader()->attribute("uid").getString().empty())
        uids_[res->getHeader()->attribute("uid").getString()] = f;
    }
  }
  auto found = uids_.find(uid);
  return found == uids_.end() ? std::string() : found->second;
}

Ref ProjectImport::resolve(const Value& v, const TextResource* in, const std::string& inFile){
  Ref ref;
  if (!in)
    return ref;
  if (v.isSubResource()){
    ref.section = in->findSubResource(v.getResourceId());
    if (ref.section){
      ref.res = in;
      ref.file = inFile;
    }
    return ref;
  }
  if (!v.isExtResource())
    return ref;
  const Section* ext = in->findExtResource(v.getResourceId());
  if (!ext)
    return ref;
  ref.file = relOfExt(*ext);
  std::string e = extOf(ref.file);
  if (e == ".tres" || e == ".tscn"){
    ref.res = project_.has(ref.file) ? text(ref.file) : nullptr;
    if (ref.res && e == ".tres")
      ref.section = ref.res->getMainResource();
  }
  return ref;
}

ModelFile* ProjectImport::gltf(const std::string& rel){
  auto found = gltfs_.find(rel);
  if (found != gltfs_.end())
    return found->second.get();
  std::unique_ptr<ModelFile> model;
  std::string error;
  if (!project_.folder().empty())
    model = ModelFile::load(utf8String(utf8Path(project_.folder()) / utf8Path(rel)), &error);
  else{
    std::vector<uint8_t> data;
    if (project_.read(rel, data))
      model = ModelFile::load(rel, std::move(data), &error);
    else
      error = "can't be read";
  }
  if (!model)
    fail(resOf(rel), error);
  else{
    // "Static Lightmaps" in its import settings: Godot makes the lightmap coordinates (UV2) where they're missing
    const TextResource* settings = project_.has(rel + ".import") ? text(rel + ".import") : nullptr;
    int lightBaking = 0;
    if (settings){
      for (const Section& s : settings->getSections()){
        if (s.tag == "params")
          lightBaking = (int)s.property("meshes/light_baking").getInt(lightBaking);
      }
    }
    if (lightBaking == 2){
      for (const auto& mesh : model->getMeshes()){
        std::string unwrapError;
        if (!mesh->hasLightmapCoords() && !mesh->isSkinned() && !mesh->unwrapLightmapCoords(10, 2, &unwrapError))
          note(resOf(rel), "no lightmap coordinates: " + unwrapError);
      }
    }
  }
  ModelFile* out = model.get();
  gltfs_[rel] = std::move(model);
  return out;
}

void ProjectImport::indexGltf(){
  if (indexed_)
    return;
  indexed_ = true;
  // the names with the file's name first, then the mesh's name alone (where no file's mesh has it)
  std::map<std::string, std::pair<std::string, size_t>> alone;
  for (const std::string& f : project_.files()){
    if (!isGltf(extOf(f)))
      continue;
    ModelFile* model = gltf(f);
    if (!model)
      continue;
    const auto& meshes = model->getMeshes();
    for (size_t i = 0; i < meshes.size(); ++i){
      std::string name = godotName(meshes[i]->getName());
      gltfMeshes_.emplace(godotName(stemOf(f)) + "_" + name, std::make_pair(f, i));
      alone.emplace(name, std::make_pair(f, i));
    }
  }
  for (const auto& entry : alone)
    gltfMeshes_.emplace(entry.first, entry.second);
}

// --- writing ---

void ProjectImport::written(const std::string& rel){
  if (written_.insert(rel).second)
    report_.files.push_back(rel);
}

bool ProjectImport::writeFile(const std::string& rel, const void* data, size_t size, const std::string& asset){
  fs::path path = target_ / utf8Path(rel);
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  std::ofstream out(path, std::ios::binary);
  out.write((const char*)data, (std::streamsize)size);
  out.close();
  if (!out){
    fail(asset, "can't be written to " + rel);
    return false;
  }
  written(rel);
  return true;
}

bool ProjectImport::copyFile(const std::string& rel, const std::string& asset){
  std::vector<uint8_t> data;
  if (!project_.read(rel, data)){
    fail(asset, "can't be read");
    return false;
  }
  return writeFile(rel, data.data(), data.size(), asset);
}

// --- materials and textures ---

std::shared_ptr<MaterialTexture> ProjectImport::texture(const Value& v, const TextResource* in, const std::string& inFile,
                                                   const std::string& asset, const std::string& role){
  if (v.isNull())
    return nullptr;
  Ref ref = resolve(v, in, inFile);
  if (ref.file.empty() || ref.res || !project_.has(ref.file)){
    std::string what = v.isSubResource() && ref.section ? ref.section->attribute("type").getString() : v.toText();
    note(asset, "its " + role + " texture (" + what + ") isn't an image file of the project: left out");
    return nullptr;
  }
  std::string rel = ref.file;
  auto found = images_.find(rel);
  if (found == images_.end()){
    std::string out;
    if (!isImage(extOf(rel)))
      fail(resOf(rel), "is a " + extOf(rel) + " image, which the engine doesn't read");
    else if (options_.maxTextureSize <= 0){
      if (copyFile(rel, resOf(rel)))
        out = rel;
    }
    else{
      // larger than the limit: halved and written as PNG
      std::vector<uint8_t> data;
      std::unique_ptr<Image> image;
      if (project_.read(rel, data))
        image.reset(ImageLoader::load(data.data(), (unsigned)data.size(), ImageLoader::determineType(rel)));
      if (!image)
        fail(resOf(rel), "can't be read as an image");
      else if (std::unique_ptr<Image> fitted = image->fittedTo(options_.maxTextureSize)){
        std::string png = withoutExt(rel) + ".png";
        std::vector<uint8_t> bytes;
        if (fitted->encodePng(bytes) && writeFile(png, bytes.data(), bytes.size(), resOf(rel)))
          out = png;
      }
      else if (copyFile(rel, resOf(rel)))
        out = rel;
    }
    if (!out.empty())
      ++report_.textures;
    found = images_.emplace(rel, out).first;
  }
  if (found->second.empty()){
    note(asset, "its " + role + " texture " + resOf(rel) + " is left out");
    return nullptr;
  }
  return MaterialTexture::fromFile(utf8String(target_ / utf8Path(found->second)));
}

Material* ProjectImport::material(const Ref& ref, ModelFile& model, std::map<std::string, Material*>& made, const std::string& asset){
  std::string key = ref.section ? ref.key() : std::string();
  auto found = made.find(key);
  if (found != made.end())
    return found->second;
  std::string type = ref.type();
  std::string name;
  if (ref.section)
    name = ref.section->property("resource_name").getString();
  if (name.empty())
    name = ref.section && ref.section->tag == "sub_resource" ? ref.section->attribute("id").getString() : ref.file.empty() ? "Default" : stemOf(ref.file);
  std::unique_ptr<Material> m(new Material(name));
  m->setShading(Material::Shading::MetallicRoughness);
  m->setAmbient(Color(0.2f, 0.2f, 0.2f, 1));
  std::string where = key.empty() ? asset : resOf(key);
  if (!ref.section || (type != "StandardMaterial3D" && type != "ORMMaterial3D")){
    // Godot's default material: white; grey here, as for the other importers
    m->setDiffuse(Color(0.8f, 0.8f, 0.8f, 1));
    m->setRoughness(0.5f);
    m->setDiffuseModel(Material::DiffuseModel::Burley);
    if (ref.section)
      note(where, "is a " + type + ", which isn't imported: grey");
    Material* added = model.addMaterial(std::move(m));
    made[key] = added;
    return added;
  }
  const Section& s = *ref.section;
  const TextResource* res = ref.res;
  const std::string& file = ref.file;
  // Godot's colours are sRGB, as the engine's materials take them
  std::vector<double> albedo = colorOf(s.property("albedo_color"), {1, 1, 1, 1});
  int64_t transparency = s.property("transparency").getInt(0);
  float alpha = transparency == 0 ? 1.0f : (float)albedo[3];
  m->setDiffuse(Color((float)albedo[0], (float)albedo[1], (float)albedo[2], alpha));
  m->setOpacity(alpha);
  m->setMetallic((float)s.property("metallic").getNumber(0));
  m->setRoughness((float)s.property("roughness").getNumber(1));
  int64_t diffuse = s.property("diffuse_mode").getInt(0);
  if (diffuse == 0)
    m->setDiffuseModel(Material::DiffuseModel::Burley);
  else if (diffuse > 1)
    note(where, "its diffuse mode (Lambert wrap or toon) is Lambert here");
  switch (transparency){
    case 0:
      m->setAlphaMode(Material::AlphaMode::Opaque);
      break;
    case 2:
    case 3:
      m->setAlphaMode(Material::AlphaMode::Mask);
      m->setAlphaCutoff((float)s.property(transparency == 2 ? "alpha_scissor_threshold" : "alpha_hash_scale").getNumber(0.5));
      if (transparency == 3){
        m->setAlphaCutoff(0.5f);
        note(where, "its alpha hash is a mask at 0.5");
      }
      break;
    default:
      m->setAlphaMode(Material::AlphaMode::Blend);
  }
  int64_t cull = s.property("cull_mode").getInt(0);
  m->setDoubleSided(cull == 2);
  if (cull == 1)
    note(where, "culls its front faces: the back faces are culled");
  if (std::shared_ptr<MaterialTexture> t = texture(s.property("albedo_texture"), res, file, where, "albedo"))
    m->setDiffuseTexture(t);
  if (type == "ORMMaterial3D"){
    if (std::shared_ptr<MaterialTexture> t = texture(s.property("orm_texture"), res, file, where, "ORM")){
      m->setOcclusionTexture(t);
      m->setMetallicRoughnessTexture(t);
    }
  }
  else{
    if (!s.property("metallic_texture").isNull() || !s.property("roughness_texture").isNull())
      note(where, "its metallic and roughness textures are left out (the engine takes them in one texture)");
    if (s.property("ao_enabled").getBool(false)){
      int64_t channel = s.property("ao_texture_channel").getInt(0);
      if (channel != 0)
        note(where, "its ambient occlusion texture is read from red, not from its channel " + std::to_string(channel));
      if (std::shared_ptr<MaterialTexture> t = texture(s.property("ao_texture"), res, file, where, "ambient occlusion"))
        m->setOcclusionTexture(t);
    }
  }
  if (s.property("normal_enabled").getBool(false)){
    m->setNormalScale((float)s.property("normal_scale").getNumber(1));
    if (std::shared_ptr<MaterialTexture> t = texture(s.property("normal_texture"), res, file, where, "normal"))
      m->setNormalTexture(t);
  }
  if (s.property("emission_enabled").getBool(false)){
    std::vector<double> e = colorOf(s.property("emission"), {0, 0, 0, 1});
    m->setEmissive(Color((float)e[0], (float)e[1], (float)e[2], 1));
    m->setEmissiveStrength((float)s.property("emission_energy_multiplier").getNumber(1));
    if (std::shared_ptr<MaterialTexture> t = texture(s.property("emission_texture"), res, file, where, "emission"))
      m->setEmissiveTexture(t);
  }
  // what changes the look and isn't imported
  std::vector<double> n;
  if ((s.property("uv1_scale").getNumbers(n) && n != std::vector<double>{1, 1, 1}) ||
      (s.property("uv1_offset").getNumbers(n) && n != std::vector<double>{0, 0, 0}))
    note(where, "its UV scale and offset are left out");
  if (s.property("shading_mode").getInt(1) == 0)
    note(where, "is unshaded in Godot: lit here");
  if (s.property("vertex_color_use_as_albedo").getBool(false))
    note(where, "uses vertex colours as albedo, which is left out");
  for (const char* feature : {"uv1_triplanar", "detail_enabled", "rim_enabled", "clearcoat_enabled", "anisotropy_enabled",
                              "subsurf_scatter_enabled", "refraction_enabled", "heightmap_enabled", "backlight_enabled"}){
    if (s.property(feature).getBool(false))
      note(where, std::string("its ") + feature + " is left out");
  }
  materialsWritten_.insert(key);
  Material* added = model.addMaterial(std::move(m));
  made[key] = added;
  return added;
}

// --- meshes ---

bool ProjectImport::surfacesOf(const NodeView& node, Surfaces& out, const std::string& asset){
  const TextResource* in = nullptr;
  std::string inFile;
  const Value& meshValue = node.property("mesh", &in, &inFile);
  if (meshValue.isNull())
    return false;
  Ref ref = resolve(meshValue, in, inFile);
  if (!ref.section){
    fail(asset, "the mesh of its node " + node.section->attribute("name").getString() + " (" + meshValue.toText() + ") isn't found");
    return false;
  }
  std::string type = ref.type();
  if (type == "ArrayMesh"){
    std::string name = ref.section->property("resource_name").getString();
    indexGltf();
    auto found = name.empty() ? gltfMeshes_.end() : gltfMeshes_.find(name);
    if (found == gltfMeshes_.end()){
      fail(asset, "the mesh " + (name.empty() ? ref.section->attribute("id").getString() : name) +
                  " isn't in a glTF file of the project (Godot's own mesh data isn't read)");
      return false;
    }
    gltfUsed_.insert(found->second.first);
    const Mesh& src = *gltf(found->second.first)->getMeshes()[found->second.second];
    // the geometry, without its materials
    out.mesh.reset(new Mesh());
    out.mesh->setName(name);
    for (int i = 0; i < src.getNumVertices(); ++i)
      out.mesh->addVertex(src.getVertex(i));
    for (int i = 0; i < src.getNumTexCoords(); ++i){
      // getTexCoord gives v as stored, addTexCoord turns it over
      Vec3f t = src.getTexCoord(i);
      out.mesh->addTexCoord(t.x, 1 - t.y, t.z);
    }
    for (int i = 0; i < src.getNumNormals(); ++i){
      Vec3f n = src.getStoredNormal(i);
      out.mesh->addNormal(n.x, n.y, n.z);
    }
    for (int i = 0; i < src.getNumColors(); ++i){
      Vec4f c = src.getColor(i);
      out.mesh->addColor(c.x, c.y, c.z, c.w);
    }
    for (int i = 0; i < src.getNumLightmapCoords(); ++i){
      Vec2f c = src.getLightmapCoord(i);
      out.mesh->addLightmapCoord(c.x, c.y);
    }
    for (int i = 0; i < src.getNumTriangles(); ++i){
      const Triangle* t = src.getTriangleIndices(i);
      out.mesh->addTriangle(t->v0, t->v1, t->v2, t->t0, t->t1, t->t2, t->n0, t->n1, t->n2);
    }
    if (src.isSkinned())
      note(asset, "the mesh " + name + " is skinned: its skin is left out");
    // a submesh counts indices, addSubMesh triangles
    for (const Mesh::SubMesh& sub : src.getSubMeshes())
      out.ranges.push_back({sub.offset / 3, sub.count / 3});
    const std::vector<Value>& surfaces = ref.section->property("_surfaces").getElements();
    if (surfaces.size() != out.ranges.size())
      note(asset, "the mesh " + name + " has " + std::to_string(surfaces.size()) + " surfaces, its glTF mesh " +
                  std::to_string(out.ranges.size()) + " primitives: matched in their order");
    for (size_t i = 0; i < out.ranges.size(); ++i)
      out.materials.push_back(i < surfaces.size() ? resolve(surfaces[i]["material"], ref.res, ref.file) : Ref());
    return true;
  }
  ShapeBuilder builder;
  if (!makePrimitive(type, *ref.section, builder)){
    fail(asset, "the mesh of its node " + node.section->attribute("name").getString() + " is a " + type + ", which isn't imported");
    return false;
  }
  out.mesh = builder.build(type);
  out.ranges.push_back({0, out.mesh->getNumTriangles()});
  out.materials.push_back(resolve(ref.section->property("material"), ref.res, ref.file));
  return true;
}

Model* ProjectImport::meshNode(const NodeView& node, ModelFile& model, std::map<std::string, Material*>& made, const std::string& asset){
  Surfaces surfaces;
  if (!surfacesOf(node, surfaces, asset))
    return nullptr;
  // the materials: the node's override for all, else its override per surface, else the mesh's
  const TextResource* in = nullptr;
  std::string inFile;
  // the property first: it says which resource it is in
  const Value& allValue = node.property("material_override", &in, &inFile);
  Ref all = resolve(allValue, in, inFile);
  Mesh* mesh = model.addMesh(std::move(surfaces.mesh));
  for (size_t i = 0; i < surfaces.ranges.size(); ++i){
    Ref ref = surfaces.materials[i];
    std::string slot = "surface_material_override/" + std::to_string(i);
    if (all.section)
      ref = all;
    else if (node.has(slot)){
      const Value& value = node.property(slot, &in, &inFile);
      Ref over = resolve(value, in, inFile);
      if (over.section)
        ref = over;
    }
    if (surfaces.ranges[i].second <= 0)
      continue;
    int index = mesh->addMaterial(material(ref, model, made, asset), false);
    mesh->addSubMesh(surfaces.ranges[i].first, surfaces.ranges[i].second, index);
  }
  Model* out = new Model(mesh);
  out->setName(node.section->attribute("name").getString());
  return out;
}

bool ProjectImport::saveModel(ModelFile& model, const std::string& rel, const std::string& asset){
  fs::path path = target_ / utf8Path(rel);
  std::error_code ec;
  fs::create_directories(path.parent_path(), ec);
  ModelFile::SaveOptions saveOptions;
  saveOptions.referenceImageFiles = true;
  std::string error;
  std::vector<std::string> warnings;
  if (!model.save(utf8String(path), saveOptions, &error, &warnings)){
    fail(asset, error);
    return false;
  }
  for (const std::string& w : warnings)
    note(asset, w);
  ++report_.models;
  written(rel);
  std::string bin = withoutExt(rel) + ".bin";
  if (fs::exists(target_ / utf8Path(bin), ec))
    written(bin);
  return true;
}

void ProjectImport::importModelScene(const std::string& rel){
  modelsTried_.insert(rel);
  const TextResource* res = text(rel);
  if (!res)
    return;
  std::string asset = resOf(rel);
  std::unique_ptr<ModelFile> model = ModelFile::create();
  std::map<std::string, Material*> made;
  std::map<std::string, SceneNode*> paths;
  std::map<std::string, int> leftOut;
  bool meshes = false;
  std::vector<const Section*> nodes = res->getNodes();
  for (size_t i = 0; i < nodes.size(); ++i){
    const Section& s = *nodes[i];
    NodeView view;
    view.section = &s;
    view.res = res;
    view.file = rel;
    std::string name = s.attribute("name").getString();
    std::string parent = s.attribute("parent").getString();
    std::string path = i == 0 ? std::string(".") : parent == "." ? name : parent + "/" + name;
    std::string type = s.attribute("type").getString();
    SceneNode* node = nullptr;
    if (type == "MeshInstance3D"){
      node = meshNode(view, *model, made, asset);
      meshes = meshes || node != nullptr;
    }
    if (!node){
      node = new SceneNode(SceneNode::GROUP);
      node->setName(name);
      if (type != "Node3D" && type != "Node" && type != "MeshInstance3D")
        ++leftOut[type];
    }
    // the root's place is the instancing node's
    if (i > 0)
      node->setTrafo(matrixOf(s.property("transform")));
    auto found = i == 0 ? paths.end() : paths.find(parent);
    if (i > 0 && found == paths.end()){
      note(asset, "the parent " + parent + " of " + name + " isn't found: below the root");
      found = paths.find(".");
    }
    if (found == paths.end())
      model->getRoot()->addChild(node);
    else
      found->second->addChild(node);
    paths[path] = node;
  }
  std::string counts;
  for (const auto& entry : leftOut)
    counts += (counts.empty() ? "" : ", ") + entry.first + " (" + std::to_string(entry.second) + ")";
  if (!counts.empty())
    note(asset, "plain nodes in place of: " + counts);
  if (!meshes){
    fail(asset, "has no mesh that can be imported");
    return;
  }
  std::string out = withoutExt(rel) + ".gltf";
  if (saveModel(*model, out, asset))
    models_[rel] = out;
}

std::string ProjectImport::modelOf(const std::string& rel){
  if (!modelsTried_.count(rel))
    importModelScene(rel);
  auto found = models_.find(rel);
  return found == models_.end() ? std::string() : found->second;
}

// --- bodies and colliders ---

PhysicsBody ProjectImport::bodyOf(const NodeView& node, PhysicsBody::Type type){
  std::string name = (node.over ? node.over : node.section)->attribute("name").getString();
  PhysicsBody body;
  body.type = type;
  body.layer = (unsigned)node.property("collision_layer").getInt(1);
  body.mask = (unsigned)node.property("collision_mask").getInt(1);
  const TextResource* in = nullptr;
  std::string inFile;
  const Value& materialValue = node.property("physics_material_override", &in, &inFile);
  Ref material = resolve(materialValue, in, inFile);
  if (material.section){
    body.friction = (float)material.section->property("friction").getNumber(1);
    body.bounce = (float)material.section->property("bounce").getNumber(0);
    if (material.section->property("rough").getBool(false) || material.section->property("absorbent").getBool(false))
      note(level_, "the physics material of " + name + " is rough or absorbent, which is left out");
  }
  if (type == PhysicsBody::Type::Character){
    body.maxSlope = tidy(node.property("floor_max_angle").getNumber(kPi / 4) * 180 / kPi);
    body.snap = (float)node.property("floor_snap_length").getNumber(0.1);
    if (node.property("motion_mode").getInt(0) != 0)
      note(level_, "the character body " + name + " is floating in Godot: it has floors and walls here");
  }
  if (type == PhysicsBody::Type::Rigid){
    if (damping_[0] < 0){
      damping_[0] = damping_[1] = 0.1;
      TextResource project;
      std::string error;
      if (project_.readProjectFile(project, error)){
        for (const Section* s : project.sectionsTagged("physics")){
          damping_[0] = s->property("3d/default_linear_damp").getNumber(damping_[0]);
          damping_[1] = s->property("3d/default_angular_damp").getNumber(damping_[1]);
        }
      }
    }
    body.mass = (float)node.property("mass").getNumber(1);
    body.gravityScale = (float)node.property("gravity_scale").getNumber(1);
    // DampMode: 0 is added to the project's, 1 in place of it
    body.linearDamp = tidy(node.property("linear_damp").getNumber(0) + (node.property("linear_damp_mode").getInt(0) == 1 ? 0 : damping_[0]));
    body.angularDamp = tidy(node.property("angular_damp").getNumber(0) + (node.property("angular_damp_mode").getInt(0) == 1 ? 0 : damping_[1]));
    body.lockRotation = node.property("lock_rotation").getBool(false);
    body.continuous = node.property("continuous_cd").getBool(false);
    // CenterOfMassMode: 1 is a custom one
    std::vector<double> centre;
    if (node.property("center_of_mass_mode").getInt(0) == 1){
      body.ownCentre = true;
      if (node.property("center_of_mass").getNumbers(centre) && centre.size() == 3)
        body.centre = Vec3f((float)centre[0], (float)centre[1], (float)centre[2]);
    }
    if (node.property("freeze").getBool(false)){
      body.type = PhysicsBody::Type::Static;
      note(level_, "the rigid body " + name + " is frozen in Godot: a static one here");
    }
  }
  if (type == PhysicsBody::Type::Area && node.property("gravity_space_override").getInt(0) != 0)
    note(level_, "the area " + name + " changes the gravity in it, which is left out");
  return body;
}

std::string ProjectImport::colliderModel(const Ref& shape){
  auto found = colliderModels_.find(shape.key());
  if (found != colliderModels_.end())
    return found->second;
  std::string& file = colliderModels_[shape.key()];
  std::vector<double> n;
  if (!shape.section->property("data").getNumbers(n) || n.size() < 9)
    return file;
  std::unique_ptr<Mesh> mesh(new Mesh());
  mesh->setName("Collider");
  // a corner that several triangles share is one vertex
  std::map<std::vector<float>, int> vertices;
  auto vertex = [&](size_t i){
    std::vector<float> p = {(float)n[3 * i], (float)n[3 * i + 1], (float)n[3 * i + 2]};
    auto added = vertices.emplace(p, (int)vertices.size());
    if (added.second)
      mesh->addVertex(p[0], p[1], p[2]);
    return added.first->second;
  };
  bool both = shape.section->property("backface_collision").getBool(false);
  for (size_t i = 0; i + 2 < n.size() / 3; i += 3){
    int a = vertex(i), b = vertex(i + 1), c = vertex(i + 2);
    if (a == b || b == c || c == a)
      continue;
    // Godot's front is clockwise
    mesh->addTriangle(a, c, b);
    if (both)
      mesh->addTriangle(a, b, c);
  }
  int triangles = mesh->getNumTriangles();
  if (triangles == 0)
    return file;
  std::unique_ptr<ModelFile> model = ModelFile::create();
  std::unique_ptr<Material> material(new Material("Collider"));
  material->setShading(Material::Shading::MetallicRoughness);
  int index = mesh->addMaterial(model->addMaterial(std::move(material)), false);
  mesh->addSubMesh(0, triangles, index);
  model->getRoot()->addChild(new Model(model->addMesh(std::move(mesh))));
  std::string rel = withoutExt(shape.file);
  if (shape.section->tag == "sub_resource")
    rel += "_" + fileName(shape.section->attribute("id").getString());
  rel += ".gltf";
  if (saveModel(*model, rel, resOf(shape.file)))
    file = rel;
  return file;
}

Collider ProjectImport::colliderOf(const NodeView& node){
  std::string name = (node.over ? node.over : node.section)->attribute("name").getString();
  Collider collider;
  const TextResource* in = nullptr;
  std::string inFile;
  const Value& shapeValue = node.property("shape", &in, &inFile);
  Ref shape = resolve(shapeValue, in, inFile);
  if (!shape.section){
    note(level_, "the collision shape " + name + " has no shape");
    return collider;
  }
  if (node.property("disabled").getBool(false)){
    note(level_, "the collision shape " + name + " is disabled: left out");
    return collider;
  }
  const Section& s = *shape.section;
  std::string type = shape.type();
  std::vector<double> n;
  if (type == "BoxShape3D"){
    collider.shape = Collider::Shape::Box;
    if (s.property("size").getNumbers(n) && n.size() == 3)
      collider.size = Vec3f((float)n[0], (float)n[1], (float)n[2]);
  }
  else if (type == "SphereShape3D" || type == "CapsuleShape3D" || type == "CylinderShape3D"){
    collider.shape = type == "SphereShape3D" ? Collider::Shape::Sphere : type == "CapsuleShape3D" ? Collider::Shape::Capsule : Collider::Shape::Cylinder;
    collider.radius = (float)s.property("radius").getNumber(0.5);
    collider.height = (float)s.property("height").getNumber(2);
  }
  else if (type == "ConvexPolygonShape3D" && s.property("points").getNumbers(n) && n.size() >= 12){
    collider.shape = Collider::Shape::Hull;
    for (size_t i = 0; i + 2 < n.size(); i += 3)
      collider.points.push_back(Vec3f((float)n[i], (float)n[i + 1], (float)n[i + 2]));
  }
  else if (type == "ConcavePolygonShape3D"){
    std::string model = colliderModel(shape);
    if (!model.empty()){
      collider.shape = Collider::Shape::Mesh;
      collider.model = assetFolder_ + model;
    }
  }
  if (collider.shape == Collider::Shape::None)
    note(level_, "the collision shape " + name + " is a " + type + " that can't be imported: left out");
  return collider;
}

// --- sounds ---

bool ProjectImport::isLooped(const std::string& rel){
  std::vector<uint8_t> data;
  TextResource import;
  std::string error;
  if (!project_.read(rel + ".import", data) || !import.parse(std::string(data.begin(), data.end()), error))
    return false;
  for (const Section& s : import.getSections()){
    if (s.tag != "params")
      continue;
    if (s.property("loop").getBool(false)){
      if (s.property("loop_offset").getNumber(0) > 0)
        note(resOf(rel), "loops from a later place in Godot: from its start here");
      return true;
    }
    // a WAV file's loop: 0 as the file says, 1 none, 2 forward, 3 ping-pong, 4 backward
    int mode = s.property("edit/loop_mode").getInt(1);
    if (mode > 2)
      note(resOf(rel), "loops back and forth or backward in Godot: forward here");
    if (mode >= 2)
      return true;
    if (mode == 0 && project_.read(rel, data) && data.size() > 12){
      // the chunk "smpl" has the number of loops after seven numbers
      auto number = [&](size_t at) {return (size_t)data[at] | (size_t)data[at + 1] << 8 | (size_t)data[at + 2] << 16 | (size_t)data[at + 3] << 24;};
      for (size_t at = 12; at + 8 <= data.size(); at += 8 + number(at + 4) + number(at + 4) % 2){
        if (memcmp(&data[at], "smpl", 4) == 0)
          return at + 8 + 32 <= data.size() && number(at + 8 + 28) > 0;
      }
    }
  }
  return false;
}

CGE::SoundSource ProjectImport::soundOf(const NodeView& node){
  using CGE::SoundSource;
  std::string name = (node.over ? node.over : node.section)->attribute("name").getString();
  SoundSource sound;
  const TextResource* in = nullptr;
  std::string inFile;
  const Value& streamValue = node.property("stream", &in, &inFile);
  if (streamValue.isNull()){
    note(level_, "the sound " + name + " has no stream: left out");
    return sound;
  }
  Ref stream = resolve(streamValue, in, inFile);
  std::string ext = extOf(stream.file);
  if (stream.section || !(ext == ".wav" || ext == ".ogg" || ext == ".mp3" || ext == ".flac")){
    note(level_, "the sound " + name + " plays " + (stream.section ? "a " + stream.type() : stream.file.empty() ? streamValue.toText() : resOf(stream.file)) +
      ", not a sound file: left out");
    return sound;
  }
  if (!written_.count(stream.file) && !copyFile(stream.file, level_))
    return sound;
  sound.file = assetFolder_ + stream.file;
  sound.loop = isLooped(stream.file);
  sound.spatial = node.type() == "AudioStreamPlayer3D";
  sound.volumeDb = tidy(node.property("volume_db").getNumber(0));
  sound.pitch = tidy(node.property("pitch_scale").getNumber(1));
  sound.autoplay = node.property("autoplay").getBool(false);
  std::string bus = node.property("bus").getString("Master");
  if (lower(bus).find("music") != std::string::npos)
    sound.group = CGE::AudioGroup::Music;
  else if (bus != "Master" && lower(bus) != "sfx" && lower(bus).find("sound") == std::string::npos)
    note(level_, "the sound " + name + " is on the bus " + bus + ": with the other sounds here, without the bus's effects");
  if (node.property("max_polyphony").getInt(1) > 1)
    note(level_, "the sound " + name + " can play several times at once in Godot: once here");
  if (!sound.spatial)
    return sound;
  // Godot's attenuation models in their order
  int model = clampInt(node.property("attenuation_model").getInt(0), 0, 3);
  sound.falloff = (SoundSource::Falloff)model;
  sound.unitSize = tidy(node.property("unit_size").getNumber(10));
  sound.maxDb = tidy(node.property("max_db").getNumber(3));
  sound.maxDistance = tidy(node.property("max_distance").getNumber(0));
  if (panning_ < 0){
    panning_ = 0.5;
    TextResource project;
    std::string error;
    if (project_.readProjectFile(project, error)){
      for (const Section* section : project.sectionsTagged("audio"))
        panning_ = section->property("general/3d_panning_strength").getNumber(panning_);
    }
  }
  // the engine's 1 is Godot's default setting
  sound.panning = tidy(node.property("panning_strength").getNumber(1) * panning_ / 0.5);
  sound.filterDb = tidy(node.property("attenuation_filter_db").getNumber(-24));
  sound.filterCutoff = tidy(node.property("attenuation_filter_cutoff_hz").getNumber(5000));
  if (node.property("emission_angle_enabled").getBool(false))
    note(level_, "the sound " + name + " goes into one direction in Godot: into all here");
  if (node.property("doppler_tracking").getInt(0) != 0)
    note(level_, "the sound " + name + " changes its pitch with its speed in Godot (Doppler): not here");
  return sound;
}

// --- levels ---

size_t ProjectImport::addNode(const NodeView& node, size_t parent, const std::string& scene, const std::string& path){
  LevelNode n;
  n.json = JsonValue::object();
  std::string name = (node.over ? node.over : node.section)->attribute("name").getString();
  std::string type = node.type();
  n.json.set("name", name);
  n.local = matrixOf(node.property("transform"));
  JsonValue properties = JsonValue::object();
  if (type == "MeshInstance3D" && !node.property("mesh").isNull()){
    // the node's own model, shared by the copies of its scene
    std::string file = withoutExt(scene) + "_" + fileName(path == "." ? name : godotName(path)) + ".gltf";
    if (!levelModelFiles_.count(file)){
      levelModelFiles_.insert(file);
      std::unique_ptr<ModelFile> model = ModelFile::create();
      std::map<std::string, Material*> made;
      Model* mesh = meshNode(node, *model, made, resOf(scene));
      if (mesh){
        model->getRoot()->addChild(mesh);
        if (!saveModel(*model, file, resOf(scene)))
          levelModelFiles_.erase(file);
      }
      else
        levelModelFiles_.erase(file);
    }
    if (levelModelFiles_.count(file)){
      n.json.set("type", "model");
      n.json.set("model", assetFolder_ + file);
    }
    else
      n.json.set("type", "empty");
  }
  else if (type == "DirectionalLight3D" || type == "OmniLight3D" || type == "SpotLight3D"){
    n.json.set("type", "light");
    JsonValue light = JsonValue::object();
    light.set("type", type == "DirectionalLight3D" ? "directional" : type == "OmniLight3D" ? "point" : "spot");
    std::vector<double> c = colorOf(node.property("light_color"), {1, 1, 1, 1});
    double energy = node.property("light_energy").getNumber(1);
    double brightest = (std::max)(c[0], (std::max)(c[1], c[2])) * energy;
    double f = brightest > 1 ? energy / brightest : energy;
    if (brightest > 1)
      note(level_, "the light " + name + " is brighter than the engine's lights go: at most white");
    light.set("color", vec3(c[0] * f, c[1] * f, c[2] * f));
    if (type != "DirectionalLight3D"){
      bool omni = type == "OmniLight3D";
      double range = node.property(omni ? "omni_range" : "spot_range").getNumber(5);
      // Godot's falloff (distance to the power of -attenuation, windowed at the range) as the engine's 1/(1 + d^2)
      light.set("attenuation", 1.0f);
      light.set("radius", tidy(range));
      properties.set("range", numberText(range));
      properties.set("attenuation", numberText(node.property(omni ? "omni_attenuation" : "spot_attenuation").getNumber(1)));
      if (!omni)
        light.set("cutoff", tidy(node.property("spot_angle").getNumber(45)));
    }
    properties.set("energy", numberText(energy));
    bool castShadows = node.property("shadow_enabled").getBool(false);
    if (castShadows)
      light.set("castShadows", true);
    properties.set("castShadows", castShadows ? "true" : "false");
    // Godot's bake modes: 0 not baked, 1 static (baked), 2 dynamic (the default: its bounced light is baked)
    int bakeMode = node.property("light_bake_mode").getInt(2);
    if (bakeMode == 1)
      light.set("mobility", "static");
    else if (bakeMode == 2)
      light.set("mobility", "mixed");
    // the source's size, for the baked shadows' softness: Godot's sizes are diameters
    double source = type == "DirectionalLight3D" ? node.property("light_angular_distance").getNumber(0) / 2 :
      node.property("light_size").getNumber(0) / 2;
    double defaultSource = type == "DirectionalLight3D" ? CGE::Light::kDefaultSunRadius : 0;
    if (std::fabs(source - defaultSource) > 1e-3)
      light.set("sourceRadius", tidy(source));
    n.json.set("light", light);
  }
  else if (type == "Camera3D"){
    n.json.set("type", "camera");
    JsonValue camera = JsonValue::object();
    camera.set("fov", tidy(node.property("fov").getNumber(75)));
    camera.set("near", tidy(node.property("near").getNumber(0.05)));
    camera.set("far", tidy(node.property("far").getNumber(4000)));
    if (node.property("current").getBool(false))
      camera.set("start", true);
    if (node.property("keep_aspect").getInt(1) == 0)
      note(level_, "the camera " + name + " keeps its width: its fov is taken as the vertical one");
    if (node.property("projection").getInt(0) != 0)
      note(level_, "the camera " + name + " isn't a perspective camera: perspective here");
    n.json.set("camera", camera);
  }
  else if (bodyType(type) != PhysicsBody::Type::None){
    n.json.set("type", "empty");
    PhysicsBody body = bodyOf(node, bodyType(type));
    n.json.set("body", CGE::Level::bodyToJson(body));
    // what moves isn't baked into the lightmaps
    if (body.type != PhysicsBody::Type::Static && body.type != PhysicsBody::Type::Area)
      n.json.set("static", false);
  }
  else if (type == "CollisionShape3D"){
    n.json.set("type", "empty");
    // as in Godot, it is only the shape of the body right above it
    if (parent == SIZE_MAX || !nodes_[parent].json.has("body"))
      note(level_, "the collision shape " + name + " isn't right below a body: it does nothing");
    else{
      Collider collider = colliderOf(node);
      if (collider.shape != Collider::Shape::None)
        n.json.set("collider", CGE::Level::colliderToJson(collider));
    }
  }
  else if (type == "AudioStreamPlayer" || type == "AudioStreamPlayer3D"){
    n.json.set("type", "empty");
    CGE::SoundSource sound = soundOf(node);
    if (!sound.file.empty())
      n.json.set("sound", CGE::Level::soundToJson(sound));
  }
  else{
    n.json.set("type", "empty");
    if (type != "Node3D" && type != "Node" && !type.empty()){
      properties.set("godotClass", type);
      ++leftOut_[type];
    }
    if (type == "WorldEnvironment"){
      Ref env = resolve(node.property("environment"), node.res, node.file);
      if (env.section){
        std::vector<double> a = colorOf(env.section->property("ambient_light_color"), {0, 0, 0, 1});
        properties.set("ambientColor", numberText(a[0]) + " " + numberText(a[1]) + " " + numberText(a[2]));
        properties.set("ambientEnergy", numberText(env.section->property("ambient_light_energy").getNumber(1)));
        if (environment_.enabled)
          note(level_, "more than one WorldEnvironment: the level's is the first one, not " + name);
        else{
          std::vector<std::string> notes;
          double light[3];
          environment_ = environment(env, name, level_, true, notes, light);
          for (const std::string& text : notes)
            note(level_, text);
          double brightest = (std::max)(light[0], (std::max)(light[1], light[2]));
          if (brightest > 0){
            JsonValue color = JsonValue::array();
            for (double v : light)
              color.append(tidy(srgbOf(v / brightest)));
            sky_ = JsonValue::object();
            sky_.set("color", color);
            sky_.set("strength", tidy(brightest));
          }
        }
      }
    }
  }
  const TextResource* in = nullptr;
  std::string inFile;
  const Value& script = node.property("script", &in, &inFile);
  if (!script.isNull()){
    Ref ref = resolve(script, in, inFile);
    properties.set("script", ref.file.empty() ? script.toText() : resOf(ref.file));
    // the Lua file it is ported to by hand, at the same place among the assets
    if (ref.file.size() > 3 && ref.file.compare(ref.file.size() - 3, 3, ".gd") == 0)
      n.json.set("script", assetFolder_ + ref.file.substr(0, ref.file.size() - 3) + ".lua");
  }
  if (!node.property("visible").getBool(true))
    note(level_, "the node " + name + " is hidden in Godot: shown here");
  if (properties.size() > 0)
    n.json.set("properties", properties);
  nodes_.push_back(std::move(n));
  size_t index = nodes_.size() - 1;
  if (parent == SIZE_MAX)
    top_.push_back(index);
  else
    nodes_[parent].children.push_back(index);
  return index;
}

// an environment's background, tone mapping and fog, and the light from
// everywhere as Godot's renderer takes it (RenderSceneDataRD::update_ubo):
// the background's colour, or the ambient colour mixed with the sky's light by
// the sky's contribution. light: the part that isn't the sky's, linear
CGE::Environment ProjectImport::environment(const Ref& ref, const std::string& name, const std::string& asset, bool copy,
                                            std::vector<std::string>& notes, double light[3]){
  using CGE::Environment;
  using CGE::Color;
  const Section& s = *ref.section;
  auto number = [](const Section& in, const char* property, double def){
    return (float)in.property(property).getNumber(def);
  };
  auto color = [](const Section& in, const char* property, const Color& def){
    std::vector<double> c = colorOf(in.property(property), {def.r, def.g, def.b, 1});
    return Color((float)c[0], (float)c[1], (float)c[2], 1);
  };
  Environment env;
  env.enabled = true;
  env.backgroundEnergy = number(s, "background_energy_multiplier", 1);

  // Environment.BGMode: 0 the clear colour, 1 a colour, 2 a sky
  int background = s.property("background_mode").getInt(0);
  if (background > 2)
    notes.push_back("the background of " + name + " is a canvas, a camera or none: the clear colour here");
  env.background = Environment::Background::Color;
  if (background == 1)
    env.color = color(s, "background_color", Color(0, 0, 0, 1));
  else{
    // the project's clear colour
    env.color = Color(0.3f, 0.3f, 0.3f, 1);
    TextResource project;
    std::string error;
    if (project_.readProjectFile(project, error)){
      for (const Section* section : project.sectionsTagged("rendering"))
        env.color = color(*section, "environment/defaults/default_clear_color", env.color);
    }
  }
  // the sky, which may only light the scene, too
  Environment sky = env;
  Ref skyRef = resolve(s.property("sky"), ref.res, ref.file);
  Ref material = skyRef.section ? resolve(skyRef.section->property("sky_material"), skyRef.res, skyRef.file) : Ref();
  if (material.section){
    const Section& m = *material.section;
    // energy_multiplier: of all of it
    float energy = number(m, "energy_multiplier", 1);
    std::string type = material.type();
    if (type == "PanoramaSkyMaterial"){
      Ref image = resolve(m.property("panorama"), material.res, material.file);
      if (!copy)
        notes.push_back("the sky of " + name + " is a panorama: a colour here");
      else if (texture(m.property("panorama"), material.res, material.file, asset, "panorama")){
        sky.background = Environment::Background::Panorama;
        sky.panorama = assetFolder_ + images_[image.file];
        sky.backgroundEnergy *= energy;
      }
    }
    else{
      sky.background = Environment::Background::Sky;
      if (type == "ProceduralSkyMaterial"){
        CGE::ProceduralSky& p = sky.sky;
        p.top = color(m, "sky_top_color", p.top);
        p.horizon = color(m, "sky_horizon_color", p.horizon);
        p.curve = number(m, "sky_curve", p.curve);
        p.energy = number(m, "sky_energy_multiplier", 1)*energy;
        p.groundBottom = color(m, "ground_bottom_color", p.groundBottom);
        p.groundHorizon = color(m, "ground_horizon_color", p.groundHorizon);
        p.groundCurve = number(m, "ground_curve", p.groundCurve);
        p.groundEnergy = number(m, "ground_energy_multiplier", 1)*energy;
        p.sunAngle = number(m, "sun_angle_max", p.sunAngle);
        p.sunCurve = number(m, "sun_curve", p.sunCurve);
        if (!m.property("sky_cover").isNull())
          notes.push_back("the sky of " + name + " has a cover, which is left out");
      }
      else
        notes.push_back("the sky of " + name + " is a " + type + ": a ProceduralSkyMaterial with its default colours here");
    }
    std::vector<double> turn;
    if (s.property("sky_rotation").getNumbers(turn) && turn != std::vector<double>{0, 0, 0})
      notes.push_back("the sky of " + name + " is turned in Godot, but not here");
  }
  else if (background == 2)
    env.color = Color(0, 0, 0, 1);
  if (background == 2)
    env = sky;

  // Environment.AmbientSource: 0 the background, 1 none, 2 the colour, 3 the sky
  int source = s.property("ambient_light_source").getInt(0);
  env.skyShare = 0;
  for (int i = 0; i < 3; ++i)
    light[i] = 0;
  if (source == 0 && background != 2){
    CGE::Vec3f c = CGE::linearColor(env.color)*env.backgroundEnergy;
    light[0] = c.x;
    light[1] = c.y;
    light[2] = c.z;
  }
  else if (source != 1){
    std::vector<double> c = colorOf(s.property("ambient_light_color"), {0, 0, 0, 1});
    double energy = s.property("ambient_light_energy").getNumber(1);
    double share = source == 2 ? 0 : (std::min)(1.0, (std::max)(0.0, s.property("ambient_light_sky_contribution").getNumber(1)));
    for (int i = 0; i < 3; ++i)
      light[i] = linearOf(c[i]) * energy;
    if (background == 2)
      env.skyShare = (float)share;
    else if (share > 0){
      // the sky isn't seen: what a surface facing up takes of it
      CGE::Vec3f up(0, 0, 0);
      if (sky.background == Environment::Background::Sky)
        up = CGE::SkyMap(sky.sky, {}).getLight().evaluate(CGE::Vec3f(0, 1, 0))*sky.backgroundEnergy;
      else
        notes.push_back("the light of the sky of " + name + ", which isn't its background, is left out");
      light[0] = light[0] * (1 - share) + up.x * share;
      light[1] = light[1] * (1 - share) + up.y * share;
      light[2] = light[2] * (1 - share) + up.z * share;
    }
    // the light that is the level's sky light is taken by the rest of the share
    if (env.skyShare >= 1)
      light[0] = light[1] = light[2] = 0;
  }

  int tone = s.property("tonemap_mode").getInt(0);
  if (tone > 3){
    notes.push_back("the tone mapping of " + name + " is AgX: filmic here");
    tone = 2;
  }
  env.toneMapping = (Environment::ToneMapping)(std::max)(tone, 0);
  env.exposure = number(s, "tonemap_exposure", 1);
  env.white = number(s, "tonemap_white", 1);

  if (s.property("fog_enabled").getBool(false)){
    env.fog = true;
    env.fogColor = color(s, "fog_light_color", env.fogColor);
    env.fogEnergy = number(s, "fog_light_energy", 1);
    env.fogDensity = number(s, "fog_density", env.fogDensity);
    env.fogSkyAffect = number(s, "fog_sky_affect", 1);
    if (s.property("fog_mode").getInt(0) != 0)
      notes.push_back("the fog of " + name + " is a depth fog: an exponential one here");
    for (const char* property : {"fog_height_density", "fog_aerial_perspective", "fog_sun_scatter"}){
      if (s.property(property).getNumber(0) != 0)
        notes.push_back("the fog of " + name + " has a " + property + ", which is left out");
    }
  }
  std::string without;
  for (const char* effect : {"glow", "ssao", "ssil", "ssr", "sdfgi", "volumetric_fog", "adjustment"}){
    if (s.property(std::string(effect) + "_enabled").getBool(false))
      without += (without.empty() ? "" : ", ") + std::string(effect);
  }
  if (!without.empty())
    notes.push_back("the environment " + name + " is taken without its " + without);
  return env;
}

size_t ProjectImport::addScene(const std::string& rel, const Section* over, const TextResource* overRes, const std::string& overFile,
                          size_t parent, std::map<std::string, size_t>* outPaths, std::vector<std::string>& stack){
  const TextResource* res = text(rel);
  if (!res)
    return SIZE_MAX;
  if (std::find(stack.begin(), stack.end(), rel) != stack.end() || stack.size() > 32){
    fail(level_, resOf(rel) + " is instanced inside itself");
    return SIZE_MAX;
  }
  stack.push_back(rel);
  std::map<std::string, size_t> paths;
  std::vector<const Section*> nodes = res->getNodes();
  size_t root = SIZE_MAX;
  for (size_t i = 0; i < nodes.size(); ++i){
    const Section& s = *nodes[i];
    std::string name = s.attribute("name").getString();
    std::string parentPath = s.attribute("parent").getString();
    std::string path = i == 0 ? std::string(".") : parentPath == "." ? name : parentPath + "/" + name;
    size_t at = parent;
    if (i > 0){
      auto found = paths.find(parentPath);
      if (found == paths.end()){
        note(level_, "the parent " + parentPath + " of " + name + " in " + resOf(rel) + " isn't found: below the scene's root");
        found = paths.find(".");
      }
      if (found == paths.end())
        continue;
      at = found->second;
    }
    // the root of an instanced scene takes the instancing node's name and properties
    const Section* nodeOver = i == 0 ? over : nullptr;
    size_t index = SIZE_MAX;
    const Value& instance = s.attribute("instance");
    if (!instance.isNull()){
      Ref ref = resolve(instance, res, rel);
      SceneKind kind = ref.file.empty() || !project_.has(ref.file) ? SceneKind::None : kindOf(ref.file);
      if (kind == SceneKind::Model){
        std::string model = modelOf(ref.file);
        if (model.empty())
          note(level_, "the copy " + name + " of " + resOf(ref.file) + " is left out: its model couldn't be imported");
        else{
          LevelNode n;
          n.json = JsonValue::object();
          n.json.set("name", (nodeOver ? nodeOver : &s)->attribute("name").getString());
          n.json.set("type", "model");
          n.json.set("model", assetFolder_ + model);
          // the instancing node's transformation, else the instanced root's
          const Value* t = nodeOver && nodeOver->hasProperty("transform") ? &nodeOver->property("transform") : &s.property("transform");
          if (t->isNull()){
            const TextResource* inner = text(ref.file);
            if (inner && !inner->getNodes().empty())
              t = &inner->getNodes()[0]->property("transform");
          }
          n.local = matrixOf(*t);
          nodes_.push_back(std::move(n));
          index = nodes_.size() - 1;
          if (at == SIZE_MAX)
            top_.push_back(index);
          else
            nodes_[at].children.push_back(index);
          // nodes of the scene below the copy's insides go below the copy
          if (const TextResource* innerRes = text(ref.file)){
            std::vector<const Section*> innerNodes = innerRes->getNodes();
            for (size_t k = 1; k < innerNodes.size(); ++k){
              std::string p = innerNodes[k]->attribute("parent").getString();
              std::string innerPath = (p == "." ? std::string() : p + "/") + innerNodes[k]->attribute("name").getString();
              paths[path + "/" + innerPath] = index;
            }
          }
        }
      }
      else if (kind == SceneKind::Level){
        std::map<std::string, size_t> inner;
        index = addScene(ref.file, nodeOver ? nodeOver : &s, nodeOver ? overRes : res, nodeOver ? overFile : rel, at, &inner, stack);
        for (const auto& entry : inner){
          if (entry.first != ".")
            paths[path + "/" + entry.first] = entry.second;
        }
      }
      else
        note(level_, "the copy " + name + " of " + (ref.file.empty() ? instance.toText() : resOf(ref.file)) + " is left out: it has no 3D nodes");
    }
    else{
      NodeView view;
      view.section = &s;
      view.res = res;
      view.file = rel;
      if (nodeOver){
        view.over = nodeOver;
        view.overRes = overRes;
        view.overFile = overFile;
      }
      index = addNode(view, at, rel, path);
    }
    if (index == SIZE_MAX)
      continue;
    paths[path] = index;
    if (i == 0)
      root = index;
  }
  stack.pop_back();
  if (outPaths)
    *outPaths = paths;
  return root;
}

JsonValue ProjectImport::writeLevelNode(size_t index){
  LevelNode& node = nodes_[index];
  JsonValue json = JsonValue::object();
  // Level's order of the members
  const JsonValue& j = node.json;
  json.set("name", j["name"]);
  json.set("type", j["type"]);
  if (j.has("model"))
    json.set("model", j["model"]);
  setTransform(json, node.local);
  for (const char* member : {"static", "light", "camera", "script", "body", "collider", "sound", "properties"}){
    if (j.has(member))
      json.set(member, j[member]);
  }
  if (!node.children.empty()){
    JsonValue& children = json.set("children", JsonValue::array());
    for (size_t child : node.children)
      children.append(writeLevelNode(child));
  }
  return json;
}

void ProjectImport::importLevel(const std::string& rel){
  nodes_.clear();
  top_.clear();
  leftOut_.clear();
  sky_ = JsonValue();
  environment_ = CGE::Environment();
  level_ = resOf(rel);
  std::vector<std::string> stack;
  addScene(rel, nullptr, nullptr, std::string(), SIZE_MAX, nullptr, stack);
  // the start camera: the current one, else the first
  size_t first = SIZE_MAX;
  bool start = false;
  for (size_t i = 0; i < nodes_.size(); ++i){
    if (nodes_[i].json["type"].getString() != "camera")
      continue;
    if (first == SIZE_MAX)
      first = i;
    if (nodes_[i].json["camera"]["start"].getBool(false)){
      if (start){
        JsonValue desc = nodes_[i].json["camera"];
        desc.set("start", false);
        nodes_[i].json.set("camera", desc);
      }
      start = true;
    }
  }
  if (!start && first != SIZE_MAX){
    JsonValue desc = nodes_[first].json["camera"];
    desc.set("start", true);
    nodes_[first].json.set("camera", desc);
  }
  JsonValue level = JsonValue::object();
  level.set("format", "CGE level");
  level.set("version", CGE::Level::FILE_VERSION);
  level.set("materials", JsonValue::array());
  level.set("models", JsonValue::array());
  if (sky_.has("strength"))
    level.set("sky", sky_);
  if (environment_.enabled)
    level.set("environment", environment_.toJson());
  JsonValue& list = level.set("nodes", JsonValue::array());
  for (size_t n : top_)
    list.append(writeLevelNode(n));
  std::string counts;
  for (const auto& entry : leftOut_)
    counts += (counts.empty() ? "" : ", ") + entry.first + " (" + std::to_string(entry.second) + ")";
  if (!counts.empty())
    note(level_, "plain nodes with their class in place of: " + counts);
  std::string out = withoutExt(rel) + ".json";
  std::string text = level.write(2);
  if (writeFile(out, text.data(), text.size(), level_))
    ++report_.levels;
}

// --- the import ---

bool ProjectImport::run(const std::string& source, const std::string& target, std::string& error){
  if (!project_.open(source, error))
    return false;
  target_ = utf8Path(target);
  std::error_code ec;
  fs::create_directories(target_, ec);
  if (!fs::is_directory(target_, ec)){
    error = "can't make the folder " + target;
    return false;
  }
  target_ = fs::absolute(target_, ec);
  assetFolder_ = options_.assetFolder.empty() ? target : options_.assetFolder;
  std::replace(assetFolder_.begin(), assetFolder_.end(), '\\', '/');
  while (!assetFolder_.empty() && assetFolder_.back() == '/')
    assetFolder_.pop_back();
  if (!assetFolder_.empty())
    assetFolder_ += '/';

  auto finish = [&](bool stopped){
    report_.materials = (int)materialsWritten_.size();
    for (const auto& entry : notes_){
      for (const std::string& t : entry.second)
        report_.notes.push_back(entry.first + ": " + t);
    }
    for (const auto& entry : errors_){
      for (const std::string& t : entry.second)
        report_.errors.push_back(entry.first + ": " + t);
    }
    std::sort(report_.files.begin(), report_.files.end());
    report_.cancelled = stopped;
    error.clear();
    return true;
  };

  // what is chosen: the model scenes, glTF files and levels, all or the selection's
  std::vector<std::string> scenes, levels, gltfs;
  const std::vector<std::string>& files = project_.files();
  begin("Reading the scenes", files.size());
  if (options_.selection.empty()){
    for (const std::string& f : files){
      if (cancelled())
        return finish(true);
      std::string ext = extOf(f);
      if (ext == ".tscn"){
        SceneKind kind = kindOf(f);
        if (kind == SceneKind::Model)
          scenes.push_back(f);
        else if (kind == SceneKind::Level)
          levels.push_back(f);
        else if (kind == SceneKind::Flat)
          note(resOf(f), "has no 3D nodes: left out");
      }
      advance();
    }
  }
  else{
    for (const std::string& chosen : options_.selection){
      std::string f = relOf(chosen);
      if (f.empty())
        f = chosen;
      if (!project_.has(f)){
        fail(chosen, "isn't in the project");
        continue;
      }
      std::string ext = extOf(f);
      SceneKind kind = ext == ".tscn" ? kindOf(f) : SceneKind::None;
      if (kind == SceneKind::Model)
        scenes.push_back(f);
      else if (kind == SceneKind::Level)
        levels.push_back(f);
      else if (isGltf(ext))
        gltfs.push_back(f);
      else
        fail(resOf(f), "isn't a 3D scene or a glTF file");
    }
  }

  begin("Importing the models", scenes.size());
  for (const std::string& f : scenes){
    if (cancelled())
      return finish(true);
    modelOf(f);
    advance();
  }
  begin("Importing the levels", levels.size());
  for (const std::string& f : levels){
    if (cancelled())
      return finish(true);
    importLevel(f);
    advance();
  }

  // the other files: the chosen glTF files, or (without a selection) the files the engine reads and the glTF files no scene uses
  if (options_.selection.empty()){
    for (const std::string& f : files){
      std::string ext = extOf(f);
      if ((isGltf(ext) && !gltfUsed_.count(f)) || (isCopied(ext) && !images_.count(f) && !written_.count(f)))
        gltfs.push_back(f);
    }
  }
  begin("Copying the files", gltfs.size());
  for (const std::string& f : gltfs){
    if (cancelled())
      return finish(true);
    std::string ext = extOf(f);
    if (copyFile(f, resOf(f))){
      if (isGltf(ext))
        ++report_.models;
      else if (isImage(ext))
        ++report_.textures;
    }
    // a .gltf's buffers and images in files of their own
    if (ext == ".gltf"){
      std::vector<uint8_t> data;
      JsonValue json;
      if (project_.read(f, data) && JsonValue::parse(std::string(data.begin(), data.end()), json)){
        for (const char* list : {"buffers", "images"}){
          for (const JsonValue& entry : json[list].getElements()){
            std::string uri = entry["uri"].getString();
            if (uri.empty() || uri.compare(0, 5, "data:") == 0)
              continue;
            std::string rel = folderOf(f) + uri;
            if (!project_.has(rel))
              note(resOf(f), "its file " + uri + " isn't in the project");
            else if (!written_.count(rel))
              copyFile(rel, resOf(f));
          }
        }
      }
    }
    advance();
  }
  if (scenes.empty() && levels.empty() && gltfs.empty() && options_.selection.empty())
    note(source, "has no 3D scenes and no files to copy");
  return finish(false);
}

bool ProjectImport::scan(ImportContents& contents){
  TextResource projectFile;
  std::string error;
  contents.kind = "Godot project";
  if (project_.readProjectFile(projectFile, error)){
    for (const Section& s : projectFile.getSections()){
      for (const Value& feature : s.property("config/features").getElements()){
        std::string f = feature.getString();
        if (!f.empty() && f[0] >= '0' && f[0] <= '9'){
          contents.kind = "Godot " + f + " project";
          break;
        }
      }
    }
  }
  else
    contents.notes.push_back("project.godot: " + error);
  const std::vector<std::string>& files = project_.files();
  begin("Reading the scenes", files.size());
  for (const std::string& f : files){
    if (cancelled())
      break;
    std::string ext = extOf(f);
    if (ext == ".tscn"){
      SceneKind kind = kindOf(f);
      if (kind == SceneKind::Model)
        contents.models.push_back(resOf(f));
      else if (kind == SceneKind::Level)
        contents.levels.push_back(resOf(f));
      if (const TextResource* res = kind == SceneKind::None ? nullptr : text(f)){
        for (const Section* sub : res->sectionsTagged("sub_resource")){
          std::string type = sub->attribute("type").getString();
          if (type != "StandardMaterial3D" && type != "ORMMaterial3D" && type != "ShaderMaterial")
            continue;
          std::string name = sub->property("resource_name").getString();
          contents.materials.push_back(resOf(f) + "::" + (name.empty() ? sub->attribute("id").getString() : name));
        }
      }
    }
    else if (ext == ".tres"){
      const TextResource* res = text(f);
      std::string type = res && res->getHeader() ? res->getHeader()->attribute("type").getString() : std::string();
      if (type == "StandardMaterial3D" || type == "ORMMaterial3D" || type == "ShaderMaterial")
        contents.materials.push_back(resOf(f));
    }
    else if (isGltf(ext))
      contents.models.push_back(resOf(f));
    else if (isImage(ext))
      contents.textures.push_back(resOf(f));
    advance();
  }
  for (const auto& entry : errors_){
    for (const std::string& t : entry.second)
      contents.notes.push_back(entry.first + ": " + t);
  }
  std::sort(contents.models.begin(), contents.models.end());
  std::sort(contents.materials.begin(), contents.materials.end());
  return true;
}

// --- the project's settings ---

//! a key's name (InputAction) from Godot's keycode; empty for one without
std::string keyName(int64_t code){
  // the special keys, from KEY_ESCAPE on
  static const char* const special[] = {"Escape", "Tab", "Tab", "Backspace", "Enter", "KeypadEnter", "Insert", "Delete", "Pause", "Print",
    "Print", "", "Home", "End", "Left", "Up", "Right", "Down", "PageUp", "PageDown", "Shift", "Ctrl", "Meta", "Alt", "CapsLock",
    "NumLock", "ScrollLock"};
  static const char* const keypad[] = {"KeypadMultiply", "KeypadDivide", "KeypadSubtract", "KeypadPeriod", "KeypadAdd"};
  const int64_t kSpecial = 1 << 22;
  const int64_t kCount = (int64_t)(sizeof(special) / sizeof(special[0]));
  if (code == 32)
    return "Space";
  if (code > 32 && code < 127)
    return std::string(1, (char)code);
  int64_t n = code - kSpecial - 1;
  if (n >= 0 && n < kCount)
    return special[n];
  if (n >= kCount && n < kCount + 35)
    return "F" + std::to_string(n - kCount + 1);
  // KEY_KP_MULTIPLY (0x81) to KEY_KP_9 (0x8F)
  n = code - kSpecial - 0x81;
  if (n >= 0 && n < 5)
    return keypad[n];
  if (n >= 5 && n < 15)
    return "Keypad" + std::to_string(n - 5);
  return std::string();
}

//! the name at an index of Godot's enumeration (from first on); empty outside
std::string nameAt(const std::vector<const char*>& names, int64_t index, int64_t first = 0){
  return index >= first && index - first < (int64_t)names.size() ? names[(size_t)(index - first)] : "";
}

//! an input event into the action's list for it; false if it can't be taken over
bool addEvent(const Value& event, InputAction& action){
  const std::string type = event.isConstruct("Object") && !event.getElements().empty() ? event.getElements()[0].getString() : std::string();
  std::vector<std::string>* list = nullptr;
  std::string name;
  if (type == "InputEventKey"){
    int64_t code = event["keycode"].getInt();
    list = code ? &action.keys : &action.physicalKeys;
    if (!code)
      code = event["physical_keycode"].getInt();
    name = keyName(code);
  }
  else if (type == "InputEventMouseButton"){
    list = &action.mouse;
    name = nameAt({"Left", "Right", "Middle", "WheelUp", "WheelDown", "WheelLeft", "WheelRight", "X1", "X2"}, event["button_index"].getInt(), 1);
  }
  else if (type == "InputEventJoypadButton"){
    list = &action.gamepad;
    name = nameAt({"A", "B", "X", "Y", "Back", "Guide", "Start", "LeftStick", "RightStick", "LeftShoulder", "RightShoulder", "DpadUp",
      "DpadDown", "DpadLeft", "DpadRight"}, event["button_index"].getInt());
  }
  else if (type == "InputEventJoypadMotion"){
    list = &action.gamepad;
    int64_t axis = event["axis"].getInt();
    name = nameAt({"LeftX", "LeftY", "RightX", "RightY", "LeftTrigger", "RightTrigger"}, axis);
    if (axis < 4 && !name.empty())
      name += event["axis_value"].getNumber() < 0 ? "-" : "+";
  }
  if (name.empty())
    return false;
  if (std::find(list->begin(), list->end(), name) == list->end())
    list->push_back(name);
  return true;
}

bool ProjectImport::settings(ProjectSettings& settings, std::vector<std::string>& notes){
  TextResource file;
  std::string error;
  if (!project_.readProjectFile(file, error)){
    notes.push_back("project.godot: " + error);
    return false;
  }
  settings = ProjectSettings();
  static const Value none;
  // Godot's name of a setting is the section's and the property's ("application/config/name")
  auto setting = [&](const char* tag, const char* name) -> const Value&{
    for (const Section& s : file.getSections()){
      if (s.tag == tag && s.hasProperty(name))
        return s.property(name);
    }
    return none;
  };
  settings.name = setting("application", "config/name").getString();
  // a res:// path, or since Godot 4.4 the scene's uid
  std::string scene = setting("application", "run/main_scene").getString();
  if (!scene.empty()){
    Section ext;
    ext.attributes.emplace_back(scene.compare(0, 6, "uid://") == 0 ? "uid" : "path", Value::string(scene));
    std::string rel = relOfExt(ext);
    if (rel.empty())
      notes.push_back("project.godot: the main scene " + scene + " isn't in the project");
    else
      settings.mainLevel = withoutExt(rel) + ".json";
  }

  ProjectSettings::Window& window = settings.window;
  window.width = clampInt(setting("display", "window/size/viewport_width").getInt(1152), 1, 16384);
  window.height = clampInt(setting("display", "window/size/viewport_height").getInt(648), 1, 16384);
  // the window's own size, where it isn't the picture's
  const int baseWidth = window.width, baseHeight = window.height;
  if (int64_t width = setting("display", "window/size/window_width_override").getInt())
    window.width = clampInt(width, 1, 16384);
  if (int64_t height = setting("display", "window/size/window_height_override").getInt())
    window.height = clampInt(height, 1, 16384);
  if (window.width != baseWidth || window.height != baseHeight){
    window.baseWidth = baseWidth;
    window.baseHeight = baseHeight;
  }
  // 3: full screen, 4: exclusive full screen
  window.fullscreen = setting("display", "window/size/mode").getInt() >= 3;
  window.stretch = setting("display", "window/stretch/mode").getString(window.stretch);
  window.aspect = setting("display", "window/stretch/aspect").getString(window.aspect);
  if (window.stretch != "disabled" && setting("display", "window/stretch/scale").getNumber(1) != 1)
    notes.push_back("project.godot: the window's stretch scale is left out");
  if (window.stretch != "disabled" && setting("display", "window/stretch/scale_mode").getString() == "integer")
    notes.push_back("project.godot: the picture is stretched by whole factors only in Godot: by any here");
  settings.physicsRate = clampInt(setting("physics", "common/physics_ticks_per_second").getInt(60), 1, 1000);
  settings.gravity = (float)setting("physics", "3d/default_gravity").getNumber(9.8);
  std::vector<double> down;
  if (setting("physics", "3d/default_gravity_vector").getNumbers(down) && down != std::vector<double>{0, -1, 0})
    notes.push_back("project.godot: the gravity doesn't point down in Godot: it does here");

  // the environment of scenes without one
  std::string defaultEnvironment = relOf(setting("rendering", "environment/defaults/default_environment").getString());
  if (!defaultEnvironment.empty()){
    Ref env;
    env.file = defaultEnvironment;
    env.res = project_.has(defaultEnvironment) ? text(defaultEnvironment) : nullptr;
    env.section = env.res ? env.res->getMainResource() : nullptr;
    if (!env.section)
      notes.push_back("project.godot: the default environment " + resOf(defaultEnvironment) + " can't be read: left out");
    else{
      std::vector<std::string> more;
      double light[3];
      settings.environment = environment(env, resOf(defaultEnvironment), "project.godot", false, more, light);
      if (light[0] > 0 || light[1] > 0 || light[2] > 0)
        more.push_back("the default environment's ambient colour is left out: set the levels' sky light");
      for (const std::string& note : more)
        notes.push_back("project.godot: " + note);
    }
  }

  for (const Section& s : file.getSections()){
    if (s.tag != "input")
      continue;
    for (const auto& property : s.properties){
      InputAction action;
      action.name = property.first;
      action.deadzone = property.second["deadzone"].getNumber(0.5);
      for (const Value& event : property.second["events"].getElements()){
        if (!addEvent(event, action)){
          notes.push_back("project.godot: the input action \"" + action.name + "\" has an event that is left out: " + event.toText());
          continue;
        }
        for (const char* modifier : {"alt_pressed", "shift_pressed", "ctrl_pressed", "meta_pressed"}){
          if (event[modifier].getBool(false)){
            notes.push_back("project.godot: the input action \"" + action.name + "\" is triggered without the modifier keys it has in Godot");
            break;
          }
        }
      }
      settings.actions.push_back(action);
    }
  }
  return true;
}

}

bool importProject(const std::string& source, const std::string& target, const ImportOptions& options, ImportReport& report, std::string& error,
                   ImportProgress* progress){
  report = ImportReport();
  ProjectImport importer(options, report, progress);
  return importer.run(source, target, error);
}

bool ProjectImporter::canImport(const std::string& source) const{
  fs::path path = utf8Path(source);
  std::error_code ec;
  if (fs::is_directory(path, ec))
    return fs::is_regular_file(path / "project.godot", ec);
  if (lower(utf8String(path.filename())) == "project.godot")
    return fs::is_regular_file(path, ec);
  if (lower(utf8String(path.extension())) != ".zip")
    return false;
  // a zip: its list of entries says
  Project project;
  std::string error;
  return project.open(source, error);
}

bool ProjectImporter::scan(const std::string& source, ImportContents& contents, std::string& error, ImportProgress* progress){
  contents = ImportContents();
  ImportOptions options;
  ImportReport report;
  ProjectImport importer(options, report, progress);
  if (!importer.open(source, error))
    return false;
  importer.scan(contents);
  error.clear();
  return true;
}

bool ProjectImporter::readSettings(const std::string& source, ProjectSettings& settings, std::vector<std::string>& notes){
  ImportOptions options;
  ImportReport report;
  ProjectImport importer(options, report, nullptr);
  std::string error;
  return importer.open(source, error) && importer.settings(settings, notes);
}

}
}
