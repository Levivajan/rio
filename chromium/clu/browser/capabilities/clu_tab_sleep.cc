// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/capabilities/clu_tab_sleep.h"

#include <algorithm>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <utility>
#include <vector>

#include "base/functional/bind.h"
#include "base/memory/weak_ptr.h"
#include "base/no_destructor.h"
#include "base/numerics/safe_conversions.h"
#include "base/strings/string_number_conversions.h"
#include "base/supports_user_data.h"
#include "base/system/sys_info.h"
#include "base/time/default_tick_clock.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/devtools/devtools_window.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/media/webrtc/media_stream_capture_indicator.h"
#include "chrome/browser/performance_manager/policies/cannot_discard_reason.h"
#include "chrome/browser/performance_manager/policies/discard_eligibility_policy.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/resource_coordinator/lifecycle_unit_state.mojom.h"
#include "chrome/browser/resource_coordinator/tab_lifecycle_unit_external.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/browser_window/public/global_browser_collection.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "clu/browser/capabilities/clu_keep_live.h"
#include "clu/browser/capabilities/clu_keep_live_rules.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/ui/webui/clu_tab_hooks.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/javascript_dialogs/tab_modal_dialog_manager.h"
#include "components/performance_manager/public/graph/page_node.h"
#include "components/performance_manager/public/graph/process_node.h"
#include "components/performance_manager/public/performance_manager.h"
#include "components/permissions/permission_request_manager.h"
#include "components/sessions/core/session_id.h"
#include "components/tabs/public/tab_interface.h"
#include "components/web_modal/web_contents_modal_dialog_manager.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_process_host.h"
#include "content/public/browser/visibility.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/mojom/frame/sudden_termination_disabler_type.mojom.h"

namespace clu {

namespace {

using performance_manager::PerformanceManager;
using performance_manager::policies::CanDiscardResult;
using performance_manager::policies::CannotDiscardReason;
using performance_manager::policies::DiscardEligibilityPolicy;
using performance_manager::user_tuning::UserPerformanceTuningManager;

CluTabSleep* g_instance = nullptr;

// When a tab's page was created (or last woke) and last shown, on the service's clock.
const char kStampKey[] = "clu-tab-sleep";

struct SleepStamp : public base::SupportsUserData::Data {
  base::TimeTicks created;
  base::TimeTicks shown;
  // The last sample saw the page asleep: when it is next seen awake, it woke, and counts as created then.
  bool asleep = false;
};

SleepStamp* StampOf(content::WebContents* contents, base::TimeTicks now) {
  auto* stamp = static_cast<SleepStamp*>(contents->GetUserData(kStampKey));
  if (!stamp) {
    auto made = std::make_unique<SleepStamp>();
    made->created = now;
    stamp = made.get();
    contents->SetUserData(kStampKey, std::move(made));
  }
  return stamp;
}

bool Capturing(content::WebContents* contents) {
  scoped_refptr<MediaStreamCaptureIndicator> capture =
      MediaCaptureDevicesDispatcher::GetInstance()
          ->GetMediaStreamCaptureIndicator();
  return capture && (capture->IsCapturingUserMedia(contents) ||
                     capture->IsBeingMirrored(contents) ||
                     capture->IsCapturingWindow(contents) ||
                     capture->IsCapturingDisplay(contents));
}

bool ShowsPrompt(content::WebContents* contents) {
  auto* dialogs =
      javascript_dialogs::TabModalDialogManager::FromWebContents(contents);
  if (dialogs && dialogs->HasDialogOrPendingDialog()) {
    return true;
  }
  auto* modal =
      web_modal::WebContentsModalDialogManager::FromWebContents(contents);
  if (modal && modal->IsDialogActive()) {
    return true;
  }
  auto* permissions =
      permissions::PermissionRequestManager::FromWebContents(contents);
  return permissions && permissions->IsRequestInProgress();
}

bool HoldsNotifications(content::WebContents* contents) {
  const GURL& url = contents->GetLastCommittedURL();
  if (!url.SchemeIsHTTPOrHTTPS()) {
    return false;
  }
  HostContentSettingsMap* settings =
      HostContentSettingsMapFactory::GetForProfile(
          Profile::FromBrowserContext(contents->GetBrowserContext()));
  return settings &&
         settings->GetContentSetting(url, url,
                                     ContentSettingsType::NOTIFICATIONS) ==
             CONTENT_SETTING_ALLOW;
}

// A page with a beforeunload handler would lose what it asks to keep: Chromium's discard skips the handler.
bool HasBeforeUnload(content::WebContents* contents) {
  bool found = false;
  contents->GetPrimaryMainFrame()->ForEachRenderFrameHost(
      [&found](content::RenderFrameHost* frame) {
        found = found || frame->GetSuddenTerminationDisablerState(
                             blink::mojom::SuddenTerminationDisablerType::
                                 kBeforeUnloadHandler);
      });
  return found;
}

// Ends the renderer of a page asleep since an earlier sample, unless an awake page shares it, as Chromium's discard
// means to: once the renderer has discarded the page, Chromium tries FastShutdownIfPossible(). Rio's field trial testing
// config turns on TransientKeepAlivePolicy, whose pending-reuse hold keeps every renderer that hosts a main frame, and
// an in-place discard (kWebContentsDiscard) keeps the page's main frame, so that try always failed and each sleeping
// page kept its renderer and its old page's memory (about 78 MB a page). This passes over only that hold for
// reuse: a renderer with an awake or pending page, a keepalive request or a beforeunload handler stays.
void EndRenderer(content::WebContents* contents) {
  if (!contents->WasDiscarded() || contents->IsLoading() ||
      contents->GetVisibility() == content::Visibility::VISIBLE ||
      HasBeforeUnload(contents)) {
    return;
  }
  content::RenderProcessHost* process =
      contents->GetPrimaryMainFrame()->GetProcess();
  if (!process || !process->IsInitializedAndNotDead() ||
      process->FastShutdownStarted()) {
    return;
  }
  process->FastShutdownIfPossible(
      /*page_count=*/0, /*skip_unload_handlers=*/true,
      /*ignore_workers=*/true, /*ignore_keep_alive=*/false,
      /*ignore_pending_reuse=*/true, /*use_outermost_main_frame_check=*/true);
}

// What Chromium's own discard checks refuse for data-loss reasons (or refuse outright), a page in picture-in-picture,
// connected to a device or audible under a minute ago, and one a reload cannot rebuild, as a veto. The other protections (recently seen, notifications, title
// changes, active and pinned tabs) are Memory Saver's own policy, which this rule replaces with Rio's.
std::string ChromiumVeto(content::WebContents* contents) {
  if (!PerformanceManager::IsAvailable()) {
    return std::string();
  }
  base::WeakPtr<performance_manager::PageNode> page =
      PerformanceManager::GetPrimaryPageNodeForWebContents(contents);
  DiscardEligibilityPolicy* policy = DiscardEligibilityPolicy::GetFromGraph();
  if (!page || !policy) {
    return std::string();
  }
  std::vector<CannotDiscardReason> reasons;
  if (policy->CanDiscardWithCustomRecentVisibilityWindow(
          page.get(), DiscardEligibilityPolicy::DiscardReason::URGENT,
          base::TimeDelta(), &reasons) == CanDiscardResult::kDisallowed) {
    return "chromium";
  }
  for (CannotDiscardReason reason : reasons) {
    switch (reason) {
      // kFormInteractions and kUserEdits are no veto, as in the Electron rule: Blink sets them on the first keystroke
      // in a field or editable area and never clears them for the document, so they mean "typed here once", not
      // "unsaved". A page that has unsaved input to lose says so with a beforeunload handler, which is a veto.
      case CannotDiscardReason::kPdf:
        return "pdf";
      case CannotDiscardReason::kOptedOut:
        return "opted-out";
      case CannotDiscardReason::kPictureInPicture:
        return "pip";
      // Chromium keeps a page for kTabAudioProtectionTime after its sound stops: a gap between two videos, or a
      // buffering pause, is still playing.
      case CannotDiscardReason::kRecentlyAudible:
        return "audible";
      // A reload rebuilds only http(s), chrome:// and data: pages: an about:blank page a script wrote, a blob: or
      // extension page, or one with no valid URL would wake blank.
      case CannotDiscardReason::kNotWebOrInternal:
      case CannotDiscardReason::kInvalidURL:
        return "not-web";
      case CannotDiscardReason::kConnectedToBluetooth:
      case CannotDiscardReason::kConnectedToUSB:
        return "device";
      default:
        break;
    }
  }
  return std::string();
}

int64_t ProcessBytes(content::RenderProcessHost* process) {
  if (!PerformanceManager::IsAvailable()) {
    return 0;
  }
  base::WeakPtr<performance_manager::ProcessNode> node =
      PerformanceManager::GetProcessNodeForRenderProcessHost(process);
  return node ? base::saturated_cast<int64_t>(
                    node->GetPrivateFootprint().InBytes())
              : 0;
}

}  // namespace

// static
void CluTabSleep::Start() {
  static base::NoDestructor<CluTabSleep> instance;
  std::ignore = *instance;
}

// static
CluTabSleep* CluTabSleep::Get() {
  return g_instance;
}

CluTabSleep::CluTabSleep() : clock_(base::DefaultTickClock::GetInstance()) {
  g_instance = this;
  if (PerformanceManager::IsAvailable()) {
    metrics_interest_ = performance_manager::ProcessMetricsDecorator::
        RegisterInterestForProcessMetrics(PerformanceManager::GetGraph());
  }
  GlobalBrowserCollection* browsers = GlobalBrowserCollection::GetInstance();
  browsers_observation_.Observe(browsers);
  browsers->ForEach([this](BrowserWindowInterface* browser) {
    Watch(browser);
    return true;
  });
  if (UserPerformanceTuningManager::HasInstance() && CluAppSettings::Get()) {
    // Memory Saver may have been turned off on Chromium's page before Settings had this choice.
    OnMemorySaverModeChanged();
    UserPerformanceTuningManager::GetInstance()->AddObserver(this);
    CluAppSettings::Get()->AddObserver(this);
  }
  timer_.Start(FROM_HERE, kTabSleepSampleInterval,
               base::BindRepeating(base::IgnoreResult(&CluTabSleep::Sample),
                                   base::Unretained(this)));
}

CluTabSleep::~CluTabSleep() = default;

void CluTabSleep::OnAppSettingsChanged() {
  UserPerformanceTuningManager* tuning =
      UserPerformanceTuningManager::GetInstance();
  const bool on = CluAppSettings::Get()->GetInt(kSleepAfterMinutesKey) > 0;
  if (tuning->IsMemorySaverModeActive() != on &&
      !tuning->IsMemorySaverModeManaged()) {
    tuning->SetMemorySaverModeEnabled(on);
  }
}

void CluTabSleep::OnMemorySaverModeChanged() {
  const bool on =
      UserPerformanceTuningManager::GetInstance()->IsMemorySaverModeActive();
  CluAppSettings* settings = CluAppSettings::Get();
  if (on == (settings->GetInt(kSleepAfterMinutesKey) > 0)) {
    return;
  }
  settings->SetGlobal(
      kSleepAfterMinutesKey,
      base::Value(on ? static_cast<int>(kTabSleepIdle.InMinutes()) : 0));
}

base::TimeTicks CluTabSleep::Now() const {
  return clock_->NowTicks();
}

std::vector<TabSleepVictim> CluTabSleep::Sample() {
  if (UserPerformanceTuningManager::HasInstance() &&
      !UserPerformanceTuningManager::GetInstance()->IsMemorySaverModeActive()) {
    return {};
  }
  const base::TimeTicks now = Now();
  std::vector<base::WeakPtr<content::WebContents>> contents_by_id;
  // Pages asleep since an earlier sample: their renderers have discarded them by now.
  std::vector<base::WeakPtr<content::WebContents>> asleep;
  std::vector<TabSleepPage> pages;
  std::map<int64_t, int64_t> process_bytes;
  GlobalBrowserCollection::GetInstance()->ForEach(
      [&](BrowserWindowInterface* browser) {
        TabStripModel* tabs = browser->GetTabStripModel();
        if (!tabs) {
          return true;
        }
        const bool normal =
            browser->GetType() == BrowserWindowInterface::TYPE_NORMAL;
        tabs::TabInterface* active = tabs->GetActiveTab();
        const std::optional<split_tabs::SplitTabId> shown_split =
            active ? active->GetSplit() : std::nullopt;
        // Rio's panes on screen: a split of 3 or 4 is no Chromium split.
        const std::vector<content::WebContents*> shown_pages =
            ShownPages(browser);
        for (int i = 0; i < tabs->count(); ++i) {
          tabs::TabInterface* tab = tabs->GetTabAtIndex(i);
          content::WebContents* contents = tab ? tab->GetContents() : nullptr;
          if (!contents || IsPlaceholderTab(contents)) {
            continue;
          }
          auto* unit = resource_coordinator::TabLifecycleUnitExternal::
              FromWebContents(contents);
          if (!unit) {
            continue;
          }
          SleepStamp* stamp = StampOf(contents, now);
          if (contents->WasDiscarded()) {
            if (stamp->asleep) {
              asleep.push_back(contents->GetWeakPtr());
            }
            stamp->asleep = true;
            continue;
          }
          if (stamp->asleep) {
            stamp->asleep = false;
            stamp->created = now;
          }
          TabSleepPage page;
          page.id = base::NumberToString(pages.size());
          page.kind = normal ? TabSleepKind::kTab : TabSleepKind::kMini;
          page.visible = tab == active ||
                         (shown_split && tab->GetSplit() == shown_split) ||
                         std::ranges::contains(shown_pages, contents);
          if (page.visible) {
            stamp->shown = now;
          }
          page.created_at = stamp->created;
          page.last_active_at = stamp->shown;
          content::RenderProcessHost* process =
              contents->GetPrimaryMainFrame()->GetProcess();
          if (process && process->IsReady() &&
              process->GetProcess().IsValid()) {
            page.pid = process->GetProcess().Pid();
            process_bytes.try_emplace(page.pid, ProcessBytes(process));
          }
          page.audible = contents->IsCurrentlyAudible();
          page.capturing = Capturing(contents);
          page.devtools =
              !!DevToolsWindow::GetInstanceForInspectedWebContents(contents);
          page.prompt = ShowsPrompt(contents);
          page.fullscreen = contents->IsFullscreen();
          if (agent_holds_ && agent_holds_.Run(contents)) {
            page.veto = "agent";
          } else if (const std::optional<std::string_view> held =
                         KeepLiveReason({.normal_window = normal})) {
            page.veto = std::string(*held);
          } else if (!unit->IsAutoDiscardable() &&
                     !(CluKeepLive::Get() &&
                       CluKeepLive::Get()->IsHeld(contents))) {
            // Only a split on screen is held (it is visible above). Rio keeps a 2-pane split in the strip after the
            // user switches away, and CluKeepLive keeps it from Memory Saver; Rio's rule sleeps it as any background
            // tab, and showing the split wakes both panes (CluWindowMultitask::ShowSplitOf). An extension's hold stays.
            page.veto = "held";
          } else if (HasBeforeUnload(contents)) {
            page.veto = "beforeunload";
          } else {
            page.veto = ChromiumVeto(contents);
          }
          page.notifications = HoldsNotifications(contents);
          pages.push_back(std::move(page));
          contents_by_id.push_back(contents->GetWeakPtr());
        }
        return true;
      });
  for (const base::WeakPtr<content::WebContents>& contents : asleep) {
    if (contents) {
      EndRenderer(contents.get());
    }
  }

  std::vector<TabSleepProcessMemory> metrics;
  for (const auto& [pid, bytes] : process_bytes) {
    metrics.push_back({.pid = pid, .bytes = bytes});
  }
  TabSleepLimits limits = DefaultTabSleepLimits(base::saturated_cast<int64_t>(
      base::SysInfo::AmountOfTotalPhysicalMemory().InBytes()));
  if (CluAppSettings* settings = CluAppSettings::Get()) {
    limits.idle = TabSleepIdleFor(settings->GetInt(kSleepAfterMinutesKey));
  }
  if (limits_for_testing_) {
    limits = *limits_for_testing_;
  }
  const std::map<std::string, int64_t> memory =
      TabSleepPageMemory(pages, metrics);
  std::vector<TabSleepVictim> slept;
  for (TabSleepVictim& victim :
       ChooseTabsToSleep(pages, metrics, now, limits)) {
    size_t index = 0;
    if (!base::StringToSizeT(victim.id, &index) ||
        index >= contents_by_id.size() || !contents_by_id[index]) {
      continue;
    }
    auto* unit = resource_coordinator::TabLifecycleUnitExternal::
        FromWebContents(contents_by_id[index].get());
    const auto bytes = memory.find(victim.id);
    if (unit &&
        unit->DiscardTab(
            ::mojom::LifecycleUnitDiscardReason::PROACTIVE,
            bytes == memory.end()
                ? 0
                : base::saturated_cast<uint64_t>(bytes->second / 1024))) {
      // Its renderer ends at the next sample (EndRenderer()); a replacing discard deleted the page.
      if (contents_by_id[index]) {
        StampOf(contents_by_id[index].get(), now)->asleep = true;
      }
      slept.push_back(std::move(victim));
    }
  }
  return slept;
}

void CluTabSleep::SetAgentHolds(
    base::RepeatingCallback<bool(content::WebContents*)> holds) {
  agent_holds_ = std::move(holds);
}

void CluTabSleep::SetShownPages(
    base::RepeatingCallback<std::vector<content::WebContents*>(
        BrowserWindowInterface*)> shown) {
  shown_pages_ = std::move(shown);
}

std::vector<content::WebContents*> CluTabSleep::ShownPages(
    BrowserWindowInterface* browser) {
  return shown_pages_ ? shown_pages_.Run(browser)
                      : std::vector<content::WebContents*>();
}

void CluTabSleep::SetClockForTesting(const base::TickClock* clock) {
  clock_ = clock;
  timer_.Stop();
}

void CluTabSleep::SetLimitsForTesting(std::optional<TabSleepLimits> limits) {
  limits_for_testing_ = std::move(limits);
}

void CluTabSleep::OnBrowserCreated(BrowserWindowInterface* browser) {
  Watch(browser);
}

void CluTabSleep::OnBrowserClosed(BrowserWindowInterface* browser) {
  if (!watched_.erase(browser->GetSessionID().id())) {
    return;
  }
  if (TabStripModel* tabs = browser->GetTabStripModel()) {
    tabs->RemoveObserver(this);
  }
}

void CluTabSleep::OnTabStripModelChanged(
    TabStripModel* tab_strip_model,
    const TabStripModelChange& change,
    const TabStripSelectionChange& selection) {
  if (change.type() == TabStripModelChange::kInserted) {
    for (const auto& inserted : change.GetInsert()->contents) {
      Stamp(inserted.contents, /*shown=*/false);
    }
  } else if (change.type() == TabStripModelChange::kReplaced) {
    Stamp(change.GetReplace()->new_contents, /*shown=*/false);
  }
  // The page left behind was shown until now; the idle time counts from here.
  if (selection.active_tab_changed()) {
    // A closed tab's page needs no stamp.
    if (change.type() != TabStripModelChange::kRemoved) {
      Stamp(selection.old_contents, /*shown=*/true);
    }
    Stamp(selection.new_contents, /*shown=*/true);
  }
}

void CluTabSleep::Watch(BrowserWindowInterface* browser) {
  TabStripModel* tabs = browser->GetTabStripModel();
  if (!tabs || !watched_.insert(browser->GetSessionID().id()).second) {
    return;
  }
  tabs->AddObserver(this);
}

void CluTabSleep::Stamp(content::WebContents* contents, bool shown) {
  if (!contents) {
    return;
  }
  const base::TimeTicks now = Now();
  auto* stamp = StampOf(contents, now);
  if (shown) {
    stamp->shown = now;
  }
}

}  // namespace clu
