// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_wheel_lift_watcher.h"

#import <AppKit/AppKit.h>

#include <utility>

#include "content/public/browser/render_widget_host_view.h"
#include "ui/gfx/native_ui_types.h"

namespace clu {

void* CluWheelLiftWatcher::native_window_for_testing() const {
  if (!host_ || !host_->GetView()) {
    return nullptr;
  }
  NSWindow* window = host_->GetView()->GetNativeView().GetNativeNSView().window;
  return (__bridge void*)window;
}

void CluWheelLiftWatcher::OnNativeTouch(void* ns_window) {
  void* mine = native_window_for_testing();
  if (!mine || mine != ns_window) {
    return;
  }
  OnFingersTouched();
}

void* StartNativeLiftMonitor(base::RepeatingClosure on_lift,
                             base::RepeatingCallback<void(void*)> on_touch) {
  // A local monitor sees the event as the app dequeues it, before RenderWidgetHostViewMac holds a phase ended for
  // 100 ms waiting for momentum. It never changes or swallows the event.
  id monitor = [NSEvent
      addLocalMonitorForEventsMatchingMask:NSEventMaskScrollWheel
                                   handler:^NSEvent*(NSEvent* event) {
                                     if (event.momentumPhase ==
                                             NSEventPhaseNone &&
                                         (event.phase &
                                          (NSEventPhaseEnded |
                                           NSEventPhaseCancelled))) {
                                       on_lift.Run();
                                     }
                                     if (event.momentumPhase ==
                                             NSEventPhaseNone &&
                                         (event.phase & NSEventPhaseBegan)) {
                                       on_touch.Run(
                                           (__bridge void*)event.window);
                                     }
                                     return event;
                                   }];
  return (__bridge_retained void*)monitor;
}

void StopNativeLiftMonitor(void* monitor) {
  if (!monitor) {
    return;
  }
  [NSEvent removeMonitor:(__bridge_transfer id)monitor];
}

}  // namespace clu
