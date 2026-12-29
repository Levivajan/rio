// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/site/clu_filter_compiler.h"

#include <algorithm>
#include <array>
#include <map>
#include <optional>
#include <set>
#include <utility>

#include "base/containers/fixed_flat_map.h"
#include "base/json/json_writer.h"
#include "base/strings/strcat.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "clu/browser/site/clu_tweak_rules.h"
#include "net/base/url_util.h"
#include "url/gurl.h"

namespace clu {

namespace {

constexpr size_t kMaxSelector = 1024;
constexpr size_t kMaxUrlFilter = 1024;
constexpr int kBlockPriority = 1;
constexpr int kAllowPriority = 2;

// Filter options to resource types. main_frame is never blocked: a page always loads.
constexpr auto kTypes =
    base::MakeFixedFlatMap<std::string_view, std::string_view>({
        {"script", "script"},
        {"image", "image"},
        {"stylesheet", "stylesheet"},
        {"css", "stylesheet"},
        {"object", "object"},
        {"xmlhttprequest", "xmlhttprequest"},
        {"xhr", "xmlhttprequest"},
        {"subdocument", "sub_frame"},
        {"frame", "sub_frame"},
        {"ping", "ping"},
        {"beacon", "ping"},
        {"media", "media"},
        {"font", "font"},
        {"websocket", "websocket"},
        {"other", "other"},
    });

// Extended CSS the browser cannot run as plain CSS.
constexpr std::array<std::string_view, 14> kProcedural = {
    ":-abp-",        ":has-text(",         ":contains(",     ":matches-css",
    ":xpath(",       ":upward(",           ":remove(",       ":style(",
    ":watch-attr(",  ":min-text-length(",  ":matches-path(", ":others(",
    ":if(",          ":if-not("};

bool IsHostName(std::string_view host) {
  if (host.empty() || host.size() > 253 || host.front() == '-') {
    return false;
  }
  for (std::string_view label :
       base::SplitStringPiece(host, ".", base::KEEP_WHITESPACE,
                              base::SPLIT_WANT_ALL)) {
    if (label.empty() || label.size() > 63 ||
        !std::ranges::all_of(label, [](char c) {
          return base::IsAsciiLower(c) || base::IsAsciiDigit(c) || c == '-';
        })) {
      return false;
    }
  }
  return true;
}

bool IsUsableSelector(std::string_view s) {
  return s.size() <= kMaxSelector && IsSafeSelector(s) &&
         s.find('\\') == std::string_view::npos && s.front() != '+' &&
         s.front() != ':' &&
         std::ranges::none_of(kProcedural, [s](std::string_view p) {
           return s.find(p) != std::string_view::npos;
         });
}

struct Domains {
  std::vector<std::string> include;
  std::vector<std::string> exclude;
};

// Null for a part that is no host: entity filters (example.*) and regex domains have no form here.
std::optional<Domains> SplitDomains(std::string_view list) {
  Domains out;
  for (std::string_view part :
       base::SplitStringPiece(list, "|,", base::TRIM_WHITESPACE,
                              base::SPLIT_WANT_NONEMPTY)) {
    const bool negative = part.front() == '~';
    std::string host = base::ToLowerASCII(negative ? part.substr(1) : part);
    if (!IsHostName(host)) {
      return std::nullopt;
    }
    (negative ? out.exclude : out.include).push_back(std::move(host));
  }
  return out;
}

base::ListValue ToList(const std::vector<std::string>& values) {
  base::ListValue list;
  for (const std::string& value : values) {
    list.Append(value);
  }
  return list;
}

void AddOnce(std::vector<std::string>& list, std::string_view value) {
  if (!std::ranges::contains(list, value)) {
    list.emplace_back(value);
  }
}

struct Network {
  bool allow = false;
  bool generic_hide = false;
  // The host of a filter that names only one.
  std::string host;
  std::optional<bool> third_party;
  // Only the host and the party decide: such blocks share rules.
  bool plain_host = false;
  base::DictValue rule;
};

// `||host` or `||host^`: the host, else empty.
std::string OnlyHost(std::string_view text) {
  if (!text.starts_with("||")) {
    return std::string();
  }
  text.remove_prefix(2);
  if (text.ends_with('^')) {
    text.remove_suffix(1);
  }
  std::string host = base::ToLowerASCII(text);
  return IsHostName(host) ? host : std::string();
}

std::optional<Network> ParseNetwork(std::string_view text) {
  Network out;
  out.allow = text.starts_with("@@");
  if (out.allow) {
    text.remove_prefix(2);
  }
  std::vector<std::string> options;
  // A `$` is part of the pattern when nothing like an option follows.
  if (const size_t dollar = text.rfind('$');
      dollar != std::string_view::npos && dollar + 1 < text.size() &&
      std::ranges::all_of(text.substr(dollar + 1), [](char c) {
        return base::IsAsciiAlphaNumeric(c) ||
               std::string_view("_~,=|.*-").find(c) != std::string_view::npos;
      })) {
    options = base::SplitString(base::ToLowerASCII(text.substr(dollar + 1)),
                                ",", base::TRIM_WHITESPACE,
                                base::SPLIT_WANT_NONEMPTY);
    text = text.substr(0, dollar);
  }
  if (text.size() > 1 && text.front() == '/' && text.back() == '/') {
    return std::nullopt;  // A regular expression.
  }
  if (text.empty() || text == "*" || text == "|" || text == "||" ||
      text.starts_with("||*") || text.size() > kMaxUrlFilter ||
      !std::ranges::all_of(
          text, [](char c) { return c > ' ' && c < 0x7f && c != '$'; })) {
    return std::nullopt;
  }

  std::vector<std::string> types;
  std::vector<std::string> not_types;
  bool case_sensitive = false;
  bool document = false;
  Domains domains;
  for (std::string_view option : options) {
    const bool negative = option.starts_with('~');
    const std::string_view name = negative ? option.substr(1) : option;
    if (name == "third-party" || name == "3p") {
      out.third_party = !negative;
    } else if (name == "first-party" || name == "1p") {
      out.third_party = negative;
    } else if (name == "match-case") {
      case_sensitive = true;
    } else if (name == "important") {
      continue;
    } else if (name.starts_with("domain=")) {
      std::optional<Domains> split = SplitDomains(name.substr(7));
      if (!split) {
        return std::nullopt;
      }
      domains = *std::move(split);
    } else if (name == "document" || name == "doc") {
      if (!out.allow) {
        return std::nullopt;
      }
      document = true;
    } else if (name == "elemhide" || name == "ehide" || name == "generichide" ||
               name == "ghide") {
      if (!out.allow) {
        return std::nullopt;
      }
      out.generic_hide = true;
    } else if (const auto type = kTypes.find(name); type != kTypes.end()) {
      AddOnce(negative ? not_types : types, type->second);
    } else {
      return std::nullopt;
    }
  }

  out.host = OnlyHost(text);
  if (out.generic_hide) {
    if (out.host.empty() || document) {
      return std::nullopt;
    }
    return out;
  }

  base::DictValue condition;
  if (document) {
    condition.Set("resourceTypes",
                  base::ListValue().Append("main_frame").Append("sub_frame"));
  } else if (!types.empty()) {
    condition.Set("resourceTypes", ToList(types));
  } else if (!not_types.empty()) {
    AddOnce(not_types, "main_frame");
    condition.Set("excludedResourceTypes", ToList(not_types));
  }
  if (!domains.include.empty()) {
    condition.Set("initiatorDomains", ToList(domains.include));
  }
  if (!domains.exclude.empty()) {
    condition.Set("excludedInitiatorDomains", ToList(domains.exclude));
  }
  out.plain_host = !out.allow && !out.host.empty() && condition.empty();
  if (out.third_party) {
    condition.Set("domainType", *out.third_party ? "thirdParty" : "firstParty");
  }
  // A url filter speaks the lists' anchors (||, |), separator (^) and wildcard (*) as they are.
  if (!out.host.empty() && !document) {
    condition.Set("requestDomains", base::ListValue().Append(out.host));
  } else {
    condition.Set("urlFilter", text);
    if (case_sensitive) {
      condition.Set("isUrlFilterCaseSensitive", true);
    }
  }
  out.rule =
      base::DictValue()
          .Set("priority", out.allow ? kAllowPriority : kBlockPriority)
          .Set("action", base::DictValue().Set("type", document ? "allowAllRequests"
                                                       : out.allow ? "allow"
                                                                   : "block"))
          .Set("condition", std::move(condition));
  return out;
}

// Whether a line hides elements rather than blocks requests: ##, #@#, and the extended forms (#?#, #$#, #%#).
bool IsCosmetic(std::string_view line, bool* extended) {
  *extended = false;
  if (line.starts_with("@@") || line.starts_with('/')) {
    return false;
  }
  for (size_t i = line.find('#'); i != std::string_view::npos;
       i = line.find('#', i + 1)) {
    std::string_view rest = line.substr(i + 1);
    if (rest.starts_with('@')) {
      rest.remove_prefix(1);
    }
    if (rest.starts_with('#')) {
      return true;
    }
    if (rest.size() > 1 && rest[1] == '#' &&
        (rest[0] == '?' || rest[0] == '$' || rest[0] == '%')) {
      *extended = true;
      return true;
    }
  }
  return false;
}

// What the lines add up to, before the rules are put in order.
struct Builder {
  std::set<std::string> hosts;
  std::set<std::string> third_party_hosts;
  // Every other rule once, in the order they came.
  std::set<std::string> seen;
  std::vector<base::DictValue> allows;
  std::vector<base::DictValue> blocks;
  std::set<std::string> generic_seen;
  std::set<std::string> generic_unhide;
  std::map<std::string, std::set<std::string>> hidden;
  CosmeticData cosmetic;

  void Hide(const std::string& host, const std::string& selector) {
    if (hidden[host].insert(selector).second) {
      cosmetic.domains[host].push_back(selector);
    }
  }

  bool AddCosmetic(std::string_view line) {
    const size_t hash = line.find('#');
    const std::string_view list = line.substr(0, hash);
    std::string_view rest = line.substr(hash);
    const bool unhide = rest.starts_with("#@#");
    if (!unhide && !rest.starts_with("##")) {
      return false;
    }
    rest.remove_prefix(unhide ? 3 : 2);
    const std::string selector(
        base::TrimWhitespaceASCII(rest, base::TRIM_ALL));
    const std::optional<Domains> domains = SplitDomains(list);
    if (selector.starts_with("+js(") || !IsUsableSelector(selector) ||
        !domains) {
      return false;
    }
    if (unhide) {
      if (domains->include.empty()) {
        generic_unhide.insert(selector);
      }
      for (const std::string& host : domains->include) {
        cosmetic.exceptions[host].insert(selector);
      }
      return true;
    }
    if (domains->include.empty() && generic_seen.insert(selector).second) {
      cosmetic.generic.push_back(selector);
    }
    // `a.com,~b.a.com##x`: hidden on a.com, kept on b.a.com.
    for (const std::string& host : domains->include) {
      Hide(host, selector);
    }
    for (const std::string& host : domains->exclude) {
      cosmetic.exceptions[host].insert(selector);
    }
    return true;
  }

  bool AddNetwork(std::string_view line) {
    std::optional<Network> filter = ParseNetwork(line);
    if (!filter) {
      return false;
    }
    if (filter->generic_hide) {
      cosmetic.generic_hide.insert(filter->host);
      return true;
    }
    if (filter->plain_host && filter->third_party.value_or(true)) {
      (filter->third_party ? third_party_hosts : hosts).insert(filter->host);
      return true;
    }
    if (seen.insert(base::WriteJson(filter->rule).value_or("")).second) {
      (filter->allow ? allows : blocks).push_back(std::move(filter->rule));
    }
    return true;
  }
};

void AppendHosts(const std::set<std::string>& hosts,
                 const std::set<std::string>* without,
                 base::ListValue& rules) {
  base::ListValue domains;
  auto flush = [&] {
    if (domains.empty()) {
      return;
    }
    base::DictValue condition;
    condition.Set("requestDomains", std::exchange(domains, base::ListValue()));
    if (without) {
      condition.Set("domainType", "thirdParty");
    }
    rules.Append(base::DictValue()
                     .Set("priority", kBlockPriority)
                     .Set("action", base::DictValue().Set("type", "block"))
                     .Set("condition", std::move(condition)));
  };
  for (const std::string& host : hosts) {
    if (without && without->contains(host)) {
      continue;
    }
    domains.Append(host);
    if (domains.size() == kFilterDomainsPerRule) {
      flush();
    }
  }
  flush();
}

// A line as a filter: a host on its own, or a hosts file's line, blocks that host. Empty for a comment or a header.
std::string AsFilter(std::string_view raw) {
  const std::string_view line = base::TrimWhitespaceASCII(raw, base::TRIM_ALL);
  if (line.empty() || line.front() == '!' || line.front() == '[' ||
      line == "#" || line.starts_with("# ") || line.starts_with("#\t")) {
    return std::string();
  }
  std::string_view name = line;
  for (std::string_view address : {"0.0.0.0", "127.0.0.1", "::1", "::"}) {
    if (line.starts_with(address) && line.size() > address.size() &&
        base::IsAsciiWhitespace(line[address.size()])) {
      name = base::TrimWhitespaceASCII(line.substr(address.size()),
                                       base::TRIM_ALL);
      break;
    }
  }
  const std::string host = base::ToLowerASCII(name);
  if (host.find('.') != std::string::npos && IsHostName(host)) {
    // 0.0.0.0 0.0.0.0 heads most hosts files.
    return host == "0.0.0.0" ? std::string() : base::StrCat({"||", host, "^"});
  }
  return std::string(line);
}

}  // namespace

CompiledFilters::CompiledFilters() = default;
CompiledFilters::CompiledFilters(CompiledFilters&&) = default;
CompiledFilters& CompiledFilters::operator=(CompiledFilters&&) = default;
CompiledFilters::~CompiledFilters() = default;

CompiledFilters CompileFilterLists(const std::vector<std::string>& lists) {
  CompiledFilters out;
  Builder builder;
  for (const std::string& text : lists) {
    int used = 0;
    for (std::string_view raw :
         base::SplitStringPiece(text, "\r\n", base::TRIM_WHITESPACE,
                                base::SPLIT_WANT_NONEMPTY)) {
      const std::string line = AsFilter(raw);
      if (line.empty()) {
        continue;
      }
      bool extended = false;
      const bool cosmetic = IsCosmetic(line, &extended);
      if (!extended && (cosmetic ? builder.AddCosmetic(line)
                                 : builder.AddNetwork(line))) {
        ++used;
      }
    }
    out.used.push_back(used);
  }

  auto append = [&out](std::vector<base::DictValue>& rules) {
    for (base::DictValue& rule : rules) {
      out.rules.Append(std::move(rule));
    }
  };
  append(builder.allows);
  AppendHosts(builder.hosts, nullptr, out.rules);
  // A host blocked for every party needs no third-party rule.
  AppendHosts(builder.third_party_hosts, &builder.hosts, out.rules);
  append(builder.blocks);

  out.cosmetic = std::move(builder.cosmetic);
  std::vector<std::string>& generic = out.cosmetic.generic;
  std::erase_if(generic, [&builder](const std::string& selector) {
    return builder.generic_unhide.contains(selector);
  });
  if (generic.size() > kMaxGenericSelectors) {
    generic.resize(kMaxGenericSelectors);
  }
  BuildGenericCss(out.cosmetic);
  return out;
}

bool IsFilterListUrl(std::string_view url) {
  const GURL parsed(url);
  return url.size() <= 2048 && parsed.is_valid() && !parsed.has_username() &&
         !parsed.has_password() &&
         (parsed.SchemeIs("https") ||
          (parsed.SchemeIs("http") && net::IsLocalhost(parsed)));
}

std::vector<FilterListEntry> ReadFilterLists(const base::Value& setting) {
  std::vector<FilterListEntry> out;
  if (!setting.is_list()) {
    return out;
  }
  for (const base::Value& value : setting.GetList()) {
    const base::DictValue* dict = value.GetIfDict();
    const std::string* url = dict ? dict->FindString("url") : nullptr;
    const std::string* name = dict ? dict->FindString("name") : nullptr;
    if (!url || !name || !IsFilterListUrl(*url) ||
        std::ranges::contains(out, *url, &FilterListEntry::url)) {
      continue;
    }
    out.push_back({*url, *name, dict->FindBool("on").value_or(true)});
    if (out.size() == kMaxFilterLists) {
      break;
    }
  }
  return out;
}

}  // namespace clu
