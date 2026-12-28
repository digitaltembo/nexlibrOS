#include <HalStorage.h>
#include <LibraryText.h>
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "OpdsFilename.h"
#include "OpdsSync.h"
#include "UrlUtils.h"

using opdssync::KnownBooks;
using Offer = KnownBooks::Offer;

namespace {

Offer offer(KnownBooks& known, const std::string& title, const std::string& author, const uint64_t entry = 1) {
  return known.offer(entry, title, author);
}

// A card holding one book. The library index stores its author through cleanPersonName().
KnownBooks deviceWith(const std::string& filename, const std::string& title, const std::string& author) {
  KnownBooks known;
  EXPECT_TRUE(known.addDeviceBook(filename, title, library::cleanPersonName(author)));
  known.sort();
  return known;
}

Offer offerWith(const std::string& deviceAuthor, const std::string& feedAuthor) {
  auto known = deviceWith("x.epub", "Good Omens", deviceAuthor);
  return offer(known, "Good Omens", feedAuthor);
}

constexpr size_t MAX_KEYS = 100;

class OpdsSyncSeen : public ::testing::Test {
 protected:
  void SetUp() override { card::files.clear(); }
};

TEST(OpdsSync, OffersEverythingToAnEmptyDevice) {
  KnownBooks known;
  known.sort();
  EXPECT_EQ(offer(known, "Emma", "Jane Austen"), Offer::New);
}

TEST(OpdsSync, MatchesMetadataWhateverTheFileIsCalled) {
  auto known = deviceWith("b0042.epub", "Les Misérables", "Hugo, Victor");
  EXPECT_EQ(offer(known, "Les Miserables", "Victor Hugo"), Offer::Known);
  EXPECT_EQ(offer(known, "Notre-Dame de Paris", "Victor Hugo"), Offer::New);
}

TEST(OpdsSync, MatchesAnyOfSeveralAuthors) {
  // The index turns "A B, C D" round into "C D A B"; the feed keeps the last author.
  EXPECT_EQ(offerWith("Terry Pratchett, Neil Gaiman", "Neil Gaiman"), Offer::Known);
  EXPECT_EQ(offerWith("Terry Pratchett, Neil Gaiman", "Terry Pratchett"), Offer::Known);
  EXPECT_EQ(offerWith("Terry Pratchett", "Neil Gaiman & Terry Pratchett"), Offer::Known);
  EXPECT_EQ(offerWith("Neil Gaiman and Terry Pratchett", "Pratchett, Terry"), Offer::Known);
  EXPECT_EQ(offerWith("Terry Pratchett, Neil Gaiman, Dirk Maggs", "Dirk Maggs"), Offer::Known);
}

TEST(OpdsSync, MatchesNamesWrittenDifferently) {
  EXPECT_EQ(offerWith("J. R. R. Tolkien", "J.R.R. Tolkien"), Offer::Known);
  EXPECT_EQ(offerWith("Arthur Conan Doyle", "Doyle, Arthur"), Offer::Known);
  EXPECT_EQ(offerWith("Homer", "Homer"), Offer::Known);
  EXPECT_EQ(offerWith("George Sand [Sand, George]", "Sand, George"), Offer::Known);
}

TEST(OpdsSync, SameTitleWithoutAnAuthorInCommonIsOnlyPossible) {
  EXPECT_EQ(offerWith("Terry Pratchett", "Someone Else"), Offer::Possible);
  EXPECT_EQ(offerWith("John Keats", "John Donne"), Offer::Possible);
  EXPECT_EQ(offerWith("", "Neil Gaiman"), Offer::Possible);
  EXPECT_EQ(offerWith("Neil Gaiman", "Unknown"), Offer::Possible);
  EXPECT_EQ(offerWith("", "Unknown author"), Offer::Possible);
}

TEST(OpdsSync, MatchesFilenameInAnyFormatWithoutMetadata) {
  for (const char* name : {"Jane Austen - Emma", "Emma - Jane Austen"}) {
    auto known = deviceWith(std::string(name) + ".epub", name, "");
    EXPECT_EQ(offer(known, "Emma", "Jane Austen"), Offer::Known) << name;
  }
  auto titleOnly = deviceWith("Emma.epub", "Emma", "");
  EXPECT_EQ(offer(titleOnly, "Emma", "Jane Austen"), Offer::Possible);
}

TEST(OpdsSync, FilenameCutShortIsOnlyPossible) {
  const std::string series =
      "The Complete and Unabridged Collected Letters, Diaries and Papers of a Very Long Life, Volume ";
  const std::string file = opdsBookFilename("Jane Austen", series + "1", OpdsFilenameFormat::AuthorTitle);
  auto known = deviceWith(file, file.substr(0, file.size() - 5), "");
  EXPECT_EQ(offer(known, series + "2", "Jane Austen"), Offer::Possible);
}

TEST(OpdsSync, LongTitlesMatchWhereTheFeedCutsThem) {
  // The feed parser cuts at 160 bytes, here in the middle of the last "é".
  const std::string stem(159, 'a');
  auto known = deviceWith("x.epub", stem + "é and more", "Jane Austen");
  EXPECT_EQ(offer(known, (stem + "é").substr(0, 160), "Jane Austen", 1), Offer::Possible);
  EXPECT_EQ(offer(known, std::string(160, 'b'), "Jane Austen", 2), Offer::New);
}

TEST(OpdsSync, OffersABookListedTwiceOnlyOnce) {
  KnownBooks known;
  known.sort();
  EXPECT_EQ(offer(known, "Emma", "Jane Austen", 1), Offer::New);
  EXPECT_EQ(offer(known, "Emma", "Jane Austen", 2), Offer::Known);
}

TEST(OpdsSync, KeysSurviveGrowth) {
  KnownBooks known;
  for (uint64_t i = 0; i < 1000; ++i) ASSERT_TRUE(known.add(i * 3));
  known.sort();
  ASSERT_TRUE(known.add(1));
  EXPECT_TRUE(known.contains(999 * 3));
  EXPECT_TRUE(known.contains(1));
  EXPECT_FALSE(known.contains(2));
}

TEST(OpdsSync, DifferentBooksWithoutAnAuthorAreAllOffered) {
  KnownBooks known;
  known.sort();
  EXPECT_EQ(offer(known, "Poems", "Unknown", 1), Offer::New);
  EXPECT_EQ(offer(known, "Poems", "", 2), Offer::New);
}

TEST(OpdsSync, TextPoolKeepsOffsetsWhileGrowing) {
  opdssync::TextPool texts;
  std::vector<uint32_t> offsets;
  for (int i = 0; i < 5000; ++i) offsets.push_back(texts.add("text " + std::to_string(i)));
  for (int i = 0; i < 5000; ++i) ASSERT_EQ(texts.at(offsets[i]), "text " + std::to_string(i));
  const std::string large(100000, 'x');
  EXPECT_EQ(texts.at(texts.add(large)), large);
  texts.clear();
  EXPECT_EQ(texts.add(""), 0u);
  EXPECT_STREQ(texts.at(0), "");
}

TEST(OpdsSync, ResolvesLinksAgainstTheFeed) {
  const std::string feed = "https://lib.example/navigation/tags/xteink/page-1.xml?x=1";
  const auto resolve = [&](const char* href) { return UrlUtils::resolveHref(feed, href); };
  EXPECT_EQ(resolve(""), "");
  EXPECT_EQ(resolve("https://other.example/a"), "https://other.example/a");
  EXPECT_EQ(resolve("//cdn.example/a"), "https://cdn.example/a");
  EXPECT_EQ(resolve("/books/1 a.epub"), "https://lib.example/books/1%20a.epub");
  EXPECT_EQ(resolve("page-2.xml"), "https://lib.example/navigation/tags/xteink/page-2.xml");
  EXPECT_EQ(resolve("./page-2.xml"), "https://lib.example/navigation/tags/xteink/page-2.xml");
  EXPECT_EQ(resolve("../../a.xml"), "https://lib.example/navigation/a.xml");
  EXPECT_EQ(resolve("../../../../../a.xml"), "https://lib.example/a.xml");
  EXPECT_EQ(resolve("?page=2"), "https://lib.example/navigation/tags/xteink/page-1.xml?page=2");
  EXPECT_EQ(resolve("/get?src=http://a.example/b"), "https://lib.example/get?src=http://a.example/b");
  EXPECT_EQ(UrlUtils::resolveHref("https://lib.example", "a.xml"), "https://lib.example/a.xml");
}

TEST_F(OpdsSyncSeen, MissingFileIsEmpty) {
  KnownBooks known;
  EXPECT_TRUE(opdssync::loadSeen(known, MAX_KEYS));
  EXPECT_EQ(known.size(), 0u);
}

TEST_F(OpdsSyncSeen, SeenEntryIsNotOfferedAgain) {
  const uint64_t entry = opdssync::entryKey("https://lib.example", "urn:calibre:book:7");
  EXPECT_NE(entry, opdssync::entryKey("https://other.example", "urn:calibre:book:7"));
  ASSERT_TRUE(opdssync::appendSeen(&entry, 1));

  KnownBooks known;
  ASSERT_TRUE(opdssync::loadSeen(known, MAX_KEYS));
  known.sort();
  EXPECT_EQ(offer(known, "Emma", "Jane Austen", entry), Offer::Known);
  EXPECT_EQ(offer(known, "Persuasion", "Jane Austen", entry + 1), Offer::New);
}

TEST_F(OpdsSyncSeen, SeenBookIsNotOfferedFromAnotherCatalog) {
  const uint64_t keys[] = {1, opdssync::bookKey("Emma", "Jane Austen")};
  EXPECT_EQ(keys[1], opdssync::bookKey("Emma", "Austen, Jane"));
  EXPECT_EQ(opdssync::bookKey("Emma", "Unknown"), 0u);
  ASSERT_TRUE(opdssync::appendSeen(keys, 2));

  KnownBooks known;
  ASSERT_TRUE(opdssync::loadSeen(known, MAX_KEYS));
  known.sort();
  EXPECT_EQ(offer(known, "Emma", "Jane Austen", 2), Offer::Known);
  EXPECT_EQ(offer(known, "Emma", "Jane Austen & Another Writer", 3), Offer::Known);
}

TEST_F(OpdsSyncSeen, AppendRepairsAPartialEntry) {
  const uint64_t first = 11, second = 22;
  ASSERT_TRUE(opdssync::appendSeen(&first, 1));
  card::files[opdssync::SEEN_PATH] += "abc";
  ASSERT_TRUE(opdssync::appendSeen(&second, 1));
  EXPECT_EQ(card::files[opdssync::SEEN_PATH].size(), 16u);

  KnownBooks known;
  ASSERT_TRUE(opdssync::loadSeen(known, MAX_KEYS));
  EXPECT_TRUE(known.contains(first));
  EXPECT_TRUE(known.contains(second));
}

TEST_F(OpdsSyncSeen, LoadsTheMostRecentEntries) {
  std::vector<uint64_t> entries(MAX_KEYS + 5);
  for (size_t i = 0; i < entries.size(); ++i) entries[i] = i + 1;
  ASSERT_TRUE(opdssync::appendSeen(entries.data(), entries.size()));

  KnownBooks known;
  ASSERT_TRUE(opdssync::loadSeen(known, MAX_KEYS));
  EXPECT_EQ(known.size(), MAX_KEYS);
  EXPECT_FALSE(known.contains(5));
  EXPECT_TRUE(known.contains(6));
  EXPECT_TRUE(known.contains(entries.back()));
}

}  // namespace
