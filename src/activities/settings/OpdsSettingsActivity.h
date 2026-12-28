#pragma once

#include "OpdsServerStore.h"
#include "activities/UiListActivity.h"
#include "components/OptionPopup.h"

/**
 * Edit screen for a single OPDS server.
 * Shows Name, URL, Username, Password, header and sync fields and a Delete option.
 * Used for both adding new servers and editing existing ones.
 */
class OpdsSettingsActivity final : public UiListActivity {
 public:
  /**
   * @param serverIndex Index into OpdsServerStore, or -1 for a new server
   */
  explicit OpdsSettingsActivity(GfxRenderer& renderer, MappedInputManager& mappedInput, int serverIndex = -1);

  void onEnter() override;
  void render(RenderLock&&) override;

 private:
  int serverIndex;
  OpdsServer editServer;
  bool isNewServer = false;
  bool showSaveError = false;
  OptionPopup optionPopup;

  int listCount() const override { return getMenuItemCount(); }
  void buildScreen(UiScreen& screen) override;
  void activateIndex(int index) override;
  // Popup input goes first; while it is open it consumes the pass.
  bool handleCustomInput() override;
  const char* headerTitle() const override;
  void drawFooter() override;

  int getMenuItemCount() const;
  void handleSelection();
  bool saveServer();
  void chooseSync();
  void editSyncUrl();

  // Row storage: at most 8 rows (Name/URL/Username/Password/2 custom headers
  // /Check for New Books + Delete, see BASE_ITEMS in the .cpp), so a fixed-capacity array avoids
  // any heap allocation for the row list. Labels are set once in the
  // constructor (they never change); buildScreen() only refreshes the value
  // pointers.
  static constexpr int MAX_MENU_ITEMS = 8;
  freeink::ui::ListItem fieldRowItems[MAX_MENU_ITEMS]{};

  // Masked "Name: ******" display text for the two custom header rows.
  // fieldRowItems[i].value points here, so these must outlive each render
  // (unlike Name/URL/Username, which point directly into editServer's fields).
  std::string headerDisplayBuf[OpdsServer::MAX_CUSTOM_HEADERS];
};
