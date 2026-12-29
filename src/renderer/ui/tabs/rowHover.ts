// A sidebar row keeps its hover while the pointer stays on it. Blink drops :hover when the frame's view gets
// a mouse leave (a native widget such as a folder popover or a hover card taking the pointer's events for a moment) and
// forgets the pointer until it moves again, so the row lost its fill and its folder popover closed with the pointer
// still on it. A leave whose point is still inside the row, with nothing under it in this page, holds the row instead:
// data-hover-held keeps the hover look, and the row's own leave (closing its popover or card) waits for the pointer's
// next move in the page that is not on the row. Back on the row, its enter lets the hold go without a leave.
// Only the folder popover keeps a hold: a surface that takes the pointer away from the frame (the command bar, a menu,
// a dialog, Gmail's card with its message list) means the pointer may reach the page without crossing the frame
// again, so a leave while one shows is a real leave, one opening ends the hold, and so does the popover closing.
// The window going out of sight (a cross-profile switch covers it with another profile's window) or losing focus ends
// the hold too, and a leave while it is out of sight is a real leave: the pointer cannot reach this frame again.

import type { OverlaySurfaceState } from '../../../shared/state'
import { clu } from '../../common/clu'
import { stateMirror } from '../../common/store'

interface Held {
  el: HTMLElement
  left: () => void
  onMove: (e: Event) => void
  onAway: () => void
  unsubscribe: () => void
}

let held: Held | null = null

const HELD_ATTR = 'data-hover-held'

function surfaces(): OverlaySurfaceState[] {
  const id = clu().windowId
  return (id ? stateMirror().get().windows[id]?.overlay?.surfaces : undefined) ?? []
}

/** A surface over the window that takes the pointer from the frame, other than the folder popover. */
export function takesPointer(s: OverlaySurfaceState): boolean {
  if (s.layer !== 'passive') return true
  if (s.surface !== 'tab-hover') return false
  const props = s.props as { kind?: unknown; mailItems?: unknown } | null
  return props?.kind === 'mail' && Array.isArray(props.mailItems) && props.mailItems.length > 0
}

const peekShown = (list: OverlaySurfaceState[]) => list.some((s) => s.surface === 'folder-peek')

function unhold(): Held | null {
  const h = held
  if (!h) return null
  held = null
  document.removeEventListener('pointerover', h.onMove, true)
  document.removeEventListener('pointermove', h.onMove, true)
  document.removeEventListener('visibilitychange', h.onAway)
  window.removeEventListener('blur', h.onAway)
  h.unsubscribe()
  h.el.removeAttribute(HELD_ATTR)
  return h
}

/** The held row's leave runs now (the pointer is on something else, or another row took the hover). */
function release(): void {
  unhold()?.left()
}

/** A leave with the pointer still on the row: no element of the page under it and its point inside the row's box. */
export function stillOnRow(e: { clientX: number; clientY: number; relatedTarget: EventTarget | null }, el: HTMLElement): boolean {
  // React gives a leave to nothing the window as its related target.
  if (e.relatedTarget instanceof Node) return false
  if (!Number.isFinite(e.clientX) || !Number.isFinite(e.clientY)) return false
  const r = el.getBoundingClientRect()
  return r.width > 0 && r.height > 0 && e.clientX >= r.left && e.clientX < r.right && e.clientY >= r.top && e.clientY < r.bottom
}

/** The pointer entered `el`: a hold on it ends without its leave, a hold on another row ends with that row's leave. */
export function rowHoverEnter(el: HTMLElement): void {
  if (!held) return
  if (held.el === el) unhold()
  else release()
}

/** The row's pointerleave: `left` runs now when the pointer moved off, or once it does when the leave held the row. */
export function rowHoverLeave(e: { clientX: number; clientY: number; relatedTarget: EventTarget | null; currentTarget: HTMLElement }, left: () => void): void {
  const el = e.currentTarget
  if (held && held.el !== el) release()
  const now = surfaces()
  if (!stillOnRow(e, el) || now.some(takesPointer) || document.visibilityState === 'hidden') {
    unhold()
    left()
    return
  }
  unhold()
  const onMove = (ev: Event) => {
    if (ev.target instanceof Node && el.isConnected && el.contains(ev.target)) return
    release()
  }
  // A covering surface opening, or the folder popover that was showing closing, ends the hold with the row's leave.
  let peek = peekShown(now)
  const unsubscribe = stateMirror().subscribe(() => {
    const list = surfaces()
    if (list.some(takesPointer) || (peek && !peekShown(list))) release()
    else peek = peekShown(list)
  })
  held = { el, left, onMove, onAway: release, unsubscribe }
  el.setAttribute(HELD_ATTR, '')
  document.addEventListener('pointerover', onMove, true)
  document.addEventListener('pointermove', onMove, true)
  document.addEventListener('visibilitychange', release)
  window.addEventListener('blur', release)
}

/** Ends a hold without its leave (a press on the row, a test's cleanup). */
export function rowHoverReset(): void {
  unhold()
}
