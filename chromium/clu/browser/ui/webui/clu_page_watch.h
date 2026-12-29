// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_PAGE_WATCH_H_
#define CLU_BROWSER_UI_WEBUI_CLU_PAGE_WATCH_H_

#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "base/functional/callback.h"
#include "base/memory/raw_ptr.h"
#include "base/memory/weak_ptr.h"
#include "base/scoped_observation.h"
#include "base/supports_user_data.h"
#include "base/time/time.h"
#include "base/timer/timer.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/profiles/profile_observer.h"
#include "clu/browser/site/clu_page_watch_rules.h"
#include "content/public/browser/web_contents_delegate.h"
#include "content/public/browser/web_contents_observer.h"
#include "url/gurl.h"

namespace base {
class Value;
}

namespace content {
class NavigationHandle;
class WebContents;
}  // namespace content

namespace clu {

// Notify Me of Changes (page.watch): a profile's watched pages. While Rio runs, each is loaded every hour (or as Settings says) in a
// hidden, muted page of the profile (in the container it was watched in), one at a time, and its text compared with what it said before
// (clu/browser/site/clu_page_watch_rules.h). A new line shows a notification that opens the page and can stop the
// watch. A page that fails to load, or that went to another site (a sign-in), waits for its next turn. The hidden
// page has no tab helpers, so it leaves no history, asks for no permission and downloads nothing.
class CluPageWatch : public base::SupportsUserData::Data,
                     public ProfileObserver,
                     public content::WebContentsDelegate,
                     public content::WebContentsObserver {
 public:
  // The profile's watches, made and started on first use; null for a private profile.
  static CluPageWatch* Get(Profile* profile);

  explicit CluPageWatch(Profile* profile);
  CluPageWatch(const CluPageWatch&) = delete;
  CluPageWatch& operator=(const CluPageWatch&) = delete;
  ~CluPageWatch() override;

  // `container` is the page's, see ContainerOfPage(); the same URL in another container is another page.
  bool Watches(const GURL& url, const std::string& container) const;
  // Starts watching `url`, and looks at it at once to remember it. False for a page that is not on the web, or with
  // kMaxPageWatches pages watched.
  bool Add(const GURL& url,
           const std::string& container,
           const std::u16string& title);
  void Remove(const GURL& url, const std::string& container);
  // Settings' list, and its changes to one page: false when it is not watched any more.
  std::vector<PageWatch> List() const;
  bool Update(const GURL& url,
              const std::string& container,
              const std::string& look_for,
              base::TimeDelta every);

  // Looks at the next page that is due, unless a look is under way.
  void Tick();
  // Runs once the look under way is over, for tests.
  void SetOnLookedForTesting(base::RepeatingClosure looked) {
    looked_ = std::move(looked);
  }

 private:
  void Look(const GURL& url, const std::string& container);
  void Read();
  void OnText(base::Value text);
  // The look is over, with the page's text or without one.
  void Finish(std::optional<std::string> text);
  void ClosePage();
  void Notify(const GURL& url,
              const std::string& container,
              const std::string& title,
              const std::string& line);
  void OnNotificationClick(const GURL& url,
                           const std::string& container,
                           std::optional<int> button);

  // ProfileObserver:
  void OnProfileWillBeDestroyed(Profile* profile) override;

  // content::WebContentsDelegate:
  void CanDownload(const GURL& url,
                   const std::string& request_method,
                   base::OnceCallback<void(bool)> callback) override;

  // content::WebContentsObserver:
  void DidFinishNavigation(content::NavigationHandle* handle) override;
  void DidStopLoading() override;
  void PrimaryMainFrameRenderProcessGone(
      base::TerminationStatus status) override;

  raw_ptr<Profile> profile_;
  base::ScopedObservation<Profile, ProfileObserver> profile_observation_{this};
  base::RepeatingTimer tick_;
  // The look under way.
  std::unique_ptr<content::WebContents> page_;
  GURL looking_at_;
  std::string looking_in_;
  bool failed_ = false;
  bool finished_ = false;
  base::OneShotTimer settle_;
  base::OneShotTimer limit_;
  base::RepeatingClosure looked_;
  base::WeakPtrFactory<CluPageWatch> weak_ptr_factory_{this};
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_PAGE_WATCH_H_
