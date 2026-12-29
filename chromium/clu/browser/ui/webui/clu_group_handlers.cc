// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_group_handlers.h"

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/time/time.h"
#include "base/values.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "clu/browser/model/clu_container_partitions.h"
#include "clu/browser/model/clu_containers.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/model/clu_tab_node.h"
#include "clu/browser/model/clu_tab_rules.h"
#include "clu/browser/model/clu_tab_tree.h"
#include "clu/browser/spaces/clu_space_list.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/webui/bridge/call_result.h"
#include "clu/browser/ui/webui/clu_haptic.h"
#include "clu/browser/ui/webui/clu_mini_windows.h"
#include "clu/browser/ui/webui/clu_window_handlers.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/web_contents.h"
#include "ui/base/base_window.h"

namespace clu {

namespace {

mojom::CallResultPtr NoModel(const base::WeakPtr<CluWindowState>& window) {
  return window ? ErrorResult(mojom::ErrorCode::kNotImplemented,
                              "a private window has no groups or containers")
                : ErrorResult(mojom::ErrorCode::kRejected,
                              "the window is closing");
}

mojom::CallResultPtr TreeErrorAnswer(TreeError error) {
  return error == TreeError::kNotFound
             ? ErrorResult(mojom::ErrorCode::kNotFound, TreeErrorText(error))
             : RejectedResult(TreeErrorReason(error));
}

mojom::CallResultPtr NoContainer() {
  return ErrorResult(mojom::ErrorCode::kNotFound, "no such container");
}

// GROUP_COLORS, in the order of the generated color enums; empty for none.
template <typename Color>
std::string ColorOf(const std::optional<Color>& color) {
  const size_t index = color ? static_cast<size_t>(*color) : kGroupColors.size();
  return index < kGroupColors.size() ? std::string(kGroupColors[index])
                                     : std::string();
}

// The model of `profile_id`, or of the window's own profile. Null for a private window or a profile that is not
// loaded.
CluModelService* ModelOf(const base::WeakPtr<CluWindowState>& window,
                         const std::optional<std::string>& profile_id) {
  CluModelService* own = window ? window->model() : nullptr;
  if (!own || !profile_id) {
    return own;
  }
  CluSpacesService* spaces = CluSpacesService::Get();
  return spaces ? spaces->LoadedModel(*profile_id) : nullptr;
}

Profile* ProfileOf(const base::WeakPtr<CluWindowState>& window,
                   const std::optional<std::string>& profile_id) {
  if (!profile_id) {
    return window ? window->profile() : nullptr;
  }
  CluSpacesService* spaces = CluSpacesService::Get();
  return spaces ? spaces->LoadedProfile(*profile_id) : nullptr;
}

// The page of a Mini window, when it uses `container_id`. Mini windows keep no row, so the model does not know them.
content::WebContents* MiniPageIn(CluWindowState& mini,
                                 const std::string& container_id) {
  tabs::TabInterface* tab = mini.ActiveTab();
  content::WebContents* contents = tab ? tab->GetContents() : nullptr;
  return contents && ContainerOfPage(contents) == container_id ? contents
                                                              : nullptr;
}

}  // namespace

CluGroupsHandler::CluGroupsHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluGroupsHandler::~CluGroupsHandler() = default;

void CluGroupsHandler::Create(mojom::GroupsCreateInputPtr input,
                              CreateCallback callback) {
  if (!window_ || !window_->model()) {
    std::move(callback).Run(NoModel(window_));
    return;
  }
  const base::expected<std::string, TreeError> group = window_->CreateGroup(
      input->tab_ids, input->name.value_or(std::string()),
      ColorOf(input->color));
  if (!group.has_value()) {
    std::move(callback).Run(TreeErrorAnswer(group.error()));
    return;
  }
  std::move(callback).Run(ValueResult(
      base::Value(base::DictValue().Set("groupId", group.value()))));
}

void CluGroupsHandler::Update(mojom::GroupsUpdateInputPtr input,
                              UpdateCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model) {
    std::move(callback).Run(NoModel(window_));
    return;
  }
  TabGroup* group = model->mutable_tree().MutableGroup(input->group_id);
  if (!group) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "no such group"));
    return;
  }
  // An empty name keeps the old one: a group always has a name.
  if (const std::string name = CleanName(input->name.value_or(std::string()));
      !name.empty()) {
    group->name = name;
  }
  if (std::string color = ColorOf(input->color); !color.empty()) {
    group->color = std::move(color);
  }
  if (input->collapsed) {
    group->collapsed = *input->collapsed;
  }
  model->Commit();
  std::move(callback).Run(NullResult());
}

void CluGroupsHandler::Add(mojom::GroupsAddInputPtr input,
                           AddCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model) {
    std::move(callback).Run(NoModel(window_));
    return;
  }
  const base::expected<void, TreeError> added =
      model->mutable_tree().AddToGroup(input->group_id, input->tab_ids,
                                       model->NowMs());
  if (!added.has_value()) {
    std::move(callback).Run(TreeErrorAnswer(added.error()));
    return;
  }
  model->Commit();
  std::move(callback).Run(NullResult());
}

void CluGroupsHandler::RemoveTabs(mojom::GroupsRemoveTabsInputPtr input,
                                  RemoveTabsCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model) {
    std::move(callback).Run(NoModel(window_));
    return;
  }
  model->mutable_tree().RemoveFromGroups(input->tab_ids, model->NowMs());
  model->Commit();
  std::move(callback).Run(NullResult());
}

void CluGroupsHandler::Move(mojom::GroupsMoveInputPtr input,
                            MoveCallback callback) {
  if (!window_ || !window_->model()) {
    std::move(callback).Run(NoModel(window_));
    return;
  }
  const base::expected<void, TreeError> moved =
      window_->MoveGroup(input->group_id, ToTarget(input->target));
  if (!moved.has_value()) {
    std::move(callback).Run(TreeErrorAnswer(moved.error()));
    return;
  }
  if (input->drop.value_or(false)) {
    PerformReorderHaptic();
  }
  std::move(callback).Run(NullResult());
}

void CluGroupsHandler::Ungroup(mojom::GroupsUngroupInputPtr input,
                               UngroupCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model) {
    std::move(callback).Run(NoModel(window_));
    return;
  }
  if (!model->mutable_tree().Ungroup(input->group_id)) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "no such group"));
    return;
  }
  model->Commit();
  std::move(callback).Run(NullResult());
}

void CluGroupsHandler::Close(mojom::GroupsCloseInputPtr input,
                             CloseCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model) {
    std::move(callback).Run(NoModel(window_));
    return;
  }
  std::move(callback).Run(
      model->CloseGroup(input->group_id)
          ? NullResult()
          : ErrorResult(mojom::ErrorCode::kNotFound, "no such group"));
}

CluContainersHandler::CluContainersHandler(base::WeakPtr<CluWindowState> window)
    : window_(std::move(window)) {}
CluContainersHandler::~CluContainersHandler() = default;

void CluContainersHandler::Create(mojom::ContainersCreateInputPtr input,
                                  CreateCallback callback) {
  CluModelService* model = ModelOf(window_, input->profile_id);
  if (!model) {
    std::move(callback).Run(NoModel(window_));
    return;
  }
  const std::string id =
      model->CreateContainer(input->name, ColorOf(input->color));
  if (id.empty()) {
    std::move(callback).Run(
        RejectedResult(TreeErrorReason(TreeError::kBadTarget)));
    return;
  }
  // The change may be another profile's, which this window does not observe.
  window_->MarkDirty();
  std::move(callback).Run(
      ValueResult(base::Value(base::DictValue().Set("containerId", id))));
}

void CluContainersHandler::Update(mojom::ContainersUpdateInputPtr input,
                                  UpdateCallback callback) {
  CluModelService* model = ModelOf(window_, input->profile_id);
  if (!model) {
    std::move(callback).Run(NoModel(window_));
    return;
  }
  if (!model->UpdateContainer(input->container_id,
                              input->name.value_or(std::string()),
                              ColorOf(input->color))) {
    std::move(callback).Run(NoContainer());
    return;
  }
  window_->MarkDirty();
  std::move(callback).Run(NullResult());
}

void CluContainersHandler::Remove(mojom::ContainersRemoveInputPtr input,
                                  RemoveCallback callback) {
  CluModelService* model = ModelOf(window_, input->profile_id);
  if (!model) {
    std::move(callback).Run(NoModel(window_));
    return;
  }
  if (!model->containers().Find(input->container_id)) {
    std::move(callback).Run(NoContainer());
    return;
  }
  for (CluWindowState* mini : mini_windows::All()) {
    if (MiniPageIn(*mini, input->container_id)) {
      mini->browser()->GetWindow()->Close();
    }
  }
  model->RemoveContainer(input->container_id);
  // This WebUI may be a page of a window that went.
  if (window_) {
    window_->MarkDirty();
  }
  std::move(callback).Run(NullResult());
}

void CluContainersHandler::ClearData(mojom::ContainersClearDataInputPtr input,
                                     ClearDataCallback callback) {
  CluModelService* model = ModelOf(window_, input->profile_id);
  Profile* profile = ProfileOf(window_, input->profile_id);
  if (!model || !profile) {
    std::move(callback).Run(NoModel(window_));
    return;
  }
  if (!model->containers().Find(input->container_id)) {
    std::move(callback).Run(NoContainer());
    return;
  }
  ClearContainerData(
      profile, input->container_id, base::Time(), base::Time::Max(),
      ContainerDataTypes(),
      base::BindOnce(
          [](base::WeakPtr<CluModelService> model, std::string id,
             ClearDataCallback callback) {
            // Open pages still hold what they read from the old data.
            std::vector<content::WebContents*> pages;
            if (model) {
              for (const TabNode* row : model->tree().All()) {
                if (row->container_id != id) {
                  continue;
                }
                if (content::WebContents* page = model->FindContents(row->id);
                    page && ContainerOfPage(page) == id) {
                  pages.push_back(page);
                }
              }
            }
            for (CluWindowState* mini : mini_windows::All()) {
              if (content::WebContents* page = MiniPageIn(*mini, id)) {
                pages.push_back(page);
              }
            }
            for (content::WebContents* page : pages) {
              page->GetController().Reload(content::ReloadType::NORMAL,
                                           /*check_for_repost=*/true);
            }
            std::move(callback).Run(NullResult());
          },
          model->GetWeakPtr(), input->container_id, std::move(callback)));
}

void CluContainersHandler::SetTabs(mojom::ContainersSetTabsInputPtr input,
                                   SetTabsCallback callback) {
  CluModelService* model = window_ ? window_->model() : nullptr;
  if (!model) {
    std::move(callback).Run(NoModel(window_));
    return;
  }
  std::move(callback).Run(
      model->SetRowContainers(input->tab_ids,
                              input->container_id.value_or(std::string()))
          ? NullResult()
          : NoContainer());
}

void CluContainersHandler::SetSite(mojom::ContainersSetSiteInputPtr input,
                                   SetSiteCallback callback) {
  CluModelService* model = ModelOf(window_, input->profile_id);
  if (!model) {
    std::move(callback).Run(NoModel(window_));
    return;
  }
  if (!model->SetContainerSite(input->site,
                               input->container_id.value_or(std::string()))) {
    std::move(callback).Run(
        RejectedResult(TreeErrorReason(TreeError::kBadTarget)));
    return;
  }
  window_->MarkDirty();
  std::move(callback).Run(NullResult());
}

void CluContainersHandler::SetSpaceDefault(
    mojom::ContainersSetSpaceDefaultInputPtr input,
    SetSpaceDefaultCallback callback) {
  CluSpacesService* spaces = CluSpacesService::Get();
  if (!window_ || !window_->model() || !spaces) {
    std::move(callback).Run(NoModel(window_));
    return;
  }
  const SpaceEntry* space = spaces->list().FindSpace(input->space_id);
  CluModelService* model =
      space ? spaces->LoadedModel(space->profile_id) : nullptr;
  if (!model ||
      !model->SetSpaceContainer(input->space_id,
                                input->container_id.value_or(std::string()))) {
    std::move(callback).Run(
        ErrorResult(mojom::ErrorCode::kNotFound, "no such space or container"));
    return;
  }
  window_->MarkDirty();
  std::move(callback).Run(NullResult());
}

}  // namespace clu
