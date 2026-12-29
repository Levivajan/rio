// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_GROUP_HANDLERS_H_
#define CLU_BROWSER_UI_WEBUI_CLU_GROUP_HANDLERS_H_

#include "base/memory/weak_ptr.h"
#include "clu/browser/ui/webui/bridge/bridge_handlers.h"

// The groups.* and containers.* commands (src/shared/ipc/groups.ts). The guard in
// bridge_handlers.cc has checked the surface and the payload caps; a private window keeps no rows and answers
// kNotImplemented.
namespace clu {

class CluWindowState;

class CluGroupsHandler : public DefaultGroupsHandler {
 public:
  explicit CluGroupsHandler(base::WeakPtr<CluWindowState> window);
  ~CluGroupsHandler() override;

  // mojom::GroupsHandler:
  void Create(mojom::GroupsCreateInputPtr input,
              CreateCallback callback) override;
  void Update(mojom::GroupsUpdateInputPtr input,
              UpdateCallback callback) override;
  void Add(mojom::GroupsAddInputPtr input, AddCallback callback) override;
  void RemoveTabs(mojom::GroupsRemoveTabsInputPtr input,
                  RemoveTabsCallback callback) override;
  // A space of another profile asks first, as a tab dragged there does.
  void Move(mojom::GroupsMoveInputPtr input, MoveCallback callback) override;
  void Ungroup(mojom::GroupsUngroupInputPtr input,
               UngroupCallback callback) override;
  void Close(mojom::GroupsCloseInputPtr input, CloseCallback callback) override;

 private:
  base::WeakPtr<CluWindowState> window_;
};

class CluContainersHandler : public DefaultContainersHandler {
 public:
  explicit CluContainersHandler(base::WeakPtr<CluWindowState> window);
  ~CluContainersHandler() override;

  // mojom::ContainersHandler:
  void Create(mojom::ContainersCreateInputPtr input,
              CreateCallback callback) override;
  void Update(mojom::ContainersUpdateInputPtr input,
              UpdateCallback callback) override;
  void Remove(mojom::ContainersRemoveInputPtr input,
              RemoveCallback callback) override;
  void ClearData(mojom::ContainersClearDataInputPtr input,
                 ClearDataCallback callback) override;
  void SetTabs(mojom::ContainersSetTabsInputPtr input,
               SetTabsCallback callback) override;
  void SetSite(mojom::ContainersSetSiteInputPtr input,
               SetSiteCallback callback) override;
  void SetSpaceDefault(mojom::ContainersSetSpaceDefaultInputPtr input,
                       SetSpaceDefaultCallback callback) override;

 private:
  base::WeakPtr<CluWindowState> window_;
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_GROUP_HANDLERS_H_
