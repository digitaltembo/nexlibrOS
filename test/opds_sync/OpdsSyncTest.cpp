#include <HalStorage.h>
#include <gtest/gtest.h>

#include <vector>

#include "OpdsSync.h"

using opdssync::KnownBooks;
using Offer = KnownBooks::Offer;

namespace {

constexpr auto FORMAT = OpdsFilenameFormat::AuthorTitle;

Offer offer(KnownBooks& known, const std::string& title, const std::string& author, const uint64_t entry = 1,
            const OpdsFilenameFormat format = FORMAT) {
  return known.offer(entry, title, author, format);
}

KnownBooks deviceWith(const char* filename, const char* title, const char* author) {
  KnownBooks known;
  EXPECT_TRUE(known.addDeviceBook(filename, title, author));
  known.sort();
  return known;
}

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
  EXPECT_EQ(offer(known, "Les Misérables", "Someone Else"), Offer::New);
}

TEST(OpdsSync, MatchesOneOfSeveralAuthors) {
  auto known = deviceWith("x.epub", "Good Omens", "Terry Pratchett, Neil Gaiman");
  EXPECT_EQ(offer(known, "Good Omens", "Neil Gaiman"), Offer::Known);

  auto single = deviceWith("x.epub", "Good Omens", "Terry Pratchett");
  EXPECT_EQ(offer(single, "Good Omens", "Neil Gaiman & Terry Pratchett"), Offer::Known);
}

TEST(OpdsSync, MatchesFilenameWhenTheIndexHasNoMetadata) {
  auto known = deviceWith("Jane Austen - Emma.epub", "Jane Austen - Emma", "");
  EXPECT_EQ(offer(known, "Emma", "Jane Austen", 1, OpdsFilenameFormat::TitleOnly), Offer::Known);
}

TEST(OpdsSync, TitleOnlyFilenameMatchesOnlyInTitleOnlyFormat) {
  auto known = deviceWith("Emma.epub", "Emma", "");
  EXPECT_EQ(offer(known, "Emma", "Jane Austen", 1, OpdsFilenameFormat::AuthorTitle), Offer::New);
  auto again = deviceWith("Emma.epub", "Emma", "");
  EXPECT_EQ(offer(again, "Emma", "Jane Austen", 1, OpdsFilenameFormat::TitleOnly), Offer::Known);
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

TEST(OpdsSync, ResolvesLinksAgainstTheFeed) {
  const std::string feed = "https://lib.example/navigation/tags/xteink/page-1.xml?x=1";
  const auto resolve = [&](const char* href) { return opdssync::resolveHref(feed, href); };
  EXPECT_EQ(resolve(""), "");
  EXPECT_EQ(resolve("https://other.example/a"), "https://other.example/a");
  EXPECT_EQ(resolve("//cdn.example/a"), "https://cdn.example/a");
  EXPECT_EQ(resolve("/books/1.epub"), "https://lib.example/books/1.epub");
  EXPECT_EQ(resolve("page-2.xml"), "https://lib.example/navigation/tags/xteink/page-2.xml");
  EXPECT_EQ(resolve("./page-2.xml"), "https://lib.example/navigation/tags/xteink/page-2.xml");
  EXPECT_EQ(resolve("../../a.xml"), "https://lib.example/navigation/a.xml");
  EXPECT_EQ(resolve("../../../../../a.xml"), "https://lib.example/a.xml");
  EXPECT_EQ(resolve("?page=2"), "https://lib.example/navigation/tags/xteink/page-1.xml?page=2");
  EXPECT_EQ(opdssync::resolveHref("https://lib.example", "a.xml"), "https://lib.example/a.xml");
}

TEST_F(OpdsSyncSeen, MissingFileIsEmpty) {
  KnownBooks known;
  EXPECT_TRUE(opdssync::loadSeen(known));
  EXPECT_EQ(known.size(), 0u);
}

TEST_F(OpdsSyncSeen, SeenEntryIsNotOfferedAgain) {
  const uint64_t entry = opdssync::entryKey("https://lib.example", "urn:calibre:book:7");
  EXPECT_NE(entry, opdssync::entryKey("https://other.example", "urn:calibre:book:7"));
  ASSERT_TRUE(opdssync::appendSeen(&entry, 1));

  KnownBooks known;
  ASSERT_TRUE(opdssync::loadSeen(known));
  known.sort();
  EXPECT_EQ(offer(known, "Emma", "Jane Austen", entry), Offer::Known);
  EXPECT_EQ(offer(known, "Persuasion", "Jane Austen", entry + 1), Offer::New);
}

TEST_F(OpdsSyncSeen, AppendRepairsAPartialEntry) {
  const uint64_t first = 11, second = 22;
  ASSERT_TRUE(opdssync::appendSeen(&first, 1));
  card::files[opdssync::SEEN_PATH] += "abc";
  ASSERT_TRUE(opdssync::appendSeen(&second, 1));
  EXPECT_EQ(card::files[opdssync::SEEN_PATH].size(), 16u);

  KnownBooks known;
  ASSERT_TRUE(opdssync::loadSeen(known));
  EXPECT_TRUE(known.contains(first));
  EXPECT_TRUE(known.contains(second));
}

TEST_F(OpdsSyncSeen, LoadsTheMostRecentEntries) {
  std::vector<uint64_t> entries(opdssync::MAX_SEEN + 5);
  for (size_t i = 0; i < entries.size(); ++i) entries[i] = i + 1;
  ASSERT_TRUE(opdssync::appendSeen(entries.data(), entries.size()));

  KnownBooks known;
  ASSERT_TRUE(opdssync::loadSeen(known));
  EXPECT_EQ(known.size(), opdssync::MAX_SEEN);
  EXPECT_FALSE(known.contains(5));
  EXPECT_TRUE(known.contains(6));
  EXPECT_TRUE(known.contains(entries.back()));
}

}  // namespace
