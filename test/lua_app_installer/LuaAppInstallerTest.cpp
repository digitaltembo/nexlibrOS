#include <HalStorage.h>
#include <esp_rom_crc.h>
#include <gtest/gtest.h>

#include <string>
#include <utility>
#include <vector>

#include "lua/LuaAppInstaller.h"

using luaapps::InstallResult;

namespace {
const std::string ZIP = "/app.zip";

void put(std::string& out, const uint32_t value, const int bytes) {
  for (int i = 0; i < bytes; i++) out += static_cast<char>(value >> (8 * i));
}

uint32_t crcOf(const std::string& text) {
  return esp_rom_crc32_le(0, reinterpret_cast<const uint8_t*>(text.data()), static_cast<uint32_t>(text.size()));
}

// A zip of uncompressed files; damaged names one whose recorded CRC is wrong.
std::string makeZip(const std::vector<std::pair<std::string, std::string>>& files, const std::string& damaged = "") {
  std::string out;
  std::string directory;
  for (const auto& [name, text] : files) {
    const uint32_t crc = crcOf(text) ^ (name == damaged ? 1u : 0u);
    const auto offset = static_cast<uint32_t>(out.size());
    const auto size = static_cast<uint32_t>(text.size());
    const auto nameLen = static_cast<uint32_t>(name.size());
    std::string common;
    put(common, 20, 2);  // version needed
    put(common, 0, 2);   // flags
    put(common, 0, 2);   // stored
    put(common, 0, 4);   // time + date
    put(common, crc, 4);
    put(common, size, 4);
    put(common, size, 4);
    put(common, nameLen, 2);
    put(common, 0, 2);  // extra
    put(out, 0x04034b50, 4);
    out += common + name + text;
    put(directory, 0x02014b50, 4);
    put(directory, 20, 2);  // made by
    directory += common;
    put(directory, 0, 2);  // comment
    put(directory, 0, 2);  // disk
    put(directory, 0, 2);  // internal attributes
    put(directory, 0, 4);  // external attributes
    put(directory, offset, 4);
    directory += name;
  }
  const auto directoryOffset = static_cast<uint32_t>(out.size());
  out += directory;
  put(out, 0x06054b50, 4);
  put(out, 0, 4);
  put(out, static_cast<uint32_t>(files.size()), 2);
  put(out, static_cast<uint32_t>(files.size()), 2);
  put(out, static_cast<uint32_t>(directory.size()), 4);
  put(out, directoryOffset, 4);
  put(out, 0, 2);
  return out;
}

class LuaAppInstallerTest : public ::testing::Test {
 protected:
  void SetUp() override {
    card::files.clear();
    card::replaced.clear();
    card::bytesFree = SIZE_MAX;
  }

  InstallResult install(const std::string& zip, const char* app = "notepad") {
    card::files[ZIP] = zip;
    const auto result = luaapps::installPackage(ZIP, app);
    card::files.erase(ZIP);
    return result;
  }
};

TEST_F(LuaAppInstallerTest, InstallsEveryFileWithTheEntryScriptLast) {
  EXPECT_EQ(install(makeZip({{"apps/notepad/index.lua", "main"},
                             {"apps/notepad/listview.lua", "list"},
                             {"apps/notepad/data/", ""},
                             {"apps/notepad/data/words.txt", "words"}})),
            InstallResult::Ok);
  const std::map<std::string, std::string> expected = {{"/apps/notepad/index.lua", "main"},
                                                       {"/apps/notepad/listview.lua", "list"},
                                                       {"/apps/notepad/data/words.txt", "words"}};
  EXPECT_EQ(card::files, expected);
  ASSERT_EQ(card::replaced.size(), 3u);
  EXPECT_EQ(card::replaced.back(), "/apps/notepad/index.lua");
}

TEST_F(LuaAppInstallerTest, UpdateKeepsFilesThePackageDoesNotHave) {
  card::files = {{"/apps/notepad/index.lua", "old"}, {"/apps/notepad/notes/todo.md", "mine"}};
  EXPECT_EQ(install(makeZip({{"apps/notepad/index.lua", "new"}})), InstallResult::Ok);
  EXPECT_EQ(card::files["/apps/notepad/index.lua"], "new");
  EXPECT_EQ(card::files["/apps/notepad/notes/todo.md"], "mine");
}

TEST_F(LuaAppInstallerTest, FailuresLeaveTheInstalledAppAsItWas) {
  const std::map<std::string, std::string> before = {{"/apps/notepad/index.lua", "old"}};
  const std::string good = makeZip({{"apps/notepad/index.lua", "new"}, {"apps/notepad/a.lua", "aaaa"}});

  card::files = before;
  EXPECT_EQ(install(makeZip({{"apps/notepad/index.lua", "new"}, {"apps/notepad/a.lua", "aaaa"}}, "apps/notepad/a.lua")),
            InstallResult::BadPackage);
  EXPECT_EQ(card::files, before);

  EXPECT_EQ(install(good.substr(0, good.size() / 2)), InstallResult::BadPackage);
  EXPECT_EQ(card::files, before);

  EXPECT_EQ(install("<html>Not found</html>"), InstallResult::BadPackage);
  EXPECT_EQ(card::files, before);

  card::bytesFree = 5;  // the card fills up in the second file
  EXPECT_EQ(install(good), InstallResult::WriteFailed);
  EXPECT_EQ(card::files, before);
}

TEST_F(LuaAppInstallerTest, RefusesPackagesThatAreNotThisApp) {
  EXPECT_EQ(install(makeZip({{"apps/notepad/a.lua", "no entry script"}})), InstallResult::BadPackage);
  EXPECT_EQ(install(makeZip({{"apps/notepad/index.lua", "x"}, {"apps/gallery/index.lua", "x"}})),
            InstallResult::BadPackage);
  EXPECT_EQ(install(makeZip({{"apps/notepad/index.lua", "x"}, {"apps/notepad/../../.crosspoint/a", "x"}})),
            InstallResult::BadPackage);
  EXPECT_EQ(install(makeZip({{"apps/../index.lua", "x"}}), ".."), InstallResult::BadPackage);
  EXPECT_TRUE(card::files.empty());
}

TEST_F(LuaAppInstallerTest, ChecksNamesAndPaths) {
  EXPECT_TRUE(luaapps::isValidAppName("word-game_2"));
  for (const char* name : {"", ".lib", "a/b", "Caps", "a b"}) EXPECT_FALSE(luaapps::isValidAppName(name)) << name;
  EXPECT_FALSE(luaapps::isValidAppName(std::string(49, 'a')));

  EXPECT_TRUE(luaapps::isValidPackagePath("apps/x/a b/units.slim.json", "x"));
  for (const char* path : {"apps/x", "apps/x/", "apps/xy/a", "/apps/x/a", "apps/.lib/a.lua", "apps/x//a", "apps/x/./a",
                           "apps/x/.. /a", "apps/x/a.", "apps/x/ a", "apps/x/a\\b", "apps/x/c:d", "index.lua"}) {
    EXPECT_FALSE(luaapps::isValidPackagePath(path, "x")) << path;
  }
  EXPECT_FALSE(luaapps::isValidPackagePath("apps/x/" + std::string(200, 'a'), "x"));
}
}  // namespace
