// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_icon_colors.h"

#include <vector>

namespace clu {

namespace {

// favicon2 takes no longer page URL (clu_url_policy.cc), so a longer one shows no icon to take a color from.
constexpr size_t kMaxKeyLength = 2048;

}  // namespace

std::string PageColorKey(const GURL& page_url) {
  if (!page_url.is_valid() || page_url.spec().size() > kMaxKeyLength) {
    return std::string();
  }
  return page_url.GetWithoutRef().spec();
}

IconColorMemo::IconColorMemo(size_t max) : colors_(max), lookups_(max) {}

IconColorMemo::~IconColorMemo() = default;

std::optional<std::string> IconColorMemo::Find(const std::string& key) {
  const auto it = colors_.Get(key);
  return it != colors_.end() ? std::optional<std::string>(it->second)
                             : std::nullopt;
}

bool IconColorMemo::StartLookup(const std::string& key) {
  if (key.empty() || colors_.Peek(key) != colors_.end()) {
    return false;
  }
  if (const auto it = lookups_.Peek(key); it != lookups_.end()) {
    if (it->second != Lookup::kForgotten) {
      return false;
    }
    it->second = Lookup::kRereading;
    return true;
  }
  lookups_.Put(std::string(key), Lookup::kReading);
  return true;
}

bool IconColorMemo::OnLookup(const std::string& key,
                             const std::optional<std::string>& color) {
  if (!color) {
    lookups_.Put(std::string(key), Lookup::kMissed);
    return false;
  }
  const bool evicts = colors_.size() >= colors_.max_size() &&
                     colors_.Peek(key) == colors_.end();
  return Keep(key, *color) && !evicts;
}

bool IconColorMemo::Keep(const std::string& key, const std::string& color) {
  if (key.empty()) {
    return false;
  }
  if (const auto lookup = lookups_.Peek(key); lookup != lookups_.end()) {
    lookups_.Erase(lookup);
  }
  if (const auto it = colors_.Get(key); it != colors_.end()) {
    if (it->second == color) {
      return false;
    }
    it->second = color;
    return true;
  }
  // Past the bound the least recently used color goes, one at a time; its page is read again when asked.
  colors_.Put(std::string(key), std::string(color));
  return true;
}

bool IconColorMemo::Missed(const std::string& key) const {
  const auto it = lookups_.Peek(key);
  return it != lookups_.end() && it->second != Lookup::kReading;
}

std::optional<std::string> IconColorMemo::FindOnOrigin(
    const url::Origin& origin) const {
  for (const auto& [key, color] : colors_) {
    if (url::Origin::Create(GURL(key)).IsSameOriginWith(origin)) {
      return color;
    }
  }
  return std::nullopt;
}

bool IconColorMemo::ForgetMisses(const url::Origin& origin) {
  std::vector<std::string> reading;
  bool forgot = false;
  for (auto& [key, lookup] : lookups_) {
    if (lookup == Lookup::kForgotten ||
        !url::Origin::Create(GURL(key)).IsSameOriginWith(origin)) {
      continue;
    }
    forgot = true;
    if (lookup == Lookup::kReading) {
      // A first read in flight may have missed the icon just stored: it starts again on the next ask.
      reading.push_back(key);
    } else {
      // Still a miss, so an asleep row keeps its origin's color (AsleepColor) until the new read answers (otherwise
      // the ring blinks to the accent and back once per navigation).
      lookup = Lookup::kForgotten;
    }
  }
  for (const std::string& key : reading) {
    if (const auto it = lookups_.Peek(key); it != lookups_.end()) {
      lookups_.Erase(it);
    }
  }
  return forgot;
}

}  // namespace clu
