#include "OpdsSync.h"

#include <HalStorage.h>
#include <LibraryText.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>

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

// `kind` keeps titles, filenames and entries from matching each other.
uint64_t hashPair(const char kind, const std::string_view a, const std::string_view b) {
  uint64_t hash = hashText(std::string_view(&kind, 1), FNV_OFFSET);
  hash = hashText(a, hash);
  hash = hashText("\x1f", hash);
  return hashText(b, hash);
}

// Length of the author separator at `pos`, or 0.
size_t separatorAt(const std::string_view author, const size_t pos) {
  if (author[pos] == ',' || author[pos] == ';' || author[pos] == '&') return 1;
  constexpr std::string_view AND = " and ";
  return author.substr(pos, AND.size()) == AND ? AND.size() : 0;
}

constexpr size_t KEY_BYTES = sizeof(uint64_t);
}  // namespace

BookKeys bookKeys(const std::string_view title, const std::string_view author) {
  BookKeys out;
  const std::string foldedTitle = library::fold(title);
  if (foldedTitle.empty()) return out;

  const auto add = [&](const std::string_view name) {
    const std::string nameKey = library::authorKey(name);
    if (nameKey.empty() && !author.empty()) return;
    const uint64_t key = hashPair('b', foldedTitle, nameKey);
    const auto end = out.keys.begin() + out.count;
    if (out.count < BookKeys::MAX && std::find(out.keys.begin(), end, key) == end) out.keys[out.count++] = key;
  };

  add(author);
  size_t start = 0;
  for (size_t pos = 0; pos < author.size();) {
    const size_t length = separatorAt(author, pos);
    if (length == 0) {
      ++pos;
      continue;
    }
    add(author.substr(start, pos - start));
    pos += length;
    start = pos;
  }
  if (start > 0) add(author.substr(start));
  return out;
}

uint64_t fileKey(const std::string_view filename) {
  const size_t dot = filename.find_last_of('.');
  return hashPair('f', library::fold(filename.substr(0, dot)), {});
}

uint64_t entryKey(const std::string_view serverUrl, const std::string_view entryId) {
  return hashPair('e', serverUrl, entryId);
}

std::string resolveHref(const std::string& feedUrl, const std::string& href) {
  if (href.empty() || href.find("://") != std::string::npos) return href;
  const size_t scheme = feedUrl.find("://");
  if (scheme == std::string::npos) return href;
  if (href.compare(0, 2, "//") == 0) return feedUrl.substr(0, scheme + 1) + href;

  const std::string page = feedUrl.substr(0, feedUrl.find_first_of("?#"));
  if (href[0] == '?') return page + href;
  const size_t root = page.find('/', scheme + 3);
  const std::string host = page.substr(0, root);
  if (href[0] == '/') return host + href;

  std::string folder = root == std::string::npos ? host + "/" : page.substr(0, page.find_last_of('/') + 1);
  std::string_view rest = href;
  while (rest.substr(0, 2) == "./" || rest.substr(0, 3) == "../") {
    const bool up = rest[1] == '.';
    rest.remove_prefix(up ? 3 : 2);
    if (up && folder.size() > host.size() + 1) folder.resize(folder.find_last_of('/', folder.size() - 2) + 1);
  }
  return folder.append(rest);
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
  const BookKeys book = bookKeys(title, author);
  return add(fileKey(filename)) && std::all_of(book.keys.begin(), book.keys.begin() + book.count,
                                               [this](const uint64_t key) { return add(key); });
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

KnownBooks::Offer KnownBooks::offer(const uint64_t entry, const std::string& title, const std::string& author,
                                    const OpdsFilenameFormat format) {
  if (contains(entry)) return Offer::Known;

  const BookKeys book = bookKeys(title, author);
  const auto bookEnd = book.keys.begin() + book.count;
  if (std::any_of(book.keys.begin(), bookEnd, [this](const uint64_t key) { return contains(key); })) {
    return Offer::Known;
  }

  // The filename setting may have changed since a book was downloaded. A title
  // alone says too little to match on, unless it is what this download would use.
  const uint64_t current = fileKey(opdsBookFilename(author, title, format));
  if (contains(current)) return Offer::Known;
  if (!author.empty()) {
    for (const auto other : {OpdsFilenameFormat::AuthorTitle, OpdsFilenameFormat::TitleAuthor}) {
      if (contains(fileKey(opdsBookFilename(author, title, other)))) return Offer::Known;
    }
  }

  // Remember it, so a second copy in the same catalogs is not offered again.
  const bool added = add(entry) && add(current) &&
                     std::all_of(book.keys.begin(), bookEnd, [this](const uint64_t key) { return add(key); });
  return added ? Offer::New : Offer::OutOfMemory;
}

bool loadSeen(KnownBooks& known) {
  if (!Storage.exists(SEEN_PATH)) return true;
  HalFile file;
  if (!Storage.openFileForRead("SYNC", SEEN_PATH, file)) return false;
  const size_t total = file.size() / KEY_BYTES;
  size_t left = std::min(total, MAX_SEEN);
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

bool appendSeen(const uint64_t* entries, const size_t count) {
  if (count == 0) return true;
  HalFile file = Storage.open(SEEN_PATH, O_RDWR | O_CREAT);
  if (!file) {
    LOG_ERR("SYNC", "Cannot open %s", SEEN_PATH);
    return false;
  }
  // Overwrite a partial entry left by a power loss, so later ones stay aligned.
  const size_t bytes = count * KEY_BYTES;
  const bool written = file.seek(file.size() / KEY_BYTES * KEY_BYTES) &&
                       file.write(reinterpret_cast<const uint8_t*>(entries), bytes) == bytes;
  if (!written) LOG_ERR("SYNC", "Cannot write %s", SEEN_PATH);
  return file.close() && written;
}

}  // namespace opdssync
