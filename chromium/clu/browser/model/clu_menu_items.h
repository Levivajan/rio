// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_MODEL_CLU_MENU_ITEMS_H_
#define CLU_BROWSER_MODEL_CLU_MENU_ITEMS_H_

#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "clu/browser/model/clu_tab_node.h"

// The sidebar menus tabs owns (src/main/tabs/rowMenu.ts): the row, folder, multi-select, empty-area and +
// menus, as a tree of items with string ids. Pure; CluTabMenu turns a tree into a native menu and runs the pick.
namespace clu {

inline constexpr char kMenuCopyLink[] = "tabs.copyLink";
inline constexpr char kMenuRename[] = "tabs.rename";
inline constexpr char kMenuDuplicate[] = "tabs.duplicate";
inline constexpr char kMenuMute[] = "tabs.mute";
inline constexpr char kMenuPin[] = "tabs.pin";
inline constexpr char kMenuFavorite[] = "tabs.favorite";
inline constexpr char kMenuPinnedUrl[] = "tabs.pinnedUrl";
inline constexpr char kMenuPinnedUrlCurrent[] = "tabs.pinnedUrl.current";
inline constexpr char kMenuPinnedUrlEnter[] = "tabs.pinnedUrl.enter";
inline constexpr char kMenuSetIcon[] = "tabs.setIcon";
inline constexpr char kMenuRemoveIcon[] = "tabs.removeIcon";
inline constexpr char kMenuMoveTo[] = "tabs.moveTo";
inline constexpr char kMenuToNewWindow[] = "tabs.toNewWindow";
inline constexpr char kMenuOpenInSplit[] = "tabs.openInSplit";
inline constexpr char kMenuArchive[] = "tabs.archive";
inline constexpr char kMenuArchiveOthers[] = "tabs.archiveOthers";
inline constexpr char kMenuArchiveAbove[] = "tabs.archiveAbove";
inline constexpr char kMenuArchiveBelow[] = "tabs.archiveBelow";
inline constexpr char kMenuClose[] = "tabs.close";
inline constexpr char kMenuNewTab[] = "tabs.newTab";
inline constexpr char kMenuNewFolder[] = "folders.new";
inline constexpr char kMenuPasteAndGo[] = "tabs.pasteAndGo";
inline constexpr char kMenuNewFolderInside[] = "folders.newInside";
inline constexpr char kMenuDeleteFolder[] = "folders.delete";
inline constexpr char kMenuBulkArchive[] = "tabs.bulk.archive";
inline constexpr char kMenuBulkMoveTo[] = "tabs.bulk.moveTo";
inline constexpr char kMenuBulkSplit[] = "tabs.bulk.addToSplit";
inline constexpr char kMenuBulkCopy[] = "tabs.bulk.copyUrls";
inline constexpr char kMenuBulkCopyMarkdown[] = "tabs.bulk.copyUrlsMarkdown";
inline constexpr char kMenuBulkClose[] = "tabs.bulk.close";
// Customize Page… opens Site tweaks for the row's page.
inline constexpr char kMenuCustomize[] = "tabs.customize";
inline constexpr char kMenuFolderCopyLinks[] = "folders.copyLinks";
inline constexpr char kMenuFolderCopyLinksMarkdown[] = "folders.copyLinksMarkdown";
// The folder menu's Share Folder… (macOS's share picker with the folder's links), Turn "name" into Space (a new space
// whose Pinned holds the folder's rows) and Duplicate (a copy right after it).
inline constexpr char kMenuFolderShare[] = "folders.share";
inline constexpr char kMenuFolderToSpace[] = "folders.toSpace";
inline constexpr char kMenuFolderDuplicate[] = "folders.duplicate";
// A favorite's Show Unread Badge: a check item after Share, only on a favorite whose page shows an unread count.
inline constexpr char kMenuUnreadBadge[] = "tabs.unreadBadge";
// The + menu's New Space and New Split, and the "..." menu's two items, run the key table's commands of these ids.
inline constexpr char kMenuNewSpace[] = "spaces.newSpace";
inline constexpr char kMenuNewSplit[] = "split.add";
// The + menu's middle group: New Canvas and New Site Tweak hold its two rows' places, always dimmed, so neither ever
// runs.
inline constexpr char kMenuNewCanvas[] = "canvas.new";
inline constexpr char kMenuNewSiteTweak[] = "tweaks.open";
inline constexpr char kMenuReload[] = "nav.reload";
inline constexpr char kMenuStop[] = "nav.stop";
// The reload button's menu, key table commands too.
inline constexpr char kMenuHardReload[] = "nav.hardReload";
inline constexpr char kMenuNoCache[] = "devMode.toggleIgnoreCache";
inline constexpr char kMenuClearCache[] = "page.clearCacheAndRefresh";
inline constexpr char kMenuClearCookies[] = "page.clearCookiesAndRefresh";
// The address menu: key table commands, and Advanced's Show full URL setting by its key.
inline constexpr char kMenuCopyUrl[] = "edit.copyUrl";
inline constexpr char kMenuCopyUrlMarkdown[] = "edit.copyUrlMarkdown";
inline constexpr char kMenuCapture[] = "page.capture";
inline constexpr char kMenuCaptureFullPage[] = "page.captureFullPage";
inline constexpr char kMenuWatchPage[] = "page.watch";
inline constexpr char kMenuManageExtensions[] = "extensions.open";
inline constexpr char kMenuToolbar[] = "shell.toolbar";
inline constexpr char kMenuFullUrl[] = "toolbar.fullUrl";
inline constexpr char kMenuToggleSidebar[] = "sidebar.toggle";
// The Developer Mode strip's split menu: each opens the split-add bar for that side of the page on screen.
inline constexpr char kMenuSplitRight[] = "split.addRight";
inline constexpr char kMenuSplitLeft[] = "split.addLeft";
inline constexpr char kMenuSplitTop[] = "split.addTop";
inline constexpr char kMenuSplitBottom[] = "split.addBottom";
// MenuItem::icon values: the split menu's window glyphs.
inline constexpr char kMenuIconSplitRight[] = "split-right";
inline constexpr char kMenuIconSplitLeft[] = "split-left";
inline constexpr char kMenuIconSplitTop[] = "split-top";
inline constexpr char kMenuIconSplitBottom[] = "split-bottom";
inline constexpr char kMenuShare[] = "tabs.share";
// Share > one of macOS's sharing services, by its index: "tabs.share:2".
inline constexpr char kMenuShareService[] = "tabs.share:";
inline constexpr char kMenuMoveToNewSpace[] = "tabs.moveTo.newSpace";
// A row's Tab Group ▸ and Container ▸, a group's own menu and a space's Default Container ▸
//. Ids that end in ":" take a group, container or color.
inline constexpr char kMenuGroup[] = "tabs.group";
inline constexpr char kMenuGroupNew[] = "tabs.group.new";
inline constexpr char kMenuGroupLeave[] = "tabs.group.leave";
inline constexpr char kMenuGroupPick[] = "tabs.group:";
inline constexpr char kMenuBulkGroup[] = "tabs.bulk.group";
inline constexpr char kMenuContainer[] = "tabs.container";
inline constexpr char kMenuContainerNone[] = "tabs.container.none";
inline constexpr char kMenuContainerNew[] = "tabs.container.new";
inline constexpr char kMenuContainerSite[] = "tabs.container.site";
inline constexpr char kMenuContainerPick[] = "tabs.container:";
inline constexpr char kMenuGroupRename[] = "group.rename";
inline constexpr char kMenuGroupColor[] = "group.color";
inline constexpr char kMenuGroupColorPick[] = "group.color:";
inline constexpr char kMenuGroupNewTab[] = "group.newTab";
inline constexpr char kMenuGroupUngroup[] = "group.ungroup";
inline constexpr char kMenuGroupClose[] = "group.close";
inline constexpr char kMenuSpaceContainer[] = "space.container";
inline constexpr char kMenuSpaceContainerNone[] = "space.container.none";
inline constexpr char kMenuSpaceContainerPick[] = "space.container:";
// Add to Split View takes 2 to 4 tabs.
inline constexpr size_t kMaxSplitTabs = 4;

struct MenuItem {
  MenuItem();
  MenuItem(const MenuItem&);
  MenuItem& operator=(const MenuItem&);
  MenuItem(MenuItem&&);
  MenuItem& operator=(MenuItem&&);
  ~MenuItem();

  static MenuItem Item(std::string id, std::string label, bool enabled = true);
  static MenuItem Separator();
  static MenuItem Submenu(std::string id,
                          std::string label,
                          std::vector<MenuItem> items);
  // An item that shows the key of a command of the key table (command_table.h) at its right edge.
  static MenuItem Keyed(std::string id,
                        std::string label,
                        std::string command,
                        bool enabled = true);
  // The Option alternate of the item before it: macOS shows it in that item's place while Option is held.
  static MenuItem Alternate(std::string id,
                            std::string label,
                            bool enabled = true);
  // An item the menu draws with a checkmark when `checked` (a submenu's current choice).
  static MenuItem Check(std::string id,
                        std::string label,
                        bool checked,
                        bool enabled = true);

  bool separator = false;
  std::string id;
  std::string label;
  bool enabled = true;
  std::vector<MenuItem> submenu;
  // The key table command whose accelerator the item shows; empty for none.
  std::string keys;
  bool alternate = false;
  bool checked = false;
  // The glyph the native menu draws before the label: a window outline with a + on that side
  // (kMenuIconSplitRight and the others); empty for none.
  std::string icon;
};

// A Move To destination: a space with its top-level folders, in sidebar order.
struct MoveToSpace {
  MoveToSpace();
  MoveToSpace(const MoveToSpace&);
  MoveToSpace& operator=(const MoveToSpace&);
  ~MoveToSpace();

  std::string id;
  std::string name;
  std::vector<std::pair<std::string, std::string>> folders;  // id, name
};

// A Move To pick: Favorites, a space's Pinned or Today, or one of its top-level folders.
struct MoveToPick {
  enum class Kind { kFavorite, kPinned, kToday, kFolder };
  Kind kind = Kind::kFavorite;
  std::string space_id;
  std::string folder_id;
};

std::string MoveToId(const MoveToPick& pick, std::string_view prefix);
std::optional<MoveToPick> ParseMoveTo(std::string_view id,
                                      std::string_view prefix);

// Move To > Favorites, then each space > Pinned, Today and its top-level folders: two submenu levels. The row's own
// place is disabled; the multi-select menu passes no node and kMenuBulkMoveTo.
// A row's Move to: one item per space (the row keeps its section there; a favorite goes to the space's Pinned), the
// row's own space disabled, then New Space….
std::vector<MenuItem> RowMoveToItems(const TabNode& node,
                                     const std::vector<MoveToSpace>& spaces);
std::vector<MenuItem> MoveToItems(const TabNode* node,
                                  const std::vector<MoveToSpace>& spaces,
                                  bool favorites_full,
                                  std::string_view prefix);

// The id and name of a group or a container.
using MenuChoices = std::vector<std::pair<std::string, std::string>>;

struct RowMenuInput {
  RowMenuInput();
  RowMenuInput(const RowMenuInput&);
  RowMenuInput& operator=(const RowMenuInput&);
  ~RowMenuInput();

  TabNode node;
  bool off_pinned = false;
  std::vector<MoveToSpace> spaces;
  bool favorites_full = false;
  // Whether the page plays sound now: Mute is off while it is silent and not muted.
  bool audible = false;
  // A favorite's Show Unread Badge check.
  bool unread_badge = true;
  // The page's title carries an unread count ("(3) Inbox"): only then does a favorite's menu list Show Unread Badge
  //.
  bool has_unread = false;
  // macOS's sharing services for the row's link (Share ▸), by name; empty leaves Share with Copy Link only.
  std::vector<std::string> share_services;
  // Today rows the three bulk archive items would take.
  size_t above = 0;
  size_t below = 0;
  size_t others = 0;
  // The groups of the row's space, and the containers of its profile.
  MenuChoices groups;
  MenuChoices containers;
  // The page's site, the name of the container it always opens in or would, and whether that rule exists. An empty
  // name leaves the item out.
  std::string site;
  std::string site_container;
  bool site_ruled = false;
};

// Tab Group ▸ New Group, the space's groups (the row's own checked), Remove from Group.
MenuItem GroupSubmenu(const RowMenuInput& input);
// Container ▸ None, the profile's containers (`current` checked), New Container.
MenuItem ContainerSubmenu(const MenuChoices& containers,
                          const std::optional<std::string>& current);
// A group header's menu: Rename…, Color ▸, New Tab in Group, Ungroup, Close Group.
std::vector<MenuItem> GroupMenuItems(const TabGroup& group);
// A space's Default Container ▸; empty while the profile has no container.
std::vector<MenuItem> SpaceContainerItems(const MenuChoices& containers,
                                          const std::string& current);

// The row menu of a tab, in a fixed order for its kind. Favorite tiles have no Rename, anchored rows get Edit Pinned
// Page; Today rows have no Pin item (⌘D, a drag or Move to pins them) and end with Archive Tab and Archive Tabs Below,
// whose Option alternates are Archive Other Tabs and Archive Tabs Above.
std::vector<MenuItem> RowMenuItems(const RowMenuInput& input);
// The row menu of a private window's page: Copy Link, Rename, Duplicate, Mute and Close. A private window keeps no
// rows, so it has no Pin, Favorites, Move To or Archive.
// `spaces`: a Blank Window's row moves to one of them, and all of the window's `count` tabs with it.
std::vector<MenuItem> PrivateRowMenuItems(
    const std::string& url,
    bool muted,
    const std::vector<MoveToSpace>& spaces = {},
    size_t count = 1);
// Archive N Tabs, Move N Tabs To, Add to Split View (2 to 4, while split view can take them), New Group with N Tabs
// (off while all are favorites), Container ▸, the two copies, Close N Tabs.
std::vector<MenuItem> MultiMenuItems(size_t count,
                                     const std::vector<MoveToSpace>& spaces,
                                     bool favorites_full,
                                     bool can_split,
                                     bool can_group = true,
                                     const MenuChoices& containers = {});
// The folder menu: Share Folder…, New Nested Folder… while below the depth cap, Turn "name" into Space,
// the two link copies while the folder holds tabs, the icon items, Rename…, Duplicate, Move to (one item per space),
// Delete.
std::vector<MenuItem> FolderMenuItems(const TabNode& folder,
                                      bool can_nest,
                                      bool has_tabs,
                                      const std::vector<MoveToSpace>& spaces);
// New Tab, New Folder, and Paste and Go while the clipboard holds text.
std::vector<MenuItem> EmptyMenuItems(bool can_paste);
// The bottom bar's + menu: New Space, New Folder, New Canvas and New Site Tweak (both off), New Split, New Tab.
std::vector<MenuItem> NewMenuItems();
// The narrow top row's "..." menu: Reload (Stop while the page loads) and Toggle Sidebar, the two controls it folds
// away.
std::vector<MenuItem> MoreMenuItems(bool loading = false);
// The reload button's right-click menu: Reload, Hard Reload, Refresh Without Cache (checked while every reload of
// the site is a hard one), a separator, Clear Cache and Refresh, Clear Cookies and Refresh. All but the first two need a
// site (`has_site`).
std::vector<MenuItem> ReloadMenuItems(bool has_site, bool no_cache = false);
// The address's right-click menu, in the sidebar's pill or the toolbar's field: Copy URL, Copy URL as Markdown (both
// need a site), a separator, Capture…, Capture Full Page, Notify Me of Changes (Stop Notifying Me of Changes on a
// watched page), Manage Extensions…, a separator, Show or Hide Full URL while the toolbar shows
// (the sidebar's pill never has room for it), and Show as Toolbar or Hide Toolbar.
std::vector<MenuItem> AddressMenuItems(bool has_site,
                                       bool toolbar_shown,
                                       bool full_url,
                                       bool can_watch,
                                       bool watched);
// The Developer Mode strip's split button: Add Right Split, Add Left Split, a separator, Add Top Split, Add Bottom
// Split, each with the window glyph of its side. A split on screen only grows along its own axis, so with a
// side-by-side split shown Add Top and Add Bottom Split are dimmed, and with a stacked one Add Right and Add Left
// Split. Without `can_add` (Add Split View refused: a window without rows, or no row shown) every item is dimmed.
std::vector<MenuItem> SplitMenuItems(bool side_by_side_shown = false,
                                     bool stacked_shown = false,
                                     bool can_add = true);

// Ids of the enabled leaves: only those may run.
std::vector<std::string> EnabledLeaves(const std::vector<MenuItem>& items);

// Whether focus goes back to the page once a menu has closed: not while the pick starts a rename, and not when it
// opened the command bar (the split menu's Add Right Split and the others) or a dialog (Delete Space), which take the
// keys at once.
bool FocusPageAfterMenu(bool renaming, bool overlay_open);

}  // namespace clu

#endif  // CLU_BROWSER_MODEL_CLU_MENU_ITEMS_H_
