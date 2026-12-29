// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_tab_thumbnails.h"

#include "base/base64.h"
#include "base/strings/strcat.h"
#include "chrome/browser/ui/tabs/tab_strip_model.h"
#include "chrome/browser/ui/tabs/tab_strip_model_observer.h"
#include "chrome/browser/ui/thumbnails/thumbnail_image.h"
#include "chrome/browser/ui/thumbnails/thumbnail_tab_helper.h"
#include "components/tabs/public/tab_interface.h"
#include "content/public/browser/web_contents.h"

namespace clu {

namespace {

// About four times a 2x card preview; MAX_THUMB_URL in src/renderer/overlay/archive/TabSwitcher.tsx fits its base64.
constexpr size_t kMaxThumbnailBytes = 256 * 1024;

}  // namespace

CluTabThumbnails::CluTabThumbnails(TabStripModel* strip) {
  for (int i = 0; i < strip->count(); ++i) {
    tabs::TabInterface* tab = strip->GetTabAtIndex(i);
    Add(tab, tab->GetContents());
  }
}

CluTabThumbnails::~CluTabThumbnails() = default;

void CluTabThumbnails::OnTabStripModelChanged(
    const TabStripModelChange& change) {
  switch (change.type()) {
    case TabStripModelChange::kInserted:
      for (const auto& inserted : change.GetInsert()->contents) {
        Add(inserted.tab, inserted.contents);
      }
      break;
    case TabStripModelChange::kRemoved:
      for (const auto& removed : change.GetRemove()->contents) {
        helpers_.erase(removed.tab);
      }
      break;
    case TabStripModelChange::kReplaced: {
      // A discard: the old helper left its picture on the new contents (AboutToBeDiscarded), and the new one takes it.
      const TabStripModelChange::Replace* replace = change.GetReplace();
      helpers_.erase(replace->tab);
      Add(replace->tab, replace->new_contents);
      break;
    }
    default:
      break;
  }
}

void CluTabThumbnails::Capture(tabs::TabInterface* tab) {
  if (ThumbnailTabHelper* helper =
          tab ? ThumbnailTabHelper::From(tab) : nullptr) {
    helper->CaptureThumbnailOnTabBackgrounded();
  }
}

std::optional<std::string> CluTabThumbnails::DataUrl(
    tabs::TabInterface* tab) const {
  ThumbnailTabHelper* helper = tab ? ThumbnailTabHelper::From(tab) : nullptr;
  const ThumbnailImage::CompressedThumbnailData data =
      helper ? helper->thumbnail()->data() : nullptr;
  if (!data || data->data.empty() || data->data.size() > kMaxThumbnailBytes) {
    return std::nullopt;
  }
  return base::StrCat({"data:image/jpeg;base64,", base::Base64Encode(data->data)});
}

void CluTabThumbnails::Add(tabs::TabInterface* tab,
                           content::WebContents* contents) {
  // One already there is Chromium's own (its hover card images are on).
  if (!tab || !contents || ThumbnailTabHelper::From(tab)) {
    return;
  }
  helpers_[tab] = std::make_unique<ThumbnailTabHelper>(*tab, contents);
}

}  // namespace clu
