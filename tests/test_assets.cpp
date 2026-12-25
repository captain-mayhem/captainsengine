#include <algorithm>
#include <filesystem>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include <io/MemReader.h>
#include <io/ZipWriter.h>
#include <platform/assets.h>

#include "testenv.h"

using CGE::Assets;

// main() sets the asset folder to tests/data.

TEST(Assets, RootIsTheTestDataFolder){
  EXPECT_EQ(Assets::getRoot(), TestEnv::dataDir());
  EXPECT_EQ(Assets::getFilePath("folder/a.txt"), TestEnv::dataDir() + "/folder/a.txt");
}

TEST(Assets, Exists){
  EXPECT_TRUE(Assets::exists("image.png"));
  EXPECT_TRUE(Assets::exists("folder/a.txt"));
  EXPECT_FALSE(Assets::exists("missing.txt"));
  EXPECT_FALSE(Assets::exists("folder/missing.txt"));
}

TEST(Assets, LoadText){
  std::string text;
  ASSERT_TRUE(Assets::loadText("folder/a.txt", text));
  EXPECT_EQ(text, "first\n");
  EXPECT_FALSE(Assets::loadText("missing.txt", text));
  EXPECT_TRUE(text.empty());
}

TEST(Assets, LoadBinary){
  std::vector<uint8> data;
  ASSERT_TRUE(Assets::load("image.png", data));
  ASSERT_EQ(data.size(), 78u);
  EXPECT_EQ(data[1], 'P');
  EXPECT_EQ(data[2], 'N');
  EXPECT_EQ(data[3], 'G');
  data.push_back(1);
  EXPECT_FALSE(Assets::load("missing.bin", data));
  EXPECT_TRUE(data.empty());
}

TEST(Assets, OpenGivesAReaderThatOwnsTheData){
  std::unique_ptr<CGE::MemReader> rdr = Assets::open("folder/b.txt");
  ASSERT_NE(rdr, nullptr);
  EXPECT_EQ(rdr->getSize(), 7u);
  EXPECT_EQ(rdr->readChar(), 's');
  EXPECT_EQ(rdr->readChar(), 'e');
  EXPECT_EQ(Assets::open("missing.txt"), nullptr);
}

TEST(Assets, AbsolutePathsArePlainFiles){
  std::string text;
  ASSERT_TRUE(Assets::loadText(TestEnv::dataFile("folder/a.txt"), text));
  EXPECT_EQ(text, "first\n");
  EXPECT_EQ(Assets::getFilePath(TestEnv::dataFile("x")), TestEnv::dataFile("x"));
}

TEST(Assets, IsAbsolute){
  EXPECT_TRUE(Assets::isAbsolute("/usr/share"));
  EXPECT_TRUE(Assets::isAbsolute("\\\\server\\share"));
  EXPECT_TRUE(Assets::isAbsolute("C:\\data"));
  EXPECT_TRUE(Assets::isAbsolute("c:/data"));
  EXPECT_FALSE(Assets::isAbsolute("data/file"));
  EXPECT_FALSE(Assets::isAbsolute("./file"));
  EXPECT_FALSE(Assets::isAbsolute(""));
}

TEST(Assets, ListFiles){
  std::vector<std::string> files = Assets::listFiles("folder");
  std::sort(files.begin(), files.end());
  EXPECT_EQ(files, (std::vector<std::string>{"a.txt", "b.txt"}));
  //only files, not folders
  std::vector<std::string> top = Assets::listFiles("");
  EXPECT_NE(std::find(top.begin(), top.end(), "image.png"), top.end());
  EXPECT_EQ(std::find(top.begin(), top.end(), "folder"), top.end());
  EXPECT_TRUE(Assets::listFiles("missing").empty());
}

TEST(Assets, SetRootIgnoresTrailingSeparators){
  const std::string old = Assets::getRoot();
  Assets::setRoot(TestEnv::dataDir() + "/folder/");
  EXPECT_EQ(Assets::getRoot(), TestEnv::dataDir() + "/folder");
  EXPECT_TRUE(Assets::exists("a.txt"));
  Assets::setRoot(old);
}

// archive.zip (tests/data/make_fixtures.py) has hello.txt and dir/stored.bin.

TEST(Assets, MountedArchiveIsReadLikeTheFolder){
  ASSERT_TRUE(Assets::mount("archive.zip"));
  EXPECT_EQ(Assets::getMounts(), std::vector<std::string>{"archive.zip"});
  EXPECT_TRUE(Assets::exists("hello.txt"));
  EXPECT_TRUE(Assets::exists("dir/stored.bin"));
  EXPECT_TRUE(Assets::exists("dir"));
  EXPECT_FALSE(Assets::exists("dir/missing.bin"));
  std::vector<uint8> data;
  //any separators and "./" name the same entry
  ASSERT_TRUE(Assets::load("./dir\\stored.bin", data));
  ASSERT_EQ(data.size(), 16u);
  EXPECT_EQ(data[0], 0);
  EXPECT_EQ(data[15], 15);
  //a model in one folder names its textures in another so; nothing lies above the root
  EXPECT_TRUE(Assets::load("models/../dir/sub/../stored.bin", data));
  EXPECT_TRUE(Assets::exists("dir/../hello.txt"));
  EXPECT_FALSE(Assets::exists("../hello.txt"));
  EXPECT_FALSE(Assets::exists("dir/../../hello.txt"));
  std::string text;
  ASSERT_TRUE(Assets::loadText("hello.txt", text));
  EXPECT_EQ(text.compare(0, 19, "Hello from the zip\n"), 0);
  EXPECT_EQ(text.size(), 20u*19u);
  std::unique_ptr<CGE::MemReader> rdr = Assets::open("dir/stored.bin");
  ASSERT_NE(rdr, nullptr);
  EXPECT_EQ(rdr->getSize(), 16u);
  //the folder's files are still there, and listed with the archive's
  EXPECT_TRUE(Assets::exists("image.png"));
  EXPECT_EQ(Assets::listFiles("dir"), std::vector<std::string>{"stored.bin"});
  std::vector<std::string> top = Assets::listFiles("");
  EXPECT_NE(std::find(top.begin(), top.end(), "hello.txt"), top.end());
  EXPECT_NE(std::find(top.begin(), top.end(), "image.png"), top.end());
  EXPECT_EQ(std::find(top.begin(), top.end(), "dir"), top.end());
  //absolute paths stay plain files
  EXPECT_FALSE(Assets::exists(TestEnv::dataFile("hello.txt")));

  EXPECT_TRUE(Assets::unmount("archive.zip"));
  EXPECT_FALSE(Assets::unmount("archive.zip"));
  EXPECT_TRUE(Assets::getMounts().empty());
  EXPECT_FALSE(Assets::exists("hello.txt"));
}

TEST(Assets, MountedArchiveComesBeforeTheFolder){
  CGE::ZipWriter zip;
  const std::string packed = "packed\n";
  ASSERT_TRUE(zip.addEntry("folder/a.txt", packed.data(), packed.size()));
  ASSERT_TRUE(zip.addEntry("folder/c.txt", packed.data(), packed.size()));
  ASSERT_TRUE(zip.close());
  std::string path = (std::filesystem::temp_directory_path()/"cge_test_assets.zip").string();
  {
    FILE* f = fopen(path.c_str(), "wb");
    ASSERT_NE(f, nullptr);
    fwrite(zip.getData().data(), 1, zip.getData().size(), f);
    fclose(f);
  }
  ASSERT_TRUE(Assets::mount(path));
  std::string text;
  ASSERT_TRUE(Assets::loadText("folder/a.txt", text));
  EXPECT_EQ(text, packed);
  ASSERT_TRUE(Assets::loadText("folder/b.txt", text));
  EXPECT_EQ(text, "second\n");
  //a file in both is listed once
  std::vector<std::string> files = Assets::listFiles("folder");
  std::sort(files.begin(), files.end());
  EXPECT_EQ(files, (std::vector<std::string>{"a.txt", "b.txt", "c.txt"}));
  EXPECT_TRUE(Assets::unmount(path));
  ASSERT_TRUE(Assets::loadText("folder/a.txt", text));
  EXPECT_EQ(text, "first\n");
  std::filesystem::remove(path);
}

TEST(Assets, MountRefusesWhatIsNoArchive){
  EXPECT_FALSE(Assets::mount("missing.zip"));
  EXPECT_FALSE(Assets::mount("image.png"));
  EXPECT_TRUE(Assets::getMounts().empty());
}
