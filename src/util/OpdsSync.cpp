#include "OpdsSync.h"

#include <HalStorage.h>
#include <LibraryText.h>
#include <Logging.h>
#include <Memory.h>
#include <Utf8.h>

#include <algorithm>
#include <utility>
#include <vector>

#include "OpdsFilename.h"

namespace opdssync {
namespace {
constexpr uint64_t FNV_OFFSET = 14695981039346656037ULL;
constexpr uint64_t FNV_PRIME = 1099511628211ULL;

uint64_t hashText(const std::string_view text, uint64_t hash) {
  for (const char c : text) {
    hash ^= static_cast<unsigned char>(c);
    hash *= FNV_PRIME;
  }
  return hash;
}

// `kind` keeps titles, books, filenames and entries from matching each other.
uint64_t hashPair(const char kind, const std::string_view a, const std::string_view b) {
  uint64_t hash = hashText(std::string_view(&kind, 1), FNV_OFFSET);
  hash = hashText(a, hash);
  hash = hashText("\x1f", hash);
  return hashText(b, hash);
}

constexpr size_t KEY_BYTES = sizeof(uint64_t);

// The feed parser cuts titles here (OpdsLimits::MAX_TITLE_CHARS), so a longer
// title on the card is cut to match, and one this long may be incomplete.
constexpr size_t MAX_TITLE_BYTES = 160;

// opdsBookFilename() cuts names at 100 bytes, on a character boundary. Volumes of
// a series can share a name that long.
constexpr size_t MAX_WHOLE_FILENAME = 96 + 5;

std::string titleText(std::string_view title) {
  if (title.size() >= MAX_TITLE_BYTES) {
    title = title.substr(0, utf8SafeTruncateBuffer(title.data(), static_cast<int>(MAX_TITLE_BYTES)));
  }
  std::string folded = library::fold(title);
  return folded.empty() ? std::string(title) : folded;  // a title of symbols only
}

uint64_t titleKey(const std::string_view title) { return hashPair('t', titleText(title), {}); }

uint64_t fileKey(const std::string_view filename) {
  return hashPair('f', library::fold(filename.substr(0, filename.find_last_of('.'))), {});
}

// The words of an author field that tell people apart: not initials, which come
// and go, nor the "and" of a list.
std::vector<std::string_view> authorWords(const std::string& folded) {
  constexpr size_t MAX_WORDS = 16;
  std::vector<std::string_view> words;
  if (folded.empty() || folded == "unknown" || folded == "unknown author") return words;
  words.reserve(MAX_WORDS);
  const std::string_view text = folded;
  for (size_t start = 0; start < text.size() && words.size() < MAX_WORDS;) {
    const size_t end = std::min(text.find(' ', start), text.size());
    const std::string_view word = text.substr(start, end - start);
    start = end + 1;
    const auto* cursor = reinterpret_cast<const unsigned char*>(word.data());
    if (word.empty() || word == "and") continue;
    utf8NextCodepoint(&cursor);
    if (reinterpret_cast<const char*>(cursor) >= word.data() + word.size()) continue;  // one letter
    words.push_back(word);
  }
  if (words.empty()) words.push_back(text);
  return words;
}

// Calls `visit` with each key that identifies the book, until it returns false.
//
// A feed and a library index write the same authors differently: "Last, First" or
// "First Last", all of several authors or only one, with or without separators.
// So besides the whole author, each two neighbouring words make a key, in either
// order and with up to one word between them. Two books with the same title and
// one such pair in common have an author in common.
template <typename Visit>
bool forEachBookKey(const std::string_view title, const std::string_view author, Visit visit) {
  if (title.size() >= MAX_TITLE_BYTES) return true;
  const std::string foldedAuthor = library::fold(author);
  std::vector<std::string_view> words = authorWords(foldedAuthor);
  if (words.empty()) return true;

  const std::string foldedTitle = titleText(title);
  const auto pairKey = [&](const std::string_view a, const std::string_view b) {
    std::string pair(std::min(a, b));
    pair.append(" ").append(std::max(a, b));
    return hashPair('b', foldedTitle, pair);
  };
  if (words.size() == 2) return visit(pairKey(words[0], words[1]));
  for (size_t i = 0; i < words.size(); ++i) {
    for (size_t j = i + 1; j < words.size() && j <= i + 2; ++j) {
      if (words[i] != words[j] && !visit(pairKey(words[i], words[j]))) return false;
    }
  }
  std::sort(words.begin(), words.end());
  std::string all;
  all.reserve(foldedAuthor.size());
  for (const auto word : words) {
    if (!all.empty()) all += ' ';
    all += word;
  }
  return visit(hashPair('b', foldedTitle, all));
}
}  // namespace

uint64_t bookKey(const std::string_view title, const std::string_view author) {
  uint64_t key = 0;
  // The last one covers the whole author.
  forEachBookKey(title, author, [&key](const uint64_t each) {
    key = each;
    return true;
  });
  return key;
}

uint64_t entryKey(const std::string_view serverUrl, const std::string_view entryId) {
  return hashPair('e', serverUrl, entryId);
}

bool KnownBooks::add(const uint64_t key) {
  if (count == capacity) {
    const size_t grown = capacity == 0 ? 256 : capacity * 2;
    auto larger = makeUniqueNoThrow<uint64_t[]>(grown);
    if (!larger) {
      LOG_ERR("SYNC", "OOM: %u book keys", static_cast<unsigned>(grown));
      return false;
    }
    std::copy_n(keys.get(), count, larger.get());
    keys = std::move(larger);
    capacity = grown;
  }
  keys[count++] = key;
  return true;
}

bool KnownBooks::addDeviceBook(const std::string_view filename, const std::string_view title,
                               const std::string_view author) {
  return add(fileKey(filename)) && (title.empty() || add(titleKey(title))) &&
         forEachBookKey(title, author, [this](const uint64_t key) { return add(key); });
}

void KnownBooks::sort() {
  std::sort(keys.get(), keys.get() + count);
  sorted = count;
}

bool KnownBooks::contains(const uint64_t key) const {
  const uint64_t* begin = keys.get();
  return std::binary_search(begin, begin + sorted, key) ||
         std::find(begin + sorted, begin + count, key) != begin + count;
}

KnownBooks::Offer KnownBooks::offer(const uint64_t entry, const std::string& title, const std::string& author) {
  if (contains(entry)) return Offer::Known;
  if (!forEachBookKey(title, author, [this](const uint64_t key) { return !contains(key); })) return Offer::Known;

  // A book without metadata is known by its filename only. Any of the filename
  // settings may have been in use when it was downloaded.
  const bool authorKnown = !authorWords(library::fold(author)).empty();
  bool possible = contains(titleKey(title));
  for (const auto format :
       {OpdsFilenameFormat::AuthorTitle, OpdsFilenameFormat::TitleAuthor, OpdsFilenameFormat::TitleOnly}) {
    const std::string filename = opdsBookFilename(author, title, format);
    if (!contains(fileKey(filename))) continue;
    if (authorKnown && format != OpdsFilenameFormat::TitleOnly && filename.size() <= MAX_WHOLE_FILENAME) {
      return Offer::Known;
    }
    possible = true;
  }

  // Remember it, so a second copy in the same catalogs is not offered again.
  if (!add(entry) || !forEachBookKey(title, author, [this](const uint64_t key) { return add(key); })) {
    return Offer::OutOfMemory;
  }
  return possible ? Offer::Possible : Offer::New;
}

uint32_t TextPool::add(const std::string_view text) {
  constexpr size_t FIRST_BYTES = 8192;  // large enough to be placed in PSRAM
  const size_t needed = used + text.size() + 1;
  if (needed > capacity) {
    const size_t grown = std::max({needed, capacity * 2, FIRST_BYTES});
    auto larger = makeUniqueNoThrow<char[]>(grown);
    if (!larger) {
      LOG_ERR("SYNC", "OOM: %u bytes of text", static_cast<unsigned>(grown));
      return FAILED;
    }
    std::copy_n(block.get(), used, larger.get());
    block = std::move(larger);
    capacity = grown;
  }
  const auto offset = static_cast<uint32_t>(used);
  std::copy(text.begin(), text.end(), block.get() + used);
  block[needed - 1] = '\0';
  used = needed;
  return offset;
}

void TextPool::clear() {
  block.reset();
  used = capacity = 0;
}

bool loadSeen(KnownBooks& known, const size_t maxKeys) {
  if (!Storage.exists(SEEN_PATH)) return true;
  HalFile file;
  if (!Storage.openFileForRead("SYNC", SEEN_PATH, file)) return false;
  const size_t total = file.size() / KEY_BYTES;
  size_t left = std::min(total, maxKeys);
  if (!file.seek((total - left) * KEY_BYTES)) return false;

  uint64_t chunk[16];
  while (left > 0) {
    const size_t count = std::min(left, std::size(chunk));
    if (file.read(chunk, count * KEY_BYTES) != static_cast<int>(count * KEY_BYTES)) return false;
    if (!std::all_of(chunk, chunk + count, [&known](const uint64_t key) { return known.add(key); })) return false;
    left -= count;
  }
  return true;
}

bool appendSeen(const uint64_t* keys, const size_t count) {
  if (count == 0) return true;
  HalFile file = Storage.open(SEEN_PATH, O_RDWR | O_CREAT);
  if (!file) {
    LOG_ERR("SYNC", "Cannot open %s", SEEN_PATH);
    return false;
  }
  // Overwrite a partial key left by a power loss, so later ones stay aligned.
  const size_t bytes = count * KEY_BYTES;
  const bool written = file.seek(file.size() / KEY_BYTES * KEY_BYTES) &&
                       file.write(reinterpret_cast<const uint8_t*>(keys), bytes) == bytes;
  if (!written) LOG_ERR("SYNC", "Cannot write %s", SEEN_PATH);
  return file.close() && written;
}

}  // namespace opdssync
