#pragma once

#include <OpdsClient.h>
#include <OpdsEntry.h>

#include <memory>
#include <string>
#include <vector>

#include "OpdsServerStore.h"
#include "activities/CatalogActivity.h"
#include "network/OpdsHttpTransport.h"
#include "util/OpdsSync.h"

// Get New Books: reads the chosen page of every server set to be checked, lists
// the books this reader does not know yet, and downloads the checked ones. Books it
// downloads or skips are remembered and not offered again.
class OpdsSyncActivity final : public CatalogActivity {
 public:
  OpdsSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;
  void loop() override;

 private:
  static constexpr freeink::ui::ActionId ACTION_SKIP_ALL = ACTION_USER + 2;
  static constexpr freeink::ui::ActionId ACTION_DOWNLOAD = ACTION_USER + 3;

  // The transport must outlive the client, so it is declared first.
  struct Source {
    OpdsServer server;
    OpdsHttpTransport transport;
    freeink::opds::OpdsClient client{transport};
  };
  std::vector<std::unique_ptr<Source>> sources;

  // Offsets into `texts`.
  struct NewBook {
    uint32_t title = 0;
    uint32_t author = 0;
    uint32_t subtitle = 0;
    uint32_t href = 0;  // as the feed writes it, relative to `page`
    uint32_t page = 0;
    uint64_t entry = 0;
    uint8_t source = 0;
    bool checked = true;
  };
  static constexpr size_t MAX_NEW_BOOKS = 200;
  std::unique_ptr<NewBook[]> newBooks;
  opdssync::TextPool texts;  // of the new books
  size_t newCount = 0;
  size_t checkedCount = 0;

  // The check runs one step per loop() pass, so Back works between pages.
  enum class Step { Idle, Device, Page };
  Step step = Step::Idle;
  opdssync::KnownBooks known;
  size_t sourceIndex = 0;
  std::string pageUrl;
  uint32_t pageText = opdssync::TextPool::FAILED;  // the page's URL in `texts`, once a book needs it
  int pageCount = 0;
  int booksRead = 0;  // over all servers, shown as progress
  unsigned long lastProgressMs = 0;
  bool sourceHasBooks = false;
  bool sourceHasLinks = false;
  bool incomplete = false;  // part of a catalog was left out
  std::string firstError;   // from the first server that failed

  int downloaded = 0;
  int attempted = 0;

  int listCount() const override;
  bool hasSearch() const override { return false; }
  void performSearch(const std::string&) override {}
  void activateIndex(int index) override;
  void buildScreen(UiScreen& screen) override;
  void drawFooter() override;
  void onBackButton() override;
  void wifiSelectionCancelled() override { onGoHome(); }
  void startBrowse() override;
  void downloadFinished(bool cancelled) override;

  bool loadKnownBooks();
  void openSource();
  void readPage();
  void finishSource();
  void finishCheck();
  void sourceFailed(StrId message);
  // False when the check must stop: the list is full or memory ran out.
  bool offerEntry(const OpdsEntry& entry);
  bool listBook(const OpdsEntry& entry, uint64_t key, bool possiblyKnown);

  // Remember the unchecked books, or all of them, as seen.
  bool rememberSkipped(bool all);
  void skipAll();
  void downloadChecked();
  HttpDownloader::DownloadError downloadBook(const NewBook& book);
  size_t seenKeys(const NewBook& book, uint64_t* out) const;

  // Without touch the two buttons are rows below the books.
  int downloadRow() const { return static_cast<int>(newCount); }
  int skipRow() const { return static_cast<int>(newCount) + 1; }
  void buildNewBooks(UiScreen& screen);
  void buildButtons(UiScreen& screen);
  static void provideRow(void* ctx, uint16_t index, freeink::ui::ListItem& item);
  static void onButton(const freeink::ui::ActionEvent& event, void* user);
  char downloadLabel[32] = {0};
};
