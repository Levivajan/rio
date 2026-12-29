// Copyright 2026 The Rio Authors. All rights reserved.

#include "clu/browser/system/clu_focus_state.h"

#include "base/no_destructor.h"

namespace clu::system {

namespace {

std::optional<FocusFilter>& Slot() {
  static base::NoDestructor<std::optional<FocusFilter>> filter;
  return *filter;
}

}  // namespace

const std::optional<FocusFilter>& ActiveFocusFilter() {
  return Slot();
}

void SetActiveFocusFilter(std::optional<FocusFilter> filter) {
  Slot() = std::move(filter);
}

}  // namespace clu::system
