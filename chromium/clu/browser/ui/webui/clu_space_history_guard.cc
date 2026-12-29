// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_space_history_guard.h"

#include "chrome/browser/history/history_tab_helper.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface_iterator.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/spaces/clu_space_list.h"
#include "clu/browser/spaces/clu_spaces_service.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/web_contents.h"

namespace clu {

CluSpaceHistoryGuard::CluSpaceHistoryGuard(content::WebContents* contents)
    : content::WebContentsUserData<CluSpaceHistoryGuard>(*contents) {}

CluSpaceHistoryGuard::~CluSpaceHistoryGuard() = default;

// static
void CluSpaceHistoryGuard::Apply(content::WebContents* contents) {
  if (!contents || contents->GetBrowserContext()->IsOffTheRecord()) {
    return;
  }
  const bool detached = FromWebContents(contents) != nullptr;
  if (!detached && !CluAppSettings::Get()->GetBool(kSpacePrivacySwitch)) {
    return;
  }
  const bool keep_none = KeepsNoHistory(contents);
  if (keep_none == detached) {
    return;
  }
  if (keep_none) {
    // Its subscribers (history clusters, embeddings) hold only subscriptions, which go quiet with it.
    contents->RemoveUserData(HistoryTabHelper::UserDataKey());
    CreateForWebContents(contents);
    return;
  }
  contents->RemoveUserData(UserDataKey());
  HistoryTabHelper::CreateForWebContents(contents);
}

// static
void CluSpaceHistoryGuard::ApplyToPages(BrowserWindowInterface* browser) {
  TabStripModel* strip = browser ? browser->GetTabStripModel() : nullptr;
  if (!strip) {
    return;
  }
  for (int i = 0; i < strip->count(); ++i) {
    Apply(strip->GetWebContentsAt(i));
  }
}

// static
void CluSpaceHistoryGuard::ApplyToOpenPages() {
  for (BrowserWindowInterface* browser : GetAllBrowserWindowInterfaces()) {
    ApplyToPages(browser);
  }
}

// static
bool CluSpaceHistoryGuard::KeepsNoHistory(content::WebContents* contents) {
  if (!contents || !CluAppSettings::Get()->GetBool(kSpacePrivacySwitch) ||
      !CluTabId::Has(contents)) {
    return false;
  }
  CluModelService* model = CluModelService::Get(
      Profile::FromBrowserContext(contents->GetBrowserContext()));
  // A favorite belongs to no space; it records history as usual.
  const TabNode* node =
      model ? model->tree().Get(CluTabId::Get(contents)) : nullptr;
  return node && SpaceKeepsNoHistory(node->space_id);
}

// static
bool CluSpaceHistoryGuard::SpaceKeepsNoHistory(const std::string& space_id) {
  CluSpacesService* spaces = CluSpacesService::Get();
  const SpaceEntry* space = spaces && !space_id.empty()
                                ? spaces->list().FindSpace(space_id)
                                : nullptr;
  return space && space->privacy.keep_no_history;
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(CluSpaceHistoryGuard);

}  // namespace clu
