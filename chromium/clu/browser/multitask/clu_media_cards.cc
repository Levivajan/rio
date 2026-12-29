// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/multitask/clu_media_cards.h"

#include <algorithm>
#include <functional>
#include <utility>

namespace clu {

CluMediaCards::CluMediaCards() = default;
CluMediaCards::~CluMediaCards() = default;

CluMediaCards::Media& CluMediaCards::Entry(const std::string& tab_id) {
  return media_[tab_id];
}

void CluMediaCards::SetShown(const std::vector<std::string>& tab_ids) {
  shown_.clear();
  for (const std::string& id : tab_ids) {
    shown_.insert(id);
    // Seen paused: the card lets go of it.
    if (const auto it = media_.find(id); it != media_.end()) {
      it->second.held = false;
    }
  }
}

void CluMediaCards::Started(const std::string& tab_id) {
  Media& m = Entry(tab_id);
  if (!m.held) {
    m.heard = m.audible_now;
  }
  m.started = ++next_start_;
  m.playing = true;
  m.held = false;
  m.toggled_paused = false;
  m.dismissed = false;
}

void CluMediaCards::Paused(const std::string& tab_id) {
  const auto it = media_.find(tab_id);
  if (it == media_.end()) {
    return;
  }
  it->second.playing = false;
  if (!it->second.held) {
    it->second.heard = false;
  }
}

void CluMediaCards::Audible(const std::string& tab_id, bool audible) {
  Media& m = Entry(tab_id);
  m.audible_now = audible;
  if (audible && m.playing) {
    m.heard = true;
  }
}

void CluMediaCards::Reset(const std::string& tab_id) {
  media_.erase(tab_id);
}

CluMediaCards::ToggleAction CluMediaCards::Toggle(const std::string& tab_id) {
  const auto it = media_.find(tab_id);
  if (it == media_.end() ||
      (!it->second.playing && !it->second.held && !it->second.toggled_paused)) {
    return ToggleAction::kNone;
  }
  if (it->second.playing) {
    // Held first: the stop event arrives after the pause.
    it->second.held = true;
    it->second.toggled_paused = true;
    return ToggleAction::kPause;
  }
  return ToggleAction::kPlay;
}

CluMediaCards::DismissAction CluMediaCards::Dismiss(const std::string& tab_id) {
  const auto it = media_.find(tab_id);
  if (it == media_.end() ||
      (!it->second.playing && !it->second.held && !it->second.toggled_paused)) {
    return DismissAction::kNone;
  }
  it->second.held = false;
  it->second.toggled_paused = false;
  it->second.dismissed = true;
  return it->second.playing ? DismissAction::kPause : DismissAction::kLetGo;
}

std::optional<std::string> CluMediaCards::Card(
    base::FunctionRef<bool(std::string_view)> muted) const {
  const std::vector<std::string> cards = Cards(muted);
  return cards.empty() ? std::nullopt : std::make_optional(cards.front());
}

std::vector<std::string> CluMediaCards::Cards(
    base::FunctionRef<bool(std::string_view)> muted) const {
  std::vector<std::pair<int64_t, std::string>> found;
  for (const auto& [id, m] : media_) {
    if (shown_.contains(id) || m.dismissed) {
      continue;
    }
    if (m.held || (m.playing && (m.heard || muted(id)))) {
      found.emplace_back(m.started, id);
    }
  }
  std::ranges::sort(found, std::greater<>());
  std::vector<std::string> ids;
  for (auto& [started, id] : found) {
    ids.push_back(std::move(id));
  }
  return ids;
}

std::optional<std::string> CluMediaCards::NowPlaying(
    base::FunctionRef<bool(std::string_view)> muted) const {
  std::optional<std::string> playing;
  std::optional<std::string> paused;
  int64_t playing_started = -1;
  int64_t paused_started = -1;
  for (const auto& [id, m] : media_) {
    if (m.dismissed) {
      continue;
    }
    if (m.playing && (m.heard || m.audible_now || muted(id))) {
      if (m.started > playing_started) {
        playing = id;
        playing_started = m.started;
      }
    } else if (!m.playing && m.toggled_paused && m.started > paused_started) {
      paused = id;
      paused_started = m.started;
    }
  }
  return playing ? playing : paused;
}

bool CluMediaCards::IsPlaying(std::string_view tab_id) const {
  const auto it = media_.find(tab_id);
  return it != media_.end() && it->second.playing;
}

}  // namespace clu
