// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_downloads.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/functional/callback_helpers.h"
#include "base/no_destructor.h"
#include "base/task/sequenced_task_runner.h"
#include "components/download/public/common/download_item.h"
#include "content/public/browser/browser_context.h"
#include "content/public/browser/download_item_utils.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/web_contents.h"

namespace clu {
namespace {

// The user's own clicks count once the agent's input has surely arrived: it looks the same to the page.
constexpr base::TimeDelta kEcho = base::Seconds(5);
constexpr size_t kMaxPosts = 32;

CluAgentDownloadWatch::Held& Handler() {
  static base::NoDestructor<CluAgentDownloadWatch::Held> held;
  return *held;
}

std::set<std::string>& Allowed() {
  static base::NoDestructor<std::set<std::string>> guids;
  return *guids;
}

download::DownloadItem* ItemOf(const AgentDownload& download) {
  return download.context ? download.context->GetDownloadManager()->GetDownloadByGuid(download.guid) : nullptr;
}

}  // namespace

AgentDownload::AgentDownload() = default;
AgentDownload::AgentDownload(AgentDownload&&) = default;
AgentDownload& AgentDownload::operator=(AgentDownload&&) = default;
AgentDownload::~AgentDownload() = default;

CluAgentDownloadWatch::CluAgentDownloadWatch(content::WebContents* contents)
    : content::WebContentsUserData<CluAgentDownloadWatch>(*contents), content::WebContentsObserver(contents) {
  manager_.Observe(contents->GetBrowserContext()->GetDownloadManager());
}

CluAgentDownloadWatch::~CluAgentDownloadWatch() = default;

// static
void CluAgentDownloadWatch::SetHandler(Held held) {
  Handler() = std::move(held);
}

// static
void CluAgentDownloadWatch::Note(content::WebContents* contents, const std::string& tab_id) {
  CreateForWebContents(contents);
  CluAgentDownloadWatch* watch = FromWebContents(contents);
  watch->tab_id_ = tab_id;
  watch->agent_ = true;
  watch->at_ = base::TimeTicks::Now();
}

// static
std::string CluAgentDownloadWatch::AgentTabOf(content::WebContents* contents) {
  const CluAgentDownloadWatch* watch = contents ? FromWebContents(contents) : nullptr;
  return watch && watch->agent_ ? watch->tab_id_ : std::string();
}

// static
void CluAgentDownloadWatch::Allow(const std::string& guid) {
  Allowed().insert(guid);
}

// static
void CluAgentDownloadWatch::Drop(const AgentDownload& download) {
  download::DownloadItem* item = ItemOf(download);
  if (!item) {
    return;
  }
  if (item->GetState() == download::DownloadItem::COMPLETE) {
    // A small one can be whole before a pause reaches it.
    item->DeleteFile(base::DoNothing());
  } else {
    item->Cancel(/*user_cancel=*/true);
  }
  item->Remove();
}

// static
void CluAgentDownloadWatch::Continue(const AgentDownload& download) {
  if (download::DownloadItem* item = ItemOf(download)) {
    item->Resume(/*user_resume=*/true);
  }
}

void CluAgentDownloadWatch::DidStartNavigation(content::NavigationHandle* navigation) {
  if (navigation->IsPost() && posts_.size() < kMaxPosts) {
    posts_.insert(navigation->GetURL());
  }
  if (navigation->IsInPrimaryMainFrame() && !navigation->IsRendererInitiated() && !Echo()) {
    // The user's address, reload or history step.
    agent_ = false;
  }
}

void CluAgentDownloadWatch::DidGetUserInteraction(const blink::WebInputEvent& event) {
  if (!Echo()) {
    agent_ = false;
  }
}

void CluAgentDownloadWatch::DidOpenRequestedURL(content::WebContents* new_contents,
                                                content::RenderFrameHost* source_render_frame_host,
                                                const GURL& url,
                                                const content::Referrer& referrer,
                                                WindowOpenDisposition disposition,
                                                ui::PageTransition transition,
                                                bool started_from_context_menu,
                                                bool renderer_initiated) {
  if (agent_ && new_contents && new_contents != web_contents() && renderer_initiated && !started_from_context_menu) {
    Note(new_contents, tab_id_);
  }
}

void CluAgentDownloadWatch::OnDownloadCreated(content::DownloadManager* manager, download::DownloadItem* item) {
  if (Allowed().erase(item->GetGuid()) || !agent_ || !Handler() ||
      content::DownloadItemUtils::GetWebContents(item) != web_contents() || item->IsSavePackageDownload() ||
      item->GetState() != download::DownloadItem::IN_PROGRESS) {
    return;
  }
  AgentDownload download;
  download.tab_id = tab_id_;
  download.context = manager->GetBrowserContext()->GetWeakPtr();
  download.guid = item->GetGuid();
  download.url = item->GetOriginalUrl();
  download.referrer = item->GetReferrerUrl();
  download.name = item->GetSuggestedFilename();
  // A pause comes too late for a file small enough to arrive at once, so what the site can send again is cancelled.
  download.again = download.url.SchemeIsHTTPOrHTTPS() &&
                   (posts_.size() < kMaxPosts && !posts_.contains(download.url));
  const bool again = download.again;
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(FROM_HERE, base::BindOnce(Handler(), std::move(download)));
  // This may close a tab that opened only for the download, and this object with it.
  if (again) {
    item->Cancel(/*user_cancel=*/true);
  } else {
    item->Pause();
  }
}

void CluAgentDownloadWatch::ManagerGoingDown(content::DownloadManager* manager) {
  manager_.Reset();
}

bool CluAgentDownloadWatch::Echo() const {
  return !at_.is_null() && base::TimeTicks::Now() - at_ < kEcho;
}

WEB_CONTENTS_USER_DATA_KEY_IMPL(CluAgentDownloadWatch);

}  // namespace clu
