// Model files: binary FBX 7.x, read without a library.
//
// The format: a header ("Kaydara FBX Binary", the version), then a tree of
// records, each with a name, typed properties (numbers, strings, raw bytes,
// arrays of numbers, plain or zlib-compressed) and nested records. From
// version 7500 the records' offsets are 64 bits wide, before 32. The scene
// is in "Objects" (geometries, models, materials, textures, videos, each
// with a 64-bit id) and "Connections" (child id, parent id, and for
// textures the material's property they feed). Defaults of the objects'
// properties are in "Definitions" (property templates); "GlobalSettings"
// has the axes and the unit.

#include "fbxfile.h"

#include <cctype>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <map>
#include <set>
#include <unordered_map>
#include <vector>

#include <zlib.h>

#include "model.h"
#include "modelfile.h"
#include "../image/image.h"
#include "../image/loader.h"
#include "../io/Tracing.h"
#include "../platform/assets.h"
#include "../renderer/material.h"
#include "../renderer/scenenode.h"

TR_CHANNEL(CGE_FbxFile);

namespace CGE{

namespace{

const double kPi = 3.14159265358979323846;

//! a record's property: a number, a string or raw bytes, or an array
struct FbxProperty{
  //! FBX's type code: Y C I L F D (numbers), S R (string, raw), i l b f d (arrays)
  char type = 0;
  double number = 0;
  int64_t integer = 0;
  std::string text;
  std::vector<double> reals;
  std::vector<int64_t> ints;
  bool isNumber() const {return strchr("YCILFD", type) != nullptr;}
};

//! a record: its name, its properties and the records nested in it
struct FbxNode{
  std::string name;
  std::vector<FbxProperty> props;
  std::vector<FbxNode> children;

  //! the first nested record of that name, or nullptr
  const FbxNode* child(const char* childName) const{
    for (const FbxNode& node : children){
      if (node.name == childName)
        return &node;
    }
    return nullptr;
  }
  //! the property as a number (0 if it isn't one)
  double number(size_t index) const{
    return index < props.size() ? props[index].number : 0;
  }
  //! the property as a 64-bit integer (an id)
  int64_t integer(size_t index) const{
    return index < props.size() ? props[index].integer : 0;
  }
  const std::string& text(size_t index) const{
    static const std::string empty;
    return index < props.size() ? props[index].text : empty;
  }
  //! the first property of the first nested record of that name as a string
  std::string childText(const char* childName) const{
    const FbxNode* node = child(childName);
    return node ? node->text(0) : std::string();
  }
};

//! reads the record tree of a binary FBX file
class FbxParser{
public:
  FbxParser(const std::vector<uint8>& bytes) : mData(bytes.data()), mSize(bytes.size()), mVersion(0){
  }

  bool parse(FbxNode& root, std::string& error){
    static const char kMagic[] = "Kaydara FBX Binary  ";
    if (mSize < 27 || memcmp(mData, kMagic, 21) != 0){
      std::string start((const char*)mData, (std::min)(mSize, (size_t)1024));
      if (start.find("FBXHeaderExtension") != std::string::npos || start.compare(0, 5, "; FBX") == 0)
        error = "ASCII FBX is not supported (binary FBX 7.x is read)";
      else
        error = "not an FBX file";
      return false;
    }
    mVersion = readU32(23);
    if (mVersion < 7000 || mVersion >= 8000){
      error = "FBX version "+std::to_string(mVersion)+" is not supported (binary FBX 7.x is read)";
      return false;
    }
    size_t pos = 27;
    while (pos < mSize){
      FbxNode node;
      bool end = false;
      if (!readNode(pos, node, end, 0)){
        error = "the file is damaged ("+mError+")";
        return false;
      }
      if (end)
        break;
      root.children.push_back(std::move(node));
    }
    return true;
  }

  uint32 getVersion() const {return mVersion;}

private:
  uint32 readU32(size_t pos) const{
    uint32 v;
    memcpy(&v, mData+pos, 4);
    return v;
  }
  uint64 readU64(size_t pos) const{
    uint64 v;
    memcpy(&v, mData+pos, 8);
    return v;
  }

  bool fail(const std::string& message, size_t pos){
    mError = message+" at byte "+std::to_string(pos);
    return false;
  }

  //! a record at pos; end is set for the empty record that ends a list
  bool readNode(size_t& pos, FbxNode& node, bool& end, int depth){
    if (depth > 64)
      return fail("records nested too deep", pos);
    bool wide = mVersion >= 7500;
    size_t headerSize = wide ? 25 : 13;
    if (pos+headerSize > mSize)
      return fail("a record past the end", pos);
    uint64 endOffset, numProps, propsLength;
    if (wide){
      endOffset = readU64(pos);
      numProps = readU64(pos+8);
      propsLength = readU64(pos+16);
    }
    else{
      endOffset = readU32(pos);
      numProps = readU32(pos+4);
      propsLength = readU32(pos+8);
    }
    uint8 nameLength = mData[pos+headerSize-1];
    if (endOffset == 0 && numProps == 0 && propsLength == 0 && nameLength == 0){
      pos += headerSize;
      end = true;
      return true;
    }
    size_t start = pos;
    pos += headerSize;
    if (endOffset > mSize || endOffset < pos+nameLength || propsLength > endOffset-pos-nameLength)
      return fail("a record with a wrong length", start);
    node.name.assign((const char*)mData+pos, nameLength);
    pos += nameLength;
    size_t propsEnd = pos+(size_t)propsLength;
    if (numProps > propsLength)
      return fail("a record with a wrong number of properties", start);
    node.props.resize((size_t)numProps);
    for (FbxProperty& prop : node.props){
      if (!readProperty(pos, propsEnd, prop))
        return false;
    }
    if (pos != propsEnd)
      return fail("a record whose properties have a wrong length", start);
    while (pos < endOffset){
      FbxNode child;
      bool childEnd = false;
      if (!readNode(pos, child, childEnd, depth+1))
        return false;
      if (childEnd)
        break;
      node.children.push_back(std::move(child));
    }
    if (pos > endOffset)
      return fail("a record longer than its length", start);
    pos = (size_t)endOffset;
    return true;
  }

  bool readProperty(size_t& pos, size_t limit, FbxProperty& prop){
    if (pos >= limit)
      return fail("a property past its record", pos);
    size_t start = pos;
    prop.type = (char)mData[pos++];
    size_t available = limit-pos;
    switch (prop.type){
      case 'Y':{
        if (available < 2)
          return fail("a short property", start);
        int16_t v;
        memcpy(&v, mData+pos, 2);
        prop.integer = v;
        pos += 2;
        break;
      }
      case 'C':
        if (available < 1)
          return fail("a short property", start);
        prop.integer = mData[pos] ? 1 : 0;
        pos += 1;
        break;
      case 'I':{
        if (available < 4)
          return fail("a short property", start);
        int32_t v;
        memcpy(&v, mData+pos, 4);
        prop.integer = v;
        pos += 4;
        break;
      }
      case 'L':
        if (available < 8)
          return fail("a short property", start);
        memcpy(&prop.integer, mData+pos, 8);
        pos += 8;
        break;
      case 'F':{
        if (available < 4)
          return fail("a short property", start);
        float v;
        memcpy(&v, mData+pos, 4);
        prop.number = v;
        prop.integer = (int64_t)v;
        pos += 4;
        return true;
      }
      case 'D':
        if (available < 8)
          return fail("a short property", start);
        memcpy(&prop.number, mData+pos, 8);
        prop.integer = (int64_t)prop.number;
        pos += 8;
        return true;
      case 'S':
      case 'R':{
        if (available < 4)
          return fail("a short property", start);
        uint32 length = readU32(pos);
        pos += 4;
        if (length > limit-pos)
          return fail("a string past its record", start);
        prop.text.assign((const char*)mData+pos, length);
        pos += length;
        return true;
      }
      case 'f':
      case 'd':
      case 'l':
      case 'i':
      case 'b':
        return readArray(pos, limit, prop, start);
      default:
        return fail(std::string("a property of the unknown type '")+prop.type+"'", start);
    }
    prop.number = (double)prop.integer;
    return true;
  }

  bool readArray(size_t& pos, size_t limit, FbxProperty& prop, size_t start){
    if (limit-pos < 12)
      return fail("a short array", start);
    uint32 count = readU32(pos);
    uint32 encoding = readU32(pos+4);
    uint32 stored = readU32(pos+8);
    pos += 12;
    if (stored > limit-pos)
      return fail("an array past its record", start);
    size_t elementSize = prop.type == 'b' ? 1 : (prop.type == 'f' || prop.type == 'i') ? 4 : 8;
    uint64 length = (uint64)count*elementSize;
    //a compressed array can't grow by more than zlib's ratio (about 1032:1)
    if (length > ((uint64)1 << 31) || (encoding == 1 && length > (uint64)stored*1100+64))
      return fail("an array too long", start);
    std::vector<uint8> plain;
    const uint8* data = mData+pos;
    if (encoding == 0){
      if (stored != length)
        return fail("an array with a wrong length", start);
    }
    else if (encoding == 1){
      plain.resize((size_t)length);
      uLongf plainLength = (uLongf)length;
      if (uncompress(plain.data(), &plainLength, mData+pos, stored) != Z_OK || plainLength != length)
        return fail("a compressed array that can't be read", start);
      data = plain.data();
    }
    else
      return fail("an array of the unknown encoding "+std::to_string(encoding), start);
    pos += stored;
    if (prop.type == 'f' || prop.type == 'd'){
      prop.reals.resize(count);
      for (uint32 i = 0; i < count; ++i){
        if (prop.type == 'f'){
          float v;
          memcpy(&v, data+4*i, 4);
          prop.reals[i] = v;
        }
        else
          memcpy(&prop.reals[i], data+8*i, 8);
      }
    }
    else{
      prop.ints.resize(count);
      for (uint32 i = 0; i < count; ++i){
        if (prop.type == 'b')
          prop.ints[i] = data[i] ? 1 : 0;
        else if (prop.type == 'i'){
          int32_t v;
          memcpy(&v, data+4*i, 4);
          prop.ints[i] = v;
        }
        else
          memcpy(&prop.ints[i], data+8*i, 8);
      }
    }
    return true;
  }

  const uint8* mData;
  size_t mSize;
  uint32 mVersion;
  std::string mError;
};

//! a 4x4 matrix in doubles, column-major as the engine's
struct Mat4{
  double m[16];

  static Mat4 identity(){
    Mat4 r;
    for (int i = 0; i < 16; ++i)
      r.m[i] = i%5 == 0 ? 1 : 0;
    return r;
  }
  static Mat4 translation(const double t[3]){
    Mat4 r = identity();
    r.m[12] = t[0];
    r.m[13] = t[1];
    r.m[14] = t[2];
    return r;
  }
  static Mat4 scaling(const double s[3]){
    Mat4 r = identity();
    r.m[0] = s[0];
    r.m[5] = s[1];
    r.m[10] = s[2];
    return r;
  }
  //! a rotation around one axis (0: x, 1: y, 2: z), in degrees
  static Mat4 rotation(int axis, double degrees){
    Mat4 r = identity();
    double c = cos(degrees*kPi/180.0), s = sin(degrees*kPi/180.0);
    int a = (axis+1)%3, b = (axis+2)%3;
    r.m[a*4+a] = c;
    r.m[a*4+b] = s;
    r.m[b*4+a] = -s;
    r.m[b*4+b] = c;
    return r;
  }
  //! FBX's Euler angles in degrees: the order says which axis turns first (0: XYZ, ..., 5: ZYX)
  static Mat4 euler(const double angles[3], int order){
    static const int kOrders[6][3] = {{0, 1, 2}, {0, 2, 1}, {1, 2, 0}, {1, 0, 2}, {2, 0, 1}, {2, 1, 0}};
    const int* o = kOrders[order >= 0 && order < 6 ? order : 0];
    return rotation(o[2], angles[o[2]])*rotation(o[1], angles[o[1]])*rotation(o[0], angles[o[0]]);
  }

  Mat4 operator*(const Mat4& b) const{
    Mat4 r;
    for (int c = 0; c < 4; ++c){
      for (int row = 0; row < 4; ++row){
        double sum = 0;
        for (int k = 0; k < 4; ++k)
          sum += m[k*4+row]*b.m[c*4+k];
        r.m[c*4+row] = sum;
      }
    }
    return r;
  }

  void transformPoint(const double p[3], double out[3]) const{
    for (int row = 0; row < 3; ++row)
      out[row] = m[row]*p[0]+m[4+row]*p[1]+m[8+row]*p[2]+m[12+row];
  }

  //! the determinant of the upper 3x3 (negative: it mirrors)
  double determinant3() const{
    return m[0]*(m[5]*m[10]-m[9]*m[6])-m[4]*(m[1]*m[10]-m[9]*m[2])+m[8]*(m[1]*m[6]-m[5]*m[2]);
  }

  //! the inverse of an affine matrix (the identity if it can't be inverted)
  Mat4 inverseAffine() const{
    double det = determinant3();
    if (fabs(det) < 1e-300)
      return identity();
    Mat4 r = identity();
    r.m[0] = (m[5]*m[10]-m[9]*m[6])/det;
    r.m[4] = -(m[4]*m[10]-m[8]*m[6])/det;
    r.m[8] = (m[4]*m[9]-m[8]*m[5])/det;
    r.m[1] = -(m[1]*m[10]-m[9]*m[2])/det;
    r.m[5] = (m[0]*m[10]-m[8]*m[2])/det;
    r.m[9] = -(m[0]*m[9]-m[8]*m[1])/det;
    r.m[2] = (m[1]*m[6]-m[5]*m[2])/det;
    r.m[6] = -(m[0]*m[6]-m[4]*m[2])/det;
    r.m[10] = (m[0]*m[5]-m[4]*m[1])/det;
    for (int row = 0; row < 3; ++row)
      r.m[12+row] = -(r.m[row]*m[12]+r.m[4+row]*m[13]+r.m[8+row]*m[14]);
    return r;
  }

  bool isIdentity() const{
    for (int i = 0; i < 16; ++i){
      if (fabs(m[i]-(i%5 == 0 ? 1 : 0)) > 1e-12)
        return false;
    }
    return true;
  }

  Matrix toMatrix() const{
    float f[16];
    for (int i = 0; i < 16; ++i)
      f[i] = (float)m[i];
    return Matrix(f);
  }
};

//! an object's properties (Properties70) with the defaults of its type's template
class FbxProps{
public:
  FbxProps(const FbxNode* own, const FbxNode* defaults) : mOwn(own), mDefaults(defaults){
  }
  //! the property's record (P: name, type, label, flags, values...), or nullptr
  const FbxNode* find(const char* name) const{
    for (const FbxNode* list : {mOwn, mDefaults}){
      if (!list)
        continue;
      for (const FbxNode& p : list->children){
        if (p.text(0) == name)
          return &p;
      }
    }
    return nullptr;
  }
  bool has(const char* name) const {return find(name) != nullptr;}
  double number(const char* name, double fallback) const{
    const FbxNode* p = find(name);
    return p && p->props.size() > 4 && p->props[4].isNumber() ? p->props[4].number : fallback;
  }
  void vec3(const char* name, double out[3], double fallback) const{
    const FbxNode* p = find(name);
    for (int i = 0; i < 3; ++i)
      out[i] = p && p->props.size() > 4+(size_t)i && p->props[4+i].isNumber() ? p->props[4+i].number : fallback;
  }
  std::string text(const char* name) const{
    const FbxNode* p = find(name);
    return p ? p->text(4) : std::string();
  }
private:
  const FbxNode* mOwn;
  const FbxNode* mDefaults;
};

//! the name of an object ("name\x00\x01Class" in binary files)
std::string objectName(const FbxNode& node){
  std::string name = node.text(1);
  size_t separator = name.find(std::string("\x00\x01", 2));
  if (separator != std::string::npos)
    name.resize(separator);
  return name;
}

//! the image type from the first bytes
ImageLoader::Type imageType(const std::vector<uint8>& data){
  const uint8* d = data.data();
  size_t size = data.size();
  if (size >= 4 && d[0] == 0x89 && d[1] == 'P' && d[2] == 'N' && d[3] == 'G')
    return ImageLoader::PNG;
  if (size >= 3 && d[0] == 0xFF && d[1] == 0xD8 && d[2] == 0xFF)
    return ImageLoader::JPG;
  if (size >= 4 && ((d[0] == 'I' && d[1] == 'I' && d[2] == 42 && d[3] == 0) || (d[0] == 'M' && d[1] == 'M' && d[2] == 0 && d[3] == 42)))
    return ImageLoader::TIFF;
  if (size >= 2 && d[0] == 'B' && d[1] == 'M')
    return ImageLoader::BMP;
  if (size >= 3 && d[0] == 'G' && d[1] == 'I' && d[2] == 'F')
    return ImageLoader::GIF;
  return ImageLoader::UNKNOWN;
}

//! the file name of a path with / or \ separators
std::string baseName(const std::string& path){
  size_t slash = path.find_last_of("/\\");
  return slash == std::string::npos ? path : path.substr(slash+1);
}

//! how a layer element's values are found for a polygon corner
struct FbxLayer{
  enum Mapping {None, ByCorner, ByControlPoint, ByPolygon, AllSame};
  Mapping mapping = None;
  const std::vector<double>* values = nullptr;
  const std::vector<int64_t>* indices = nullptr;
  int components = 0;

  bool isValid() const {return mapping != None;}
  //! the first of the value's components for a corner, or -1 if there is none
  int64_t valueIndex(size_t corner, int64_t controlPoint, size_t polygon) const{
    int64_t i;
    switch (mapping){
      case ByCorner: i = (int64_t)corner; break;
      case ByControlPoint: i = controlPoint; break;
      case ByPolygon: i = (int64_t)polygon; break;
      case AllSame: i = 0; break;
      default: return -1;
    }
    if (indices){
      if (i < 0 || i >= (int64_t)indices->size())
        return -1;
      i = (*indices)[(size_t)i];
    }
    if (i < 0 || (uint64)(i+1)*components > values->size())
      return -1;
    return i*components;
  }
};

//! triangulates a polygon (its corners' positions): ear clipping in the plane it faces most, a fan if that fails
void triangulate(const std::vector<Vec3f>& points, std::vector<int>& result){
  size_t n = points.size();
  result.clear();
  if (n < 3)
    return;
  if (n == 3){
    result = {0, 1, 2};
    return;
  }
  //the polygon's normal (Newell), and the plane to project onto
  Vec3f normal(0, 0, 0);
  for (size_t i = 0; i < n; ++i){
    const Vec3f& a = points[i];
    const Vec3f& b = points[(i+1)%n];
    normal.x += (a.y-b.y)*(a.z+b.z);
    normal.y += (a.z-b.z)*(a.x+b.x);
    normal.z += (a.x-b.x)*(a.y+b.y);
  }
  int drop = fabs(normal.x) > fabs(normal.y) ? (fabs(normal.x) > fabs(normal.z) ? 0 : 2) : (fabs(normal.y) > fabs(normal.z) ? 1 : 2);
  int u = (drop+1)%3, v = (drop+2)%3;
  float sign = (drop == 0 ? normal.x : drop == 1 ? normal.y : normal.z) >= 0 ? 1.0f : -1.0f;
  auto coord = [&](size_t i, int axis){return axis == 0 ? points[i].x : axis == 1 ? points[i].y : points[i].z;};
  //twice the signed area of a triangle in the plane, positive if it turns as the polygon does
  auto area = [&](size_t a, size_t b, size_t c){
    return sign*((coord(b, u)-coord(a, u))*(coord(c, v)-coord(a, v))-(coord(c, u)-coord(a, u))*(coord(b, v)-coord(a, v)));
  };
  std::vector<size_t> left(n);
  for (size_t i = 0; i < n; ++i)
    left[i] = i;
  size_t guard = 0;
  while (left.size() > 3 && guard < n*n){
    ++guard;
    bool clipped = false;
    //from the second corner on, so that a convex polygon becomes a fan around the first
    for (size_t j = 0; j < left.size(); ++j){
      size_t i = (j+1)%left.size();
      size_t a = left[j], b = left[i], c = left[(i+1)%left.size()];
      if (area(a, b, c) <= 0)
        continue;
      bool inside = false;
      for (size_t p : left){
        if (p == a || p == b || p == c)
          continue;
        if (area(a, b, p) >= 0 && area(b, c, p) >= 0 && area(c, a, p) >= 0){
          inside = true;
          break;
        }
      }
      if (inside)
        continue;
      result.insert(result.end(), {(int)a, (int)b, (int)c});
      left.erase(left.begin()+i);
      clipped = true;
      break;
    }
    if (!clipped)
      break;
  }
  if (left.size() == 3){
    result.insert(result.end(), {(int)left[0], (int)left[1], (int)left[2]});
    return;
  }
  //degenerate or self-intersecting: a fan
  result.clear();
  for (size_t i = 1; i+1 < n; ++i)
    result.insert(result.end(), {0, (int)i, (int)(i+1)});
}

}

//! reads a binary FBX file into a ModelFile
class FbxReader{
public:
  FbxReader(ModelFile& model, const std::string& path) : mModel(model), mPath(path), mDefaultMaterial(nullptr){
  }

  //! bytes: the file's, if they are read already (else they are loaded from the path)
  bool read(std::string& error, std::vector<uint8>* preloaded = nullptr){
    std::vector<uint8> bytes;
    if (preloaded)
      bytes.swap(*preloaded);
    else if (!Assets::load(mPath, bytes)){
      error = "file not found";
      return false;
    }
    FbxParser parser(bytes);
    if (!parser.parse(mRoot, error))
      return false;
    bytes.clear();
    const FbxNode* objects = mRoot.child("Objects");
    const FbxNode* connections = mRoot.child("Connections");
    if (!objects){
      error = "the file has no objects";
      return false;
    }
    readTemplates();
    readAxes();
    for (const FbxNode& object : objects->children)
      mObjects[object.integer(0)] = &object;
    if (connections){
      for (const FbxNode& c : connections->children){
        if (c.name != "C" || c.props.size() < 3)
          continue;
        Connection connection;
        connection.child = c.integer(1);
        connection.parent = c.integer(2);
        connection.property = c.text(3);
        mChildren[connection.parent].push_back(connection);
      }
    }
    warnAboutLeftOut(*objects);

    mModel.mRoot.reset(new SceneNode(SceneNode::GROUP));
    std::set<int64_t> visited;
    for (const Connection& c : mChildren[0]){
      const FbxNode* object = findObject(c.child, "Model");
      if (object && c.property.empty())
        mModel.mRoot->addChild(readModel(*object, visited));
    }
    return true;
  }

private:
  struct Connection{
    int64_t child = 0;
    int64_t parent = 0;
    //! the parent's property it connects to (for textures: "DiffuseColor", ...); empty for object to object
    std::string property;
  };

  //! a message once per file
  void warn(const std::string& message){
    TR_USE(CGE_FbxFile);
    if (mWarned.insert(message).second){
      TR_WARN("%s: %s", mPath.c_str(), message.c_str());
      mModel.mWarnings.push_back(message);
    }
  }

  const FbxNode* findObject(int64_t id, const char* kind) const{
    auto found = mObjects.find(id);
    if (found == mObjects.end() || found->second->name != kind)
      return nullptr;
    return found->second;
  }

  //! the objects of a kind connected below an object (object to object), in the file's order
  std::vector<const FbxNode*> childrenOf(int64_t id, const char* kind){
    std::vector<const FbxNode*> result;
    auto found = mChildren.find(id);
    if (found == mChildren.end())
      return result;
    for (const Connection& c : found->second){
      const FbxNode* object = findObject(c.child, kind);
      if (object && c.property.empty())
        result.push_back(object);
    }
    return result;
  }

  //! the property templates of Definitions, by object type ("Model", "Material", ...)
  void readTemplates(){
    const FbxNode* definitions = mRoot.child("Definitions");
    if (!definitions)
      return;
    for (const FbxNode& type : definitions->children){
      if (type.name != "ObjectType")
        continue;
      const FbxNode* tmpl = type.child("PropertyTemplate");
      if (tmpl && tmpl->child("Properties70"))
        mTemplates[type.text(0)] = tmpl->child("Properties70");
    }
  }

  FbxProps propsOf(const FbxNode& object) const{
    auto found = mTemplates.find(object.name);
    return FbxProps(object.child("Properties70"), found == mTemplates.end() ? nullptr : found->second);
  }

  //! the conversion from the file's axes and unit into the engine's (y up, z to the front, x to the right; metres)
  void readAxes(){
    const FbxNode* settings = mRoot.child("GlobalSettings");
    FbxProps props(settings ? settings->child("Properties70") : nullptr, nullptr);
    int up = (int)props.number("UpAxis", 1), front = (int)props.number("FrontAxis", 2), coord = (int)props.number("CoordAxis", 0);
    double upSign = props.number("UpAxisSign", 1) < 0 ? -1 : 1;
    double frontSign = props.number("FrontAxisSign", 1) < 0 ? -1 : 1;
    double coordSign = props.number("CoordAxisSign", 1) < 0 ? -1 : 1;
    //centimetres by default
    double unit = props.number("UnitScaleFactor", 1)/100.0;
    if (!(unit > 0))
      unit = 0.01;
    mConvert = Mat4::identity();
    bool valid = up >= 0 && up < 3 && front >= 0 && front < 3 && coord >= 0 && coord < 3 && up != front && up != coord && front != coord;
    if (!valid)
      warn("the file's axes can't be read; y is taken as up");
    else{
      //the engine's x, y and z are the file's coord, up and front axes
      for (int i = 0; i < 16; ++i)
        mConvert.m[i] = i == 15 ? 1 : 0;
      mConvert.m[coord*4+0] = coordSign;
      mConvert.m[up*4+1] = upSign;
      mConvert.m[front*4+2] = frontSign;
    }
    double s[3] = {unit, unit, unit};
    mConvert = Mat4::scaling(s)*mConvert;
    mConvertInverse = mConvert.inverseAffine();
  }

  //! what the reader leaves out, once each
  void warnAboutLeftOut(const FbxNode& objects){
    for (const FbxNode& object : objects.children){
      const std::string& kind = object.text(2);
      if (object.name == "Deformer" && kind == "Skin")
        warn("skins are left out");
      else if (object.name == "Deformer" && kind == "BlendShape")
        warn("morph targets are left out");
      else if (object.name == "AnimationCurve")
        warn("animations are left out");
      else if (object.name == "Geometry" && kind != "Mesh")
        warn("geometry of the type "+kind+" is left out (meshes are read)");
      else if (object.name == "NodeAttribute" && kind == "Camera")
        warn("cameras are left out");
      else if (object.name == "NodeAttribute" && kind == "Light")
        warn("lights are left out");
    }
  }

  //! the node's transformation in the file's space (FBX's chain of offsets, pivots and rotations)
  Mat4 localTransformation(const FbxProps& props){
    double t[3], r[3], s[3], pre[3], post[3], rOff[3], rPivot[3], sOff[3], sPivot[3];
    props.vec3("Lcl Translation", t, 0);
    props.vec3("Lcl Rotation", r, 0);
    props.vec3("Lcl Scaling", s, 1);
    props.vec3("RotationOffset", rOff, 0);
    props.vec3("RotationPivot", rPivot, 0);
    props.vec3("ScalingOffset", sOff, 0);
    props.vec3("ScalingPivot", sPivot, 0);
    bool rotationActive = props.number("RotationActive", 0) != 0;
    int order = rotationActive ? (int)props.number("RotationOrder", 0) : 0;
    Mat4 preRotation = Mat4::identity(), postRotation = Mat4::identity();
    if (rotationActive){
      props.vec3("PreRotation", pre, 0);
      props.vec3("PostRotation", post, 0);
      preRotation = Mat4::euler(pre, 0);
      postRotation = Mat4::euler(post, 0);
    }
    double minus[3];
    Mat4 m = Mat4::translation(t)*Mat4::translation(rOff)*Mat4::translation(rPivot)*preRotation*Mat4::euler(r, order)*
      postRotation.inverseAffine();
    for (int i = 0; i < 3; ++i)
      minus[i] = -rPivot[i];
    m = m*Mat4::translation(minus)*Mat4::translation(sOff)*Mat4::translation(sPivot)*Mat4::scaling(s);
    for (int i = 0; i < 3; ++i)
      minus[i] = -sPivot[i];
    return m*Mat4::translation(minus);
  }

  //! the transformation of the node's geometry alone (not of its children)
  Mat4 geometricTransformation(const FbxProps& props){
    double t[3], r[3], s[3];
    props.vec3("GeometricTranslation", t, 0);
    props.vec3("GeometricRotation", r, 0);
    props.vec3("GeometricScaling", s, 1);
    return Mat4::translation(t)*Mat4::euler(r, 0)*Mat4::scaling(s);
  }

  SceneNode* readModel(const FbxNode& object, std::set<int64_t>& visited){
    int64_t id = object.integer(0);
    visited.insert(id);
    FbxProps props = propsOf(object);
    std::vector<const FbxNode*> geometries = childrenOf(id, "Geometry");
    SceneNode* node = nullptr;
    const FbxNode* geometry = nullptr;
    for (const FbxNode* g : geometries){
      if (g->text(2) == "Mesh"){
        geometry = g;
        break;
      }
    }
    if (geometry){
      Mesh* mesh = meshFor(object, *geometry, geometricTransformation(props));
      if (mesh)
        node = new Model(mesh);
    }
    if (!node)
      node = new SceneNode(SceneNode::GROUP);
    node->setName(objectName(object));
    int inherit = (int)props.number("InheritType", 1);
    if (inherit != 1)
      warn("node "+objectName(object)+" inherits its parent's scale in another way than the engine (InheritType "+
        std::to_string(inherit)+")");
    node->setTrafo((mConvert*localTransformation(props)*mConvertInverse).toMatrix());
    for (const FbxNode* child : childrenOf(id, "Model")){
      if (visited.count(child->integer(0)) == 0)
        node->addChild(readModel(*child, visited));
    }
    return node;
  }

  //! the mesh of a model: its geometry with its materials, shared by models with the same ones
  Mesh* meshFor(const FbxNode& model, const FbxNode& geometry, const Mat4& geometric){
    std::vector<int64_t> key;
    key.push_back(geometry.integer(0));
    std::vector<const FbxNode*> materials = childrenOf(model.integer(0), "Material");
    for (const FbxNode* m : materials)
      key.push_back(m->integer(0));
    //a geometric transformation belongs to the one node
    if (!geometric.isIdentity())
      key.push_back(model.integer(0));
    auto found = mMeshes.find(key);
    if (found != mMeshes.end())
      return found->second;
    std::unique_ptr<Mesh> mesh = readMesh(model, geometry, materials, mConvert*geometric);
    Mesh* result = mesh.get();
    if (mesh)
      mModel.mMeshes.push_back(std::move(mesh));
    mMeshes[key] = result;
    return result;
  }

  //! a layer element of the geometry (the first of its kind)
  FbxLayer layer(const FbxNode& geometry, const char* element, const char* valuesName, const char* indexName,
    int components, const std::string& mesh){
    FbxLayer result;
    const FbxNode* node = geometry.child(element);
    if (!node)
      return result;
    std::string mapping = node->childText("MappingInformationType");
    std::string reference = node->childText("ReferenceInformationType");
    const FbxNode* values = node->child(valuesName);
    if (!values || values->props.empty()){
      warn("mesh "+mesh+": "+element+" without values is left out");
      return result;
    }
    const FbxProperty& prop = values->props[0];
    result.values = &prop.reals;
    if (prop.type == 'i' || prop.type == 'l'){
      //the material indices are integers; they're converted where they're read
      warn("mesh "+mesh+": "+element+" with integer values is left out");
      return result;
    }
    result.components = components;
    if (reference == "IndexToDirect" || reference == "Index"){
      const FbxNode* indices = node->child(indexName);
      if (!indices || indices->props.empty()){
        warn("mesh "+mesh+": "+element+" without its indices is left out");
        return result;
      }
      result.indices = &indices->props[0].ints;
    }
    else if (reference != "Direct"){
      warn("mesh "+mesh+": "+element+" with the reference type "+reference+" is left out");
      return result;
    }
    if (mapping == "ByPolygonVertex")
      result.mapping = FbxLayer::ByCorner;
    else if (mapping == "ByVertice" || mapping == "ByVertex" || mapping == "ByControlPoint")
      result.mapping = FbxLayer::ByControlPoint;
    else if (mapping == "ByPolygon")
      result.mapping = FbxLayer::ByPolygon;
    else if (mapping == "AllSame")
      result.mapping = FbxLayer::AllSame;
    else
      warn("mesh "+mesh+": "+element+" mapped "+mapping+" is left out");
    return result;
  }

  std::unique_ptr<Mesh> readMesh(const FbxNode& model, const FbxNode& geometry, const std::vector<const FbxNode*>& materials,
    const Mat4& transform){
    std::string name = objectName(geometry);
    if (name.empty())
      name = objectName(model);
    const FbxNode* verticesNode = geometry.child("Vertices");
    const FbxNode* indexNode = geometry.child("PolygonVertexIndex");
    if (!verticesNode || verticesNode->props.empty() || !indexNode || indexNode->props.empty() ||
      verticesNode->props[0].reals.size()%3 != 0){
      warn("mesh "+name+" without readable vertices or polygons is left out");
      return nullptr;
    }
    const std::vector<double>& points = verticesNode->props[0].reals;
    const std::vector<int64_t>& polygonIndices = indexNode->props[0].ints;
    int64_t numPoints = (int64_t)points.size()/3;

    FbxLayer normals = layer(geometry, "LayerElementNormal", "Normals", "NormalsIndex", 3, name);
    FbxLayer uvs = layer(geometry, "LayerElementUV", "UV", "UVIndex", 2, name);
    FbxLayer colors = layer(geometry, "LayerElementColor", "Colors", "ColorIndex", 4, name);
    //the material of each polygon, an index into the model's materials
    const std::vector<int64_t>* materialIndices = nullptr;
    bool materialPerPolygon = false;
    if (const FbxNode* element = geometry.child("LayerElementMaterial")){
      const FbxNode* values = element->child("Materials");
      std::string mapping = element->childText("MappingInformationType");
      if (values && !values->props.empty() && (mapping == "ByPolygon" || mapping == "AllSame")){
        materialIndices = &values->props[0].ints;
        materialPerPolygon = mapping == "ByPolygon";
      }
      else if (values)
        warn("mesh "+name+": materials mapped "+mapping+" are left out");
    }

    //the normals turn with the inverse transpose
    Mat4 normalMatrix = transform.inverseAffine();
    bool mirrored = transform.determinant3() < 0;

    std::unique_ptr<Mesh> mesh(new Mesh());
    mesh->setName(name);
    mesh->setFilename(mPath);
    //each distinct corner (point, normal, texture coordinates, colour) becomes one vertex
    std::unordered_map<std::string, int> vertexOf;
    std::vector<int> cornerVertex;
    std::vector<Vec3f> flatNormals;
    //the triangles by the model's material slot
    std::map<int, std::vector<int>> triangles;
    std::map<int, std::vector<int>> flatNormalIndices;
    bool badIndices = false, badLayers = false;
    size_t polygon = 0;
    size_t polygonStart = 0;
    std::vector<Vec3f> polygonPoints;
    std::vector<int> polygonTriangles;
    for (size_t corner = 0; corner < polygonIndices.size(); ++corner){
      int64_t index = polygonIndices[corner];
      bool last = index < 0;
      if (last)
        index = ~index;
      if (index >= numPoints){
        badIndices = true;
        index = 0;
      }
      double p[3], tp[3];
      for (int k = 0; k < 3; ++k)
        p[k] = points[(size_t)(3*index+k)];
      transform.transformPoint(p, tp);
      float key[10] = {(float)tp[0], (float)tp[1], (float)tp[2], 0, 0, 0, 0, 0, 0, 0};
      float n[3] = {0, 0, 0}, uv[2] = {0, 0}, color[4] = {1, 1, 1, 1};
      if (normals.isValid()){
        int64_t i = normals.valueIndex(corner, index, polygon);
        if (i < 0)
          badLayers = true;
        else{
          const std::vector<double>& v = *normals.values;
          //inverse transpose: the inverse's columns
          double tn[3];
          for (int row = 0; row < 3; ++row)
            tn[row] = normalMatrix.m[row*4]*v[(size_t)i]+normalMatrix.m[row*4+1]*v[(size_t)i+1]+normalMatrix.m[row*4+2]*v[(size_t)i+2];
          double length = sqrt(tn[0]*tn[0]+tn[1]*tn[1]+tn[2]*tn[2]);
          for (int k = 0; k < 3; ++k)
            n[k] = (float)(length > 0 ? tn[k]/length : tn[k]);
        }
      }
      if (uvs.isValid()){
        int64_t i = uvs.valueIndex(corner, index, polygon);
        if (i < 0)
          badLayers = true;
        else{
          uv[0] = (float)(*uvs.values)[(size_t)i];
          uv[1] = (float)(*uvs.values)[(size_t)i+1];
        }
      }
      if (colors.isValid()){
        int64_t i = colors.valueIndex(corner, index, polygon);
        if (i < 0)
          badLayers = true;
        else{
          for (int k = 0; k < 4; ++k)
            color[k] = (float)(*colors.values)[(size_t)i+k];
        }
      }
      memcpy(key+3, n, sizeof(n));
      memcpy(key+6, uv, sizeof(uv));
      std::string bytes((const char*)key, 8*sizeof(float));
      bytes.append((const char*)color, sizeof(color));
      auto found = vertexOf.find(bytes);
      int vertex;
      if (found == vertexOf.end()){
        vertex = mesh->getNumVertices();
        mesh->addVertex((float)tp[0], (float)tp[1], (float)tp[2]);
        if (normals.isValid())
          mesh->addNormal(n[0], n[1], n[2]);
        if (uvs.isValid())
          mesh->addTexCoord(uv[0], uv[1]);
        if (colors.isValid())
          mesh->addColor(color[0], color[1], color[2], color[3]);
        vertexOf[bytes] = vertex;
      }
      else
        vertex = found->second;
      cornerVertex.push_back(vertex);
      polygonPoints.push_back(Vec3f((float)tp[0], (float)tp[1], (float)tp[2]));
      if (!last)
        continue;

      //the polygon is complete
      int slot = 0;
      if (materialIndices && !materialIndices->empty()){
        size_t i = materialPerPolygon ? polygon : 0;
        slot = i < materialIndices->size() ? (int)(*materialIndices)[i] : 0;
      }
      triangulate(polygonPoints, polygonTriangles);
      std::vector<int>& list = triangles[slot];
      for (size_t t = 0; t+2 < polygonTriangles.size(); t += 3){
        int a = cornerVertex[polygonStart+polygonTriangles[t]];
        int b = cornerVertex[polygonStart+polygonTriangles[t+1]];
        int c = cornerVertex[polygonStart+polygonTriangles[t+2]];
        if (mirrored)
          std::swap(b, c);
        list.insert(list.end(), {a, b, c});
        if (!normals.isValid()){
          //without normals, each triangle gets its own (flat shading)
          Vec3f pa = mesh->getVertex(a), pb = mesh->getVertex(b), pc = mesh->getVertex(c);
          Vec3f fn = (pb-pa).cross(pc-pa);
          if (fn.length() > 0)
            fn.normalize();
          flatNormalIndices[slot].push_back((int)flatNormals.size());
          flatNormals.push_back(fn);
        }
      }
      ++polygon;
      polygonStart = corner+1;
      polygonPoints.clear();
    }
    if (polygonStart != polygonIndices.size())
      warn("mesh "+name+": the last polygon isn't closed and is left out");
    if (badIndices)
      warn("mesh "+name+": polygons with corners past the vertices use the first vertex");
    if (badLayers)
      warn("mesh "+name+": normals, texture coordinates or colours past their values are left as defaults");
    for (const Vec3f& fn : flatNormals)
      mesh->addNormal(fn.x, fn.y, fn.z);

    bool missingMaterial = false;
    for (auto& entry : triangles){
      int slot = entry.first;
      Material* material;
      if (slot >= 0 && slot < (int)materials.size())
        material = materialFor(*materials[(size_t)slot]);
      else{
        missingMaterial = true;
        material = defaultMaterial();
      }
      int materialIndex = mesh->addMaterial(material, false);
      int first = mesh->getNumTriangles();
      const std::vector<int>& list = entry.second;
      for (size_t t = 0; t+2 < list.size(); t += 3){
        int nIndex[3];
        for (int k = 0; k < 3; ++k)
          nIndex[k] = normals.isValid() ? list[t+k] : flatNormalIndices[slot][t/3];
        int tc[3] = {-1, -1, -1};
        if (uvs.isValid()){
          for (int k = 0; k < 3; ++k)
            tc[k] = list[t+k];
        }
        mesh->addTriangle(list[t], list[t+1], list[t+2], tc[0], tc[1], tc[2], nIndex[0], nIndex[1], nIndex[2]);
      }
      mesh->addSubMesh(first, mesh->getNumTriangles()-first, materialIndex);
    }
    if (missingMaterial)
      warn("mesh "+name+": polygons without a material get a grey one");
    return mesh;
  }

  Material* defaultMaterial(){
    if (!mDefaultMaterial){
      Material* material = new Material("default");
      material->setDiffuse(Color(0.8f, 0.8f, 0.8f, 1));
      material->setAmbient(Color(0.2f, 0.2f, 0.2f, 1));
      material->setSpecular(Color(0, 0, 0, 1));
      material->setAlphaMode(Material::AlphaMode::Opaque);
      mModel.mMaterials.emplace_back(material);
      mDefaultMaterial = material;
    }
    return mDefaultMaterial;
  }

  //! the material, one for all meshes using it
  Material* materialFor(const FbxNode& object){
    auto found = mMaterials.find(object.integer(0));
    if (found != mMaterials.end())
      return found->second;
    Material* material = readMaterial(object);
    mModel.mMaterials.emplace_back(material);
    mMaterials[object.integer(0)] = material;
    return material;
  }

  static float clamp01(double v){
    return (float)(v < 0 ? 0 : v > 1 ? 1 : v);
  }

  //! a Lambert or Phong material (others as far as they have their colours) as a Phong material
  Material* readMaterial(const FbxNode& object){
    std::string name = objectName(object);
    Material* result = new Material(name);
    FbxProps props = propsOf(object);
    std::string shading = object.childText("ShadingModel");
    for (char& c : shading)
      c = (char)tolower((unsigned char)c);
    double diffuse[3], specular[3], emissive[3];
    double diffuseFactor = props.number("DiffuseFactor", 1);
    props.vec3("DiffuseColor", diffuse, 0.8);
    //Maya's standard surface has its colour elsewhere
    if (!props.has("DiffuseColor") && props.has("Maya|baseColor")){
      props.vec3("Maya|baseColor", diffuse, 0.8);
      diffuseFactor = props.number("Maya|base", 1);
    }
    result->setDiffuse(Color(clamp01(diffuse[0]*diffuseFactor), clamp01(diffuse[1]*diffuseFactor), clamp01(diffuse[2]*diffuseFactor), 1));
    //a little light from all sides, so that the sides away from the lights aren't black (as for glTF)
    result->setAmbient(Color(0.2f, 0.2f, 0.2f, 1));
    if (shading == "phong" || props.has("SpecularColor")){
      props.vec3("SpecularColor", specular, 0.2);
      double factor = props.number("SpecularFactor", 1);
      result->setSpecular(Color(clamp01(specular[0]*factor), clamp01(specular[1]*factor), clamp01(specular[2]*factor), 1));
      double power = props.number("ShininessExponent", props.number("Shininess", 20));
      result->setPower((float)(std::min)(128.0, (std::max)(1.0, power)));
    }
    else
      result->setSpecular(Color(0, 0, 0, 1));
    props.vec3("EmissiveColor", emissive, 0);
    double emissiveFactor = props.number("EmissiveFactor", 1);
    result->setEmissive(Color(clamp01(emissive[0]*emissiveFactor), clamp01(emissive[1]*emissiveFactor), clamp01(emissive[2]*emissiveFactor), 1));
    //Opacity if the file has it; otherwise from the transparency's colour and factor
    double opacity;
    if (props.has("Opacity"))
      opacity = props.number("Opacity", 1);
    else{
      double transparent[3];
      props.vec3("TransparentColor", transparent, 0);
      opacity = 1-props.number("TransparencyFactor", 0)*(transparent[0]+transparent[1]+transparent[2])/3;
    }
    result->setOpacity(clamp01(opacity));
    result->setAlphaMode(opacity < 1 ? Material::AlphaMode::Blend : Material::AlphaMode::Opaque);
    //the textures connected to the material's properties
    auto found = mChildren.find(object.integer(0));
    if (found != mChildren.end()){
      for (const Connection& c : found->second){
        const FbxNode* texture = findObject(c.child, "Texture");
        if (!texture)
          continue;
        if (c.property == "DiffuseColor" || c.property == "Maya|baseColor")
          result->setDiffuseTexture(readTexture(*texture));
        else
          warn("material "+name+": its "+(c.property.empty() ? std::string("unconnected") : c.property)+
            " texture is left out (diffuse textures are read)");
      }
    }
    return result;
  }

  //! the texture's image: embedded in its video, or the file next to the model; nullptr if it can't be read
  std::shared_ptr<MaterialTexture> readTexture(const FbxNode& texture){
    int64_t id = texture.integer(0);
    auto cached = mTextures.find(id);
    if (cached != mTextures.end())
      return cached->second;
    std::vector<uint8> bytes;
    std::string name;
    //the image file's asset path; empty for an embedded image
    std::string assetPath;
    std::vector<std::string> paths;
    for (const FbxNode* video : childrenOf(id, "Video")){
      const FbxNode* content = video->child("Content");
      if (content && !content->props.empty() && !content->props[0].text.empty()){
        const std::string& data = content->props[0].text;
        bytes.assign(data.begin(), data.end());
      }
      paths.push_back(video->childText("RelativeFilename"));
      paths.push_back(video->childText("Filename"));
    }
    paths.push_back(texture.childText("RelativeFilename"));
    paths.push_back(texture.childText("FileName"));
    for (const std::string& path : paths){
      if (name.empty() && !path.empty())
        name = baseName(path);
    }
    if (name.empty())
      name = objectName(texture);
    if (bytes.empty()){
      std::string dir = mPath.substr(0, mPath.find_last_of("/\\")+1);
      std::vector<std::string> candidates;
      for (const std::string& path : paths){
        if (path.empty())
          continue;
        std::string slashed = path;
        std::replace(slashed.begin(), slashed.end(), '\\', '/');
        bool absolute = slashed[0] == '/' || (slashed.size() > 1 && slashed[1] == ':');
        if (!absolute)
          candidates.push_back(dir+slashed);
        candidates.push_back(dir+baseName(slashed));
      }
      for (const std::string& candidate : candidates){
        if (!Assets::exists(candidate))
          continue;
        //an image file: shared with the other model files that use it
        if (std::shared_ptr<MaterialTexture> shared = MaterialTexture::findShared(candidate)){
          mTextures[id] = shared;
          return shared;
        }
        if (Assets::load(candidate, bytes)){
          assetPath = candidate;
          break;
        }
      }
      if (bytes.empty()){
        warn("image "+name+" was not found");
        mTextures[id] = nullptr;
        return nullptr;
      }
    }
    std::shared_ptr<MaterialTexture> result;
    ImageLoader::Type type = imageType(bytes);
    std::unique_ptr<Image> decoded;
    if (type != ImageLoader::UNKNOWN)
      decoded.reset(ImageLoader::load(bytes.data(), (unsigned)bytes.size(), type));
    if (decoded && decoded->getWidth() > 0 && decoded->getHeight() > 0){
      if (!assetPath.empty())
        result = MaterialTexture::addShared(assetPath, std::move(decoded));
      else
        result = std::make_shared<MaterialTexture>(std::move(decoded), mPath+": "+name);
    }
    else
      warn("image "+name+" could not be decoded (PNG, JPEG, TIFF, BMP and GIF are supported)");
    mTextures[id] = result;
    return result;
  }

  ModelFile& mModel;
  std::string mPath;
  FbxNode mRoot;
  std::map<int64_t, const FbxNode*> mObjects;
  std::map<int64_t, std::vector<Connection>> mChildren;
  std::map<std::string, const FbxNode*> mTemplates;
  //! from the file's space into the engine's, and back
  Mat4 mConvert;
  Mat4 mConvertInverse;
  //! the meshes by geometry and materials (and model, if it has a geometric transformation)
  std::map<std::vector<int64_t>, Mesh*> mMeshes;
  std::map<int64_t, Material*> mMaterials;
  Material* mDefaultMaterial;
  std::map<int64_t, std::shared_ptr<MaterialTexture>> mTextures;
  std::set<std::string> mWarned;
};

bool readFbx(ModelFile& model, const std::string& path, std::string& error, std::vector<uint8_t>* bytes){
  FbxReader reader(model, path);
  return reader.read(error, bytes);
}

}
