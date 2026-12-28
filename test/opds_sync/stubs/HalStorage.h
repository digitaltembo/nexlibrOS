#pragma once

#include <fcntl.h>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>

// A card held in memory: path -> contents.
namespace card {
inline std::map<std::string, std::string> files;
}

class HalFile {
  friend class HalStorage;

 public:
  size_t size() { return data ? data->size() : 0; }
  bool seek(size_t offset) {
    if (!data || offset > data->size()) return false;
    pos = offset;
    return true;
  }
  int read(void* dst, size_t len) {
    const size_t count = std::min(len, data->size() - pos);
    std::memcpy(dst, data->data() + pos, count);
    pos += count;
    return static_cast<int>(count);
  }
  size_t write(const uint8_t* src, size_t len) {
    if (data->size() < pos + len) data->resize(pos + len);
    std::memcpy(data->data() + pos, src, len);
    pos += len;
    return len;
  }
  bool close() {
    data = nullptr;
    return true;
  }
  explicit operator bool() const { return data != nullptr; }

 private:
  std::string* data = nullptr;
  size_t pos = 0;
};

class HalStorage {
 public:
  static HalStorage& getInstance() {
    static HalStorage instance;
    return instance;
  }
  bool exists(const char* path) { return card::files.count(path) > 0; }
  bool openFileForRead(const char*, const char* path, HalFile& file) {
    if (!exists(path)) return false;
    file.data = &card::files[path];
    file.pos = 0;
    return true;
  }
  HalFile open(const char* path, int flags) {
    HalFile file;
    if (exists(path) || (flags & O_CREAT)) file.data = &card::files[path];
    return file;
  }
};

#define Storage HalStorage::getInstance()
