#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>
#include <map>
#include <string>
#include <vector>

class Print {
 public:
  virtual ~Print() = default;
  virtual size_t write(uint8_t data) = 0;
  virtual size_t write(const uint8_t* data, size_t size) = 0;
};

// A card held in memory: path -> contents.
namespace card {
inline std::map<std::string, std::string> files;
inline std::vector<std::string> replaced;  // in order
inline size_t bytesFree = SIZE_MAX;
}  // namespace card

class HalFile : public Print {
  friend class HalStorage;

 public:
  size_t size() { return data ? data->size() : 0; }
  size_t position() const { return pos; }
  int available() const { return data ? static_cast<int>(data->size() - pos) : 0; }
  bool seek(size_t offset) {
    if (!data || offset > data->size()) return false;
    pos = offset;
    return true;
  }
  bool seekCur(int64_t offset) { return seek(static_cast<size_t>(static_cast<int64_t>(pos) + offset)); }
  int read(void* dst, size_t len) {
    if (!data) return -1;
    const size_t count = std::min(len, data->size() - pos);
    std::memcpy(dst, data->data() + pos, count);
    pos += count;
    return static_cast<int>(count);
  }
  size_t write(uint8_t b) override { return write(&b, 1); }
  size_t write(const uint8_t* src, size_t len) override {
    const size_t count = std::min(len, card::bytesFree);
    card::bytesFree -= count;
    data->append(reinterpret_cast<const char*>(src), count);
    return count;
  }
  bool close() {
    data = nullptr;
    pos = 0;
    return true;
  }
  bool isOpen() const { return data != nullptr; }
  explicit operator bool() const { return isOpen(); }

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
  bool openFileForRead(const char*, const std::string& path, HalFile& file) {
    if (!exists(path.c_str())) return false;
    file.data = &card::files[path];
    file.pos = 0;
    return true;
  }
  bool openFileForWrite(const char*, const std::string& path, HalFile& file) {
    card::files[path].clear();
    file.data = &card::files[path];
    file.pos = 0;
    return true;
  }
  bool ensureDirectoryExists(const char*) { return true; }
  bool exists(const char* path) { return card::files.count(path) > 0; }
  bool remove(const char* path) { return card::files.erase(path) > 0; }
  bool replaceFile(const char* tmp, const char* path) {
    if (!exists(tmp)) return false;
    card::files[path] = card::files[tmp];
    card::files.erase(tmp);
    card::replaced.push_back(path);
    return true;
  }
};

#define Storage HalStorage::getInstance()
