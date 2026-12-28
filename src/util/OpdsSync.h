#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

#include "OpdsFilename.h"

// Works out which catalog books are new to this reader: neither on the card nor
// already offered. Every book is reduced to 64-bit keys, so a whole library fits
// in one small sorted array.
namespace opdssync {

// Keys for one book's title paired with each way its author may be written: the
// whole string, and each name in a list of several authors.
struct BookKeys {
  static constexpr size_t MAX = 6;
  std::array<uint64_t, MAX> keys{};
  size_t count = 0;
};
BookKeys bookKeys(std::string_view title, std::string_view author);

// Key for a file's basename, extension excluded.
uint64_t fileKey(std::string_view filename);

// Identifies one entry of one server's catalog. `entryId` is the feed's id, or
// the download link when the feed gives none.
uint64_t entryKey(std::string_view serverUrl, std::string_view entryId);

// Resolve a feed link against the URL of the feed that holds it.
std::string resolveHref(const std::string& feedUrl, const std::string& href);

// The books this reader already knows. Fill it, sort() it, then look books up;
// keys added after sort() are still found.
class KnownBooks {
 public:
  // False when out of memory.
  bool add(uint64_t key);
  bool addDeviceBook(std::string_view filename, std::string_view title, std::string_view author);
  void sort();
  bool contains(uint64_t key) const;

  // Add a catalog book, unless it is already known. `format` is the current
  // download filename setting.
  enum class Offer { New, Known, OutOfMemory };
  Offer offer(uint64_t entry, const std::string& title, const std::string& author, OpdsFilenameFormat format);

  size_t size() const { return count; }

 private:
  std::unique_ptr<uint64_t[]> keys;
  size_t count = 0;
  size_t capacity = 0;
  size_t sorted = 0;
};

// Catalog entries already offered to the user, downloaded or skipped, kept as an
// append-only file (docs/files/opds_seen_bin.ksy).
inline constexpr const char* SEEN_PATH = "/.crosspoint/opds_seen.bin";
inline constexpr size_t MAX_SEEN = 8192;  // the most recent ones are loaded

// Add the seen entries to `known`. A missing file is an empty list; false means
// it could not be read or memory ran out.
bool loadSeen(KnownBooks& known);
bool appendSeen(const uint64_t* entries, size_t count);

}  // namespace opdssync
