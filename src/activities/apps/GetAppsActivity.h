#pragma once

#include <string>
#include <vector>

#include "activities/CatalogActivity.h"

// Lists the Lua apps published on the nexlibrOS site and installs the chosen
// one into /apps. The list and the zips are written by scripts/build_site.py.
class GetAppsActivity final : public CatalogActivity {
 public:
  explicit GetAppsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput);

  void onEnter() override;

 private:
  struct SiteApp {
    std::string name;  // directory under /apps, and the zip's name
    std::string title;
    std::string description;
    bool installed = false;
  };
  std::vector<SiteApp> siteApps;
  std::vector<freeink::ui::ListItem> rowItems;
  std::string installing;  // name of the app being downloaded

  int listCount() const override { return static_cast<int>(rowItems.size()); }
  bool hasSearch() const override { return false; }
  void performSearch(const std::string&) override {}
  void activateIndex(int index) override;
  void buildScreen(UiScreen& screen) override;
  void drawFooter() override;
  void onBackButton() override { onGoHome(); }
  void wifiSelectionCancelled() override { onGoHome(); }
  void startBrowse() override;
  void downloadFinished(bool cancelled) override;

  bool fetchAppList();
  void rebuildRows();
  void installApp(int index);
};
