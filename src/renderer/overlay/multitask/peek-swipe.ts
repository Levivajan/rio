// The two-finger swipe that closes a Peek: over the page around the card (the card's own page scrolls), fingers moving
// to the right. The card follows them. The wheel has no lift, so the swipe closes as soon as it has gone far enough, and
// one that stops short goes back once the fingers rest. Natural scrolling is
// assumed, as in the sidebar's space swipe: fingers to the right give a negative deltaX.

/** How far the fingers go to the right before the Peek closes, in px. */
export const PEEK_SWIPE_CLOSE = 152
/** Travel before a swipe shows whether it is sideways. */
const SLOP = 6
/** A pause this long ends the swipe: the card goes back, and the next event starts a new one. */
export const PEEK_SWIPE_GAP_MS = 150

/** Where the card is now, in px to the right of its place, and whether the swipe closes the Peek (once per swipe). */
export interface PeekSwipeStep { x: number; close: boolean }
/** Feeds one wheel event at `time` (ms). */
export type PeekSwipe = (deltaX: number, deltaY: number, time: number) => PeekSwipeStep

export function peekSwipe(): PeekSwipe {
  let last = -Infinity
  let x = 0
  let y = 0
  let state: 'undecided' | 'right' | 'ignored' = 'undecided'
  const at = (): number => (state === 'right' ? Math.max(0, x) : 0)
  return (deltaX, deltaY, time) => {
    if (!Number.isFinite(deltaX) || !Number.isFinite(deltaY)) return { x: at(), close: false }
    if (time - last > PEEK_SWIPE_GAP_MS) {
      x = y = 0
      state = 'undecided'
    }
    last = time
    if (state === 'ignored') return { x: 0, close: false }
    x -= deltaX
    y += deltaY
    if (state === 'undecided' && Math.hypot(x, y) >= SLOP) state = x > 0 && x > 1.2 * Math.abs(y) ? 'right' : 'ignored'
    if (state !== 'right' || x < PEEK_SWIPE_CLOSE) return { x: at(), close: false }
    // The rest of the swipe, its momentum included, closes nothing more.
    state = 'ignored'
    return { x, close: true }
  }
}
