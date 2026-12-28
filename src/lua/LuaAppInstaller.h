#pragma once

#include <cstddef>
#include <string>
#include <string_view>

// Unpacks a downloaded Lua app: a zip holding apps/<app>/index.lua and the
// app's other files, all under that one directory.
namespace luaapps {

enum class InstallResult { Ok, BadPackage, WriteFailed };

// A name usable as an app directory and in a download URL: a-z, 0-9, "_", "-".
bool isValidAppName(std::string_view name);

// Whether a zip entry is a file that belongs to `app`. Rejects anything outside
// apps/<app>/, and names the SD card would resolve to somewhere else.
bool isValidPackagePath(std::string_view path, std::string_view app);

// Installs the package at zipPath into /apps/<app>. Every file is unpacked and
// checked before the first one is replaced, and index.lua goes last. Files that
// are not in the package (notes, saves) are left alone.
InstallResult installPackage(const std::string& zipPath, const char* app);

}  // namespace luaapps
