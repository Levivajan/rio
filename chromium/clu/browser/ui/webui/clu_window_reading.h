// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_UI_WEBUI_CLU_WINDOW_READING_H_
#define CLU_BROWSER_UI_WEBUI_CLU_WINDOW_READING_H_

#include <optional>
#include <string>
#include <string_view>
#include <vector>

#include "base/callback_list.h"
#include "base/memory/raw_ref.h"
#include "base/memory/weak_ptr.h"
#include "ui/gfx/geometry/rect.h"

namespace content {
class WebContents;
}  // namespace content

// One window's share of Reader and page translation: the reader and translation fields of
// its tabs, their two panels in its top overlay, and the command table's reader and translate commands on the page
// the window shows. The page's own state is CluReadingPage.
namespace clu {

class CluReadingPage;
class CluWindowState;
struct WindowSnapshot;

class CluWindowReading {
 public:
  explicit CluWindowReading(CluWindowState& window);
  CluWindowReading(const CluWindowReading&) = delete;
  CluWindowReading& operator=(const CluWindowReading&) = delete;
  ~CluWindowReading();

  void Fill(WindowSnapshot& s);

  // reader.toggle, reader.look, translate.page and translate.original. nullopt for any other id; false when the page
  // the window shows is no web page or has nothing to undo.
  std::optional<bool> DispatchCommand(std::string_view id, bool run);

  // The live page of row `tab_id`, or null.
  CluReadingPage* PageOf(const std::string& tab_id);
  // The page the window shows, or null.
  CluReadingPage* ActivePage();

  // Reader on or off; says so when the page has no article.
  void ToggleReader(CluReadingPage& page);
  // The panels, under `anchor` (window coordinates).
  void OpenLook(const gfx::Rect& anchor);
  void OpenTranslate(const gfx::Rect& anchor);

 private:
  // Where a panel hangs when no button was clicked: the buttons' place at the URL pill's end, or the page card's top
  // right corner when the pill isn't beside it.
  gfx::Rect ButtonRect(bool translate);
  void OnPageChanged(content::WebContents* contents);
  void OnLookAsked(content::WebContents* contents, const gfx::Rect& at);

  raw_ref<CluWindowState> window_;
  std::vector<base::CallbackListSubscription> subscriptions_;
  base::WeakPtrFactory<CluWindowReading> weak_ptr_factory_{this};
};

}  // namespace clu

#endif  // CLU_BROWSER_UI_WEBUI_CLU_WINDOW_READING_H_
