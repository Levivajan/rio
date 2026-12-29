import { describe, expect, it } from 'vitest'
import { PEEK_SWIPE_CLOSE, peekSwipe } from './peek-swipe'

/** Fires `n` events of (dx, dy) 16 ms apart from `at`; which of them closed. */
function run(swipe: ReturnType<typeof peekSwipe>, n: number, dx: number, dy: number, at = 0): number[] {
  return Array.from({ length: n }, (_, i) => (swipe(dx, dy, at + i * 16).close ? i : -1)).filter((i) => i >= 0)
}

describe('peekSwipe', () => {
  it('closes once, when the fingers have gone far enough to the right', () => {
    const closed = run(peekSwipe(), 60, -10, 1)
    expect(closed).toEqual([Math.ceil(PEEK_SWIPE_CLOSE / 10) - 1])
  })

  it('a swipe to the left, a scroll, and a swipe that starts either way close nothing', () => {
    expect(run(peekSwipe(), 60, 10, 0)).toEqual([])
    expect(run(peekSwipe(), 60, 0, 20)).toEqual([])
    const scrolled = peekSwipe()
    run(scrolled, 3, 0, 20)
    expect(run(scrolled, 60, -10, 0, 48)).toEqual([])
  })

  it('short swipes with a pause between them do not add up', () => {
    const swipe = peekSwipe()
    expect(run(swipe, 10, -10, 0)).toEqual([])
    expect(run(swipe, 10, -10, 0, 1000)).toEqual([])
    expect(run(swipe, 20, -10, 0, 2000)).toHaveLength(1)
  })

  it('the card follows the fingers to the right only, and never past its place', () => {
    const swipe = peekSwipe()
    expect([-3, -10, -20, 13, 60].map((dx, i) => swipe(dx, 0, i * 16).x)).toEqual([0, 13, 33, 20, 0])
    const scroll = peekSwipe()
    expect([0, 1, 2].map((i) => scroll(-2, 20, i * 16).x)).toEqual([0, 0, 0])
  })

  it('swinging back to the left takes the travel back, and junk is ignored', () => {
    const swipe = peekSwipe()
    run(swipe, 10, -10, 0)
    run(swipe, 10, 10, 0, 160)
    expect(swipe(Number.NaN, 0, 330)).toEqual({ x: 0, close: false })
    expect(run(swipe, 14, -10, 0, 330)).toEqual([])
  })
})
