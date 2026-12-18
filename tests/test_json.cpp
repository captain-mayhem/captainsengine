#include <clocale>
#include <cmath>
#include <string>

#include <gtest/gtest.h>

#include <io/json.h>

using CGE::JsonValue;

TEST(Json, ParsesAllTypes){
  JsonValue v;
  std::string error;
  ASSERT_TRUE(JsonValue::parse(R"( {"n": null, "t": true, "f": false, "i": -12, "x": 2.5e2,
    "s": "text", "a": [1, [2], {}], "o": {"k": "v"}} )", v, &error)) << error;
  ASSERT_TRUE(v.isObject());
  EXPECT_EQ(v.size(), 8u);
  EXPECT_TRUE(v["n"].isNull());
  EXPECT_TRUE(v["n"].getBool(true));
  EXPECT_TRUE(v["t"].getBool());
  EXPECT_TRUE(v["f"].isBool());
  EXPECT_FALSE(v["f"].getBool(true));
  EXPECT_EQ(v["i"].getInt(), -12);
  EXPECT_DOUBLE_EQ(v["x"].getNumber(), 250);
  EXPECT_EQ(v["s"].getString(), "text");
  ASSERT_TRUE(v["a"].isArray());
  EXPECT_EQ(v["a"].size(), 3u);
  EXPECT_EQ(v["a"][1][0].getInt(), 2);
  EXPECT_TRUE(v["a"][2].isObject());
  EXPECT_EQ(v["o"]["k"].getString(), "v");
}

TEST(Json, MissingValuesAreNullAndGiveTheDefault){
  JsonValue v;
  ASSERT_TRUE(JsonValue::parse(R"({"a": [1], "s": "x"})", v));
  EXPECT_TRUE(v["missing"].isNull());
  EXPECT_TRUE(v["missing"]["deeper"][3].isNull());
  EXPECT_TRUE(v["a"][5].isNull());
  EXPECT_FALSE(v.has("missing"));
  EXPECT_TRUE(v.has("a"));
  EXPECT_EQ(v["s"].getInt(7), 7);
  EXPECT_FLOAT_EQ(v["missing"].getFloat(1.5f), 1.5f);
  EXPECT_TRUE(v["a"].getString().empty());
}

TEST(Json, KeepsTheMembersOrder){
  JsonValue v;
  ASSERT_TRUE(JsonValue::parse(R"({"z": 1, "a": 2, "m": 3})", v));
  ASSERT_EQ(v.getMembers().size(), 3u);
  EXPECT_EQ(v.getMembers()[0].first, "z");
  EXPECT_EQ(v.getMembers()[1].first, "a");
  EXPECT_EQ(v.getMembers()[2].first, "m");
}

TEST(Json, DecodesEscapesToUtf8){
  JsonValue v;
  ASSERT_TRUE(JsonValue::parse(R"(["a\"\\\/\n\t", "ä€", "😀"])", v));
  EXPECT_EQ(v[0].getString(), "a\"\\/\n\t");
  EXPECT_EQ(v[1].getString(), "\xC3\xA4\xE2\x82\xAC");
  EXPECT_EQ(v[2].getString(), "\xF0\x9F\x98\x80");
}

TEST(Json, NumbersDontDependOnTheLocale){
  JsonValue v;
  ASSERT_TRUE(JsonValue::parse("[0.5, -0, 1E3, 12]", v));
  EXPECT_DOUBLE_EQ(v[0].getNumber(), 0.5);
  EXPECT_DOUBLE_EQ(v[2].getNumber(), 1000);
  EXPECT_EQ(v[3].getInt(), 12);
}

TEST(Json, RefusesInvalidDocuments){
  const char* invalid[] = {
    "", "{", "[1,]", "{\"a\" 1}", "{a: 1}", "[01]", "[1.]", "\"open", "tru", "[1] 2", "'x'", "[\"\t\"]", "-",
  };
  for (const char* text : invalid){
    JsonValue v;
    std::string error;
    EXPECT_FALSE(JsonValue::parse(text, v, &error)) << text;
    EXPECT_FALSE(error.empty()) << text;
    EXPECT_TRUE(v.isNull()) << text;
  }
  //the message names the line
  JsonValue v;
  std::string error;
  EXPECT_FALSE(JsonValue::parse("{\n\"a\": 1,\n\"b\" 2}", v, &error));
  EXPECT_NE(error.find("line 3"), std::string::npos) << error;
}

TEST(Json, RefusesNestingTooDeep){
  std::string deep(1000, '[');
  deep += std::string(1000, ']');
  JsonValue v;
  EXPECT_FALSE(JsonValue::parse(deep, v));
  std::string ok(100, '[');
  ok += std::string(100, ']');
  EXPECT_TRUE(JsonValue::parse(ok, v));
}

TEST(Json, WritesWhatItReadsBack){
  JsonValue doc = JsonValue::object();
  doc.set("name", "a \"quoted\" \\ line\nand a tab\t\x01");
  doc.set("int", -12);
  doc.set("float", 0.1f);
  doc.set("double", 2.5e-7);
  doc.set("yes", true);
  doc.set("none", JsonValue());
  JsonValue& list = doc.set("list", JsonValue::array());
  list.append(1);
  list.append(JsonValue::object()).set("k", "v");
  JsonValue& vec = doc.set("vec", JsonValue::array());
  vec.append(1.5f);
  vec.append(-2);
  //set replaces a member of the same name, in its place
  doc.set("int", 7);
  for (int indent : {0, 2}){
    std::string text = doc.write(indent);
    JsonValue back;
    std::string error;
    ASSERT_TRUE(JsonValue::parse(text, back, &error)) << error << "\n" << text;
    EXPECT_EQ(back.write(indent), text);
    EXPECT_EQ(back["name"].getString(), doc["name"].getString());
    EXPECT_EQ(back["int"].getInt(), 7);
    EXPECT_EQ(back.getMembers()[1].first, "int");
    EXPECT_EQ(back["float"].getFloat(), 0.1f);
    EXPECT_DOUBLE_EQ(back["double"].getNumber(), 2.5e-7);
    EXPECT_TRUE(back["yes"].getBool());
    EXPECT_TRUE(back["none"].isNull());
    EXPECT_TRUE(back.has("none"));
    EXPECT_EQ(back["list"][1]["k"].getString(), "v");
  }
  //floats are written as their shortest decimal, numbers in lists on one line
  std::string text = doc.write(2);
  EXPECT_NE(text.find("\"float\": 0.1,"), std::string::npos) << text;
  EXPECT_NE(text.find("\"vec\": [1.5, -2]"), std::string::npos) << text;
  EXPECT_EQ(JsonValue::array().write(0), "[]");
  EXPECT_EQ(JsonValue(std::nan("")).write(0), "null");
}

TEST(Json, WritesNumbersInTheirShortestForm){
  //printf's %g with the fewest digits that read back as the same number
  struct Case{double number; const char* text;};
  const Case cases[] = {
    {2.5e-7, "2.5e-07"}, {0.0001, "0.0001"}, {1e20, "1e+20"}, {123456.789, "123456.789"},
    {1.0/3, "0.3333333333333333"}, {-0.1, "-0.1"}, {0.1+0.2, "0.30000000000000004"},
    {5e-324, "5e-324"}, {1.7976931348623157e308, "1.7976931348623157e+308"}, {12, "12"}, {-0.0, "0"},
  };
  for (const Case& c : cases)
    EXPECT_EQ(JsonValue(c.number).write(0), c.text);
  //floats as the shortest decimal that is the same float
  EXPECT_EQ(JsonValue(0.1f).write(0), "0.1");
  EXPECT_EQ(JsonValue(3.14159f).write(0), "3.14159");
  EXPECT_EQ(JsonValue(1e-7f).write(0), "1e-07");
  EXPECT_EQ(JsonValue(16777216.5f).write(0), "16777216");
}

TEST(Json, ReadsAndWritesNumbersWithACommaLocale){
  //a locale whose decimal separator is a comma, if the system has one
  std::string before = setlocale(LC_NUMERIC, nullptr);
  const char* names[] = {"de_DE.UTF-8", "de_DE.utf8", "de_DE", "German_Germany.1252", "de-DE"};
  bool comma = false;
  for (const char* name : names){
    if (setlocale(LC_NUMERIC, name) && *localeconv()->decimal_point == ','){
      comma = true;
      break;
    }
  }
  if (!comma){
    setlocale(LC_NUMERIC, before.c_str());
    GTEST_SKIP() << "no locale with a decimal comma";
  }
  JsonValue v;
  bool parsed = JsonValue::parse("[0.5, 1.25e2, -3.75]", v);
  std::string text = JsonValue(2.5).write(0) + " " + JsonValue(0.1f).write(0);
  setlocale(LC_NUMERIC, before.c_str());
  ASSERT_TRUE(parsed);
  EXPECT_DOUBLE_EQ(v[0].getNumber(), 0.5);
  EXPECT_DOUBLE_EQ(v[1].getNumber(), 125);
  EXPECT_DOUBLE_EQ(v[2].getNumber(), -3.75);
  EXPECT_EQ(text, "2.5 0.1");
}

TEST(Json, MovesValuesIn){
  JsonValue inner = JsonValue::object();
  inner.set("k", "v");
  JsonValue list = JsonValue::array();
  list.append(std::move(inner));
  JsonValue doc;
  doc.set("list", std::move(list));
  //set with a moved value replaces a member of the same name too
  doc.set("list", JsonValue(1));
  doc.set("other", JsonValue::array()).append(JsonValue("x"));
  EXPECT_EQ(doc.write(0), "{\"list\":1,\"other\":[\"x\"]}");
}
