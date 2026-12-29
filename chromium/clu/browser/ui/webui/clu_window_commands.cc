// Copyright 2026 The Rio Authors. All rights reserved.

// CluWindowState's commands: the key table, the main menu and the command bar's palette rows all run
// through DispatchCommand().

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <vector>

#include "base/files/file_path.h"
#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/stringprintf.h"
#include "base/values.h"
#include "build/build_config.h"
#include "base/strings/utf_string_conversions.h"
#include "base/system/sys_info.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/browsing_data/chrome_browsing_data_remover_constants.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/chrome_pages.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/sharing_hub/sharing_hub_window_controller.h"
#include "chrome/browser/ui/singleton_tabs.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "chrome/common/chrome_paths.h"
#include "chrome/common/webui_url_constants.h"
#include "clu/browser/command/clu_copy_url.h"
#include "clu/browser/commands/clu_command_routes.h"
#include "clu/browser/commands/clu_shortcuts.h"
#include "clu/browser/data/clu_browsing_data.h"
#include "clu/browser/model/clu_container_partitions.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/model/clu_page_state.h"
#include "clu/browser/model/clu_tab_node.h"
#include "clu/browser/model/clu_tab_rules.h"
#include "clu/browser/model/clu_tab_tree.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/webui/clu_browser_pages.h"
#include "clu/browser/ui/webui/clu_crash_notice.h"
#include "clu/browser/ui/webui/clu_default_browser.h"
#include "clu/browser/ui/webui/clu_framed_capture.h"
#include "clu/browser/ui/webui/clu_full_page_capture.h"
#include "clu/browser/ui/webui/clu_mini_windows.h"
#include "clu/browser/ui/webui/clu_overlay_rects.h"
#include "clu/browser/ui/webui/clu_page_watch.h"
#include "clu/browser/ui/webui/clu_peek.h"
#include "clu/browser/ui/webui/clu_platform_handler.h"
#include "clu/browser/ui/webui/clu_settings_window.h"
#include "clu/browser/ui/webui/clu_space_actions.h"
#include "clu/browser/ui/webui/clu_space_menu.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "clu/browser/ui/webui/clu_tab_menu.h"
#include "clu/browser/ui/webui/clu_text_recognizer.h"
#include "clu/browser/ui/webui/clu_url_policy.h"
#include "clu/browser/ui/webui/clu_window_reading.h"
#include "clu/browser/ui/webui/clu_window_site.h"
#include "clu/browser/ui/webui/clu_window_multitask.h"
#include "clu/browser/ui/webui/clu_window_sidebar_peek.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "clu/browser/updater/clu_update_service.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/common/clu_urls.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "ui/base/base_window.h"
#include "components/policy/core/common/policy_pref_names.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/browsing_data_remover.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/reload_type.h"
#include "components/prefs/pref_service.h"
#include "ui/accessibility/platform/ax_platform.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/ui_base_types.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "ui/gfx/geometry/size.h"
#include "ui/views/controls/webview/webview.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_MAC)
#include "clu/browser/ui/webui/clu_share_services.h"
#include "clu/browser/ui/webui/clu_space_menu_icon.h"
#endif

namespace clu {

namespace {

constexpr base::TimeDelta kCaptureWait = base::Seconds(5);
// The visible part of the topmost image at a point, in the page view's own pixels, or null. Boxes that clip it (a
// carousel) cut it too.
constexpr char kImageBoundsScript[] = R"js((() => {
  const scale = innerWidth / %d, x = %d * scale, y = %d * scale;
  const seen = new Set();
  const find = (root) => {
    seen.add(root);
    for (const e of root.elementsFromPoint(x, y)) {
      if (e.matches('img, image, svg, canvas, input[type="image"]')) return e;
      const inner = e.shadowRoot && !seen.has(e.shadowRoot) && find(e.shadowRoot);
      if (inner) return inner;
    }
    return null;
  };
  const image = find(document);
  if (!image) return null;
  let { left, top, right, bottom } = image.getBoundingClientRect();
  const cut = (l, t, r, b) => {
    left = Math.max(left, l); top = Math.max(top, t);
    right = Math.min(right, r); bottom = Math.min(bottom, b);
  };
  cut(0, 0, innerWidth, innerHeight);
  for (let p = image.parentElement; p; p = p.parentElement) {
    if (getComputedStyle(p).overflow === 'visible' || p === document.documentElement || p === document.body) continue;
    const box = p.getBoundingClientRect();
    cut(box.left, box.top, box.right, box.bottom);
  }
  return [left, top, right - left, bottom - top].map((v) => v / scale);
})())js";

// kImageBoundsScript's answer inside a view of `size`; nullopt for none, junk, or an image too small to be one.
std::optional<gfx::Rect> ImageBounds(const base::Value& value,
                                     const gfx::Size& size) {
  const base::ListValue* list = value.GetIfList();
  if (!list || list->size() != 4u) {
    return std::nullopt;
  }
  std::array<double, 4> at = {};
  for (size_t i = 0; i < 4u; ++i) {
    at[i] = (*list)[i].GetIfDouble().value_or(0);
  }
  gfx::Rect rect = gfx::ToEnclosedRect(gfx::RectF(at[0], at[1], at[2], at[3]));
  rect.Intersect(gfx::Rect(size));
  return rect.width() >= 2 && rect.height() >= 2 ? std::optional(rect)
                                                 : std::nullopt;
}

constexpr base::TimeDelta kCopyToast = base::Milliseconds(1500);
// Long enough to read where the list is.
constexpr base::TimeDelta kWatchToast = base::Seconds(3);

// N of `prefix`N for N in 1..9 (tabs.goto3 gives 3), else 0.
int DigitAfter(std::string_view id, std::string_view prefix) {
  if (id.size() != prefix.size() + 1 || !id.starts_with(prefix)) {
    return 0;
  }
  const char digit = id.back();
  return digit >= '1' && digit <= '9' ? digit - '0' : 0;
}

// The appearance.mode of View ▸ Appearance's `id`, or empty for another command.
std::string_view AppearanceModeFor(std::string_view id) {
  if (id == "theme.appearanceAuto") {
    return "auto";
  }
  if (id == "theme.appearanceLight") {
    return "light";
  }
  if (id == "theme.appearanceDark") {
    return "dark";
  }
  return std::string_view();
}

// Folders nest at most a few deep (TreeError::kTooDeep); a corrupt parent chain stops here.
constexpr int kMaxFolderWalk = 16;

// Rio's page about spaces and profiles, the Profiles intro's Learn more..
constexpr char kProfilesHelpUrl[] =
    "https://riobrowser.app/blog/spaces-and-profiles";

// Rio's download link, what the Library rail's share button shares.
constexpr char16_t kRioDownloadUrl[] = u"https://riobrowser.app/download";

// The tab rows of `ids` and of the folders among them, depth first.
void CollectTabs(const CluTabTree& tree,
                 const std::vector<std::string>& ids,
                 int depth,
                 std::vector<const TabNode*>& out) {
  if (depth > kMaxFolderWalk) {
    return;
  }
  for (const std::string& id : ids) {
    const TabNode* node = tree.Get(id);
    if (!node) {
      continue;
    }
    if (node->is_folder()) {
      CollectTabs(tree, tree.Children(id), depth + 1, out);
    } else {
      out.push_back(node);
    }
  }
}

// Opens the Pinned section and every folder above pinned row `id`, so the sidebar's list shows its row.
void OpenRowAncestors(CluModelService& m, const std::string& id) {
  const TabNode* node = m.tree().Get(id);
  if (!node || node->section != Section::kPinned) {
    return;
  }
  CluTabTree& tree = m.mutable_tree();
  bool changed = false;
  if (tree.SpaceState(node->space_id).pinned_collapsed) {
    tree.MutableSpaceState(node->space_id).pinned_collapsed = false;
    changed = true;
  }
  std::string parent = node->parent_id;
  for (int depth = 0; !parent.empty() && depth < kMaxFolderWalk; ++depth) {
    const TabNode* folder = tree.Get(parent);
    if (!folder) {
      break;
    }
    if (folder->collapsed) {
      tree.Mutable(parent)->collapsed = false;
      changed = true;
    }
    parent = folder->parent_id;
  }
  if (changed) {
    m.Commit();
  }
}

}  // namespace

bool CluWindowState::RunCommand(std::string_view id) {
  return DispatchCommand(id, /*run=*/true, /*from_key=*/false);
}

bool CluWindowState::RunKeyCommand(std::string_view id) {
  return DispatchCommand(id, /*run=*/true, /*from_key=*/true);
}

bool CluWindowState::CanRunCommand(std::string_view id) {
  return DispatchCommand(id, /*run=*/false, /*from_key=*/false);
}

void CluWindowState::OpenSiteControls(const gfx::Rect& anchor) {
  site().OpenSiteControls(anchor);
}

bool CluWindowState::ReloadsWithoutCache() {
  tabs::TabInterface* tab = ActiveTab();
  return tab && site_->ReloadsWithoutCache(tab->GetContents());
}

std::optional<bool> CluWindowState::PeekPageCommand(std::string_view id,
                                                    bool run) {
  return multitask_->has_peek() ? multitask_->peek().RunPageCommand(id, run)
                                : std::nullopt;
}

bool CluWindowState::PreHandlePeekChromeMouseEvent(
    const blink::WebMouseEvent& event) {
  return multitask_ && multitask_->peek().PreHandlePress(
                           CluPeek::PressOn::kChrome, event);
}

bool CluWindowState::DispatchCommand(std::string_view id,
                                     bool run,
                                     bool from_key) {
  // The page usually has the keyboard, so the frame never sees the shortcut its tooltip names: running any command
  // takes the pill away.
  if (run && hover_surface_ && hover_surface_->surface == "tooltip") {
    HideHoverNow();
  }
  // With `run` false this only answers whether it would run: every branch decides before it acts. Split view, an open
  // Peek and the Mini window come first: Cmd+W closes a Peek, page commands act on a focused
  // Peek, a Mini window runs its own variant.
  if (std::optional<bool> multitask = multitask_->Dispatch(id, run)) {
    return *multitask;
  }
  // A pinned tab's or favorite's own key (Settings, Shortcuts), in windows of its profile: its space shows, then it.
  if (id.starts_with(kTabShortcutPrefix)) {
    const std::string row(id.substr(kTabShortcutPrefix.size()));
    CluModelService* m = is_private() ? nullptr : model();
    const TabNode* node = m ? m->tree().Get(row) : nullptr;
    if (!node || !node->is_tab()) {
      return false;
    }
    return !run || ActivateRow(row);
  }
  if (id == "commandbar.newTab" || id == "commandbar.editUrl") {
    if (run) {
      OpenCommandBar(id == "commandbar.newTab" ? CommandBarMode::kNewTab
                                               : CommandBarMode::kEditUrl);
    }
    return true;
  }
  // The assistant's prompt, while the bar has its Ask row (Settings, AI features).
  if (id == "commandbar.ask") {
    CluAppSettings* settings = CluAppSettings::Get();
    if (!settings || !settings->GetBool(kAiAskRowKey)) {
      return false;
    }
    if (run) {
      OpenCommandBar(CommandBarMode::kAsk);
    }
    return true;
  }
  if (id == "sidebar.toggle") {
    if (run) {
      shell_->ToggleSidebar();
    }
    return true;
  }
  if (id == "shell.focusMode") {
    if (run) {
      shell_->ToggleFocusMode();
    }
    return true;
  }
  if (id == "shell.toolbar") {
    if (run) {
      shell_->ToggleToolbar();
    }
    return true;
  }
  if (id == "edit.copyUrl" || id == "edit.copyUrlMarkdown") {
    // Always runs: a page with nothing to share says so in a toast.
    if (run) {
      CopyUrl(std::nullopt, id == "edit.copyUrlMarkdown");
    }
    return true;
  }
  // Paste and Go: always runs, as an empty clipboard says so in a toast. A private window keeps no rows.
  if (id == "edit.pasteAndGo") {
    if (is_private() || !model()) {
      return false;
    }
    if (run) {
      tab_menu().PasteAndGoFromClipboard();
    }
    return true;
  }
  // Move Tab to Space N, in switcher order; the row's own space and a space that isn't there do nothing.
  if (const int number = DigitAfter(id, "tabs.moveToSpace")) {
    const std::vector<std::string> order =
        CluSpacesService::Get()->list().Order();
    if (static_cast<size_t>(number) > order.size() ||
        !space_actions::CanMoveActiveRowTo(this, order[number - 1])) {
      return false;
    }
    if (run) {
      space_actions::MoveActiveRowTo(this, order[number - 1]);
    }
    return true;
  }
  // View ▸ Collapse Pinned Tabs for the window's space.
  if (id == "tabs.collapsePinned") {
    CluModelService* m = model();
    if (!m || is_private() || !m->FindSpace(space_id())) {
      return false;
    }
    if (run) {
      SpaceTabState& state = m->mutable_tree().MutableSpaceState(space_id());
      state.pinned_collapsed = !state.pinned_collapsed;
      m->Commit();
    }
    return true;
  }
  // View ▸ Appearance ▸ Automatic, Light, Dark: the app's appearance.mode, as Settings sets it.
  if (const std::string_view mode = AppearanceModeFor(id); !mode.empty()) {
    CluAppSettings* settings = CluAppSettings::Get();
    if (!settings) {
      return false;
    }
    if (run) {
      settings->SetGlobal("appearance.mode", base::Value(mode));
    }
    return true;
  }
  // Tabs ▸ New Folder…: the space menu's New Folder for the window's space, then its row enters rename.
  if (id == "tabs.newFolder") {
    CluModelService* m = model();
    if (!m || is_private() || !m->FindSpace(space_id())) {
      return false;
    }
    if (run) {
      const std::optional<std::string> folder =
          space_menu().RunSpaceItem(space_id(), CluSpaceMenu::kNewFolder);
      if (!folder) {
        return false;
      }
      AskSidebar("rename", *folder);
      // A menu pick leaves the keyboard where it was, usually the page; the rename field needs it. The floating
      // sidebar takes it when its rename field holds it.
      if (!sidebar_request_->floating) {
        FocusFrame();
      }
    }
    return true;
  }
  // Tabs ▸ Rename Current Item: the active row enters rename in the sidebar, which takes the keyboard as for New
  // Folder…. Only a Today or Pinned row has a rename field: a favorite tile and a tab in a split show none, so for
  // them the item is unavailable and the keyboard stays on the page. A pinned row in a closed Pinned section or folder
  // shows first, as Reveal Tab in Sidebar shows it.
  if (id == "tabs.renameCurrent") {
    const std::string row = ActiveRowId();
    if (row.empty()) {
      return false;
    }
    CluModelService* m = model();
    if (m && !is_private() &&
        !HasInlineRename(m->tree().Get(row), m->SplitOf(row) != nullptr)) {
      return false;
    }
    if (run) {
      if (m && !is_private()) {
        OpenRowAncestors(*m, row);
      }
      AskSidebar("rename", row);
      if (!sidebar_request_->floating) {
        FocusFrame();
      }
    }
    return true;
  }
  // Tabs ▸ Reveal Tab in Sidebar: the sidebar shows, the active row's Pinned section and folders open, and the row
  // scrolls into view.
  if (id == "tabs.reveal") {
    const std::string row = ActiveRowId();
    if (row.empty()) {
      return false;
    }
    if (run) {
      if (CluModelService* m = model()) {
        OpenRowAncestors(*m, row);
      }
      AskSidebar("reveal", row);
    }
    return true;
  }
  // Tabs ▸ Reset all tabs in this Space: every pinned row of the window's space that left its pinned URL goes back to
  // it. Nothing to reset leaves the item disabled.
  if (id == "tabs.resetAll") {
    CluModelService* m = model();
    if (!m || is_private()) {
      return false;
    }
    std::vector<const TabNode*> pinned;
    CollectTabs(m->tree(), m->tree().Pinned(space_id()), 0, pinned);
    std::vector<std::string> off;
    for (const TabNode* node : pinned) {
      content::WebContents* contents = m->FindContents(node->id);
      if (node->pinned_url &&
          IsOffPinned(contents ? PageUrl(contents) : node->url,
                      node->pinned_url)) {
        off.push_back(node->id);
      }
    }
    if (off.empty()) {
      return false;
    }
    if (run) {
      for (const std::string& row_id : off) {
        ResetToPinned(row_id);
      }
    }
    return true;
  }
  if (id == "tabs.close") {
    if (!run) {
      return true;
    }
    // An open overlay surface closes first.
    if (!CloseTopOverlay()) {
      CloseRowCommand(std::nullopt);
    }
    return true;
  }
  if (const int number = DigitAfter(id, "tabs.goto")) {
    if (run) {
      GotoRow(number);
    }
    return true;
  }
  if (id == "tabs.next" || id == "tabs.prev") {
    if (run) {
      StepRow(id == "tabs.next" ? 1 : -1);
    }
    return true;
  }
  if (id == "platform.checkForUpdates") {
    // Listed, enabled and runnable only in a build that updates.
    if (!CluUpdateService::Get().available()) {
      return false;
    }
    if (run) {
      CheckForUpdatesFrom(*this);
    }
    return true;
  }
  // Help ▸ Troubleshooting: Reveal Rio Data shows the data folder in Finder, Copy Rio Info copies the versions
  // a bug report needs. Help ▸ Essential Keyboard Shortcuts opens Settings at Shortcuts.
  if (id == "platform.showLogs") {
    base::FilePath dir;
    if (!base::PathService::Get(chrome::DIR_USER_DATA, &dir)) {
      return false;
    }
    if (run) {
      platform_util::ShowItemInFolder(profile(), dir);
    }
    return true;
  }
  if (id == "platform.copyDiagnostics") {
    if (run) {
      const std::string info = base::StrCat(
          {"Rio ", FullVersion(), "\nmacOS ",
           base::SysInfo::OperatingSystemVersion(), " (",
           base::SysInfo::OperatingSystemArchitecture(), ")"});
      {
        ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
        writer.WriteText(base::UTF8ToUTF16(info));
      }
      ShowToast("Copied Rio Info", std::nullopt, kCopyToast);
    }
    return true;
  }
  if (id == "platform.shortcuts") {
    if (run) {
      return OpenAppSettings("shortcuts");
    }
    return true;
  }
  // Rio ▸ Set as Default Browser: macOS asks the user. Rio already the default, or a build macOS can't name, says so
  // in a toast.
  if (id == "platform.setDefaultBrowser") {
    if (run) {
      CluDefaultBrowser::Get().Request(base::BindOnce(
          [](base::WeakPtr<CluWindowState> window, std::string_view status) {
            if (!window) {
              return;
            }
            if (status == "already-default") {
              window->ShowToast("Rio is your default browser", std::nullopt,
                                kCopyToast);
            } else if (status == "not-packaged") {
              window->ShowToast(
                  "Install Rio in Applications to make it your default "
                  "browser",
                  std::nullopt, kCopyToast);
            }
          },
          GetWeakPtr()));
    }
    return true;
  }
  // Help ▸ Contact the Team: the issue form as a Today tab, like the command bar's help row. A private window has
  // no rows.
  if (id == "platform.contactTeam") {
    if (!model() || is_private()) {
      return false;
    }
    if (run) {
      return CreateRow(GURL(kCluContactUrl), space_id_, /*activate=*/true)
          .has_value();
    }
    return true;
  }
  // Help ▸ Report a Problem… and the crash card's Report: the same form with Rio's and macOS's versions filled in.
  if (id == "platform.reportProblem") {
    if (!model() || is_private()) {
      return false;
    }
    if (run) {
      return CreateRow(ReportProblemUrl(), space_id_, /*activate=*/true)
          .has_value();
    }
    return true;
  }
  // Window ▸ Stay On Top: the window floats above normal windows until chosen again.
  if (id == "window.stayOnTop") {
    ui::BaseWindow* window = browser()->GetWindow();
    if (!window) {
      return false;
    }
    if (run) {
      window->SetZOrderLevel(
          window->GetZOrderLevel() == ui::ZOrderLevel::kFloatingWindow
              ? ui::ZOrderLevel::kNormal
              : ui::ZOrderLevel::kFloatingWindow);
    }
    return true;
  }
  if (id == "window.newPrivate") {
    if (run) {
      space_actions::OpenPrivateWindow(profile());
    }
    return true;
  }
  if (id == "window.newBlank") {
    if (run) {
      space_actions::OpenBlankWindow(profile());
    }
    return true;
  }
  // A private window has no spaces: Chromium's own commands run there.
  if ((id.starts_with("spaces.") || id.starts_with("profiles.")) &&
      (is_private() || !model())) {
    return false;
  }
  if (const int number = DigitAfter(id, "spaces.goto")) {
    // Space N exists, in switcher order across profiles.
    if (static_cast<size_t>(number) >
        CluSpacesService::Get()->list().spaces().size()) {
      return false;
    }
    if (run) {
      space_actions::SwitchWindow(this, SwitchTarget{.index = number - 1});
    }
    return true;
  }
  if (id == "spaces.next" || id == "spaces.prev") {
    const SwitchTarget target{.step = id == "spaces.next" ? 1 : -1};
    if (!run) {
      // No wrap at either end: the bar and the menu offer it only when a space lies that way, so never in a window
      // with one space. The chord stays the window's either way.
      return ResolveSwitch(CluSpacesService::Get()->list().Order(), space_id_,
                           target)
          .has_value();
    }
    space_actions::SwitchWindow(this, target);
    return true;
  }
  // Spaces ▸ Rename Space: the space menu's Rename Space… for the window's space; the docked sidebar shows and its
  // header enters rename.
  if (id == "spaces.renameSpace") {
    if (is_private() || !model() || !model()->FindSpace(space_id())) {
      return false;
    }
    if (run) {
      if (!space_menu().RunSpaceItem(space_id(), CluSpaceMenu::kRename)) {
        return false;
      }
      // The header's rename field takes the keyboard, so the docked sidebar answers even when the floating one is
      // open.
      ShowDockedSidebar();
      AskSidebar("renameSpace", space_id());
      FocusFrame();
    }
    return true;
  }
  // Spaces ▸ Change Profile ▸ lists the profiles (CommandChoices); run as a command, it opens the space's form with
  // its Profile list.
  if (id == "spaces.newSpace" || id == "spaces.editSpace" ||
      id == "spaces.changeProfile" || id == "spaces.manageSpaces" ||
      id == "profiles.newProfile") {
    if (run) {
      if (id == "profiles.newProfile") {
        OpenSpaceEditor(std::nullopt, "profiles");
      } else if (id == "spaces.manageSpaces") {
        // As the space menu's Manage Spaces….
        OpenSpaceEditor(space_id_, "profiles");
      } else {
        OpenSpaceEditor(id != "spaces.newSpace"
                            ? std::optional<std::string>(space_id_)
                            : std::nullopt,
                        "space");
      }
    }
    return true;
  }
  if (id == "archive.mruNext" || id == "archive.mruPrev") {
    if (run) {
      const int direction = id == "archive.mruNext" ? 1 : -1;
      // Only the held chord ends with a Control key-up; a menu or palette pick would leave the switcher up until
      // the next key.
      if (from_key) {
        switcher_->Start(direction);
        UpdateEventMonitor();
      } else {
        switcher_->Jump(direction);
      }
    }
    return true;
  }
  // A private window keeps no archive: Chromium's own commands run there.
  if (id.starts_with("archive.") && !model()) {
    return false;
  }
  if (id == "archive.reopenClosed" || id == "archive.clearToday" ||
      id == "archive.undoClear" || id == "archive.open") {
    if (!run) {
      return true;
    }
    if (id == "archive.reopenClosed") {
      ReopenClosed();
    } else if (id == "archive.clearToday") {
      ClearToday(std::nullopt);
    } else if (id == "archive.undoClear") {
      model()->UndoClear();
    } else {
      SetArchivePanel(!archive_panel_);
    }
    return true;
  }

  // Cmd+Shift+J and the sidebar's downloads button open Chromium's downloads bubble on
  // CluAnchorView, or chrome://downloads when it has nothing to list.
  if (id == "downloads.open") {
    if (run) {
      ShowDownloadsUi(browser_.get());
    }
    return true;
  }
  // View ▸ Clear Cookies, Cache, and Site Data and Refresh: the shown site's data only, then the page
  // reloads from the network.
  if (id == "page.clearCookiesAndRefresh" ||
      id == "page.clearCacheAndRefresh" ||
      id == "page.clearSiteDataAndRefresh") {
    tabs::TabInterface* shown = ActiveTab();
    content::WebContents* contents = shown ? shown->GetContents() : nullptr;
    const GURL url = contents ? contents->GetLastCommittedURL() : GURL();
    if (!IsWebUrl(url)) {
      return false;
    }
    if (run) {
      const uint64_t mask =
          id == "page.clearCookiesAndRefresh"
              ? content::BrowsingDataRemover::DATA_TYPE_COOKIES
          : id == "page.clearSiteDataAndRefresh"
              ? chrome_browsing_data_remover::DATA_TYPE_SITE_DATA |
                    content::BrowsingDataRemover::DATA_TYPE_CACHE
              : content::BrowsingDataRemover::DATA_TYPE_CACHE;
      ClearSiteData(
          profile(), url, mask, ContainerOfPage(contents),
          base::BindOnce(
              [](base::WeakPtr<content::WebContents> page) {
                if (page) {
                  page->GetController().Reload(
                      content::ReloadType::BYPASSING_CACHE, false);
                }
              },
              contents->GetWeakPtr()));
    }
    return true;
  }
  // Site Permissions…: Chromium's settings page for the site the window shows.
  if (id == "permissions.openSite") {
    tabs::TabInterface* shown = ActiveTab();
    const GURL url =
        shown ? shown->GetContents()->GetLastCommittedURL() : GURL();
    if (!IsWebUrl(url)) {
      return false;
    }
    if (run) {
      chrome::ShowSiteSettings(browser_.get(), url);
    }
    return true;
  }
  // The app settings window opens from any Rio window, a private one too; Browser
  // Settings is Chromium's own page.
  if (id == "settings.open" || id == "settings.browser") {
    if (run) {
      return id == "settings.open"
                 ? OpenAppSettings(std::string_view())
                 : OpenBrowserSettings(BrowserPageUrl(std::nullopt));
    }
    return true;
  }
  // Import from Google Chrome, and the import from another browser, open the Chrome import itself
  // (#import-chrome, General with the Chrome import first), never General alone; Import from Arc opens General with
  // its import card open (#import-arc).
  if (id == "settings.import" || id == "settings.importChrome") {
    return run ? OpenAppSettings("import-chrome") : true;
  }
  if (id == "settings.importArc") {
    return run ? OpenAppSettings("import-arc") : true;
  }
  // History, Settings and Clear Browsing Data are Clu's own in a window with rows (focus-or-open in the window's
  // space, Clu's settings page, Clu's dialog with the archive box), and Edit Theme opens the picker. A private window
  // keeps no rows: Chromium's own commands run there (History and Settings open in a regular window).
  if (id == "history.open" || id == "browsingData.open" ||
      id == "theme.editTheme") {
    if (is_private() || !model()) {
      return false;
    }
    if (run) {
      if (id == "history.open") {
        OpenInternalPage(GURL(chrome::kChromeUIHistoryURL));
      } else if (id == "browsingData.open") {
        OpenPrompt("clear-data",
                   base::DictValue().Set("profileId", state_profile_id()));
      } else {
        OpenThemePicker(space_id_, std::nullopt);
      }
    }
    return true;
  }

  // File > Capture… is the Screenshot tile's region capture, Capture Visible Page the Developer Mode strip's button and
  // Capture with Background that picture framed and Capture Full Page the page down to its end; all answer a window with no page with a toast.
  if (id == "page.capture" || id == "page.captureVisible" ||
      id == "page.captureFramed" || id == "page.captureFullPage") {
    if (run && id == "page.captureFullPage") {
      std::ignore = CaptureFullPage();
    } else if (run) {
      std::ignore = TakeScreenshot(/*whole_page=*/id != "page.capture",
                                   /*framed=*/id == "page.captureFramed");
    }
    return true;
  }

  if (id == "page.watch") {
    return WatchPage(run);
  }

  // Chromium's own features (Find, Zoom, Print, Passwords, ...), when Chromium has them on now.
  if (const int native = ChromeCommandFor(id)) {
    if (!chrome::IsCommandEnabled(browser_, native)) {
      return false;
    }
    if (run) {
      chrome::ExecuteCommand(browser_, native);
    }
    return true;
  }

  // The rest acts on the row the window shows.
  const std::string active = ActiveRowId();
  tabs::TabInterface* tab = ActiveTab();
  if (active.empty()) {
    // Cmd+Shift+M with nothing to mute is still Clu's: let go, Chromium's key lookup would open the avatar menu.
    return from_key && id == "tabs.toggleMute";
  }
  if ((id == "tabs.togglePin" || id == "tabs.duplicate") && !model()) {
    // A private window keeps no rows: Duplicate is Chromium's own, and Cmd+D bookmarks as usual (the
    // Pin Tab item stays disabled).
    if (id == "tabs.duplicate") {
      if (!chrome::CanDuplicateTab(browser_)) {
        return false;
      }
      if (run) {
        chrome::DuplicateTab(browser_);
      }
      return true;
    }
    if (!from_key || !chrome::IsCommandEnabled(browser_, IDC_BOOKMARK_THIS_TAB)) {
      return false;
    }
    chrome::ExecuteCommand(browser_, IDC_BOOKMARK_THIS_TAB);
    return true;
  }
  if (id == "tabs.togglePin" || id == "tabs.duplicate") {
    if (run) {
      if (id == "tabs.togglePin") {
        std::ignore = TogglePin(active);
      } else {
        DuplicateRow(active);
      }
    }
    return true;
  }
  if (!tab) {
    return from_key && id == "tabs.toggleMute";
  }
  if (id == "tabs.toggleMute") {
    if (run) {
      SetRowMuted(active, !tab->GetContents()->IsAudioMuted());
    }
    return true;
  }
  if (id == "nav.back" || id == "nav.forward" || id == "nav.reload" ||
      id == "nav.hardReload" || id == "nav.stop") {
    if (!run) {
      return true;
    }
    if (id == "nav.back") {
      GoBack(tab);
    } else if (id == "nav.forward") {
      GoForward(tab);
    } else if (id == "nav.reload") {
      Reload(tab, /*bypass_cache=*/false);
    } else if (id == "nav.hardReload") {
      Reload(tab, /*bypass_cache=*/true);
    } else {
      StopLoading(tab);
    }
    return true;
  }
  // The blocker and Site tweaks.
  if (const std::optional<bool> site = site_->DispatchCommand(id, run)) {
    return *site;
  }
  if (const std::optional<bool> reading = reading_->DispatchCommand(id, run)) {
    return *reading;
  }
  return false;
}

std::optional<std::string> CluWindowState::CopyUrl(
    const std::optional<std::string>& tab_id,
    bool markdown) {
  tabs::TabInterface* tab = tab_id ? FindTab(*tab_id) : ActiveTab();
  content::WebContents* contents = tab ? tab->GetContents() : nullptr;
  const std::optional<std::string> url =
      contents ? ShareableUrl(contents->GetLastCommittedURL()) : std::nullopt;
  // Only web pages have a URL worth sharing; the clipboard stays as it was.
  if (!url) {
    ShowToast("No URL to copy", std::nullopt, kCopyToast);
    return std::nullopt;
  }
  // A renamed row links by its own name, as the bulk copy does.
  std::u16string title = contents->GetTitle();
  if (CluModelService* m = model()) {
    const TabNode* node = m->tree().Get(CluTabId::Get(contents));
    if (node && node->title_override && !node->title_override->empty()) {
      title = base::UTF8ToUTF16(*node->title_override);
    }
  } else if (const std::optional<std::string> name =
                 CluPageName::Get(contents)) {
    title = base::UTF8ToUTF16(*name);
  }
  const std::string text = markdown ? MarkdownLink(title, *url) : *url;
  {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
    // A private window's copy stays on this Mac and out of clipboard history, as Chromium's incognito copies do.
    if (profile()->IsOffTheRecord()) {
      writer.MarkAsOffTheRecord();
    }
    writer.WriteText(base::UTF8ToUTF16(text));
  }
  // The copy toast carries a share button.
  ShowToast(markdown ? "Copied link as Markdown" : "Copied Current URL",
            std::string(kShareToastAction), kCopyToast);
  return text;
}

void CluWindowState::CopyLinkAsMarkdown(const GURL& link,
                                        const std::u16string& text) {
  const std::optional<std::string> url = ShareableUrl(link);
  if (!url) {
    return;
  }
  {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
    // As CopyUrl(): a private window's copy stays out of clipboard history.
    if (profile()->IsOffTheRecord()) {
      writer.MarkAsOffTheRecord();
    }
    writer.WriteText(base::UTF8ToUTF16(MarkdownLink(text, *url)));
  }
  // No share button: that one shares the page, not the link.
  ShowToast("Copied link as Markdown", std::nullopt, kCopyToast);
}

void CluWindowState::ShareUrl(const std::optional<gfx::Rect>& anchor) {
  tabs::TabInterface* tab = ActiveTab();
  content::WebContents* contents = tab ? tab->GetContents() : nullptr;
  const std::optional<std::string> url =
      contents ? ShareableUrl(contents->GetLastCommittedURL()) : std::nullopt;
  if (!url) {
    ShowToast("No URL to share", std::nullopt, kCopyToast);
    return;
  }
  // The toast's share button sends no anchor: the picker points at the toast.
  const gfx::Rect at =
      anchor ? *anchor
             : ToastRect(shell_->layout().page_rect,
                         std::max<size_t>(1, toasts_.size()));
#if BUILDFLAG(IS_MAC)
  views::WebView* frame = shell_->frame_view();
  if (frame && ShowSharePicker(frame->web_contents(), at,
                               base::UTF8ToUTF16(*url))) {
    return;
  }
#endif
  ShowToast("Couldn't share this page", std::nullopt, kCopyToast);
}

void CluWindowState::ShareRio(const gfx::Rect& anchor) {
#if BUILDFLAG(IS_MAC)
  views::WebView* frame = shell_->frame_view();
  if (frame && ShowSharePicker(frame->web_contents(), anchor, kRioDownloadUrl)) {
    return;
  }
#endif
  ShowToast("Couldn't share Rio", std::nullopt, kCopyToast);
}

content::WebContents* CluWindowState::PageToCapture() {
  tabs::TabInterface* tab = ActiveTab();
  // An open Peek's page has no tab and covers the one underneath, so the capture selects on the Peek page.
  content::WebContents* contents = multitask().has_peek() ? multitask().peek().page()
                                   : tab                  ? tab->GetContents()
                                                          : nullptr;
  if (!contents ||
      !chrome::IsCommandEnabled(browser_, IDC_SHARING_HUB_SCREENSHOT)) {
    ShowToast("Nothing to capture here", std::nullopt, kCopyToast);
    return nullptr;
  }
  // The DisableScreenshots policy, which Chromium's own Screenshot items follow.
  if (profile()->GetPrefs()->GetBoolean(policy::policy_prefs::kDisableScreenshots)) {
    ShowToast("Capture is turned off by your administrator", std::nullopt,
              kCopyToast);
    return nullptr;
  }
  return contents;
}

bool CluWindowState::WatchPage(bool run) {
  tabs::TabInterface* tab = is_private() ? nullptr : ActiveTab();
  content::WebContents* contents = tab ? tab->GetContents() : nullptr;
  const GURL url = contents ? contents->GetLastCommittedURL() : GURL();
  CluPageWatch* watch =
      IsWebUrl(url) ? CluPageWatch::Get(profile()) : nullptr;
  if (!watch) {
    return false;
  }
  if (!run) {
    return true;
  }
  const std::string container = ContainerOfPage(contents);
  if (watch->Watches(url, container)) {
    watch->Remove(url, container);
    ShowToast("Stopped watching this page", std::nullopt, kCopyToast);
  } else if (watch->Add(url, container, contents->GetTitle())) {
    ShowToast("Rio checks this page every hour", std::nullopt, kWatchToast);
  } else {
    ShowToast("Rio watches 20 pages at most", std::nullopt, kCopyToast);
  }
  return true;
}

bool CluWindowState::WatchesPage() {
  tabs::TabInterface* tab = is_private() ? nullptr : ActiveTab();
  CluPageWatch* watch = tab ? CluPageWatch::Get(profile()) : nullptr;
  return watch && watch->Watches(tab->GetContents()->GetLastCommittedURL(),
                                 ContainerOfPage(tab->GetContents()));
}

void CluWindowState::CaptureImageAt(content::WebContents* contents,
                                    const gfx::Point& point) {
  const gfx::Size view = contents->GetContainerBounds().size();
  if (view.IsEmpty()) {
    return;
  }
  // An isolated world: the page's own scripts can't answer for it.
  contents->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
      base::ASCIIToUTF16(base::StringPrintf(kImageBoundsScript, view.width(),
                                            point.x(), point.y())),
      base::BindOnce(&CluWindowState::OnImageFound,
                     weak_ptr_factory_.GetWeakPtr(), contents->GetWeakPtr()),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void CluWindowState::OnImageFound(base::WeakPtr<content::WebContents> contents,
                                  base::Value bounds) {
  if (!contents) {
    return;
  }
  const std::optional<gfx::Rect> rect = ImageBounds(
      bounds, contents->GetContainerBounds().size());
  content::RenderWidgetHostView* view = contents->GetRenderWidgetHostView();
  if (!rect || !view) {
    TakeScreenshot();
    return;
  }
  if (PageToCapture() != contents.get()) {
    return;
  }
  view->CopyFromSurface(
      *rect, gfx::Size(), kCaptureWait,
      base::BindOnce(
          [](base::WeakPtr<CluWindowState> window,
             base::WeakPtr<content::WebContents> page,
             const content::CopyFromSurfaceResult& result) {
            if (window) {
              window->OnPictureMade(std::move(page), result.has_value()
                                                         ? result->bitmap
                                                         : SkBitmap());
            }
          },
          weak_ptr_factory_.GetWeakPtr(), contents->GetWeakPtr()));
}

bool CluWindowState::CaptureFullPage() {
  if (full_page_capture_) {
    return true;
  }
  content::WebContents* contents = PageToCapture();
  if (!contents) {
    return false;
  }
  // A selection dims the page, and the picture would have it.
  if (capture_text_flow_) {
    capture_text_flow_->CancelCapture();
    capture_text_flow_.reset();
  }
  if (screenshot_flow_) {
    screenshot_flow_->CancelCapture();
    screenshot_flow_.reset();
  }
  HideHoverNow();
  full_page_capture_ = std::make_unique<CluFullPageCapture>(
      contents, base::BindOnce(&CluWindowState::OnFullPageCaptured,
                               weak_ptr_factory_.GetWeakPtr(),
                               contents->GetWeakPtr()));
  full_page_capture_->Start();
  return true;
}

void CluWindowState::OnFullPageCaptured(
    base::WeakPtr<content::WebContents> contents,
    const SkBitmap& bitmap) {
  full_page_capture_.reset();
  OnPictureMade(std::move(contents), bitmap);
}

void CluWindowState::OnPictureMade(
    base::WeakPtr<content::WebContents> contents,
    const SkBitmap& bitmap) {
  if (bitmap.drawsNothing()) {
    ShowToast("Couldn't capture this page", std::nullopt, kCopyToast);
    return;
  }
  OnScreenshotCaptured(std::move(contents),
                       image_editor::ScreenshotCaptureResult{
                           gfx::Image::CreateFrom1xBitmap(bitmap), gfx::Rect(),
                           image_editor::ScreenshotCaptureResultCode::SUCCESS});
}

bool CluWindowState::TakeScreenshot(bool whole_page, bool framed) {
  content::WebContents* contents = PageToCapture();
  if (!contents) {
    return false;
  }
  // The window runs the flow rather than IDC_SHARING_HUB_SCREENSHOT: Chromium's command keeps no state
  // Rio can check and ends silently, and two selections at once take the mouse from each other, so Capture text's
  // ends first and a second Capture restarts on the page shown now.
  if (capture_text_flow_) {
    capture_text_flow_->CancelCapture();
    capture_text_flow_.reset();
  }
  if (screenshot_flow_) {
    screenshot_flow_->CancelCapture();
  }
  HideHoverNow();
  screenshot_flow_ = std::make_unique<image_editor::ScreenshotFlow>(contents);
  screenshot_contents_ = contents->GetWeakPtr();
  // A hover preview's watch measures from the card from now on (CloseHoverPreviewIfLeft), even if the capture ends
  // before its next poll.
  if (multitask().has_peek() && multitask().peek().from_hover()) {
    hover_preview_on_card_ = true;
  }
  auto done = base::BindOnce(framed ? &CluWindowState::OnPictureToFrame
                                    : &CluWindowState::OnScreenshotCaptured,
                             weak_ptr_factory_.GetWeakPtr(),
                             contents->GetWeakPtr());
  // A screen reader user can't drag an area, so the visible page is captured at once, as Chromium's
  // ScreenshotCapturedBubbleController does.
  if (whole_page || ui::AXPlatform::GetInstance().IsScreenReaderActive()) {
    screenshot_flow_->StartFullscreenCapture(std::move(done));
  } else {
    screenshot_flow_->Start(std::move(done));
  }
  return true;
}

void CluWindowState::OnPictureToFrame(
    base::WeakPtr<content::WebContents> contents,
    const image_editor::ScreenshotCaptureResult& result) {
  if (result.result_code !=
          image_editor::ScreenshotCaptureResultCode::SUCCESS ||
      result.image.IsEmpty() || !contents) {
    OnScreenshotCaptured(std::move(contents), result);
    return;
  }
  const std::optional<SkColor> site = contents->GetThemeColor();
  auto capture = std::make_unique<CluFramedCapture>(
      std::move(contents), result.image.AsBitmap(), site);
  // An open one's dialog closes here, and its capture with it.
  OpenPrompt("capture-frame", base::DictValue());
  framed_instance_id_ = prompts_.back().instance_id;
  framed_capture_ = std::move(capture);
  prompt_callbacks_[framed_instance_id_] = base::BindOnce(
      [](base::WeakPtr<CluWindowState> self, base::Value) {
        if (self) {
          self->framed_capture_.reset();
        }
      },
      weak_ptr_factory_.GetWeakPtr());
}

bool CluWindowState::CopyFramed(const PictureLook& look, bool mark) {
  if (!framed_capture_) {
    return false;
  }
  framed_capture_->Copy(
      look, mark,
      base::BindOnce(
          [](base::WeakPtr<CluWindowState> self, const SkBitmap& framed) {
            if (!self || !self->framed_capture_) {
              return;
            }
            // The bubble closes when it loses the focus, so the dialog goes first.
            const SkBitmap picture = framed;
            base::WeakPtr<content::WebContents> contents =
                self->framed_capture_->contents();
            self->CloseOverlayInstance(self->framed_instance_id_);
            self->OnPictureMade(std::move(contents), picture);
          },
          weak_ptr_factory_.GetWeakPtr()));
  return true;
}

bool CluWindowState::IsCapturingScreenshot() {
  return screenshot_flow_ && screenshot_flow_->IsCaptureModeActive();
}

bool CluWindowState::IsCapturingScreenshotOn(
    const content::WebContents* contents) {
  return contents && IsCapturingScreenshot() &&
         screenshot_contents_.get() == contents;
}

void CluWindowState::OnScreenshotCaptured(
    base::WeakPtr<content::WebContents> contents,
    const image_editor::ScreenshotCaptureResult& result) {
  // Esc or leaving the page ends the selection without a toast.
  if (result.result_code !=
          image_editor::ScreenshotCaptureResultCode::SUCCESS ||
      !contents) {
    return;
  }
  // The flow reports SUCCESS with no image when the snapshot of a dragged area fails (the page hid or changed).
  if (result.image.IsEmpty()) {
    ShowToast("Couldn't capture that area", std::nullopt, kCopyToast);
    return;
  }
  {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
    // A private window's capture stays out of clipboard history, as its copied links and text do.
    if (profile()->IsOffTheRecord()) {
      writer.MarkAsOffTheRecord();
    }
    writer.WriteImage(*result.image.ToSkBitmap());
  }
  // Chromium's Screenshot bubble at Rio's anchor: the image under "Screenshot copied to clipboard", with Download.
  // Its Download looks up the page's tab with no null check, so a Peek page (no tab) hands it the tab under the Peek.
  content::WebContents* owner = contents.get();
  if (!tabs::TabInterface::MaybeGetFromContents(owner)) {
    tabs::TabInterface* tab = ActiveTab();
    owner = tab ? tab->GetContents() : nullptr;
  }
  if (!owner) {
    ShowToast("Screenshot copied", std::nullopt, kCopyToast);
    return;
  }
  if (sharing_hub::SharingHubWindowController* hub =
          sharing_hub::SharingHubWindowController::From(browser_)) {
    hub->ShowScreenshotCapturedBubble(owner, result.image);
  }
}

bool CluWindowState::CaptureText() {
  tabs::TabInterface* tab = ActiveTab();
  content::WebContents* contents = tab ? tab->GetContents() : nullptr;
  if (!contents || !IsWebUrl(contents->GetLastCommittedURL())) {
    ShowToast("No text to capture here", std::nullopt, kCopyToast);
    return false;
  }
  // A second click while the region selection is up restarts it on the page shown now; a Capture selection ends.
  if (screenshot_flow_) {
    screenshot_flow_->CancelCapture();
    screenshot_flow_.reset();
  }
  if (capture_text_flow_) {
    capture_text_flow_->CancelCapture();
  }
  capture_text_flow_ = std::make_unique<image_editor::ScreenshotFlow>(contents);
  capture_text_flow_->Start(base::BindOnce(&CluWindowState::OnTextCaptured,
                                           weak_ptr_factory_.GetWeakPtr()));
  return true;
}

bool CluWindowState::IsCapturingText() {
  return capture_text_flow_ && capture_text_flow_->IsCaptureModeActive();
}

void CluWindowState::OnTextCaptured(
    const image_editor::ScreenshotCaptureResult& result) {
  // Esc or leaving the page ends the selection without a toast, as the Screenshot tile does.
  if (result.result_code !=
      image_editor::ScreenshotCaptureResultCode::SUCCESS) {
    return;
  }
  if (result.image.IsEmpty()) {
    ShowToast("Couldn't capture that area", std::nullopt, kCopyToast);
    return;
  }
#if BUILDFLAG(IS_MAC)
  RecognizeText(result.image.AsBitmap(),
                base::BindOnce(&CluWindowState::CopyCapturedText,
                               weak_ptr_factory_.GetWeakPtr()));
#else
  CopyCapturedText(std::u16string());
#endif
}

void CluWindowState::CopyCapturedText(std::u16string text) {
  if (text.empty()) {
    ShowToast("No text found", std::nullopt, kCopyToast);
    return;
  }
  {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
    // A private window's capture stays out of clipboard history, as its copied links do.
    if (profile()->IsOffTheRecord()) {
      writer.MarkAsOffTheRecord();
    }
    writer.WriteText(text);
  }
  ShowToast("Copied Text", std::nullopt, kCopyToast);
}

std::optional<std::u16string> CluWindowState::CommandTitle(
    std::string_view id) {
  // A private window has one unsaved space with a fixed dark look and no switcher: New
  // Space…, Edit Theme…, Edit Space…, Next and Previous Space and Ctrl+1..9 make no sense there, so each gets an
  // empty title and the Spaces menu hides it instead of greying it.
  if (has_own_tabs() &&
      (id.starts_with("spaces.") || id == "theme.editTheme")) {
    return std::u16string();
  }
  // Tabs ▸ Pin Tab or Unpin Tab for the active row.
  if (id == "tabs.togglePin") {
    CluModelService* m = model();
    const TabNode* node = m ? m->tree().Get(ActiveRowId()) : nullptr;
    return node && node->section == Section::kPinned ? u"Unpin Tab"
                                                     : u"Pin Tab";
  }
  // View ▸ Expand Pinned Tabs while the window's space has them collapsed.
  if (id == "tabs.collapsePinned") {
    CluModelService* m = model();
    return m && m->tree().SpaceState(space_id()).pinned_collapsed
               ? u"Expand Pinned Tabs"
               : u"Collapse Pinned Tabs";
  }
  if (id == "page.watch") {
    return WatchesPage() ? u"Stop Notifying Me of Changes"
                         : u"Notify Me of Changes";
  }
  // View ▸ Hide Sidebar or Show Sidebar.
  if (id == "sidebar.toggle") {
    return shell_->chrome_state().sidebar_hidden ? u"Show Sidebar"
                                                 : u"Hide Sidebar";
  }
  // Ctrl+1..9 read as the space names (`commands.setTitle`).
  const int number = DigitAfter(id, "spaces.goto");
  if (!number) {
    return std::nullopt;
  }
  const std::vector<SpaceEntry>& spaces =
      CluSpacesService::Get()->list().spaces();
  // No such space: an empty title, so the Spaces menu hides the row. A space with no name keeps the table's
  // "Space N".
  if (static_cast<size_t>(number) > spaces.size()) {
    return std::u16string();
  }
  if (spaces[number - 1].name.empty()) {
    return std::nullopt;
  }
  return base::UTF8ToUTF16(spaces[number - 1].name);
}

gfx::Image CluWindowState::CommandIcon(std::string_view id) {
#if BUILDFLAG(IS_MAC)
  if (const int number = DigitAfter(id, "spaces.goto")) {
    const std::vector<SpaceEntry>& spaces =
        CluSpacesService::Get()->list().spaces();
    if (static_cast<size_t>(number) <= spaces.size()) {
      return SpaceMenuIcon(spaces[number - 1]).GetImage();
    }
  }
#endif
  return gfx::Image();
}

std::optional<bool> CluWindowState::CommandChecked(std::string_view id) {
  // Spaces ▸ the space this window shows.
  if (const int number = DigitAfter(id, "spaces.goto")) {
    const std::vector<SpaceEntry>& spaces =
        CluSpacesService::Get()->list().spaces();
    return static_cast<size_t>(number) <= spaces.size() &&
           spaces[number - 1].id == space_id();
  }
  const std::string_view mode = AppearanceModeFor(id);
  if (mode.empty()) {
    return std::nullopt;
  }
  CluAppSettings* settings = CluAppSettings::Get();
  return settings && settings->AppearanceMode() == mode;
}

bool CluWindowState::DockedSidebarShown() const {
  return !shell_->chrome_state().sidebar_hidden &&
         !shell_->chrome_state().focus_mode;
}

void CluWindowState::ShowDockedSidebar() {
  if (shell_->chrome_state().focus_mode) {
    shell_->ToggleFocusMode();
  }
  if (shell_->chrome_state().sidebar_hidden) {
    shell_->ToggleSidebar();
  }
}

void CluWindowState::AskSidebar(std::string_view kind,
                                const std::string& node_id) {
  const bool floating =
      !DockedSidebarShown() && sidebar_peek_ && sidebar_peek_->is_open();
  if (!floating) {
    ShowDockedSidebar();
  }
  // The tab list that acts on the ask shows only with the Library closed.
  SetArchivePanel(false);
  // The floating sidebar may have gone with its Library: the docked one answers then.
  if (floating && !sidebar_peek_->is_open()) {
    ShowDockedSidebar();
  }
  sidebar_request_ = SidebarRequestSnapshot{
      .seq = sidebar_request_ ? sidebar_request_->seq + 1 : 1,
      .kind = std::string(kind),
      .node_id = node_id,
      .floating = floating && sidebar_peek_->is_open()};
  // The floating sidebar stays while it acts on the ask, after the Library's hold ended above.
  if (sidebar_request_->floating) {
    sidebar_peek_->HoldForAction(kind);
  }
  MarkDirty();
}

bool CluWindowState::OpenAppSettings(std::string_view tab) {
  BrowserWindowInterface* target = browser();
  CluShell* shell = CluShell::From(target);
  // A Mini, Blank or private window has no spaces and tabs for the panes to show.
  if ((shell && shell->is_mini()) || !model()) {
    if (CluWindowState* main = mini_windows::LastMainWindowFor(
            profile()->GetOriginalProfile())) {
      target = main->browser();
    }
  }
  return CluSettingsWindow::Show(target, tab);
}

bool CluWindowState::OpenBrowserSettings(const GURL& url) {
  if (is_private() || !model()) {
    // As chrome::ShowSettingsSubPage() and chrome::ShowPasswordManager(): neither page opens off the record, so the
    // navigator takes it to a regular window.
    ShowSingletonTabOverwritingNTP(browser(), url,
                                   NavigateParams::IGNORE_AND_NAVIGATE);
    return true;
  }
  if (!OpenInternalPage(url)) {
    return false;
  }
  // From the settings window: the page shows in this window, which comes to the front.
  browser()->GetWindow()->Activate();
  return true;
}

bool CluWindowState::OpenProfilesHelp() {
  const GURL url(kProfilesHelpUrl);
  // A private window has no rows: the page opens as a row of the last main Rio window, as Mini windows hand pages on.
  CluWindowState* target =
      model() && !is_private() ? this : mini_windows::LastMainWindow();
  if (target && target->model() &&
      target->CreateRow(url, target->space_id(), /*activate=*/true)
          .has_value()) {
    // From the settings window, as OpenBrowserSettings: the page shows in that window, which comes to the front.
    target->browser()->GetWindow()->Activate();
    return true;
  }
  // No main Rio window open: Chromium opens it in a regular window of the original profile, as OpenBrowserSettings.
  NavigateParams params(profile()->GetOriginalProfile(), url,
                        ui::PAGE_TRANSITION_LINK);
  params.disposition = WindowOpenDisposition::kNewForegroundTab;
  params.window_action = NavigateParams::WindowAction::kShowWindow;
  Navigate(&params);
  return true;
}

}  // namespace clu
