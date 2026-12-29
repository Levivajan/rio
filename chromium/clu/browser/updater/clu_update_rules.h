// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UPDATER_CLU_UPDATE_RULES_H_
#define CLU_BROWSER_UPDATER_CLU_UPDATE_RULES_H_

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/memory/raw_ptr.h"
#include "base/time/time.h"
#include "base/types/expected.h"
#include "url/gurl.h"

namespace base {
class Clock;
}  // namespace base

// The rules of Clu's updates, without Sparkle: which feeds and keys a package may name, what
// a feed's version string may show, and the status app.update shows (src/shared/state/platform.ts). Sparkle checks,
// downloads, verifies the EdDSA signature and installs; these rules decide what Clu starts and what the user sees.
namespace clu {

inline constexpr size_t kMaxFeedUrlLength = 2048;
inline constexpr size_t kMaxUpdateVersionLength = 64;
// An Ed25519 public key (SUPublicEDKey) is 32 bytes.
inline constexpr size_t kEdPublicKeyBytes = 32;
// A closed update card stays hidden this long, then comes back for the same build.
inline constexpr base::TimeDelta kUpdateDismissalLifetime = base::Hours(24);
// What Rio reads of a feed while an update waits (CluUpdateDriver::FetchFeed()): at most this many bytes and
// items. publish-release.sh keeps 10 items.
inline constexpr size_t kMaxUpdateFeedBytes = 1024 * 1024;
inline constexpr size_t kMaxUpdateFeedItems = 100;

// What package.sh wrote into Info.plist (SUFeedURL, SUPublicEDKey).
struct UpdateConfig {
  GURL feed_url;
  std::string public_key;
};

// A feed is https, or http to this Mac only (127.0.0.1, ::1, localhost) for the local update test. No credentials,
// no fragment, at most kMaxFeedUrlLength. The key is base64 of 32 bytes. Anything else: the reason, and Clu runs
// without updates.
base::expected<UpdateConfig, std::string> ParseUpdateConfig(
    std::string_view feed_url,
    std::string_view public_key);
bool IsAllowedFeedUrl(const GURL& url);

// A version string from a feed as Clu may show it: 1 to kMaxUpdateVersionLength characters of [0-9A-Za-z.+-_ ],
// trimmed. Anything else (control characters, markup, empty) is junk: nullopt.
std::optional<std::string> CleanUpdateVersion(std::string_view raw);

// What the card and toasts show for a feed item: its short version (sparkle:shortVersionString, which every Rio build
// shares) with the build, the last part of its sparkle:version (the CFBundleVersion): "158.0.8127.18",
// as publish-release.sh titles the release. Of a short version that starts with a digit only the first word is
// shown (feeds add the publish time, "158.0.8127.18 from 2026-11-11 2330 UTC"; some named the build, "158.0.8127.18
// build 1322"). A junk part is left out; nullopt when both are junk.
std::optional<std::string> UpdateDisplayVersion(std::string_view short_version,
                                                std::string_view build);

// One feed <item> as CluUpdateDriver::FetchFeed() reads it, raw: sparkle:version, sparkle:shortVersionString and
// sparkle:minimumSystemVersion. `other_channel` marks an item Sparkle would not install silently for Rio (a
// sparkle:channel, or a sparkle:informationalUpdate).
struct FeedItem {
  std::string build;
  std::string short_version;
  std::string minimum_system;
  bool other_channel = false;
};

// Whether sparkle:version `candidate` is a later build than `current`: both are digits and dots, compared part by part
// as numbers (a missing part is 0), as Sparkle compares them. Junk on either side: false.
bool IsNewerBuild(std::string_view candidate, std::string_view current);

// The item of `items` that should replace the update waiting as build `waiting`: the newest build newer than
// it that installs on this Mac (`system_version`, its minimumSystemVersion empty or not above it) on Rio's channel.
// Junk items are skipped; nullopt when none is newer or `waiting` is junk.
std::optional<FeedItem> NewerFeedItem(const std::vector<FeedItem>& items,
                                      std::string_view waiting,
                                      std::string_view system_version);

enum class UpdateStatus {
  kUnavailable,
  kIdle,
  kChecking,
  kDownloading,
  kReady,
  kUpToDate,
  kError,
};
// The UpdateStatus string of src/shared/state/platform.ts.
std::string_view UpdateStatusName(UpdateStatus status);

// The answer to a check the user asked for (platform.checkForUpdates).
enum class UpdateCheckOutcome { kChecking, kBusy, kReady, kUnavailable };
std::string_view UpdateCheckOutcomeName(UpdateCheckOutcome outcome);
// The toast a user check gets at once: none while it runs (its result toasts later), else why nothing started.
std::optional<std::string> ToastForCheckOutcome(UpdateCheckOutcome outcome);

// app.update as state carries it.
struct UpdateSnapshot {
  UpdateSnapshot();
  UpdateSnapshot(const UpdateSnapshot&);
  UpdateSnapshot& operator=(const UpdateSnapshot&);
  ~UpdateSnapshot();

  UpdateStatus status = UpdateStatus::kUnavailable;
  // UpdateDisplayVersion() of the update found or ready.
  std::optional<std::string> version;
  // Epoch ms of the last finished check.
  std::optional<double> checked_at;
  // The ready update is the version the user closed the sidebar card for: the card stays hidden, and the
  // update still installs on quit.
  bool dismissed = false;
  // Install() handed the update to the driver, which quits Rio into it; cleared when that quit is cancelled
  // (CluUpdateService::OnQuitCancelled()), so Restart to update works again.
  bool installing = false;
};

// The status machine behind app.update. Sparkle's events move it; a check the user asked for also gets a toast for
// its outcome, a background check never does. A ready update stays ready until Clu relaunches: nothing after it
// (another check, an error) takes the Relaunch button away.
class CluUpdateModel {
 public:
  explicit CluUpdateModel(const base::Clock* clock);
  CluUpdateModel(const CluUpdateModel&) = delete;
  CluUpdateModel& operator=(const CluUpdateModel&) = delete;
  ~CluUpdateModel();

  void set_clock(const base::Clock* clock) { clock_ = clock; }

  // The updater started (the package has a feed and Sparkle loaded): idle.
  void SetAvailable();
  bool available() const { return status_ != UpdateStatus::kUnavailable; }
  bool ready() const { return status_ == UpdateStatus::kReady; }

  // A check starts. A user check while one runs or while an update is ready does not start another one. A
  // background check that Sparkle starts by itself never fails here.
  UpdateCheckOutcome BeginCheck(bool user);

  // Sparkle's events. Each returns the toast to show the user, if any. An update is known by `build`, its
  // sparkle:version (the CFBundleVersion), since every Rio build shares `short_version`.
  std::optional<std::string> OnFound(std::string_view build,
                                     std::string_view short_version);
  std::optional<std::string> OnNotFound();
  std::optional<std::string> OnReady(std::string_view build,
                                     std::string_view short_version);
  std::optional<std::string> OnError();
  // The cycle ended without an event above (Sparkle skipped or dismissed the update): back to idle.
  void OnCycleFinished();

  // A newer build replaces the one ready: the driver drops the waiting update (CluUpdateDriver::
  // ReplaceReadyUpdate()) and downloads `item` in a new cycle, so the status is downloading it. False when nothing
  // is ready.
  bool BeginReplace(const FeedItem& item);
  // The cleaned sparkle:version of the update found or ready.
  const std::optional<std::string>& build() const { return version_; }

  // The sidebar card's close button. Dismiss() hides the card for the ready build for kUpdateDismissalLifetime; false
  // when nothing is ready. Another build that becomes ready shows the card again. dismissed_version() and
  // dismissed_at() are what to store: "build " and the cleaned sparkle:version, or "" for a ready update whose build
  // the feed did not name (hidden for this run only), and when the card was closed.
  bool Dismiss();
  const std::optional<std::string>& dismissed_version() const {
    return dismissed_version_;
  }
  base::Time dismissed_at() const { return dismissed_at_; }
  // The stored dismissal, read once at start: junk, "" or a value without "build " (older builds stored the short
  // version, which names no build) means none, and so does one whose time is null (stored without one), in the future
  // or kUpdateDismissalLifetime old. A dismissal already made in this run wins.
  void LoadDismissedVersion(std::string_view stored, base::Time stored_at);
  // When the card hidden now comes back, or nullopt when none is hidden.
  std::optional<base::Time> DismissalEnds() const;

  UpdateSnapshot Snapshot() const;

 private:
  // A check or download runs, or may run unseen: its result counts.
  bool InCycle() const;
  // What dismissed_version() stores for the update now known: "build " and version_, or "".
  std::string DismissalKey() const;
  // A dismissal made at `at` still hides the card now.
  bool DismissalLive(base::Time at) const;
  void Finish(UpdateStatus status);

  raw_ptr<const base::Clock> clock_;
  UpdateStatus status_ = UpdateStatus::kUnavailable;
  // The cleaned sparkle:version of the update found or ready, and what the user sees for it.
  std::optional<std::string> version_;
  std::optional<std::string> display_;
  std::optional<base::Time> checked_at_;
  // The running check is one the user asked for.
  bool user_check_ = false;
  std::optional<std::string> dismissed_version_;
  base::Time dismissed_at_;
};

}  // namespace clu

#endif  // CLU_BROWSER_UPDATER_CLU_UPDATE_RULES_H_
