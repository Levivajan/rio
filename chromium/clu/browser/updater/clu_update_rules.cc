// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/updater/clu_update_rules.h"

#include <algorithm>
#include <utility>

#include "base/base64.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/time/clock.h"
#include "base/version.h"

namespace clu {

namespace {

bool IsVersionChar(char c) {
  return base::IsAsciiAlphaNumeric(c) || c == '.' || c == '+' || c == '-' ||
         c == '_' || c == ' ';
}

constexpr std::string_view kDismissedBuildPrefix = "build ";

// The parts of a build that is digits and dots ("8154.55.1993"), without leading zeros; empty for anything else.
std::vector<std::string_view> BuildParts(std::string_view build) {
  const std::optional<std::string> cleaned = CleanUpdateVersion(build);
  if (!cleaned || *cleaned != build) {
    return {};
  }
  std::vector<std::string_view> parts = base::SplitStringPiece(
      build, ".", base::KEEP_WHITESPACE, base::SPLIT_WANT_ALL);
  for (std::string_view& part : parts) {
    if (part.empty() || !std::ranges::all_of(part, base::IsAsciiDigit<char>)) {
      return {};
    }
    while (part.size() > 1 && part.front() == '0') {
      part.remove_prefix(1);
    }
  }
  return parts;
}

// Compares two parts without leading zeros as numbers of any length.
int CompareParts(std::string_view a, std::string_view b) {
  if (a.size() != b.size()) {
    return a.size() < b.size() ? -1 : 1;
  }
  return a.compare(b) < 0 ? -1 : (a == b ? 0 : 1);
}

std::string Downloading(const std::optional<std::string>& version) {
  return version ? "Downloading Rio " + *version + "…"
                 : std::string("Downloading the update…");
}

}  // namespace

UpdateSnapshot::UpdateSnapshot() = default;
UpdateSnapshot::UpdateSnapshot(const UpdateSnapshot&) = default;
UpdateSnapshot& UpdateSnapshot::operator=(const UpdateSnapshot&) = default;
UpdateSnapshot::~UpdateSnapshot() = default;

bool IsAllowedFeedUrl(const GURL& url) {
  if (!url.is_valid() || url.spec().size() > kMaxFeedUrlLength ||
      url.has_username() || url.has_password() || url.has_ref() ||
      url.host().empty()) {
    return false;
  }
  if (url.SchemeIs("https")) {
    return true;
  }
  // The local update test serves its feed on this Mac only.
  const std::string_view host = url.host();
  return url.SchemeIs("http") &&
         (host == "127.0.0.1" || host == "[::1]" || host == "localhost");
}

base::expected<UpdateConfig, std::string> ParseUpdateConfig(
    std::string_view feed_url,
    std::string_view public_key) {
  if (feed_url.empty()) {
    return base::unexpected("no update feed (SUFeedURL)");
  }
  if (feed_url.size() > kMaxFeedUrlLength) {
    return base::unexpected("the update feed URL is too long");
  }
  const GURL url(feed_url);
  if (!IsAllowedFeedUrl(url)) {
    return base::unexpected(
        "the update feed must be https, or http to this Mac");
  }
  const std::string_view key = base::TrimWhitespaceASCII(public_key,
                                                         base::TRIM_ALL);
  std::string bytes;
  if (key.empty() || !base::Base64Decode(key, &bytes) ||
      bytes.size() != kEdPublicKeyBytes) {
    return base::unexpected(
        "the update key (SUPublicEDKey) must be base64 of 32 bytes");
  }
  return UpdateConfig{url, std::string(key)};
}

std::optional<std::string> CleanUpdateVersion(std::string_view raw) {
  const std::string_view trimmed =
      base::TrimWhitespaceASCII(raw, base::TRIM_ALL);
  if (trimmed.empty() || trimmed.size() > kMaxUpdateVersionLength) {
    return std::nullopt;
  }
  for (char c : trimmed) {
    if (!IsVersionChar(c)) {
      return std::nullopt;
    }
  }
  return std::string(trimmed);
}

std::optional<std::string> UpdateDisplayVersion(std::string_view short_version,
                                                std::string_view build) {
  std::optional<std::string> shown = CleanUpdateVersion(short_version);
  const std::optional<std::string> key = CleanUpdateVersion(build);
  std::string number;
  if (key) {
    number = key->substr(key->rfind('.') + 1);
    if (number.empty() ||
        !std::ranges::all_of(number, base::IsAsciiDigit<char>)) {
      number.clear();
    }
  }
  if (number.empty()) {
    return shown;
  }
  // Feeds may add the publish time to the short version ("158.0.8127.18 from 2026-11-11 2330 UTC", sparkle.mjs),
  // which older builds key a closed card on; only the version is shown, with the build.
  const std::string named = "build " + number;
  if (shown && *shown == named) {
    shown.reset();
  } else if (shown && base::IsAsciiDigit((*shown)[0]) &&
             shown->find(' ') != std::string::npos) {
    shown->resize(shown->find(' '));
  }
  if (!shown) {
    return named;
  }
  return *shown + " (" + named + ")";
}

bool IsNewerBuild(std::string_view candidate, std::string_view current) {
  const std::vector<std::string_view> a = BuildParts(candidate);
  const std::vector<std::string_view> b = BuildParts(current);
  if (a.empty() || b.empty()) {
    return false;
  }
  for (size_t i = 0; i < std::max(a.size(), b.size()); ++i) {
    const int order = CompareParts(i < a.size() ? a[i] : "0",
                                   i < b.size() ? b[i] : "0");
    if (order != 0) {
      return order > 0;
    }
  }
  return false;
}

std::optional<FeedItem> NewerFeedItem(const std::vector<FeedItem>& items,
                                      std::string_view waiting,
                                      std::string_view system_version) {
  if (BuildParts(waiting).empty()) {
    return std::nullopt;
  }
  const base::Version system(system_version);
  std::optional<FeedItem> newest;
  for (size_t i = 0; i < std::min(items.size(), kMaxUpdateFeedItems); ++i) {
    const FeedItem& item = items[i];
    if (item.other_channel || !IsNewerBuild(item.build, waiting) ||
        (newest && !IsNewerBuild(item.build, newest->build))) {
      continue;
    }
    // Sparkle skips an item this macOS is too old for; a junk minimum is skipped too.
    const std::string_view minimum =
        base::TrimWhitespaceASCII(item.minimum_system, base::TRIM_ALL);
    if (!minimum.empty()) {
      const base::Version needed(minimum);
      if (!needed.IsValid() || !system.IsValid() ||
          system.CompareTo(needed) < 0) {
        continue;
      }
    }
    newest = item;
  }
  return newest;
}

std::string_view UpdateStatusName(UpdateStatus status) {
  switch (status) {
    case UpdateStatus::kUnavailable:
      return "unavailable";
    case UpdateStatus::kIdle:
      return "idle";
    case UpdateStatus::kChecking:
      return "checking";
    case UpdateStatus::kDownloading:
      return "downloading";
    case UpdateStatus::kReady:
      return "ready";
    case UpdateStatus::kUpToDate:
      return "up-to-date";
    case UpdateStatus::kError:
      return "error";
  }
  return "unavailable";
}

std::string_view UpdateCheckOutcomeName(UpdateCheckOutcome outcome) {
  switch (outcome) {
    case UpdateCheckOutcome::kChecking:
      return "checking";
    case UpdateCheckOutcome::kBusy:
      return "busy";
    case UpdateCheckOutcome::kReady:
      return "ready";
    case UpdateCheckOutcome::kUnavailable:
      return "unavailable";
  }
  return "unavailable";
}

std::optional<std::string> ToastForCheckOutcome(UpdateCheckOutcome outcome) {
  switch (outcome) {
    case UpdateCheckOutcome::kChecking:
      return std::nullopt;
    case UpdateCheckOutcome::kBusy:
      return "Rio is already checking for updates";
    case UpdateCheckOutcome::kReady:
      return "Relaunch Rio to install the update";
    case UpdateCheckOutcome::kUnavailable:
      return "Updates are off in this copy of Rio";
  }
  return std::nullopt;
}

CluUpdateModel::CluUpdateModel(const base::Clock* clock) : clock_(clock) {}

CluUpdateModel::~CluUpdateModel() = default;

void CluUpdateModel::SetAvailable() {
  if (status_ == UpdateStatus::kUnavailable) {
    status_ = UpdateStatus::kIdle;
  }
}

UpdateCheckOutcome CluUpdateModel::BeginCheck(bool user) {
  switch (status_) {
    case UpdateStatus::kUnavailable:
      return UpdateCheckOutcome::kUnavailable;
    case UpdateStatus::kReady:
      return UpdateCheckOutcome::kReady;
    case UpdateStatus::kChecking:
    case UpdateStatus::kDownloading:
      // A user check joins the one that runs, so its result still toasts.
      user_check_ = user_check_ || user;
      return UpdateCheckOutcome::kBusy;
    case UpdateStatus::kIdle:
    case UpdateStatus::kUpToDate:
    case UpdateStatus::kError:
      status_ = UpdateStatus::kChecking;
      user_check_ = user;
      return UpdateCheckOutcome::kChecking;
  }
  return UpdateCheckOutcome::kUnavailable;
}

std::optional<std::string> CluUpdateModel::OnFound(
    std::string_view build,
    std::string_view short_version) {
  if (status_ == UpdateStatus::kUnavailable || ready()) {
    return std::nullopt;
  }
  version_ = CleanUpdateVersion(build);
  display_ = UpdateDisplayVersion(short_version, build);
  status_ = UpdateStatus::kDownloading;
  if (!user_check_) {
    return std::nullopt;
  }
  return Downloading(display_);
}

std::optional<std::string> CluUpdateModel::OnNotFound() {
  if (!InCycle()) {
    return std::nullopt;
  }
  const bool user = user_check_;
  version_.reset();
  display_.reset();
  Finish(UpdateStatus::kUpToDate);
  if (!user) {
    return std::nullopt;
  }
  return "Rio is up to date";
}

std::optional<std::string> CluUpdateModel::OnReady(
    std::string_view build,
    std::string_view short_version) {
  if (status_ == UpdateStatus::kUnavailable) {
    return std::nullopt;
  }
  const bool user = user_check_;
  if (std::optional<std::string> cleaned = CleanUpdateVersion(build)) {
    version_ = std::move(cleaned);
    display_ = UpdateDisplayVersion(short_version, build);
  }
  Finish(UpdateStatus::kReady);
  if (!user) {
    return std::nullopt;
  }
  return display_ ? "Rio " + *display_ + " is ready"
                  : std::string("The update is ready");
}

std::optional<std::string> CluUpdateModel::OnError() {
  // Sparkle may report one failure twice (a failed download, then the abort): the first one ends the cycle.
  if (!InCycle()) {
    return std::nullopt;
  }
  const bool user = user_check_;
  // A background check that fails says nothing: Sparkle tries again on its schedule.
  Finish(user ? UpdateStatus::kError : UpdateStatus::kIdle);
  if (!user) {
    return std::nullopt;
  }
  return "Couldn't check for updates";
}

void CluUpdateModel::OnCycleFinished() {
  if (status_ == UpdateStatus::kChecking ||
      status_ == UpdateStatus::kDownloading) {
    Finish(UpdateStatus::kIdle);
  }
  user_check_ = false;
}

bool CluUpdateModel::BeginReplace(const FeedItem& item) {
  if (status_ != UpdateStatus::kReady) {
    return false;
  }
  version_ = CleanUpdateVersion(item.build);
  display_ = UpdateDisplayVersion(item.short_version, item.build);
  status_ = UpdateStatus::kDownloading;
  user_check_ = false;
  return true;
}

bool CluUpdateModel::Dismiss() {
  if (status_ != UpdateStatus::kReady) {
    return false;
  }
  dismissed_version_ = DismissalKey();
  dismissed_at_ = clock_->Now();
  return true;
}

void CluUpdateModel::LoadDismissedVersion(std::string_view stored,
                                          base::Time stored_at) {
  if (dismissed_version_) {
    return;
  }
  // A dismissal stored before it kept its time has none, and has expired.
  if (!DismissalLive(stored_at)) {
    return;
  }
  if (!stored.starts_with(kDismissedBuildPrefix)) {
    return;
  }
  // Only the exact form Dismiss() writes counts: CleanUpdateVersion trims, so a padded value is refused rather than
  // read as another build.
  const std::string_view build = stored.substr(kDismissedBuildPrefix.size());
  const std::optional<std::string> cleaned = CleanUpdateVersion(build);
  if (cleaned && *cleaned == build) {
    dismissed_version_ = std::string(stored);
    dismissed_at_ = stored_at;
  }
}

bool CluUpdateModel::DismissalLive(base::Time at) const {
  const base::Time now = clock_->Now();
  // A time ahead of the clock is junk (or the clock moved back): the card shows rather than hiding for longer.
  return !at.is_null() && at <= now && now - at < kUpdateDismissalLifetime;
}

std::optional<base::Time> CluUpdateModel::DismissalEnds() const {
  if (!Snapshot().dismissed) {
    return std::nullopt;
  }
  return dismissed_at_ + kUpdateDismissalLifetime;
}

std::string CluUpdateModel::DismissalKey() const {
  return version_ ? std::string(kDismissedBuildPrefix) + *version_
                  : std::string();
}

bool CluUpdateModel::InCycle() const {
  // Idle too: Sparkle may report a check that began before Clu saw it start.
  return status_ == UpdateStatus::kIdle || status_ == UpdateStatus::kChecking ||
         status_ == UpdateStatus::kDownloading;
}

void CluUpdateModel::Finish(UpdateStatus status) {
  status_ = status;
  user_check_ = false;
  checked_at_ = clock_->Now();
}

UpdateSnapshot CluUpdateModel::Snapshot() const {
  UpdateSnapshot snapshot;
  snapshot.status = status_;
  snapshot.version = display_;
  if (checked_at_) {
    snapshot.checked_at = checked_at_->InMillisecondsFSinceUnixEpochIgnoringNull();
  }
  snapshot.dismissed = status_ == UpdateStatus::kReady && dismissed_version_ &&
                       *dismissed_version_ == DismissalKey() &&
                       DismissalLive(dismissed_at_);
  return snapshot;
}

}  // namespace clu
