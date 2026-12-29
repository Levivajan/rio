// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_STATE_BUILDER_H_
#define CLU_BROWSER_UI_WEBUI_CLU_STATE_BUILDER_H_

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

#include "base/time/time.h"
#include "base/values.h"
#include "clu/browser/agent/clu_agent_sessions.h"
#include "clu/browser/capabilities/clu_download_rows.h"
#include "clu/browser/model/clu_containers.h"
#include "clu/browser/model/clu_tab_node.h"
#include "clu/browser/theme/clu_theme_math.h"
#include "clu/browser/multitask/clu_peek_reader.h"
#include "clu/browser/multitask/clu_split_rules.h"
#include "clu/browser/spaces/clu_space_list.h"
#include "clu/browser/ui/views/frame/clu_layout.h"
#include "clu/browser/updater/clu_update_rules.h"
#include "clu/browser/ui/webui/clu_site_state.h"
#include "ui/gfx/geometry/rect.h"

// The CluState JSON (src/shared/state.ts) one window publishes, built from plain snapshots so it is testable without
// a browser, and the patch ops between two states. Every field the TS type has is present: parts not implemented here
// get their defaults from src/shared/state/.
namespace clu {

// Caps on page text in state. A tab row the command bar sends back (CommandResultTab) must pass the same caps.
inline constexpr size_t kMaxStateTitleLength = 1024;

struct TabSnapshot {
  TabSnapshot();
  TabSnapshot(const TabSnapshot&);
  TabSnapshot& operator=(const TabSnapshot&);
  ~TabSnapshot();

  std::string id;
  std::string url;
  std::optional<std::string> pending_url;
  std::u16string title;
  std::optional<std::string> favicon;
  // The live page's icon color, #rrggbb (src/shared/state/tabs.ts iconColor).
  std::optional<std::string> icon_color;
  // A favorite's Show Unread Badge (tabs.ts unreadBadge).
  bool unread_badge = true;
  // A Gmail row's unread count from its account's fresh feed answer (tabs.ts mailUnread), and when it arrived
  // (mailAt).
  std::optional<int> mail_unread;
  std::optional<base::TimeTicks> mail_at;
  // A live Gmail row's count in its page's own title (tabs.ts titleUnread), and when it last changed (titleAt).
  std::optional<int> title_unread;
  std::optional<base::TimeTicks> title_at;
  bool loading = false;
  double progress = 0;
  bool can_go_back = false;
  bool can_go_forward = false;
  bool audible = false;
  bool muted = false;
  bool discarded = false;
  bool secure = false;
  // The page's zoom, 1 at 100%.
  double zoom_factor = 1;
  // Milliseconds since the Unix epoch.
  double last_active_at = 0;

  // The tab row (src/shared/state/tabs.ts). Without a model (a private window) every tab is a Today row of the
  // window's space.
  std::string section = "today";
  // Empty: the window's space. Ignored for favorites, whose spaceId is null.
  std::string space_id;
  std::optional<std::string> parent_id;
  std::optional<std::string> pinned_url;
  bool off_pinned = false;
  std::optional<std::string> title_override;
  // A loaded Google Calendar pinned row's event line, "Event began 73m ago" or "Event at 4:30 PM" (tabs.ts subtitle).
  std::optional<std::string> subtitle;
  std::optional<std::string> custom_icon;
  std::optional<std::string> split_id;
  std::optional<std::string> group_id;
  std::optional<std::string> container_id;
  // False for a row without a page: lifecycle "unloaded".
  bool live = true;
  // Site, blocker and Site tweaks fields.
  SiteTabSnapshot site;

  // src/shared/state/split.ts: media the page plays now, and its
  // picture-in-picture ("auto", "manual").
  bool media_playing = false;
  std::optional<std::string> pip;
  // mediaPosition: the media session's position at `position_at` (epoch ms), moving at `position_rate`.
  struct MediaPosition {
    int64_t position_ms = 0;
    int64_t duration_ms = 0;
    double rate = 0;
    double at = 0;

    friend bool operator==(const MediaPosition&, const MediaPosition&) = default;
  };
  std::optional<MediaPosition> media_position;
  // mediaActions: what the page's media session offers, "previous", "next" and "pip", in that order.
  std::vector<std::string> media_actions;

  // Field by field: a publish skips a tab whose snapshot is unchanged (UpdateCluState).
  friend bool operator==(const TabSnapshot&, const TabSnapshot&) = default;
};

// One entry of a pinned list or a folder's children (NodeRef).
struct NodeRefSnapshot {
  bool folder = false;
  std::string id;
};

struct SpaceSnapshot {
  SpaceSnapshot();
  SpaceSnapshot(const SpaceSnapshot&);
  SpaceSnapshot& operator=(const SpaceSnapshot&);
  ~SpaceSnapshot();

  std::string id;
  std::string name;
  std::string icon_kind = "letter";
  std::string icon_value;
  std::string color = "blue";
  // Empty: the window's profile.
  std::string profile_id;
  // Lists of spaces on the window's own profile; a space of another profile shows in the switcher only (its rows
  // live in that profile's model, and switching to it swaps windows).
  std::vector<NodeRefSnapshot> pinned;
  std::vector<std::string> today;
  bool pinned_collapsed = false;
  // What its new tabs open in.
  std::optional<std::string> container_id;
  // The theme the space shows (a picker preview, else its committed theme), or none: its named color.
  std::optional<SpaceTheme> theme;
  // Privacy per space (beta.spacePrivacy), or none while the space keeps the defaults.
  std::optional<SpacePrivacy> privacy;
};

struct FolderSnapshot {
  FolderSnapshot();
  FolderSnapshot(const FolderSnapshot&);
  FolderSnapshot& operator=(const FolderSnapshot&);
  ~FolderSnapshot();

  std::string id;
  std::string space_id;
  std::string name;
  std::optional<std::string> icon;
  bool collapsed = false;
  std::vector<NodeRefSnapshot> children;
};

// containers[profile id] and containerSites[profile id] (src/shared/state/tabs.ts).
struct ProfileContainersSnapshot {
  ProfileContainersSnapshot();
  ProfileContainersSnapshot(const ProfileContainersSnapshot&);
  ProfileContainersSnapshot& operator=(const ProfileContainersSnapshot&);
  ~ProfileContainersSnapshot();

  std::string profile_id;
  std::vector<Container> containers;
  std::vector<ContainerSite> sites;
};

// spacePreviews[id] (src/shared/state/spaces.ts): a neighbouring space of another profile, read from that
// profile's loaded model so a swipe draws its sidebar beside the window's space. Stored rows only, never its pages.
struct SpacePreviewSnapshot {
  SpacePreviewSnapshot();
  SpacePreviewSnapshot(const SpacePreviewSnapshot&);
  SpacePreviewSnapshot& operator=(const SpacePreviewSnapshot&);
  ~SpacePreviewSnapshot();

  std::string space_id;
  std::string profile_id;
  std::vector<std::string> favorites;
  std::vector<NodeRefSnapshot> pinned;
  std::vector<std::string> today;
  bool pinned_collapsed = false;
  std::optional<std::string> active_tab_id;
  std::vector<TabSnapshot> tabs;
  std::vector<FolderSnapshot> folders;
  std::vector<TabGroup> groups;
};

// profiles[id] (src/shared/state/spaces.ts).
struct ProfileSnapshot {
  ProfileSnapshot();
  ProfileSnapshot(const ProfileSnapshot&);
  ProfileSnapshot& operator=(const ProfileSnapshot&);
  ~ProfileSnapshot();

  std::string id;
  std::string name;
  bool is_default = false;
};

// windows[id].swipe (src/shared/state/spaces.ts).
struct SwipeSnapshot {
  double fraction = 0;
  std::optional<std::string> target_space_id;
};

// windows[id].wheel (src/shared/state/spaces.ts): the frame's trackpad phases.
struct WheelSnapshot {
  bool phased = false;
  int lifts = 0;
  int touches = 0;
};

// windows[id].toasts (src/shared/state/core.ts).
struct ToastSnapshot {
  ToastSnapshot();
  ToastSnapshot(const ToastSnapshot&);
  ToastSnapshot& operator=(const ToastSnapshot&);
  ~ToastSnapshot();

  std::string id;
  std::string text;
  std::optional<std::string> action_label;
  std::optional<std::string> action_command;
  // Epoch ms.
  double until = 0;
};

// windows[id].sidebarRequest (src/shared/state/tabs.ts): a main menu command's ask of the sidebar. `kind` is "rename"
// (Tabs ▸ New Folder…), "reveal" (Tabs ▸ Reveal Tab in Sidebar) or "renameSpace" (Spaces ▸ Rename Space, `node_id` the
// space); `seq` grows with each ask. `floating`: the floating
// sidebar was open, so its list answers rather than the docked one's.
struct SidebarRequestSnapshot {
  int seq = 0;
  std::string kind;
  std::string node_id;
  bool floating = false;
};

// windows[id].command (src/shared/state/command.ts).
struct CommandSessionSnapshot {
  CommandSessionSnapshot();
  CommandSessionSnapshot(const CommandSessionSnapshot&);
  CommandSessionSnapshot& operator=(const CommandSessionSnapshot&);
  ~CommandSessionSnapshot();

  std::string session_id;
  std::string mode;
  std::optional<std::string> target_tab_id;
  std::string initial_text;
  // The profile's default search engine's name.
  std::string engine_name;
  // split-add from the Developer Mode strip's split menu: the picked page lands on this edge of the page on screen.
  // Unset places it as Add Split View does. Never published.
  std::optional<SplitEdge> split_edge;
  // New Tab in Group: the tab the bar opens joins this group. Never published.
  std::string group_id;
  // edit-url over a clicked Peek: the bar edits the Peek's URL, and the page it picks opens in a Peek over this row
  // again. target_tab_id is unset then. Never published.
  std::optional<std::string> peek_row_id;
};

// One entry of windows[id].overlay.surfaces (src/shared/state/core.ts): the command bar and the tab prompts in the top
// layer, the toast stack, the switcher and the hover card in passive slots sized to their rect.
struct OverlaySurfaceSnapshot {
  OverlaySurfaceSnapshot();
  OverlaySurfaceSnapshot(const OverlaySurfaceSnapshot&);
  OverlaySurfaceSnapshot& operator=(const OverlaySurfaceSnapshot&);
  ~OverlaySurfaceSnapshot();

  std::string instance_id;
  std::string surface;
  // "top" or "passive".
  std::string layer = "top";
  std::string modality = "modal";
  bool focus = true;
  // Passive slots 0..3.
  std::optional<int> slot;
  // In window coordinates; null for a full-window top surface.
  std::optional<gfx::Rect> rect;
  // The surface this one was opened from (the hover peek's hover card): the overlay keeps the parent open for it.
  std::optional<std::string> opened_from;
  base::DictValue props;
};

struct ImportStepSnapshot {
  std::string id;
  // "waiting", "working", "done" or "failed".
  std::string state;
  int count = 0;

  bool operator==(const ImportStepSnapshot&) const = default;
};

// app.import (src/shared/state/data.ts) while an import runs.
struct ImportProgressSnapshot {
  std::string source;
  std::string phase;
  int done = 0;
  int total = 0;
  int skipped = 0;
  std::vector<ImportStepSnapshot> steps = {};
};

// settings.global: every global key of the settings registry, resolved. A dict that copies by Clone(), so the
// snapshot stays copyable.
struct GlobalSettingsSnapshot {
  GlobalSettingsSnapshot();
  explicit GlobalSettingsSnapshot(base::DictValue values);
  GlobalSettingsSnapshot(const GlobalSettingsSnapshot&);
  GlobalSettingsSnapshot& operator=(const GlobalSettingsSnapshot&);
  ~GlobalSettingsSnapshot();

  base::DictValue values;
};

// windows[id].splitView (src/shared/state/split.ts): the panes of the split the
// window shows, in window coordinates. Chromium draws the bar, divider and
// focus outline of each pane, so the bars are empty and there are no dividers.
struct SplitViewSnapshot {
  SplitViewSnapshot();
  SplitViewSnapshot(const SplitViewSnapshot&);
  SplitViewSnapshot& operator=(const SplitViewSnapshot&);
  ~SplitViewSnapshot();

  std::string split_id;
  std::vector<std::pair<std::string, gfx::Rect>> panes;
  // 0 while Chromium's split draws the pane chrome; the bar the frame draws
  // above each page for a split of 3 or 4.
  int bar_height = 0;
  // A split of 3 or 4: the root's direction ("row" or "col"), its shares and
  // the room they divide, for the dividers the frame draws in the gaps.
  std::string dir;
  std::vector<double> sizes;
  int avail = 0;
};

// windows[id].splitDrop: a sidebar tab dragged over the page area.
struct SplitDropSnapshot {
  SplitDropSnapshot();
  SplitDropSnapshot(const SplitDropSnapshot&);
  SplitDropSnapshot& operator=(const SplitDropSnapshot&);
  ~SplitDropSnapshot();

  std::string tab_id;
  std::optional<std::string> target_tab_id;
  // "left", "right", "top" or "bottom".
  std::optional<std::string> edge;
  std::optional<gfx::Rect> zone;
};

// windows[id].peek (src/shared/state/multitask.ts).
struct PeekSnapshot {
  PeekSnapshot();
  PeekSnapshot(const PeekSnapshot&);
  PeekSnapshot& operator=(const PeekSnapshot&);
  ~PeekSnapshot();

  int seq = 0;
  std::string url;
  std::string host;
  std::u16string title;
  // The peeked page's icon (a chrome://favicon2 URL), shown at the end of the row that opened the Peek.
  std::optional<std::string> favicon;
  bool can_go_back = false;
  bool can_go_forward = false;
  // The page loads: the bar's Reload is Stop.
  bool loading = false;
  gfx::Rect origin_rect;
  gfx::Rect card_rect;
  // A hover preview's summary from the on-device model.
  std::optional<std::string> summary;
  // The article while Reader shows (beta.peekReader).
  std::optional<PeekReader> reader;
  // The pop-ups the page asked for and did not get.
  std::vector<BlockedPopupSnapshot> blocked_popups;
};

// windows[id].mini (MiniWindowState in src/shared/state/multitask.ts).
struct MiniSnapshot {
  MiniSnapshot();
  MiniSnapshot(const MiniSnapshot&);
  MiniSnapshot& operator=(const MiniSnapshot&);
  ~MiniSnapshot();

  std::string tab_id;
  std::string target_space_id;
  std::string target_space_name;
  bool profile_mismatch = false;
  bool confirming = false;
  bool moving = false;
  std::string url;
  std::u16string title;
  std::optional<std::string> favicon;
  bool loading = false;
  double progress = 0;
  bool can_go_back = false;
  // The page's site, blocker count and switch (windows[id].miniPage).
  SiteTabSnapshot site;
};

struct WindowSnapshot {
  WindowSnapshot();
  WindowSnapshot(const WindowSnapshot&);
  WindowSnapshot& operator=(const WindowSnapshot&);
  ~WindowSnapshot();

  std::string version;
  std::string window_id;
  std::string profile_id;
  std::string profile_name;
  std::string space_id;
  bool off_the_record = false;
  // A Blank Window: one unsaved space of its own.
  bool blank = false;
  bool focused = false;
  bool fullscreen = false;
  // app.appearance.resolved: the mode Clu shows (appearance.mode, or the system's for auto).
  bool dark = false;
  bool reduce_motion = false;
  // app.appearance, app.onboarding, app.import and settings.global.
  std::string appearance_mode = "auto";
  bool reduce_transparency = false;
  bool onboarding_show = false;
  std::optional<ImportProgressSnapshot> import_progress;
  GlobalSettingsSnapshot global_settings;
  // In tab strip order.
  std::vector<TabSnapshot> tabs;
  std::optional<std::string> active_tab_id;
  std::optional<SidebarRequestSnapshot> sidebar_request;
  ChromeState chrome;
  ShellLayout layout;
  std::optional<SidebarAnim> anim;
  // The hidden sidebar shows as the hover peek (windows[id].shell.sidebar.peeking).
  bool peeking = false;
  // How far the revealed full-screen titlebar moves the top row down (windows[id].shell.titlebarReveal).
  int titlebar_reveal = 0;
  // How far that bar reaches below the window's top (windows[id].shell.titlebarCover).
  int titlebar_cover = 0;
  std::optional<CommandSessionSnapshot> command;
  std::vector<OverlaySurfaceSnapshot> surfaces;
  // windows[id].overlay.topRect: the part of the window the top overlay covers, none for all of it.
  std::optional<gfx::Rect> top_overlay_rect;
  std::vector<ToastSnapshot> toasts;

  // windows[id].spaceJump: the last space change came while the window was hidden by a switch.
  bool space_jump = false;
  // windows[id].switchTurns: counts each time a switch hid or showed the window (a swipe parked for a
  // hand-off rests again once its window's turn changes).
  int switch_turns = 0;
  // windows[id].pageHeld: the page waits at opacity 0 for its first paint (CluWindowState::HoldPage()).
  bool page_held = false;
  std::optional<SwipeSnapshot> swipe;
  WheelSnapshot wheel;

  // The profile's Clu model. Without one (a private window, or before the rows are read) state shows one space
  // with the tab strip as its Today list: "Private" in a private window.
  bool has_model = false;
  bool persistent = true;
  // app.dataHealth.recovered: "backup" or "fresh" after an unreadable clu.db, "newer" or "unsaved" when clu.db is
  // left as it is.
  std::optional<std::string> recovered;
  // Every space in switcher order, across profiles.
  std::vector<SpaceSnapshot> spaces;
  // Every Clu profile. Empty: just the window's own.
  std::vector<ProfileSnapshot> profiles;
  std::vector<std::string> favorites;
  std::vector<FolderSnapshot> folders;
  // The profile's tab groups, and the containers of every loaded profile (the settings window shows any of them).
  std::vector<TabGroup> groups;
  std::vector<ProfileContainersSnapshot> containers;
  // The window's neighbours in another profile (FillSpacePreviews()).
  std::vector<SpacePreviewSnapshot> space_previews;
  int archive_revision = 0;
  bool archive_panel = false;
  int archive_after_hours = 12;
  // The profile's default search engine as settings.byProfile[id]['search.engineId'] reads it (SETTINGS in
  // src/shared/settings.ts: google, duckduckgo, bing, brave or ecosia; any other engine reads as its UUID).
  std::string search_engine_id = "google";
  // app.update: the browser's one updater, the same in every window.
  UpdateSnapshot update;
  // app.defaultBrowser: "default", "not-default" or "unavailable" (CluDefaultBrowser), the same in every window.
  std::string default_browser = "unavailable";
  // app.openAtLogin: "on", "off", "needs-approval" or "unavailable" (CluOpenAtLogin), the same in every window.
  std::string open_at_login = "unavailable";
  // app.crashNotice.show: the previous run of Rio ended unexpectedly and the card is not dismissed (CluCrashNotice).
  bool crash_notice = false;
  // app.crashNotice.report: a crash report was written during that run, so the card offers Show crash report.
  bool crash_report = false;
  // The window profile's downloads; state carries them as DownloadRows() of the window's profile id.
  std::vector<DownloadFacts> downloads;
  // Screenshots that landed while Rio runs; state carries them as ScreenshotArrivalRows().
  std::vector<ScreenshotArrival> screenshot_arrivals;
  // state.agent (beta.agentControl): what agents hold, the approval request and the action log (CluAgentSessions).
  AgentStateSnapshot agent;

  // The action row of the window's profile, null without an extension; the profile's extensions.
  std::optional<ActionRowSnapshot> action_row;
  std::vector<ExtensionInfoSnapshot> extensions;
  // "main" or "mini".
  std::string kind = "main";
  // The profile's splits (state.splits), and the one this window shows.
  std::vector<SplitRow> splits;
  std::optional<std::string> active_split_id;
  std::optional<SplitViewSnapshot> split_view;
  std::optional<SplitDropSnapshot> split_drop;
  std::optional<std::string> media_tab_id;
  std::vector<std::string> media_behind;
  std::optional<PeekSnapshot> peek;
  std::optional<MiniSnapshot> mini;
};

// The CluState of one window, without its "rev" (the message carries it, so a rev bump is not a patch op).
base::DictValue BuildCluState(const WindowSnapshot& snapshot);

// Patch ops (PatchOp in src/shared/state.ts) that turn `before` into `after`: objects are compared key by key,
// anything else (arrays included) is replaced whole.
base::ListValue DiffState(const base::DictValue& before,
                          const base::DictValue& after);

// The tab snapshots a published state was built from, so the next publish rebuilds and compares only the tabs whose
// snapshot changed. A tab's value also depends on the window's profile and space, so those are kept too.
struct PublishedTabs {
  PublishedTabs();
  PublishedTabs(const PublishedTabs&) = delete;
  PublishedTabs& operator=(const PublishedTabs&) = delete;
  ~PublishedTabs();

  std::string profile_id;
  std::string space_id;
  std::map<std::string, TabSnapshot, std::less<>> tabs;
};

// Turns `published` into BuildCluState(snapshot) and returns the patch ops that do it, the ops
// DiffState(published, BuildCluState(snapshot)) gives. A tab whose snapshot equals its entry in `last` is neither
// rebuilt nor compared, so one page's title or favicon changing costs that tab's value, not every row of the
// profile. Updates `last`. A `published` without "tabs" (the first publish) gets every tab.
base::ListValue UpdateCluState(base::DictValue& published,
                               PublishedTabs& last,
                               const WindowSnapshot& snapshot);

// StateMessage JSON: {kind: 'snapshot', rev, state} with state.rev = rev, and {kind: 'patch', rev, ops}.
std::string SnapshotMessage(const base::DictValue& state, int rev);
std::string PatchMessage(base::ListValue ops, int rev);

// A title as state carries it: at most kMaxStateTitleLength UTF-16 code units, never a split surrogate pair.
std::u16string CapTitle(std::u16string_view title);

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_STATE_BUILDER_H_
