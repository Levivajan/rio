// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_window_reading.h"

#include <string>

#include "base/functional/bind.h"
#include "base/time/time.h"
#include "chrome/browser/ui/browser_window/public/browser_window_interface.h"
#include "clu/browser/reading/clu_reading_hooks.h"
#include "clu/browser/reading/clu_reading_page.h"
#include "clu/browser/reading/clu_reading_rules.h"
#include "clu/browser/ui/views/frame/clu_layout.h"
#include "clu/browser/ui/views/frame/clu_shell.h"
#include "clu/browser/ui/webui/clu_state_builder.h"
#include "clu/browser/ui/webui/clu_window_site.h"
#include "clu/browser/ui/webui/clu_window_state.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"
#include "ui/views/controls/webview/webview.h"
#include "ui/views/view.h"

namespace clu {

namespace {

// Surface names of src/renderer/overlay/reading/surfaces.ts.
constexpr char kReaderLookSurface[] = "reader-look";
constexpr char kTranslateSurface[] = "translate";
constexpr base::TimeDelta kReadingToast = base::Milliseconds(2500);

// readingButtons.css: 26 x 26 buttons 28 apart, 6 from the pill's end, the pill 7 from the sidebar's edge.
constexpr int kButton = 26;
constexpr int kButtonStep = 28;
constexpr int kPillEnd = 13;
constexpr int kButtonTop = 51;

// The Clu window whose tab `contents` is, or null (a popup, DevTools, a Peek).
CluWindowState* WindowOf(content::WebContents* contents) {
  tabs::TabInterface* tab =
      contents ? tabs::TabInterface::MaybeGetFromContents(contents) : nullptr;
  BrowserWindowInterface* browser =
      tab ? tab->GetBrowserWindowInterface() : nullptr;
  return browser ? CluWindowState::Get(browser->GetUnownedUserDataHost())
                 : nullptr;
}

// Its page when it is one Reader and translation act on.
CluReadingPage* WebPageOf(content::WebContents* contents) {
  return IsReadableUrl(contents->GetLastCommittedURL())
             ? CluReadingPage::GetOrCreate(contents)
             : nullptr;
}

}  // namespace

CluWindowReading::CluWindowReading(CluWindowState& window) : window_(window) {
  subscriptions_.push_back(CluReadingPage::AddChangedCallback(
      base::BindRepeating(&CluWindowReading::OnPageChanged,
                          weak_ptr_factory_.GetWeakPtr())));
  subscriptions_.push_back(CluReadingPage::AddLookCallback(
      base::BindRepeating(&CluWindowReading::OnLookAsked,
                          weak_ptr_factory_.GetWeakPtr())));
}

CluWindowReading::~CluWindowReading() = default;

void CluWindowReading::Fill(WindowSnapshot& s) {
  for (TabSnapshot& tab : s.tabs) {
    if (!tab.live) {
      continue;
    }
    // Made here, the first time a window shows a tab: every page of every window passes through its snapshot.
    if (CluReadingPage* page = CluReadingPage::GetOrCreate(
            window_->site().ContentsFor(tab.id))) {
      tab.site.reading = page->snapshot();
    }
  }
}

CluReadingPage* CluWindowReading::PageOf(const std::string& tab_id) {
  return CluReadingPage::GetOrCreate(window_->site().ContentsFor(tab_id));
}

CluReadingPage* CluWindowReading::ActivePage() {
  tabs::TabInterface* tab = window_->ActiveTab();
  return tab ? CluReadingPage::GetOrCreate(tab->GetContents()) : nullptr;
}

std::optional<bool> CluWindowReading::DispatchCommand(std::string_view id,
                                                      bool run) {
  const bool toggle = id == "reader.toggle";
  const bool look = id == "reader.look";
  const bool translate = id == "translate.page";
  const bool original = id == "translate.original";
  if (!toggle && !look && !translate && !original) {
    return std::nullopt;
  }
  CluReadingPage* page = ActivePage();
  if (!page || !IsReadableUrl(page->web_contents()->GetLastCommittedURL())) {
    return false;
  }
  if (original) {
    const std::optional<TranslationSnapshot>& shown =
        page->snapshot().translation;
    if (!shown || (shown->status != TranslationStatus::kTranslating &&
                   shown->status != TranslationStatus::kTranslated)) {
      return false;
    }
  }
  if (!run) {
    return true;
  }
  if (toggle) {
    ToggleReader(*page);
  } else if (look) {
    OpenLook(ButtonRect(/*translate=*/false));
  } else if (original) {
    page->ShowOriginal();
  } else if (!page->snapshot().translation) {
    window_->ShowToast("This page can’t be translated", std::nullopt,
                       kReadingToast);
  } else {
    OpenTranslate(ButtonRect(/*translate=*/true));
  }
  return true;
}

void CluWindowReading::ToggleReader(CluReadingPage& page) {
  page.ToggleReader(base::BindOnce(
      [](base::WeakPtr<CluWindowReading> self) {
        if (self) {
          self->window_->ShowToast("Reader found no article on this page",
                                   std::nullopt, kReadingToast);
        }
      },
      weak_ptr_factory_.GetWeakPtr()));
}

void CluWindowReading::OpenLook(const gfx::Rect& anchor) {
  window_->site().OpenPopover(kReaderLookSurface, anchor);
}

void CluWindowReading::OpenTranslate(const gfx::Rect& anchor) {
  if (CluReadingPage* page = ActivePage()) {
    page->Recheck();
  }
  window_->site().OpenPopover(kTranslateSurface, anchor);
}

gfx::Rect CluWindowReading::ButtonRect(bool translate) {
  CluShell& shell = window_->shell();
  const gfx::Rect sidebar = shell.layout().sidebar_rect;
  const gfx::Rect page = shell.layout().page_rect;
  const ChromeState& chrome = shell.chrome_state();
  if (shell.is_mini() || chrome.sidebar_hidden || chrome.focus_mode ||
      chrome.toolbar || sidebar.IsEmpty()) {
    // The toolbar and the Mini window hold the buttons above the card's right end; with neither, the panel hangs from
    // the card's corner.
    return gfx::Rect(page.right() - kPillEnd - kButton, page.y() - kButton,
                     kButton, kButton);
  }
  const CluReadingPage* shown = ActivePage();
  const bool has_translate =
      shown && shown->snapshot().translation &&
      shown->snapshot().translation->status != TranslationStatus::kNone;
  const int left = !translate && has_translate ? kButtonStep : 0;
  return gfx::Rect(sidebar.right() - kPillEnd - kButton - left,
                   sidebar.y() + kButtonTop, kButton, kButton);
}

void CluWindowReading::OnPageChanged(content::WebContents* contents) {
  window_->MarkDirty();
}

void CluWindowReading::OnLookAsked(content::WebContents* contents,
                                   const gfx::Rect& at) {
  tabs::TabInterface* tab = window_->ActiveTab();
  if (!tab || tab->GetContents() != contents) {
    return;
  }
  const gfx::Rect page = views::View::ConvertRectFromScreen(
      window_->shell().frame_view(), contents->GetContainerBounds());
  gfx::Rect anchor = at + page.OffsetFromOrigin();
  // Whatever the page says, the panel hangs from inside it.
  anchor.AdjustToFit(page);
  OpenLook(anchor);
}

// The context menu (clu_reading_hooks.h) ------------------------------------------------------------------------------

std::optional<std::u16string> ReaderMenuTitle(content::WebContents* contents) {
  if (!WindowOf(contents)) {
    return std::nullopt;
  }
  CluReadingPage* page = WebPageOf(contents);
  if (!page) {
    return std::u16string();
  }
  return page->snapshot().reader_on ? u"Close Reader" : u"Show Reader";
}

bool ToggleReader(content::WebContents* contents) {
  CluWindowState* window = WindowOf(contents);
  CluReadingPage* page = window ? WebPageOf(contents) : nullptr;
  if (!page) {
    return false;
  }
  window->reading().ToggleReader(*page);
  return true;
}

bool CanTranslatePage(content::WebContents* contents) {
  CluReadingPage* page = WindowOf(contents) ? WebPageOf(contents) : nullptr;
  return page && page->snapshot().translation;
}

void TranslatePage(content::WebContents* contents) {
  if (CluWindowState* window = WindowOf(contents)) {
    window->reading().DispatchCommand("translate.page", /*run=*/true);
  }
}

}  // namespace clu
