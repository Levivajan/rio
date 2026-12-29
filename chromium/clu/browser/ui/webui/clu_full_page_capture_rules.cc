// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/ui/webui/clu_full_page_capture_rules.h"

#include <algorithm>
#include <cmath>
#include <utility>

#include "base/json/json_reader.h"
#include "base/json/json_writer.h"

namespace clu {

std::optional<FullPageClip> FullPageCaptureClip(const base::DictValue& result,
                                                float scale) {
  const base::DictValue* content = result.FindDict("contentSize");
  const double width = content ? content->FindDouble("width").value_or(0) : 0;
  const double height = content ? content->FindDouble("height").value_or(0) : 0;
  if (!std::isfinite(width) || !std::isfinite(height) || width < 1 ||
      height < 1) {
    return std::nullopt;
  }
  const double device_scale = std::isfinite(scale) && scale > 0 ? scale : 1.0;
  // `width` and `height` are pixels of the display.
  const bool too_long =
      device_scale > 1 && std::max(width, height) > kMaxCapturePixels;
  const double most =
      too_long ? kMaxCapturePixels : std::floor(kMaxCapturePixels / device_scale);
  return FullPageClip{
      .size = gfx::Size(
          static_cast<int>(std::min(std::ceil(width / device_scale), most)),
          static_cast<int>(std::min(std::ceil(height / device_scale), most))),
      .scale = too_long ? 1 / device_scale : 1};
}

std::string LayoutMetricsMessage(int id) {
  return base::WriteJson(base::DictValue()
                             .Set("id", id)
                             .Set("method", "Page.getLayoutMetrics"))
      .value_or(std::string());
}

std::string CaptureMessage(int id, const FullPageClip& clip) {
  return base::WriteJson(
             base::DictValue()
                 .Set("id", id)
                 .Set("method", "Page.captureScreenshot")
                 .Set("params", base::DictValue()
                                    .Set("format", "png")
                                    .Set("captureBeyondViewport", true)
                                    .Set("clip", base::DictValue()
                                                     .Set("x", 0)
                                                     .Set("y", 0)
                                                     .Set("width", clip.size.width())
                                                     .Set("height", clip.size.height())
                                                     .Set("scale", clip.scale))))
      .value_or(std::string());
}

std::optional<base::DictValue> CaptureAnswer(std::string_view message,
                                             int id,
                                             bool* ours) {
  std::optional<base::DictValue> answer =
      base::JSONReader::ReadDict(message, base::JSON_PARSE_RFC);
  *ours = answer && answer->FindInt("id") == id;
  if (!*ours) {
    return std::nullopt;
  }
  base::DictValue* result = answer->FindDict("result");
  return result ? std::optional<base::DictValue>(std::move(*result))
                : std::nullopt;
}

}  // namespace clu
