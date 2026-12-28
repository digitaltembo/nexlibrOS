#include "OpdsSyncActivity.h"

#include <Arduino.h>
#include <GfxRenderer.h>
#include <I18n.h>
#include <LibraryBuilder.h>
#include <LibraryIndexFile.h>
#include <Logging.h>
#include <Memory.h>
#include <OpdsFeedParser.h>

#include <algorithm>
#include <utility>

#include "CrossPointSettings.h"
#include "MappedInputManager.h"
#include "components/CatalogScreens.h"
#include "components/UITheme.h"
#include "network/OpdsSession.h"
#include "util/UrlUtils.h"

namespace fui = freeink::ui;

namespace {
// Stops a catalog whose "next" links never end.
constexpr int MAX_PAGES = 200;
// Give up on a batch when the server keeps failing.
constexpr int MAX_FAILURES_IN_A_ROW = 3;
// Each repaint takes about as long as reading a page.
constexpr unsigned long PROGRESS_INTERVAL_MS = 3000;
// An entry and a book key each.
constexpr size_t SEEN_KEYS_PER_BOOK = 2;
// The most recent seen keys, as many as fit easily: 128 KB with PSRAM, else 16 KB.
size_t maxSeenKeys() { return ESP.getPsramSize() > 0 ? 16384 : 2048; }
}  // namespace

OpdsSyncActivity::OpdsSyncActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : CatalogActivity("OpdsSync", renderer, mappedInput) {}

void OpdsSyncActivity::onEnter() {
  CatalogActivity::onEnter();
  app.on(ACTION_SKIP_ALL, &OpdsSyncActivity::onButton, this);
  app.on(ACTION_DOWNLOAD, &OpdsSyncActivity::onButton, this);
  state = State::CHECK_WIFI;
  statusMessage = tr(STR_CHECKING_WIFI);
  checkAndConnectWifi();
}

void OpdsSyncActivity::onBackButton() {
  step = Step::Idle;
  onGoHome();
}

// --- Checking ----------------------------------------------------------------

void OpdsSyncActivity::startBrowse() {
  {
    RenderLock lock(*this);
    newCount = checkedCount = 0;
    texts.clear();
    known = {};
    booksRead = 0;
    incomplete = false;
    firstError.clear();
    sources.clear();
    state = State::LOADING;
    statusMessage = tr(STR_CHECKING_NEW_BOOKS);
  }
  cancelDownload = goHomeAfterCancel = false;
  step = Step::Device;
}

void OpdsSyncActivity::loop() {
  CatalogActivity::loop();
  if (state != State::LOADING) return;
  if (step == Step::Device) {
    step = Step::Idle;
    requestUpdateAndWait();  // reading the card holds up the screen
    if (!loadKnownBooks()) {
      fail(StrId::STR_MEMORY_ERROR);
      return;
    }
    sourceIndex = 0;
    openSource();
  } else if (step == Step::Page) {
    readPage();
  }
}

bool OpdsSyncActivity::loadKnownBooks() {
  if (!newBooks) newBooks = makeUniqueNoThrow<NewBook[]>(MAX_NEW_BOOKS);
  if (!newBooks) {
    LOG_ERR("SYNC", "OOM: new book list");
    return false;
  }

  const auto& servers = OPDS_STORE.getServers();
  sources.reserve(servers.size());
  for (const auto& server : servers) {
    if (!server.keepInSync || server.syncFeedUrl().empty()) continue;
    auto source = makeUniqueNoThrow<Source>();
    if (!source) {
      LOG_ERR("SYNC", "OOM: OPDS client");
      return false;
    }
    source->server = server;
    opdssession::begin(source->client, server);
    source->transport.setAbort([this] { return pollCancel(); });
    sources.push_back(std::move(source));
  }

  if (!opdssync::loadSeen(known, maxSeenKeys())) return false;

  // The index and one record are too large for the task stack together.
  struct Library {
    library::LibraryIndexFile index;
    library::ClixRecord record;
  };
  auto books = makeUniqueNoThrow<Library>();
  if (!books) {
    LOG_ERR("SYNC", "OOM: library index");
    return false;
  }
  auto& index = books->index;
  // SD fonts read the card while painting, and the walk needs it to itself.
  RenderLock lock(*this);
  // Always rescan: books copied in a card reader leave no trace. Unchanged books
  // are not opened again.
  library::BuildStats stats;
  if (!library::buildLibraryIndex("/", stats, SETTINGS.libraryUseMetadata != 0, SETTINGS.libraryLists)) {
    LOG_ERR("SYNC", "Library rescan failed; books on the card may be offered");
    incomplete = true;
  }
  if (!index.open(library::libraryIndexPath())) {
    LOG_ERR("SYNC", "No library index");
    incomplete = true;
  }
  std::string name, title, author;
  for (uint16_t ordinal = 0; ordinal < index.bookCount(); ++ordinal) {
    if (!index.readRecord(ordinal, books->record) || !index.readName(books->record, name)) continue;
    if (!index.readAuthorAndTitle(books->record, author, title)) {
      author.clear();
      title.clear();
    }
    if (!known.addDeviceBook(name, title, author)) return false;
  }
  known.sort();
  LOG_DBG("SYNC", "%u books on the card, %u keys", index.bookCount(), static_cast<unsigned>(known.size()));
  return true;
}

void OpdsSyncActivity::openSource() {
  if (sourceIndex >= sources.size()) {
    finishCheck();
    return;
  }
  pageUrl = sources[sourceIndex]->server.syncFeedUrl();
  pageCount = 0;
  sourceHasBooks = sourceHasLinks = false;
  step = Step::Page;
}

void OpdsSyncActivity::sourceFailed(const StrId message) {
  const auto& server = sources[sourceIndex]->server;
  LOG_ERR("SYNC", "Check failed for %s: %s", pageUrl.c_str(), I18N.get(message));
  incomplete = true;
  if (firstError.empty()) {
    firstError = (server.name.empty() ? server.url : server.name) + ": " + I18N.get(message);
  }
}

void OpdsSyncActivity::finishSource() {
  if (!sourceHasBooks && sourceHasLinks) sourceFailed(StrId::STR_SYNC_NO_BOOKS);
  ++sourceIndex;
  openSource();
}

void OpdsSyncActivity::readPage() {
  if (!prepareTransfer()) {
    sourceFailed(StrId::STR_MEMORY_ERROR);
    finishCheck();
    return;
  }

  Source& source = *sources[sourceIndex];
  std::string next;
  {
    OpdsFeedParser parser;
    const auto status = source.client.fetchFeed(pageUrl, parser);
    if (source.client.tokensDirty()) opdssession::persistTokens(source.client, source.server);
    if (cancelDownload) {
      onBackButton();
      return;
    }
    if (status != freeink::opds::OpdsClient::FetchStatus::Ok) {
      sourceFailed(opdssession::failureMessage(status));
      ++sourceIndex;
      openSource();
      return;
    }
    if (parser.truncated()) incomplete = true;
    // Links are relative to where the page really is, after any redirect.
    if (!source.transport.finalUrl().empty()) pageUrl = source.transport.finalUrl();
    pageText = opdssync::TextPool::FAILED;
    next = UrlUtils::resolveHref(pageUrl, parser.getNextPageUrl());
    const auto entries = parser.takeEntries();
    if (!std::all_of(entries.begin(), entries.end(), [this](const OpdsEntry& entry) { return offerEntry(entry); })) {
      incomplete = true;
      finishCheck();
      return;
    }
  }
  if (millis() - lastProgressMs >= PROGRESS_INTERVAL_MS) {
    lastProgressMs = millis();
    requestUpdate();
  }

  if (next.empty() || next == pageUrl) {
    finishSource();
  } else if (++pageCount >= MAX_PAGES) {
    LOG_ERR("SYNC", "Stopped after %d pages", MAX_PAGES);
    incomplete = true;
    finishSource();
  } else {
    pageUrl = std::move(next);
  }
}

bool OpdsSyncActivity::offerEntry(const OpdsEntry& entry) {
  if (entry.type != OpdsEntryType::BOOK) {
    sourceHasLinks = true;
    return true;
  }
  sourceHasBooks = true;
  ++booksRead;
  // Loans, purchases and protected books need steps only the catalog browser has.
  if (entry.purchase || entry.borrow || entry.indirect || entry.lcpLicense || entry.href.empty()) return true;
  if (newCount >= MAX_NEW_BOOKS) return false;

  const uint64_t key = opdssync::entryKey(sources[sourceIndex]->server.url, entry.id.empty() ? entry.href : entry.id);
  using Offer = opdssync::KnownBooks::Offer;
  const auto offer = known.offer(key, entry.title, entry.author);
  if (offer == Offer::Known) return true;
  return offer != Offer::OutOfMemory && listBook(entry, key, offer == Offer::Possible);
}

bool OpdsSyncActivity::listBook(const OpdsEntry& entry, const uint64_t key, const bool possiblyKnown) {
  constexpr uint32_t FAILED = opdssync::TextPool::FAILED;
  if (pageText == FAILED) pageText = texts.add(pageUrl);

  NewBook book;
  book.title = texts.add(entry.title);
  book.author = book.subtitle = texts.add(entry.author);
  if (possiblyKnown) {
    std::string note = entry.author;
    if (!note.empty()) note += ". ";
    book.subtitle = texts.add(note += tr(STR_SYNC_POSSIBLY_KNOWN));
  }
  book.href = texts.add(entry.href);
  book.page = pageText;
  if (book.title == FAILED || book.author == FAILED || book.subtitle == FAILED || book.href == FAILED ||
      book.page == FAILED) {
    return false;
  }
  book.entry = key;
  book.source = static_cast<uint8_t>(sourceIndex);
  book.checked = !possiblyKnown;
  newBooks[newCount++] = book;
  return true;
}

void OpdsSyncActivity::finishCheck() {
  step = Step::Idle;
  RenderLock lock(*this);
  known = {};  // give the memory back before the downloads
  nav.reset();
  checkedCount = static_cast<size_t>(
      std::count_if(newBooks.get(), newBooks.get() + newCount, [](const NewBook& book) { return book.checked; }));
  downloaded = attempted = 0;
  if (newCount > 0) {
    state = State::BROWSING;
  } else if (!firstError.empty()) {
    errorMessage = firstError;
    state = State::ERROR;
  } else {
    state = State::DONE;
  }
  requestUpdate();
}

// --- Choosing and downloading --------------------------------------------------

int OpdsSyncActivity::listCount() const {
  if (state != State::BROWSING) return 0;
  return static_cast<int>(newCount) + (mappedInput.hasTouch() ? 0 : 2);
}

void OpdsSyncActivity::activateIndex(const int index) {
  // The row stays on screen with a new checkbox state; a lingering flash would
  // gray it.
  app.clearTapFlash();
  if (state != State::BROWSING) return;
  if (index == downloadRow()) {
    downloadChecked();
  } else if (index == skipRow()) {
    skipAll();
  } else {
    RenderLock lock(*this);
    NewBook& book = newBooks[index];
    book.checked = !book.checked;
    book.checked ? ++checkedCount : --checkedCount;
  }
  requestUpdate();
}

void OpdsSyncActivity::onButton(const fui::ActionEvent& event, void* user) {
  auto* self = static_cast<OpdsSyncActivity*>(user);
  if (self->state != State::BROWSING) return;
  self->app.clearTapFlash();
  event.action == ACTION_DOWNLOAD ? self->downloadChecked() : self->skipAll();
}

size_t OpdsSyncActivity::seenKeys(const NewBook& book, uint64_t* out) const {
  out[0] = book.entry;
  // Also by title and author, for the same book in another catalog or under a
  // changed server URL.
  out[1] = opdssync::bookKey(texts.at(book.title), texts.at(book.author));
  return out[1] == 0 ? 1 : SEEN_KEYS_PER_BOOK;
}

bool OpdsSyncActivity::rememberSkipped(const bool all) {
  auto keys = makeUniqueNoThrow<uint64_t[]>(newCount * SEEN_KEYS_PER_BOOK);
  if (!keys) {
    LOG_ERR("SYNC", "OOM: skipped books");
    return false;
  }
  size_t count = 0;
  for (size_t i = 0; i < newCount; ++i) {
    if (all || !newBooks[i].checked) count += seenKeys(newBooks[i], keys.get() + count);
  }
  return opdssync::appendSeen(keys.get(), count);
}

void OpdsSyncActivity::skipAll() {
  if (!rememberSkipped(/*all=*/true)) {
    fail(StrId::STR_SYNC_SKIP_FAILED);
    return;
  }
  onGoHome();
}

void OpdsSyncActivity::downloadChecked() {
  if (checkedCount == 0) return;
  // On failure the skipped books are merely offered again.
  rememberSkipped(/*all=*/false);

  int failures = 0;
  bool cancelled = false;
  for (size_t i = 0; i < newCount && !cancelled; ++i) {
    const NewBook& book = newBooks[i];
    if (!book.checked) continue;
    ++attempted;
    char position[24];
    snprintf(position, sizeof(position), "%d/%u: ", attempted, static_cast<unsigned>(checkedCount));
    beginDownload(std::string(position) + texts.at(book.title));

    const auto result = downloadBook(book);
    // Cancel can also land on the last chunk of a book that then completes.
    cancelled = result == HttpDownloader::ABORTED || cancelDownload;
    if (result == HttpDownloader::OK) {
      failures = 0;
      ++downloaded;
      uint64_t keys[SEEN_KEYS_PER_BOOK];
      opdssync::appendSeen(keys, seenKeys(book, keys));
    } else if (result == HttpDownloader::HTTP_ERROR && HttpDownloader::lastStatus() == 0) {
      break;  // no answer at all; each further book would wait for the timeout
    } else if (!cancelled && (++failures >= MAX_FAILURES_IN_A_ROW || !wifiConnected())) {
      break;
    }
  }
  finishDownload(cancelled ? HttpDownloader::ABORTED : HttpDownloader::OK);
}

HttpDownloader::DownloadError OpdsSyncActivity::downloadBook(const NewBook& book) {
  // Never over an existing file: that would also drop its reading progress.
  const std::string path =
      opdssession::unusedPath(opdssession::downloadPath(texts.at(book.author), texts.at(book.title)));
  if (path.empty()) return HttpDownloader::FILE_ERROR;
  const std::string url = UrlUtils::resolveHref(texts.at(book.page), texts.at(book.href));
  LOG_DBG("SYNC", "Downloading: %s -> %s", url.c_str(), path.c_str());

  Source& source = *sources[book.source];
  const auto fetch = [&] {
    const freeink::opds::HttpAuth auth = source.client.downloadAuth(url);
    std::vector<HttpDownloader::Header> headers = auth.headers;
    if (!auth.bearer.empty()) headers.push_back({"Authorization", "Bearer " + auth.bearer});
    return downloadFile(url, path, auth.username, auth.password, headers);
  };
  auto result = fetch();
  // The login may have run out during a long batch; renew it once.
  if (result == HttpDownloader::UNAUTHORIZED && HttpDownloader::lastStatus() == 401 &&
      !HttpDownloader::lastAnswerRedirected()) {
    const bool renewed = source.client.authenticateDownload(url);
    if (source.client.tokensDirty()) opdssession::persistTokens(source.client, source.server);
    if (cancelDownload) return HttpDownloader::ABORTED;
    if (renewed) result = fetch();
  }
  if (result == HttpDownloader::OK && !opdssession::acceptEpub(path)) return HttpDownloader::FILE_ERROR;
  if (result != HttpDownloader::OK) LOG_ERR("SYNC", "Download failed: %d", static_cast<int>(result));
  return result;
}

void OpdsSyncActivity::downloadFinished(bool) {
  {
    RenderLock lock(*this);
    state = State::DONE;
  }
  requestUpdate();
}

// --- Screens -------------------------------------------------------------------

void OpdsSyncActivity::provideRow(void* ctx, const uint16_t index, fui::ListItem& item) {
  const auto* self = static_cast<const OpdsSyncActivity*>(ctx);
  item.actionValue = static_cast<int16_t>(index);
  if (index == self->downloadRow()) {
    item.label = self->downloadLabel;
  } else if (index == self->skipRow()) {
    item.label = tr(STR_SKIP_ALL);
  } else {
    const NewBook& book = self->newBooks[index];
    item.label = self->texts.at(book.title);
    const char* subtitle = self->texts.at(book.subtitle);
    item.subtitle = subtitle[0] == '\0' ? nullptr : subtitle;
    item.toggle = true;
    item.toggleChecked = book.checked;
  }
}

void OpdsSyncActivity::buildButtons(UiScreen& screen) {
  const auto& theme = screen.theme();
  const auto pad = static_cast<int16_t>(UITheme::getInstance().getMetrics().contentSidePadding);
  const fui::Rect band = screen.takeBottom(static_cast<int16_t>(theme.rowHeight + 2 * theme.spaceMd));
  const fui::Rect frame = screen.frame().screen();
  screen.target().fill(fui::Rect{frame.x, band.y, frame.width, 1}, fui::Paint::solid(fui::Color::Black));

  const auto width = static_cast<int16_t>((band.width - 2 * pad - theme.spaceMd) / 2);
  const auto top = static_cast<int16_t>(band.y + theme.spaceMd);
  fui::ButtonProps button;
  button.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  button.styles = theme.button;
  button.styles.normal.border = fui::Paint::solid(fui::Color::Black);
  button.styles.normal.borderWidth = 1;
  button.radius = theme.controlRadius;

  button.label = tr(STR_SKIP_ALL);
  button.action = ACTION_SKIP_ALL;
  screen.button(button, fui::Rect{static_cast<int16_t>(band.x + pad), top, width, theme.rowHeight});

  button.label = downloadLabel;
  button.action = ACTION_DOWNLOAD;
  button.enabled = checkedCount > 0;
  button.text = theme.bodyText;
  button.text.bold = true;
  button.text.align = fui::TextAlign::Center;
  screen.button(button, fui::Rect{static_cast<int16_t>(band.right() - pad - width), top, width, theme.rowHeight});
}

void OpdsSyncActivity::buildNewBooks(UiScreen& screen) {
  char title[32];
  snprintf(title, sizeof(title), newCount == 1 ? tr(STR_NEW_BOOK_ONE) : tr(STR_NEW_BOOK_COUNT),
           static_cast<int>(newCount));
  screenHeader(screen, title);
  snprintf(downloadLabel, sizeof(downloadLabel), tr(STR_DOWNLOAD_COUNT), static_cast<int>(checkedCount));
  if (mappedInput.hasTouch()) buildButtons(screen);

  if (incomplete) {
    fui::TextStyle note = screen.theme().smallText;
    note.align = fui::TextAlign::Center;
    screen.target().text(screen.takeTop(screen.target().lineHeight(note.font), screen.theme().spaceSm),
                         tr(STR_SYNC_INCOMPLETE), note);
  }

  fui::ListProps props;
  props.rowProvider = &OpdsSyncActivity::provideRow;
  props.rowProviderCtx = this;
  props.count = static_cast<uint16_t>(listCount());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  props.labelText = screen.theme().bodyText;
  props.labelText.maxLines = 2;
  props.valueInset = 8;
  syncListViewport(screen, props);
  screen.list(props);
}

void OpdsSyncActivity::buildScreen(UiScreen& screen) {
  if (state == State::BROWSING) {
    buildNewBooks(screen);
    return;
  }
  screenHeader(screen, tr(STR_GET_NEW_BOOKS));
  char count[48] = {0};
  if (state == State::LOADING) {
    snprintf(count, sizeof(count), tr(STR_BOOKS_CHECKED), booksRead);
    catalogCenteredBlock(screen, {{statusMessage.c_str()}, {booksRead > 0 ? count : ""}});
  } else if (state == State::DONE && newCount == 0) {
    // Do not call it up to date when part of a catalog was not read.
    catalogCenteredBlock(screen, {{incomplete ? tr(STR_NO_NEW_BOOKS) : tr(STR_UP_TO_DATE), true},
                                  {incomplete ? tr(STR_SYNC_INCOMPLETE) : ""}});
  } else if (state == State::DONE) {
    snprintf(count, sizeof(count), tr(STR_BOOKS_DOWNLOADED), downloaded, static_cast<int>(checkedCount));
    const bool all = downloaded == static_cast<int>(checkedCount);
    catalogCenteredBlock(screen, {{count, true}, {all ? "" : tr(STR_SYNC_OFFERED_AGAIN)}});
  } else {
    buildStatusScreen(screen, /*boldError=*/true, /*showDownloadTotal=*/true);
  }
}

void OpdsSyncActivity::drawFooter() {
  const char* back = tr(STR_BACK);
  const char* confirm = "";
  const char* previous = "";
  const char* next = "";
  if (state == State::BROWSING) {
    confirm = tr(STR_SELECT);
    previous = tr(STR_DIR_UP);
    next = tr(STR_DIR_DOWN);
  } else if (state == State::DOWNLOADING) {
    back = tr(STR_CANCEL);
  } else if (state == State::ERROR) {
    confirm = tr(STR_RETRY);
  }
  const auto labels = mappedInput.mapLabels(back, confirm, previous, next);
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}
