// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_page_watch.h"

#include <tuple>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/strings/strcat.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/values.h"
#include "chrome/browser/notifications/notification_display_service.h"
#include "chrome/browser/notifications/notification_display_service_factory.h"
#include "chrome/browser/notifications/notification_handler.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "clu/browser/model/clu_container_partitions.h"
#include "clu/browser/model/clu_containers.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/ui/webui/clu_mini_windows.h"
#include "clu/browser/ui/webui/clu_url_policy.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/prefs/pref_service.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/web_contents.h"
#include "net/http/http_response_headers.h"
#include "ui/base/base_window.h"
#include "ui/base/models/image_model.h"
#include "ui/base/page_transition_types.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/message_center/public/cpp/notification.h"
#include "ui/message_center/public/cpp/notification_delegate.h"
#include "ui/message_center/public/cpp/notification_types.h"
#include "ui/message_center/public/cpp/notifier_id.h"

namespace clu {
namespace {

constexpr char kUserDataKey[] = "clu_page_watch";
constexpr base::TimeDelta kTick = base::Minutes(5);
// A page fills in after its load: its text is read once it has been quiet this long.
constexpr base::TimeDelta kSettle = base::Seconds(3);
constexpr base::TimeDelta kLimit = base::Seconds(60);
constexpr gfx::Rect kPageSize(0, 0, 1280, 900);
constexpr char16_t kTextScript[] =
    u"document.body ? document.body.innerText.slice(0, 200000) : ''";

std::string NotificationId(const GURL& url, const std::string& container) {
  return base::StrCat({"clu-page-watch-", container, "-", url.spec()});
}

}  // namespace

// static
CluPageWatch* CluPageWatch::Get(Profile* profile) {
  if (!profile || !profile->IsRegularProfile() ||
      !profile->GetPrefs()->FindPreference(kPageWatchesPref)) {
    return nullptr;
  }
  auto* watch =
      static_cast<CluPageWatch*>(profile->GetUserData(kUserDataKey));
  if (!watch) {
    auto made = std::make_unique<CluPageWatch>(profile);
    watch = made.get();
    profile->SetUserData(kUserDataKey, std::move(made));
  }
  // Null once the profile is on its way out.
  return watch->profile_ ? watch : nullptr;
}

CluPageWatch::CluPageWatch(Profile* profile) : profile_(profile) {
  profile_observation_.Observe(profile);
  tick_.Start(FROM_HERE, kTick, this, &CluPageWatch::Tick);
}

CluPageWatch::~CluPageWatch() = default;

bool CluPageWatch::Watches(const GURL& url,
                           const std::string& container) const {
  std::vector<PageWatch> watches =
      PageWatchesFrom(profile_->GetPrefs()->GetList(kPageWatchesPref));
  return FindWatch(watches, url.spec(), container) != nullptr;
}

bool CluPageWatch::Add(const GURL& url,
                       const std::string& container,
                       const std::u16string& title) {
  std::vector<PageWatch> watches =
      PageWatchesFrom(profile_->GetPrefs()->GetList(kPageWatchesPref));
  if (!IsWebUrl(url) || watches.size() >= kMaxPageWatches) {
    return false;
  }
  if (!FindWatch(watches, url.spec(), container)) {
    PageWatch watch;
    watch.url = url.spec();
    watch.title = base::UTF16ToUTF8(title.substr(0, 200));
    watch.container = container;
    watches.push_back(std::move(watch));
    profile_->GetPrefs()->SetList(kPageWatchesPref, PageWatchesValue(watches));
  }
  Tick();
  return true;
}

void CluPageWatch::Remove(const GURL& url, const std::string& container) {
  std::vector<PageWatch> watches =
      PageWatchesFrom(profile_->GetPrefs()->GetList(kPageWatchesPref));
  std::erase_if(watches, [&](const PageWatch& watch) {
    return watch.url == url.spec() && watch.container == container;
  });
  profile_->GetPrefs()->SetList(kPageWatchesPref, PageWatchesValue(watches));
}

std::vector<PageWatch> CluPageWatch::List() const {
  return PageWatchesFrom(profile_->GetPrefs()->GetList(kPageWatchesPref));
}

bool CluPageWatch::Update(const GURL& url,
                          const std::string& container,
                          const std::string& look_for,
                          base::TimeDelta every) {
  std::vector<PageWatch> watches = List();
  PageWatch* watch = FindWatch(watches, url.spec(), container);
  if (!watch || !IsPageWatchEvery(every)) {
    return false;
  }
  watch->look_for = look_for;
  watch->every = every;
  profile_->GetPrefs()->SetList(kPageWatchesPref, PageWatchesValue(watches));
  Tick();
  return true;
}

void CluPageWatch::Tick() {
  if (page_ || !profile_) {
    return;
  }
  std::vector<PageWatch> watches =
      PageWatchesFrom(profile_->GetPrefs()->GetList(kPageWatchesPref));
  // A watch ends with its container: a look would bring the deleted storage back. Until the containers are read, no
  // page of one is looked at.
  CluModelService* model = CluModelService::Get(profile_);
  if (model && model->loaded()) {
    if (std::erase_if(watches, [model](const PageWatch& watch) {
          return !watch.container.empty() &&
                 !model->containers().Find(watch.container);
        })) {
      profile_->GetPrefs()->SetList(kPageWatchesPref,
                                    PageWatchesValue(watches));
    }
  } else {
    std::erase_if(watches, [](const PageWatch& watch) {
      return !watch.container.empty();
    });
  }
  if (const std::optional<size_t> due =
          NextDueWatch(watches, base::Time::Now())) {
    Look(GURL(watches[*due].url), watches[*due].container);
  }
}

void CluPageWatch::Look(const GURL& url, const std::string& container) {
  looking_at_ = url;
  looking_in_ = container;
  failed_ = false;
  finished_ = false;
  page_ = CreatePageInContainer(profile_, container, /*initially_hidden=*/true);
  page_->SetDelegate(this);
  page_->SetAudioMuted(true);
  page_->Resize(kPageSize);
  Observe(page_.get());
  limit_.Start(FROM_HERE, kLimit,
               base::BindOnce(&CluPageWatch::Read, base::Unretained(this)));
  content::NavigationController::LoadURLParams load(url);
  load.transition_type = ui::PAGE_TRANSITION_AUTO_TOPLEVEL;
  page_->GetController().LoadURLWithParams(load);
}

void CluPageWatch::DidFinishNavigation(content::NavigationHandle* handle) {
  if (!handle->IsInPrimaryMainFrame() || handle->IsSameDocument()) {
    return;
  }
  const net::HttpResponseHeaders* headers = handle->GetResponseHeaders();
  // A sign-in page, a server's error or no page at all is not the page changing.
  failed_ = !handle->HasCommitted() || handle->IsErrorPage() ||
            (headers && headers->response_code() >= 400) ||
            handle->GetURL().host() != looking_at_.host();
}

void CluPageWatch::DidStopLoading() {
  if (!finished_) {
    // Each load starts the wait again: a page may send itself on.
    settle_.Start(FROM_HERE, kSettle,
                  base::BindOnce(&CluPageWatch::Read, base::Unretained(this)));
  }
}

void CluPageWatch::PrimaryMainFrameRenderProcessGone(
    base::TerminationStatus status) {
  Finish(std::nullopt);
}

void CluPageWatch::Read() {
  settle_.Stop();
  if (finished_ || !page_) {
    return;
  }
  content::RenderFrameHost* frame = page_->GetPrimaryMainFrame();
  // At the limit the script gets a few seconds more, or never answers.
  if (failed_ || !frame->IsRenderFrameLive()) {
    Finish(std::nullopt);
    return;
  }
  limit_.Start(FROM_HERE, kSettle,
               base::BindOnce(&CluPageWatch::Finish, base::Unretained(this),
                              std::nullopt));
  frame->ExecuteJavaScriptInIsolatedWorld(
      kTextScript,
      base::BindOnce(&CluPageWatch::OnText, weak_ptr_factory_.GetWeakPtr()),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void CluPageWatch::OnText(base::Value text) {
  Finish(text.is_string() ? std::make_optional(text.GetString())
                          : std::nullopt);
}

void CluPageWatch::Finish(std::optional<std::string> text) {
  if (finished_ || !profile_) {
    return;
  }
  finished_ = true;
  settle_.Stop();
  limit_.Stop();
  std::vector<PageWatch> watches =
      PageWatchesFrom(profile_->GetPrefs()->GetList(kPageWatchesPref));
  // The watch can have been stopped meanwhile.
  if (PageWatch* watch =
          FindWatch(watches, looking_at_.spec(), looking_in_)) {
    watch->checked = base::Time::Now();
    const std::optional<std::string> line =
        text ? TakeNewLine(*watch, WatchLines(*text)) : std::nullopt;
    const std::string title = watch->title;
    profile_->GetPrefs()->SetList(kPageWatchesPref, PageWatchesValue(watches));
    if (line) {
      Notify(looking_at_, looking_in_, title, *line);
    }
  }
  // Not from inside the page's own callback.
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE, base::BindOnce(&CluPageWatch::ClosePage,
                                weak_ptr_factory_.GetWeakPtr()));
}

void CluPageWatch::ClosePage() {
  Observe(nullptr);
  page_.reset();
  if (looked_) {
    looked_.Run();
  }
  // The next page that is due, one after another.
  Tick();
}

void CluPageWatch::Notify(const GURL& url,
                          const std::string& container,
                          const std::string& title,
                          const std::string& line) {
  message_center::RichNotificationData data;
  data.buttons.emplace_back(u"Stop Notifying Me");
  const message_center::Notification notification(
      message_center::NOTIFICATION_TYPE_SIMPLE,
      NotificationId(url, container),
      base::UTF8ToUTF16(
          base::StrCat({title.empty() ? url.host() : title, " changed"})),
      base::UTF8ToUTF16(line), ui::ImageModel(),
      base::UTF8ToUTF16(url.host()), url,
      message_center::NotifierId(
          message_center::NotifierType::SYSTEM_COMPONENT, "clu.page_watch"),
      data,
      base::MakeRefCounted<message_center::HandleNotificationClickDelegate>(
          base::BindRepeating(&CluPageWatch::OnNotificationClick,
                              weak_ptr_factory_.GetWeakPtr(), url, container)));
  NotificationDisplayServiceFactory::GetForProfile(profile_)->Display(
      NotificationHandler::Type::TRANSIENT, notification,
      /*metadata=*/nullptr);
}

void CluPageWatch::OnNotificationClick(const GURL& url,
                                       const std::string& container,
                                       std::optional<int> button) {
  if (!profile_) {
    return;
  }
  NotificationDisplayServiceFactory::GetForProfile(profile_)->Close(
      NotificationHandler::Type::TRANSIENT, NotificationId(url, container));
  if (button) {
    Remove(url, container);
    return;
  }
  CluWindowState* window = mini_windows::LastMainWindow();
  if (window && window->profile() == profile_) {
    std::ignore = window->CreateRow(url, std::nullopt, /*activate=*/true,
                                    container);
    window->browser()->GetWindow()->Activate();
    return;
  }
  mini_windows::Open(profile_, url, /*command_bar=*/false, /*source=*/nullptr,
                     container);
}

void CluPageWatch::OnProfileWillBeDestroyed(Profile* profile) {
  // A page must not outlive its profile.
  tick_.Stop();
  settle_.Stop();
  limit_.Stop();
  weak_ptr_factory_.InvalidateWeakPtrs();
  Observe(nullptr);
  page_.reset();
  profile_observation_.Reset();
  profile_ = nullptr;
}

void CluPageWatch::CanDownload(const GURL& url,
                               const std::string& request_method,
                               base::OnceCallback<void(bool)> callback) {
  std::move(callback).Run(false);
}

}  // namespace clu
