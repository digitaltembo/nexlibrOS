#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <utility>

// Short back/forward history of the jumps made in one book. Page turns are not
// recorded. Entries before the cursor lie behind the reader, entries from the
// cursor on lie ahead. Going back or forward swaps the entry passed with the
// current position, so one array serves both directions.
class NavigationHistory {
 public:
  struct Position {
    uint16_t spineIndex = 0;
    uint16_t page = 0;
    // Start of the page's text; still finds the page after a layout change.
    std::optional<uint32_t> textOffset;

    bool operator==(const Position&) const = default;
  };

  enum class Jump : uint8_t {
    Direct,       // chapter list, bookmark, search result, highlight, go to
    Link,         // link or footnote: the reader's quick return undoes it
    ChapterStep,  // previous/next chapter
  };

  static constexpr size_t CAPACITY = 8;
  static constexpr size_t HEADER_SIZE = 3;
  static constexpr size_t ENTRY_SIZE = 9;
  static constexpr size_t MAX_ENCODED_SIZE = HEADER_SIZE + CAPACITY * ENTRY_SIZE;

  bool empty() const { return count == 0; }
  bool canGoBack() const { return cursor > 0; }
  bool canGoForward() const { return cursor < count; }
  bool lastJumpWasLink() const { return canGoBack() && entries[cursor - 1].jump == Jump::Link; }

  // Notes a jump away from `from`. Whatever lay ahead is dropped, as is the
  // oldest entry when the history is full.
  void record(const Position& from, const Jump jump) {
    count = cursor;
    // Stepping through several chapters in a row is one jump from where reading stopped.
    const bool sameRun = steppingChapters && jump == Jump::ChapterStep;
    steppingChapters = jump == Jump::ChapterStep;
    if (sameRun) return;
    if (cursor == CAPACITY) {
      std::move(entries.begin() + 1, entries.end(), entries.begin());
      --cursor;
    }
    entries[cursor++] = {from, jump};
    count = cursor;
  }

  // A page was turned: the next chapter step is a jump of its own.
  void notePageTurn() { steppingChapters = false; }

  // Both skip entries equal to `current`, which would not move the reader.
  std::optional<Position> goBack(const Position& current) {
    steppingChapters = false;
    while (canGoBack()) {
      const Position target = std::exchange(entries[--cursor].position, current);
      if (target != current) return target;
    }
    return std::nullopt;
  }

  std::optional<Position> goForward(const Position& current) {
    steppingChapters = false;
    while (canGoForward()) {
      const Position target = std::exchange(entries[cursor++].position, current);
      if (target != current) return target;
    }
    return std::nullopt;
  }

  // Undoes the latest jump only if it was a link, and never goes further back.
  std::optional<Position> returnFromLink(const Position& current) {
    if (!lastJumpWasLink()) return std::nullopt;
    return std::exchange(entries[--cursor].position, current);
  }

  // File form: marker, cursor, count, then per entry the jump (top bit: has a
  // text offset), spine u16, page u16 and text offset u32, little-endian. The
  // marker cannot be mistaken for the depth (1-3) that starts the older
  // link-only file.
  size_t encode(std::array<uint8_t, MAX_ENCODED_SIZE>& out) const {
    size_t size = 0;
    out[size++] = FORMAT_MARKER;
    out[size++] = cursor;
    out[size++] = count;
    const auto put = [&out, &size](const uint32_t value, const int bytes) {
      for (int i = 0; i < bytes; i++) out[size++] = static_cast<uint8_t>(value >> (8 * i));
    };
    for (size_t i = 0; i < count; i++) {
      const auto& [position, jump] = entries[i];
      put(static_cast<uint8_t>(jump) | (position.textOffset ? HAS_OFFSET : 0), 1);
      put(position.spineIndex, 2);
      put(position.page, 2);
      put(position.textOffset.value_or(0), 4);
    }
    return size;
  }

  // Replaces the history with an encoded one; false leaves it unchanged. A
  // spine index equal to spineCount is the end-of-book screen.
  bool decode(const uint8_t* data, const size_t size, const int spineCount) {
    if (size < HEADER_SIZE || data[0] != FORMAT_MARKER) return false;
    NavigationHistory loaded;
    loaded.cursor = data[1];
    loaded.count = data[2];
    if (loaded.count > CAPACITY || loaded.cursor > loaded.count) return false;
    if (size != HEADER_SIZE + loaded.count * ENTRY_SIZE) return false;
    const auto get = [](const uint8_t* p, const int bytes) {
      uint32_t value = 0;
      for (int i = 0; i < bytes; i++) value |= static_cast<uint32_t>(p[i]) << (8 * i);
      return value;
    };
    for (size_t i = 0; i < loaded.count; i++) {
      const uint8_t* p = data + HEADER_SIZE + i * ENTRY_SIZE;
      const uint8_t jump = p[0] & ~HAS_OFFSET;
      Entry& entry = loaded.entries[i];
      entry.position.spineIndex = static_cast<uint16_t>(get(p + 1, 2));
      entry.position.page = static_cast<uint16_t>(get(p + 3, 2));
      if (p[0] & HAS_OFFSET) entry.position.textOffset = get(p + 5, 4);
      if (jump > static_cast<uint8_t>(Jump::ChapterStep) || entry.position.spineIndex > spineCount) return false;
      entry.jump = static_cast<Jump>(jump);
    }
    *this = loaded;
    return true;
  }

 private:
  static constexpr uint8_t FORMAT_MARKER = 0xA1;
  static constexpr uint8_t HAS_OFFSET = 0x80;

  struct Entry {
    Position position;
    Jump jump = Jump::Direct;
  };

  std::array<Entry, CAPACITY> entries{};
  uint8_t cursor = 0;
  uint8_t count = 0;
  bool steppingChapters = false;  // the latest move was a chapter step
};
