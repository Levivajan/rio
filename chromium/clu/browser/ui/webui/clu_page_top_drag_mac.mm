// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_page_top_drag.h"

#import <AppKit/AppKit.h>

#include "clu/browser/settings/clu_app_settings.h"
#include "clu/browser/settings/clu_settings_registry.h"
#include "clu/browser/ui/webui/clu_page_top_drag_rules.h"
#include "content/public/browser/web_contents.h"

namespace clu {
namespace {

// The view of the page a press lands on, or nil. A Peek, a menu or a card over the page keeps its own press.
NSView* PageUnder(NSEvent* event, const CluPageTopDrag::Pages& pages) {
  NSView* hit = [event.window.contentView hitTest:event.locationInWindow];
  if (!hit) {
    return nil;
  }
  for (content::WebContents* page : pages.Run()) {
    NSView* view = page ? page->GetNativeView().GetNativeNSView() : nil;
    if (view && view.window == event.window && [hit isDescendantOf:view]) {
      return view;
    }
  }
  return nil;
}

bool StartsOnPageTop(NSEvent* event, const CluPageTopDrag::Pages& pages) {
  CluAppSettings* settings = CluAppSettings::Get();
  NSWindow* window = event.window;
  // Before the app is active the cursor is the one it had when it was last in front, which says nothing of the page.
  if (!settings || !settings->GetBool(kPageTopDragKey) || !window ||
      !NSApp.active || !window.movable ||
      (window.styleMask & NSWindowStyleMaskFullScreen)) {
    return false;
  }
  NSView* page = PageUnder(event, pages);
  if (!page) {
    return false;
  }
  constexpr NSEventModifierFlags kModifiers =
      NSEventModifierFlagShift | NSEventModifierFlagControl |
      NSEventModifierFlagOption | NSEventModifierFlagCommand;
  const NSRect in_window = [page convertRect:page.bounds toView:nil];
  return PageTopDragHolds(
      {.from_window_top =
           NSHeight(window.frame) - event.locationInWindow.y,
       .from_page_right = NSMaxX(in_window) - event.locationInWindow.x,
       .clicks = static_cast<int>(event.clickCount),
       .modifiers = (event.modifierFlags & kModifiers) != 0,
       .arrow = [NSCursor.currentCursor isEqual:NSCursor.arrowCursor] == YES});
}

// Ends the press for the page. The release lies far outside the window, so it clicks nothing.
void ReleasePage(NSEvent* press) {
  [press.window sendEvent:[NSEvent mouseEventWithType:NSEventTypeLeftMouseUp
                                             location:NSMakePoint(-10000, -10000)
                                        modifierFlags:0
                                            timestamp:press.timestamp
                                         windowNumber:press.windowNumber
                                              context:nil
                                          eventNumber:press.eventNumber
                                           clickCount:0
                                             pressure:0]];
}

}  // namespace

CluPageTopDrag::CluPageTopDrag(Pages pages) {
  __block NSEvent* press = nil;
  __block bool moving = false;
  id monitor = [NSEvent
      addLocalMonitorForEventsMatchingMask:NSEventMaskLeftMouseDown |
                                           NSEventMaskLeftMouseDragged |
                                           NSEventMaskLeftMouseUp
                                   handler:^NSEvent*(NSEvent* event) {
        if (event.type == NSEventTypeLeftMouseDown) {
          moving = false;
          press = StartsOnPageTop(event, pages) ? event : nil;
          return event;
        }
        if (event.type == NSEventTypeLeftMouseUp) {
          // The page already had its release. AppKit usually keeps this one for the window's drag.
          const bool ours = moving && press && event.window == press.window;
          press = nil;
          moving = false;
          return ours ? nil : event;
        }
        if (!press || event.window != press.window) {
          return event;
        }
        if (!moving) {
          if (!PageTopDragStarts(
                  event.locationInWindow.x - press.locationInWindow.x,
                  event.locationInWindow.y - press.locationInWindow.y)) {
            return event;
          }
          moving = true;
          ReleasePage(press);
          [press.window performWindowDragWithEvent:press];
        }
        return nil;
      }];
  monitor_ = (__bridge_retained void*)monitor;
}

CluPageTopDrag::~CluPageTopDrag() {
  if (monitor_) {
    [NSEvent removeMonitor:(__bridge_transfer id)monitor_];
  }
}

}  // namespace clu
