// Copyright 2026 The Rio Authors. All rights reserved.

// CluModelService's containers: the profile's list with its site rules and space
// defaults, and the rows that move between them. A page keeps its storage for life, so a row that changes container
// loses its page and history and loads its URL again.

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/model/clu_page_state.h"
#include "clu/browser/model/clu_tab_rules.h"
#include "content/public/browser/web_contents.h"

namespace clu {

std::string CluModelService::CreateContainer(std::string_view name,
                                             std::string_view color) {
  if (!loaded_) {
    return std::string();
  }
  const std::string id = containers_.Create(name, color);
  if (!id.empty()) {
    SaveContainers();
  }
  return id;
}

bool CluModelService::UpdateContainer(std::string_view id,
                                      std::string_view name,
                                      std::string_view color) {
  if (!containers_.Update(id, name, color)) {
    return false;
  }
  SaveContainers();
  return true;
}

bool CluModelService::SetContainerSite(std::string_view site,
                                       std::string_view container_id) {
  if (!loaded_ || !containers_.SetSite(site, container_id)) {
    return false;
  }
  SaveContainers();
  return true;
}

bool CluModelService::SetSpaceContainer(std::string_view space_id,
                                        std::string_view container_id) {
  if (!FindSpace(space_id) ||
      !containers_.SetSpaceDefault(space_id, container_id)) {
    return false;
  }
  SaveContainers();
  return true;
}

bool CluModelService::SetRowContainers(const std::vector<std::string>& tab_ids,
                                       std::string_view container_id) {
  const std::string to = containers_.Known(container_id);
  if (to != container_id) {
    return false;
  }
  std::vector<std::string> moved;
  for (const std::string& id : tab_ids) {
    const TabNode* node = tree_.Get(id);
    if (!node || !node->is_tab() || node->container_id == to) {
      continue;
    }
    std::string url = node->url;
    if (content::WebContents* contents = FindContents(id)) {
      if (std::string live = PageUrl(contents); IsRestorableTabUrl(live)) {
        url = std::move(live);
      }
    }
    TabNode* row = tree_.Mutable(id);
    row->container_id = to;
    row->url = std::move(url);
    // History, scroll positions and form text belong to the old container.
    row->nav_state.reset();
    reopen_overrides_.erase(id);
    moved.push_back(id);
  }
  if (moved.empty()) {
    return true;
  }
  Commit();
  // Copied: a window may close while a page of it goes.
  const std::vector<raw_ptr<WindowLink>> windows = windows_;
  for (WindowLink* window : windows) {
    for (const std::string& id : moved) {
      if (HasWindow(window)) {
        window->LinkReloadRow(id);
      }
    }
  }
  return true;
}

bool CluModelService::RemoveContainer(const std::string& id) {
  if (!containers_.Find(id)) {
    return false;
  }
  // A pending Clear's rows are still rows; they move like the others.
  std::vector<std::string> rows;
  for (const TabNode* node : tree_.All()) {
    if (node->container_id == id) {
      rows.push_back(node->id);
    }
  }
  SetRowContainers(rows, std::string_view());
  const std::vector<raw_ptr<WindowLink>> windows = windows_;
  for (WindowLink* window : windows) {
    if (HasWindow(window)) {
      window->LinkContainerRemoved(id);
    }
  }
  containers_.Remove(id);
  SaveContainers();
  EraseRemovedContainers();
  return true;
}

void CluModelService::SetContainerEraser(ContainerEraser eraser) {
  container_eraser_ = std::move(eraser);
  if (loaded_) {
    EraseRemovedContainers();
  }
}

void CluModelService::EraseRemovedContainers() {
  if (!container_eraser_ || shut_down_) {
    return;
  }
  // Copied: an answer may come at once and shorten the list.
  const std::vector<std::string> removed = containers_.removed();
  for (const std::string& id : removed) {
    container_eraser_.Run(
        id, base::BindOnce(
                [](base::WeakPtr<CluModelService> self, const std::string& id,
                   bool gone) {
                  // Otherwise the id waits for the next launch.
                  if (self && gone) {
                    self->containers_.ForgetRemoved(id);
                    self->SaveContainers();
                  }
                },
                weak_ptr_factory_.GetWeakPtr(), id));
  }
}

void CluModelService::SaveContainers() {
  if (shut_down_) {
    return;
  }
  store_.AsyncCall(&CluStore::SetSetting)
      .WithArgs(std::string(kContainersKey), containers_.ToJson(), NowMs())
      .Then(base::BindOnce([](bool) {}));
  NotifyChanged();
}

}  // namespace clu
