#include "LuaAppInstaller.h"

#include <HalStorage.h>
#include <Logging.h>
#include <ZipFile.h>
#include <esp_rom_crc.h>

#include <algorithm>
#include <vector>

#include "LuaRuntime.h"

namespace luaapps {
namespace {
constexpr size_t MAX_FILES = 64;
constexpr size_t CHUNK_BYTES = 1024;
constexpr std::string_view STAGED_SUFFIX = ".new";
constexpr std::string_view PACKAGE_ROOT = "apps/";

struct PackageFile {
  std::string path;  // as in the zip, without a leading slash
  uint32_t crc32;
};

// Writes to the card and checksums what was written.
class ChecksumWriter final : public Print {
 public:
  explicit ChecksumWriter(HalFile& file) : file(file) {}
  size_t write(const uint8_t data) override { return write(&data, 1); }
  size_t write(const uint8_t* data, const size_t size) override {
    const size_t written = file.write(data, size);
    crc = esp_rom_crc32_le(crc, data, static_cast<uint32_t>(written));
    return written;
  }
  uint32_t checksum() const { return crc; }

 private:
  HalFile& file;
  uint32_t crc = 0;
};

std::string cardPath(const PackageFile& file) { return "/" + file.path; }
std::string stagedPath(const PackageFile& file) { return cardPath(file).append(STAGED_SUFFIX); }

bool listPackage(ZipFile& zip, const char* app, std::vector<PackageFile>& files) {
  bool valid = true;
  const bool read = zip.enumerateFileEntries([&](const std::string_view path, const uint32_t crc32, uint32_t) {
    if (!valid || path.ends_with('/')) return;  // directories are created as needed
    if (files.size() >= MAX_FILES || !isValidPackagePath(path, app)) {
      LOG_ERR("LAPP", "Refused package entry: %.*s", static_cast<int>(path.size()), path.data());
      valid = false;
      return;
    }
    files.push_back({std::string(path), crc32});
  });
  if (!read || !valid) return false;

  const std::string entry = std::string(PACKAGE_ROOT) + app + "/" + luapaths::ENTRY_FILE;
  const auto it = std::find_if(files.begin(), files.end(), [&](const PackageFile& f) { return f.path == entry; });
  if (it == files.end()) {
    LOG_ERR("LAPP", "Package has no %s", entry.c_str());
    return false;
  }
  std::rotate(it, it + 1, files.end());  // the entry script is replaced last
  return true;
}

InstallResult stageFile(ZipFile& zip, const PackageFile& file) {
  const std::string dest = stagedPath(file);
  if (!Storage.ensureDirectoryExists(dest.substr(0, dest.rfind('/')).c_str())) return InstallResult::WriteFailed;

  HalFile out;
  if (!Storage.openFileForWrite("LAPP", dest, out)) return InstallResult::WriteFailed;
  ChecksumWriter writer(out);
  const bool unpacked = zip.readFileToStream(file.path.c_str(), writer, CHUNK_BYTES);
  const bool closed = out.close();
  if (!unpacked || !closed) {
    LOG_ERR("LAPP", "Unpacking failed: %s", file.path.c_str());
    return InstallResult::WriteFailed;
  }
  if (writer.checksum() != file.crc32) {
    LOG_ERR("LAPP", "Checksum mismatch: %s", file.path.c_str());
    return InstallResult::BadPackage;
  }
  return InstallResult::Ok;
}

void removeStaged(const std::vector<PackageFile>& files) {
  for (const auto& file : files) {
    const std::string staged = stagedPath(file);
    if (Storage.exists(staged.c_str())) Storage.remove(staged.c_str());
  }
}
}  // namespace

bool isValidAppName(const std::string_view name) {
  return !name.empty() && name.size() <= luapaths::MAX_APP_NAME && std::all_of(name.begin(), name.end(), [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_' || c == '-';
  });
}

bool isValidPackagePath(std::string_view path, const std::string_view app) {
  // Room for the leading slash, the staged suffix and the terminator.
  if (path.size() + STAGED_SUFFIX.size() + 2 > luapaths::MAX_PATH) return false;
  if (!path.starts_with(PACKAGE_ROOT)) return false;
  path.remove_prefix(PACKAGE_ROOT.size());
  if (!path.starts_with(app)) return false;
  path.remove_prefix(app.size());
  if (!path.starts_with('/')) return false;
  path.remove_prefix(1);

  while (true) {
    const size_t slash = path.find('/');
    const std::string_view segment = path.substr(0, slash);
    // FAT drops leading spaces and trailing dots and spaces, so those names
    // would not land where they say. A leading dot covers "." and "..".
    if (segment.empty() || segment.front() == '.' || segment.front() == ' ' || segment.back() == '.' ||
        segment.back() == ' ') {
      return false;
    }
    if (std::any_of(segment.begin(), segment.end(), [](const char c) {
          return static_cast<unsigned char>(c) < 0x20 ||
                 std::string_view("\\:*?\"<>|").find(c) != std::string_view::npos;
        })) {
      return false;
    }
    if (slash == std::string_view::npos) return true;
    path.remove_prefix(slash + 1);
  }
}

InstallResult installPackage(const std::string& zipPath, const char* app) {
  if (!isValidAppName(app)) return InstallResult::BadPackage;

  std::vector<PackageFile> files;
  files.reserve(MAX_FILES);
  {
    ZipFile zip(zipPath);
    if (!zip.open()) return InstallResult::BadPackage;
    InstallResult result = listPackage(zip, app, files) ? InstallResult::Ok : InstallResult::BadPackage;
    for (size_t i = 0; i < files.size() && result == InstallResult::Ok; i++) result = stageFile(zip, files[i]);
    zip.close();
    if (result != InstallResult::Ok) {
      removeStaged(files);
      return result;
    }
  }

  const auto failed = std::find_if(files.begin(), files.end(), [](const PackageFile& file) {
    return !Storage.replaceFile(stagedPath(file).c_str(), cardPath(file).c_str());
  });
  if (failed != files.end()) {
    LOG_ERR("LAPP", "Replacing %s failed", failed->path.c_str());
    removeStaged(files);
    return InstallResult::WriteFailed;
  }
  LOG_INF("LAPP", "Installed %s (%u files)", app, static_cast<unsigned>(files.size()));
  return InstallResult::Ok;
}

}  // namespace luaapps
