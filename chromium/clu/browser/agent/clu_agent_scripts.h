// Copyright 2026 The Rio Authors. All rights reserved.

#ifndef CLU_BROWSER_AGENT_CLU_AGENT_SCRIPTS_H_
#define CLU_BROWSER_AGENT_CLU_AGENT_SCRIPTS_H_

// The scripts Rio runs in a page an agent uses, each a function expression the controller calls with JSON literals in
// Rio's own isolated world: the page never sees them, their refs or their guards. They are Rio's, never an agent's: no
// tool takes a script. scripts/chromium/agent-*.test.ts runs them from this file's .cc in jsdom.
namespace clu {

// (gen, {root, visible, urls}) => {refs: [[ref, role, facts, state]], shown, cut, blocked, title, password, payment,
// frames}, or {error}.
extern const char16_t kSnapshotScript[];
// (kSnapshotScript, gen, max, bare, prefix) => the same with {text, cut}.
extern const char16_t kReadScript[];
// (kSnapshotScript, kReadScript, gen, max, urls, prefix) => either's answer for a frame, with `prefix` before the refs in
// its text or without refs for an empty one, or {hidden}.
extern const char16_t kFrameScript[];
// (ref, gen, pin, to) => {ok, facts, toFacts} or {ok: false, error}.
extern const char16_t kPinScript[];
// (ref, op, text, gen, pin, code, {to, page, button, count, amount, clear, dx, dy}) => {ok, x, y, toX, toY, facts,
// toFacts, page, at, of} or {ok: false, error, changed, page}. The ops cover and uncover touch nothing: they hold input
// that lands outside the frame an action is in, and let go of it.
extern const char16_t kActScript[];
// (text, selector) => {text, element} or {error}.
extern const char16_t kWaitScript[];
// (ref, gen, names) => {box, styles} or {error}.
extern const char16_t kStylesScript[];
// (ref, gen) => {x, y, width, height} or {error}.
extern const char16_t kBoxScript[];

}  // namespace clu

#endif  // CLU_BROWSER_AGENT_CLU_AGENT_SCRIPTS_H_
