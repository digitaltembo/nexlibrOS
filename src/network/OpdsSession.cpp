#include "OpdsSession.h"

#include <HalGPIO.h>
#include <HalStorage.h>
#include <LibraryBuilder.h>
#include <Logging.h>
#include <OpdsEntry.h>

#include <cstdio>
#include <iterator>

#include "CrossPointSettings.h"
#include "OpdsTokenStore.h"
#include "network/HttpDownloader.h"
#include "util/BookCacheUtils.h"
#include "util/OpdsFeedError.h"
#include "util/OpdsFilename.h"
#include "util/UrlUtils.h"

namespace opdssession {
namespace {
// Optimized EPUB variants offered by OPDS servers, this device's own first.
constexpr const char* X4_EPUB_VARIANTS[] = {".x4.epub", ".x3.epub"};
constexpr const char* X3_EPUB_VARIANTS[] = {".x3.epub", ".x4.epub"};

// Accept-Language from the reader's UI language, so servers that localize the
// catalog (e.g. Lirtuel) return it translated. Primary subtag plus an English
// fallback; derived from the exposed LANGUAGE_CODES table (e.g. "FR" -> "fr").
std::string uiAcceptLanguage() {
  const char* code = LANGUAGE_CODES[static_cast<int>(SETTINGS.language)];
  std::string lang;
  for (const char* p = code; *p && *p != '_'; ++p) {
    lang += (*p >= 'A' && *p <= 'Z') ? static_cast<char>(*p + 32) : *p;
  }
  if (lang.empty() || lang == "en") return "en";
  return lang + ",en;q=0.8";
}

// Token-store key: URL plus username, so two accounts on the same server
// keep separate tokens. \x1f (unit separator) can't appear in either field.
std::string tokenKey(const OpdsServer& server) { return server.url + '\x1f' + server.username; }
}  // namespace

void begin(freeink::opds::OpdsClient& client, const OpdsServer& server) {
  // The client sends the login only to this origin, so it needs the scheme that buildUrl() adds.
  const std::string serverUrl = server.url.empty() ? std::string() : UrlUtils::ensureProtocol(server.url);
  client.setServer(serverUrl, server.username, server.password, server.activeCustomHeaders());
  const OpdsTokens tokens = OPDS_TOKENS.get(tokenKey(server));
  client.setTokens(tokens.accessToken, tokens.refreshToken, tokens.refreshUrl);
  client.resetAuthState();
  client.setAcceptLanguage(uiAcceptLanguage());
  opdsSetPreferredEpubVariants(gpio.deviceIsX3() ? X3_EPUB_VARIANTS : X4_EPUB_VARIANTS, std::size(X4_EPUB_VARIANTS));
}

bool persistTokens(const freeink::opds::OpdsClient& client, const OpdsServer& server) {
  OpdsTokens tokens;
  tokens.accessToken = client.accessToken();
  tokens.refreshToken = client.refreshToken();
  tokens.refreshUrl = client.refreshUrl();
  const bool persisted = OPDS_TOKENS.put(tokenKey(server), tokens);
  // Best effort: on failure the reader signs in again next session.
  if (!persisted) LOG_ERR("OPDS", "Failed to persist OPDS tokens for %s", server.url.c_str());
  return persisted;
}

StrId failureMessage(const freeink::opds::OpdsClient::FetchStatus status) {
  using FetchStatus = freeink::opds::OpdsClient::FetchStatus;
  switch (status) {
    case FetchStatus::CredentialsMissing:
      return StrId::STR_SET_CREDENTIALS_FIRST;
    case FetchStatus::AuthFailed:
      return StrId::STR_OPDS_AUTH_FAILED;
    case FetchStatus::ParseFailed:
      // An empty or HTML error answer also fails to parse; report the error instead.
      if (HttpDownloader::lastStatus() == 200) return StrId::STR_PARSE_FEED_FAILED;
      break;
    default:
      break;
  }
  // Tells a dead server from a catalog that wants a password; both are a bare
  // "failed" to the fetch itself.
  switch (classifyFeedFailure(HttpDownloader::lastStatus(), HttpDownloader::lastAnswerRedirected())) {
    case OpdsFeedError::Unreachable:
      return StrId::STR_FEED_UNREACHABLE;
    case OpdsFeedError::Unauthorized:
      return StrId::STR_FEED_UNAUTHORIZED;
    case OpdsFeedError::Redirected:
      return StrId::STR_FEED_REDIRECTED;
    case OpdsFeedError::ServerError:
      return StrId::STR_FEED_SERVER_ERROR;
    case OpdsFeedError::Other:
      break;
  }
  return StrId::STR_FETCH_FEED_FAILED;
}

std::string downloadPath(const std::string& author, const std::string& title) {
  const char* folder = SETTINGS.opdsDownloadFolder;  // "" => SD root
  bool haveFolder = folder[0] != '\0';
  if (haveFolder && !Storage.exists(folder) && !Storage.mkdir(folder)) {
    // exists()-guard first: mkdir's return-on-existing is unconfirmed, and every
    // existing caller checks exists() before mkdir. On real failure, fall back
    // to SD root so the download is never lost.
    LOG_ERR("OPDS", "mkdir failed for %s, using SD root", folder);
    haveFolder = false;
  }
  std::string path;
  path.reserve(96);
  if (haveFolder) path += folder;
  path += '/';
  path += opdsBookFilename(author, title, static_cast<OpdsFilenameFormat>(SETTINGS.opdsFilenameFormat));
  return path;
}

std::string unusedPath(const std::string& path) {
  if (!Storage.exists(path.c_str())) return path;
  const size_t dot = path.find_last_of('.');
  for (int number = 2; number < 100; ++number) {
    char suffix[8];
    snprintf(suffix, sizeof(suffix), " (%d)", number);
    std::string numbered = path;
    numbered.insert(dot, suffix);
    if (!Storage.exists(numbered.c_str())) return numbered;
  }
  LOG_ERR("OPDS", "No free name for %s", path.c_str());
  return {};
}

bool acceptEpub(const std::string& path) {
  uint8_t magic[4] = {0};
  {
    HalFile check;
    if (Storage.openFileForRead("OPDS", path.c_str(), check)) {
      check.read(magic, sizeof(magic));
    }
    if (check.isOpen()) check.close();  // close before any remove() on the same path
  }
  if (!(magic[0] == 'P' && magic[1] == 'K' && magic[2] == 3 && magic[3] == 4)) {
    LOG_ERR("OPDS", "Downloaded file is not an EPUB (magic %02x%02x%02x%02x)", magic[0], magic[1], magic[2], magic[3]);
    Storage.remove(path.c_str());
    return false;
  }
  clearBookCache(path);
  library::markLibraryIndexDirty();
  return true;
}

}  // namespace opdssession
