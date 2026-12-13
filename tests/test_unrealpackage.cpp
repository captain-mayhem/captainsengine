// Unreal::Package: Unreal Engine 4 packages (tests/data/unreal, written by
// make_fixtures.py) read into their tables, properties and bulk data, the
// files the reader refuses, and Unreal::ProjectFiles on a folder and a zip.

#include <cstdlib>
#include <cstdio>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <import/unreal/package.h>

using namespace CGE;
using namespace CGE::Unreal;

namespace{

std::string dataPath(const std::string& name){
  return std::string(CGE_TEST_DATA_DIR) + "/unreal/" + name;
}

::testing::AssertionResult loads(Package& package, const std::string& name){
  if (package.loadFile(dataPath(name)))
    return ::testing::AssertionSuccess();
  return ::testing::AssertionFailure() << package.getError();
}

//! the export by name, read
const Export* exportNamed(const Package& package, const std::string& name, Object& object){
  const std::vector<Export>& exports = package.getExports();
  for (size_t i = 0; i < exports.size(); ++i){
    if (exports[i].name == name){
      package.readObject(i, object);
      return &exports[i];
    }
  }
  return nullptr;
}

std::string text(const std::vector<uint8_t>& data){
  return std::string(data.begin(), data.end());
}

}

TEST(UnrealPackages, TheSummaryNamesImportsAndExports){
  Package package;
  ASSERT_TRUE(loads(package, "properties.uasset"));
  EXPECT_EQ(package.getLegacyFileVersion(), -7);
  EXPECT_EQ(package.getFileVersion(), 517);
  EXPECT_EQ(package.getLicenseeVersion(), 0);
  EXPECT_EQ(package.getSavedByEngineVersion().major, 4);
  EXPECT_EQ(package.getSavedByEngineVersion().minor, 22);
  EXPECT_EQ(package.getSavedByEngineVersion().patch, 3);
  EXPECT_EQ(package.getSavedByEngineVersion().changelist, 7053642u);
  EXPECT_EQ(package.getSavedByEngineVersion().branch, "++UE4+Release-4.22");
  EXPECT_EQ(package.getCompatibleEngineVersion().changelist, 5660361u);
  ASSERT_EQ(package.getCustomVersions().size(), 1u);
  Guid key{0x29E575DD, 0xE0A34627, 0x9D10D276, 0x232CDCEA};
  EXPECT_EQ(package.getCustomVersion(key), 17);
  EXPECT_EQ(package.getCustomVersion(Guid{1, 2, 3, 4}), -1);
  EXPECT_EQ(package.getGuid().toString(), "11111111222222223333333344444444");
  EXPECT_FALSE(package.isFilterEditorOnly());

  ASSERT_EQ(package.getImports().size(), 5u);
  EXPECT_EQ(package.getImports()[1].className, "Class");
  EXPECT_EQ(package.getObjectPath(-2), "/Script/Test.TestObject");
  EXPECT_EQ(package.getObjectPath(-5), "/Game/Textures/T_Test.T_Test");
  EXPECT_EQ(package.getImport(-5)->className, "Texture2D");
  EXPECT_EQ(package.getImport(-6), nullptr);
  EXPECT_EQ(package.getImport(1), nullptr);

  const std::vector<Export>& exports = package.getExports();
  ASSERT_EQ(exports.size(), 4u);
  EXPECT_EQ(exports[0].name, "Thing");
  EXPECT_TRUE(exports[0].isAsset);
  EXPECT_EQ(package.getClassName(exports[0]), "TestObject");
  EXPECT_EQ(package.getObjectPath(2), "Thing.Sub");
  EXPECT_EQ(package.getObjectPath(3), "Thing.AssetImportData_0");
  EXPECT_EQ(package.getObjectName(0), "None");
  EXPECT_EQ(package.getExport(5), nullptr);
  EXPECT_EQ(exports[3].objectFlags & 0x10, 0x10u);
}

TEST(UnrealPackages, EveryKindOfProperty){
  Package package;
  ASSERT_TRUE(loads(package, "properties.uasset"));
  Object o;
  ASSERT_NE(exportNamed(package, "Thing", o), nullptr);
  EXPECT_TRUE(o.errors.empty()) << o.errors.front();

  EXPECT_EQ(o["Count"].kind(), Value::Int);
  EXPECT_EQ(o["Count"].getInt(), 42);
  // a C array's element: by its index
  EXPECT_TRUE(o["Slots"].isNull());
  const Property* slot = findProperty(o.properties, "Slots", 2);
  ASSERT_NE(slot, nullptr);
  EXPECT_EQ(slot->value.getInt(), 7);
  EXPECT_EQ(o["Small"].getInt(), -5);
  EXPECT_EQ(o["Medium"].getInt(), -300);
  EXPECT_EQ(o["Big"].getInt(), -5000000000LL);
  EXPECT_EQ(o["Word"].getInt(), 65000);
  EXPECT_EQ(o["Flags"].getInt(), 4000000000LL);
  EXPECT_EQ(o["Huge"].getInt(), 1LL << 40);
  EXPECT_EQ(o["Scale"].kind(), Value::Float);
  EXPECT_FLOAT_EQ((float)o["Scale"].getFloat(), 1.5f);
  EXPECT_DOUBLE_EQ(o["Precise"].getFloat(), 0.1);
  EXPECT_TRUE(o["bVisible"].getBool());
  EXPECT_EQ(o["bHidden"].kind(), Value::Bool);
  EXPECT_FALSE(o["bHidden"].getBool(true));
  EXPECT_EQ(o["Plain"].getInt(), 7);
  EXPECT_EQ(o["Format"].kind(), Value::Name);
  EXPECT_EQ(o["Format"].getString(), "TSF_BGRA8");
  EXPECT_EQ(findProperty(o.properties, "Format")->enumName, "ETextureSourceFormat");
  EXPECT_EQ(o["Mobility"].getString(), "EComponentMobility::Movable");
  EXPECT_EQ(o["Tag"].getString(), "Lamp_2");
  EXPECT_EQ(o["Label"].kind(), Value::String);
  EXPECT_EQ(o["Label"].getString(), "Lobby");
  EXPECT_EQ(o["Wide"].getString(), "Gr\xC3\xBC\xC3\x9F" "e \xE2\x86\x92 \xF0\x9F\x98\x80");
  EXPECT_EQ(o["Title"].kind(), Value::Text);
  EXPECT_EQ(o["Title"].getString(), "Abandoned");
  EXPECT_EQ(o["Plaque"].getString(), "Same everywhere");
  EXPECT_EQ(o["Formatted"].getString(), "{0} of {1}");
  EXPECT_EQ(o["Texture"].kind(), Value::Object);
  EXPECT_EQ(o["Texture"].object(), -5);
  EXPECT_EQ(package.getObjectPath(o["Texture"].object()), "/Game/Textures/T_Test.T_Test");
  EXPECT_EQ(o["Child"].object(), 2);
  EXPECT_EQ(o["Nothing"].kind(), Value::Object);
  EXPECT_EQ(o["Nothing"].object(), 0);
  EXPECT_EQ(o["Mesh"].kind(), Value::SoftObject);
  EXPECT_EQ(o["Mesh"].getString(), "/Game/Meshes/SM_Bed.SM_Bed");

  // structs stored in binary form, read into their members
  const Value& location = o["Location"];
  EXPECT_EQ(location.kind(), Value::Struct);
  EXPECT_EQ(findProperty(o.properties, "Location")->structName, "Vector");
  EXPECT_FLOAT_EQ((float)location["X"].getFloat(), 100.0f);
  EXPECT_FLOAT_EQ((float)location["Y"].getFloat(), -200.0f);
  EXPECT_FLOAT_EQ((float)location["Z"].getFloat(), 50.0f);
  EXPECT_FLOAT_EQ((float)o["Rotation"]["Pitch"].getFloat(), 10.0f);
  EXPECT_FLOAT_EQ((float)o["Rotation"]["Yaw"].getFloat(), 90.0f);
  EXPECT_FLOAT_EQ((float)o["Rotation"]["Roll"].getFloat(), -5.0f);
  EXPECT_FLOAT_EQ((float)o["Tint"]["G"].getFloat(), 0.5f);
  EXPECT_FLOAT_EQ((float)o["Tint"]["B"].getFloat(), 0.25f);
  // a Color is stored as blue, green, red, alpha
  EXPECT_EQ(o["Paint"]["R"].getInt(), 10);
  EXPECT_EQ(o["Paint"]["G"].getInt(), 20);
  EXPECT_EQ(o["Paint"]["B"].getInt(), 30);
  EXPECT_EQ(o["Paint"]["A"].getInt(), 255);
  EXPECT_EQ(o["Id"].getString(), "0123456789ABCDEFDEADBEEF0000FFFF");
  EXPECT_FLOAT_EQ((float)o["Bounds"]["Max"]["Z"].getFloat(), 6.0f);
  EXPECT_TRUE(o["Bounds"]["IsValid"].getBool());
  EXPECT_FLOAT_EQ((float)o["LodScreenSize"]["Default"].getFloat(), 0.5f);
  // a struct stored as properties
  EXPECT_FLOAT_EQ((float)o["Settings"]["Radius"].getFloat(), 250.0f);
  EXPECT_FLOAT_EQ((float)o["Settings"]["Offset"]["Y"].getFloat(), 2.0f);
  EXPECT_TRUE(o["Settings"]["Missing"].isNull());

  // arrays
  ASSERT_EQ(o["Numbers"].elements().size(), 3u);
  EXPECT_EQ(o["Numbers"][2].getInt(), 3);
  EXPECT_TRUE(o["Numbers"][3].isNull());
  EXPECT_EQ(o["Names"][1].getString(), "B");
  EXPECT_EQ(o["Bytes"][0].getInt(), 1);
  EXPECT_EQ(o["Formats"][1].getString(), "TSF_RGBA16");
  EXPECT_FLOAT_EQ((float)o["Points"][1]["Y"].getFloat(), 1.0f);
  EXPECT_EQ(findProperty(o.properties, "Points")->structName, "Vector");
  EXPECT_EQ(o["MaterialSlots"][0]["SlotName"].getString(), "lambert1");
  EXPECT_EQ(o["MaterialSlots"][0]["Material"].object(), -5);
  EXPECT_EQ(o["MaterialSlots"][1]["SlotName"].getString(), "lambert2");
  EXPECT_TRUE(o["MaterialSlots"][1]["Material"].isNull());

  // sets and maps (maps' elements: key, value, key, value)
  EXPECT_EQ(o["Ids"].kind(), Value::Array);
  EXPECT_EQ(o["Ids"][1].getInt(), 9);
  const Value& lookup = o["Lookup"];
  EXPECT_EQ(lookup.kind(), Value::Map);
  ASSERT_EQ(lookup.elements().size(), 4u);
  EXPECT_EQ(lookup[2].getString(), "two");
  EXPECT_EQ(lookup[3].getInt(), 2);
  EXPECT_EQ(o["Sections"][1]["MaterialIndex"].getInt(), 4);
  // a map's struct key isn't named: a Guid when it isn't properties
  EXPECT_EQ(o["ByGuid"][0].getString(), "00000001000000020000000300000004");
  EXPECT_TRUE(o["ByGuid"][1].getBool());
  EXPECT_EQ(o["Last"].getInt(), -1);
}

TEST(UnrealPackages, SubobjectsImportDataAndClassDefaults){
  Package package;
  ASSERT_TRUE(loads(package, "properties.uasset"));
  Object sub;
  ASSERT_NE(exportNamed(package, "Sub", sub), nullptr);
  EXPECT_FLOAT_EQ((float)sub["Intensity"].getFloat(), 3.0f);
  EXPECT_EQ(sub.nativeSize, 0);
  // asset import data keeps its source files before the properties
  Object importData;
  ASSERT_NE(exportNamed(package, "AssetImportData_0", importData), nullptr);
  EXPECT_TRUE(importData.errors.empty());
  EXPECT_EQ(importData["SourceData"].getString(), "[{ \"RelativeFilename\" : \"SM_Bed.fbx\" }]");
  EXPECT_TRUE(importData["bCombineMeshes"].getBool());
  // a class default has no guid after its properties
  Object def;
  ASSERT_NE(exportNamed(package, "Default__TestObject", def), nullptr);
  EXPECT_EQ(def["Count"].getInt(), 1);
  EXPECT_EQ(def.nativeSize, 4);
}

TEST(UnrealPackages, BulkDataInlineAndAtTheEnd){
  Package package;
  ASSERT_TRUE(loads(package, "properties.uasset"));
  Object o;
  ASSERT_NE(exportNamed(package, "Thing", o), nullptr);
  EXPECT_GT(o.nativeSize, 0);
  ASSERT_EQ(o.bulkData.size(), 2u);
  const BulkData& inlined = o.bulkData[0];
  EXPECT_FALSE(inlined.isCompressed());
  EXPECT_EQ(inlined.flags, (uint32_t)BulkData::ForceInlinePayload);
  EXPECT_EQ(inlined.offset, inlined.headerOffset + 20);
  std::vector<uint8_t> data;
  std::string error;
  ASSERT_TRUE(package.readBulkData(inlined, data, &error)) << error;
  EXPECT_EQ(text(data), "inline bulk data");
  // at the end: the offset is from the bulk data's start, given absolute here
  const BulkData& atEnd = o.bulkData[1];
  EXPECT_EQ(atEnd.flags, (uint32_t)BulkData::PayloadAtEndOfFile);
  EXPECT_EQ(atEnd.offset, package.getBulkDataStartOffset());
  ASSERT_TRUE(package.readBulkData(atEnd, data, &error)) << error;
  ASSERT_EQ(data.size(), 64u);
  for (size_t i = 0; i < data.size(); ++i)
    EXPECT_EQ(data[i], i);
}

TEST(UnrealPackages, CompressedBulkDataInBlocks){
  Package package;
  ASSERT_TRUE(loads(package, "texture.uasset"));
  Object o;
  ASSERT_NE(exportNamed(package, "T_Test", o), nullptr);
  EXPECT_TRUE(o.errors.empty());
  EXPECT_EQ(o["Source"]["SizeX"].getInt(), 16);
  EXPECT_EQ(o["Source"]["Format"].getString(), "TSF_BGRA8");
  EXPECT_TRUE(o["Source"]["bPNGCompressed"].getBool());
  ASSERT_EQ(o.bulkData.size(), 1u);
  const BulkData& bulk = o.bulkData[0];
  EXPECT_TRUE(bulk.isCompressed());
  EXPECT_EQ(bulk.elementCount, 200000);
  EXPECT_LT(bulk.sizeOnDisk, 200000);
  std::vector<uint8_t> data;
  std::string error;
  ASSERT_TRUE(package.readBulkData(bulk, data, &error)) << error;
  ASSERT_EQ(data.size(), 200000u);
  // two blocks of 128 KiB at most: the pattern goes on over the seam
  bool same = true;
  for (size_t i = 0; i < data.size() && same; ++i)
    same = data[i] == (i*7 + i/1000) % 251;
  EXPECT_TRUE(same);

  // damaged: the block's size is wrong
  BulkData shorter = bulk;
  shorter.sizeOnDisk = 40;
  EXPECT_FALSE(package.readBulkData(shorter, data, &error));
  EXPECT_FALSE(error.empty());
  BulkData outside = bulk;
  outside.offset = (int64_t)package.getData().size();
  EXPECT_FALSE(package.readBulkData(outside, data, &error));
  EXPECT_NE(error.find("outside"), std::string::npos) << error;
}

TEST(UnrealPackages, OlderFileVersionsWithoutTheLaterFields){
  // 502: before property guids, sets and maps, 64-bit export sizes, soft
  // object paths (a string then), searchable names and localization ids
  Package package;
  ASSERT_TRUE(loads(package, "old.uasset"));
  EXPECT_EQ(package.getFileVersion(), 502);
  Object o;
  ASSERT_NE(exportNamed(package, "Thing", o), nullptr);
  EXPECT_TRUE(o.errors.empty()) << o.errors.front();
  EXPECT_EQ(o["Count"].getInt(), 42);
  EXPECT_EQ(o["Mesh"].getString(), "/Game/Meshes/SM_Bed.SM_Bed");
  EXPECT_EQ(o["MaterialSlots"][1]["SlotName"].getString(), "lambert2");
  EXPECT_TRUE(o["Lookup"].isNull());
  EXPECT_EQ(o["Last"].getInt(), -1);
  EXPECT_EQ(o.bulkData.size(), 2u);
  EXPECT_EQ(package.getObjectPath(2), "Thing.Sub");
}

TEST(UnrealPackages, PropertiesThatCantBeReadAreNotedAndSkipped){
  Package package;
  ASSERT_TRUE(loads(package, "problems.uasset"));
  Object o;
  ASSERT_NE(exportNamed(package, "Thing", o), nullptr);
  EXPECT_EQ(o["First"].getInt(), 1);
  EXPECT_EQ(o["Last"].getInt(), 2);
  EXPECT_FLOAT_EQ((float)o["Nested"]["Radius"].getFloat(), 2.0f);
  ASSERT_EQ(o.errors.size(), 5u);
  EXPECT_EQ(o.errors[0].rfind("Fancy: the type FancyProperty isn't read", 0), 0u) << o.errors[0];
  EXPECT_EQ(o.errors[1].rfind("Broken: a name's index 9999", 0), 0u) << o.errors[1];
  EXPECT_EQ(o.errors[2].rfind("Odd: a text of history type 9", 0), 0u) << o.errors[2];
  EXPECT_EQ(o.errors[3].rfind("Short: read 4 of the value's 6 bytes", 0), 0u) << o.errors[3];
  EXPECT_EQ(o.errors[4].rfind("Nested.Bad: the type FancyProperty", 0), 0u) << o.errors[4];
  const Property* fancy = findProperty(o.properties, "Fancy");
  ASSERT_NE(fancy, nullptr);
  EXPECT_EQ(fancy->type, "FancyProperty");
  EXPECT_FALSE(fancy->error.empty());
  EXPECT_TRUE(fancy->value.isNull());

  // a damaged tag: what comes after it can't be found
  Object damaged;
  ASSERT_NE(exportNamed(package, "Damaged", damaged), nullptr);
  EXPECT_EQ(damaged["First"].getInt(), 1);
  ASSERT_EQ(damaged.errors.size(), 1u);
  EXPECT_EQ(damaged.errors[0].rfind("the properties end early", 0), 0u) << damaged.errors[0];
}

TEST(UnrealPackages, WhatIsntReadIsRefusedWithTheReason){
  struct Case{const char* file; const char* reason;};
  const Case cases[] = {
    {"ue5.uasset", "an Unreal Engine 5 package"},
    {"unversioned.uasset", "an unversioned package"},
    {"newer.uasset", "file version 600 isn't read"},
    {"cooked.uasset", "a cooked package"},
    {"compressed.uasset", "a compressed package"},
    {"notapackage.uasset", "not an Unreal package"},
    {"truncated.uasset", "the data ends early"},
    {"missing.uasset", "can't open the file"},
  };
  for (const Case& c : cases){
    Package package;
    EXPECT_FALSE(package.loadFile(dataPath(c.file))) << c.file;
    EXPECT_NE(package.getError().find(c.reason), std::string::npos) << c.file << ": " << package.getError();
  }
  Package empty;
  EXPECT_FALSE(empty.load(std::vector<uint8_t>(), "empty"));
  EXPECT_EQ(empty.getError(), "empty: not an Unreal package (too short)");
}

TEST(UnrealPackages, AsJson){
  Package package;
  ASSERT_TRUE(loads(package, "properties.uasset"));
  JsonValue json = package.toJson(2);
  EXPECT_EQ(json["summary"]["fileVersion"].getInt(), 517);
  EXPECT_EQ(json["summary"]["savedBy"].getString(), "4.22.3-7053642+++UE4+Release-4.22");
  EXPECT_EQ(json["imports"][4]["path"].getString(), "/Game/Textures/T_Test.T_Test");
  EXPECT_EQ(json["imports"][4]["class"].getString(), "/Script/Engine.Texture2D");
  const JsonValue& thing = json["exports"][0];
  EXPECT_EQ(thing["class"].getString(), "TestObject");
  const JsonValue& p = thing["properties"];
  EXPECT_EQ(p["Count"].getInt(), 42);
  EXPECT_EQ(p["Slots[2]"].getInt(), 7);
  EXPECT_EQ(p["Location"]["Y"].getNumber(), -200);
  EXPECT_EQ(p["Texture"].getString(), "Texture2D'/Game/Textures/T_Test.T_Test'");
  EXPECT_EQ(p["Child"].getString(), "TestObject'Thing.Sub'");
  EXPECT_TRUE(p["Nothing"].isNull());
  // arrays cut after 2 elements
  ASSERT_EQ(p["Numbers"].size(), 3u);
  EXPECT_EQ(p["Numbers"][1].getInt(), 2);
  EXPECT_EQ(p["Numbers"][2].getString(), "... 1 more of 3");
  EXPECT_EQ(p["Lookup"][1][0].getString(), "two");
  ASSERT_EQ(thing["bulkData"].size(), 2u);
  EXPECT_EQ(thing["bulkData"][0]["size"].getInt(), 16);
  EXPECT_EQ(thing["bulkData"][0]["start"].getString(), "696e6c696e652062756c6b2064617461");
  EXPECT_FALSE(thing.has("errors"));

  Package problems;
  ASSERT_TRUE(loads(problems, "problems.uasset"));
  JsonValue pj = problems.toJson();
  EXPECT_EQ(pj["exports"][0]["errors"].size(), 5u);
  EXPECT_EQ(pj["exports"][0]["properties"]["Fancy"]["type"].getString(), "FancyProperty");
  EXPECT_FALSE(pj["exports"][0]["properties"]["Fancy"]["error"].getString().empty());
}

TEST(UnrealPackages, ProjectFilesInAFolderOrAZip){
  ProjectFiles zip;
  ASSERT_TRUE(zip.open(dataPath("project.zip")));
  // the folder's own entry isn't a file
  std::vector<std::string> expected = {"Content/Props/Thing.uasset", "Content/Readme.txt", "Test.uproject"};
  EXPECT_EQ(zip.getFiles(), expected);
  std::vector<std::string> packages = zip.getFiles({".uasset", ".umap"});
  ASSERT_EQ(packages.size(), 1u);
  std::vector<uint8_t> data;
  ASSERT_TRUE(zip.read(packages[0], data));
  Package package;
  ASSERT_TRUE(package.load(std::move(data), packages[0])) << package.getError();
  EXPECT_EQ(package.getExports().size(), 4u);
  EXPECT_FALSE(zip.read("Content/Missing.uasset", data));

  ProjectFiles folder;
  ASSERT_TRUE(folder.open(std::string(CGE_TEST_DATA_DIR) + "/unreal"));
  std::vector<std::string> files = folder.getFiles({".UASSET"});
  EXPECT_EQ(files.size(), 11u);
  EXPECT_EQ(files.front(), "compressed.uasset");
  ASSERT_TRUE(folder.read("texture.uasset", data));
  EXPECT_GT(data.size(), 1000u);

  ProjectFiles none;
  EXPECT_FALSE(none.open(dataPath("nothing-here")));
  EXPECT_FALSE(none.open(dataPath("notapackage.uasset")));
}

TEST(UnrealPackages, SamplesReadOrSayWhy){
  // CGE_UNREAL_SAMPLES: a project folder or a zip of one; every package
  // and every export is read, and what can't be read is printed
  const char* samples = getenv("CGE_UNREAL_SAMPLES");
  if (!samples)
    GTEST_SKIP() << "CGE_UNREAL_SAMPLES isn't set";
  ProjectFiles files;
  ASSERT_TRUE(files.open(samples)) << samples;
  std::vector<std::string> packages = files.getFiles({".uasset", ".umap"});
  size_t failed = 0, exports = 0, errors = 0, bulk = 0;
  for (const std::string& name : packages){
    std::vector<uint8_t> data;
    ASSERT_TRUE(files.read(name, data)) << name;
    Package package;
    if (!package.load(std::move(data), name)){
      printf("%s\n", package.getError().c_str());
      ++failed;
      continue;
    }
    for (size_t i = 0; i < package.getExports().size(); ++i){
      Object object;
      package.readObject(i, object);
      ++exports;
      for (const std::string& e : object.errors){
        printf("%s: %s: %s\n", name.c_str(), package.getObjectPath((int32_t)i + 1).c_str(), e.c_str());
        ++errors;
      }
      for (const BulkData& b : object.bulkData){
        std::vector<uint8_t> payload;
        std::string error;
        EXPECT_TRUE(package.readBulkData(b, payload, &error)) << name << ": " << error;
        EXPECT_EQ((int64_t)payload.size(), b.elementCount) << name;
        ++bulk;
      }
    }
  }
  printf("%zu packages (%zu not read), %zu exports, %zu properties not read, %zu bulk data\n", packages.size(), failed, exports, errors, bulk);
}
