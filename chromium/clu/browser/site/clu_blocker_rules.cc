// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/site/clu_blocker_rules.h"

#include <algorithm>
#include <utility>

#include "base/json/json_reader.h"
#include "base/strings/strcat.h"
#include "base/strings/string_util.h"
#include "clu/browser/site/clu_site_key.h"
#include "clu/browser/site/clu_tweak_rules.h"

namespace clu {

namespace {

// The resources are compiled by the repo's build, but they are still read like any stored data.
constexpr size_t kMaxHost = 253;

bool IsHost(std::string_view host) {
  if (host.empty() || host.size() > kMaxHost || host.front() == '.' ||
      host.back() == '.' || host.front() == '-' ||
      host.find("..") != std::string_view::npos) {
    return false;
  }
  for (char c : host) {
    if (!((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' ||
          c == '.')) {
      return false;
    }
  }
  return true;
}

void AppendRule(std::string& css, std::string_view selector) {
  base::StrAppend(&css, {selector, "{display:none!important}\n"});
}

// [[first, last], ...]; junk ranges are dropped.
BlockerRules::Ranges ReadRanges(const base::ListValue* list) {
  BlockerRules::Ranges out;
  if (!list) {
    return out;
  }
  for (const base::Value& range : *list) {
    if (!range.is_list() || range.GetList().size() != 2 ||
        !range.GetList()[0].is_int() || !range.GetList()[1].is_int()) {
      continue;
    }
    out.emplace_back(range.GetList()[0].GetInt(), range.GetList()[1].GetInt());
  }
  return out;
}

bool InRanges(const BlockerRules::Ranges& ranges, int id) {
  return std::ranges::any_of(ranges, [id](const std::pair<int, int>& range) {
    return id >= range.first && id <= range.second;
  });
}

// `host`, then each parent domain: a.b.c, b.c, c.
std::vector<std::string_view> DomainsOf(std::string_view host) {
  std::vector<std::string_view> out;
  while (!host.empty()) {
    out.push_back(host);
    const size_t dot = host.find('.');
    if (dot == std::string_view::npos) {
      break;
    }
    host.remove_prefix(dot + 1);
  }
  return out;
}

}  // namespace

BlockerRules::BlockerRules() = default;
BlockerRules::BlockerRules(BlockerRules&&) = default;
BlockerRules& BlockerRules::operator=(BlockerRules&&) = default;
BlockerRules::~BlockerRules() = default;

CosmeticData::CosmeticData() = default;
CosmeticData::CosmeticData(const CosmeticData&) = default;
CosmeticData& CosmeticData::operator=(const CosmeticData&) = default;
CosmeticData::CosmeticData(CosmeticData&&) = default;
CosmeticData& CosmeticData::operator=(CosmeticData&&) = default;
CosmeticData::~CosmeticData() = default;

MyFilters::MyFilters() = default;
MyFilters::MyFilters(MyFilters&&) = default;
MyFilters& MyFilters::operator=(MyFilters&&) = default;
MyFilters::~MyFilters() = default;

bool IsBlockerVersion(std::string_view version) {
  if (version.size() != 16) {
    return false;
  }
  for (char c : version) {
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
      return false;
    }
  }
  return true;
}

std::optional<BlockerRules> ParseBlockerRules(std::string_view json) {
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!dict) {
    return std::nullopt;
  }
  const std::string* version = dict->FindString("version");
  base::ListValue* rules = dict->FindList("rules");
  if (!version || !IsBlockerVersion(*version) || !rules) {
    return std::nullopt;
  }
  BlockerRules out;
  out.version = *version;
  std::set<int> ids;
  for (base::Value& rule : *rules) {
    base::DictValue* d = rule.GetIfDict();
    const std::optional<int> id = d ? d->FindInt("id") : std::nullopt;
    if (!id || *id < 1 || *id > kMaxBlockerRules || !ids.insert(*id).second ||
        !d->FindDict("action") || !d->FindDict("condition")) {
      ++out.skipped;
      continue;
    }
    out.rules.Append(std::move(rule));
  }
  const base::DictValue* lists = dict->FindDict("lists");
  if (!lists) {
    // Resources without the lists' ranges: every rule belongs to both, so only both off drops them.
    out.ads = out.trackers = {{1, kMaxBlockerRules}};
    return out;
  }
  out.ads = ReadRanges(lists->FindList("ads"));
  out.trackers = ReadRanges(lists->FindList("trackers"));
  return out;
}

std::string InstalledRulesVersion(std::string_view version,
                                  const BlockerSwitches& switches) {
  return base::StrCat({version, switches.ads ? "" : "-noads",
                       switches.trackers ? "" : "-notrackers"});
}

base::ListValue RulesFor(const BlockerRules& rules,
                         const BlockerSwitches& switches) {
  base::ListValue out;
  for (const base::Value& rule : rules.rules) {
    const int id = rule.GetDict().FindInt("id").value_or(0);
    if ((switches.ads && InRanges(rules.ads, id)) ||
        (switches.trackers && InRanges(rules.trackers, id))) {
      out.Append(rule.Clone());
    }
  }
  return out;
}

base::ListValue AddedRules(const base::ListValue& added,
                           const BlockerRules& built_in) {
  int id = 0;
  for (const base::Value& rule : built_in.rules) {
    id = std::max(id, rule.GetDict().FindInt("id").value_or(0));
  }
  base::ListValue out;
  for (const base::Value& rule : added) {
    if (++id > kMaxBlockerRules) {
      break;
    }
    out.Append(rule.GetDict().Clone().Set("id", id));
  }
  return out;
}

std::optional<CosmeticData> ParseCosmeticData(std::string_view json) {
  std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!dict) {
    return std::nullopt;
  }
  const std::string* version = dict->FindString("version");
  if (!version || !IsBlockerVersion(*version)) {
    return std::nullopt;
  }
  CosmeticData out = ReadCosmeticData(*dict);
  out.version = *version;
  return out;
}

CosmeticData ReadCosmeticData(const base::DictValue& dict) {
  CosmeticData out;
  auto selectors = [](const base::Value& list) {
    std::vector<std::string> kept;
    if (!list.is_list()) {
      return kept;
    }
    for (const base::Value& s : list.GetList()) {
      if (s.is_string() && IsSafeSelector(s.GetString())) {
        kept.push_back(s.GetString());
      }
    }
    return kept;
  };
  if (const base::Value* generic = dict.Find("generic")) {
    out.generic = selectors(*generic);
  }
  if (const base::DictValue* domains = dict.FindDict("domains")) {
    for (const auto [host, list] : *domains) {
      if (IsHost(host)) {
        std::vector<std::string> kept = selectors(list);
        if (!kept.empty()) {
          out.domains.emplace(host, std::move(kept));
        }
      }
    }
  }
  if (const base::DictValue* exceptions = dict.FindDict("exceptions")) {
    for (const auto [host, list] : *exceptions) {
      if (IsHost(host)) {
        std::vector<std::string> kept = selectors(list);
        out.exceptions.emplace(host, std::set<std::string>(kept.begin(),
                                                           kept.end()));
      }
    }
  }
  if (const base::ListValue* hide = dict.FindList("genericHide")) {
    for (const base::Value& host : *hide) {
      if (host.is_string() && IsHost(host.GetString())) {
        out.generic_hide.insert(host.GetString());
      }
    }
  }
  BuildGenericCss(out);
  return out;
}

void BuildGenericCss(CosmeticData& data) {
  data.generic_css.clear();
  for (const std::string& selector : data.generic) {
    AppendRule(data.generic_css, selector);
  }
}

std::string CosmeticCssFor(const CosmeticData& data,
                           std::string_view host,
                           const CosmeticData* mine) {
  std::vector<const CosmeticData*> sources = {&data};
  if (mine) {
    sources.push_back(mine);
  }
  return CosmeticCssFor(sources, host);
}

std::string CosmeticCssFor(const std::vector<const CosmeticData*>& sources,
                           std::string_view host) {
  const std::vector<std::string_view> domains = DomainsOf(host);
  bool generic = true;
  std::set<std::string_view> excepted;
  for (const CosmeticData* source : sources) {
    for (std::string_view domain : domains) {
      if (source->generic_hide.contains(domain)) {
        generic = false;
      }
      if (auto it = source->exceptions.find(domain);
          it != source->exceptions.end()) {
        excepted.insert(it->second.begin(), it->second.end());
      }
    }
  }
  std::string css;
  for (const CosmeticData* source : sources) {
    if (generic && excepted.empty()) {
      css += source->generic_css;
    } else if (generic) {
      for (const std::string& selector : source->generic) {
        if (!excepted.contains(selector)) {
          AppendRule(css, selector);
        }
      }
    }
    for (std::string_view domain : domains) {
      auto it = source->domains.find(domain);
      if (it == source->domains.end()) {
        continue;
      }
      for (const std::string& selector : it->second) {
        if (!excepted.contains(selector)) {
          AppendRule(css, selector);
        }
      }
    }
  }
  return css;
}

base::ListValue ExceptionSessionRules(const std::set<std::string>& sites) {
  base::ListValue rules;
  int id = kExceptionRuleId;
  for (const std::string& site : sites) {
    if (!IsSiteKey(site)) {
      continue;
    }
    if (id >= kExceptionRuleId + kMaxExceptionRules) {
      break;
    }
    // The URL's host is the site, with or without one www., then a port, the path or the end. RE2 syntax; every
    // character that is not a letter or digit is escaped, so dots and an IPv6 literal's brackets match only
    // themselves.
    std::string host;
    for (const char c : site) {
      if (!base::IsAsciiAlphaNumeric(c)) {
        host.push_back('\\');
      }
      host.push_back(c);
    }
    rules.Append(base::DictValue()
                     .Set("id", id++)
                     .Set("priority", kExceptionRulePriority)
                     .Set("action", base::DictValue().Set("type",
                                                          "allowAllRequests"))
                     .Set("condition",
                          base::DictValue()
                              .Set("regexFilter",
                                   base::StrCat({"^https?://(www\\.)?", host,
                                                 "(:[0-9]+)?([/?#]|$)"}))
                              .Set("resourceTypes",
                                   base::ListValue().Append("main_frame"))));
  }
  return rules;
}

base::ListValue AllowAllSessionRule() {
  // No condition: every request of every type but a top-level page, which no rule blocks.
  return base::ListValue().Append(
      base::DictValue()
          .Set("id", kAllowAllRuleId)
          .Set("priority", kExceptionRulePriority)
          .Set("action", base::DictValue().Set("type", "allow"))
          .Set("condition", base::DictValue()));
}

MyFilters ReadMyFilters(const base::Value& setting) {
  MyFilters out;
  const base::DictValue* dict = setting.GetIfDict();
  if (!dict) {
    return out;
  }
  if (const base::DictValue* cosmetic = dict->FindDict("cosmetic")) {
    out.cosmetic = ReadCosmeticData(*cosmetic);
  }
  const base::ListValue* rules = dict->FindList("rules");
  if (!rules) {
    return out;
  }
  for (const base::Value& value : *rules) {
    if (out.rules.size() >= static_cast<size_t>(kMaxMyRules)) {
      break;
    }
    const base::DictValue* rule = value.GetIfDict();
    const std::string* type =
        rule ? rule->FindStringByDottedPath("action.type") : nullptr;
    const base::DictValue* given = rule ? rule->FindDict("condition") : nullptr;
    if (!type || !given) {
      continue;
    }
    const bool block = *type == "block";
    if (!block && *type != "allow" && *type != "allowAllRequests") {
      continue;
    }
    base::DictValue condition;
    for (const char* key :
         {"urlFilter", "isUrlFilterCaseSensitive", "requestDomains",
          "initiatorDomains", "excludedInitiatorDomains", "domainType",
          "resourceTypes", "excludedResourceTypes"}) {
      if (const base::Value* part = given->Find(key)) {
        condition.Set(key, part->Clone());
      }
    }
    const base::ListValue* types = condition.FindList("resourceTypes");
    if ((!condition.FindString("urlFilter") &&
         !condition.FindList("requestDomains")) ||
        (block && types && types->contains("main_frame"))) {
      continue;
    }
    out.rules.Append(
        base::DictValue()
            .Set("id", kMyRuleId + static_cast<int>(out.rules.size()))
            .Set("priority", block ? kMyBlockPriority : kMyAllowPriority)
            .Set("action", base::DictValue().Set("type", *type))
            .Set("condition", std::move(condition)));
  }
  return out;
}

}  // namespace clu
