// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_link_space_menu.h"

#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/no_destructor.h"
#include "base/task/sequenced_task_runner.h"
#include "build/build_config.h"
#include "chrome/app/chrome_command_ids.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "clu/browser/command/clu_copy_url.h"
#include "clu/browser/model/clu_container_partitions.h"
#include "clu/browser/multitask/clu_multitask_hooks.h"
#include "clu/browser/spaces/clu_space_list.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/clu_mini_windows.h"
#include "clu/browser/ui/webui/clu_peek.h"
#include "clu/browser/ui/webui/clu_space_actions.h"
#include "clu/browser/ui/webui/clu_url_policy.h"
#include "clu/browser/ui/webui/clu_window_multitask.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "content/public/browser/context_menu_params.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "third_party/blink/public/mojom/context_menu/context_menu.mojom.h"
#include "ui/base/interaction/element_identifier.h"
#include "ui/base/models/menu_separator_types.h"
#include "ui/gfx/geometry/point.h"
#include "ui/menus/simple_menu_model.h"
#include "url/gurl.h"

#if BUILDFLAG(IS_MAC)
#include "clu/browser/ui/webui/clu_space_menu_icon.h"
#endif

namespace clu {

namespace {

// The window whose page `contents` is: a tab of its strip, or its Peek.
CluWindowState* WindowOf(content::WebContents* contents) {
  for (CluWindowState* window : space_actions::AllWindows()) {
    if (window->browser()->GetTabStripModel()->GetIndexOfWebContents(
            contents) != TabStripModel::kNoTab ||
        (window->multitask().has_peek() &&
         window->multitask().peek().page() == contents)) {
      return window;
    }
  }
  return nullptr;
}

bool IsPeekOf(CluWindowState& window, content::WebContents* contents) {
  return window.multitask().has_peek() &&
         window.multitask().peek().page() == contents;
}

// A main window with rows: Peek and split view hang from them (a private or Mini window has none).
bool KeepsRows(CluWindowState& window) {
  return !window.is_private() && !window.shell().is_mini() && window.model();
}

// `source` is the clicked page and `container` the one it was in, which still counts when the page is gone by now.
void RunPicked(base::WeakPtr<CluWindowState> window,
               int command_id,
               GURL url,
               base::WeakPtr<content::WebContents> source,
               std::string container) {
  if (!window) {
    return;
  }
  switch (command_id) {
    case kOpenLinkInPeekCommandId: {
      const std::string row = window->ActiveRowId();
      if (KeepsRows(*window) && !row.empty() && IsWebUrl(url)) {
        window->multitask().peek().Open(row, url, content::Referrer());
      }
      return;
    }
    case kOpenLinkInMiniWindowCommandId:
    case kOpenPageInMiniWindowCommandId:
      if (IsWebUrl(url)) {
        mini_windows::Open(window->profile(), url, /*command_bar=*/false,
                           source.get(), container);
      }
      return;
    case kAddSplitViewCommandId:
      window->multitask().AddSplit(/*run=*/true);
      return;
    default:
      return;
  }
}

// The rows of one context menu: every destination space, each opening the link.
class LinkSpaceMenu : public ui::SimpleMenuModel::Delegate {
 public:
  LinkSpaceMenu(base::WeakPtr<CluWindowState> source,
                const std::vector<SpaceEntry>& spaces,
                const GURL& link)
      : source_(std::move(source)), link_(link), model_(this) {
    for (const SpaceEntry& space : spaces) {
      const int command_id = static_cast<int>(space_ids_.size());
      model_.AddItem(command_id, SpaceMenuLabel(space));
#if BUILDFLAG(IS_MAC)
      model_.SetIcon(model_.GetItemCount() - 1, SpaceMenuIcon(space));
#endif
      space_ids_.push_back(space.id);
    }
  }

  ui::MenuModel* model() { return &model_; }

  // ui::SimpleMenuModel::Delegate:
  void ExecuteCommand(int command_id, int event_flags) override {
    if (command_id < 0 ||
        static_cast<size_t>(command_id) >= space_ids_.size()) {
      return;
    }
    // The pick runs after the menu's own loop returns: the switch can take the page, and with it this menu, away.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&OpenLinkInSpace, source_,
                                  space_ids_[command_id], link_));
  }

 private:
  base::WeakPtr<CluWindowState> source_;
  GURL link_;
  std::vector<std::string> space_ids_;
  ui::SimpleMenuModel model_;
};

std::map<const void*, std::unique_ptr<LinkSpaceMenu>>& Menus() {
  static base::NoDestructor<
      std::map<const void*, std::unique_ptr<LinkSpaceMenu>>>
      menus;
  return *menus;
}

// The switch is under way: the link opens in the group's window of the space's profile.
void OpenInSwitchedWindow(base::WeakPtr<CluWindowState> source,
                          std::string space_id,
                          GURL link,
                          Profile* profile) {
  CluWindowState* shown = nullptr;
  if (source && profile) {
    if (source->profile() == profile) {
      shown = source.get();
    } else {
      for (CluWindowState* window : space_actions::AllWindows()) {
        if (window->profile() == profile &&
            window->group_id() == source->group_id() &&
            !window->browser()->IsDeleteScheduled()) {
          shown = window;
          break;
        }
      }
    }
  }
  if (shown) {
    mini_windows::OpenUrlInWindow(shown, space_id, link);
  } else {
    mini_windows::OpenUrlInSpace(space_id, link);
  }
}

void OnSwitched(base::WeakPtr<CluWindowState> source,
                std::string space_id,
                GURL link,
                bool switched) {
  CluSpacesService* spaces = CluSpacesService::Get();
  const SpaceEntry* space =
      spaces ? spaces->list().FindSpace(space_id) : nullptr;
  if (!space) {
    return;
  }
  // A window that could not switch (one already on its way to another space) still gets the user their link.
  if (!switched || !source) {
    mini_windows::OpenUrlInSpace(space_id, link);
    return;
  }
  spaces->LoadProfile(space->profile_id,
                      base::BindOnce(&OpenInSwitchedWindow, std::move(source),
                                     space_id, std::move(link)));
}

}  // namespace

void OpenLinkInSpace(base::WeakPtr<CluWindowState> source,
                     const std::string& space_id,
                     const GURL& link) {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!spaces || !spaces->list().FindSpace(space_id) || !IsWebUrl(link)) {
    return;
  }
  if (!source || source->shell().is_mini()) {
    mini_windows::OpenUrlInSpace(space_id, link);
    return;
  }
  CluWindowState* window = source.get();
  space_actions::SwitchWindowToSpace(
      window, space_id, /*close_source=*/false,
      base::BindOnce(&OnSwitched, std::move(source), space_id, link));
}

ui::MenuModel* OpenLinkInSpaceMenu(const void* owner,
                                   content::WebContents* contents,
                                   const GURL& link) {
  CluSpacesService* spaces = CluSpacesService::Get();
  CluWindowState* window = spaces && contents ? WindowOf(contents) : nullptr;
  // A page's link can name any scheme; only a web link may open as a typed row.
  if (!window || window->has_own_tabs() || !IsWebUrl(link)) {
    return nullptr;
  }
  const std::vector<SpaceEntry> destinations = LinkSpaceDestinations(
      spaces->list().spaces(),
      window->shell().is_mini() ? std::string() : window->space_id());
  if (destinations.empty()) {
    return nullptr;
  }
  std::unique_ptr<LinkSpaceMenu>& menu = Menus()[owner];
  menu = std::make_unique<LinkSpaceMenu>(window->GetWeakPtr(), destinations,
                                         link);
  return menu->model();
}

void ReleaseOpenLinkInSpaceMenu(const void* owner) {
  Menus().erase(owner);
}

void AppendLinkItems(content::WebContents* contents,
                     const GURL& link,
                     ui::SimpleMenuModel* menu) {
  CluWindowState* window = contents ? WindowOf(contents) : nullptr;
  if (!window || !IsWebUrl(link)) {
    return;
  }
  if (KeepsRows(*window) && !window->ActiveRowId().empty()) {
    menu->AddItem(kOpenLinkInPeekCommandId, u"Open Link in Peek");
  }
  // A private Mini window would leave the private window's own set of windows.
  if (!window->is_private()) {
    menu->AddItem(kOpenLinkInMiniWindowCommandId, u"Open Link in Mini Window");
  }
}

void AppendCopyLinkItems(content::WebContents* contents,
                         const GURL& link,
                         ui::SimpleMenuModel* menu) {
  if (contents && WindowOf(contents) && ShareableUrl(link)) {
    menu->AddItem(kCopyLinkAsMarkdownCommandId, u"Copy Link as Markdown");
  }
}

void AppendPageItems(content::WebContents* contents,
                     ui::SimpleMenuModel* menu) {
  CluWindowState* window = contents ? WindowOf(contents) : nullptr;
  if (!window || !KeepsRows(*window) ||
      !IsWebUrl(contents->GetLastCommittedURL())) {
    return;
  }
  menu->AddSeparator(ui::NORMAL_SEPARATOR);
  // The Peek's rail has its own Open in split.
  if (!IsPeekOf(*window, contents) &&
      window->multitask().AddSplit(/*run=*/false)) {
    menu->AddItem(kAddSplitViewCommandId, u"Add Split View");
  }
  menu->AddItem(kOpenPageInMiniWindowCommandId, u"Open Page in Mini Window");
  menu->AddSeparator(ui::NORMAL_SEPARATOR);
}

void ArrangePageMenu(content::WebContents* contents,
                     const content::ContextMenuParams& params,
                     ui::SimpleMenuModel* menu) {
  if (!contents || !WindowOf(contents)) {
    return;
  }
  const std::optional<size_t> search =
      menu->GetIndexOfCommandId(IDC_CONTENT_CONTEXT_SEARCHWEBFOR);
  const std::optional<size_t> copy =
      menu->GetIndexOfCommandId(IDC_CONTENT_CONTEXT_COPY);
  // A link's own rows come first, and in a field Cut, Copy and Paste stay together.
  if (search && copy && *search > *copy && params.link_url.is_empty() &&
      !params.is_editable) {
    const std::u16string label = menu->GetLabelAt(*search);
    const ui::ElementIdentifier id = menu->GetElementIdentifierAt(*search);
    menu->RemoveItemAt(*search);
    menu->InsertItemAt(*copy, IDC_CONTENT_CONTEXT_SEARCHWEBFOR, label);
    menu->SetElementIdentifierAt(*copy, id);
  }
  const std::optional<size_t> save =
      menu->GetIndexOfCommandId(IDC_CONTENT_CONTEXT_SAVEIMAGEAS);
  if (save &&
      params.media_type == blink::mojom::ContextMenuDataMediaType::kImage) {
    menu->InsertItemAt(*save + 1, kCaptureImageCommandId, u"Capture Image");
  }
}

bool RunPageMenuCommand(int command_id,
                        content::WebContents* contents,
                        const content::ContextMenuParams& params) {
  if (!IsPageMenuCommand(command_id)) {
    return false;
  }
  CluWindowState* window = contents ? WindowOf(contents) : nullptr;
  if (command_id == kCopyLinkAsMarkdownCommandId) {
    if (window) {
      window->CopyLinkAsMarkdown(params.link_url, params.link_text);
    }
    return true;
  }
  if (command_id == kCaptureImageCommandId) {
    if (window) {
      window->CaptureImageAt(contents, gfx::Point(params.x, params.y));
    }
    return true;
  }
  if (window) {
    // As the submenu's picks: a new window or the Peek can take the page, and with it this menu, away.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(&RunPicked, window->GetWeakPtr(), command_id,
                       command_id == kOpenPageInMiniWindowCommandId
                           ? contents->GetLastCommittedURL()
                           : params.link_url,
                       contents->GetWeakPtr(), ContainerOfPage(contents)));
  }
  return true;
}

}  // namespace clu
