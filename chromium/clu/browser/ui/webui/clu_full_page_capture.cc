// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_full_page_capture.h"

#include <optional>
#include <utility>
#include <vector>

#include "base/base64.h"
#include "base/functional/bind.h"
#include "base/strings/string_view_util.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "base/values.h"
#include "clu/browser/ui/webui/clu_full_page_capture_rules.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/size.h"

namespace clu {
namespace {

constexpr int kMetrics = 1;
constexpr int kCapture = 2;
// A page that never draws must not leave the capture waiting.
constexpr base::TimeDelta kLimit = base::Seconds(20);
// Long enough for the page to take a size before the next one.
constexpr base::TimeDelta kLayout = base::Milliseconds(100);

SkBitmap Decode(std::string data) {
  const std::optional<std::vector<uint8_t>> png = base::Base64Decode(data);
  return png ? gfx::PNGCodec::Decode(*png) : SkBitmap();
}

// Chromium hides the page's scroll bars for the picture and lays nothing out when it allows them again, so scrolling
// showed none until the page's next layout. One point off its height and back is that layout.
void LayOutAgain(base::WeakPtr<content::WebContents> contents) {
  content::RenderWidgetHostView* view =
      contents ? contents->GetRenderWidgetHostView() : nullptr;
  const gfx::Size size = view ? view->GetViewBounds().size() : gfx::Size();
  if (size.height() < 2) {
    return;
  }
  const gfx::Size shorter(size.width(), size.height() - 1);
  view->SetSize(shorter);
  base::SequencedTaskRunner::GetCurrentDefault()->PostDelayedTask(
      FROM_HERE,
      base::BindOnce(
          [](base::WeakPtr<content::WebContents> contents, gfx::Size shorter,
             gfx::Size size) {
            content::RenderWidgetHostView* view =
                contents ? contents->GetRenderWidgetHostView() : nullptr;
            // A window resized meanwhile has laid the page out itself.
            if (view && view->GetViewBounds().size() == shorter) {
              view->SetSize(size);
            }
          },
          contents, shorter, size),
      kLayout);
}

}  // namespace

CluFullPageCapture::CluFullPageCapture(content::WebContents* contents,
                                       Done done)
    : contents_(contents->GetWeakPtr()), done_(std::move(done)) {}

CluFullPageCapture::~CluFullPageCapture() {
  Detach();
}

void CluFullPageCapture::Start() {
  limit_.Start(FROM_HERE, kLimit,
               base::BindOnce(&CluFullPageCapture::Finish,
                              base::Unretained(this), SkBitmap()));
  scoped_refptr<content::DevToolsAgentHost> host =
      content::DevToolsAgentHost::GetOrCreateFor(contents_.get());
  if (!host || !host->AttachClient(this)) {
    FailSoon();
    return;
  }
  host_ = std::move(host);
  waiting_for_ = kMetrics;
  Send(LayoutMetricsMessage(kMetrics));
}

void CluFullPageCapture::DispatchProtocolMessage(
    content::DevToolsAgentHost* host,
    base::span<const uint8_t> message) {
  bool ours = false;
  std::optional<base::DictValue> result =
      CaptureAnswer(base::as_string_view(message), waiting_for_, &ours);
  if (!ours) {
    return;
  }
  if (waiting_for_ == kMetrics) {
    content::RenderWidgetHostView* view =
        contents_ ? contents_->GetRenderWidgetHostView() : nullptr;
    const std::optional<FullPageClip> clip =
        result && view
            ? FullPageCaptureClip(*result, view->GetDeviceScaleFactor())
            : std::nullopt;
    if (!clip) {
      FailSoon();
      return;
    }
    waiting_for_ = kCapture;
    Send(CaptureMessage(kCapture, *clip));
    return;
  }
  waiting_for_ = 0;
  LayOutAgain(contents_);
  std::string* data = result ? result->FindString("data") : nullptr;
  if (!data) {
    FailSoon();
    return;
  }
  base::ThreadPool::PostTaskAndReplyWithResult(
      FROM_HERE,
      {base::TaskPriority::USER_VISIBLE,
       base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN},
      base::BindOnce(&Decode, std::move(*data)),
      base::BindOnce(&CluFullPageCapture::Finish,
                     weak_ptr_factory_.GetWeakPtr()));
}

void CluFullPageCapture::AgentHostClosed(content::DevToolsAgentHost* host) {
  host_ = nullptr;
  waiting_for_ = 0;
  FailSoon();
}

bool CluFullPageCapture::IsTrusted() {
  return false;
}

bool CluFullPageCapture::MayReadLocalFiles() {
  return false;
}

bool CluFullPageCapture::MayWriteLocalFiles() {
  return false;
}

void CluFullPageCapture::Send(const std::string& message) {
  host_->DispatchProtocolMessage(this, base::as_byte_span(message));
}

void CluFullPageCapture::Detach() {
  if (scoped_refptr<content::DevToolsAgentHost> host = std::move(host_)) {
    host->DetachClient(this);
  }
}

void CluFullPageCapture::FailSoon() {
  base::SequencedTaskRunner::GetCurrentDefault()->PostTask(
      FROM_HERE,
      base::BindOnce(&CluFullPageCapture::Finish,
                     weak_ptr_factory_.GetWeakPtr(), SkBitmap()));
}

void CluFullPageCapture::Finish(const SkBitmap& bitmap) {
  limit_.Stop();
  Detach();
  if (done_) {
    // May destroy this.
    std::move(done_).Run(bitmap);
  }
}

}  // namespace clu
