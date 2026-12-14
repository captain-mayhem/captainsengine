// A static mesh's mesh description (its source geometry), read without
// Unreal's code, as Unreal Engine 4.22 writes it into the bulk data:
// - five element arrays: vertices, vertex instances, edges, polygons and
//   polygon groups, each as a bit array (the number of bits, then 32-bit
//   words; a set bit is an element in use) followed by what each element
//   stores: nothing for vertices and groups, the vertex for an instance,
//   two vertices for an edge, and for a polygon its corners (a count and
//   the vertex instances) and its group;
// - five attribute sets, one per element kind: the number of elements, the
//   number of attributes, then per attribute its name (a string), its type
//   (0 a 4-float vector, 1 a 3-float vector, 2 a 2-float vector, 3 float,
//   4 int, 5 bool, 6 name), the number of elements, the number of indices
//   (texture coordinates have one per UV channel) and per index the values:
//   an element size and a count followed by the raw values, or for names a
//   count and the strings; then the default value and 32-bit flags.
// Names are written as strings here (a count with the terminating zero,
// negative for UTF-16), not as indices into the package's names.

#include "meshdescription.h"

#include <cstring>

namespace CGE{
namespace Unreal{

namespace{

enum AttributeType{
  kVector4 = 0,
  kVector3 = 1,
  kVector2 = 2,
  kFloat = 3,
  kInt = 4,
  kBool = 5,
  kName = 6,
};

//! the size of a value in the raw arrays; 0 for names (stored as strings)
size_t valueSize(int32_t type){
  switch (type){
    case kVector4: return 16;
    case kVector3: return 12;
    case kVector2: return 8;
    case kFloat: return 4;
    case kInt: return 4;
    case kBool: return 1;
  }
  return 0;
}

class Reader{
public:
  Reader(const std::vector<uint8_t>& data) : data_(data) {}

  bool ok() const {return error_.empty();}
  const std::string& error() const {return error_;}
  size_t pos() const {return pos_;}
  bool atEnd() const {return pos_ == data_.size();}

  void fail(const std::string& message){
    if (error_.empty())
      error_ = message + " (at byte " + std::to_string(pos_) + ")";
  }

  int32_t i32(){
    if (!has(4))
      return 0;
    int32_t v;
    memcpy(&v, data_.data() + pos_, 4);
    pos_ += 4;
    return v;
  }

  bool has(size_t n){
    if (!ok())
      return false;
    if (n > data_.size() - pos_){
      fail("the mesh description is shorter than it says");
      return false;
    }
    return true;
  }

  const uint8_t* take(size_t n){
    if (!has(n))
      return nullptr;
    const uint8_t* p = data_.data() + pos_;
    pos_ += n;
    return p;
  }

  //! a count of elements of at least minSize bytes each, checked against what is left
  int32_t count(size_t minSize){
    int32_t n = i32();
    if (ok() && (n < 0 || (minSize > 0 && (size_t)n > (data_.size() - pos_) / minSize)))
      fail("a count (" + std::to_string(n) + ") past the end of the data");
    return ok() ? n : 0;
  }

  std::string string(){
    int32_t n = i32();
    if (!ok())
      return std::string();
    std::string result;
    if (n >= 0){
      const uint8_t* p = take((size_t)n);
      if (!p)
        return std::string();
      for (int32_t i = 0; i < n && p[i] != 0; ++i){
        // Latin-1 as UTF-8
        if (p[i] < 0x80)
          result += (char)p[i];
        else{
          result += (char)(0xC0 | (p[i] >> 6));
          result += (char)(0x80 | (p[i] & 0x3F));
        }
      }
    }
    else{
      if (n == INT32_MIN){
        fail("a string's length is damaged");
        return std::string();
      }
      size_t chars = (size_t)-(int64_t)n;
      const uint8_t* p = take(chars * 2);
      if (!p)
        return std::string();
      for (size_t i = 0; i < chars; ++i){
        uint32_t c = p[2*i] | (p[2*i+1] << 8);
        if (c == 0)
          break;
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < chars){
          uint32_t low = p[2*i+2] | (p[2*i+3] << 8);
          if (low >= 0xDC00 && low < 0xE000){
            c = 0x10000 + ((c - 0xD800) << 10) + (low - 0xDC00);
            ++i;
          }
        }
        if (c < 0x80)
          result += (char)c;
        else if (c < 0x800){
          result += (char)(0xC0 | (c >> 6));
          result += (char)(0x80 | (c & 0x3F));
        }
        else if (c < 0x10000){
          result += (char)(0xE0 | (c >> 12));
          result += (char)(0x80 | ((c >> 6) & 0x3F));
          result += (char)(0x80 | (c & 0x3F));
        }
        else{
          result += (char)(0xF0 | (c >> 18));
          result += (char)(0x80 | ((c >> 12) & 0x3F));
          result += (char)(0x80 | ((c >> 6) & 0x3F));
          result += (char)(0x80 | (c & 0x3F));
        }
      }
    }
    return result;
  }

  //! an element array's bit array: the number of elements; elements removed (unset bits) aren't read
  int32_t elements(const char* what){
    int32_t bits = count(0);
    if (!ok())
      return 0;
    size_t words = ((size_t)bits + 31) / 32;
    const uint8_t* p = take(words * 4);
    if (!p)
      return 0;
    for (int32_t i = 0; i < bits; ++i){
      if ((p[i / 8] & (1 << (i % 8))) == 0){
        fail(std::string("the mesh description has removed ") + what + ", which isn't read");
        return 0;
      }
    }
    return bits;
  }

private:
  const std::vector<uint8_t>& data_;
  size_t pos_ = 0;
  std::string error_;
};

//! the floats of an attribute's raw values
void copyFloats(const uint8_t* p, size_t count, std::vector<float>& out){
  out.resize(count);
  if (count > 0)
    memcpy(out.data(), p, count * 4);
}

}

bool readMeshDescription(const std::vector<uint8_t>& data, MeshDescription& mesh, std::string& error){
  mesh = MeshDescription();
  Reader r(data);
  int32_t vertices = r.elements("vertices");
  int32_t instances = r.elements("vertex instances");
  mesh.instanceVertices.resize((size_t)instances);
  for (int32_t i = 0; i < instances && r.ok(); ++i)
    mesh.instanceVertices[(size_t)i] = r.i32();
  int32_t edges = r.elements("edges");
  for (int32_t i = 0; i < edges && r.ok(); ++i){
    r.i32();
    r.i32();
  }
  int32_t polygons = r.elements("polygons");
  mesh.polygons.resize((size_t)polygons);
  for (int32_t i = 0; i < polygons && r.ok(); ++i){
    MeshDescription::Polygon& polygon = mesh.polygons[(size_t)i];
    int32_t corners = r.count(4);
    polygon.corners.resize((size_t)corners);
    for (int32_t c = 0; c < corners && r.ok(); ++c)
      polygon.corners[(size_t)c] = r.i32();
    polygon.group = r.i32();
  }
  mesh.groupCount = r.elements("polygon groups");

  // the attribute sets of the vertices, instances, edges, polygons and groups
  const int32_t counts[5] = {vertices, instances, edges, polygons, mesh.groupCount};
  for (int set = 0; set < 5 && r.ok(); ++set){
    int32_t elements = r.i32();
    if (r.ok() && elements != counts[set])
      r.fail("an attribute set is for " + std::to_string(elements) + " elements, not " + std::to_string(counts[set]));
    int32_t attributes = r.count(12);
    for (int32_t a = 0; a < attributes && r.ok(); ++a){
      std::string name = r.string();
      int32_t type = r.i32();
      int32_t attributeElements = r.i32();
      int32_t indices = r.count(4);
      if (!r.ok())
        break;
      if (type < kVector4 || type > kName){
        r.fail("the attribute " + name + " has an unknown type (" + std::to_string(type) + ")");
        break;
      }
      if (attributeElements != counts[set]){
        r.fail("the attribute " + name + " is for " + std::to_string(attributeElements) + " elements, not " + std::to_string(counts[set]));
        break;
      }
      for (int32_t index = 0; index < indices && r.ok(); ++index){
        if (type == kName){
          int32_t n = r.count(4);
          std::vector<std::string> names;
          for (int32_t i = 0; i < n && r.ok(); ++i)
            names.push_back(r.string());
          if (set == 4 && name == "ImportedMaterialSlotName" && index == 0)
            mesh.groupSlotNames = names;
          continue;
        }
        int32_t size = r.i32();
        int32_t n = r.count(size > 0 ? (size_t)size : 1);
        if (!r.ok())
          break;
        if ((size_t)size != valueSize(type)){
          r.fail("the attribute " + name + " has values of " + std::to_string(size) + " bytes, not " + std::to_string(valueSize(type)));
          break;
        }
        if (n != counts[set]){
          r.fail("the attribute " + name + " has " + std::to_string(n) + " values, not " + std::to_string(counts[set]));
          break;
        }
        const uint8_t* p = r.take((size_t)n * (size_t)size);
        if (!p)
          break;
        if (set == 0 && name == "Position " && type == kVector3 && index == 0)
          copyFloats(p, (size_t)n * 3, mesh.positions);
        else if (set == 1 && name == "Normal" && type == kVector3 && index == 0)
          copyFloats(p, (size_t)n * 3, mesh.normals);
        else if (set == 1 && name == "Color" && type == kVector4 && index == 0)
          copyFloats(p, (size_t)n * 4, mesh.colors);
        else if (set == 1 && name == "TextureCoordinate" && type == kVector2){
          mesh.uvs.emplace_back();
          copyFloats(p, (size_t)n * 2, mesh.uvs.back());
        }
      }
      // the default value
      if (type == kName)
        r.string();
      else
        r.take(type == kBool ? 4 : valueSize(type));
      r.i32(); // flags
    }
  }
  if (r.ok() && !r.atEnd())
    r.fail("the mesh description has " + std::to_string(data.size() - r.pos()) + " bytes more than it says");
  if (r.ok() && mesh.positions.size() != (size_t)vertices * 3)
    r.fail("the mesh description has no positions");
  if (r.ok()){
    for (int32_t v : mesh.instanceVertices){
      if (v < 0 || v >= vertices){
        r.fail("a vertex instance refers to vertex " + std::to_string(v) + " of " + std::to_string(vertices));
        break;
      }
    }
  }
  if (r.ok()){
    for (const MeshDescription::Polygon& polygon : mesh.polygons){
      if (polygon.group < 0 || polygon.group >= mesh.groupCount){
        r.fail("a polygon is in group " + std::to_string(polygon.group) + " of " + std::to_string(mesh.groupCount));
        break;
      }
      bool bad = false;
      for (int32_t c : polygon.corners)
        bad = bad || c < 0 || c >= instances;
      if (bad){
        r.fail("a polygon refers to a vertex instance past the " + std::to_string(instances) + " there are");
        break;
      }
    }
  }
  if (!r.ok()){
    error = r.error();
    mesh = MeshDescription();
    return false;
  }
  if (mesh.groupSlotNames.size() != (size_t)mesh.groupCount)
    mesh.groupSlotNames.clear();
  error.clear();
  return true;
}

}
}
