// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_SITE_CLU_FILTER_COMPILER_H_
#define CLU_BROWSER_SITE_CLU_FILTER_COMPILER_H_

#include <string>
#include <string_view>
#include <vector>

#include "base/values.h"
#include "clu/browser/site/clu_blocker_rules.h"

// Filter lists as text (Adblock Plus syntax, hosts files, plain lists of hosts) to declarativeNetRequest rules and
// hiding selectors: src/shared/filters.ts in C++, for the lists the user adds in Settings (clu_filter_lists.h), which
// come and update while no settings page is open. The built-in lists are compiled by the build. What this subset
// cannot say exactly is skipped, never guessed at. Pure.
namespace clu {

// Host-only filters share one rule per this many domains.
inline constexpr size_t kFilterDomainsPerRule = 1000;
// Generic hiding selectors kept: each is one CSS rule on every page.
inline constexpr size_t kMaxGenericSelectors = 8000;

struct CompiledFilters {
  CompiledFilters();
  CompiledFilters(CompiledFilters&&);
  CompiledFilters& operator=(CompiledFilters&&);
  ~CompiledFilters();

  // Without ids. Exceptions come first, so whoever takes only the first ones never keeps a block whose exception is
  // gone.
  base::ListValue rules;
  CosmeticData cosmetic;
  // Per list, how many of its lines are in use.
  std::vector<int> used;
};

// The lists together: a filter two of them have is one rule, and an exception of one holds for the others.
CompiledFilters CompileFilterLists(const std::vector<std::string>& lists);

// Settings ▸ Advanced ▸ Filter lists (blocking.lists, src/shared/filterLists.ts): a list the user added.
struct FilterListEntry {
  std::string url;
  std::string name;
  bool on = true;
  friend bool operator==(const FilterListEntry&,
                         const FilterListEntry&) = default;
};
inline constexpr size_t kMaxFilterLists = 40;

// Whether a list may be read from `url`: https, or http on this Mac.
bool IsFilterListUrl(std::string_view url);
// The setting read back; entries that are junk, or name an address twice, are left out.
std::vector<FilterListEntry> ReadFilterLists(const base::Value& setting);

}  // namespace clu

#endif  // CLU_BROWSER_SITE_CLU_FILTER_COMPILER_H_
