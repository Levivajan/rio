// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_wheel_lift_watcher.h"

#include <utility>

#include "base/functional/bind.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_wheel_event.h"

namespace clu {

namespace {

// Momentum starts, and goes on, with no longer gap than this between its events (SWIPE.idleMs in swipeReducer.ts).
constexpr base::TimeDelta kMomentumGap = base::Milliseconds(120);

}  // namespace

// static
CluWheelLiftWatcher::Signal CluWheelLiftWatcher::Classify(
    const blink::WebMouseWheelEvent& event) {
  // Phases Chromium adds on its own timer (mouse wheels off macOS) say nothing about fingers.
  if (event.has_synthetic_phase) {
    return Signal::kNone;
  }
  constexpr int kEnded = blink::WebMouseWheelEvent::kPhaseEnded |
                         blink::WebMouseWheelEvent::kPhaseCancelled;
  if ((event.phase & kEnded) ||
      (event.momentum_phase & blink::WebMouseWheelEvent::kPhaseBegan)) {
    return Signal::kLifted;
  }
  if (event.phase != blink::WebMouseWheelEvent::kPhaseNone ||
      event.momentum_phase != blink::WebMouseWheelEvent::kPhaseNone) {
    return Signal::kPhased;
  }
  return Signal::kNone;
}

CluWheelLiftWatcher::CluWheelLiftWatcher(content::RenderWidgetHost* host,
                                         Callback callback,
                                         base::RepeatingClosure on_touch)
    : host_(host),
      callback_(std::move(callback)),
      on_touch_(std::move(on_touch)) {
  if (host_) {
    host_->AddInputEventObserver(this);
    host_->AddObserver(this);
#if BUILDFLAG(IS_MAC)
    native_monitor_ = StartNativeLiftMonitor(
        base::BindRepeating(&CluWheelLiftWatcher::OnFingersLifted,
                            weak_factory_.GetWeakPtr()),
        base::BindRepeating(&CluWheelLiftWatcher::OnNativeTouch,
                            weak_factory_.GetWeakPtr()));
#endif
  }
}

CluWheelLiftWatcher::~CluWheelLiftWatcher() {
  Stop();
}

void CluWheelLiftWatcher::OnInputEvent(const content::RenderWidgetHost& host,
                                       const blink::WebInputEvent& event,
                                       InputEventSource source) {
  if (event.GetType() != blink::WebInputEvent::Type::kMouseWheel) {
    return;
  }
  OnWheel(static_cast<const blink::WebMouseWheelEvent&>(event));
}

void CluWheelLiftWatcher::OnWheel(const blink::WebMouseWheelEvent& event) {
  const Signal signal = Classify(event);
  if (signal == Signal::kNone && ForwardedFromTrackpad(event)) {
    fingers_down_ = native_down_;
    callback_.Run(true, false);
    return;
  }
  if (signal == Signal::kNone) {
    // A mouse's events: the gesture is unphased, and no trackpad gesture is still down.
    fingers_down_ = false;
    callback_.Run(false, false);
    return;
  }
  if (signal == Signal::kPhased &&
      event.phase != blink::WebMouseWheelEvent::kPhaseNone) {
    fingers_down_ = true;
  }
  // A lift the native monitor already reported (Chromium's late phase ended, or the momentum after it) is only phased.
  const bool lifted = signal == Signal::kLifted && fingers_down_;
  if (lifted) {
    fingers_down_ = false;
  }
  callback_.Run(true, lifted);
  // The fingers touched down for a new gesture (a phase began comes once per gesture, with no momentum).
  if (signal == Signal::kPhased &&
      (event.phase & blink::WebMouseWheelEvent::kPhaseBegan) &&
      event.momentum_phase == blink::WebMouseWheelEvent::kPhaseNone) {
    const bool reported = touched_natively_;
    touched_natively_ = false;
    if (!reported && on_touch_) {
      on_touch_.Run();
    }
  }
}

void CluWheelLiftWatcher::OnFingersTouched() {
  // Any touch: one over the page or the drag areas also cuts the last swipe's momentum short.
  touched_natively_ = true;
  native_down_ = true;
  native_momentum_at_.reset();
  if (on_touch_) {
    on_touch_.Run();
  }
}

bool CluWheelLiftWatcher::ForwardedFromTrackpad(
    const blink::WebMouseWheelEvent& event) {
  if (event.has_synthetic_phase) {
    return false;
  }
  if (native_down_) {
    return true;
  }
  if (!native_momentum_at_) {
    return false;
  }
  if (event.TimeStamp() - *native_momentum_at_ > kMomentumGap) {
    native_momentum_at_.reset();
    return false;
  }
  native_momentum_at_ = event.TimeStamp();
  return true;
}

void CluWheelLiftWatcher::OnFingersLifted() {
  if (native_down_) {
    native_down_ = false;
    native_momentum_at_ = base::TimeTicks::Now();
  }
  // Only a gesture on the frame's widget: a scroll over the page ends without the sidebar hearing of it.
  if (!fingers_down_) {
    return;
  }
  fingers_down_ = false;
  callback_.Run(true, true);
}

void CluWheelLiftWatcher::RenderWidgetHostDestroyed(
    content::RenderWidgetHost* host) {
  Stop();
}

void CluWheelLiftWatcher::Stop() {
  if (!host_) {
    return;
  }
#if BUILDFLAG(IS_MAC)
  StopNativeLiftMonitor(native_monitor_);
  native_monitor_ = nullptr;
#endif
  host_->RemoveInputEventObserver(this);
  host_->RemoveObserver(this);
  host_ = nullptr;
}

}  // namespace clu
