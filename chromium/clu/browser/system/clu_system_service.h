// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_SYSTEM_CLU_SYSTEM_SERVICE_H_
#define CLU_BROWSER_SYSTEM_CLU_SYSTEM_SERVICE_H_

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/scoped_observation.h"
#include "base/task/cancelable_task_tracker.h"
#include "base/timer/timer.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/system/clu_system_rules.h"
#include "url/gurl.h"

// Rio on macOS beyond its windows, five beta switches, all off by default:
//   beta.spotlight     pinned tabs, open tabs and 30 days of history per space in Spotlight; a result opens in its
//                      space; switching it off removes the index.
//   beta.focusFilters  a Focus mode's Rio filter picks a space and can hide the other spaces.
//   beta.menuBarExtra  a menu bar extra with the current space, what plays, New Tab in <space> and Open Rio.
//   beta.shortcuts     the App Intents for Shortcuts and Siri (Open Space, Open URL in Space, Get Current Tab, Save
//                      Page to Library, Tidy Today Tabs).
//   beta.shareToRio    the Services "Open in Rio" and "Send to Rio Space", and links dropped on the Dock icon open as
//                      tabs in the current space.
// With a switch off its part has no timer and no status item and answers nothing; the Services provider stays
// registered and answers with where to turn the switch on, since macOS lists the Services from Info.plist anyway. One instance for
// the browser process, on the UI thread; it follows CluAppSettings to see the switches flip.
namespace clu::system {

class CluSystemService : public CluAppSettings::Observer, public CluSpacesService::Observer {
 public:
  // The parts the switches turn on (the Mac glue, clu_system_mac.mm, and fakes in tests).
  class Platform {
   public:
    virtual ~Platform() = default;
    // Adds or updates `items` and deletes `stale` from Core Spotlight.
    virtual void IndexSpotlight(const std::vector<SpotlightItem>& items, const std::vector<std::string>& stale) = 0;
    // Deletes every item Rio put in Spotlight, this run's and earlier runs', then indexes `items`. The first index
    // after the switch turns on goes this way, since an earlier run's ids are not known.
    virtual void ReplaceSpotlight(const std::vector<SpotlightItem>& items) = 0;
    // Deletes every item Rio put in Spotlight.
    virtual void ClearSpotlight() = 0;
    virtual void SetMenuBarExtra(bool shown) = 0;
    // The switch flipped (the Mac provider stays registered either way and checks the switch per request).
    virtual void SetServicesProvider(bool on) = 0;
    // The bundle id of the app the Apple event being handled came from, empty outside one.
    virtual std::string AppleEventSender() = 0;
    // Brings Rio to the front.
    virtual void ActivateApp() = 0;
    // Reads the Focus filter of the Focus that is on now and hands it to SetFocusFilter() (nullopt without one).
    virtual void ReadFocusFilter() = 0;
    // Tells App Intents the spaces changed, so Siri's "Open <space> in Rio" knows every name.
    virtual void UpdateShortcutParameters() = 0;
  };

  static CluSystemService* Get();

  CluSystemService(const CluSystemService&) = delete;
  CluSystemService& operator=(const CluSystemService&) = delete;

  // Once, at launch: applies the switches and follows them. Without Local State (early startup) it does nothing.
  void Start();
  bool started() const { return started_; }

  // A beta switch as Settings stores it (false without settings).
  static bool Enabled(std::string_view key);

  // ---- Spotlight -------------------------------------------------------------------------------------------------

  // Reads every space's rows and its profile's history, then indexes them. Runs at once when the switch turns on,
  // after a change to the spaces, and every kSpotlightRefresh.
  void RefreshSpotlight();
  // A result the user opened in Spotlight: its space shows it as a Today tab (the current window for a space that is
  // gone). False for junk, a URL Rio does not open, or the switch off.
  bool OpenSpotlightItem(std::string_view item_id);
  static constexpr base::TimeDelta kSpotlightRefresh = base::Minutes(2);
  static constexpr base::TimeDelta kSpotlightDebounce = base::Seconds(3);

  // ---- Focus filters ---------------------------------------------------------------------------------------------

  // The Focus filter macOS sets (SetFocusFilterIntent): the space shows in every window and, with `hide_others`, the
  // space switcher shows only it. Nullopt (the Focus ended) brings the other spaces back. Ignored with the switch
  // off; turning the switch off clears it.
  void SetFocusFilter(std::optional<FocusFilter> filter);

  // ---- the menu bar extra ----------------------------------------------------------------------------------------

  std::vector<MenuBarItem> MenuBarItems();
  // kNewTab opens the command bar for a new tab in `space_id` (the current space when empty).
  void RunMenuBarAction(MenuBarAction action, const std::string& space_id = std::string());

  // ---- Shortcuts and Siri (each false or empty with beta.shortcuts off) ------------------------------------------

  // (id, name) of every space, in switcher order.
  std::vector<std::pair<std::string, std::string>> Spaces();
  bool OpenSpace(const std::string& space_id);
  // `space_id` empty opens in the current space.
  bool OpenUrlInSpace(const GURL& url, const std::string& space_id);
  // (url, title) of the current window's tab; nullopt without one.
  std::optional<std::pair<std::string, std::string>> CurrentTab();
  // The current page saved as a single file (MHTML) into the downloads folder, so it shows in the Library.
  bool SavePageToLibrary();
  // Today's tabs of the current space grouped by site (TidyOrderByHost). `done(moved)`.
  bool TidyTodayTabs(base::OnceCallback<void(bool)> done);

  // ---- Services and the Dock (each false with beta.shareToRio off) -----------------------------------------------

  // "Open in Rio": the first web URL of the text opens in the current space.
  bool OpenServiceText(std::string_view text);
  // "Send to Rio Space": the URL opens in the picked space.
  bool SendServiceTextToSpace(std::string_view text, const std::string& space_id);
  // Links dropped on the Dock icon: Today tabs in the current space, the last one shown.
  bool OpenUrlsDroppedOnDock(const std::vector<GURL>& urls);

  // CluAppSettings::Observer: a switch may have flipped.
  void OnAppSettingsChanged() override;
  // CluSpacesService::Observer: spaces came, went or were renamed; Spotlight and Siri's space names follow.
  void OnSpacesChanged() override;

  // Tests.
  void SetPlatformForTesting(std::unique_ptr<Platform> platform);
  Platform* platform() { return platform_.get(); }
  const std::set<std::string>& indexed_ids_for_testing() const { return indexed_ids_; }
  void ResetForTesting();

 private:
  friend base::NoDestructor<CluSystemService>;

  CluSystemService();
  ~CluSystemService() override;

  // Turns each part on or off to match its switch.
  void Apply();
  void ScheduleSpotlight();
  void OnHistory(std::string space_id, std::vector<SpotlightHistoryRow> rows);
  void FinishSpotlight(std::vector<SpotlightSpace> spaces);
  void RepublishWindows();

  bool started_ = false;
  bool spotlight_on_ = false;
  bool menu_bar_on_ = false;
  bool services_on_ = false;
  bool focus_on_ = false;
  bool shortcuts_on_ = false;
  // The next index replaces whatever Rio put in Spotlight before (set when the switch turns on).
  bool replace_spotlight_ = false;
  // Spotlight: what the last index put there, the history queries in flight and the refresh timers.
  std::set<std::string> indexed_ids_;
  std::vector<SpotlightSpace> pending_spaces_;
  int pending_history_ = 0;
  int spotlight_generation_ = 0;
  base::CancelableTaskTracker history_tracker_;
  base::RepeatingTimer spotlight_timer_;
  base::OneShotTimer spotlight_debounce_;
  std::unique_ptr<Platform> platform_;
  base::ScopedObservation<CluAppSettings, CluAppSettings::Observer> settings_observation_{this};
  base::ScopedObservation<CluSpacesService, CluSpacesService::Observer> spaces_observation_{this};
  base::WeakPtrFactory<CluSystemService> weak_ptr_factory_{this};
};

// The Mac glue (clu_system_mac.mm; a do-nothing one elsewhere).
std::unique_ptr<CluSystemService::Platform> CreatePlatform();

}  // namespace clu::system

#endif  // CLU_BROWSER_SYSTEM_CLU_SYSTEM_SERVICE_H_
