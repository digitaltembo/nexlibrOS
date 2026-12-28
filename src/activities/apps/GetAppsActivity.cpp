#include "GetAppsActivity.h"

#include <Arduino.h>
#include <ArduinoJson.h>
#include <FontCacheManager.h>
#include <GfxRenderer.h>
#include <HalStorage.h>
#include <I18n.h>
#include <Logging.h>
#include <Memory.h>

#include <algorithm>
#include <cstring>
#include <utility>

#include "MappedInputManager.h"
#include "activities/util/ConfirmationActivity.h"
#include "components/UITheme.h"
#include "lua/LuaAppInstaller.h"
#include "lua/LuaRuntime.h"

// Holds apps.json and one <name>.zip per app.
#ifndef SITE_APPS_URL
#define SITE_APPS_URL "https://os.nexlibris.app/apps/"
#endif

namespace fui = freeink::ui;

namespace {
constexpr size_t MAX_LIST_BYTES = 16 * 1024;
constexpr size_t MAX_SITE_APPS = 64;
constexpr const char* PACKAGE_TMP = "/.crosspoint/app-download.zip";

bool isInstalled(const std::string& name) {
  return Storage.exists((std::string(luapaths::APPS_DIR) + "/" + name + "/" + luapaths::ENTRY_FILE).c_str());
}
}  // namespace

GetAppsActivity::GetAppsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput)
    : CatalogActivity("GetApps", renderer, mappedInput) {}

void GetAppsActivity::onEnter() {
  CatalogActivity::onEnter();
  state = State::CHECK_WIFI;
  statusMessage = tr(STR_CHECKING_WIFI);
  checkAndConnectWifi();
}

void GetAppsActivity::startBrowse() {
  beginLoading();
  if (!fetchAppList()) {
    fail(StrId::STR_APP_LIST_FAILED);
    return;
  }
  rebuildRows();
  state = State::BROWSING;
  requestUpdate();
}

bool GetAppsActivity::fetchAppList() {
  if (auto* fcm = renderer.getFontCacheManager()) fcm->releaseSdFontCaches();
  if (ESP.getFreeHeap() < HttpDownloader::MIN_TLS_FREE_HEAP ||
      ESP.getMaxAllocHeap() < HttpDownloader::MIN_TLS_MAX_ALLOC) {
    LOG_ERR("GAPP", "Low heap for app list (%u free, %u max block)", ESP.getFreeHeap(), ESP.getMaxAllocHeap());
    return false;
  }
  auto json = makeUniqueNoThrow<char[]>(MAX_LIST_BYTES);
  if (!json) {
    LOG_ERR("GAPP", "OOM: app list");
    return false;
  }
  size_t length = 0;
  const bool fetched = HttpDownloader::fetchUrl(SITE_APPS_URL "apps.json", [&](const uint8_t* data, const size_t len) {
    if (len > MAX_LIST_BYTES - length) return false;
    memcpy(json.get() + length, data, len);
    length += len;
    return true;
  });
  if (!fetched) {
    LOG_ERR("GAPP", "App list fetch failed (status %d)", HttpDownloader::lastStatus());
    return false;
  }

  JsonDocument doc;
  if (const auto err = deserializeJson(doc, json.get(), length)) {
    LOG_ERR("GAPP", "App list parse error: %s", err.c_str());
    return false;
  }

  std::vector<SiteApp> found;
  const JsonArrayConst list = doc["apps"].as<JsonArrayConst>();
  found.reserve(std::min(list.size(), MAX_SITE_APPS));
  for (const JsonObjectConst item : list) {
    if (found.size() >= MAX_SITE_APPS) break;
    const char* name = item["name"] | "";
    if (!luaapps::isValidAppName(name)) continue;
    found.push_back({name, item["title"] | name, item["description"] | "", isInstalled(name)});
  }
  RenderLock lock(*this);
  rowItems.clear();  // rows point into siteApps
  siteApps = std::move(found);
  return !siteApps.empty();
}

void GetAppsActivity::rebuildRows() {
  RenderLock lock(*this);
  rowItems.clear();
  rowItems.reserve(siteApps.size());
  for (const auto& siteApp : siteApps) {
    fui::ListItem row;
    row.label = siteApp.title.c_str();
    row.subtitle = siteApp.description.empty() ? nullptr : siteApp.description.c_str();
    if (siteApp.installed) row.value = tr(STR_INSTALLED);
    row.actionValue = static_cast<int16_t>(rowItems.size());
    rowItems.push_back(row);
  }
}

void GetAppsActivity::activateIndex(const int index) {
  if (state != State::BROWSING || index < 0 || index >= static_cast<int>(siteApps.size())) return;
  app.clearTapFlash();
  if (!siteApps[index].installed) {
    installApp(index);
    return;
  }

  auto confirmation = makeUniqueNoThrow<ConfirmationActivity>(renderer, mappedInput, siteApps[index].title,
                                                              tr(STR_APP_REINSTALL_PROMPT), "", tr(STR_DOWNLOAD));
  if (!confirmation) {
    LOG_ERR("GAPP", "OOM: reinstall confirmation");
    fail(StrId::STR_MEMORY_ERROR);
    return;
  }
  startActivityForResult(std::move(confirmation), [this, index](const ActivityResult& result) {
    if (result.isCancelled) {
      requestUpdate();
    } else {
      installApp(index);
    }
  });
}

void GetAppsActivity::installApp(const int index) {
  installing = siteApps[index].name;
  beginDownload(siteApps[index].title);
  finishDownload(downloadFile(SITE_APPS_URL + installing + ".zip", PACKAGE_TMP));
}

void GetAppsActivity::downloadFinished(const bool cancelled) {
  if (!cancelled) {
    const auto result = luaapps::installPackage(PACKAGE_TMP, installing.c_str());
    Storage.remove(PACKAGE_TMP);
    if (result != luaapps::InstallResult::Ok) {
      fail(StrId::STR_APP_INSTALL_FAILED);
      return;
    }
    for (auto& siteApp : siteApps) {
      if (siteApp.name == installing) siteApp.installed = true;
    }
    rebuildRows();
  }
  state = State::BROWSING;
  requestUpdate();
}

void GetAppsActivity::buildScreen(UiScreen& screen) {
  screenHeader(screen, tr(STR_GET_APPS));
  if (buildStatusScreen(screen, /*boldError=*/true, /*showDownloadTotal=*/true)) return;

  fui::ListProps props;
  props.items = rowItems.data();
  props.count = static_cast<uint16_t>(rowItems.size());
  props.action = ACTION_ROW;
  props.inputMask = fui::InputTouch;  // physical buttons stay in loop()
  props.subtitleText = screen.theme().smallText;
  props.subtitleText.maxLines = 2;
  props.valueInset = 8;
  syncListViewport(screen, props);
  screen.list(props);
}

void GetAppsActivity::drawFooter() {
  MappedInputManager::Labels labels;
  switch (state) {
    case State::BROWSING:
      labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_DOWNLOAD), tr(STR_DIR_UP), tr(STR_DIR_DOWN));
      break;
    case State::DOWNLOADING:
      labels = mappedInput.mapLabels(tr(STR_CANCEL), "", "", "");
      break;
    case State::ERROR:
      labels = mappedInput.mapLabels(tr(STR_BACK), tr(STR_RETRY), "", "");
      break;
    default:
      labels = mappedInput.mapLabels(tr(STR_BACK), "", "", "");
      break;
  }
  GUI.drawButtonHints(renderer, labels.btn1, labels.btn2, labels.btn3, labels.btn4);
}
