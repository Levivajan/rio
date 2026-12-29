// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_SPACES_CLU_SPACE_RULES_H_
#define CLU_BROWSER_SPACES_CLU_SPACE_RULES_H_

#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

#include "base/functional/function_ref.h"
#include "base/values.h"

// The small rules of the spaces module, ported from src/shared/spaces.ts and src/main/spaces with the same test cases.
// Pure, so clu_unittests covers them without a browser.
namespace clu {

// MAX_SPACES, MAX_PROFILES, MAX_NAME, MAX_NAME_UNITS and MAX_EMOJI_UNITS in src/shared/spaces.ts.
inline constexpr size_t kMaxSpaces = 50;
inline constexpr size_t kMaxProfiles = 20;
inline constexpr size_t kMaxNameGraphemes = 60;
inline constexpr size_t kMaxNameUnits = 240;
inline constexpr size_t kMaxEmojiUnits = 16;

inline constexpr char kHomeSpaceName[] = "Home";
inline constexpr char kHomeSpaceColor[] = "blue";
// A new space's color when none is chosen: indigo, a lavender.
inline constexpr char kNewSpaceColor[] = "indigo";
inline constexpr char kDefaultProfileName[] = "Default";
inline constexpr char kPrivateSpaceName[] = "Private";
inline constexpr char kPrivateSpaceColor[] = "slate";
// The header of a Blank Window, whose tabs are in no space.
inline constexpr char kBlankSpaceName[] = "Blank Window";
// The "space" of a Blank Window in kCluWindowSpacesPref: the launch brings the window back as one.
inline constexpr char kBlankWindowSpace[] = "blank";

// normalizeName(): white space collapses to single spaces, control characters and bidi overrides go, the result is
// trimmed and cut to 60 graphemes and at most 240 UTF-16 units at a grapheme boundary. Nullopt when nothing is left
// (the caller falls back to "Space N" or "Profile N"). Invalid UTF-8 counts as nothing.
std::optional<std::string> NormalizeName(std::string_view raw);

// parseEmoji(): exactly one emoji grapheme (a ZWJ sequence, a flag pair, a skin-tone or tag sequence) of at most 16
// UTF-16 units, trimmed; else nullopt. "ab", "<script>", two emoji and an empty string are refused.
std::optional<std::string> ParseEmoji(std::string_view raw);

// isSpaceColor(): one of SPACE_COLORS.
bool IsSpaceColor(std::string_view color);
// SPACE_SYMBOLS in src/shared/types.ts, in that order (the mojom SpaceIconSymbolValue numbers them the same way).
inline constexpr size_t kSpaceSymbolCount = 40;
// One of SPACE_SYMBOLS.
bool IsSpaceSymbol(std::string_view symbol);
// The symbol a mojom SpaceIconSymbolValue stands for, or nullopt past the list.
std::optional<std::string> SpaceSymbolAt(size_t index);
// The bundled glyph closest to a symbol name another browser stored (an SF-Symbols-style dotted name such as
// "globe.americas.fill" or "cup.and.saucer"): the first dotted part that names or aliases one of SPACE_SYMBOLS, else
// "star". Nullopt for an empty or non-ASCII name, or one longer than 64 characters.
std::optional<std::string> ClosestSpaceSymbol(std::string_view name);
// SPACE_COLOR_HEX: the fill of each named color; "#64748b" (slate) for anything else.
std::string_view SpaceColorHex(std::string_view color);

// nextDefaultName(): the first "<prefix> N" from `start` that no name in `taken` uses.
std::string NextDefaultName(std::string_view prefix,
                            int start,
                            const std::vector<std::string>& taken);

// deleteSpaceText(): the delete confirmation's title and body.
struct DeleteSpaceText {
  std::string title;
  std::string body;
};
DeleteSpaceText MakeDeleteSpaceText(std::string_view name,
                                    int pinned,
                                    int today);

// The tab a window shows when it switches to a space: the space's last
// active tab, else the first Today tab, else the first pinned tab in sidebar order, else none. `usable` refuses rows
// another window shows or a pending Clear holds.
std::optional<std::string> PickSpaceTarget(
    std::string_view last_active,
    const std::vector<std::string>& today,
    const std::vector<std::string>& pinned_tabs,
    base::FunctionRef<bool(std::string_view)> usable);

// The rows whose sleeping pages wake as a window lands on a space, in order: the row it shows,
// then the other panes of its split (`split`, which may hold `shown`). Each once, and only those `asleep` says are
// discarded; every other row of the space stays asleep until it is opened. None without a shown row.
std::vector<std::string> PagesToWake(
    std::string_view shown,
    const std::vector<std::string>& split,
    base::FunctionRef<bool(std::string_view)> asleep);

// spaces.switch: the index in `order` a switch lands on, or nullopt for a no-op (an index past the end, a step past
// either end: no wrap, or the space already shown). `current` is the index shown now, or -1.
struct SwitchTarget {
  std::optional<std::string> space_id;
  std::optional<int> index;
  std::optional<int> step;
};
std::optional<std::string> ResolveSwitch(const std::vector<std::string>& order,
                                         std::string_view current,
                                         const SwitchTarget& target);

// spaces.reorder: the space order after moving `space_id` to `to_index`, clamped to 0..n-1. Nullopt when nothing
// changes or the id is unknown.
std::optional<std::vector<std::string>> ReorderSpaces(
    const std::vector<std::string>& order,
    std::string_view space_id,
    int to_index);

// The space a window shows after `space_id` is deleted: the previous one in `order`, else the next one.
std::optional<std::string> FallbackSpace(const std::vector<std::string>& order,
                                         std::string_view space_id);

// windows[id].swipe (src/main/spaces/swipe.ts): the drag as a fraction of the sidebar width, clamped to -1..1, and
// the neighbor it heads for (null at 0 or past either end).
struct SwipeState {
  double fraction = 0;
  std::optional<std::string> target_space_id;
};
SwipeState ComputeSwipe(double dx,
                        int sidebar_width,
                        const std::vector<std::string>& order,
                        std::string_view current);

// Where a swipe's "end" goes: the space the strip showed (`shown`), whatever space the window is on by the time the
// message lands, else one step toward `direction`. Nullopt with neither.
std::optional<SwitchTarget> SwipeEndTarget(
    const std::optional<std::string>& shown,
    double direction);

// One Clu window as a quit begins, for PlanQuitSession(). `profile` is its profile's directory base name (what
// Local State's profile.last_active_profiles lists); `group_id` the cross-profile group it belongs to; `hidden` a
// window a cross-profile switch hid (a group shows one window, the others wait hidden or under it in full screen);
// `full_screen` a window in a full screen of its own or showing in another window's (JoinFullScreenOf()); `joined`
// one showing in another window's; `ordinal` its place among its profile's windows, oldest first, the order session
// restore brings them back in.
struct QuitWindow {
  std::string profile;
  std::string group_id;
  bool hidden = false;
  bool full_screen = false;
  bool joined = false;
  int ordinal = 0;
};
// A window the next launch brings back: its profile and its QuitWindow::ordinal.
struct SessionWindow {
  std::string profile;
  int ordinal = 0;
  friend bool operator==(const SessionWindow&, const SessionWindow&) = default;
};
using FullScreenWindow = SessionWindow;
// The space a window shows, by the place session restore gives that window back at (kCluWindowSpacesPref):
// [{profile, window, space}].
struct WindowSpace {
  SessionWindow window;
  std::string space_id;
  friend bool operator==(const WindowSpace&, const WindowSpace&) = default;
};
base::ListValue WindowSpacesValue(const std::vector<WindowSpace>& windows);
// Junk entries are skipped.
std::vector<WindowSpace> ReadWindowSpaces(const base::ListValue& list);
// The space the window at `place` showed, or null.
std::optional<std::string> SpaceOfWindow(
    const std::vector<WindowSpace>& windows,
    const SessionWindow& place);
// A shown window that had joined another window's full screen, and the hidden window whose full screen it
// was (the host, under it). The launch puts the guest back into the host's full screen once both are back.
struct JoinedWindow {
  SessionWindow guest;
  SessionWindow host;
  friend bool operator==(const JoinedWindow&, const JoinedWindow&) = default;
};
// What the next launch restores. `profiles`: Local State's last active profiles with every profile dropped whose
// windows are all hidden siblings of a group that shows another window the launch brings back (one with a place),
// since Chromium restores one window per profile and those would come back as one regular window per space. Order
// kept, junk (empty) names dropped. A hidden host (a hidden window in a full screen of its own, which its
// group's shown window joined) is no sibling to drop: with a place, and its guest with one, both stay; otherwise the
// host is a hidden window like any other.
// `full_screen_windows`: the shown windows that were in full screen and have a place, one entry per window, so each of
// those restored windows (not another window of its profile) comes back in full screen, with its spaces as before,
// however many its profile had. A guest that rejoins its host is not one; its host is.
// `hidden_windows`: the hidden windows of the profiles that stay, each in a group whose shown window the launch brings
// back. Session restore brings back every window of a profile it restores, so each of these closes as it comes back,
// and the user sees the windows they had on screen. A host that comes back for its guest is not one.
// `joined_windows`: each guest and the host it rejoins, when both profiles stay and both windows have a place. Every
// such host is one of `full_screen_windows`.
struct QuitSession {
  std::vector<std::string> profiles;
  std::vector<FullScreenWindow> full_screen_windows;
  std::vector<SessionWindow> hidden_windows;
  std::vector<JoinedWindow> joined_windows;
};
QuitSession PlanQuitSession(const std::vector<std::string>& last_active,
                            const std::vector<QuitWindow>& windows);
// A joined pair whose two windows are back at launch, while the guest waits to go back into
// its host's full screen. The launch looks at it only at its own events (a window's spaces load, a full-screen turn
// ends, a profile's entries go), never at a later full-screen change of the host.
struct RejoinState {
  // Either window closed or is closing.
  bool closed = false;
  // The host's launch full screen is still to come: its spaces have not loaded, it waits in the launch's queue, or its
  // enter transition runs.
  bool host_entering = false;
  // The host's launch enter transition has completed (its FullscreenController change, which macOS sends from
  // windowDidEnterFullScreen), and the host is in its own full screen now, at its final bounds.
  bool host_entered = false;
  // The guest is in a full screen, its own or another window's.
  bool guest_full_screen = false;
  // The user moved either window during the wait: switched it away (a host that took a guest of its own is hidden by
  // that switch), its switch fade runs, or it is minimized.
  bool moved = false;
};
enum class RejoinStep { kWait, kJoin, kDrop };
// kJoin only once the host's launch transition has completed with both windows as the quit left them. kWait while the
// host's launch full screen is still to come. kDrop otherwise, for good: a host whose launch ends without entering
// full screen, or a pair the user changed, never takes the guest later.
RejoinStep NextRejoinStep(const RejoinState& state);
// Whether the launch drops a joined pair's entry. `restored_profiles`: the profiles whose
// launch restore has ended; `guest_back` and `host_back`: whether those restores brought back the window at each place.
// Once both profiles' restores have ended, a pair with a window missing can never rejoin, so it goes and no later
// window takes its place. A pair with both windows back stays until the later one's spaces load and the guest rejoins.
bool JoinedLaunchEntryEnds(const JoinedWindow& pair,
                           const std::set<std::string>& restored_profiles,
                           bool guest_back,
                           bool host_back);

}  // namespace clu

#endif  // CLU_BROWSER_SPACES_CLU_SPACE_RULES_H_
