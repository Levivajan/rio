// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_CLU_AGENT_DOWNLOADS_H_
#define CLU_BROWSER_AGENT_CLU_AGENT_DOWNLOADS_H_

#include <set>
#include <string>

#include "base/functional/callback.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/time/time.h"
#include "content/public/browser/download_manager.h"
#include "content/public/browser/web_contents_observer.h"
#include "content/public/browser/web_contents_user_data.h"
#include "url/gurl.h"

namespace content {
class BrowserContext;
}  // namespace content

namespace clu {

// A download an agent's input or navigation led to, held until the user allows it.
struct AgentDownload {
  AgentDownload();
  AgentDownload(AgentDownload&&);
  AgentDownload& operator=(AgentDownload&&);
  ~AgentDownload();

  // The agent's tab: the one that downloads, or the one that opened the page that does.
  std::string tab_id;
  base::WeakPtr<content::BrowserContext> context;
  std::string guid;
  // As the page asked for it, before any redirect.
  GURL url;
  GURL referrer;
  // The name the page gives it, UTF-8; empty when it gives none.
  std::string name;
  // Cancelled before anything of it reached the disk: Continue asks the site for it again. False for what only the page
  // has (blob:, data:, the answer to a form), which is paused instead.
  bool again = false;
};

// Watches the downloads of a page an agent acted in, and of the pages that one opened, whether or not a session still
// holds the tab: letting go right after the click changes nothing. The user's own next click, key or address there makes
// what follows theirs. Browser process, UI thread.
class CluAgentDownloadWatch : public content::WebContentsUserData<CluAgentDownloadWatch>,
                              public content::WebContentsObserver,
                              public content::DownloadManager::Observer {
 public:
  using Held = base::RepeatingCallback<void(AgentDownload)>;

  CluAgentDownloadWatch(const CluAgentDownloadWatch&) = delete;
  CluAgentDownloadWatch& operator=(const CluAgentDownloadWatch&) = delete;
  ~CluAgentDownloadWatch() override;

  // Who asks the user. It runs in a task of its own.
  static void SetHandler(Held held);
  // An agent's input or navigation is about to reach `contents`, which is the page of `tab_id`.
  static void Note(content::WebContents* contents, const std::string& tab_id);
  // The agent's tab while an agent is the last one that acted in `contents`, else empty. Whoever makes another page for
  // the same load hands it to Note() there.
  static std::string AgentTabOf(content::WebContents* contents);
  // The user allowed the download that will start with this guid.
  static void Allow(const std::string& guid);
  // Takes a held download away with whatever of it is on the disk.
  static void Drop(const AgentDownload& download);
  // Lets a paused one go on. Nothing for one that is over.
  static void Continue(const AgentDownload& download);

 private:
  friend class content::WebContentsUserData<CluAgentDownloadWatch>;
  explicit CluAgentDownloadWatch(content::WebContents* contents);

  // content::WebContentsObserver:
  void DidStartNavigation(content::NavigationHandle* navigation) override;
  void DidGetUserInteraction(const blink::WebInputEvent& event) override;
  void DidOpenRequestedURL(content::WebContents* new_contents,
                           content::RenderFrameHost* source_render_frame_host,
                           const GURL& url,
                           const content::Referrer& referrer,
                           WindowOpenDisposition disposition,
                           ui::PageTransition transition,
                           bool started_from_context_menu,
                           bool renderer_initiated) override;

  // content::DownloadManager::Observer:
  void OnDownloadCreated(content::DownloadManager* manager, download::DownloadItem* item) override;
  void ManagerGoingDown(content::DownloadManager* manager) override;

  // The agent's input may still be echoing.
  bool Echo() const;

  std::string tab_id_;
  // The last one to act here was an agent.
  bool agent_ = false;
  base::TimeTicks at_;
  // Addresses the page sent a form to.
  std::set<GURL> posts_;
  base::ScopedObservation<content::DownloadManager, content::DownloadManager::Observer> manager_{this};

  WEB_CONTENTS_USER_DATA_KEY_DECL();
};

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_CLU_AGENT_DOWNLOADS_H_
