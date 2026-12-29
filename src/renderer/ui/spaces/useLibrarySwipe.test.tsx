// The Library's touch count started at the window's first render, so the first wheel event after a swipe
// opened the Library read as a touch, ended the opening swipe's cooldown and let its momentum start a stale drag.
import { renderHook } from '@testing-library/react'
import { afterEach, describe, expect, it, vi } from 'vitest'
import { initialSwipe, sharedSwipe, SWIPE } from './swipeReducer'
import { CLOSE_WAIT_MS, useLibrarySwipe } from './useLibrarySwipe'

const mirror = vi.hoisted(() => ({ touches: 0 }))
const snapshot = () => ({ windows: { w1: { wheel: { phased: true, lifts: 0, touches: mirror.touches } } } })

vi.mock('../../common/useCluState', () => ({
  useWindowId: () => 'w1',
  useCluState: (select: (s: unknown) => unknown) => select(snapshot()),
}))
const stable = { get: snapshot }
vi.mock('../../common/store', () => ({ stateMirror: () => stable }))
vi.mock('../../common/clu', () => ({ clu: () => ({ archive: { close: () => Promise.resolve() } }) }))

function wheel(el: HTMLElement, dx: number) {
  el.dispatchEvent(new WheelEvent('wheel', { deltaX: dx, cancelable: true }))
}

afterEach(() => {
  sharedSwipe.state = initialSwipe()
  mirror.touches = 0
})

describe('useLibrarySwipe touches', () => {
  it('swallows the opening swipe momentum, and the next touch still ends the cooldown', () => {
    const el = document.createElement('nav')
    const ref = { current: el }
    mirror.touches = 1
    const view = renderHook(({ active }) => useLibrarySwipe(ref, active), { initialProps: { active: false } })
    // The swipe that opens the Library touched (after the sidebar mounted) and released into a cooldown.
    mirror.touches = 2
    const now = performance.now()
    sharedSwipe.state = { ...initialSwipe(), phase: 'cooldown', until: now + SWIPE.cooldownMs, lastAt: now }
    view.rerender({ active: true })
    // Its momentum (fingers moved right: deltaX < 0) reaches the Library nav, well past the 12 px lock.
    for (let i = 0; i < 8; i++) wheel(el, -30)
    expect(sharedSwipe.state.phase).toBe('cooldown')
    expect(el.dataset.swipe).toBeUndefined()
    // A new touch (the swipe that closes the Library) ends the cooldown at once.
    mirror.touches = 3
    wheel(el, 4)
    expect(sharedSwipe.state.phase).not.toBe('cooldown')
    view.unmount()
  })

  it('brings the Library back when its close never lands, instead of leaving it slid out of sight', () => {
    vi.useFakeTimers()
    const el = document.createElement('nav')
    el.getBoundingClientRect = () => ({ width: 260 }) as DOMRect
    const cancelled = vi.fn()
    const slides: string[] = []
    el.animate = ((frames: Keyframe[]) => (slides.push(String(frames.at(-1)?.transform)), { finished: Promise.resolve(), cancel: cancelled, currentTime: 0 })) as unknown as typeof el.animate
    const ref = { current: el }
    const view = renderHook(() => useLibrarySwipe(ref, true))
    mirror.touches += 1
    for (let i = 0; i < 6; i++) wheel(el, 30)
    expect(el.dataset.swipe).toBe('dragging')
    // The drag's own idle end commits; the stub's close answers and changes nothing.
    vi.advanceTimersByTime(SWIPE.lostLiftMs + 100)
    expect(slides).toEqual(['translateX(-260px)'])
    expect(sharedSwipe.exit).not.toBeNull()
    vi.advanceTimersByTime(CLOSE_WAIT_MS + 1000)
    expect(slides).toEqual(['translateX(-260px)', 'translateX(0)'])
    expect(cancelled).toHaveBeenCalled()
    expect(el.style.transform).toBe('')
    expect(sharedSwipe.exit).toBeNull()
    view.unmount()
    vi.useRealTimers()
  })
})
