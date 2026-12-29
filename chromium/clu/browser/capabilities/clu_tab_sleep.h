// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_CAPABILITIES_CLU_TAB_SLEEP_H_
#define CLU_BROWSER_CAPABILITIES_CLU_TAB_SLEEP_H_

#include <cstdint>
#include <memory>
#include <optional>
#include <set>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/no_destructor.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/performance_manager/public/user_tuning/user_performance_tuning_manager.h"
#include "chrome/browser/ui/browser_window/public/browser_collection.h"
#include "chrome/browser/ui/browser_window/public/browser_collection_observer.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "clu/browser/capabilities/clu_tab_sleep_rules.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "components/performance_manager/public/decorators/process_metrics_decorator.h"

class BrowserWindowInterface;
class TabStripModel;

namespace base {
class TickClock;
}  // namespace base

namespace content {
class WebContents;
}  // namespace content

// Rio's tab sleep: every 30 s it samples every tab of every window, asks
// ChooseTabsToSleep() which awake pages to put to sleep, and discards them through Chromium's own discard path
// (TabLifecycleUnitExternal::DiscardTab), so the row shows asleep and the page reloads when clicked, as after a Memory
// Saver discard. At the next sample it ends a sleeping page's renderer unless an awake page shares it, so sleeping frees
// the page's memory. It runs on top of Memory Saver and stops while the user has turned Memory Saver off.
// CluKeepLive starts it.
namespace clu {

class CluTabSleep : public BrowserCollectionObserver,
                    public TabStripModelObserver,
                    public CluAppSettings::Observer,
                    public performance_manager::user_tuning::
                        UserPerformanceTuningManager::Observer {
 public:
  // Starts once per process; later calls do nothing.
  static void Start();
  // The running instance, or null before Start().
  static CluTabSleep* Get();

  CluTabSleep(const CluTabSleep&) = delete;
  CluTabSleep& operator=(const CluTabSleep&) = delete;

  // One sample: puts the chosen pages to sleep and returns the ones it did (in the order chosen).
  std::vector<TabSleepVictim> Sample();

  // True for a page an AI agent session holds (CluAgentSessions::IsHeld): it never sleeps, since a discard would end
  // the hold as a close does. The window layer sets it; this layer cannot reach the agent's tab ids.
  void SetAgentHolds(base::RepeatingCallback<bool(content::WebContents*)> holds);
  // The pages a window shows besides its active tab: every pane of its shown split, the hosted panes of a split of 3
  // or 4 too (Chromium's own split holds 2), also in a hidden or minimized window. They never sleep. The window layer
  // sets it; this layer cannot reach the shell's panes.
  void SetShownPages(
      base::RepeatingCallback<std::vector<content::WebContents*>(
          BrowserWindowInterface*)> shown);
  // What SetShownPages() reports for `browser`, none before it is set. CluKeepLive holds the hosted panes from it.
  std::vector<content::WebContents*> ShownPages(BrowserWindowInterface* browser);

  // Tests: the clock every age reads. It stops the 30 s timer, so only Sample() runs the rule.
  void SetClockForTesting(const base::TickClock* clock);
  // Tests: limits other than the defaults for this Mac; nullopt goes back to them.
  void SetLimitsForTesting(std::optional<TabSleepLimits> limits);

  // BrowserCollectionObserver:
  void OnBrowserCreated(BrowserWindowInterface* browser) override;
  void OnBrowserClosed(BrowserWindowInterface* browser) override;

  // CluAppSettings::Observer: Settings' "Never" turns Memory Saver off, so Chromium's own rule stops too, and a time
  // turns it on.
  void OnAppSettingsChanged() override;
  // UserPerformanceTuningManager::Observer: Chromium's Performance page has the same switch, so Settings follows it.
  void OnMemorySaverModeChanged() override;

  // TabStripModelObserver:
  void OnTabStripModelChanged(
      TabStripModel* tab_strip_model,
      const TabStripModelChange& change,
      const TabStripSelectionChange& selection) override;

 private:
  friend class base::NoDestructor<CluTabSleep>;

  CluTabSleep();
  ~CluTabSleep() override;

  base::TimeTicks Now() const;
  void Watch(BrowserWindowInterface* browser);
  // Marks `contents` created now, or shown now when `shown`.
  void Stamp(content::WebContents* contents, bool shown);

  raw_ptr<const base::TickClock> clock_;
  std::optional<TabSleepLimits> limits_for_testing_;
  base::RepeatingCallback<bool(content::WebContents*)> agent_holds_;
  base::RepeatingCallback<std::vector<content::WebContents*>(
      BrowserWindowInterface*)>
      shown_pages_;
  base::RepeatingTimer timer_;
  // Keeps Chromium's process memory figures fresh for the memory steps.
  std::unique_ptr<
      performance_manager::ProcessMetricsDecorator::ScopedMetricsInterestToken>
      metrics_interest_;
  // Session ids of the windows whose tab strips this observes.
  std::set<int32_t> watched_;
  base::ScopedObservation<BrowserCollection, BrowserCollectionObserver>
      browsers_observation_{this};
};

}  // namespace clu

#endif  // CLU_BROWSER_CAPABILITIES_CLU_TAB_SLEEP_H_
