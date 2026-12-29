// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/agent/clu_agent_capture.h"

#include <utility>

#include "base/functional/bind.h"
#include "base/memory/ref_counted.h"
#include "base/memory/weak_ptr.h"
#include "base/task/sequenced_task_runner.h"
#include "base/task/thread_pool.h"
#include "base/time/time.h"
#include "components/viz/common/frame_sinks/copy_output_result.h"
#include "content/public/browser/render_frame_host.h"
#include "content/public/browser/render_widget_host_view.h"
#include "content/public/browser/web_contents.h"
#include "third_party/skia/include/core/SkBitmap.h"
#include "ui/gfx/codec/png_codec.h"
#include "ui/gfx/geometry/rect.h"
#include "ui/gfx/geometry/size.h"

namespace clu {
namespace {

// How long a page gets to submit a frame before the copy takes what it has, how long viz gets for the copy, and the
// limit on the whole capture.
constexpr base::TimeDelta kFrameWait = base::Seconds(2);
constexpr base::TimeDelta kCopyWait = base::Seconds(5);
constexpr base::TimeDelta kCaptureLimit = base::Seconds(10);

std::optional<std::vector<uint8_t>> EncodePng(const SkBitmap& bitmap) {
  return gfx::PNGCodec::EncodeBGRASkBitmap(bitmap, /*discard_transparency=*/false);
}

// One capture: holds the page painting, waits for a frame made since the hold, copies it and lets go. A hidden page's
// last frame can be old or evicted, so the copy waits for a new one.
class PageCapture : public base::RefCounted<PageCapture> {
 public:
  PageCapture(content::WebContents* contents, AgentCaptureDone done)
      : contents_(contents->GetWeakPtr()), hold_(HoldAgentPagePainting(contents)), done_(std::move(done)) {}

  void Start() {
    scoped_refptr<base::SequencedTaskRunner> runner = base::SequencedTaskRunner::GetCurrentDefault();
    runner->PostDelayedTask(FROM_HERE, base::BindOnce(&PageCapture::Copy, this, false), kFrameWait);
    runner->PostDelayedTask(FROM_HERE,
                            base::BindOnce(&PageCapture::Finish, this, std::optional<std::vector<uint8_t>>()),
                            kCaptureLimit);
    contents_->GetPrimaryMainFrame()->InsertVisualStateCallback(base::BindOnce(&PageCapture::Copy, this));
  }

 private:
  friend class base::RefCounted<PageCapture>;
  ~PageCapture() = default;

  // The frame came, or the wait ended: whichever is first copies.
  void Copy(bool /*painted*/) {
    if (copying_ || !done_) {
      return;
    }
    copying_ = true;
    content::RenderWidgetHostView* view = contents_ ? contents_->GetRenderWidgetHostView() : nullptr;
    if (!view || !view->IsSurfaceAvailableForCopy()) {
      Finish(std::nullopt);
      return;
    }
    view->CopyFromSurface(gfx::Rect(), gfx::Size(), kCopyWait, base::BindOnce(&PageCapture::Copied, this));
  }

  void Copied(const content::CopyFromSurfaceResult& result) {
    hold_.RunAndReset();
    if (!done_ || !result.has_value() || result->bitmap.drawsNothing()) {
      Finish(std::nullopt);
      return;
    }
    base::ThreadPool::PostTaskAndReplyWithResult(
        FROM_HERE, {base::TaskPriority::USER_VISIBLE, base::TaskShutdownBehavior::SKIP_ON_SHUTDOWN},
        base::BindOnce(&EncodePng, result->bitmap), base::BindOnce(&PageCapture::Finish, this));
  }

  void Finish(std::optional<std::vector<uint8_t>> png) {
    hold_.RunAndReset();
    if (done_) {
      std::move(done_).Run(std::move(png));
    }
  }

  base::WeakPtr<content::WebContents> contents_;
  base::ScopedClosureRunner hold_;
  AgentCaptureDone done_;
  bool copying_ = false;
};

}  // namespace

base::ScopedClosureRunner HoldAgentPagePainting(content::WebContents* contents) {
  return contents->IncrementCapturerCount(gfx::Size(), /*stay_hidden=*/true, /*stay_awake=*/false,
                                          /*is_activity=*/false);
}

void CaptureAgentPage(content::WebContents* contents, AgentCaptureDone done) {
  base::MakeRefCounted<PageCapture>(contents, std::move(done))->Start();
}

}  // namespace clu
