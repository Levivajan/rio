// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_CAPABILITIES_CLU_TAB_SLEEP_RULES_H_
#define CLU_BROWSER_CAPABILITIES_CLU_TAB_SLEEP_RULES_H_

#include <cstddef>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/time/time.h"

// Rio's tab sleep rule, the Electron Rio's hibernation policy
// (electron-final:src/main/hibernation/policy.ts) on Chromium: which awake pages to put to sleep,
// as a pure function of page samples, process memory and the clock reading, so every rule has a unit test with no
// clock or browser. CluTabSleep samples the tabs every 30 s and discards the victims.
namespace clu {

inline constexpr size_t kTabSleepLiveCap = 24;
inline constexpr base::TimeDelta kTabSleepSampleInterval = base::Seconds(30);
inline constexpr base::TimeDelta kTabSleepGrace = base::Seconds(60);
inline constexpr base::TimeDelta kTabSleepIdle = base::Minutes(30);
inline constexpr int64_t kTabSleepGiB = int64_t{1024} * 1024 * 1024;
inline constexpr int64_t kTabSleepSinglePageBytes = kTabSleepGiB * 3 / 2;
// Over budget, sleeping goes on until page memory is under this share of the budget.
inline constexpr double kTabSleepBudgetTarget = 0.8;

enum class TabSleepKind {
  kTab,
  // A Peek or a Mini window page (or any page of a popup or app window): never a row's page, never put to sleep.
  kPeek,
  kMini,
};

enum class TabSleepReason { kMemory, kIdle, kCap };

struct TabSleepPage {
  std::string id;
  TabSleepKind kind = TabSleepKind::kTab;
  // Shown in some window right now: its selected tab or a shown split pane, also in a hidden or minimized window.
  bool visible = false;
  base::TimeTicks created_at;
  // When the page was last shown (a null time when never).
  base::TimeTicks last_active_at;
  // Renderer process id, 0 when unknown (no memory is attributed).
  int64_t pid = 0;
  bool audible = false;
  // Camera, microphone, screen, window or tab capture.
  bool capturing = false;
  bool devtools = false;
  // A JavaScript dialog, a tab-modal dialog or a permission prompt.
  bool prompt = false;
  bool fullscreen = false;
  // Why something else holds the page live ("agent", "window", "split", "held", "beforeunload", "pdf", ...), or empty.
  std::string veto;
  // Holds notification permission: exempt from the idle rule only.
  bool notifications = false;
};

struct TabSleepProcessMemory {
  int64_t pid = 0;
  int64_t bytes = 0;
};

struct TabSleepLimits {
  size_t live_cap = kTabSleepLiveCap;
  int64_t budget_bytes = 0;
  int64_t single_page_bytes = kTabSleepSinglePageBytes;
  base::TimeDelta idle = kTabSleepIdle;
  base::TimeDelta grace = kTabSleepGrace;
};

struct TabSleepVictim {
  std::string id;
  TabSleepReason reason;

  bool operator==(const TabSleepVictim&) const = default;
};

// min(6 GiB, 25% of the Mac's memory); 0 for a nonsense total.
int64_t TabSleepMemoryBudget(int64_t total_bytes);
TabSleepLimits DefaultTabSleepLimits(int64_t total_bytes);
// memory.sleepAfterMinutes as the idle rule's time; 0 or less is no idle rule.
base::TimeDelta TabSleepIdleFor(int minutes);

// Why `page` must stay awake, or nullopt when it may sleep.
std::optional<std::string_view> TabSleepExemption(const TabSleepPage& page,
                                                  base::TimeTicks now,
                                                  base::TimeDelta grace);

// Each page's share of its renderer's memory: a shared renderer's bytes divide evenly among its pages.
std::map<std::string, int64_t> TabSleepPageMemory(
    const std::vector<TabSleepPage>& pages,
    const std::vector<TabSleepProcessMemory>& metrics);

// Victims in order, least recently active first within each step: a background page over 1.5 GiB; background pages
// idle 30 min without notification permission; the oldest past `live_cap` awake background pages; then the oldest
// while page memory is over budget, until it is under 80% of it. Each victim is named once, with the first step that
// picked it.
std::vector<TabSleepVictim> ChooseTabsToSleep(
    const std::vector<TabSleepPage>& pages,
    const std::vector<TabSleepProcessMemory>& metrics,
    base::TimeTicks now,
    const TabSleepLimits& limits);

}  // namespace clu

#endif  // CLU_BROWSER_CAPABILITIES_CLU_TAB_SLEEP_RULES_H_
