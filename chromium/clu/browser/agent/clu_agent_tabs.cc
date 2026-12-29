// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_tabs.h"

#include <algorithm>
#include <map>
#include <optional>
#include <set>
#include <utility>

#include "base/i18n/case_conversion.h"
#include "base/no_destructor.h"
#include "base/scoped_observation.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_split.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "clu/browser/agent/clu_agent_rules.h"
#include "clu/browser/agent/clu_agent_text.h"
#include "clu/browser/model/clu_container_partitions.h"
#include "clu/browser/model/clu_containers.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/model/clu_tab_rules.h"
#include "clu/browser/model/clu_tab_tree.h"
#include "clu/browser/spaces/clu_space_list.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/page_navigator.h"
#include "content/public/browser/web_contents.h"
#include "content/public/browser/web_contents_delegate.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

namespace clu {
namespace {

// A windowless page's viewport.
constexpr gfx::Size kWindowlessSize(1280, 800);

// One page with no tab and no window. It answers for the page as a window would, and refuses everything that needs a
// person: popups, permission requests (it has no permission manager), file pickers and JavaScript dialogs a session
// doesn't answer.
class WindowlessPage : public content::WebContentsDelegate, public ProfileObserver {
 public:
  WindowlessPage(const AgentSpaceRef& space, const GURL& url, bool empty) : space_(space) {
    if (empty) {
      partition_ = TakeEmptyPartition(space.profile);
      contents_ = CreatePageInPartition(space.profile, *partition_, /*initially_hidden=*/true);
    } else {
      // In the container a new tab of the space would get: ShowWindowlessAgentPage() may make a tab of it.
      CluModelService* model = CluModelService::Get(space.profile);
      contents_ = CreatePageInContainer(
          space.profile, model ? model->containers().ForNewTab(url, space.id) : std::string(),
          /*initially_hidden=*/true);
    }
    contents_->SetDelegate(this);
    contents_->Resize(gfx::Rect(kWindowlessSize));
    contents_->SetAudioMuted(true);
    profile_.Observe(space.profile);
    content::NavigationController::LoadURLParams load(url);
    load.transition_type = ui::PAGE_TRANSITION_AUTO_BOOKMARK;
    contents_->GetController().LoadURLWithParams(load);
  }
  WindowlessPage(const WindowlessPage&) = delete;
  WindowlessPage& operator=(const WindowlessPage&) = delete;
  ~WindowlessPage() override {
    if (contents_) {
      contents_->SetDelegate(nullptr);
      contents_.reset();
    }
    if (partition_) {
      ReturnEmptyPartition(space_.profile, *partition_);
    }
  }

  content::WebContents* contents() const { return contents_.get(); }
  const AgentSpaceRef& space() const { return space_; }
  bool empty() const { return partition_.has_value(); }
  std::unique_ptr<content::WebContents> Take() {
    contents_->SetDelegate(nullptr);
    contents_->SetAudioMuted(false);
    return std::move(contents_);
  }

  // content::WebContentsDelegate:
  content::WebContents* OpenURLFromTab(
      content::WebContents* source,
      const content::OpenURLParams& params,
      base::OnceCallback<void(content::NavigationHandle&)> navigation_handle_callback) override {
    // A link that wants another tab has none to open.
    if (params.disposition != WindowOpenDisposition::kCurrentTab || !params.url.SchemeIsHTTPOrHTTPS()) {
      return nullptr;
    }
    base::WeakPtr<content::NavigationHandle> handle =
        source->GetController().LoadURLWithParams(content::NavigationController::LoadURLParams(params));
    if (handle && navigation_handle_callback) {
      std::move(navigation_handle_callback).Run(*handle);
    }
    return source;
  }
  void CloseContents(content::WebContents* source) override;
  gfx::Size GetSizeForNewRenderView(content::WebContents* contents) override { return kWindowlessSize; }

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override;

 private:
  AgentSpaceRef space_;
  // An empty page's own; nothing for one signed in as the space is.
  std::optional<content::StoragePartitionConfig> partition_;
  std::unique_ptr<content::WebContents> contents_;
  base::ScopedObservation<Profile, ProfileObserver> profile_{this};
};

std::map<std::string, std::unique_ptr<WindowlessPage>>& Windowless() {
  static base::NoDestructor<std::map<std::string, std::unique_ptr<WindowlessPage>>> pages;
  return *pages;
}

void WindowlessPage::CloseContents(content::WebContents* source) {
  // Not under the page's own call.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&CloseWindowlessAgentPage, CluTabId::Get(source)));
}

void WindowlessPage::OnProfileWillBeDestroyed(Profile* profile) {
  profile_.Reset();
  // It goes with its profile.
  partition_.reset();
  // Deletes this.
  CloseWindowlessAgentPage(CluTabId::Get(contents_.get()));
}

bool IsWebUrl(const GURL& url) {
  return url.is_valid() && url.SchemeIsHTTPOrHTTPS();
}

// A folder of the space by id, or by name ignoring case; null for none.
const TabNode* FindFolder(const CluTabTree& tree, const std::string& space_id, std::string_view key) {
  const TabNode* by_name = nullptr;
  for (const TabNode* node : tree.All()) {
    if (!node->is_folder() || node->space_id != space_id) {
      continue;
    }
    if (node->id == key) {
      return node;
    }
    if (!by_name && base::EqualsCaseInsensitiveASCII(node->title_override.value_or(node->title), key)) {
      by_name = node;
    }
  }
  return by_name;
}

std::string Place(const CluTabTree& tree, const TabNode& node) {
  if (node.section == Section::kFavorite) {
    return "favorites";
  }
  if (node.section == Section::kToday) {
    return "today";
  }
  const TabNode* folder = node.parent_id.empty() ? nullptr : tree.Get(node.parent_id);
  return folder ? base::StrCat({"pinned in \"", TruncateAgentText(folder->title_override.value_or(folder->title), 80), "\""})
                : std::string("pinned");
}

std::string RowLine(const CluTabTree& tree, const TabNode& node, content::WebContents* contents) {
  const std::string title = node.title_override && !node.title_override->empty() ? *node.title_override
                            : contents ? base::UTF16ToUTF8(contents->GetTitle())
                                       : node.title;
  const GURL url = contents ? contents->GetLastCommittedURL() : GURL(node.url);
  return base::StrCat({node.id, "  ", TruncateAgentText(title, 120), "  ", AgentUrlText(url), "  ",
                       Place(tree, node), contents ? "" : ", asleep"});
}

// The space a favorite's page belongs to: the one FindAgentTab asks for. Empty when no window has it.
std::string SpaceOfFavorite(const std::string& id) {
  const std::optional<AgentTabRef> tab = FindAgentTab(&id);
  return tab ? tab->space.id : std::string();
}

// A favorite as the user saved it, for a space other than the one it is used in: the row's title and address follow the
// page. Empty when it saved no web address.
std::string SavedFavoriteLine(const TabNode& node) {
  const GURL url(node.pinned_url.value_or(std::string()));
  if (!IsWebUrl(url)) {
    return std::string();
  }
  const std::string name = node.title_override && !node.title_override->empty() ? *node.title_override : std::string(url.host());
  return base::StrCat({node.id, "  ", TruncateAgentText(name, 120), "  ", AgentUrlText(url),
                       "  favorites, used in another space"});
}

CluModelService* ModelOf(const AgentSpaceRef& space) {
  return space.profile ? CluModelService::Get(space.profile) : nullptr;
}

AgentText Said(std::string text) {
  return base::ok(std::move(text));
}

std::string TreeText(TreeError error) {
  return std::string(TreeErrorText(error));
}

}  // namespace

std::vector<CluWindowState*> AgentWindows() {
  std::vector<CluWindowState*> out;
  ForEachCurrentBrowserWindowInterfaceOrderedByActivation([&](BrowserWindowInterface* bwi) {
    if (bwi->GetType() == BrowserWindowInterface::TYPE_NORMAL && !bwi->GetProfile()->IsOffTheRecord()) {
      if (CluWindowState* window = CluWindowState::GetOrCreate(bwi);
          window && !window->is_blank()) {
        out.push_back(window);
      }
    }
    return true;
  });
  return out;
}

std::vector<AgentSpaceRef> AgentSpaces() {
  std::vector<AgentSpaceRef> out;
  std::set<Profile*> seen;
  for (CluWindowState* window : AgentWindows()) {
    Profile* profile = window->browser()->GetProfile();
    if (!seen.insert(profile).second) {
      continue;
    }
    if (CluModelService* model = CluModelService::Get(profile)) {
      for (const SpaceRow& row : model->spaces()) {
        out.push_back({profile, row.id, row.name});
      }
    }
  }
  return out;
}

std::optional<AgentSpaceRef> FindAgentSpace(std::string_view key) {
  for (const AgentSpaceRef& space : AgentSpaces()) {
    if (space.id == key || base::EqualsCaseInsensitiveASCII(space.name, key)) {
      return space;
    }
  }
  return std::nullopt;
}

std::optional<AgentSpaceRef> AgentSpaceOfWindow(CluWindowState* window) {
  for (const AgentSpaceRef& space : AgentSpaces()) {
    if (space.id == window->space_id() && space.profile == window->browser()->GetProfile()) {
      return space;
    }
  }
  return std::nullopt;
}

CluWindowState* AgentWindowShowing(const std::string& space_id) {
  for (CluWindowState* window : AgentWindows()) {
    if (window->space_id() == space_id) {
      return window;
    }
  }
  return nullptr;
}

CluWindowState* AgentWindowFor(const AgentSpaceRef& space) {
  if (CluWindowState* showing = AgentWindowShowing(space.id)) {
    return showing;
  }
  for (CluWindowState* window : AgentWindows()) {
    if (window->browser()->GetProfile() == space.profile) {
      return window;
    }
  }
  return nullptr;
}

bool AgentsMayUseSpace(const std::string& space_id) {
  CluSpacesService* spaces = CluSpacesService::Get();
  const SpaceEntry* entry = spaces ? spaces->list().FindSpace(space_id) : nullptr;
  return !entry || entry->privacy.allow_agents;
}

bool AgentsMayReadHistoryOf(Profile* profile) {
  CluModelService* model = CluModelService::Get(profile);
  return model &&
         std::ranges::all_of(model->spaces(), [](const SpaceRow& row) { return AgentsMayUseSpace(row.id); });
}

std::optional<AgentTabRef> FindAgentTab(const std::string* tab_id) {
  if (tab_id) {
    if (auto page = Windowless().find(*tab_id); page != Windowless().end()) {
      return AgentTabRef{nullptr, page->second->contents(), *tab_id, page->second->space()};
    }
  }
  const std::vector<CluWindowState*> windows = AgentWindows();
  const std::vector<AgentSpaceRef> spaces = AgentSpaces();
  for (CluWindowState* window : windows) {
    tabs::TabInterface* tab = tab_id ? window->FindTab(*tab_id) : window->browser()->GetActiveTabInterface();
    if (!tab || !tab->GetContents()) {
      if (!tab_id) {
        return std::nullopt;
      }
      continue;
    }
    content::WebContents* contents = tab->GetContents();
    // Agents only touch web pages, never Rio's own or chrome:// pages. A page still on its way counts as where it goes.
    const GURL& committed = contents->GetLastCommittedURL();
    if (!IsWebUrl(committed) &&
        !((committed.is_empty() || committed.IsAboutBlank()) && IsWebUrl(contents->GetVisibleURL()))) {
      return std::nullopt;
    }
    // The tab's own space, which the strip may hold for another space: approval is asked for that one.
    const std::string& id = CluTabId::Get(contents);
    Profile* profile = window->browser()->GetProfile();
    CluModelService* model = CluModelService::Get(profile);
    for (const AgentSpaceRef& space : spaces) {
      if (space.profile == profile && model && model->IsInSpace(id, space.id) &&
          (space.id == window->space_id() || !model->IsInSpace(id, window->space_id()))) {
        return AgentTabRef{window, contents, id, space};
      }
    }
    return std::nullopt;
  }
  if (!tab_id) {
    return std::nullopt;
  }
  // A row with no page.
  for (CluWindowState* window : windows) {
    CluModelService* model = CluModelService::Get(window->browser()->GetProfile());
    const TabNode* node = model ? model->tree().Get(*tab_id) : nullptr;
    if (!node) {
      continue;
    }
    if (!node->is_tab() || !IsWebUrl(GURL(node->url))) {
      return std::nullopt;
    }
    const std::string& space_id = node->space_id.empty() ? window->space_id() : node->space_id;
    for (const AgentSpaceRef& space : spaces) {
      if (space.id == space_id && space.profile == window->browser()->GetProfile()) {
        return AgentTabRef{AgentWindowFor(space), nullptr, *tab_id, space};
      }
    }
    return std::nullopt;
  }
  return std::nullopt;
}

std::string AgentTabLine(content::WebContents* contents) {
  return base::StrCat({CluTabId::Get(contents), "  ", TruncateAgentText(base::UTF16ToUTF8(contents->GetTitle()), 120),
                       "  ", AgentUrlText(contents->GetLastCommittedURL())});
}

std::string OpenWindowlessAgentPage(const AgentSpaceRef& space, const GURL& url, bool empty) {
  auto page = std::make_unique<WindowlessPage>(space, url, empty);
  const std::string id = CluTabId::Get(page->contents());
  Windowless().insert_or_assign(id, std::move(page));
  return id;
}

bool IsWindowlessAgentPage(const std::string& tab_id) {
  return Windowless().contains(tab_id);
}

bool IsEmptyAgentPage(const std::string& tab_id) {
  auto it = Windowless().find(tab_id);
  return it != Windowless().end() && it->second->empty();
}

void CloseWindowlessAgentPage(const std::string& tab_id) {
  auto it = Windowless().find(tab_id);
  if (it == Windowless().end()) {
    return;
  }
  // Out of the map first: closing the page releases its hold, which looks here again.
  std::unique_ptr<WindowlessPage> page = std::move(it->second);
  Windowless().erase(it);
}

std::vector<std::string> WindowlessAgentPages() {
  std::vector<std::string> out;
  for (const auto& [id, page] : Windowless()) {
    out.push_back(id);
  }
  return out;
}

std::optional<std::string> ShowWindowlessAgentPage(const std::string& tab_id) {
  auto it = Windowless().find(tab_id);
  CluWindowState* window = it != Windowless().end() ? AgentWindowFor(it->second->space()) : nullptr;
  if (!window || it->second->empty()) {
    return std::nullopt;
  }
  std::unique_ptr<WindowlessPage> page = std::move(it->second);
  Windowless().erase(it);
  return window->AdoptBackgroundPage(page->Take(), page->space().id);
}

std::string AgentTabsText(const AgentSpaceRef& space) {
  CluModelService* model = ModelOf(space);
  if (!model) {
    return "No open tabs";
  }
  // The space's tabs in every window, so a tab in a window showing another space can be read without showing it.
  std::string text;
  CluModelService::ContentsIndexScope index(*model);
  CluWindowState* showing = AgentWindowShowing(space.id);
  auto add = [&](const std::vector<std::string>& ids, auto&& self) -> void {
    for (const std::string& id : ids) {
      const TabNode* node = model->tree().Get(id);
      if (!node) {
        continue;
      }
      if (node->is_folder()) {
        self(model->tree().Children(id), self);
        continue;
      }
      content::WebContents* contents = model->FindContents(id);
      if (contents && IsWebUrl(contents->GetVisibleURL()) &&
          (node->section != Section::kFavorite || SpaceOfFavorite(id) == space.id)) {
        base::StrAppend(&text, {RowLine(model->tree(), *node, contents), "\n"});
      }
    }
  };
  // As FindAgentTab resolves it: a favorite, in every space, belongs to the space its window shows.
  if (showing) {
    add(model->tree().Favorites(), add);
  }
  add(model->tree().Pinned(space.id), add);
  add(model->tree().Today(space.id), add);
  for (const auto& [id, page] : Windowless()) {
    if (page->space().id == space.id) {
      base::StrAppend(&text, {AgentTabLine(page->contents()), "  no window\n"});
    }
  }
  return text.empty() ? std::string("No open tabs") : text;
}

std::string AgentFindTabsText(const std::vector<AgentSpaceRef>& spaces, std::string_view query, size_t max) {
  const std::vector<std::u16string> words =
      base::SplitString(base::i18n::FoldCase(base::UTF8ToUTF16(TruncateAgentText(query, 400))), u" ",
                        base::TRIM_WHITESPACE, base::SPLIT_WANT_NONEMPTY);
  if (words.empty()) {
    return "Give words to look for";
  }
  std::string text;
  size_t found = 0;
  std::set<std::string> seen;
  for (const AgentSpaceRef& space : spaces) {
    CluModelService* model = ModelOf(space);
    if (!model) {
      continue;
    }
    CluModelService::ContentsIndexScope index(*model);
    for (const TabNode* node : model->tree().All()) {
      if (!node->is_tab() || !model->IsInSpace(node->id, space.id) || !seen.insert(node->id).second) {
        continue;
      }
      std::string line;
      if (const std::string owner = node->section == Section::kFavorite ? SpaceOfFavorite(node->id) : space.id;
          owner != space.id) {
        // Where it is used now is another space, which may keep agents out: its own turn lists it, else only what the
        // user saved shows.
        if (std::ranges::contains(spaces, owner, &AgentSpaceRef::id)) {
          seen.erase(node->id);
          continue;
        }
        line = SavedFavoriteLine(*node);
      } else {
        content::WebContents* contents = model->FindContents(node->id);
        if (IsWebUrl(contents ? contents->GetVisibleURL() : GURL(node->url))) {
          line = RowLine(model->tree(), *node, contents);
        }
      }
      if (line.empty()) {
        continue;
      }
      const std::u16string folded = base::i18n::FoldCase(base::UTF8ToUTF16(line));
      if (!std::ranges::all_of(words, [&](const std::u16string& word) { return folded.find(word) != std::u16string::npos; })) {
        continue;
      }
      if (++found <= max) {
        base::StrAppend(&text, {line, spaces.size() > 1 ? base::StrCat({"  in ", space.name}) : std::string(), "\n"});
      }
    }
  }
  if (!found) {
    return "No tab matches";
  }
  if (found > max) {
    base::StrAppend(&text, {"[", base::NumberToString(found - max), " more. Add a word.]\n"});
  }
  return text;
}

AgentText AgentCloseTab(const AgentTabRef& tab) {
  if (!tab.window) {
    CloseWindowlessAgentPage(tab.id);
    return Said("Closed");
  }
  tab.window->CloseRowCommand(tab.id);
  return Said("Closed");
}

AgentText AgentMoveTab(const AgentTabRef& tab, const AgentSpaceRef& space, const base::DictValue& args) {
  CluModelService* model = ModelOf(space);
  const TabNode* node = model ? model->tree().Get(tab.id) : nullptr;
  if (!tab.window) {
    return base::unexpected("That page has no window, so there is no place to move it");
  }
  if (!node) {
    // Its tree is another profile's.
    return base::unexpected("That space signs in with another profile. Open the address there instead.");
  }
  const std::string* to = args.FindString("to");
  const std::string* folder_key = args.FindString("folder");
  const std::string* before = args.FindString("before");
  const TabNode* next = before ? model->tree().Get(*before) : nullptr;
  if (before && (!next || next->id == node->id || !next->is_tab() ||
                 (!next->space_id.empty() && next->space_id != space.id))) {
    return base::unexpected("before is no other tab of that space");
  }
  if (!to && !folder_key && !next && space.id == tab.space.id) {
    return base::unexpected("Say where: to, folder, before or space");
  }
  DropTarget target = DropTarget::Today(space.id, 0);
  std::vector<std::string> list;
  if (folder_key) {
    const TabNode* folder = FindFolder(model->tree(), space.id, *folder_key);
    if (!folder) {
      return base::unexpected("No folder by that name in the space. Make one with folder.");
    }
    if (to && *to != "pinned") {
      return base::unexpected("Folders are in pinned. Leave out to, or folder.");
    }
    list = model->tree().Children(folder->id);
    target = DropTarget::Pinned(space.id, folder->id, 0);
  } else if (to ? *to == "favorites" : next && next->section == Section::kFavorite) {
    list = model->tree().Favorites();
    target = DropTarget::Favorite(0);
  } else if (to ? *to == "pinned" : next && next->section == Section::kPinned) {
    list = next && !next->parent_id.empty() ? model->tree().Children(next->parent_id) : model->tree().Pinned(space.id);
    target = DropTarget::Pinned(space.id, next ? next->parent_id : std::string(), 0);
  } else {
    list = model->tree().Today(space.id);
  }
  // Positions count the list without the tab itself.
  std::erase(list, node->id);
  if (next) {
    const auto at = std::ranges::find(list, next->id);
    if (at == list.end()) {
      return base::unexpected("before is in another section");
    }
    target.index = static_cast<int>(at - list.begin());
  } else {
    target.index = target.section == Section::kToday ? 0 : static_cast<int>(list.size());
  }
  base::expected<void, TreeError> moved = tab.window->MoveRows({tab.id}, target, /*toast=*/false);
  if (!moved.has_value()) {
    return base::unexpected(TreeText(moved.error()));
  }
  const TabNode* now = model->tree().Get(tab.id);
  return Said(base::StrCat({"Moved to ", now ? Place(model->tree(), *now) : std::string("its place"),
                            space.id != tab.space.id ? base::StrCat({" in ", space.name}) : std::string()}));
}

AgentText AgentPinTab(const AgentTabRef& tab, bool pinned) {
  CluModelService* model = ModelOf(tab.space);
  const TabNode* node = tab.window && model ? model->tree().Get(tab.id) : nullptr;
  if (!node) {
    return base::unexpected("That page has no window, so it can't be pinned");
  }
  if (pinned == (node->section == Section::kPinned)) {
    return Said(pinned ? "It was pinned already" : "It was not pinned");
  }
  const DropTarget target =
      pinned ? DropTarget::Pinned(tab.space.id, std::string(), static_cast<int>(model->tree().Pinned(tab.space.id).size()))
             : DropTarget::Today(tab.space.id, 0);
  base::expected<void, TreeError> moved = tab.window->MoveRows({tab.id}, target, /*toast=*/false);
  if (!moved.has_value()) {
    return base::unexpected(TreeText(moved.error()));
  }
  return Said(pinned ? "Pinned" : "Unpinned");
}

AgentText AgentRenameTab(const AgentTabRef& tab, std::string_view name) {
  CluModelService* model = ModelOf(tab.space);
  TabNode* node = tab.window && model ? model->mutable_tree().Mutable(tab.id) : nullptr;
  if (!node) {
    return base::unexpected("That page has no window, so it has no name");
  }
  const std::string clean = CleanName(name);
  node->title_override = clean.empty() ? std::nullopt : std::optional<std::string>(clean);
  model->Commit();
  return Said(clean.empty() ? "The tab has its page's title again" : base::StrCat({"Renamed to ", clean}));
}

AgentText AgentFolder(const AgentSpaceRef& space, const base::DictValue& args) {
  CluModelService* model = ModelOf(space);
  if (!model) {
    return base::unexpected("That space is not open");
  }
  const std::string* action = args.FindString("action");
  const std::string* raw = args.FindString("name");
  const std::string name = raw ? CleanName(*raw) : std::string();
  if (action && *action == "create") {
    if (name.empty()) {
      return base::unexpected("Give the folder a name");
    }
    base::expected<std::string, TreeError> made =
        model->mutable_tree().CreateFolder(space.id, "", name, std::nullopt, model->NowMs());
    if (!made.has_value()) {
      return base::unexpected(TreeText(made.error()));
    }
    model->Commit();
    return Said(base::StrCat({"Made ", name, " (", *made, ")"}));
  }
  const std::string* key = args.FindString("folder");
  const TabNode* folder = key ? FindFolder(model->tree(), space.id, *key) : nullptr;
  if (!folder) {
    return base::unexpected(key ? "No folder by that name in the space" : "Say which folder");
  }
  const std::string id = folder->id;
  if (action && *action == "rename") {
    if (name.empty()) {
      return base::unexpected("Give the folder a name");
    }
    model->mutable_tree().Mutable(id)->title_override = name;
    model->Commit();
    return Said(base::StrCat({"Renamed to ", name}));
  }
  base::expected<std::vector<std::string>, TreeError> freed = model->mutable_tree().DeleteFolder(id, model->NowMs());
  if (!freed.has_value()) {
    return base::unexpected(TreeText(freed.error()));
  }
  model->Commit();
  return Said(base::StrCat({"Deleted. ", base::NumberToString(freed->size()), " tabs went to today."}));
}

}  // namespace clu
