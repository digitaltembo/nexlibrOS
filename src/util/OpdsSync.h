#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>

// Works out which catalog books are new to this reader: neither on the card nor
// already offered. Every book is reduced to 64-bit keys, so a whole library fits
// in one small sorted array.
namespace opdssync {

// Identifies one entry of one server's catalog. `entryId` is the feed's id, or
// the download link when the feed gives none.
uint64_t entryKey(std::string_view serverUrl, std::string_view entryId);

// Identifies a book by title and author, whichever catalog lists it. 0 when that
// is not enough to go on: no known author, or a title long enough to be cut.
uint64_t bookKey(std::string_view title, std::string_view author);

// The books this reader already knows. Fill it, sort() it, then look books up;
// keys added after sort() are still found.
class KnownBooks {
 public:
  // False when out of memory.
  bool add(uint64_t key);
  bool addDeviceBook(std::string_view filename, std::string_view title, std::string_view author);
  void sort();
  bool contains(uint64_t key) const;

  // Look a catalog book up, and add it unless it is already known. Possible
  // means a book on the card has the same title, but the author does not settle
  // whether it is this one.
  enum class Offer { New, Possible, Known, OutOfMemory };
  Offer offer(uint64_t entry, const std::string& title, const std::string& author);

  size_t size() const { return count; }

 private:
  std::unique_ptr<uint64_t[]> keys;
  size_t count = 0;
  size_t capacity = 0;
  size_t sorted = 0;
};

// Many short strings in one block, so they do not use up internal RAM: small
// allocations go there even when the board has PSRAM.
class TextPool {
 public:
  static constexpr uint32_t FAILED = UINT32_MAX;
  // Copies `text` and returns its offset, or FAILED when out of memory.
  uint32_t add(std::string_view text);
  // Valid until the next add().
  const char* at(uint32_t offset) const { return block.get() + offset; }
  void clear();

 private:
  std::unique_ptr<char[]> block;
  size_t used = 0;
  size_t capacity = 0;
};

// Keys of the books already offered to the user, downloaded or skipped, kept as
// an append-only file (docs/files/opds_seen_bin.ksy).
inline constexpr const char* SEEN_PATH = "/.crosspoint/opds_seen.bin";

// Add the last `maxKeys` seen keys to `known`. A missing file is an empty list;
// false means it could not be read or memory ran out.
bool loadSeen(KnownBooks& known, size_t maxKeys);
bool appendSeen(const uint64_t* keys, size_t count);

}  // namespace opdssync
