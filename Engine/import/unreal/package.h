#ifndef CGE_UNREAL_PACKAGE_H
#define CGE_UNREAL_PACKAGE_H

#include <cge_export.h>

#include <cstdint>
#include <string>
#include <vector>

#include "../../io/json.h"

namespace CGE{

//! Reading Unreal Engine 4 projects' files, for the editor's import
/*! Only a project's own editor files are read (uncooked, versioned
    packages); cooked games' archives are not. The readers are written from
    the files and from public descriptions of the formats. This engine isn't
    affiliated with Epic Games. */
namespace Unreal{

struct Property;

//! A 128-bit id, as Unreal keeps it: four 32-bit numbers
struct Guid{
  uint32_t a = 0, b = 0, c = 0, d = 0;
  bool isZero() const {return a == 0 && b == 0 && c == 0 && d == 0;}
  bool operator==(const Guid& other) const {return a == other.a && b == other.b && c == other.c && d == other.d;}
  //! 32 hexadecimal digits, as Unreal writes it (each number in turn, high digits first)
  CGE_API std::string toString() const;
};

//! The value of a property (or of an element of an array, a map or a struct)
/*! A tree: structs have fields (properties), arrays, sets and maps
    elements. The structs Unreal stores in binary form are read into fields
    of their members' names (a Vector has the fields X, Y and Z, a Rotator
    Pitch, Yaw and Roll, a LinearColor R, G, B and A), so they are read like
    the structs stored as properties. */
// (exported member by member: the class's implicit members need Property, which is
// declared after it)
class Value{
public:
  enum Kind{
    Null,       //!< no value (also what a missing field gives)
    Bool,
    Int,        //!< all integers, and bytes without an enum
    Float,      //!< float and double
    String,     //!< StrProperty
    Name,       //!< NameProperty, and enum values ("EBlendMode::BLEND_Masked")
    Object,     //!< a reference to an import or export (object(), Package::getObjectPath)
    SoftObject, //!< a path to an asset ("/Game/Folder/Asset.Asset", with ":SubPath" if there is one)
    Text,       //!< a localizable text: its source string
    Struct,     //!< fields()
    Array,      //!< elements(); also sets
    Map,        //!< elements(): key, value, key, value, ...
    Bytes,      //!< a struct kept as it is stored, not read: bytes()
  };

  // defined after Property, which they need complete
  Value();
  explicit Value(Kind kind);
  Value(const Value& other);
  Value(Value&& other) noexcept;
  Value& operator=(const Value& other);
  Value& operator=(Value&& other) noexcept;
  ~Value();
  CGE_API static Value fromBool(bool value);
  CGE_API static Value fromInt(int64_t value);
  CGE_API static Value fromFloat(double value);
  CGE_API static Value fromString(Kind kind, const std::string& value);
  CGE_API static Value fromObject(int32_t index);

  Kind kind() const {return kind_;}
  bool isNull() const {return kind_ == Null;}

  CGE_API bool getBool(bool def = false) const;
  //! Int, Bool and Float (rounded towards zero)
  CGE_API int64_t getInt(int64_t def = 0) const;
  //! Float and Int
  CGE_API double getFloat(double def = 0) const;
  //! String, Name, SoftObject and Text; empty for the others
  const std::string& getString() const {return string_;}
  //! the package index of an Object: negative for an import, positive for an export, 0 for none
  int32_t object() const {return object_;}

  //! a field of a struct (the one with array index 0); a null value if there is none
  CGE_API const Value& operator[](const std::string& field) const;
  //! the property of a field (with its array index); nullptr if there is none
  CGE_API const Property* field(const std::string& name, int arrayIndex = 0) const;
  std::vector<Property>& fields() {return fields_;}
  const std::vector<Property>& fields() const {return fields_;}
  //! element i of an array, a set or a map; a null value if there is none
  CGE_API const Value& operator[](size_t i) const;
  std::vector<Value>& elements() {return elements_;}
  const std::vector<Value>& elements() const {return elements_;}
  std::vector<uint8_t>& bytes() {return bytes_;}
  const std::vector<uint8_t>& bytes() const {return bytes_;}

  //! a null value, returned for what doesn't exist
  CGE_API static const Value& null();

private:
  Kind kind_ = Null;
  bool bool_ = false;
  int64_t int_ = 0;
  double float_ = 0;
  int32_t object_ = 0;
  std::string string_;
  std::vector<Property> fields_;
  std::vector<Value> elements_;
  std::vector<uint8_t> bytes_;
};

//! A tagged property: its name, its type and its value
struct Property{
  std::string name;
  //! Unreal's type: "IntProperty", "StructProperty", "ArrayProperty", ...
  std::string type;
  //! a StructProperty's struct ("Vector", "LinearColor", ...)
  std::string structName;
  //! an ArrayProperty's or SetProperty's element type, a MapProperty's key type
  std::string innerType;
  //! a MapProperty's value type
  std::string valueType;
  //! a ByteProperty's or EnumProperty's enum ("None" for plain bytes)
  std::string enumName;
  //! the element of a fixed-size array (C array) the property is
  int arrayIndex = 0;
  //! the value's size in the file
  uint32_t size = 0;
  Value value;
  //! why the value (or a part of it) couldn't be read; the value then is null or partial
  std::string error;
};

// Value's members that need Property complete
inline Value::Value() = default;
inline Value::Value(Kind kind) : kind_(kind) {}
inline Value::Value(const Value& other) = default;
inline Value::Value(Value&& other) noexcept = default;
inline Value& Value::operator=(const Value& other) = default;
inline Value& Value::operator=(Value&& other) noexcept = default;
inline Value::~Value() = default;

//! a property of a list by name and array index; nullptr if there is none
CGE_API const Property* findProperty(const std::vector<Property>& properties, const std::string& name, int arrayIndex = 0);

//! A custom version: a system's own version number in the package (keyed by its id)
struct CustomVersion{
  Guid key;
  int version = 0;
};

//! The version of Unreal Engine that saved a package
struct EngineVersion{
  uint16_t major = 0, minor = 0, patch = 0;
  uint32_t changelist = 0;
  std::string branch;
};

//! An object the package refers to in another package (or a class)
struct Import{
  std::string classPackage;   //!< "/Script/Engine"
  std::string className;      //!< "Texture2D", "Package", "Class"
  int32_t outer = 0;          //!< package index of the object it is inside (0: none)
  std::string name;
};

//! An object the package holds
struct Export{
  int32_t classIndex = 0;     //!< package index of its class (0: a class itself)
  int32_t superIndex = 0;
  int32_t templateIndex = 0;
  int32_t outer = 0;          //!< package index of the object it is inside (0: the package)
  std::string name;
  uint32_t objectFlags = 0;
  int64_t serialSize = 0;     //!< its data: size and offset in the file
  int64_t serialOffset = 0;
  bool forcedExport = false;
  bool notForClient = false;
  bool notForServer = false;
  bool notAlwaysLoadedForEditorGame = false;
  bool isAsset = false;
};

//! Data stored in bulk, next to an object's properties (a texture's source image, a mesh's source geometry)
struct BulkData{
  //! where its header is in the file
  int64_t headerOffset = 0;
  uint32_t flags = 0;
  //! the data's size when read (uncompressed)
  int64_t elementCount = 0;
  //! its size in the file
  int64_t sizeOnDisk = 0;
  //! where it is in the file (absolute, also for data at the end of the file)
  int64_t offset = 0;

  enum Flags : uint32_t{
    PayloadAtEndOfFile = 0x0001,
    SerializeCompressedZLIB = 0x0002,
    ForceSingleElementSerialization = 0x0004,
    SingleUse = 0x0008,
    Unused = 0x0020,
    ForceInlinePayload = 0x0040,
    ForceStreamPayload = 0x0080,
    PayloadInSeperateFile = 0x0100,
    SerializeCompressedBitWindow = 0x0200,
    ForceNotInlinePayload = 0x0400,
    OptionalPayload = 0x0800,
    MemoryMappedPayload = 0x1000,
    Size64Bit = 0x2000,
    DuplicateNonOptionalPayload = 0x4000,
  };
  bool isCompressed() const {return (flags & SerializeCompressedZLIB) != 0;}
};

//! An exported object as read: its properties and what follows them
struct Object{
  std::vector<Property> properties;
  //! the class's own data after the properties (offset in the file and size); read by the importers that know the class
  int64_t nativeOffset = 0;
  int64_t nativeSize = 0;
  //! the bulk data found in the class's own data
  std::vector<BulkData> bulkData;
  //! what couldn't be read, one line per property ("Source.Format: ...")
  std::vector<std::string> errors;

  //! a property's value (array index 0); a null value if there is none
  CGE_API const Value& operator[](const std::string& name) const;
};

//! An Unreal Engine 4 package (.uasset, .umap), read from memory
/*! The package's summary, its names, imports and exports. An export's
    properties are read by readObject, its bulk data by readBulkData. Only
    versioned, uncompressed packages of Unreal Engine 4 are read; Unreal
    Engine 5's packages, unversioned (cooked) ones and compressed ones are
    refused with a message. */
class CGE_API Package{
public:
  //! the tag at the start of a package (and of compressed bulk data)
  static constexpr uint32_t kTag = 0x9E2A83C1;
  //! the file versions read (FileVersionUE4): 4.0 is 342, 4.27 is 522
  static constexpr int32_t kMinFileVersion = 342;
  static constexpr int32_t kMaxFileVersion = 522;

  //! reads the package from its bytes (kept); name is for messages
  bool load(std::vector<uint8_t> data, const std::string& name);
  //! reads the package from a file
  bool loadFile(const std::string& path);
  //! why load failed
  const std::string& getError() const {return error_;}
  const std::string& getName() const {return name_;}
  const std::vector<uint8_t>& getData() const {return data_;}

  // the summary
  int32_t getLegacyFileVersion() const {return legacyFileVersion_;}
  int32_t getFileVersion() const {return fileVersion_;}
  int32_t getLicenseeVersion() const {return licenseeVersion_;}
  const std::vector<CustomVersion>& getCustomVersions() const {return customVersions_;}
  //! a custom version by its key; -1 if the package doesn't have it
  int getCustomVersion(const Guid& key) const;
  uint32_t getPackageFlags() const {return packageFlags_;}
  const std::string& getFolderName() const {return folderName_;}
  const EngineVersion& getSavedByEngineVersion() const {return savedBy_;}
  const EngineVersion& getCompatibleEngineVersion() const {return compatibleWith_;}
  const Guid& getGuid() const {return guid_;}
  int64_t getBulkDataStartOffset() const {return bulkDataStart_;}
  bool isFilterEditorOnly() const {return (packageFlags_ & 0x80000000u) != 0;}

  const std::vector<std::string>& getNames() const {return names_;}
  const std::vector<Import>& getImports() const {return imports_;}
  const std::vector<Export>& getExports() const {return exports_;}

  //! the import (index < 0) or export (index > 0) by package index; nullptr for 0 or an index out of range
  const Import* getImport(int32_t index) const;
  const Export* getExport(int32_t index) const;
  //! an object's name; "None" for 0
  std::string getObjectName(int32_t index) const;
  //! an object's path: for imports from their package ("/Script/Engine.Texture2D", "/Game/Textures/T_Wood.T_Wood"), for exports inside this package ("PersistentLevel.Lamp_3")
  std::string getObjectPath(int32_t index) const;
  //! the name of an export's class ("Texture2D")
  std::string getClassName(const Export& exp) const;

  //! reads export i (0-based) into object; false if the export's data is outside the file
  /*! A property that can't be read is skipped (its size is known) and
      noted in the object's errors, so the others are still read. */
  bool readObject(size_t exportIndex, Object& object) const;
  //! reads bulk data, uncompressed; false (with the reason) if it can't
  bool readBulkData(const BulkData& bulk, std::vector<uint8_t>& out, std::string* error = nullptr) const;

  //! the package as JSON, for looking at it: the summary, names, imports, exports with their properties and bulk data
  /*! Values of structs stored in binary form are written as their fields;
      long arrays of numbers are cut after maxArray elements (0: all). */
  JsonValue toJson(size_t maxArray = 64) const;

private:
  bool fail(const std::string& message);

  std::string name_;
  std::string error_;
  std::vector<uint8_t> data_;
  int32_t legacyFileVersion_ = 0;
  int32_t fileVersion_ = 0;
  int32_t licenseeVersion_ = 0;
  std::vector<CustomVersion> customVersions_;
  int32_t totalHeaderSize_ = 0;
  std::string folderName_;
  uint32_t packageFlags_ = 0;
  Guid guid_;
  EngineVersion savedBy_;
  EngineVersion compatibleWith_;
  int64_t bulkDataStart_ = 0;
  std::vector<std::string> names_;
  std::vector<Import> imports_;
  std::vector<Export> exports_;
};

//! The files of a project: a folder (with its subfolders) or a zip archive of one
/*! Paths are relative, with '/' ("Content/Textures/T_Wood.uasset"); in a
    zip, as its entries are named. */
class CGE_API ProjectFiles{
public:
  ProjectFiles();
  ~ProjectFiles();
  ProjectFiles(const ProjectFiles&) = delete;
  ProjectFiles& operator=(const ProjectFiles&) = delete;
  //! opens a folder or a .zip file; false if it is neither
  bool open(const std::string& path);
  //! the files, sorted
  const std::vector<std::string>& getFiles() const {return files_;}
  //! the files with one of the extensions (".uasset"), sorted
  std::vector<std::string> getFiles(const std::vector<std::string>& extensions) const;
  //! reads a file; false if it isn't there
  bool read(const std::string& file, std::vector<uint8_t>& data);

private:
  std::string root_;
  std::vector<std::string> files_;
  struct Zip;
  Zip* zip_ = nullptr;
};

}

}

#endif
