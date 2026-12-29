// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_peek.h"

#include <algorithm>
#include <memory>
#include <optional>
#include <string_view>
#include <tuple>
#include <utility>

#include "base/functional/bind.h"
#include "base/hash/hash.h"
#include "base/strings/string_number_conversions.h"
#include "base/strings/string_util.h"
#include "base/strings/utf_string_conversions.h"
#include "base/task/sequenced_task_runner.h"
#include "base/time/time.h"
#include "base/uuid.h"
#include "chrome/browser/content_settings/page_specific_content_settings_delegate.h"
#include "chrome/browser/content_settings/host_content_settings_map_factory.h"
#include "chrome/browser/media/webrtc/media_capture_devices_dispatcher.h"
#include "chrome/browser/profiles/profile.h"
#include "chrome/browser/ui/browser_commands.h"
#include "chrome/browser/ui/browser_tabstrip.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "chrome/browser/ui/find_bar/find_bar.h"
#include "chrome/browser/ui/find_bar/find_bar_controller.h"
#include "chrome/browser/ui/find_bar/find_bar_state.h"
#include "chrome/browser/ui/navigator/browser_navigator.h"
#include "chrome/browser/ui/navigator/browser_navigator_params.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/webui/webui_embedding_context.h"
#include "chrome/common/chrome_isolated_world_ids.h"
#include "clu/browser/ai/clu_ai_client.h"
#include "clu/browser/command/clu_copy_url.h"
#include "clu/browser/commands/clu_command_routes.h"
#include "clu/browser/commands/clu_shortcuts.h"
#include "clu/browser/commands/command_table.h"
#include "clu/browser/model/clu_container_partitions.h"
#include "clu/browser/model/clu_model_service.h"
#include "clu/browser/ui/webui/clu_container_guard.h"
#include "clu/browser/multitask/clu_peek_reader.h"
#include "clu/browser/multitask/clu_peek_rules.h"
#include "clu/browser/multitask/clu_split_rules.h"
#include "clu/browser/ui/views/frame/clu_peek_view.h"
#include "clu/browser/ui/webui/clu_url_policy.h"
#include "clu/browser/ui/webui/clu_window_multitask.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/content_settings/browser/page_specific_content_settings.h"
#include "components/content_settings/core/browser/host_content_settings_map.h"
#include "components/content_settings/core/common/content_settings.h"
#include "components/content_settings/core/common/content_settings_types.h"
#include "components/find_in_page/find_types.h"
#include "components/input/native_web_keyboard_event.h"
#include "components/permissions/permission_recovery_success_rate_tracker.h"
#include "components/permissions/permission_request_manager.h"
#include "components/zoom/page_zoom.h"
#include "components/zoom/zoom_controller.h"
#include "content/public/browser/favicon_status.h"
#include "content/public/browser/keyboard_event_processing_result.h"
#include "content/public/browser/navigation_controller.h"
#include "content/public/browser/navigation_entry.h"
#include "content/public/browser/navigation_handle.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "content/public/common/page_zoom.h"
#include "content/public/common/referrer.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "ui/base/clipboard/scoped_clipboard_writer.h"
#include "ui/base/page_transition_types.h"
#include "ui/content_accelerators/accelerator_util.h"
#include "ui/events/keycodes/keyboard_codes.h"
#include "ui/gfx/geometry/insets.h"
#include "ui/gfx/geometry/point_conversions.h"
#include "ui/gfx/geometry/vector2d.h"
#include "ui/views/controls/webview/webview.h"
#include "url/gurl.h"

namespace clu {

namespace {

constexpr base::TimeDelta kCopyToast = base::Milliseconds(1500);
// PopupBlockerTabHelper's own limit.
constexpr size_t kMaxBlockedPopups = 25;
constexpr char kReaderUnavailableToast[] = "Reader isn't available for this page";

// Table commands that act on the focused page and what each does in
// a Peek. Only the main chord: the alternates stay with the page so its text
// fields keep Cmd+Left and Cmd+Right.
struct PageCommand {
  const char* id;
  std::optional<CluPeek::NavAction> nav;
  bool copy = false;
  bool markdown = false;
};
constexpr PageCommand kPageCommands[] = {
    {"nav.back", CluPeek::NavAction::kBack},
    {"nav.forward", CluPeek::NavAction::kForward},
    {"nav.reload", CluPeek::NavAction::kReload},
    {"nav.hardReload", CluPeek::NavAction::kHardReload},
    {"nav.stop", CluPeek::NavAction::kStop},
    {"edit.copyUrl", std::nullopt, true, false},
    {"edit.copyUrlMarkdown", std::nullopt, true, true},
};

const PageCommand* PageCommandFor(const ui::Accelerator& accelerator) {
  for (const PageCommand& command : kPageCommands) {
    const CommandSpec* spec = FindCommand(command.id);
    // The page command's key as the user set it in Settings, Shortcuts.
    const std::optional<CommandAccelerator> key =
        spec ? KeysFor(*spec).primary : std::nullopt;
    if (key && ui::Accelerator(key->key, key->modifiers) == accelerator) {
      return &command;
    }
  }
  return nullptr;
}

bool IsPlainEsc(const input::NativeWebKeyboardEvent& event) {
  return event.windows_key_code == ui::VKEY_ESCAPE &&
         !(event.GetModifiers() & blink::WebInputEvent::kKeyModifiers);
}

bool IsRepeat(const input::NativeWebKeyboardEvent& event) {
  return (event.GetModifiers() & blink::WebInputEvent::kIsAutoRepeat) != 0;
}

std::string NewInstanceId() {
  return base::Uuid::GenerateRandomV4().AsLowercaseString();
}

gfx::Rect CenterOf(const gfx::Rect& rect) {
  return gfx::Rect(rect.CenterPoint(), gfx::Size(1, 1));
}

// The newest close Cmd+Shift+T would undo, 0 for none. Undoing it leaves an older one here.
int NewestClosedSeq(const CluModelService& model) {
  const auto& entries = model.closed_stack().entries();
  return entries.empty() ? 0 : entries.back().seq;
}

}  // namespace

CluPeek::CluPeek(CluWindowState& window) : window_(window) {
  // BrowserWidget tears down the window's features, the find bar among them,
  // before the BrowserView and this Peek go (browser_widget.cc).
  if (BrowserWindowInterface* browser = window_->browser()) {
    browser_did_close_subscription_ = browser->RegisterBrowserDidClose(
        base::BindRepeating(&CluPeek::OnBrowserDidClose,
                            base::Unretained(this)));
  }
}

void CluPeek::OnBrowserDidClose(BrowserWindowInterface* browser) {
  ReleasePage(/*window_closing=*/true);
}

CluPeek::~CluPeek() {
  attach_timer_.Stop();
  close_timer_.Stop();
  DismissHeldMediaRequests();
  if (page_) {
    ReleasePage(/*window_closing=*/true);
    Observe(nullptr);
    page_->SetDelegate(nullptr);
    if (CluPeekView* view = window_->shell().peek_view()) {
      view->SetPage(nullptr);
    }
  }
}

void CluPeek::Open(const std::string& source_row_id,
                   const GURL& url,
                   const content::Referrer& referrer) {
  if (!IsPeekableUrl(url)) {
    return;
  }
  // The Shift+click reached the page while the hover preview of the same link opened: that preview is the Peek.
  if (IsClickOnHoverPreview(source_row_id, url)) {
    Keep();
    return;
  }
  opened_url_ = url;
  // The Peek uses the container the link would open in as a tab. An open Peek of another container can't take the
  // page: storage is fixed when a page is made.
  const std::string container = window_->ContainerForLink(source_row_id, url);
  std::unique_ptr<content::WebContents> page;
  if (!page_ || ContainerOfPage(page_.get()) != container) {
    page = CreatePageInContainer(window_->profile(), container);
    CluChosenContainer::Set(page.get(), container);
  }
  content::WebContents* target = page ? page.get() : page_.get();
  // What the page being replaced asked for goes with it.
  DismissHeldMediaRequests();
  // The open Peek's page takes a new first navigation: one that turns into a
  // download closes the Peek, as for a new page.
  committed_ = false;
  want_summary_ = false;
  from_hover_ = false;
  summary_.reset();
  reader_.reset();
  content::NavigationController::LoadURLParams params(url);
  params.referrer = referrer;
  params.transition_type = ui::PAGE_TRANSITION_LINK;
  target->GetController().LoadURLWithParams(params);
  if (page) {
    if (page_) {
      base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(FROM_HERE,
                                                                 TakePage());
    }
    Show(source_row_id, std::move(page));
  } else {
    // A new Peek while one is open: the same page navigates and the card
    // replays from its origin.
    Show(source_row_id, nullptr);
  }
}

void CluPeek::ReloadIn(const std::string& container,
                       const content::NavigationController::LoadURLParams& load) {
  if (!page_) {
    return;
  }
  const bool attached = attached_;
  base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(FROM_HERE,
                                                             TakePage());
  page_ = CreatePageInContainer(window_->profile(), container);
  CluChosenContainer::Set(page_.get(), container);
  page_->SetDelegate(this);
  Observe(page_.get());
  ConfigurePage(page_.get());
  committed_ = false;
  page_takes_esc_ = false;
  blocked_popups_.clear();
  page_->GetController().LoadURLWithParams(load);
  if (CluPeekView* view = window_->shell().EnsurePeekView()) {
    view->SetPage(page_.get());
    view->SetCard(PageBounds());
    view->SetPageVisible(false);
  }
  if (attached) {
    Attach();
  } else {
    // TakePage() stopped the fallback of an opening card.
    attach_timer_.Start(
        FROM_HERE, base::Milliseconds(kPeekAttachFallbackMs),
        base::BindOnce(&CluPeek::Attach, weak_ptr_factory_.GetWeakPtr()));
  }
  window_->MarkDirty();
}

content::WebContents* CluPeek::Adopt(
    const std::string& source_row_id,
    const GURL& url,
    std::unique_ptr<content::WebContents> page) {
  if (!page) {
    return nullptr;
  }
  // A Shift+click on a target=_blank link reached the page while the hover preview of that link opened: the preview
  // is the Peek (no second load, no replay), and the page the click made goes now. WebContentsImpl::CreateNewWindow()
  // and ShowCreatedWindow() allow AddNewContents() to delete it; returning the preview's page instead would make
  // CreateNewWindow() load the link in it a second time.
  if (IsClickOnHoverPreview(source_row_id, url)) {
    Keep();
    page.reset();
    return nullptr;
  }
  opened_url_ = url;
  content::WebContents* raw = page.get();
  if (page_) {
    // One Peek per window: the new page replaces the open one.
    base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(FROM_HERE,
                                                               TakePage());
  }
  Show(source_row_id, std::move(page));
  return raw;
}

bool CluPeek::IsClickOnHoverPreview(const std::string& source_row_id,
                                    const GURL& url) const {
  return from_hover() && source_row_id == source_row_id_ &&
         (url == opened_url_ ||
          base::TimeTicks::Now() - hover_opened_at_ <=
              base::Milliseconds(kHoverPreviewRaceMs));
}

void CluPeek::Show(const std::string& source_row_id,
                   std::unique_ptr<content::WebContents> page) {
  close_timer_.Stop();
  closing_.reset();
  escape_.Reset();
  swallow_mouse_up_.reset();
  swallow_click_sequence_ = false;
  // A Shift+click opened this Peek before Shift had been held long enough for a hover preview: the preview must not
  // open 400 ms later over it, replay the card, and close it once the cursor moves.
  window_->StopHoverPreview();
  if (page) {
    page_ = std::move(page);
    page_->SetDelegate(this);
    Observe(page_.get());
    ConfigurePage(page_.get());
    committed_ = false;
    page_takes_esc_ = false;
    blocked_popups_.clear();
  }
  source_row_id_ = source_row_id;
  want_summary_ = false;
  from_hover_ = false;
  summary_.reset();
  reader_.reset();
  ++seq_;
  instance_id_ = NewInstanceId();
  attached_ = false;
  card_rect_ = PeekCardRect(window_->shell().layout().page_rect);
  origin_rect_ = CenterOf(card_rect_);
  follow_ = 0;

  CluShell& shell = window_->shell();
  CluPeekView* view = shell.EnsurePeekView();
  view->SetPage(page_.get());
  view->SetCard(PageBounds());
  view->SetPageVisible(false);
  shell.SetPeekShown(true);
  // The overlay plays the open animation from this state, then reports it done;
  // 250 ms at the latest.
  window_->MarkDirty();
  window_->Flush();
  attach_timer_.Start(
      FROM_HERE, base::Milliseconds(kPeekAttachFallbackMs),
      base::BindOnce(&CluPeek::Attach, weak_ptr_factory_.GetWeakPtr()));
}

void CluPeek::Attach() {
  attach_timer_.Stop();
  if (!page_ || attached_) {
    return;
  }
  attached_ = true;
  if (CluPeekView* view = window_->shell().peek_view()) {
    view->SetPageVisible(!reader_);
  }
  page_->Focus();
  window_->MarkDirty();
}

void CluPeek::AnimationDone(int seq) {
  if (closing_ && closing_->seq == seq) {
    FinishClose();
    return;
  }
  if (page_ && seq == seq_) {
    Attach();
  }
}

void CluPeek::Close() {
  if (!page_) {
    return;
  }
  // The overlay shrinks the card toward the origin, then reports it done; 250
  // ms at the latest.
  closing_ = Closing{.seq = ++seq_,
                     .origin_rect = origin_rect_,
                     .card_rect = card_rect_ + gfx::Vector2d(follow_, 0)};
  follow_ = 0;
  instance_id_ = NewInstanceId();
  // A preview the cursor left and a page that never came (a download) are nothing to bring back.
  if (CluModelService* model = window_->model();
      model && committed_ && !from_hover_) {
    last_closed_ = ClosedPeek{.source_row_id = source_row_id_,
                              .url = page_->GetLastCommittedURL(),
                              .closed_seq = NewestClosedSeq(*model)};
  }
  std::unique_ptr<content::WebContents> page = TakePage();
  window_->MarkDirty();
  window_->Flush();
  close_timer_.Start(
      FROM_HERE, base::Milliseconds(kPeekCloseFallbackMs),
      base::BindOnce(&CluPeek::FinishClose, weak_ptr_factory_.GetWeakPtr()));
  window_->FocusActivePage();
  // Destroyed after the view let go of it, and later: Close() runs from the
  // page's own delegate calls (a new tab from the Peek, Cmd+W through its
  // PreHandleKeyboardEvent), so the page must outlive them.
  base::SequencedTaskRunner::GetCurrentDefault()->DeleteSoon(FROM_HERE,
                                                             std::move(page));
}

void CluPeek::CloseNow() {
  if (!page_) {
    return;
  }
  Close();
  FinishClose();
}

void CluPeek::FinishClose() {
  close_timer_.Stop();
  closing_.reset();
  if (!page_) {
    window_->shell().SetPeekShown(false);
  }
  window_->MarkDirty();
}

void CluPeek::ConfigurePage(content::WebContents* page) {
  FindBarState::ConfigureWebContents(page);
  zoom::ZoomController::CreateForWebContents(page);
  if (!content_settings::PageSpecificContentSettings::GetDelegateForWebContents(
          page)) {
    content_settings::PageSpecificContentSettings::CreateForWebContents(
        page, std::make_unique<PageSpecificContentSettingsDelegate>(page));
  }
  permissions::PermissionRequestManager::CreateForWebContents(page);
  permissions::PermissionRecoverySuccessRateTracker::CreateForWebContents(page);
  // The prompt factory and the bubbles find the window of a page with no tab
  // here (permission_prompt_factory.cc GetBrowser()).
  webui::SetBrowserWindowInterface(page, window_->browser());
}

void CluPeek::ReleasePage(bool window_closing) {
  if (!page_) {
    return;
  }
  if (FindBarTracksPage()) {
    // The find bar observes the page's FindTabHelper: it must let go before the
    // page goes.
    FindBarController* find = FindBarController::From(window_->browser());
    if (window_closing) {
      find->ChangeWebContents(nullptr);
    } else {
      find->EndFindSession(find_in_page::SelectionAction::kKeep,
                           find_in_page::ResultAction::kKeep);
      find->ChangeWebContents(
          window_->browser()->GetTabStripModel()->GetActiveWebContents());
    }
  }
  // A tab sets its own context, and the two may not both be set
  // (webui_embedding_context.cc).
  webui::SetBrowserWindowInterface(page_.get(), nullptr);
}

bool CluPeek::FindBarTracksPage() {
  FindBarController* find =
      page_ ? FindBarController::From(window_->browser()) : nullptr;
  return find && find->HasFindBar() && find->web_contents() == page_.get();
}

bool CluPeek::FindBarOnPage() {
  // Esc hides the bar without detaching it; a hidden bar takes no commands.
  return FindBarTracksPage() &&
         FindBarController::From(window_->browser())
             ->find_bar()
             ->IsFindBarVisible();
}

void CluPeek::Find(bool find_next, bool forward) {
  FindBarController* find = FindBarController::From(window_->browser());
  if (!find || !page_) {
    return;
  }
  if (find->web_contents() != page_.get()) {
    find->ChangeWebContents(page_.get());
  }
  find->Show(find_next, forward);
}

void CluPeek::AskHeldMediaRequests() {
  std::vector<HeldMediaRequest> held;
  held.swap(held_media_requests_);
  for (HeldMediaRequest& media : held) {
    MediaCaptureDevicesDispatcher::GetInstance()->ProcessMediaAccessRequest(
        page_.get(), media.request, std::move(media.callback),
        /*extension=*/nullptr);
  }
}

void CluPeek::DismissHeldMediaRequests() {
  std::vector<HeldMediaRequest> held;
  held.swap(held_media_requests_);
  for (HeldMediaRequest& media : held) {
    std::move(media.callback)
        .Run(blink::mojom::StreamDevicesSet(),
             blink::mojom::MediaStreamRequestResult::PERMISSION_DISMISSED,
             std::unique_ptr<content::MediaStreamUI>());
  }
}

std::unique_ptr<content::WebContents> CluPeek::TakePage() {
  DismissHeldMediaRequests();
  attach_timer_.Stop();
  // A kept press's release belongs to the page that got the press.
  swallow_mouse_up_.reset();
  swallow_click_sequence_ = false;
  // The page leaves as the page, never as the Reader column.
  reader_.reset();
  ReleasePage(/*window_closing=*/false);
  attached_ = false;
  if (CluPeekView* view = window_->shell().peek_view()) {
    view->SetPage(nullptr);
  }
  Observe(nullptr);
  if (page_) {
    page_->SetDelegate(nullptr);
  }
  return std::move(page_);
}

void CluPeek::PostClose() {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&CluPeek::Close, weak_ptr_factory_.GetWeakPtr()));
}

std::optional<std::string> CluPeek::Expand() {
  if (!page_) {
    return std::nullopt;
  }
  // Peeking from a Today row puts the new tab right after it; from a pinned row
  // or a favorite, at the top of Today.
  std::optional<std::string> after;
  if (CluModelService* model = window_->model()) {
    const TabNode* source = model->tree().Get(source_row_id_);
    if (source && source->section == Section::kToday) {
      after = source_row_id_;
    }
  }
  // Open as tab is the user's choice to keep the page, as the click on a preview is.
  AskHeldMediaRequests();
  std::unique_ptr<content::WebContents> page = TakePage();
  std::optional<std::string> row =
      window_->multitask().AdoptContentsAsRow(std::move(page), after);
  closing_.reset();
  window_->shell().SetPeekShown(false);
  window_->MarkDirty();
  return row;
}

bool CluPeek::ExpandInSource() {
  if (!page_) {
    return false;
  }
  tabs::TabInterface* source = window_->FindTab(source_row_id_);
  const GURL url = page_->GetLastCommittedURL();
  if (!source || !IsPeekableUrl(url)) {
    return Expand().has_value();
  }
  Close();
  last_closed_.reset();
  content::NavigationController::LoadURLParams params(url);
  params.transition_type = ui::PAGE_TRANSITION_LINK;
  // From the browser, so a pinned source loads it rather than peeking at it again (CluPeekThrottle).
  source->GetContents()->GetController().LoadURLWithParams(params);
  return true;
}

bool CluPeek::Reopen() {
  CluModelService* model = window_->model();
  if (!last_closed_ || page_ || !model ||
      NewestClosedSeq(*model) > last_closed_->closed_seq) {
    return false;
  }
  const ClosedPeek last = *std::exchange(last_closed_, std::nullopt);
  const TabNode* source = model->tree().Get(last.source_row_id);
  if (!source || !source->is_tab() ||
      (window_->ActiveRowId() != last.source_row_id &&
       !window_->ActivateRow(last.source_row_id))) {
    return false;
  }
  Open(last.source_row_id, last.url, content::Referrer());
  return true;
}

bool CluPeek::ToSplit() {
  if (!page_) {
    return false;
  }
  const std::string source = source_row_id_;
  CluModelService* model = window_->model();
  const TabNode* node = model ? model->tree().Get(source) : nullptr;
  const SplitRow* in = node ? model->SplitOf(source) : nullptr;
  const PeekSplitCheck check =
      CheckPeekSplit(node != nullptr, node && node->section == Section::kFavorite,
                     in ? in->tab_ids.size() : 0);
  // The Peek stays when the row under it takes no pane.
  if (check == PeekSplitCheck::kNoRow) {
    return false;
  }
  if (check == PeekSplitCheck::kFavorite || check == PeekSplitCheck::kFull) {
    window_->ShowToast(
        check == PeekSplitCheck::kFull ? kSplitFullToast : kFavoriteSplitToast,
        std::nullopt, base::Seconds(3));
    return false;
  }
  const std::optional<std::string> row = Expand();
  if (!row) {
    return false;
  }
  if (check == PeekSplitCheck::kJoin) {
    // The page becomes the pane right of the one that opened it.
    return window_->multitask()
        .DropTab(*row, source, SplitEdge::kRight)
        .has_value();
  }
  return window_->multitask()
      .CreateSplit({source, *row}, SplitDir::kRow, *row)
      .has_value();
}

bool CluPeek::Nav(NavAction action) {
  if (!page_) {
    return false;
  }
  content::NavigationController& controller = page_->GetController();
  switch (action) {
    case NavAction::kBack:
      if (controller.CanGoBack()) {
        controller.GoBack();
      }
      break;
    case NavAction::kForward:
      if (controller.CanGoForward()) {
        controller.GoForward();
      }
      break;
    case NavAction::kReload:
      controller.Reload(content::ReloadType::NORMAL, /*check_for_repost=*/true);
      break;
    case NavAction::kHardReload:
      controller.Reload(content::ReloadType::BYPASSING_CACHE,
                        /*check_for_repost=*/true);
      break;
    case NavAction::kStop:
      page_->Stop();
      break;
  }
  return true;
}

void CluPeek::Follow(int x) {
  x = std::clamp(x, 0, card_rect_.width());
  if (!page_ || x == follow_) {
    return;
  }
  follow_ = x;
  if (CluPeekView* view = window_->shell().peek_view()) {
    view->SetCard(PageBounds());
  }
}

void CluPeek::CopyUrl(bool markdown) {
  const std::optional<std::string> url =
      page_ ? ShareableUrl(page_->GetLastCommittedURL()) : std::nullopt;
  if (!url) {
    window_->ShowToast("No URL to copy", std::nullopt, kCopyToast);
    return;
  }
  const std::string text =
      markdown ? MarkdownLink(page_->GetTitle(), *url) : *url;
  {
    ui::ScopedClipboardWriter writer(ui::ClipboardBuffer::kCopyPaste);
    writer.WriteText(base::UTF8ToUTF16(text));
  }
  window_->ShowToast(markdown ? "Copied link as Markdown" : "Copied Current URL",
                     std::nullopt, kCopyToast);
}

bool CluPeek::HasFocus() {
  if (!page_ || !attached_) {
    return false;
  }
  // The views focus follows the page's (WebView::OnWebContentsFocused), and
  // stays while the menu bar is open.
  CluPeekView* peek_view = window_->shell().peek_view();
  if (peek_view && peek_view->page_view()->HasFocus()) {
    return true;
  }
  content::RenderWidgetHostView* view = page_->GetRenderWidgetHostView();
  return view && view->HasFocus();
}

bool CluPeek::TakesPageCommands() {
  return page_ && attached_ && (HasFocus() || FindBarOnPage());
}

std::optional<bool> CluPeek::RunPageCommand(std::string_view id, bool run) {
  if (!TakesPageCommands()) {
    return std::nullopt;
  }
  static constexpr std::pair<std::string_view, NavAction> kNav[] = {
      {"nav.back", NavAction::kBack},
      {"nav.forward", NavAction::kForward},
      {"nav.reload", NavAction::kReload},
      {"nav.hardReload", NavAction::kHardReload},
      {"nav.stop", NavAction::kStop}};
  for (const auto& [name, action] : kNav) {
    if (id != name) {
      continue;
    }
    if (run) {
      return Nav(action);
    }
    content::NavigationController& controller = page_->GetController();
    switch (action) {
      case NavAction::kBack:
        return controller.CanGoBack();
      case NavAction::kForward:
        return controller.CanGoForward();
      case NavAction::kStop:
        return page_->IsLoading();
      case NavAction::kReload:
      case NavAction::kHardReload:
        return true;
    }
  }
  if (id == "edit.copyUrl" || id == "edit.copyUrlMarkdown") {
    if (run) {
      CopyUrl(id == "edit.copyUrlMarkdown");
    }
    return true;
  }
  if (id == "find.open" || id == "find.next" || id == "find.prev") {
    if (run) {
      Find(/*find_next=*/id != "find.open", /*forward=*/id != "find.prev");
    }
    return true;
  }
  static constexpr std::pair<std::string_view, content::PageZoom> kZoom[] = {
      {"zoom.in", content::PAGE_ZOOM_IN},
      {"zoom.out", content::PAGE_ZOOM_OUT},
      {"zoom.reset", content::PAGE_ZOOM_RESET}};
  for (const auto& [name, zoom] : kZoom) {
    if (id != name) {
      continue;
    }
    if (run) {
      zoom::PageZoom::Zoom(page_.get(), zoom);
      return true;
    }
    switch (zoom) {
      case content::PAGE_ZOOM_IN:
        return chrome::CanZoomIn(page_.get());
      case content::PAGE_ZOOM_OUT:
        return chrome::CanZoomOut(page_.get());
      case content::PAGE_ZOOM_RESET:
        return chrome::CanResetZoom(page_.get());
    }
  }
  return std::nullopt;
}

void CluPeek::Relayout() {
  if (!page_) {
    return;
  }
  const gfx::Rect card = PeekCardRect(window_->shell().layout().page_rect);
  if (card == card_rect_) {
    return;
  }
  card_rect_ = card;
  if (CluPeekView* view = window_->shell().peek_view()) {
    view->SetCard(PageBounds());
  }
  window_->MarkDirty();
}

std::optional<PeekSnapshot> CluPeek::Snapshot() {
  if (!page_) {
    return std::nullopt;
  }
  PeekSnapshot peek;
  peek.seq = seq_;
  const GURL& url = page_->GetVisibleURL();
  peek.url = StateUrl(url);
  peek.host = PeekDisplayHost(url);
  peek.title = page_->GetTitle();
  // As a live row's icon: the URL carries a hash of the icon Chromium shows, so the frame asks again once it arrives.
  content::NavigationEntry* entry = page_->GetController().GetLastCommittedEntry();
  peek.favicon = entry && entry->GetFavicon().valid
                     ? FaviconUrlFor(url, base::NumberToString(base::PersistentHash(
                                              entry->GetFavicon().url.spec())))
                     : FaviconUrlFor(url);
  peek.can_go_back = page_->GetController().CanGoBack();
  peek.can_go_forward = page_->GetController().CanGoForward();
  peek.loading = page_->IsLoading();
  peek.origin_rect = origin_rect_;
  peek.card_rect = card_rect_;
  peek.summary = summary_;
  peek.reader = reader_;
  for (const BlockedPopup& popup : blocked_popups_) {
    peek.blocked_popups.push_back(
        {.id = popup.id, .url = popup.url.possibly_invalid_spec()});
  }
  return peek;
}

std::optional<OverlaySurfaceSnapshot> CluPeek::Surface() {
  if (!page_ && !closing_) {
    return std::nullopt;
  }
  OverlaySurfaceSnapshot surface;
  surface.instance_id = instance_id_;
  surface.surface = "peek";
  surface.layer = "under-peek";
  surface.modality = "passive";
  surface.focus = false;
  if (closing_) {
    // PeekClosingFrame in src/shared/multitask.ts; Chromium hands over no
    // capture, so the frame shrinks empty.
    surface.props.Set(
        "closing",
        base::DictValue()
            .Set("seq", closing_->seq)
            .Set("originRect",
                 base::DictValue()
                     .Set("x", closing_->origin_rect.x())
                     .Set("y", closing_->origin_rect.y())
                     .Set("width", closing_->origin_rect.width())
                     .Set("height", closing_->origin_rect.height()))
            .Set("cardRect", base::DictValue()
                                 .Set("x", closing_->card_rect.x())
                                 .Set("y", closing_->card_rect.y())
                                 .Set("width", closing_->card_rect.width())
                                 .Set("height", closing_->card_rect.height()))
            .Set("image", base::Value())
            .Set("shrinking", true));
  }
  return surface;
}

content::WebContents* CluPeek::OpenURLFromTab(
    content::WebContents* source,
    const content::OpenURLParams& params,
    base::OnceCallback<void(content::NavigationHandle&)>
        navigation_handle_callback) {
  if (params.disposition == WindowOpenDisposition::kCurrentTab) {
    // Navigating inside a Peek stays inside it.
    base::WeakPtr<content::NavigationHandle> handle =
        source->GetController().LoadURLWithParams(
            content::NavigationController::LoadURLParams(params));
    if (handle && navigation_handle_callback) {
      std::move(navigation_handle_callback).Run(*handle);
    }
    return source;
  }
  if (!PeekMayOpenWindow(from_hover(), params.is_renderer_initiated)) {
    return nullptr;
  }
  if (params.is_renderer_initiated &&
      BlockPopup(params.url, blink::mojom::WindowFeatures(), /*sized=*/false,
                 params.user_gesture)) {
    return nullptr;
  }
  // Any other disposition opens a normal Today tab and closes the Peek.
  if (IsWebUrl(params.url)) {
    std::ignore = window_->CreateRow(params.url, std::nullopt,
                                     /*activate=*/true);
  }
  PostClose();
  return nullptr;
}

content::WebContents* CluPeek::AddNewContents(
    content::WebContents* source,
    std::unique_ptr<content::WebContents> new_contents,
    const GURL& target_url,
    WindowOpenDisposition disposition,
    const blink::mojom::WindowFeatures& window_features,
    bool user_gesture,
    bool* was_blocked) {
  // The new page goes here, and the preview stays as it was.
  if (!PeekMayOpenWindow(from_hover(), /*renderer_initiated=*/true)) {
    if (was_blocked) {
      *was_blocked = true;
    }
    return nullptr;
  }
  // A sign-in popup stays a popup window, and the Peek stays for it to answer to (window.opener).
  const bool sized = window_features.has_width || window_features.has_height ||
                     window_features.is_popup;
  // Chromium's popup blocker lets every window of a page without a tab through (PopupBlockerTabHelper needs one).
  if (BlockPopup(target_url, window_features,
                 disposition == WindowOpenDisposition::kNewPopup && sized,
                 user_gesture)) {
    if (was_blocked) {
      *was_blocked = true;
    }
    return nullptr;
  }
  if (PeekKeepsForPopup(disposition == WindowOpenDisposition::kNewPopup
                            ? PeekDisposition::kNewPopup
                            : PeekDisposition::kOther,
                        sized)) {
    return chrome::AddWebContents(window_->browser(), source,
                                  std::move(new_contents), target_url,
                                  disposition, window_features,
                                  NavigateParams::WindowAction::kShowWindow,
                                  user_gesture);
  }
  // Any other window.open from inside the Peek opens a normal Today tab and closes the
  // Peek.
  // When no row takes it, AdoptContentsAsRow has already freed the contents,
  // so Chromium must not get the pointer back.
  content::WebContents* raw = new_contents.get();
  const bool adopted = window_->multitask()
                           .AdoptContentsAsRow(std::move(new_contents),
                                               std::nullopt)
                           .has_value();
  PostClose();
  return adopted ? raw : nullptr;
}

bool CluPeek::BlockPopup(const GURL& url,
                         const blink::mojom::WindowFeatures& features,
                         bool sized,
                         bool user_gesture) {
  const GURL& opener = page_->GetLastCommittedURL();
  HostContentSettingsMap* map =
      HostContentSettingsMapFactory::GetForProfile(window_->profile());
  const bool allowed =
      map && map->GetContentSetting(opener, opener,
                                    ContentSettingsType::POPUPS) ==
                 CONTENT_SETTING_ALLOW;
  if (!PeekBlocksPopup(/*renderer_initiated=*/true, user_gesture, allowed)) {
    return false;
  }
  // Only what can open again is listed, and never more than Chromium lists for a tab.
  if (IsWebUrl(url) && blocked_popups_.size() < kMaxBlockedPopups) {
    blocked_popups_.push_back({.id = next_popup_id_++,
                               .url = url,
                               .features = features,
                               .sized = sized});
    window_->MarkDirty();
  }
  return true;
}

bool CluPeek::ShowBlockedPopups(std::optional<int> popup_id) {
  if (!page_) {
    return false;
  }
  std::vector<BlockedPopup> open;
  std::erase_if(blocked_popups_, [&](const BlockedPopup& popup) {
    if (popup_id && popup.id != *popup_id) {
      return false;
    }
    open.push_back(popup);
    return true;
  });
  if (open.empty()) {
    return false;
  }
  const base::WeakPtr<CluPeek> self = weak_ptr_factory_.GetWeakPtr();
  bool tab = false;
  for (const BlockedPopup& popup : open) {
    if (!self || !page_) {
      return true;
    }
    if (!popup.sized) {
      std::ignore = window_->CreateRow(popup.url, std::nullopt,
                                       /*activate=*/true);
      tab = true;
      continue;
    }
    // In the page's own storage partition, which its site instance names.
    NavigateParams params(window_->browser(), popup.url,
                          ui::PAGE_TRANSITION_LINK);
    params.disposition = WindowOpenDisposition::kNewPopup;
    params.window_features = popup.features;
    params.window_action = NavigateParams::WindowAction::kShowWindow;
    params.source_site_instance = page_->GetSiteInstance();
    params.initiator_origin =
        page_->GetPrimaryMainFrame()->GetLastCommittedOrigin();
    params.user_gesture = true;
    Navigate(&params);
  }
  if (self) {
    window_->MarkDirty();
    // A new tab closes the Peek, as a link that opens one does.
    if (tab) {
      PostClose();
    }
  }
  return true;
}

void CluPeek::RequestMediaAccessPermission(
    content::WebContents* web_contents,
    const content::MediaStreamRequest& request,
    content::MediaResponseCallback callback) {
  if (MediaRequestInPeek(from_hover()) == PeekMediaRequest::kHoldUntilKept) {
    held_media_requests_.push_back({request, std::move(callback)});
    return;
  }
  // A Peek shows http and https pages only, so no extension is ever the asker.
  MediaCaptureDevicesDispatcher::GetInstance()->ProcessMediaAccessRequest(
      web_contents, request, std::move(callback), /*extension=*/nullptr);
}

bool CluPeek::CheckMediaAccessPermission(
    content::RenderFrameHost* render_frame_host,
    const url::Origin& security_origin,
    blink::mojom::MediaStreamType type) {
  return MediaCaptureDevicesDispatcher::GetInstance()
      ->CheckMediaAccessPermission(render_frame_host, security_origin, type);
}

void CluPeek::CloseContents(content::WebContents* source) {
  // window.close() in the Peek page.
  PostClose();
}

content::KeyboardEventProcessingResult CluPeek::PreHandleKeyboardEvent(
    content::WebContents* source,
    const input::NativeWebKeyboardEvent& event) {
  if (event.GetType() == blink::WebInputEvent::Type::kRawKeyDown) {
    // The page gets Esc first; HandleKeyboardEvent() closes the Peek on one it leaves alone. A quick second Esc
    // closes it here.
    if (IsPlainEsc(event)) {
      if (escape_.Pressed(base::TimeTicks::Now(), IsRepeat(event),
                          page_takes_esc_)) {
        PostClose();
        return content::KeyboardEventProcessingResult::HANDLED;
      }
      return content::KeyboardEventProcessingResult::NOT_HANDLED;
    }
    // Page commands act on the Peek page, not on the tab under it:
    // the main menu would resolve them to the active tab.
    if (RunPageCommand(event)) {
      return content::KeyboardEventProcessingResult::HANDLED;
    }
  }
  return window_->shell().PreHandleKeyboardEvent(source, event);
}

bool CluPeek::RunPageCommand(const input::NativeWebKeyboardEvent& event) {
  const PageCommand* command =
      PageCommandFor(ui::GetAcceleratorFromNativeWebKeyboardEvent(event));
  if (!command) {
    return false;
  }
  // Back, Forward and Reload leave Reader when the page commits (DidFinishNavigation).
  if (command->nav) {
    Nav(*command->nav);
  } else {
    CopyUrl(command->markdown);
  }
  return true;
}

bool CluPeek::HandleReaderKey(const input::NativeWebKeyboardEvent& event) {
  return reader_ && page_ &&
         event.GetType() == blink::WebInputEvent::Type::kRawKeyDown &&
         RunPageCommand(event);
}

bool CluPeek::HandleKeyboardEvent(content::WebContents* source,
                                  const input::NativeWebKeyboardEvent& event) {
  if (event.GetType() == blink::WebInputEvent::Type::kRawKeyDown &&
      IsPlainEsc(event)) {
    if (escape_.LeftByPage(IsRepeat(event))) {
      PostClose();
    }
    return true;
  }
  return window_->shell().HandleKeyboardEvent(source, event);
}

void CluPeek::DidChangeCloseSignalInterceptStatus() {
  page_takes_esc_ = !page_takes_esc_;
}

bool CluPeek::PreHandleMouseEvent(content::WebContents* source,
                                  const blink::WebMouseEvent& event) {
  return PreHandlePress(PressOn::kPage, event);
}

bool CluPeek::PreHandlePress(PressOn on, const blink::WebMouseEvent& event) {
  if (event.GetType() == blink::WebInputEvent::Type::kMouseUp &&
      swallow_mouse_up_ == on) {
    swallow_mouse_up_.reset();
    return true;
  }
  if (event.GetType() != blink::WebInputEvent::Type::kMouseDown) {
    return false;
  }
  // A new press: a kept press whose release went elsewhere no longer holds this one's.
  swallow_mouse_up_.reset();
  // The second press of the double-click (or quick second click) that kept the preview: the scrim would close the
  // Peek on it, the page would take it as a Shift+click.
  if (swallow_click_sequence_ && event.click_count > 1) {
    swallow_mouse_up_ = on;
    return true;
  }
  swallow_click_sequence_ = false;
  CluPeekView* view = window_->shell().peek_view();
  // Only Close Peek: the rail's other buttons are still invisible for their first 108 ms.
  const bool on_close =
      on == PressOn::kChrome && view &&
      PeekCloseButtonRect(card_rect_, view->width())
          .Contains(gfx::ToFlooredPoint(event.PositionInWidget()));
  const int keys = event.GetModifiers() & blink::WebInputEvent::kKeyModifiers;
  if (!window_->KeepHoverPreview(
          event.button == blink::WebMouseEvent::Button::kLeft,
          (keys & blink::WebInputEvent::kShiftKey) != 0,
          (keys & ~blink::WebInputEvent::kShiftKey) != 0,
          gfx::ToFlooredPoint(event.PositionInScreen()), on_close)) {
    // AppKit focused the overlay for this press: one on the card (the bar, the summary strip) leaves the keys with the
    // Peek page, so Cmd+R and Esc still act on it. The bar's buttons work without focus. Reader keeps the keys.
    if (on == PressOn::kChrome && attached_ && !reader_ &&
        card_rect_.Contains(gfx::ToFlooredPoint(event.PositionInWidget()))) {
      base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
          FROM_HERE, base::BindOnce(&CluPeek::FocusKeptPage,
                                    weak_ptr_factory_.GetWeakPtr(), seq_));
    }
    return false;
  }
  swallow_mouse_up_ = on;
  if (on == PressOn::kChrome && attached_) {
    // AppKit made the overlay the first responder before this press reached it; the kept Peek's page takes the keys
    // back once that is done, so Cmd+R, Cmd+[ and scrolling act on the Peek.
    base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
        FROM_HERE, base::BindOnce(&CluPeek::FocusKeptPage,
                                  weak_ptr_factory_.GetWeakPtr(), seq_));
  }
  return true;
}

void CluPeek::FocusKeptPage(int seq) {
  CluPeekView* view = window_->shell().peek_view();
  if (seq == seq_ && page_ && attached_ && view) {
    // The views focus too (as WebView::OnFocus does for a click on the page), so HasFocus() and TakesPageCommands()
    // hold.
    view->page_view()->RequestFocus();
  }
}

void CluPeek::DidFinishNavigation(content::NavigationHandle* handle) {
  if (!handle->IsInPrimaryMainFrame()) {
    return;
  }
  // A first navigation that turns into a download closes the Peek; the download
  // bubble handles the file.
  if (handle->IsDownload() && !committed_) {
    PostClose();
    return;
  }
  if (handle->HasCommitted()) {
    committed_ = true;
    // A link followed in the Peek (or Back) shows that page, not the last article.
    if (!handle->IsSameDocument()) {
      HideReader();
      blocked_popups_.clear();
    }
  }
  window_->MarkDirty();
}

void CluPeek::TitleWasSet(content::NavigationEntry* entry) {
  window_->MarkDirty();
}

void CluPeek::DidStartLoading() {
  window_->MarkDirty();
}

void CluPeek::DidStopLoading() {
  window_->MarkDirty();
}

gfx::Rect CluPeek::PageBounds() const {
  gfx::Rect page = card_rect_ + gfx::Vector2d(follow_, 0);
  page.Inset(gfx::Insets::TLBR(kBarHeight, 0, 0, 0));
  if (summary_) {
    page.Inset(gfx::Insets::TLBR(std::min(kSummaryStrip, page.height() / 2), 0,
                                 0, 0));
  }
  return page;
}

void CluPeek::Summarize() {
  want_summary_ = page_ != nullptr;
  from_hover_ = want_summary_;
  hover_opened_at_ = base::TimeTicks::Now();
}

void CluPeek::Keep() {
  from_hover_ = false;
  swallow_click_sequence_ = true;
  // A preview kept before its summary came stays as a Shift+click before the preview delay opens it: no strip later,
  // and no page moving 76 px down under the cursor. A summary already shown stays.
  want_summary_ = false;
  ++summary_token_;
  window_->StopHoverPreview();
  AskHeldMediaRequests();
}

void CluPeek::DocumentOnLoadCompletedInPrimaryMainFrame() {
  if (!want_summary_ || !page_) {
    return;
  }
  want_summary_ = false;
  // The page's own text, read in an isolated world so the page's scripts cannot see or change the call.
  page_->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
      u"(document.body ? document.body.innerText : '').slice(0, 6000)",
      base::BindOnce(&CluPeek::OnPageText, weak_ptr_factory_.GetWeakPtr(),
                     seq_, summary_token_),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void CluPeek::OnPageText(int seq, int token, base::Value text) {
  if (seq != seq_ || token != summary_token_ || !page_ || !text.is_string() ||
      base::TrimWhitespaceASCII(text.GetString(), base::TRIM_ALL).empty()) {
    return;
  }
  AskOnDeviceModel({"summary", base::UTF16ToUTF8(page_->GetTitle()),
                    page_->GetVisibleURL().spec(), text.GetString()},
                   base::BindOnce(&CluPeek::OnSummary,
                                  weak_ptr_factory_.GetWeakPtr(), seq, token));
}

base::OnceCallback<void(std::optional<std::string>)>
CluPeek::SummaryReplyForTesting() {
  return base::BindOnce(&CluPeek::OnSummary, weak_ptr_factory_.GetWeakPtr(),
                        seq_, summary_token_);
}

void CluPeek::OnSummary(int seq,
                        int token,
                        std::optional<std::string> answer) {
  if (seq != seq_ || token != summary_token_ || !page_ || !answer) {
    return;
  }
  std::string summary = std::move(*answer);
  base::TruncateUTF8ToByteSize(summary, 600, &summary);
  summary_ = std::move(summary);
  // The page moves down under the summary strip the overlay draws at the card's top.
  if (CluPeekView* view = window_->shell().peek_view()) {
    view->SetCard(PageBounds());
  }
  window_->MarkDirty();
}

void CluPeek::ShowReader() {
  if (!page_ || reader_) {
    return;
  }
  // The article, read in an isolated world so the page's scripts cannot see or change the call.
  page_->GetPrimaryMainFrame()->ExecuteJavaScriptInIsolatedWorld(
      PeekReaderScript(),
      base::BindOnce(&CluPeek::OnReaderText, weak_ptr_factory_.GetWeakPtr(),
                     seq_),
      ISOLATED_WORLD_ID_CHROME_INTERNAL);
}

void CluPeek::OnReaderText(int seq, base::Value value) {
  if (seq != seq_ || !page_ || reader_) {
    return;
  }
  std::optional<PeekReader> reader =
      ParsePeekReader(value, base::UTF16ToUTF8(page_->GetTitle()));
  if (!reader) {
    window_->ShowToast(kReaderUnavailableToast, std::nullopt,
                       base::Seconds(3));
    return;
  }
  reader_ = std::move(reader);
  // The overlay holds the keys from here; the Peek's page commands still act on the Peek page.
  window_->shell().SetUnderPeekKeyHandler(base::BindRepeating(
      [](base::WeakPtr<CluPeek> peek,
         const input::NativeWebKeyboardEvent& event) {
        return peek && peek->HandleReaderKey(event);
      },
      weak_ptr_factory_.GetWeakPtr()));
  // The page hides; the under-peek overlay under it draws the column and takes the keys (Escape, scrolling).
  if (CluPeekView* view = window_->shell().peek_view()) {
    view->SetPageVisible(false);
    if (content::WebContents* under = view->under_contents()) {
      under->Focus();
    }
  }
  window_->MarkDirty();
}

void CluPeek::HideReader() {
  if (!reader_) {
    return;
  }
  reader_.reset();
  window_->shell().SetUnderPeekKeyHandler({});
  if (CluPeekView* view = window_->shell().peek_view()) {
    view->SetPageVisible(attached_);
  }
  if (page_ && attached_) {
    page_->Focus();
  }
  window_->MarkDirty();
}

void CluPeek::PrimaryMainFrameRenderProcessGone(
    base::TerminationStatus status) {
  PostClose();
}

}  // namespace clu
