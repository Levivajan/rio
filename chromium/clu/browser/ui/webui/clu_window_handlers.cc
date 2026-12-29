// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_window_handlers.h"

#include <algorithm>
#include <array>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include "base/barrier_closure.h"
#include "base/files/file_path.h"
#include "base/files/file_util.h"
#include "base/functional/bind.h"
#include "base/json/json_reader.h"
#include "base/memory/ref_counted.h"
#include "base/path_service.h"
#include "base/strings/strcat.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/task/thread_pool.h"
#include "base/values.h"
#include "chrome/browser/platform_util.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/common/chrome_paths.h"
#include "clu/browser/agent/clu_agent_sessions.h"
#include "clu/browser/ai/clu_ai_client.h"
#include "clu/browser/commands/command_table.h"
#include "clu/browser/model/clu_live_feed.h"
#include "clu/browser/model/clu_menu_items.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/model/clu_tab_rules.h"
#include "clu/browser/model/clu_tidy.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/settings/clu_data_export.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/settings/clu_translate_reset.h"
#include "clu/browser/spaces/clu_space_list.h"
#include "clu/browser/spaces/clu_space_rules.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/bridge/call_result.h"
#include "clu/browser/ui/webui/clu_browser_pages.h"
#include "clu/browser/ui/webui/clu_command_bar.h"
#include "clu/browser/ui/webui/clu_haptic.h"
#include "clu/browser/ui/webui/clu_live_folders.h"
#include "clu/browser/ui/webui/clu_mini_windows.h"
#include "clu/browser/ui/webui/clu_space_actions.h"
#include "clu/browser/ui/webui/clu_space_history_guard.h"
#include "clu/browser/ui/webui/clu_space_menu.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "clu/browser/ui/webui/clu_tab_menu.h"
#include "clu/browser/ui/webui/clu_url_policy.h"
#include "clu/browser/ui/webui/clu_window_multitask.h"
#include "clu/browser/ui/webui/clu_window_sidebar_peek.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "clu/common/clu_urls.h"
#include "components/tabs/public/tab_interface.h"
#include "components/zoom/page_zoom.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/page_zoom.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/point_f.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/rect_conversions.h"
#include "ui/gfx/geometry/rect_f.h"
#include "url/gurl.h"

namespace clu {

DropTarget ToTarget(const mojom::DropTargetPtr& target) {
  if (target->is_favorite()) {
    return DropTarget::Favorite(target->get_favorite()->index);
  }
  DropTarget to;
  if (target->is_pinned()) {
    const mojom::DropTargetPinnedPtr& pinned = target->get_pinned();
    to = DropTarget::Pinned(pinned->space_id,
                            pinned->parent_id.value_or(std::string()),
                            pinned->index);
    to.group_id = pinned->group_id.value_or(std::string());
    return to;
  }
  const mojom::DropTargetTodayPtr& today = target->get_today();
  to = DropTarget::Today(today->space_id, today->index);
  to.group_id = today->group_id.value_or(std::string());
  return to;
}

namespace {

// The width the sidebar drag locks at (LOCK_WIDTH in src/renderer/ui/shell/ResizeHandle.tsx).
constexpr int kSidebarLockWidth = 228;

mojom::CallResultPtr WindowGone() {
  return ErrorResult(mojom::ErrorCode::kRejected, "the window is closing");
}

mojom::CallResultPtr TabNotFound() {
  return ErrorResult(mojom::ErrorCode::kNotFound, "no such tab here");
}

// The tab `tab_id` names, or the active tab when it names none (optionalTab() in src/shared/ipc/common.ts).
tabs::TabInterface* ResolveTab(CluWindowState& window,
                               const std::optional<std::string>& tab_id) {
  return tab_id ? window.FindTab(*tab_id) : window.ActiveTab();
}

// A private window has tabs but no rows: the row commands answer this.
mojom::CallResultPtr NoRows() {
  return ErrorResult(mojom::ErrorCode::kNotImplemented,
                     "a private window keeps no tab rows");
}

// A tab row of the model, or (in a private window) a tab of this window.
bool RowExists(CluWindowState& window, const std::string& id) {
  if (CluModelService* model = window.model()) {
    const TabNode* node = model->tree().Get(id);
    return node && node->is_tab();
  }
  return window.FindTab(id) != nullptr;
}

mojom::CallResultPtr TreeErrorResult(TreeError error) {
  if (error == TreeError::kNotFound) {
    return ErrorResult(mojom::ErrorCode::kNotFound, TreeErrorText(error));
  }
  return RejectedResult(TreeErrorReason(error));
}

// The answer of tabs.move and a tabs.bulk move: {status: 'moved'}, {status: 'needs-confirmation', reason:
// 'cross-profile'}, or the move rule that refused it. A sidebar drop (`drop`) that moved ticks the trackpad, unless
// Advanced's tabs.reorderHaptic is off.
void MoveResult(base::OnceCallback<void(mojom::CallResultPtr)> callback,
                bool sidebar_drop,
                base::expected<space_actions::MoveStatus, TreeError> result);

// tabs.move and a tabs.bulk move in a private window: its pages move within its one list (MovePrivatePages()).
void MovePrivate(CluWindowState& window,
                 const std::vector<std::string>& ids,
                 const DropTarget& target,
                 bool sidebar_drop,
                 base::OnceCallback<void(mojom::CallResultPtr)> callback) {
  const base::expected<void, TreeError> moved =
      window.MovePrivatePages(ids, target);
  if (!moved.has_value()) {
    MoveResult(std::move(callback), sidebar_drop,
               base::unexpected(moved.error()));
    return;
  }
  MoveResult(std::move(callback), sidebar_drop,
             space_actions::MoveStatus::kMoved);
}

void MoveResult(base::OnceCallback<void(mojom::CallResultPtr)> callback,
                bool sidebar_drop,
                base::expected<space_actions::MoveStatus, TreeError> result) {
  if (!result.has_value()) {
    std::move(callback).Run(TreeErrorResult(result.error()));
    return;
  }
  if (result.value() == space_actions::MoveStatus::kNeedsConfirmation) {
    std::move(callback).Run(ValueResult(base::Value(
        base::DictValue()
            .Set("status", "needs-confirmation")
            .Set("reason", "cross-profile"))));
    return;
  }
  if (sidebar_drop) {
    PerformReorderHaptic();
  }
  std::move(callback).Run(
      ValueResult(base::Value(base::DictValue().Set("status", "moved"))));
}

// SPACE_COLORS, in the order of the generated color enums.
constexpr auto kColorNames = std::to_array<const char*>(
    {"slate", "red", "orange", "amber", "lime", "green", "teal", "cyan", "blue",
     "indigo", "violet", "pink"});

template <typename Color>
std::optional<std::string> ColorName(const std::optional<Color>& color) {
  if (!color) {
    return std::nullopt;
  }
  const size_t index = static_cast<size_t>(*color);
  if (index >= kColorNames.size()) {
    return std::string("?");
  }
  return std::string(kColorNames[index]);
}

std::optional<SpaceIconInput> IconOf(const mojom::SpaceIconPtr& icon) {
  if (!icon) {
    return std::nullopt;
  }
  if (icon->is_emoji()) {
    return SpaceIconInput{.emoji = true, .value = icon->get_emoji()->value};
  }
  if (icon->is_symbol()) {
    // An index past SPACE_SYMBOLS keeps symbol = true with an empty value, which the space list refuses.
    return SpaceIconInput{
        .value = SpaceSymbolAt(static_cast<size_t>(icon->get_symbol()->value))
                     .value_or(std::string()),
        .symbol = true};
  }
  return SpaceIconInput{};
}

mojom::CallResultPtr SpacesErrorResult(SpacesError error) {
  switch (error) {
    case SpacesError::kNotFound:
      return ErrorResult(mojom::ErrorCode::kNotFound, "no such space or profile");
    case SpacesError::kBadPayload:
      return ErrorResult(mojom::ErrorCode::kBadPayload);
    default:
      return RejectedResult(SpacesErrorReason(error));
  }
}

mojom::CallResultPtr NoSpaces() {
  return ErrorResult(mojom::ErrorCode::kNotAllowed,
                     "a private window has no spaces");
}

gfx::Rect RectOf(const mojom::Rect& rect) {
  return gfx::ToEnclosingRect(
      gfx::RectF(static_cast<float>(rect.x), static_cast<float>(rect.y),
                 static_cast<float>(std::max(0.0, rect.width)),
                 static_cast<float>(std::max(0.0, rect.height))));
}

gfx::Rect AnchorRect(const mojom::AnchorPtr& anchor) {
  if (anchor->is_rect()) {
    return RectOf(*anchor->get_rect());
  }
  const mojom::PointPtr& point = anchor->get_point();
  return gfx::Rect(static_cast<int>(point->x), static_cast<int>(point->y), 0,
                   0);
}

}  // namespace

// state.* --------------------------------------------------------------------

CluStateHandler::CluStateHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluStateHandler::~CluStateHandler() = default;

void CluStateHandler::Get(GetCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  std::move(callback).Run(ValueResult(base::Value(window_->CurrentState())));
}

// ui.* -----------------------------------------------------------------------

CluUiHandler::CluUiHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluUiHandler::~CluUiHandler() = default;

void CluUiHandler::Ready(ReadyCallback callback) {
  std::move(callback).Run(window_ ? NullResult() : WindowGone());
}

// overlay.* ------------------------------------------------------------------

CluOverlayHandler::CluOverlayHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluOverlayHandler::~CluOverlayHandler() = default;

void CluOverlayHandler::Respond(mojom::OverlayRespondInputPtr input,
                                RespondCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  // The guard checked the JSON text and its caps.
  std::optional<base::Value> result =
      base::JSONReader::Read(input->result, base::JSON_PARSE_RFC);
  if (!result) {
    std::move(callback).Run(ErrorResult(mojom::ErrorCode::kBadPayload));
    return;
  }
  std::move(callback).Run(
      window_->RespondOverlay(input->instance_id, *result)
          ? NullResult()
          : ErrorResult(mojom::ErrorCode::kNotFound, "no such surface"));
}

void CluOverlayHandler::Close(mojom::OverlayCloseInputPtr input,
                              CloseCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  std::move(callback).Run(
      window_->CloseOverlayInstance(input->instance_id)
          ? NullResult()
          : ErrorResult(mojom::ErrorCode::kNotFound, "no such surface"));
}

// commands.* -----------------------------------------------------------------

CluCommandsHandler::CluCommandsHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluCommandsHandler::~CluCommandsHandler() = default;

void CluCommandsHandler::Run(mojom::CommandsRunInputPtr input,
                             RunCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  const auto table = CommandTable();
  if (std::ranges::none_of(table, [&](const CommandSpec& spec) {
        return input->id == spec.id;
      })) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "no such command"));
    return;
  }
  if (!window_->RunCommand(input->id)) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotImplemented, input->id));
    return;
  }
  std::move(callback).Run(NullResult());
}

// tabs.* ---------------------------------------------------------------------

CluTabsHandler::CluTabsHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluTabsHandler::~CluTabsHandler() = default;

void CluTabsHandler::Create(mojom::TabsCreateInputPtr input,
                            CreateCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  base::expected<std::string, std::string> id = window_->CreateRow(
      GURL(input->url), input->space_id, input->activate.value_or(true));
  if (!id.has_value()) {
    std::move(callback).Run(
        id.error() == "not-found"
            ? ErrorResult(mojom::ErrorCode::kNotFound, "no such space")
            : RejectedResult(id.error()));
    return;
  }
  std::move(callback).Run(
      ValueResult(base::Value(base::DictValue().Set("tabId", id.value()))));
}

void CluTabsHandler::Activate(mojom::TabsActivateInputPtr input,
                              ActivateCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  std::move(callback).Run(window_->ActivateRow(input->tab_id) ? NullResult()
                                                               : TabNotFound());
}

void CluTabsHandler::Close(mojom::TabsCloseInputPtr input,
                           CloseCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (input->tab_id && !RowExists(*window_, *input->tab_id)) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  window_->CloseRowCommand(input->tab_id);
  std::move(callback).Run(NullResult());
}

void CluTabsHandler::Duplicate(mojom::TabsDuplicateInputPtr input,
                               DuplicateCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (!window_->model()) {
    // A private window keeps no rows: the page on screen goes through its command, which is Chromium's own Duplicate.
    const std::string active = window_->ActiveRowId();
    std::move(callback).Run(input->tab_id.value_or(active) == active &&
                                    window_->RunCommand("tabs.duplicate")
                                ? NullResult()
                                : NoRows());
    return;
  }
  const std::string id = input->tab_id.value_or(window_->ActiveRowId());
  const bool select = !input->background.value_or(false);
  std::move(callback).Run(window_->DuplicateRow(id, select) ? NullResult()
                                                            : TabNotFound());
}

void CluTabsHandler::SetMuted(mojom::TabsSetMutedInputPtr input,
                              SetMutedCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (!RowExists(*window_, input->tab_id)) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  window_->SetRowMuted(input->tab_id, input->muted);
  std::move(callback).Run(NullResult());
}

void CluTabsHandler::Rename(mojom::TabsRenameInputPtr input,
                            RenameCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model && window_ && window_->has_own_tabs()) {
    // A private window's page keeps its name itself (CluPageName); the same cleaning and cap as a row's.
    tabs::TabInterface* tab = window_->FindTab(input->node_id);
    if (!tab) {
      std::move(callback).Run(TabNotFound());
      return;
    }
    CluPageName::Set(tab->GetContents(), CleanName(input->title));
    window_->MarkDirty();
    std::move(callback).Run(NullResult());
    return;
  }
  if (!model) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  TabNode* node = model->mutable_tree().Mutable(input->node_id);
  if (!node) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "no such tab or folder"));
    return;
  }
  // The name is cleaned and capped; an empty name clears a tab's override and leaves a folder as it was.
  const std::string name = CleanName(input->title);
  if (node->is_folder() && name.empty()) {
    std::move(callback).Run(NullResult());
    return;
  }
  node->title_override =
      name.empty() ? std::nullopt : std::optional<std::string>(name);
  model->Commit();
  std::move(callback).Run(NullResult());
}

void CluTabsHandler::SetIcon(mojom::TabsSetIconInputPtr input,
                             SetIconCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  const TabNode* node = model->tree().Get(input->node_id);
  if (!node) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "no such tab or folder"));
    return;
  }
  if (node->is_tab() && node->section != Section::kPinned) {
    std::move(callback).Run(RejectedResult("bad-target"));
    return;
  }
  if (input->icon && !IsOneEmoji(*input->icon)) {
    std::move(callback).Run(RejectedResult("not-one-emoji"));
    return;
  }
  model->mutable_tree().Mutable(input->node_id)->custom_icon = input->icon;
  model->Commit();
  std::move(callback).Run(NullResult());
}

void CluTabsHandler::Move(mojom::TabsMoveInputPtr input,
                          MoveCallback callback) {
  if (window_ && !window_->model() && window_->has_own_tabs()) {
    MovePrivate(*window_, {input->node_id}, ToTarget(input->target),
                input->drop.value_or(false), std::move(callback));
    return;
  }
  if (!window_ || !window_->model()) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  // A target in a space of another profile answers needs-confirmation until `confirmed`, or asks in the overlay with
  // `ask`.
  space_actions::MoveRows(
      window_.get(), {input->node_id}, ToTarget(input->target),
      input->confirmed.value_or(false), input->ask.value_or(false),
      base::BindOnce(&MoveResult, std::move(callback),
                     input->drop.value_or(false)));
}

// A sidebar drag's drop target entered a new slot: one trackpad tick, under Advanced's switch and the frame cap.
void CluTabsHandler::DragHaptic(DragHapticCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  PerformDragHaptic();
  std::move(callback).Run(NullResult());
}

void CluTabsHandler::Bulk(mojom::TabsBulkInputPtr input,
                          BulkCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model && window_ && window_->has_own_tabs() && input->is_move()) {
    // A multi-select drag in a private window: its pages move together within its one list.
    MovePrivate(*window_, input->get_move()->tab_ids,
                ToTarget(input->get_move()->target),
                input->get_move()->drop.value_or(false), std::move(callback));
    return;
  }
  if (!model) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  const std::vector<std::string>& raw_ids =
      input->is_move() ? input->get_move()->tab_ids
                       : input->get_action()->tab_ids;
  std::vector<std::string> ids;
  for (const std::string& id : raw_ids) {
    const TabNode* node = model->tree().Get(id);
    if (node && node->is_tab() && !std::ranges::contains(ids, id)) {
      ids.push_back(id);
    }
  }
  if (ids.empty()) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  if (input->is_move() && input->get_move()->tidy.value_or(false)) {
    const DropTarget target = ToTarget(input->get_move()->target);
    const base::expected<void, TreeError> moved =
        target.section == Section::kToday
            ? window_->TidyRows(ids, target.space_id)
            : base::unexpected(TreeError::kBadTarget);
    std::move(callback).Run(
        moved.has_value()
            ? ValueResult(base::Value(base::DictValue().Set("status", "moved")))
            : TreeErrorResult(moved.error()));
    return;
  }
  if (input->is_move()) {
    space_actions::MoveRows(window_.get(), ids,
                            ToTarget(input->get_move()->target),
                            input->get_move()->confirmed.value_or(false),
                            input->get_move()->ask.value_or(false),
                            base::BindOnce(
                                &MoveResult, std::move(callback),
                                input->get_move()->drop.value_or(false)));
    return;
  }
  const char* picked = nullptr;
  switch (input->get_action()->action) {
    case mojom::TabsBulkInputActionAction::kArchive:
      picked = kMenuBulkArchive;
      break;
    case mojom::TabsBulkInputActionAction::kClose:
      picked = kMenuBulkClose;
      break;
    case mojom::TabsBulkInputActionAction::kCopyUrls:
      picked = kMenuBulkCopy;
      break;
    case mojom::TabsBulkInputActionAction::kCopyUrlsMarkdown:
      picked = kMenuBulkCopyMarkdown;
      break;
    case mojom::TabsBulkInputActionAction::kAddToSplit: {
      // The selected tabs become one split (two for now; more shows
      // the "split full" toast).
      base::expected<std::string, std::string> split =
          window_->multitask().CreateSplit(ids, SplitDir::kRow, ids.front());
      std::move(callback).Run(
          split.has_value() ? ValueResult(base::Value(
                                  base::DictValue().Set("status", "done")))
                            : RejectedResult(split.error()));
      return;
    }
  }
  window_->tab_menu().RunBulk(ids, picked);
  std::move(callback).Run(
      ValueResult(base::Value(base::DictValue().Set("status", "done"))));
}

// Tidy Today with the on-device model (ai.tidyTabs): rio-ai groups the space's Today tabs by topic and they move
// into that order, the tabs of a split kept together. Without a model, or with an answer that is not groups, the
// sidebar tidies by site with its rules (src/shared/tidy.ts).
void CluTabsHandler::TidyToday(mojom::TabsTidyTodayInputPtr input,
                               TidyTodayCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  if (!model->FindSpace(input->space_id)) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "no such space"));
    return;
  }
  auto status = [](const char* value) {
    return ValueResult(base::Value(base::DictValue().Set("status", value)));
  };
  const std::vector<std::string> ids = model->tree().Today(input->space_id);
  // The prompt stays small; a longer Today is tidied by the rules.
  constexpr size_t kMaxModelTabs = 60;
  if (ids.size() < 2 || ids.size() > kMaxModelTabs) {
    std::move(callback).Run(status(ids.size() < 2 ? "unchanged" : "no-model"));
    return;
  }
  std::vector<std::string> lines;
  for (size_t i = 0; i < ids.size(); ++i) {
    const TabNode* node = model->tree().Get(ids[i]);
    std::string title = node ? node->title_override.value_or(node->title) : "";
    const GURL url(node ? node->url : std::string());
    // A tab not loaded yet has no title: its address says what it is.
    if (title.empty()) {
      title = base::StrCat({url.host(), url.path()});
    }
    base::TruncateUTF8ToByteSize(title, 120, &title);
    lines.push_back(base::StrCat({base::NumberToString(i + 1), ". ", title,
                                  " (", url.host(), ")"}));
  }
  AskOnDeviceModel(
      {"tidy", base::JoinString(lines, "\n")},
      base::BindOnce(
          [](base::WeakPtr<CluWindowState> window, std::string space_id,
             std::vector<std::string> ids, bool preview,
             TidyTodayCallback callback, std::optional<std::string> answer) {
            auto status = [](const char* value) {
              return ValueResult(
                  base::Value(base::DictValue().Set("status", value)));
            };
            CluModelService* m = window ? window->model() : nullptr;
            const std::optional<std::vector<TidyGroup>> topics =
                answer ? TidyGroupsFromModel(*answer, static_cast<int>(ids.size()))
                       : std::nullopt;
            if (!topics) {
              std::move(callback).Run(status("no-model"));
              return;
            }
            // Today changed while the model thought: nothing moves.
            if (!m || m->tree().Today(space_id) != ids) {
              std::move(callback).Run(status("unchanged"));
              return;
            }
            std::vector<int> order;
            for (const TidyGroup& topic : *topics) {
              order.insert(order.end(), topic.indexes.begin(),
                           topic.indexes.end());
            }
            // The Tidy Tabs preview: the topics with their tabs, a split's tabs under the topic of its first one.
            if (preview) {
              base::ListValue groups;
              std::vector<std::string> listed;
              for (const TidyGroup& topic : *topics) {
                base::ListValue tab_ids;
                for (const int index : topic.indexes) {
                  const std::string& id = ids[index];
                  if (std::ranges::contains(listed, id)) {
                    continue;
                  }
                  const TabNode* node = m->tree().Get(id);
                  const std::optional<std::string> split =
                      node ? node->split_id : std::nullopt;
                  for (const std::string& other : ids) {
                    const TabNode* member = m->tree().Get(other);
                    if (other == id ||
                        (split && member && member->split_id == split &&
                         !std::ranges::contains(listed, other))) {
                      listed.push_back(other);
                      tab_ids.Append(other);
                    }
                  }
                }
                if (!tab_ids.empty()) {
                  groups.Append(base::DictValue()
                                    .Set("topic", topic.topic)
                                    .Set("tabIds", std::move(tab_ids)));
                }
              }
              std::move(callback).Run(ValueResult(base::Value(
                  base::DictValue()
                      .Set("status", "preview")
                      .Set("groups", std::move(groups)))));
              return;
            }
            std::vector<std::string> sorted;
            for (const int index : order) {
              const std::string& id = ids[index];
              if (std::ranges::contains(sorted, id)) {
                continue;
              }
              const TabNode* node = m->tree().Get(id);
              const std::optional<std::string> split =
                  node ? node->split_id : std::nullopt;
              if (!split) {
                sorted.push_back(id);
                continue;
              }
              // A split's tabs land together where its first one lands.
              for (const std::string& other : ids) {
                const TabNode* member = m->tree().Get(other);
                if (member && member->split_id == split) {
                  sorted.push_back(other);
                }
              }
            }
            if (sorted == ids) {
              std::move(callback).Run(status("unchanged"));
              return;
            }
            const base::expected<void, TreeError> moved =
                window->TidyRows(sorted, space_id);
            std::move(callback).Run(moved.has_value()
                                        ? status("tidied")
                                        : TreeErrorResult(moved.error()));
          },
          window_, input->space_id, ids, input->preview.value_or(false),
          std::move(callback)));
}

void CluTabsHandler::TogglePin(mojom::TabsTogglePinInputPtr input,
                               TogglePinCallback callback) {
  if (!window_ || !window_->model()) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  base::expected<void, TreeError> moved =
      window_->TogglePin(input->tab_id.value_or(window_->ActiveRowId()));
  std::move(callback).Run(moved.has_value() ? NullResult()
                                            : TreeErrorResult(moved.error()));
}

void CluTabsHandler::ResetToPinned(mojom::TabsResetToPinnedInputPtr input,
                                   ResetToPinnedCallback callback) {
  if (!window_ || !window_->model()) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  if (!RowExists(*window_, input->tab_id)) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  std::move(callback).Run(window_->ResetToPinned(input->tab_id)
                              ? NullResult()
                              : RejectedResult("not-anchored"));
}

void CluTabsHandler::SetPinnedUrl(mojom::TabsSetPinnedUrlInputPtr input,
                                  SetPinnedUrlCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  TabNode* node = model->mutable_tree().Mutable(input->tab_id);
  if (!node || !node->is_tab()) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  if (!node->pinned_url) {
    std::move(callback).Run(RejectedResult("not-anchored"));
    return;
  }
  // The URL policy runs here again, whatever the prompt classified, on the page a rio:// URL names.
  const GURL url = ResolveCluUrl(GURL(input->url));
  if (!IsRestorableTabUrl(url.spec())) {
    std::move(callback).Run(RejectedResult("blocked-url"));
    return;
  }
  node->pinned_url = url.spec();
  model->Commit();
  std::move(callback).Run(NullResult());
}

void CluTabsHandler::Delete(mojom::TabsDeleteInputPtr input,
                            DeleteCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  const TabNode* node = model->tree().Get(input->node_id);
  if (!node || !node->is_tab()) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  // An anchored row goes to the archive with reason delete (a Today row with reason close).
  model->ArchiveRows({input->node_id}, ArchiveReason::kClose, window_.get());
  std::move(callback).Run(NullResult());
}

void CluTabsHandler::ToNewWindow(mojom::TabsToNewWindowInputPtr input,
                                 ToNewWindowCallback callback) {
  if (!window_ || !window_->model()) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  if (!RowExists(*window_, input->tab_id)) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  std::move(callback).Run(window_->MoveRowToNewWindow(input->tab_id)
                              ? NullResult()
                              : RejectedResult("shown-elsewhere"));
}

void CluTabsHandler::OpenMenu(mojom::TabsOpenMenuInputPtr input,
                              OpenMenuCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  const char* menu = "row";
  switch (input->menu) {
    case mojom::TabsOpenMenuInputMenu::kRow:
      menu = "row";
      break;
    case mojom::TabsOpenMenuInputMenu::kEmpty:
      menu = "empty";
      break;
    case mojom::TabsOpenMenuInputMenu::kNew:
      menu = "new";
      break;
    case mojom::TabsOpenMenuInputMenu::kMore:
      menu = "more";
      break;
    case mojom::TabsOpenMenuInputMenu::kSpace:
      menu = "space";
      break;
    case mojom::TabsOpenMenuInputMenu::kSplit:
      menu = "split";
      break;
    case mojom::TabsOpenMenuInputMenu::kGroup:
      menu = "group";
      break;
    case mojom::TabsOpenMenuInputMenu::kReload:
      menu = "reload";
      break;
    case mojom::TabsOpenMenuInputMenu::kAddress:
      menu = "address";
      break;
  }
  // A row menu opened from the hover peek holds the peek open until it closes (openedFrom).
  const bool from_peek = window_->sidebar_peek().is_open() &&
                         input->opened_from ==
                             window_->sidebar_peek().instance_id();
  if (from_peek) {
    window_->sidebar_peek().MenuOpened();
  }
  window_->set_menu_light(input->light);
  window_->OpenMenu(
      menu, input->node_id, input->tab_ids.value_or(std::vector<std::string>()),
      AnchorRect(input->anchor),
      base::BindOnce(
          [](base::WeakPtr<CluWindowState> window, bool from_peek,
             OpenMenuCallback callback, std::optional<std::string> rename) {
            if (window && from_peek) {
              window->sidebar_peek().MenuClosed();
            }
            std::move(callback).Run(ValueResult(base::Value(
                base::DictValue().Set("rename", rename ? base::Value(*rename)
                                                       : base::Value()))));
          },
          window_, from_peek, std::move(callback)));
}

void CluTabsHandler::Hover(mojom::TabsHoverInputPtr input,
                           HoverCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  std::optional<gfx::Rect> anchor;
  if (input->anchor) {
    anchor = RectOf(*input->anchor);
  }
  // The open preview card started its grow.
  if (input->growing) {
    if (input->tab_id && *input->growing) {
      window_->HoverCardGrowing(*input->tab_id);
    }
    std::move(callback).Run(NullResult());
    return;
  }
  // Gmail's card holding itself open, or letting go.
  if (input->held) {
    if (input->tab_id) {
      window_->HoldHover(*input->tab_id, *input->held);
    }
    std::move(callback).Run(NullResult());
    return;
  }
  // The pointer leaving a row (no tab) fades the title pill out; Rio's own reasons to hide it do so at once.
  window_->Hover(input->tab_id, anchor, /*fade=*/!input->tab_id);
  std::move(callback).Run(NullResult());
}

void CluTabsHandler::OpenMail(mojom::TabsOpenMailInputPtr input,
                              OpenMailCallback callback) {
  if (!window_ || !window_->model()) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  if (!RowExists(*window_, input->tab_id)) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  std::move(callback).Run(window_->OpenMail(input->tab_id, input->url)
                              ? NullResult()
                              : RejectedResult("blocked-url"));
}

// folders.* and sections.* -------------------------------------------------------

CluFoldersHandler::CluFoldersHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluFoldersHandler::~CluFoldersHandler() = default;

void CluFoldersHandler::Create(mojom::FoldersCreateInputPtr input,
                               CreateCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  base::expected<std::string, TreeError> folder =
      model->mutable_tree().CreateFolder(
          input->space_id, input->parent_id.value_or(std::string()),
          std::string(), std::nullopt, model->NowMs());
  if (!folder.has_value()) {
    std::move(callback).Run(TreeErrorResult(folder.error()));
    return;
  }
  model->Commit();
  std::move(callback).Run(ValueResult(
      base::Value(base::DictValue().Set("folderId", folder.value()))));
}

void CluFoldersHandler::CreateLive(mojom::FoldersCreateLiveInputPtr input,
                                   CreateLiveCallback callback) {
  if (!window_ || !window_->model()) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  std::string_view kind = kLiveFeed;
  if (input->kind == mojom::FoldersCreateLiveInputKind::kGithubReleases) {
    kind = kLiveGithubReleases;
  } else if (input->kind == mojom::FoldersCreateLiveInputKind::kGithubCommits) {
    kind = kLiveGithubCommits;
  }
  base::expected<std::string, std::string> folder = CluLiveFolders::Get().Create(
      *window_, input->space_id, kind, input->source);
  if (!folder.has_value()) {
    std::move(callback).Run(
        folder.error() == "bad-source"
            ? ErrorResult(mojom::ErrorCode::kBadPayload, "no feed there")
            : ErrorResult(mojom::ErrorCode::kNotFound, "no such space"));
    return;
  }
  std::move(callback).Run(ValueResult(
      base::Value(base::DictValue().Set("folderId", folder.value()))));
}

void CluFoldersHandler::SetCollapsed(mojom::FoldersSetCollapsedInputPtr input,
                                     SetCollapsedCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  const TabNode* node = model->tree().Get(input->folder_id);
  if (!node || !node->is_folder()) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "no such folder"));
    return;
  }
  model->mutable_tree().Mutable(input->folder_id)->collapsed = input->collapsed;
  model->Commit();
  std::move(callback).Run(NullResult());
}

void CluFoldersHandler::Peek(mojom::FoldersPeekInputPtr input,
                             PeekCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  std::optional<gfx::Rect> rect;
  if (input->rect) {
    rect = RectOf(*input->rect);
  }
  std::move(callback).Run(
      window_->FolderPeek(input->folder_id, rect, input->held)
          ? NullResult()
          : ErrorResult(mojom::ErrorCode::kNotFound, "no such folder"));
}

void CluFoldersHandler::Delete(mojom::FoldersDeleteInputPtr input,
                               DeleteCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  const TabNode* node = model->tree().Get(input->folder_id);
  if (!node || !node->is_folder()) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "no such folder"));
    return;
  }
  // Its tabs go, flattened and in order, to the top of Today; nothing is lost.
  std::ignore = model->DeleteFolder(input->folder_id, window_.get());
  std::move(callback).Run(NullResult());
}

CluSectionsHandler::CluSectionsHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluSectionsHandler::~CluSectionsHandler() = default;

void CluSectionsHandler::SetPinnedCollapsed(
    mojom::SectionsSetPinnedCollapsedInputPtr input,
    SetPinnedCollapsedCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  if (!model->FindSpace(input->space_id)) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "no such space"));
    return;
  }
  model->mutable_tree().MutableSpaceState(input->space_id).pinned_collapsed =
      input->collapsed;
  model->Commit();
  std::move(callback).Run(NullResult());
}

// archive.* and switcher.* ------------------------------------------------------

CluArchiveHandler::CluArchiveHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluArchiveHandler::~CluArchiveHandler() = default;

void CluArchiveHandler::List(mojom::ArchiveListInputPtr input,
                             ListCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  // A private window keeps no archive; another profile's archive is not this window's to read.
  if (!model || input->profile_id != model->profile_id()) {
    std::move(callback).Run(ValueResult(base::Value(
        base::DictValue()
            .Set("rows", base::ListValue())
            .Set("nextCursor", base::Value()))));
    return;
  }
  const std::string profile_id = model->profile_id();
  model->ListArchive(
      input->query.value_or(std::string()), input->cursor.value_or(std::string()),
      input->limit.value_or(100),
      base::BindOnce(
          [](ListCallback callback, std::string profile_id, ArchivePage page) {
            base::ListValue rows;
            for (const ArchiveRow& row : page.rows) {
              const std::optional<std::string> favicon =
                  FaviconUrlFor(GURL(row.url));
              rows.Append(
                  base::DictValue()
                      .Set("id", row.id)
                      .Set("profileId", profile_id)
                      .Set("spaceId", row.space_id.empty()
                                          ? base::Value()
                                          : base::Value(row.space_id))
                      .Set("title", row.title)
                      .Set("url", StateUrl(GURL(row.url)))
                      .Set("favicon",
                           favicon ? base::Value(*favicon) : base::Value())
                      .Set("reason", ArchiveReasonName(row.reason))
                      .Set("archivedAt",
                           static_cast<double>(row.archived_at)));
            }
            std::move(callback).Run(ValueResult(base::Value(
                base::DictValue()
                    .Set("rows", std::move(rows))
                    .Set("nextCursor", page.next_cursor
                                           ? base::Value(*page.next_cursor)
                                           : base::Value()))));
          },
          std::move(callback), profile_id));
}

void CluArchiveHandler::Restore(mojom::ArchiveRestoreInputPtr input,
                                RestoreCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  model->RestoreArchive(
      input->archive_id, window_.get(),
      base::BindOnce(
          [](RestoreCallback callback, std::optional<std::string> error) {
            if (!error) {
              std::move(callback).Run(NullResult());
            } else if (*error == "not-found") {
              std::move(callback).Run(
                  ErrorResult(mojom::ErrorCode::kNotFound, "no such row"));
            } else {
              std::move(callback).Run(RejectedResult(*error));
            }
          },
          std::move(callback)));
}

void CluArchiveHandler::Delete(mojom::ArchiveDeleteInputPtr input,
                               DeleteCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  model->DeleteArchive(
      input->archive_id,
      base::BindOnce(
          [](DeleteCallback callback, bool removed) {
            std::move(callback).Run(
                removed ? NullResult()
                        : ErrorResult(mojom::ErrorCode::kNotFound,
                                      "no such row"));
          },
          std::move(callback)));
}

void CluArchiveHandler::Open(OpenCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  window_->SetArchivePanel(true);
  std::move(callback).Run(NullResult());
}

void CluArchiveHandler::Close(CloseCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  window_->SetArchivePanel(false);
  std::move(callback).Run(NullResult());
}

void CluArchiveHandler::ShareRio(mojom::ArchiveShareRioInputPtr input,
                                 ShareRioCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  window_->ShareRio(input->anchor ? RectOf(*input->anchor) : gfx::Rect());
  std::move(callback).Run(NullResult());
}

// The Library's Spaces view asks to be wide enough for every card and its "+"; 0 means the default 417.
void CluArchiveHandler::SetWidth(mojom::ArchiveSetWidthInputPtr input,
                                 SetWidthCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  window_->shell().SetLibraryWidth(input->width);
  std::move(callback).Run(NullResult());
}

void CluArchiveHandler::ClearToday(mojom::ArchiveClearTodayInputPtr input,
                                   ClearTodayCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  if (input->space_id && !model->FindSpace(*input->space_id)) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "no such space"));
    return;
  }
  window_->ClearToday(input->space_id);
  std::move(callback).Run(NullResult());
}

void CluArchiveHandler::UndoClear(UndoClearCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model) {
    std::move(callback).Run(window_ ? NoRows() : WindowGone());
    return;
  }
  model->UndoClear();
  std::move(callback).Run(NullResult());
}

void CluArchiveHandler::ReopenClosed(ReopenClosedCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  window_->ReopenClosed();
  std::move(callback).Run(NullResult());
}

CluSwitcherHandler::CluSwitcherHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluSwitcherHandler::~CluSwitcherHandler() = default;

void CluSwitcherHandler::Respond(mojom::SwitcherRespondInputPtr input,
                                 RespondCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (input->action == mojom::SwitcherRespondInputAction::kPoint) {
    window_->switcher().Point(input->tab_id.value_or(std::string()));
  } else {
    window_->switcher().Respond(
        input->action == mojom::SwitcherRespondInputAction::kCommit,
        input->tab_id);
  }
  std::move(callback).Run(NullResult());
}

// settings.* -------------------------------------------------------------------

namespace {

// Export Data's sections as the profiles answer: favorites by profile id, spaces by space id.
struct DataExportParts {
  std::map<std::string, std::string> favorites;
  std::map<std::string, std::string> spaces;
};
using DataExportRef = scoped_refptr<base::RefCountedData<DataExportParts>>;

// One profile's sections, once its rows are read. `spaces` holds its spaces' ids and names.
void CollectDataExport(DataExportRef parts,
                       std::string heading,
                       std::vector<std::pair<std::string, std::string>> spaces,
                       base::RepeatingClosure done,
                       std::string profile_id,
                       Profile* profile) {
  CluModelService* model = profile ? CluModelService::Get(profile) : nullptr;
  if (!model) {
    done.Run();
    return;
  }
  model->WhenLoaded(base::BindOnce(
      [](base::WeakPtr<CluModelService> model, DataExportRef parts,
         std::string heading,
         std::vector<std::pair<std::string, std::string>> spaces,
         std::string profile_id, base::RepeatingClosure done) {
        if (model) {
          const CluTabTree& tree = model->tree();
          parts->data.favorites[profile_id] = FavoritesMarkdown(tree, heading);
          for (const auto& [id, name] : spaces) {
            parts->data.spaces[id] = SpaceMarkdown(tree, id, name);
          }
        }
        done.Run();
      },
      model->GetWeakPtr(), std::move(parts), std::move(heading),
      std::move(spaces), std::move(profile_id), std::move(done)));
}

// On a blocking thread: the file in Downloads, " (1)" and on when the name is taken; empty when it cannot be written.
base::FilePath WriteDataExport(std::string text) {
  base::FilePath dir;
  if (!base::PathService::Get(chrome::DIR_DEFAULT_DOWNLOADS, &dir) ||
      !base::CreateDirectory(dir)) {
    return base::FilePath();
  }
  const base::FilePath path =
      base::GetUniquePath(dir.AppendASCII(kDataExportFileName));
  if (path.empty() || !base::WriteFile(path, text)) {
    return base::FilePath();
  }
  return path;
}

// Every space in switcher order, each profile's favorites before its first space, written and shown in Finder.
void FinishDataExport(DataExportRef parts,
                      std::vector<SpaceEntry> spaces,
                      base::WeakPtr<CluWindowState> window,
                      base::OnceCallback<void(mojom::CallResultPtr)> callback) {
  std::string text = kDataExportTitle;
  std::set<std::string> profiles_seen;
  for (const SpaceEntry& space : spaces) {
    if (profiles_seen.insert(space.profile_id).second) {
      auto favorites = parts->data.favorites.find(space.profile_id);
      if (favorites != parts->data.favorites.end()) {
        text += favorites->second;
      }
    }
    auto section = parts->data.spaces.find(space.id);
    if (section != parts->data.spaces.end()) {
      text += section->second;
    }
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE, {base::MayBlock(), base::TaskPriority::USER_VISIBLE},
      base::BindOnce(&WriteDataExport, std::move(text)),
      base::BindOnce(
          [](base::WeakPtr<CluWindowState> window,
             base::OnceCallback<void(mojom::CallResultPtr)> callback,
             base::FilePath path) {
            if (path.empty()) {
              std::move(callback).Run(
                  ErrorResult(mojom::ErrorCode::kRejected,
                              "the export could not be saved to Downloads"));
              return;
            }
            if (window) {
              platform_util::ShowItemInFolder(window->profile(), path);
            }
            std::move(callback).Run(ValueResult(base::Value(
                base::DictValue().Set("file", path.BaseName().AsUTF8Unsafe()))));
          },
          std::move(window), std::move(callback)));
}

// settings.openBrowser's answer once a profile's window took the page, or none could open.
void AnswerPageOpened(CluSettingsHandler::OpenBrowserCallback callback,
                      bool opened) {
  std::move(callback).Run(opened ? NullResult()
                                 : ErrorResult(mojom::ErrorCode::kNotImplemented,
                                               "the page could not be opened"));
}

}  // namespace


namespace {

// settings.readProfile's answer (ProfileSettings in src/shared/ipc/data.ts).
void AnswerProfileSettings(CluSettingsHandler::ReadProfileCallback callback,
                           base::WeakPtr<CluModelService> model,
                           base::WeakPtr<Profile> profile) {
  if (!model || !profile) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "no such profile"));
    return;
  }
  base::ListValue engines;
  for (const SearchEngineInfo& engine : SearchEngineChoices(profile.get())) {
    engines.Append(base::DictValue()
                       .Set("id", engine.id)
                       .Set("name", engine.name)
                       .Set("site", engine.site)
                       .Set("own", engine.own));
  }
  std::move(callback).Run(ValueResult(base::Value(
      base::DictValue()
          .Set("archiveAfterHours", model->archive_after_hours())
          .Set("engineId", DefaultSearchEngine(profile.get()).id)
          .Set("engines", std::move(engines)))));
}

// Runs `done` with the saved profile `profile_id`, loaded when it isn't in use, once its search engines are read. Null
// when there is none, or it went meanwhile.
void WithProfileEngines(const std::string& profile_id,
                        base::OnceCallback<void(Profile*)> done) {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!spaces || !spaces->list().FindProfile(profile_id)) {
    std::move(done).Run(nullptr);
    return;
  }
  spaces->LoadProfile(
      profile_id,
      base::BindOnce(
          [](base::OnceCallback<void(Profile*)> done, Profile* profile) {
            if (!profile) {
              std::move(done).Run(nullptr);
              return;
            }
            WhenSearchEnginesLoaded(
                profile, base::BindOnce(
                             [](base::WeakPtr<Profile> profile,
                                base::OnceCallback<void(Profile*)> done) {
                               std::move(done).Run(profile.get());
                             },
                             profile->GetWeakPtr(), std::move(done)));
          },
          std::move(done)));
}

}  // namespace

CluSettingsHandler::CluSettingsHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluSettingsHandler::~CluSettingsHandler() = default;

void CluSettingsHandler::Open(mojom::SettingsOpenInputPtr input,
                              OpenCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  std::string_view tab;
  if (input->section) {
    switch (*input->section) {
      case mojom::SettingsOpenInputSection::kGeneral:
        tab = "general";
        break;
      case mojom::SettingsOpenInputSection::kProfiles:
        tab = "profiles";
        break;
      case mojom::SettingsOpenInputSection::kAi:
        tab = "ai";
        break;
      case mojom::SettingsOpenInputSection::kAgents:
        tab = "agents";
        break;
      case mojom::SettingsOpenInputSection::kLinks:
        tab = "links";
        break;
      case mojom::SettingsOpenInputSection::kShortcuts:
        tab = "shortcuts";
        break;
      case mojom::SettingsOpenInputSection::kIcon:
        tab = "icon";
        break;
      case mojom::SettingsOpenInputSection::kAdvanced:
        tab = "advanced";
        break;
    }
  }
  if (!window_->OpenAppSettings(tab)) {
    std::move(callback).Run(ErrorResult(mojom::ErrorCode::kNotImplemented,
                                        "no Rio window for the settings"));
    return;
  }
  std::move(callback).Run(NullResult());
}

void CluSettingsHandler::OpenBrowser(mojom::SettingsOpenBrowserInputPtr input,
                                     OpenBrowserCallback callback) {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!window_ || !spaces) {
    std::move(callback).Run(WindowGone());
    return;
  }
  const GURL url = BrowserPageUrl(input->page);
  // Settings > Profiles names the profile picked in its list, whose window shows the page.
  const BrowserPageRoute route = RouteBrowserPage(
      spaces->list(), window_->state_profile_id(), input->profile_id);
  switch (route.kind) {
    case BrowserPageRoute::Kind::kThisWindow:
      // A window a cross-profile switch hid, or is hiding, comes back the way the switcher brings it,
      // so its group never shows two windows; the page opens there.
      if (window_->hidden_by_switch() || window_->switch_pending()) {
        mini_windows::OpenInternalPageForProfile(
            window_->profile(), window_->space_id(), url,
            base::BindOnce(&AnswerPageOpened, std::move(callback)));
        return;
      }
      if (!window_->OpenBrowserSettings(url)) {
        std::move(callback).Run(ErrorResult(mojom::ErrorCode::kNotImplemented,
                                            "the page could not be opened"));
        return;
      }
      break;
    case BrowserPageRoute::Kind::kProfileWindow:
      // The answer waits for the window, so a profile that can't load or a
      // window that can't open says so in the pane.
      spaces->LoadProfile(
          *input->profile_id,
          base::BindOnce(
              [](std::string space_id, GURL url, OpenBrowserCallback callback,
                 Profile* profile) {
                if (!profile) {
                  std::move(callback).Run(ErrorResult(
                      mojom::ErrorCode::kNotFound, "no such profile"));
                  return;
                }
                mini_windows::OpenInternalPageForProfile(
                    profile, space_id, url,
                    base::BindOnce(&AnswerPageOpened, std::move(callback)));
              },
              route.space_id, url, std::move(callback)));
      return;
    case BrowserPageRoute::Kind::kNoSpace:
      std::move(callback).Run(RejectedResult("no-space"));
      return;
    case BrowserPageRoute::Kind::kUnknownProfile:
      std::move(callback).Run(
          ErrorResult(mojom::ErrorCode::kNotFound, "no such profile"));
      return;
  }
  std::move(callback).Run(NullResult());
}

void CluSettingsHandler::ResetTranslatePrompts(
    ResetTranslatePromptsCallback callback) {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!window_ || !spaces) {
    std::move(callback).Run(WindowGone());
    return;
  }
  // The prompts are kept per profile and the button is app-wide: every Rio profile, loaded for it when it is not.
  const std::vector<ProfileEntry> profiles = spaces->list().profiles();
  for (const ProfileEntry& profile : profiles) {
    spaces->LoadProfile(profile.id, base::BindOnce([](Profile* loaded) {
                          if (loaded) {
                            clu::ResetTranslatePrompts(loaded->GetPrefs());
                          }
                        }));
  }
  std::move(callback).Run(NullResult());
}

void CluSettingsHandler::ExportData(ExportDataCallback callback) {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!window_ || !spaces) {
    std::move(callback).Run(WindowGone());
    return;
  }
  const std::vector<ProfileEntry> profiles = spaces->list().profiles();
  const std::vector<SpaceEntry> space_list = spaces->list().spaces();
  // Only profiles with a space show rows; favorites name their profile when more than one does.
  std::vector<ProfileEntry> used;
  for (const ProfileEntry& profile : profiles) {
    if (std::ranges::any_of(space_list, [&](const SpaceEntry& space) {
          return space.profile_id == profile.id;
        })) {
      used.push_back(profile);
    }
  }
  auto parts = base::MakeRefCounted<base::RefCountedData<DataExportParts>>();
  base::RepeatingClosure barrier = base::BarrierClosure(
      used.size(), base::BindOnce(&FinishDataExport, parts, space_list, window_,
                                  std::move(callback)));
  for (const ProfileEntry& profile : used) {
    std::vector<std::pair<std::string, std::string>> its_spaces;
    for (const SpaceEntry& space : space_list) {
      if (space.profile_id == profile.id) {
        its_spaces.emplace_back(space.id, space.name);
      }
    }
    std::string heading =
        used.size() > 1 ? base::StrCat({"Favorites (", profile.name, ")"})
                        : std::string("Favorites");
    spaces->LoadProfile(
        profile.id,
        base::BindOnce(&CollectDataExport, parts, std::move(heading),
                       std::move(its_spaces), barrier, profile.id));
  }
}

void CluSettingsHandler::OpenProfilesHelp(OpenProfilesHelpCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  std::move(callback).Run(window_->OpenProfilesHelp()
                              ? NullResult()
                              : RejectedResult("blocked-url"));
}

void CluSettingsHandler::ReadProfile(mojom::SettingsReadProfileInputPtr input,
                                     ReadProfileCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  // The profile's engines, then its rows: both are read after a profile not in use loads.
  WithProfileEngines(
      input->profile_id,
      base::BindOnce(
          [](ReadProfileCallback callback, Profile* profile) {
            CluModelService* model =
                profile ? CluModelService::Get(profile) : nullptr;
            if (!model) {
              std::move(callback).Run(
                  ErrorResult(mojom::ErrorCode::kNotFound, "no such profile"));
              return;
            }
            model->WhenLoaded(base::BindOnce(
                &AnswerProfileSettings, std::move(callback),
                model->GetWeakPtr(), profile->GetWeakPtr()));
          },
          std::move(callback)));
}

void CluSettingsHandler::ReadProfileTabs(
    mojom::SettingsReadProfileTabsInputPtr input,
    ReadProfileTabsCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!spaces || !spaces->list().FindProfile(input->profile_id)) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "no such profile"));
    return;
  }
  std::vector<std::string> space_ids;
  for (const SpaceEntry& space : spaces->list().spaces()) {
    if (space.profile_id == input->profile_id) {
      space_ids.push_back(space.id);
    }
  }
  spaces->LoadProfile(
      input->profile_id,
      base::BindOnce(
          [](std::vector<std::string> space_ids,
             ReadProfileTabsCallback callback, Profile* profile) {
            CluModelService* model =
                profile ? CluModelService::Get(profile) : nullptr;
            if (!model) {
              std::move(callback).Run(
                  ErrorResult(mojom::ErrorCode::kNotFound, "no such profile"));
              return;
            }
            model->WhenLoaded(base::BindOnce(
                [](base::WeakPtr<CluModelService> model,
                   std::vector<std::string> space_ids,
                   ReadProfileTabsCallback callback) {
                  base::ListValue tabs;
                  if (model) {
                    for (const ProfileTabRow& row :
                         ProfileTabRows(model->tree(), space_ids)) {
                      base::DictValue tab;
                      tab.Set("id", row.id);
                      tab.Set("title", row.title);
                      tab.Set("url", row.url);
                      if (!row.space_id.empty()) {
                        tab.Set("spaceId", row.space_id);
                      }
                      tabs.Append(std::move(tab));
                    }
                  }
                  std::move(callback).Run(ValueResult(base::Value(
                      base::DictValue().Set("tabs", std::move(tabs)))));
                },
                model->GetWeakPtr(), std::move(space_ids),
                std::move(callback)));
          },
          std::move(space_ids), std::move(callback)));
}

void CluSettingsHandler::AddEngine(mojom::SettingsAddEngineInputPtr input,
                                   AddEngineCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  WithProfileEngines(
      input->profile_id,
      base::BindOnce(
          [](std::string name, std::string url,
             AddEngineCallback callback, Profile* profile) {
            if (!profile) {
              std::move(callback).Run(
                  ErrorResult(mojom::ErrorCode::kNotFound, "no such profile"));
              return;
            }
            const base::expected<std::string, std::string> added =
                AddSearchEngine(profile, name, url);
            std::move(callback).Run(
                added.has_value()
                    ? ValueResult(base::Value(
                          base::DictValue().Set("id", added.value())))
                    : RejectedResult(added.error()));
          },
          input->name, input->url, std::move(callback)));
}

void CluSettingsHandler::RemoveEngine(mojom::SettingsRemoveEngineInputPtr input,
                                      RemoveEngineCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  WithProfileEngines(
      input->profile_id,
      base::BindOnce(
          [](std::string engine_id, RemoveEngineCallback callback,
             Profile* profile) {
            if (!profile) {
              std::move(callback).Run(
                  ErrorResult(mojom::ErrorCode::kNotFound, "no such profile"));
              return;
            }
            const std::optional<std::string> refused =
                RemoveSearchEngine(profile, engine_id);
            std::move(callback).Run(refused ? RejectedResult(*refused)
                                            : NullResult());
          },
          input->engine_id, std::move(callback)));
}

void CluSettingsHandler::Set(mojom::SettingsSetInputPtr input,
                             SetCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  const bool global = input->scope == "global";
  base::expected<base::Value, SettingError> value =
      CheckSetting(input->key, global, input->value);
  if (!value.has_value()) {
    // The guard lets any 64-character key and any JSON through; the registry decides (an invalid stored value would
    // read as the default anyway).
    std::move(callback).Run(ErrorResult(mojom::ErrorCode::kBadPayload,
                                        SettingErrorMessage(value.error())));
    return;
  }
  if (global) {
    CluAppSettings* settings = CluAppSettings::Get();
    if (!settings) {
      std::move(callback).Run(WindowGone());
      return;
    }
    settings->SetGlobal(input->key, std::move(value.value()));
    std::move(callback).Run(NullResult());
    return;
  }
  // A profile setting: the scope is a Clu profile id, this window's or another's (Settings has a profile picker).
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!spaces || !spaces->list().FindProfile(input->scope)) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "no such profile"));
    return;
  }
  auto apply = [](std::string key, base::Value value, SetCallback callback,
                  Profile* profile) {
    CluModelService* model = profile ? CluModelService::Get(profile) : nullptr;
    if (!model) {
      std::move(callback).Run(
          ErrorResult(mojom::ErrorCode::kNotFound, "no such profile"));
      return;
    }
    if (key == kSearchEngineIdKey) {
      // A profile loaded for this call has no engines yet.
      WhenSearchEnginesLoaded(
          profile,
          base::BindOnce(
              [](base::WeakPtr<Profile> profile, std::string engine_id,
                 SetCallback callback) {
                std::move(callback).Run(
                    SetDefaultSearchEngine(profile.get(), engine_id)
                        ? NullResult()
                        : ErrorResult(mojom::ErrorCode::kNotFound,
                                      "this profile offers no such engine"));
              },
              profile->GetWeakPtr(), value.GetString(), std::move(callback)));
      return;
    }
    // A profile key added to the registry needs its own branch here; it never lands in another key's value.
    if (key != kArchiveAfterHoursKey) {
      std::move(callback).Run(ErrorResult(mojom::ErrorCode::kNotImplemented,
                                          "no store for this setting"));
      return;
    }
    // Once the profile's rows are read.
    model->WhenLoaded(base::BindOnce(
        [](base::WeakPtr<CluModelService> model, double hours,
           SetCallback callback) {
          std::move(callback).Run(model && model->SetArchiveAfterHours(hours)
                                      ? NullResult()
                                      : ErrorResult(mojom::ErrorCode::kBadPayload,
                                                    "tabs.archiveAfterHours takes "
                                                    "12, 24, 168, 720 or -1"));
        },
        model->GetWeakPtr(), value.GetDouble(), std::move(callback)));
  };
  spaces->LoadProfile(input->scope,
                      base::BindOnce(apply, input->key, std::move(value.value()),
                                     std::move(callback)));
}

// nav.* ----------------------------------------------------------------------

CluNavHandler::CluNavHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluNavHandler::~CluNavHandler() = default;

void CluNavHandler::Back(mojom::NavBackInputPtr input, BackCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  tabs::TabInterface* tab = ResolveTab(*window_, input->tab_id);
  if (!tab) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  if (input->new_tab) {
    window_->GoInNewTab(tab, /*back=*/true,
                        *input->new_tab ==
                            mojom::NavBackInputNewTab::kForeground);
  } else {
    window_->GoBack(tab);
  }
  std::move(callback).Run(NullResult());
}

void CluNavHandler::Forward(mojom::NavForwardInputPtr input,
                            ForwardCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  tabs::TabInterface* tab = ResolveTab(*window_, input->tab_id);
  if (!tab) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  if (input->new_tab) {
    window_->GoInNewTab(tab, /*back=*/false,
                        *input->new_tab ==
                            mojom::NavForwardInputNewTab::kForeground);
  } else {
    window_->GoForward(tab);
  }
  std::move(callback).Run(NullResult());
}

void CluNavHandler::Stop(mojom::NavStopInputPtr input, StopCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  tabs::TabInterface* tab = ResolveTab(*window_, input->tab_id);
  if (!tab) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  window_->StopLoading(tab);
  std::move(callback).Run(NullResult());
}

void CluNavHandler::Reload(mojom::NavReloadInputPtr input,
                           ReloadCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  tabs::TabInterface* tab = ResolveTab(*window_, input->tab_id);
  if (!tab) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  window_->Reload(tab, input->hard.value_or(false));
  std::move(callback).Run(NullResult());
}

// zoom.* ---------------------------------------------------------------------

CluZoomHandler::CluZoomHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluZoomHandler::~CluZoomHandler() = default;

void CluZoomHandler::Step(mojom::ZoomStepInputPtr input,
                          StepCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  tabs::TabInterface* tab = ResolveTab(*window_, input->tab_id);
  content::WebContents* contents = tab ? tab->GetContents() : nullptr;
  if (!contents) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  // The guard has kept dir to -1, 0 or 1; PageZoom stops at Chromium's 25% and 500%.
  zoom::PageZoom::Zoom(contents, input->dir < 0   ? content::PAGE_ZOOM_OUT
                                 : input->dir > 0 ? content::PAGE_ZOOM_IN
                                                  : content::PAGE_ZOOM_RESET);
  window_->MarkDirty();
  double factor = 1;
  if (auto* zoom = zoom::ZoomController::FromWebContents(contents)) {
    factor = zoom->GetZoomPercent() / 100.0;
  }
  std::move(callback).Run(
      ValueResult(base::Value(base::DictValue().Set("factor", factor))));
}

// shell.* --------------------------------------------------------------------

CluShellHandler::CluShellHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluShellHandler::~CluShellHandler() = default;

void CluShellHandler::ToggleSidebar(ToggleSidebarCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  window_->shell().ToggleSidebar();
  std::move(callback).Run(NullResult());
}

void CluShellHandler::ToggleFocusMode(ToggleFocusModeCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  window_->shell().ToggleFocusMode();
  std::move(callback).Run(NullResult());
}

void CluShellHandler::ResetSidebarWidth(ResetSidebarWidthCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  window_->shell().ResetSidebarWidth();
  // Double-click resets to 214, which the next window starts with too.
  if (CluAppSettings* settings = CluAppSettings::Get(); settings && !window_->is_private()) {
    settings->SetGlobal(kLastSidebarWidthKey,
                        base::Value(window_->shell().chrome_state().sidebar_width));
  }
  std::move(callback).Run(NullResult());
}

void CluShellHandler::SetSidebarWidth(
    mojom::ShellSetSidebarWidthInputPtr input,
    SetSidebarWidthCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  const int before = window_->shell().chrome_state().sidebar_width;
  window_->shell().SetSidebarWidth(input->width);
  // A drag that reaches the 228 lock ticks the trackpad once (the frame holds the width there).
  if (const int after = window_->shell().chrome_state().sidebar_width;
      after == kSidebarLockWidth && before != after && !input->commit.value_or(false)) {
    PerformAlignmentHaptic();
  }
  // `commit` marks the end of a drag: the clamped width persists as shell.lastSidebarWidth.
  if (CluAppSettings* settings = CluAppSettings::Get();
      settings && input->commit.value_or(false) && !window_->is_private()) {
    settings->SetGlobal(kLastSidebarWidthKey,
                        base::Value(window_->shell().chrome_state().sidebar_width));
  }
  std::move(callback).Run(NullResult());
}

void CluShellHandler::OpenNavHistory(mojom::ShellOpenNavHistoryInputPtr input,
                                     OpenNavHistoryCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (!window_->ActiveTab()) {
    std::move(callback).Run(TabNotFound());
    return;
  }
  window_->OpenNavHistory(
      input->direction == mojom::ShellOpenNavHistoryInputDirection::kBack,
      gfx::ToEnclosingRect(gfx::RectF(input->anchor->x, input->anchor->y,
                                      input->anchor->width,
                                      input->anchor->height)));
  std::move(callback).Run(NullResult());
}

void CluShellHandler::SetSidebarPeek(mojom::ShellSetSidebarPeekInputPtr input,
                                     SetSidebarPeekCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (input->open) {
    window_->sidebar_peek().SetOpen(true);
    std::move(callback).Run(NullResult());
    return;
  }
  const bool kept = window_->sidebar_peek().CloseFromOverlay(
      input->instance_id, input->escape.value_or(false));
  std::move(callback).Run(
      ValueResult(base::Value(base::DictValue().Set("kept", kept))));
}

void CluShellHandler::Tooltip(mojom::ShellTooltipInputPtr input,
                              TooltipCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  std::optional<gfx::Rect> rect;
  if (input->rect) {
    rect = RectOf(*input->rect);
  }
  window_->Tooltip(input->label.value_or(std::string()),
                   input->chip.value_or(std::string()),
                   input->detail.value_or(std::string()),
                   input->keys.value_or(std::vector<std::string>()), rect,
                   input->above.value_or(false),
                   input->closing.value_or(false));
  std::move(callback).Run(NullResult());
}

void CluShellHandler::SetChrome(mojom::ShellSetChromeInputPtr input,
                                SetChromeCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  window_->shell().SetSplitChrome(
      input->mode == mojom::ShellSetChromeInputMode::kDark
          ? ui::ColorProviderKey::ColorMode::kDark
          : ui::ColorProviderKey::ColorMode::kLight);
  std::move(callback).Run(NullResult());
}

void CluShellHandler::HoldSidebarPeek(mojom::ShellHoldSidebarPeekInputPtr input,
                                      HoldSidebarPeekCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  window_->sidebar_peek().SetHeld(input->held);
  std::move(callback).Run(NullResult());
}

void CluShellHandler::PointerAlive(PointerAliveCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  window_->sidebar_peek().Alive();
  std::move(callback).Run(NullResult());
}

// spaces.* --------------------------------------------------------------------

CluSpacesHandler::CluSpacesHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluSpacesHandler::~CluSpacesHandler() = default;

void CluSpacesHandler::Create(mojom::SpacesCreateInputPtr input,
                              CreateCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  // A private window writes nothing to disk, so it never creates a saved space.
  if (window_->has_own_tabs()) {
    std::move(callback).Run(NoSpaces());
    return;
  }
  base::expected<std::string, SpacesError> id = space_actions::CreateSpace(
      window_.get(), input->name, IconOf(input->icon), ColorName(input->color),
      input->profile_id);
  if (!id.has_value()) {
    std::move(callback).Run(SpacesErrorResult(id.error()));
    return;
  }
  std::move(callback).Run(
      ValueResult(base::Value(base::DictValue().Set("spaceId", id.value()))));
}

void CluSpacesHandler::Update(mojom::SpacesUpdateInputPtr input,
                              UpdateCallback callback) {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!window_ || !spaces) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (window_->has_own_tabs()) {
    std::move(callback).Run(NoSpaces());
    return;
  }
  const SpaceEntry* before = spaces->list().FindSpace(input->space_id);
  const std::string old_color = before ? before->color : std::string();
  base::expected<void, SpacesError> updated =
      spaces->UpdateSpace(input->space_id, input->name, IconOf(input->icon),
                          ColorName(input->color));
  // A theme row that kept the old color's default colors follows the new color, so the space keeps the untouched
  // tint everywhere instead of the wheel's gray.
  if (const SpaceEntry* after = spaces->list().FindSpace(input->space_id);
      updated.has_value() && after && !old_color.empty() &&
      after->color != old_color) {
    if (CluAppSettings* settings = CluAppSettings::Get()) {
      settings->RecolorSpaceTheme(input->space_id, old_color, after->color);
    }
  }
  std::move(callback).Run(updated.has_value()
                              ? NullResult()
                              : SpacesErrorResult(updated.error()));
}

void CluSpacesHandler::SetPrivacy(mojom::SpacesSetPrivacyInputPtr input,
                                  SetPrivacyCallback callback) {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!window_ || !spaces) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (window_->has_own_tabs()) {
    std::move(callback).Run(NoSpaces());
    return;
  }
  // Privacy per space is a beta switch, off by default: with it off nothing is stored.
  if (!CluAppSettings::Get()->GetBool(kSpacePrivacySwitch)) {
    std::move(callback).Run(RejectedResult("space-privacy-off"));
    return;
  }
  SpacePrivacyPatch patch;
  patch.block_third_party_cookies = input->block_third_party_cookies;
  patch.keep_no_history = input->keep_no_history;
  patch.archive_after_hours = input->archive_after_hours;
  patch.allow_agents = input->allow_agents;
  base::expected<void, SpacesError> set =
      spaces->SetSpacePrivacy(input->space_id, patch);
  if (set.has_value() && patch.allow_agents == false) {
    CluAgentSessions::Get().CloseSpace(input->space_id);
  }
  if (set.has_value() && patch.keep_no_history.has_value()) {
    // Tabs already open in the space stop (or resume) recording history from now on.
    CluSpaceHistoryGuard::ApplyToOpenPages();
  }
  std::move(callback).Run(set.has_value() ? NullResult()
                                          : SpacesErrorResult(set.error()));
}

void CluSpacesHandler::Reorder(mojom::SpacesReorderInputPtr input,
                               ReorderCallback callback) {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!window_ || !spaces) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (window_->has_own_tabs()) {
    std::move(callback).Run(NoSpaces());
    return;
  }
  // toIndex is clamped to 0..n-1.
  base::expected<void, SpacesError> reordered =
      spaces->ReorderSpace(input->space_id, input->to_index);
  std::move(callback).Run(reordered.has_value()
                              ? NullResult()
                              : SpacesErrorResult(reordered.error()));
}

void CluSpacesHandler::Delete(mojom::SpacesDeleteInputPtr input,
                              DeleteCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (window_->has_own_tabs()) {
    std::move(callback).Run(NoSpaces());
    return;
  }
  space_actions::DeleteSpaceWithUndo(
      window_.get(), input->space_id,
      base::BindOnce(
          [](DeleteCallback callback,
             base::expected<void, SpacesError> result) {
            std::move(callback).Run(result.has_value()
                                        ? NullResult()
                                        : SpacesErrorResult(result.error()));
          },
          std::move(callback)));
}

void CluSpacesHandler::Switch(mojom::SpacesSwitchInputPtr input,
                              SwitchCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  // A private window has one space: switching is a no-op there.
  if (window_->has_own_tabs()) {
    std::move(callback).Run(NullResult());
    return;
  }
  SwitchTarget target;
  if (input->is_space_id()) {
    CluSpacesService* spaces = CluSpacesService::Get();
    const std::string& space_id = input->get_space_id()->space_id;
    if (!spaces || !spaces->list().FindSpace(space_id)) {
      std::move(callback).Run(
          ErrorResult(mojom::ErrorCode::kNotFound, "no such space"));
      return;
    }
    target.space_id = space_id;
  } else if (input->is_index()) {
    target.index = input->get_index()->index;
  } else {
    target.step = input->get_step()->step > 0 ? 1 : -1;
  }
  // An index past the end, a step past either end or the space already shown change nothing.
  space_actions::SwitchWindow(window_.get(), target);
  std::move(callback).Run(NullResult());
}

void CluSpacesHandler::SetProfile(mojom::SpacesSetProfileInputPtr input,
                                  SetProfileCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (window_->has_own_tabs()) {
    std::move(callback).Run(NoSpaces());
    return;
  }
  space_actions::SetSpaceProfile(
      input->space_id, input->profile_id, input->confirmed.value_or(false),
      base::BindOnce(
          [](SetProfileCallback callback,
             base::expected<space_actions::SetProfileResult, SpacesError>
                 result) {
            if (!result.has_value()) {
              std::move(callback).Run(SpacesErrorResult(result.error()));
              return;
            }
            if (result->needs_confirmation) {
              std::move(callback).Run(ValueResult(base::Value(
                  base::DictValue()
                      .Set("status", "needs-confirmation")
                      .Set("tabCount", result->tab_count))));
              return;
            }
            std::move(callback).Run(ValueResult(
                base::Value(base::DictValue().Set("status", "done"))));
          },
          std::move(callback)));
}

void CluSpacesHandler::OpenOverflow(mojom::SpacesOpenOverflowInputPtr input,
                                    OpenOverflowCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (window_->has_own_tabs()) {
    std::move(callback).Run(NoSpaces());
    return;
  }
  window_->set_menu_light(std::nullopt);  // no `light` in its input: the window's own
  window_->space_menu().OpenOverflow(AnchorRect(input->anchor));
  std::move(callback).Run(NullResult());
}

void CluSpacesHandler::OpenEditor(mojom::SpacesOpenEditorInputPtr input,
                                  OpenEditorCallback callback) {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!window_ || !spaces) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (window_->has_own_tabs()) {
    std::move(callback).Run(NoSpaces());
    return;
  }
  if (input->space_id && !spaces->list().FindSpace(*input->space_id)) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "no such space"));
    return;
  }
  window_->OpenSpaceEditor(
      input->space_id,
      input->view == mojom::SpacesOpenEditorInputView::kProfiles ? "profiles"
                                                                 : "space");
  std::move(callback).Run(NullResult());
}

void CluSpacesHandler::OpenIconMenu(mojom::SpacesOpenIconMenuInputPtr input,
                                    OpenIconMenuCallback callback) {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!window_ || !spaces) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (window_->has_own_tabs()) {
    std::move(callback).Run(NoSpaces());
    return;
  }
  if (!spaces->list().FindSpace(input->space_id)) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "no such space"));
    return;
  }
  window_->set_menu_light(input->light);
  window_->space_menu().OpenIconMenu(input->space_id,
                                     AnchorRect(input->anchor));
  std::move(callback).Run(NullResult());
}

void CluSpacesHandler::Swipe(mojom::SpacesSwipeInputPtr input,
                             SwipeCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  CluWindowState::SwipePhase phase = CluWindowState::SwipePhase::kCancel;
  switch (input->phase) {
    case mojom::SpacesSwipeInputPhase::kBegin:
      phase = CluWindowState::SwipePhase::kBegin;
      if (input->dx != 0) {
        PerformSpaceHaptic();
      }
      break;
    case mojom::SpacesSwipeInputPhase::kUpdate:
      phase = CluWindowState::SwipePhase::kUpdate;
      break;
    case mojom::SpacesSwipeInputPhase::kEnd:
      phase = CluWindowState::SwipePhase::kEnd;
      break;
    case mojom::SpacesSwipeInputPhase::kCancel:
      phase = CluWindowState::SwipePhase::kCancel;
      break;
    case mojom::SpacesSwipeInputPhase::kSettled:
      phase = CluWindowState::SwipePhase::kSettled;
      break;
    case mojom::SpacesSwipeInputPhase::kFade:
      phase = CluWindowState::SwipePhase::kFade;
      break;
  }
  window_->Swipe(phase, input->dx, input->momentum, input->space_id);
  std::move(callback).Run(NullResult());
}

// profiles.* -------------------------------------------------------------------

CluProfilesHandler::CluProfilesHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluProfilesHandler::~CluProfilesHandler() = default;

void CluProfilesHandler::Create(mojom::ProfilesCreateInputPtr input,
                                CreateCallback callback) {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!window_ || !spaces) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (window_->has_own_tabs()) {
    std::move(callback).Run(NoSpaces());
    return;
  }
  spaces->CreateProfile(
      input->name,
      base::BindOnce(
          [](CreateCallback callback,
             base::expected<std::string, SpacesError> result) {
            if (!result.has_value()) {
              std::move(callback).Run(SpacesErrorResult(result.error()));
              return;
            }
            std::move(callback).Run(ValueResult(base::Value(
                base::DictValue().Set("profileId", result.value()))));
          },
          std::move(callback)));
}

void CluProfilesHandler::Rename(mojom::ProfilesRenameInputPtr input,
                                RenameCallback callback) {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!window_ || !spaces) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (window_->has_own_tabs()) {
    std::move(callback).Run(NoSpaces());
    return;
  }
  base::expected<void, SpacesError> renamed =
      spaces->RenameProfile(input->profile_id, input->name);
  std::move(callback).Run(renamed.has_value()
                              ? NullResult()
                              : SpacesErrorResult(renamed.error()));
}

void CluProfilesHandler::Delete(mojom::ProfilesDeleteInputPtr input,
                                DeleteCallback callback) {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!window_ || !spaces) {
    std::move(callback).Run(WindowGone());
    return;
  }
  if (window_->has_own_tabs()) {
    std::move(callback).Run(NoSpaces());
    return;
  }
  base::expected<void, SpacesError> deleted =
      spaces->DeleteProfile(input->profile_id);
  std::move(callback).Run(deleted.has_value()
                              ? NullResult()
                              : SpacesErrorResult(deleted.error()));
}

// window.* ---------------------------------------------------------------------

CluWindowHandler::CluWindowHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluWindowHandler::~CluWindowHandler() = default;

void CluWindowHandler::NewPrivate(NewPrivateCallback callback) {
  if (!window_) {
    std::move(callback).Run(WindowGone());
    return;
  }
  space_actions::OpenPrivateWindow(window_->profile());
  std::move(callback).Run(NullResult());
}

}  // namespace clu
