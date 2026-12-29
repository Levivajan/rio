// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_key_tap.h"

#import <AppKit/AppKit.h>

#include <utility>

#include "base/apple/owned_objc.h"
#include "ui/events/event.h"
#include "ui/events/event_utils.h"

namespace clu {

struct CluKeyTap::ObjCStorage {
  id __strong monitor = nil;
};

CluKeyTap::CluKeyTap(Callback callback)
    : objc_storage_(std::make_unique<ObjCStorage>()) {
  // The block keeps its own copy of the callback, so a callback that destroys the tap still returns into live code.
  objc_storage_->monitor = [NSEvent
      addLocalMonitorForEventsMatchingMask:NSEventMaskKeyDown |
                                           NSEventMaskKeyUp |
                                           NSEventMaskFlagsChanged
                                   handler:^NSEvent*(NSEvent* event) {
                                     const Callback run = callback;
                                     std::unique_ptr<ui::Event> native =
                                         ui::EventFromNative(
                                             base::apple::OwnedNSEvent(event));
                                     if (native && native->IsKeyEvent() &&
                                         run.Run(*native->AsKeyEvent())) {
                                       return nil;
                                     }
                                     return event;
                                   }];
}

CluKeyTap::~CluKeyTap() {
  [NSEvent removeMonitor:objc_storage_->monitor];
}

}  // namespace clu
