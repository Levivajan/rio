// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_container_guard.h"

#include <memory>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/navigator/browser_navigator_params_utils.h"
#include "clu/browser/agent/clu_agent_controller.h"
#include "clu/browser/agent/clu_agent_downloads.h"
#include "clu/browser/agent/clu_agent_tabs.h"
#include "clu/browser/model/clu_container_partitions.h"
#include "clu/browser/model/clu_containers.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/clu_mini_windows.h"
#include "clu/browser/ui/webui/clu_peek.h"
#include "clu/browser/ui/webui/clu_space_actions.h"
#include "clu/browser/ui/webui/clu_tab_id.h"
#include "clu/browser/ui/webui/clu_window_multitask.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/navigation_throttle.h"
#include "content/public/browser/navigation_throttle_registry.h"
#include "content/public/browser/reload_type.h"
#include "content/public/browser/restore_type.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/referrer.h"
#include "ui/base/window_open_disposition.h"
#include "url/gurl.h"

namespace clu {

namespace {

CluWindowState* WindowOf(content::WebContents* contents) {
  tabs::TabInterface* tab =
      contents ? tabs::TabInterface::MaybeGetFromContents(contents) : nullptr;
  BrowserWindowInterface* browser =
      tab ? tab->GetBrowserWindowInterface() : nullptr;
  return browser ? CluWindowState::Get(browser->GetUnownedUserDataHost())
                 : nullptr;
}

CluModelService* ModelOf(content::WebContents* contents) {
  Profile* profile =
      contents ? Profile::FromBrowserContext(contents->GetBrowserContext())
               : nullptr;
  return profile ? CluModelService::Get(profile) : nullptr;
}

// The window whose Peek shows `contents`, or null.
CluWindowState* PeekWindowOf(content::WebContents* contents) {
  for (CluWindowState* window : space_actions::AllWindows()) {
    if (window->multitask().has_peek() &&
        window->multitask().peek().page() == contents) {
      return window;
    }
  }
  return nullptr;
}

// The page has shown nothing yet. A new Mini window starts at about:blank, which is nothing either.
bool IsFresh(content::WebContents* contents) {
  const content::NavigationEntry* entry =
      contents->GetController().GetLastCommittedEntry();
  return !entry || entry->IsInitialEntry() ||
         (entry->GetURL().IsAboutBlank() && !contents->HasOpener() &&
          contents->GetController().GetEntryCount() == 1);
}

// An agent led to the load `row_id`'s new page takes over: what it downloads still waits for the user.
void KeepAgent(const std::string& agent_tab,
               CluWindowState* window,
               const std::string& row_id) {
  tabs::TabInterface* tab =
      agent_tab.empty() ? nullptr : window->FindTab(row_id);
  if (tab && tab->GetContents()) {
    CluAgentDownloadWatch::Note(tab->GetContents(), agent_tab);
  }
}

class CluContainerGuard : public content::NavigationThrottle {
 public:
  explicit CluContainerGuard(content::NavigationThrottleRegistry& registry)
      : content::NavigationThrottle(registry) {}
  CluContainerGuard(const CluContainerGuard&) = delete;
  CluContainerGuard& operator=(const CluContainerGuard&) = delete;
  ~CluContainerGuard() override = default;

  // content::NavigationThrottle:
  ThrottleCheckResult WillStartRequest() override { return Check(); }
  ThrottleCheckResult WillRedirectRequest() override { return Check(); }
  const char* GetNameForLogging() override { return "CluContainerGuard"; }

 private:
  ThrottleCheckResult Check() {
    content::NavigationHandle* handle = navigation_handle();
    content::WebContents* contents = handle->GetWebContents();
    CluModelService* model = ModelOf(contents);
    if (!model) {
      return PROCEED;
    }
    // Which container a restored tab belongs to is in rows that are not read yet: the load waits for them.
    if (!model->loaded()) {
      model->WhenLoaded(base::BindOnce(&CluContainerGuard::CheckAgain,
                                       weak_ptr_factory_.GetWeakPtr()));
      return DEFER;
    }
    if (handle->IsInPrerenderedMainFrame()) {
      return CheckPrerender(model, contents);
    }
    CluWindowState* window = WindowOf(contents);
    if (!window) {
      // chrome::Navigate() starts a new tab's load before the tab is in its window. One task later it is there, or
      // this page is no tab: a Peek's is asked below, and a side panel's is made where it belongs.
      if (waited_for_tab_) {
        if (CluTabId::Has(contents) &&
            IsWindowlessAgentPage(CluTabId::Get(contents))) {
          return CheckAgentPage(model, contents);
        }
        CluWindowState* peeking = PeekWindowOf(contents);
        return peeking ? CheckPageWithoutRow(model, contents, peeking,
                                             /*peek=*/true)
                       : PROCEED;
      }
      waited_for_tab_ = true;
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&CluContainerGuard::CheckAgain,
                                    weak_ptr_factory_.GetWeakPtr()));
      return DEFER;
    }
    if (window->shell().is_mini()) {
      return CheckPageWithoutRow(model, contents, window, /*peek=*/false);
    }
    if (!CluTabId::Has(contents) || CluPlaceholder::Is(contents)) {
      return PROCEED;
    }
    const std::string row_id = CluTabId::Get(contents);
    const TabNode* row = model->tree().Get(row_id);
    if (!row || !row->is_tab()) {
      return PROCEED;
    }
    // Chromium brought back a closed tab: the archive still has to say which container it was in.
    if (window->WaitForReclaim(row_id,
                               base::BindOnce(&CluContainerGuard::CheckAgain,
                                              weak_ptr_factory_.GetWeakPtr()))) {
      return DEFER;
    }

    const GURL& to = handle->GetURL();
    std::string container = row->container_id;
    if (RuleMayApply(handle, contents)) {
      container = model->containers().ForNavigation(container,
                                                    Leaving(contents), to);
    }
    if (container != row->container_id) {
      if (IsFresh(contents)) {
        // Nothing of the old container shows yet: the tab itself is the site's.
        PostTo(window, contents, base::BindOnce(
                           [](std::string row_id, std::string container,
                              content::NavigationController::LoadURLParams load,
                              std::string agent_tab, CluWindowState* window) {
                             window->ReloadRowIn(row_id, container, load);
                             KeepAgent(agent_tab, window, row_id);
                           },
                           row_id, container, LoadOf(handle),
                           CluAgentDownloadWatch::AgentTabOf(contents)));
      } else {
        // The site opens in a tab of its own, so a tab's history never mixes two containers.
        PostTo(window, contents, base::BindOnce(
                           [](std::string row_id, std::string container,
                              GURL url, std::string agent_tab,
                              CluWindowState* window) {
                             window->OpenBesideIn(row_id, container, url);
                             // The new tab, when it took the old one's place.
                             if (window->ActiveRowId() != row_id) {
                               KeepAgent(agent_tab, window,
                                         window->ActiveRowId());
                             }
                           },
                           row_id, container, to,
                           CluAgentDownloadWatch::AgentTabOf(contents)));
      }
      return CANCEL_AND_IGNORE;
    }
    const std::string wanted = UsesContainer(to) ? container : std::string();
    if (ContainerOfPage(contents) == wanted) {
      return PROCEED;
    }
    PostTo(window, contents,
           base::BindOnce(
               [](std::string row_id, std::string container,
                  content::NavigationController::LoadURLParams load,
                  std::string agent_tab, CluWindowState* window) {
                 window->ReloadRowIn(row_id, container, load);
                 KeepAgent(agent_tab, window, row_id);
               },
               row_id, container, LoadOf(handle),
               CluAgentDownloadWatch::AgentTabOf(contents)));
    return CANCEL_AND_IGNORE;
  }

  // A Peek's page and a Mini window's have no row, so the page itself says which container it is in. On a site rule the
  // Peek's card takes a page of the other container; a Mini window that shows nothing yet does too, and one that shows
  // a page opens the site in a Mini window of its own.
  ThrottleCheckResult CheckPageWithoutRow(CluModelService* model,
                                          content::WebContents* contents,
                                          CluWindowState* window,
                                          bool peek) {
    content::NavigationHandle* handle = navigation_handle();
    const GURL& to = handle->GetURL();
    if (!RuleMayApply(handle, contents) || !UsesContainer(to)) {
      return PROCEED;
    }
    const std::string page = ContainerOfPage(contents);
    const std::string container =
        model->containers().ForNavigation(page, Leaving(contents), to);
    if (container == page) {
      return PROCEED;
    }
    if (!peek && !IsFresh(contents)) {
      PostTo(window, contents, base::BindOnce(
                         [](base::WeakPtr<content::WebContents> source,
                            GURL url, CluWindowState* window) {
                           if (source) {
                             mini_windows::Open(window->profile(), url,
                                                /*command_bar=*/false,
                                                source.get());
                           }
                         },
                         contents->GetWeakPtr(), to));
      return CANCEL_AND_IGNORE;
    }
    PostTo(window, contents,
           base::BindOnce(
               [](base::WeakPtr<content::WebContents> page, bool peek,
                  std::string container,
                  content::NavigationController::LoadURLParams load,
                  CluWindowState* window) {
                 if (!page) {
                   return;
                 }
                 const std::string agent_tab =
                     CluAgentDownloadWatch::AgentTabOf(page.get());
                 if (!peek) {
                   window->ReloadMiniPageIn(page.get(), container, load);
                 } else if (window->multitask().has_peek() &&
                            window->multitask().peek().page() == page.get()) {
                   CluPeek& card = window->multitask().peek();
                   card.ReloadIn(container, load);
                   if (!agent_tab.empty() && card.page()) {
                     CluAgentDownloadWatch::Note(card.page(), agent_tab);
                   }
                 }
               },
               contents->GetWeakPtr(), peek, container, LoadOf(handle)));
    return CANCEL_AND_IGNORE;
  }

  // An agent's page with no window: a site rule holds there as in a tab. Its session holds the page itself, so the load
  // stops and the agent hears to open the address by itself, which takes the site's container
  // (OpenWindowlessAgentPage). A page signed in nowhere has a storage of its own and no container.
  ThrottleCheckResult CheckAgentPage(CluModelService* model,
                                     content::WebContents* contents) {
    content::NavigationHandle* handle = navigation_handle();
    const GURL& to = handle->GetURL();
    if (IsEmptyAgentPage(CluTabId::Get(contents)) ||
        !RuleMayApply(handle, contents) || !UsesContainer(to)) {
      return PROCEED;
    }
    const std::string page = ContainerOfPage(contents);
    if (model->containers().ForNavigation(page, Leaving(contents), to) ==
        page) {
      return PROCEED;
    }
    CluAgentController::Get().NoteContainerRule(contents, to);
    return CANCEL_AND_IGNORE;
  }

  // Chromium starts every prerender in the profile's own storage, and showing one skips the throttles, so one that
  // belongs in a container must never start. The page then loads as usual.
  ThrottleCheckResult CheckPrerender(CluModelService* model,
                                     content::WebContents* contents) {
    const std::string page = ContainerOfPage(contents);
    return page.empty() &&
                   model->containers()
                       .ForNavigation(page, contents->GetLastCommittedURL(),
                                      navigation_handle()->GetURL())
                       .empty()
               ? PROCEED
               : CANCEL;
  }

  // Not for Back, Forward, a reload or a restored page: the tab was there before. Not for a page another page holds
  // through window.opener, since a sign-in popup in another container could never answer. Not for a form's data, which
  // a new tab could not send again.
  static bool RuleMayApply(content::NavigationHandle* handle,
                           content::WebContents* contents) {
    return !handle->IsHistory() && !handle->IsPost() &&
           handle->GetReloadType() == content::ReloadType::NONE &&
           handle->GetRestoreType() == content::RestoreType::kNotRestored &&
           !contents->HasOpener();
  }

  // The page the navigation leaves. For the first load of a page whose container is already chosen, that is the URL
  // it was chosen for, so only a redirect to another site can change it.
  GURL Leaving(content::WebContents* contents) {
    if (!IsFresh(contents)) {
      return contents->GetLastCommittedURL();
    }
    const std::vector<GURL>& chain = navigation_handle()->GetRedirectChain();
    return CluChosenContainer::Get(contents) && !chain.empty() ? chain.front()
                                                               : GURL();
  }

  // The same load for another page. A form's data stays behind.
  static content::NavigationController::LoadURLParams LoadOf(
      content::NavigationHandle* handle) {
    content::NavigationController::LoadURLParams load(handle->GetURL());
    load.referrer = content::Referrer(handle->GetReferrer());
    load.transition_type = handle->GetPageTransition();
    load.initiator_origin = handle->GetInitiatorOrigin();
    load.is_renderer_initiated = handle->IsRendererInitiated();
    load.has_user_gesture = handle->HasUserGesture();
    return load;
  }

  // The navigation must not change the strip under itself. By the time the task runs the page may have a newer load,
  // which had a check of its own: a restored page that shows starts its last entry, and the load it was made for
  // follows at once. The older one must not take the tab back then.
  static void PostTo(CluWindowState* window,
                     content::WebContents* contents,
                     base::OnceCallback<void(CluWindowState*)> task) {
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE,
        base::BindOnce(
            [](base::WeakPtr<CluWindowState> window,
               base::WeakPtr<content::WebContents> contents, int load,
               base::OnceCallback<void(CluWindowState*)> task) {
              if (!window || !contents) {
                return;
              }
              const int now = PendingLoad(contents.get());
              if (now == 0 || now == load) {
                std::move(task).Run(window.get());
              }
            },
            window->GetWeakPtr(), contents->GetWeakPtr(),
            PendingLoad(contents), std::move(task)));
  }

  // The entry the page is loading, or 0.
  static int PendingLoad(content::WebContents* contents) {
    const content::NavigationEntry* pending =
        contents->GetController().GetPendingEntry();
    return pending ? pending->GetUniqueID() : 0;
  }

  void CheckAgain() {
    const ThrottleCheckResult result = Check();
    if (result.action() == DEFER) {
      return;
    }
    if (result.action() == PROCEED) {
      Resume();
    } else {
      CancelDeferredNavigation(result);
    }
  }

  bool waited_for_tab_ = false;
  base::WeakPtrFactory<CluContainerGuard> weak_ptr_factory_{this};
};

}  // namespace

CluChosenContainer::CluChosenContainer(content::WebContents* contents,
                                       std::string id)
    : content::WebContentsUserData<CluChosenContainer>(*contents),
      id_(std::move(id)) {}

CluChosenContainer::~CluChosenContainer() = default;

// static
void CluChosenContainer::Set(content::WebContents* contents,
                             const std::string& id) {
  if (CluChosenContainer* chosen = FromWebContents(contents)) {
    chosen->id_ = id;
    return;
  }
  CreateForWebContents(contents, id);
}

// static
std::optional<std::string> CluChosenContainer::Get(
    content::WebContents* contents) {
  const CluChosenContainer* chosen = FromWebContents(contents);
  return chosen ? std::optional<std::string>(chosen->id_) : std::nullopt;
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(CluChosenContainer);

void MaybeAddContainerGuard(content::NavigationThrottleRegistry& registry) {
  content::NavigationHandle& handle = registry.GetNavigationHandle();
  content::WebContents* contents = handle.GetWebContents();
  if ((!handle.IsInPrimaryMainFrame() && !handle.IsInPrerenderedMainFrame()) ||
      handle.IsSameDocument()) {
    return;
  }
  CluModelService* model = ModelOf(contents);
  // Without a container nothing can be in the wrong one.
  if (!model || (model->loaded() && model->containers().list().empty() &&
                 ContainerOfPage(contents).empty())) {
    return;
  }
  registry.AddThrottle(std::make_unique<CluContainerGuard>(registry));
}

void PlaceNewPageInContainer(NavigateParams* params,
                             content::WebContents* source) {
  CluModelService* model = ModelOf(source);
  if (!model || !model->loaded() || model->containers().list().empty() ||
      params->contents_to_insert || params->opener ||
      params->switch_to_singleton_tab || !params->url.SchemeIsHTTPOrHTTPS()) {
    return;
  }
  switch (params->disposition) {
    case WindowOpenDisposition::kNewForegroundTab:
    case WindowOpenDisposition::kNewBackgroundTab:
    case WindowOpenDisposition::kNewWindow:
    case WindowOpenDisposition::kNewPopup:
      break;
    default:
      return;
  }
  const std::string container = model->containers().ForNavigation(
      ContainerOfPage(source), source->GetLastCommittedURL(), params->url);
  std::unique_ptr<content::WebContents> page = CreatePageInContainer(
      source->GetBrowserContext(), container,
      params->disposition == WindowOpenDisposition::kNewBackgroundTab);
  CluChosenContainer::Set(page.get(), container);
  page->GetController().LoadURLWithParams(
      LoadURLParamsFromNavigateParams(page.get(), params));
  params->contents_to_insert = std::move(page);
}

}  // namespace clu
