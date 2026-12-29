// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_SITE_CLU_BLOCKER_RULES_H_
#define CLU_BROWSER_SITE_CLU_BLOCKER_RULES_H_

#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "base/values.h"

// The blocker's data as values: the declarativeNetRequest rules and hiding
// selectors scripts/chromium/blocker compiled from the filter lists, read back defensively, and the session rule that
// carries the profile's per-site exceptions. Pure, so clu_unittests covers it without an extension system.
namespace clu {

// The resources' version: 16 lowercase hex digits.
bool IsBlockerVersion(std::string_view version);

struct BlockerRules {
  BlockerRules();
  BlockerRules(BlockerRules&&);
  BlockerRules& operator=(BlockerRules&&);
  ~BlockerRules();

  std::string version;
  // DNR rule dicts with ids 1..kMaxBlockerRules, as the extension API's Rule::FromValue() reads them.
  base::ListValue rules;
  // The ids the ad lists and the tracker lists asked for, as inclusive ranges; a rule of both is in both.
  using Ranges = std::vector<std::pair<int, int>>;
  Ranges ads;
  Ranges trackers;
  // Entries that were not rule dicts with a usable id; dropped.
  int skipped = 0;
};

// Chromium's dynamic rule limit for one extension (MAX_NUMBER_OF_DYNAMIC_RULES).
inline constexpr int kMaxBlockerRules = 30000;

// The global switches of the blocker (Settings, blocking.*).
struct BlockerSwitches {
  bool enabled = true;
  bool ads = true;
  bool trackers = true;
  bool cookie_banners = false;
  friend bool operator==(const BlockerSwitches&,
                         const BlockerSwitches&) = default;
};

// What the profile's dynamic rules are, for site.db: the lists' version, and which lists are off. Both lists on is the
// bare version, so a profile from before the switches reinstalls nothing. The other switches change no dynamic rule.
std::string InstalledRulesVersion(std::string_view version,
                                  const BlockerSwitches& switches);

// The rules of the lists that are on.
base::ListValue RulesFor(const BlockerRules& rules,
                         const BlockerSwitches& switches);

// `added` (clu_filter_compiler.h, no ids) as dynamic rules next to `built_in`: ids after its last one, as many as
// Chromium still takes.
base::ListValue AddedRules(const base::ListValue& added,
                           const BlockerRules& built_in);

// {version, lists: {ads, trackers}, rules: [...]} from IDR_CLU_OVERLAY_PAGE_BLOCKER_RULES_JSON (or the test fixture). Null for junk.
std::optional<BlockerRules> ParseBlockerRules(std::string_view json);

struct CosmeticData {
  CosmeticData();
  CosmeticData(const CosmeticData&);
  CosmeticData& operator=(const CosmeticData&);
  CosmeticData(CosmeticData&&);
  CosmeticData& operator=(CosmeticData&&);
  ~CosmeticData();

  std::string version;
  std::vector<std::string> generic;
  std::map<std::string, std::vector<std::string>, std::less<>> domains;
  std::map<std::string, std::set<std::string>, std::less<>> exceptions;
  std::set<std::string, std::less<>> generic_hide;
  // The generic selectors as CSS, built once.
  std::string generic_css;
};

// {version, generic, domains, exceptions, genericHide} from IDR_CLU_OVERLAY_PAGE_BLOCKER_COSMETIC_JSON. Selectors
// that could leave their rule and hosts that are not hosts are dropped. Null for junk.
std::optional<CosmeticData> ParseCosmeticData(std::string_view json);
// The same without its version, from a value.
CosmeticData ReadCosmeticData(const base::DictValue& dict);
// Fills `generic_css` from `generic`.
void BuildGenericCss(CosmeticData& data);

// The user-origin CSS that hides ads on a page of `host`: the generic selectors (unless the host or a parent domain
// turns generic hiding off or excepts one), then the selectors of the host and its parent domains. One rule per
// selector, so one selector Blink does not know never drops the others. `mine` (My filters, may be null) adds its
// selectors, and its exceptions hold for both.
std::string CosmeticCssFor(const CosmeticData& data,
                           std::string_view host,
                           const CosmeticData* mine = nullptr);
// The same over any number of sources; an exception of one holds for all.
std::string CosmeticCssFor(const std::vector<const CosmeticData*>& sources,
                           std::string_view host);

// The session rule ids of the exceptions: kExceptionRuleId up to kExceptionRuleId + kMaxExceptionRules - 1.
inline constexpr int kExceptionRuleId = 1;
// One regex rule per site, and Chromium allows 1,000 regex rules across an extension's dynamic and session rules (the
// compiled lists have none). Sites past the cap stay blocked.
inline constexpr int kMaxExceptionRules = 1000;
// Above every compiled rule (blocks are 1, list exceptions 2).
inline constexpr int kExceptionRulePriority = 100;

// The session rules for the profile's exceptions: per excepted site, one allowAllRequests rule for a top-level page
// whose host is exactly the site or www. before it, which covers that page's frames and requests. Subdomains and the
// site's frames inside other pages stay blocked, as CluSiteService::IsBlockingEnabled says. None when there is no
// exception.
base::ListValue ExceptionSessionRules(const std::set<std::string>& sites);

// The session rule that turns the whole blocker off (blocking.enabled): it allows every request over every list rule,
// so pages already open stop being blocked too, and the 13,000 dynamic rules stay in place for when it is on again.
inline constexpr int kAllowAllRuleId = kExceptionRuleId + kMaxExceptionRules;
base::ListValue AllowAllSessionRule();

// My filters (blocking.myFilters, src/shared/myFilters.ts): session rules with ids of their own, over the lists' and
// under the sites' exceptions, so a site with blocking off stays off.
inline constexpr int kMyRuleId = 2000;
inline constexpr int kMaxMyRules = 1000;
inline constexpr int kMyBlockPriority = 10;
inline constexpr int kMyAllowPriority = 20;

struct MyFilters {
  MyFilters();
  MyFilters(MyFilters&&);
  MyFilters& operator=(MyFilters&&);
  ~MyFilters();

  base::ListValue rules;
  CosmeticData cosmetic;
};

// The setting read back. Only what the compiler makes gets through: rules that block or allow, under the conditions it
// writes, never one that blocks a page itself or every request. Ids and priorities are set here.
MyFilters ReadMyFilters(const base::Value& setting);

}  // namespace clu

#endif  // CLU_BROWSER_SITE_CLU_BLOCKER_RULES_H_
