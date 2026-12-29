// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_READING_CLU_READING_HOOKS_H_
#define CLU_BROWSER_READING_CLU_READING_HOOKS_H_

#include <optional>
#include <string>

namespace content {
class WebContents;
}  // namespace content

// What upstream's page context menu asks (patch chrome-browser-renderer_context_menu-*).
// This header has its own GN target with no dependencies, so upstream reaches no Clu code; clu_window_reading.cc
// implements it.
namespace clu {

// The menu's Reader row for a page of a Clu window: "Show Reader" or "Close Reader", empty on a page Reader can't
// show (no row). nullopt outside a Clu window, where upstream's own row stays.
std::optional<std::u16string> ReaderMenuTitle(content::WebContents* contents);
// Reader on or off; false when `contents` is no such page.
bool ToggleReader(content::WebContents* contents);

// Whether the menu has a "Translate Page" row, and what it runs: the window's Translate panel.
bool CanTranslatePage(content::WebContents* contents);
void TranslatePage(content::WebContents* contents);

}  // namespace clu

#endif  // CLU_BROWSER_READING_CLU_READING_HOOKS_H_
