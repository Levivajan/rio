// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/model/clu_containers.h"

#include <algorithm>
#include <optional>
#include <utility>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/uuid.h"
#include "base/values.h"
#include "clu/browser/model/clu_tab_node.h"
#include "clu/browser/model/clu_tab_rules.h"
#include "clu/browser/ui/webui/bridge/validation.h"
#include "url/gurl.h"
#include "url/url_constants.h"

namespace clu {

namespace {

std::string CleanContainerName(std::string_view raw) {
  std::string name;
  base::TruncateUTF8ToByteSize(CleanName(raw), kMaxContainerName * 4, &name);
  return name;
}

// `host` is `rule` or a subdomain of it.
bool Covers(std::string_view rule, std::string_view host) {
  return host == rule ||
         (host.size() > rule.size() && host.ends_with(rule) &&
          host[host.size() - rule.size() - 1] == '.');
}

std::string HostOf(const GURL& url) {
  std::string host = base::ToLowerASCII(url.host());
  if (host.ends_with('.')) {
    host.pop_back();
  }
  return host;
}

std::string TextOf(const base::DictValue& dict, std::string_view key) {
  const std::string* text = dict.FindString(key);
  return text ? *text : std::string();
}

}  // namespace

CluContainers::CluContainers() = default;
CluContainers::CluContainers(const CluContainers&) = default;
CluContainers& CluContainers::operator=(const CluContainers&) = default;
CluContainers::CluContainers(CluContainers&&) = default;
CluContainers& CluContainers::operator=(CluContainers&&) = default;
CluContainers::~CluContainers() = default;

// static
CluContainers CluContainers::FromJson(std::string_view json) {
  CluContainers out;
  const std::optional<base::DictValue> dict =
      base::JSONReader::ReadDict(json, base::JSON_PARSE_RFC);
  if (!dict) {
    return out;
  }
  if (const base::ListValue* list = dict->FindList("list")) {
    for (const base::Value& entry : *list) {
      const base::DictValue* item = entry.GetIfDict();
      if (!item || out.list_.size() >= kMaxContainers) {
        continue;
      }
      Container container;
      container.id = TextOf(*item, "id");
      container.name = CleanContainerName(TextOf(*item, "name"));
      container.color = TextOf(*item, "color");
      if (!IsUuidV4(container.id) || out.Find(container.id)) {
        continue;
      }
      // Its cookies are on disk, so a container never goes for a bad name or color.
      if (container.name.empty()) {
        container.name = "Container";
      }
      if (!IsGroupColor(container.color)) {
        container.color = "grey";
      }
      out.list_.push_back(std::move(container));
    }
  }
  if (const base::ListValue* sites = dict->FindList("sites")) {
    for (const base::Value& entry : *sites) {
      if (const base::DictValue* item = entry.GetIfDict()) {
        const std::string id = TextOf(*item, "container");
        if (!id.empty()) {
          out.SetSite(TextOf(*item, "host"), id);
        }
      }
    }
  }
  if (const base::DictValue* spaces = dict->FindDict("spaces")) {
    for (const auto [space_id, value] : *spaces) {
      if (value.is_string() && !value.GetString().empty()) {
        out.SetSpaceDefault(space_id, value.GetString());
      }
    }
  }
  if (const base::ListValue* removed = dict->FindList("removed")) {
    for (const base::Value& entry : *removed) {
      if (entry.is_string() && IsUuidV4(entry.GetString()) &&
          !out.Find(entry.GetString()) &&
          !std::ranges::contains(out.removed_, entry.GetString())) {
        out.removed_.push_back(entry.GetString());
      }
    }
  }
  return out;
}

std::string CluContainers::ToJson() const {
  base::ListValue list;
  for (const Container& container : list_) {
    list.Append(base::DictValue()
                    .Set("id", container.id)
                    .Set("name", container.name)
                    .Set("color", container.color));
  }
  base::ListValue sites;
  for (const ContainerSite& site : sites_) {
    sites.Append(base::DictValue()
                     .Set("host", site.host)
                     .Set("container", site.container_id));
  }
  base::DictValue spaces;
  for (const auto& [space_id, container_id] : spaces_) {
    spaces.Set(space_id, container_id);
  }
  base::ListValue removed;
  for (const std::string& id : removed_) {
    removed.Append(id);
  }
  return base::WriteJson(base::DictValue()
                             .Set("list", std::move(list))
                             .Set("sites", std::move(sites))
                             .Set("spaces", std::move(spaces))
                             .Set("removed", std::move(removed)))
      .value_or("{}");
}

const Container* CluContainers::Find(std::string_view id) const {
  const auto it = std::ranges::find(list_, id, &Container::id);
  return it == list_.end() ? nullptr : &*it;
}

std::string CluContainers::Known(std::string_view id) const {
  return Find(id) ? std::string(id) : std::string();
}

std::string CluContainers::SpaceDefault(std::string_view space_id) const {
  const auto it = spaces_.find(space_id);
  return it == spaces_.end() ? std::string() : it->second;
}

std::string CluContainers::FreeName(std::string_view name) const {
  const std::string clean = CleanContainerName(name);
  if (clean.empty()) {
    return clean;
  }
  std::string free = clean;
  for (size_t n = 2; std::ranges::contains(list_, free, &Container::name); ++n) {
    // Room for the number at the end of a name that fills the cap.
    const std::string end = base::StrCat({" ", base::NumberToString(n)});
    std::string start;
    base::TruncateUTF8ToByteSize(clean, kMaxContainerName - end.size(), &start);
    free = CleanContainerName(base::StrCat({start, end}));
  }
  return free;
}

std::string CluContainers::Create(std::string_view name,
                                  std::string_view color) {
  Container container;
  container.name = CleanContainerName(name);
  if (container.name.empty() || list_.size() >= kMaxContainers) {
    return std::string();
  }
  container.color = std::string(color);
  if (!IsGroupColor(color)) {
    container.color = "blue";
    for (std::string_view candidate : kGroupColors) {
      if (candidate != "grey" &&
          !std::ranges::contains(list_, candidate, &Container::color)) {
        container.color = std::string(candidate);
        break;
      }
    }
  }
  container.id = base::Uuid::GenerateRandomV4().AsLowercaseString();
  list_.push_back(container);
  return container.id;
}

bool CluContainers::Update(std::string_view id,
                           std::string_view name,
                           std::string_view color) {
  const auto it = std::ranges::find(list_, id, &Container::id);
  if (it == list_.end()) {
    return false;
  }
  if (const std::string clean = CleanContainerName(name); !clean.empty()) {
    it->name = clean;
  }
  if (IsGroupColor(color)) {
    it->color = std::string(color);
  }
  return true;
}

bool CluContainers::Remove(std::string_view id) {
  if (!Find(id)) {
    return false;
  }
  const std::string gone(id);
  std::erase_if(list_, [&](const Container& c) { return c.id == gone; });
  std::erase_if(sites_, [&](const ContainerSite& s) {
    return s.container_id == gone;
  });
  std::erase_if(spaces_, [&](const auto& entry) { return entry.second == gone; });
  removed_.push_back(gone);
  return true;
}

void CluContainers::ForgetRemoved(std::string_view id) {
  std::erase(removed_, id);
}

bool CluContainers::SetSite(std::string_view site,
                            std::string_view container_id) {
  const std::string host = NormalizeContainerHost(site);
  if (host.empty()) {
    return false;
  }
  const auto it = std::ranges::find(sites_, host, &ContainerSite::host);
  if (container_id.empty()) {
    if (it != sites_.end()) {
      sites_.erase(it);
    }
    return true;
  }
  if (!Find(container_id)) {
    return false;
  }
  if (it != sites_.end()) {
    it->container_id = std::string(container_id);
    return true;
  }
  if (sites_.size() >= kMaxContainerSites) {
    return false;
  }
  sites_.push_back({.host = host, .container_id = std::string(container_id)});
  return true;
}

bool CluContainers::SetSpaceDefault(std::string_view space_id,
                                    std::string_view container_id) {
  if (container_id.empty()) {
    if (const auto it = spaces_.find(space_id); it != spaces_.end()) {
      spaces_.erase(it);
    }
    return true;
  }
  if (!IsUuidV4(space_id) || !Find(container_id)) {
    return false;
  }
  spaces_.insert_or_assign(std::string(space_id), std::string(container_id));
  return true;
}

bool CluContainers::KeepSpaces(const std::vector<std::string>& space_ids) {
  return std::erase_if(spaces_, [&](const auto& entry) {
           return !std::ranges::contains(space_ids, entry.first);
         }) > 0;
}

const ContainerSite* CluContainers::RuleFor(const GURL& url) const {
  if (!url.SchemeIsHTTPOrHTTPS()) {
    return nullptr;
  }
  const std::string host = HostOf(url);
  const ContainerSite* best = nullptr;
  for (const ContainerSite& site : sites_) {
    if (Covers(site.host, host) &&
        (!best || site.host.size() > best->host.size())) {
      best = &site;
    }
  }
  return best;
}

std::string CluContainers::ForNewTab(const GURL& url,
                                     std::string_view space_id) const {
  if (const ContainerSite* rule = RuleFor(url)) {
    return rule->container_id;
  }
  return SpaceDefault(space_id);
}

std::string CluContainers::ForNavigation(const std::string& current,
                                         const GURL& from,
                                         const GURL& to) const {
  const ContainerSite* rule = RuleFor(to);
  if (rule &&
      !(from.SchemeIsHTTPOrHTTPS() && Covers(rule->host, HostOf(from)))) {
    return rule->container_id;
  }
  return Known(current);
}

bool UsesContainer(const GURL& url) {
  return url.is_empty() || url.SchemeIsHTTPOrHTTPS() || url.IsAboutBlank() ||
         url.IsAboutSrcdoc() || url.SchemeIsBlob() ||
         url.SchemeIs(url::kDataScheme);
}

std::string NormalizeContainerHost(std::string_view text) {
  const std::string value =
      base::ToLowerASCII(base::TrimWhitespaceASCII(text, base::TRIM_ALL));
  if (value.empty() || value.size() > 253 + 16 ||
      std::ranges::any_of(value, [](char c) {
        return c == '@' || base::IsAsciiWhitespace(c);
      })) {
    return std::string();
  }
  const bool full =
      value.starts_with("https://") || value.starts_with("http://");
  const GURL url(full ? value : base::StrCat({"https://", value}));
  if (!url.is_valid() || !url.SchemeIsHTTPOrHTTPS()) {
    return std::string();
  }
  std::string host = HostOf(url);
  if (host.starts_with("www.")) {
    host = host.substr(4);
  }
  if (host.empty() || host.size() > 253 || host.starts_with('[')) {
    return std::string();
  }
  return host == "localhost" || host.find('.') != std::string::npos
             ? host
             : std::string();
}

}  // namespace clu
