#include <gtest/gtest.h>

#include "activities/reader/NavigationHistory.h"

namespace {

using Jump = NavigationHistory::Jump;
using Position = NavigationHistory::Position;

Position at(const uint16_t spine, const uint16_t page) { return {spine, page, spine * 1000u + page}; }

TEST(NavigationHistory, StartsEmpty) {
  NavigationHistory history;
  EXPECT_TRUE(history.empty());
  EXPECT_FALSE(history.canGoBack());
  EXPECT_FALSE(history.canGoForward());
  EXPECT_FALSE(history.goBack(at(1, 1)));
  EXPECT_FALSE(history.goForward(at(1, 1)));
}

TEST(NavigationHistory, BackAndForwardReturnToWhereTheReaderWas) {
  NavigationHistory history;
  history.record(at(1, 5), Jump::Direct);
  history.record(at(2, 0), Jump::Direct);

  EXPECT_EQ(history.goBack(at(3, 4)), at(2, 0));
  EXPECT_TRUE(history.canGoForward());
  EXPECT_EQ(history.goBack(at(2, 0)), at(1, 5));
  EXPECT_FALSE(history.canGoBack());

  // Pages turned after going back: Forward leaves from the page now shown.
  EXPECT_EQ(history.goForward(at(1, 7)), at(2, 0));
  EXPECT_EQ(history.goForward(at(2, 0)), at(3, 4));
  EXPECT_FALSE(history.canGoForward());
  EXPECT_EQ(history.goBack(at(3, 4)), at(2, 0));
  EXPECT_EQ(history.goBack(at(2, 0)), at(1, 7));
}

TEST(NavigationHistory, NewJumpDropsForward) {
  NavigationHistory history;
  history.record(at(1, 5), Jump::Direct);
  history.goBack(at(3, 4));
  history.record(at(1, 5), Jump::Direct);
  EXPECT_FALSE(history.canGoForward());
  EXPECT_EQ(history.goBack(at(9, 0)), at(1, 5));
  EXPECT_FALSE(history.canGoBack());
}

TEST(NavigationHistory, FullHistoryDropsTheOldestJump) {
  NavigationHistory history;
  const auto capacity = static_cast<uint16_t>(NavigationHistory::CAPACITY);
  for (uint16_t i = 0; i <= capacity; i++) history.record(at(i, 1), Jump::Direct);
  for (uint16_t i = capacity; i >= 1; i--) EXPECT_EQ(history.goBack(at(99, 0)), at(i, 1));
  EXPECT_FALSE(history.canGoBack());
}

TEST(NavigationHistory, OnlyTheLatestLinkOffersQuickReturn) {
  NavigationHistory history;
  history.record(at(1, 5), Jump::Link);
  EXPECT_TRUE(history.lastJumpWasLink());
  history.record(at(8, 0), Jump::Direct);
  EXPECT_FALSE(history.lastJumpWasLink());
  history.goBack(at(4, 0));
  EXPECT_TRUE(history.lastJumpWasLink());
  history.goBack(at(8, 0));
  EXPECT_FALSE(history.lastJumpWasLink());
  // Forward over the link again: it is still a link.
  EXPECT_EQ(history.goForward(at(1, 5)), at(8, 0));
  EXPECT_TRUE(history.lastJumpWasLink());
}

TEST(NavigationHistory, ConsecutiveChapterStepsAreOneJump) {
  NavigationHistory history;
  history.record(at(1, 5), Jump::ChapterStep);
  history.record(at(2, 0), Jump::ChapterStep);
  history.record(at(3, 0), Jump::ChapterStep);
  EXPECT_EQ(history.goBack(at(4, 0)), at(1, 5));
  EXPECT_FALSE(history.canGoBack());

  // Reading on in the chapter starts a new jump.
  history.record(at(1, 5), Jump::ChapterStep);
  history.notePageTurn();
  history.record(at(2, 0), Jump::ChapterStep);
  EXPECT_EQ(history.goBack(at(3, 0)), at(2, 0));
  EXPECT_EQ(history.goBack(at(2, 0)), at(1, 5));
}

TEST(NavigationHistory, SkipsJumpsThatDoNotMoveTheReader) {
  NavigationHistory history;
  history.record(at(1, 5), Jump::Direct);
  history.record(at(2, 0), Jump::Direct);  // a jump to the page already shown
  EXPECT_EQ(history.goBack(at(2, 0)), at(1, 5));
  EXPECT_EQ(history.goForward(at(1, 5)), at(2, 0));

  NavigationHistory only;
  only.record(at(2, 0), Jump::Direct);
  EXPECT_FALSE(only.goBack(at(2, 0)));
}

TEST(NavigationHistory, QuickReturnUndoesOnlyTheLink) {
  NavigationHistory history;
  history.record(at(1, 5), Jump::Direct);
  history.record(at(2, 3), Jump::Link);
  // Pages were turned back to where the link was: stay there.
  EXPECT_EQ(history.returnFromLink(at(2, 3)), at(2, 3));
  EXPECT_FALSE(history.returnFromLink(at(2, 3)));
  EXPECT_EQ(history.goBack(at(2, 3)), at(1, 5));
}

TEST(NavigationHistory, EncodingKeepsBothDirections) {
  NavigationHistory history;
  history.record({1, 5, std::nullopt}, Jump::Link);
  history.record(at(2, 0), Jump::Direct);
  history.record({3, 300, 0xFFFFFFFFu}, Jump::ChapterStep);
  history.goBack(at(4, 65535));

  std::array<uint8_t, NavigationHistory::MAX_ENCODED_SIZE> data;
  const size_t size = history.encode(data);
  NavigationHistory loaded;
  ASSERT_TRUE(loaded.decode(data.data(), size, 10));
  EXPECT_EQ(loaded.goForward({3, 300, 0xFFFFFFFFu}), at(4, 65535));
  EXPECT_EQ(loaded.goBack(at(4, 0)), (Position{3, 300, 0xFFFFFFFFu}));
  EXPECT_EQ(loaded.goBack(at(3, 0)), at(2, 0));
  EXPECT_TRUE(loaded.lastJumpWasLink());
  EXPECT_EQ(loaded.goBack(at(2, 0)), (Position{1, 5, std::nullopt}));
}

TEST(NavigationHistory, RejectsUnusableFiles) {
  NavigationHistory full;
  for (uint16_t i = 0; i < NavigationHistory::CAPACITY; i++) full.record(at(i, 1), Jump::Direct);
  std::array<uint8_t, NavigationHistory::MAX_ENCODED_SIZE> data;
  const size_t size = full.encode(data);
  ASSERT_EQ(size, data.size());

  NavigationHistory loaded;
  EXPECT_TRUE(loaded.decode(data.data(), size, 7));  // last chapter is spine 6; 7 is the end-of-book screen
  NavigationHistory untouched;
  EXPECT_FALSE(untouched.decode(data.data(), size, 6));
  EXPECT_FALSE(untouched.decode(data.data(), size - 1, 10));
  EXPECT_FALSE(untouched.decode(data.data(), 0, 10));
  auto bad = data;
  bad[1] = 9;  // cursor past the entries
  EXPECT_FALSE(untouched.decode(bad.data(), size, 10));
  bad = data;
  bad[3] = 3;  // unknown jump
  EXPECT_FALSE(untouched.decode(bad.data(), size, 10));
  const uint8_t oldLinkStack[] = {1, 4, 0, 7, 0};
  EXPECT_FALSE(untouched.decode(oldLinkStack, sizeof(oldLinkStack), 10));
  EXPECT_TRUE(untouched.empty());
}

}  // namespace
