// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/capabilities/clu_tab_sleep_rules.h"

#include <algorithm>
#include <set>

namespace clu {

int64_t TabSleepMemoryBudget(int64_t total_bytes) {
  return std::min(6 * kTabSleepGiB, std::max<int64_t>(0, total_bytes) / 4);
}

TabSleepLimits DefaultTabSleepLimits(int64_t total_bytes) {
  return {.budget_bytes = TabSleepMemoryBudget(total_bytes)};
}

base::TimeDelta TabSleepIdleFor(int minutes) {
  return minutes > 0 ? base::Minutes(minutes) : base::TimeDelta::Max();
}

std::optional<std::string_view> TabSleepExemption(const TabSleepPage& page,
                                                  base::TimeTicks now,
                                                  base::TimeDelta grace) {
  if (page.kind == TabSleepKind::kPeek) {
    return "peek";
  }
  if (page.kind == TabSleepKind::kMini) {
    return "mini";
  }
  if (page.visible) {
    return "visible";
  }
  if (page.audible) {
    return "audible";
  }
  if (page.capturing) {
    return "capture";
  }
  if (page.devtools) {
    return "devtools";
  }
  if (page.prompt) {
    return "prompt";
  }
  if (page.fullscreen) {
    return "fullscreen";
  }
  if (now - std::max(page.created_at, page.last_active_at) < grace) {
    return "grace";
  }
  if (!page.veto.empty()) {
    return page.veto;
  }
  return std::nullopt;
}

std::map<std::string, int64_t> TabSleepPageMemory(
    const std::vector<TabSleepPage>& pages,
    const std::vector<TabSleepProcessMemory>& metrics) {
  std::map<int64_t, int64_t> bytes_by_pid;
  for (const TabSleepProcessMemory& m : metrics) {
    if (m.bytes > 0) {
      bytes_by_pid[m.pid] += m.bytes;
    }
  }
  std::map<int64_t, int64_t> sharing;
  for (const TabSleepPage& p : pages) {
    if (p.pid) {
      ++sharing[p.pid];
    }
  }
  std::map<std::string, int64_t> out;
  for (const TabSleepPage& p : pages) {
    int64_t bytes = 0;
    if (p.pid) {
      auto it = bytes_by_pid.find(p.pid);
      bytes = it == bytes_by_pid.end() ? 0 : it->second / sharing[p.pid];
    }
    out[p.id] = bytes;
  }
  return out;
}

std::vector<TabSleepVictim> ChooseTabsToSleep(
    const std::vector<TabSleepPage>& pages,
    const std::vector<TabSleepProcessMemory>& metrics,
    base::TimeTicks now,
    const TabSleepLimits& limits) {
  const std::map<std::string, int64_t> mem = TabSleepPageMemory(pages, metrics);
  const auto bytes_of = [&mem](const TabSleepPage& p) {
    auto it = mem.find(p.id);
    return it == mem.end() ? int64_t{0} : it->second;
  };
  const auto activity = [](const TabSleepPage& p) {
    return std::max(p.created_at, p.last_active_at);
  };
  std::vector<const TabSleepPage*> candidates;
  for (const TabSleepPage& p : pages) {
    if (!TabSleepExemption(p, now, limits.grace)) {
      candidates.push_back(&p);
    }
  }
  std::stable_sort(candidates.begin(), candidates.end(),
                   [&activity](const TabSleepPage* a, const TabSleepPage* b) {
                     return activity(*a) < activity(*b);
                   });
  std::vector<TabSleepVictim> victims;
  std::set<std::string> chosen;
  const auto take = [&](const TabSleepPage& p, TabSleepReason reason) {
    chosen.insert(p.id);
    victims.push_back({p.id, reason});
  };

  for (const TabSleepPage* p : candidates) {
    if (bytes_of(*p) > limits.single_page_bytes) {
      take(*p, TabSleepReason::kMemory);
    }
  }
  for (const TabSleepPage* p : candidates) {
    if (!chosen.contains(p->id) && !p->notifications &&
        now - activity(*p) >= limits.idle) {
      take(*p, TabSleepReason::kIdle);
    }
  }

  // Exempt background pages count toward the cap; only candidates are picked.
  size_t awake_background = 0;
  for (const TabSleepPage& p : pages) {
    if (!p.visible && p.kind == TabSleepKind::kTab && !chosen.contains(p.id)) {
      ++awake_background;
    }
  }
  for (const TabSleepPage* p : candidates) {
    if (awake_background <= limits.live_cap) {
      break;
    }
    if (chosen.contains(p->id)) {
      continue;
    }
    take(*p, TabSleepReason::kCap);
    --awake_background;
  }

  int64_t total = 0;
  for (const TabSleepPage& p : pages) {
    if (!chosen.contains(p.id)) {
      total += bytes_of(p);
    }
  }
  if (total > limits.budget_bytes) {
    const double target =
        static_cast<double>(limits.budget_bytes) * kTabSleepBudgetTarget;
    for (const TabSleepPage* p : candidates) {
      if (static_cast<double>(total) < target) {
        break;
      }
      const int64_t bytes = bytes_of(*p);
      if (chosen.contains(p->id) || bytes <= 0) {
        continue;
      }
      take(*p, TabSleepReason::kMemory);
      total -= bytes;
    }
  }
  return victims;
}

}  // namespace clu
