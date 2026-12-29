// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_input.h"

#include <string>
#include <utility>

#include "base/functional/bind.h"
#include "base/strings/utf_string_conversion_utils.h"
#include "base/strings/utf_string_conversions.h"
#include "base/time/time.h"
#include "clu/browser/agent/clu_agent_devtools.h"
#include "components/input/native_web_keyboard_event.h"
#include "content/public/browser/host_zoom_map.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "third_party/blink/public/common/input/web_input_event.h"
#include "third_party/blink/public/common/input/web_mouse_event.h"
#include "third_party/blink/public/common/page/page_zoom.h"
#include "ui/events/keycodes/dom/dom_code.h"
#include "ui/events/keycodes/dom/dom_key.h"
#include "ui/events/keycodes/dom/keycode_converter.h"

namespace clu {
namespace {

using Event = blink::WebInputEvent;
using Button = blink::WebPointerProperties::Button;

// The moves of a drag: enough for a page to see it start, pass over what lies between and arrive.
constexpr int kDragSteps = 12;

int EventModifiers(int modifiers) {
  int out = Event::kNoModifiers;
  if (modifiers & kAgentShift) {
    out |= Event::kShiftKey;
  }
  if (modifiers & kAgentControl) {
    out |= Event::kControlKey;
  }
  if (modifiers & kAgentAlt) {
    out |= Event::kAltKey;
  }
  if (modifiers & kAgentMeta) {
    out |= Event::kMetaKey;
  }
  return out;
}

content::RenderWidgetHost* WidgetOf(content::WebContents* contents) {
  return contents->GetPrimaryMainFrame()->GetRenderWidgetHost();
}

// One key down, its text, and up. `text` is what it types, at most one character (two units for an emoji).
void SendStroke(content::RenderWidgetHost* widget,
                int windows_key_code,
                std::string_view key,
                std::string_view code,
                std::u16string_view text,
                int modifiers) {
  auto make = [&](Event::Type type) {
    input::NativeWebKeyboardEvent event(type, EventModifiers(modifiers), base::TimeTicks::Now());
    event.windows_key_code = windows_key_code;
    event.dom_key = static_cast<uint32_t>(ui::KeycodeConverter::KeyStringToDomKey(key));
    event.dom_code = static_cast<int>(ui::KeycodeConverter::CodeStringToDomCode(code));
    event.skip_if_unhandled = true;
    if (type == Event::Type::kChar) {
      for (size_t i = 0; i < text.size() && i < 2; ++i) {
        event.text[i] = text[i];
        event.unmodified_text[i] = text[i];
      }
    }
    return event;
  };
  widget->ForwardKeyboardEvent(make(Event::Type::kRawKeyDown));
  if (!text.empty()) {
    widget->ForwardKeyboardEvent(make(Event::Type::kChar));
  }
  widget->ForwardKeyboardEvent(make(Event::Type::kKeyUp));
}

// The rest of a drag from move `step` on.
void DragFrom(CluAgentDevTools* devtools,
              gfx::PointF from,
              gfx::PointF to,
              int step,
              base::OnceCallback<void(bool)> done,
              bool ok,
              base::DictValue result) {
  if (!ok) {
    std::move(done).Run(false);
    return;
  }
  const bool up = step > kDragSteps;
  const float part = up ? 1 : static_cast<float>(step) / kDragSteps;
  const gfx::PointF at(from.x() + (to.x() - from.x()) * part, from.y() + (to.y() - from.y()) * part);
  base::DictValue params = base::DictValue()
                               .Set("type", up ? "mouseReleased" : "mouseMoved")
                               .Set("x", static_cast<double>(at.x()))
                               .Set("y", static_cast<double>(at.y()))
                               .Set("button", "left")
                               .Set("buttons", up ? 0 : 1);
  if (up) {
    params.Set("clickCount", 1);
    devtools->Send("Input.dispatchMouseEvent", std::move(params),
                   base::BindOnce([](base::OnceCallback<void(bool)> done, bool ok,
                                     base::DictValue result) { std::move(done).Run(ok); },
                                  std::move(done)));
    return;
  }
  // The client outlives its commands: it answers them all before it goes.
  devtools->Send("Input.dispatchMouseEvent", std::move(params),
                 base::BindOnce(&DragFrom, base::Unretained(devtools), from, to, step + 1, std::move(done)));
}

}  // namespace

void SendAgentMouse(content::WebContents* contents,
                    gfx::PointF point,
                    std::string_view button,
                    int count,
                    int modifiers) {
  content::RenderWidgetHost* widget = WidgetOf(contents);
  content::RenderWidgetHostView* view = contents->GetRenderWidgetHostView();
  if (!widget || !view) {
    return;
  }
  const float zoom = static_cast<float>(blink::ZoomLevelToZoomFactor(content::HostZoomMap::GetZoomLevel(contents)));
  const gfx::PointF at(point.x() * zoom, point.y() * zoom);
  const gfx::PointF screen = at + view->GetViewBounds().OffsetFromOrigin();
  const base::TimeTicks now = base::TimeTicks::Now();
  const int held = EventModifiers(modifiers);
  if (count > 0) {
    widget->Focus();
  }
  widget->ForwardMouseEvent(
      blink::WebMouseEvent(Event::Type::kMouseMove, at, screen, Button::kNoButton, 0, held, now));
  const Button which = button == "right" ? Button::kRight : button == "middle" ? Button::kMiddle : Button::kLeft;
  const int down = button == "right"    ? Event::kRightButtonDown
                   : button == "middle" ? Event::kMiddleButtonDown
                                        : Event::kLeftButtonDown;
  for (int i = 1; i <= count; ++i) {
    widget->ForwardMouseEvent(blink::WebMouseEvent(Event::Type::kMouseDown, at, screen, which, i, held | down, now));
    widget->ForwardMouseEvent(blink::WebMouseEvent(Event::Type::kMouseUp, at, screen, which, i, held, now));
  }
}

void SendAgentKey(content::WebContents* contents, const AgentKeyStroke& stroke) {
  content::RenderWidgetHost* widget = WidgetOf(contents);
  if (!widget) {
    return;
  }
  widget->Focus();
  const std::u16string text = stroke.text ? std::u16string(1, stroke.text) : std::u16string();
  SendStroke(widget, stroke.windows_key_code, stroke.key, stroke.code, text, stroke.modifiers);
}

int AgentTextKeys(std::string_view text) {
  const std::u16string typed = base::UTF8ToUTF16(text);
  int keys = 0;
  for (size_t i = 0; i < typed.size(); ++i) {
    base_icu::UChar32 point = 0;
    base::ReadUnicodeCharacter(typed, &i, &point);
    ++keys;
  }
  return keys;
}

int SendAgentText(content::WebContents* contents, std::string_view text) {
  content::RenderWidgetHost* widget = WidgetOf(contents);
  if (!widget) {
    return 0;
  }
  widget->Focus();
  const std::u16string typed = base::UTF8ToUTF16(text);
  int keys = 0;
  for (size_t i = 0; i < typed.size(); ++i) {
    const size_t from = i;
    base_icu::UChar32 point = 0;
    base::ReadUnicodeCharacter(typed, &i, &point);
    const std::u16string one = typed.substr(from, i - from + 1);
    const std::string key = one == u"\n" ? "Enter" : base::UTF16ToUTF8(one);
    const std::optional<AgentKeyStroke> stroke = AgentKeyStrokeFor(key);
    if (stroke && (one == u"\n" || one.size() == 1)) {
      SendStroke(widget, stroke->windows_key_code, stroke->key, stroke->code,
                 stroke->text ? std::u16string(1, stroke->text) : std::u16string(), stroke->modifiers);
    } else {
      // A character no key makes, as a text service would commit it.
      SendStroke(widget, 0, key, "", one, 0);
    }
    ++keys;
  }
  return keys;
}

void SendAgentDrag(CluAgentDevTools& devtools, gfx::PointF from, gfx::PointF to, base::OnceCallback<void(bool ok)> done) {
  devtools.Send("Input.dispatchMouseEvent",
                base::DictValue()
                    .Set("type", "mousePressed")
                    .Set("x", static_cast<double>(from.x()))
                    .Set("y", static_cast<double>(from.y()))
                    .Set("button", "left")
                    .Set("buttons", 1)
                    .Set("clickCount", 1),
                base::BindOnce(&DragFrom, base::Unretained(&devtools), from, to, 1, std::move(done)));
}

}  // namespace clu
