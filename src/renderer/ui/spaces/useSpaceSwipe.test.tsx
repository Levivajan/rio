// A touch ended the cooldown even while the last commit's switch had not landed, so a drag could begin
// that the switch then abandoned (the second swipe was dropped and the settle cut short). The touch now waits for
// the switch and still ends the cooldown once it lands.
import { act, renderHook } from '@testing-library/react'
import { afterEach, describe, expect, it, vi } from 'vitest'
import { initialSwipe, sharedSwipe } from './swipeReducer'
import { getSwipeCover } from '../theme/swipeBlend'
import { sendSettled, useSpaceSwipe } from './useSpaceSwipe'

const mirror = vi.hoisted(() => ({ touches: 0, lifts: 0, turns: 0, sent: [] as string[], ends: [] as unknown[], fades: [] as number[], reply: Promise.resolve() as Promise<unknown>, begins: [] as number[], settings: {} as Record<string, unknown> }))
const snapshot = () => ({
  settings: { global: mirror.settings },
  windows: { w1: { switchTurns: mirror.turns, wheel: { phased: true, lifts: mirror.lifts, touches: mirror.touches } } },
  // c belongs to another profile: a commit toward it settles here and hands off.
  spaces: { a: { profileId: 'p1' }, b: { profileId: 'p1' }, c: { profileId: 'p2' } }
})

const hover = vi.hoisted(() => ({ card: vi.fn(), folder: vi.fn(), row: vi.fn() }))
vi.mock('../tabs/hoverCard', () => ({ hoverLeave: hover.card }))
vi.mock('../tabs/folderPeek', () => ({ folderPeekCancel: hover.folder }))
vi.mock('../tabs/rowHover', () => ({ rowHoverReset: hover.row }))
vi.mock('../../common/useCluState', () => ({
  useWindowId: () => 'w1',
  useCluState: (select: (s: unknown) => unknown) => select(snapshot()),
}))
const stable = { get: snapshot }
vi.mock('../../common/store', () => ({ stateMirror: () => stable }))
vi.mock('../../common/clu', () => ({
  clu: () => ({
    spaces: { swipe: (p: { phase: string; dx: number; spaceId?: string }) => (mirror.sent.push(p.phase), p.phase === 'end' && mirror.ends.push(p.spaceId), p.phase === 'fade' && mirror.fades.push(p.dx), p.phase === 'begin' && mirror.begins.push(p.dx), p.phase === 'end' ? mirror.reply : Promise.resolve()) },
    archive: { open: () => Promise.resolve() }
  })
}))

afterEach(() => {
  sharedSwipe.state = initialSwipe()
  mirror.touches = 0
  mirror.lifts = 0
  mirror.turns = 0
  mirror.sent = []
  mirror.ends = []
  mirror.fades = []
  mirror.begins = []
  mirror.settings = {}
  mirror.reply = Promise.resolve()
  vi.clearAllMocks()
})

describe('useSpaceSwipe touches', () => {
  it('holds a touch until the commit switch lands, then ends the cooldown with it', () => {
    const root = document.createElement('nav')
    root.className = 'clu-sidebar'
    root.dataset.mode = 'main'
    const slider = document.createElement('div')
    root.append(slider)
    slider.getBoundingClientRect = () => ({ width: 240 }) as DOMRect
    const ref = { current: slider }
    const view = renderHook(({ spaceId }) => useSpaceSwipe(ref, spaceId, ['a', 'b', 'c']), { initialProps: { spaceId: 'a' } })
    const wheel = (dx: number) => act(() => void root.dispatchEvent(new WheelEvent('wheel', { deltaX: dx, cancelable: true })))
    // Fingers left (deltaX > 0) past the commit fraction, then lift: a commit to b.
    mirror.touches = 1
    for (let i = 0; i < 8; i++) wheel(30)
    expect(view.result.current.view?.mode).toBe('dragging')
    mirror.lifts = 1
    view.rerender({ spaceId: 'a' })
    expect(view.result.current.view?.mode).toBe('committing')
    expect(sharedSwipe.state.phase).toBe('cooldown')
    // The next swipe touches before b's patch lands: its events stay in the cooldown.
    mirror.touches = 2
    for (let i = 0; i < 8; i++) wheel(30)
    expect(sharedSwipe.state.phase).toBe('cooldown')
    // b lands and the slider settles: the held touch now ends the cooldown and the swipe follows the fingers.
    view.rerender({ spaceId: 'b' })
    act(() => view.result.current.settled())
    for (let i = 0; i < 8; i++) wheel(30)
    expect(view.result.current.view?.mode).toBe('dragging')
    view.unmount()
  })

  it('covers the page card from the drag\'s begin until the strip rests', () => {
    const root = document.createElement('nav')
    root.className = 'clu-sidebar'
    root.dataset.mode = 'main'
    const slider = document.createElement('div')
    root.append(slider)
    slider.getBoundingClientRect = () => ({ width: 240 }) as DOMRect
    const ref = { current: slider }
    const view = renderHook(() => useSpaceSwipe(ref, 'a', ['a', 'b', 'c']))
    expect(getSwipeCover()).toBe(false)
    mirror.touches = 1
    for (let i = 0; i < 4; i++) act(() => void root.dispatchEvent(new WheelEvent('wheel', { deltaX: 30, cancelable: true })))
    expect(view.result.current.view?.mode).toBe('dragging')
    expect(getSwipeCover()).toBe(true)
    // The slider's spring back or settle ends with settled: the page shows again.
    act(() => sendSettled())
    expect(getSwipeCover()).toBe(false)
    view.unmount()
  })

  it('a hand-off parked by a switch turn while the window stays on screen shows the page again', () => {
    const root = document.createElement('nav')
    root.className = 'clu-sidebar'
    root.dataset.mode = 'main'
    const slider = document.createElement('div')
    root.append(slider)
    slider.getBoundingClientRect = () => ({ width: 240 }) as DOMRect
    const ref = { current: slider }
    const view = renderHook(() => useSpaceSwipe(ref, 'b', ['a', 'b', 'c']))
    mirror.touches = 1
    for (let i = 0; i < 8; i++) act(() => void root.dispatchEvent(new WheelEvent('wheel', { deltaX: 30, cancelable: true })))
    mirror.lifts = 1
    view.rerender()
    expect(view.result.current.view).toMatchObject({ mode: 'committing', peer: 'c', cross: true })
    act(() => view.result.current.handOff())
    expect(mirror.sent).toContain('end')
    // A newer fade targets this window (full screen, or a switch back): it stays on screen, and its page shows now
    // instead of at the cover's 8 s cap.
    mirror.turns = 1
    view.rerender()
    expect(view.result.current.view).toBeNull()
    expect(mirror.sent.at(-1)).toBe('settled')
    expect(getSwipeCover()).toBe(false)
    view.unmount()
  })

  it('fades the page out with the fingers, never at the drag\'s first frame', () => {
    const root = document.createElement('nav')
    root.className = 'clu-sidebar'
    root.dataset.mode = 'main'
    const slider = document.createElement('div')
    root.append(slider)
    slider.getBoundingClientRect = () => ({ width: 240 }) as DOMRect
    const ref = { current: slider }
    const view = renderHook(() => useSpaceSwipe(ref, 'a', ['a', 'b', 'c']))
    mirror.touches = 1
    for (let i = 0; i < 10; i++) act(() => void root.dispatchEvent(new WheelEvent('wheel', { deltaX: 8, cancelable: true })))
    expect(view.result.current.view?.mode).toBe('dragging')
    // The swipe's width is the panel plus the gap: 256.
    expect(view.result.current.view?.width).toBe(256)
    expect(mirror.sent[0]).toBe('begin')
    // The rows slide away under a pointer that never moved: their hover card and folder popover go once, as it starts.
    for (const gone of Object.values(hover)) expect(gone).toHaveBeenCalledTimes(1)
    expect(mirror.fades.length).toBeGreaterThan(2)
    // Each fade follows the travel: the first is nearly opaque, and they only go down while the fingers go on.
    expect(mirror.fades[0]).toBeGreaterThan(0.6)
    for (let i = 1; i < mirror.fades.length; i++) expect(mirror.fades[i]).toBeLessThan(mirror.fades[i - 1] as number)
    for (let i = 0; i < 10; i++) act(() => void root.dispatchEvent(new WheelEvent('wheel', { deltaX: 8, cancelable: true })))
    expect(mirror.fades.at(-1)).toBe(0)
    // Past a quarter of the step the page is out; more travel sends nothing more.
    const count = mirror.fades.length
    act(() => void root.dispatchEvent(new WheelEvent('wheel', { deltaX: 8, cancelable: true })))
    expect(mirror.fades.length).toBe(count)
    // The commit: the browser holds the next page itself; the frame sends no fade after the end.
    mirror.lifts = 1
    view.rerender()
    expect(view.result.current.view?.mode).toBe('committing')
    expect(mirror.sent.at(-1)).toBe('end')
    view.unmount()
  })

  it('names the space the strip shows as it commits, in the same profile and across profiles', () => {
    const root = document.createElement('nav')
    root.className = 'clu-sidebar'
    root.dataset.mode = 'main'
    const slider = document.createElement('div')
    root.append(slider)
    slider.getBoundingClientRect = () => ({ width: 240 }) as DOMRect
    const ref = { current: slider }
    const view = renderHook(({ spaceId }) => useSpaceSwipe(ref, spaceId, ['a', 'b', 'c']), { initialProps: { spaceId: 'a' } })
    const swipe = () => {
      mirror.touches += 1
      for (let i = 0; i < 8; i++) act(() => void root.dispatchEvent(new WheelEvent('wheel', { deltaX: 30, cancelable: true })))
      mirror.lifts += 1
    }
    swipe()
    view.rerender({ spaceId: 'a' })
    expect(view.result.current.view).toMatchObject({ mode: 'committing', peer: 'b' })
    expect(mirror.ends).toEqual(['b'])
    view.rerender({ spaceId: 'b' })
    act(() => view.result.current.settled())
    swipe()
    view.rerender({ spaceId: 'b' })
    act(() => view.result.current.handOff())
    expect(mirror.ends).toEqual(['b', 'c'])
    view.unmount()
  })

  it('waits for a busy browser at the neighbour, and springs back once it answers with no switch', async () => {
    vi.useFakeTimers({ toFake: ['setTimeout', 'clearTimeout'] })
    try {
      let answer: () => void = () => undefined
      mirror.reply = new Promise<void>((r) => (answer = r))
      const root = document.createElement('nav')
      root.className = 'clu-sidebar'
      root.dataset.mode = 'main'
      const slider = document.createElement('div')
      root.append(slider)
      slider.getBoundingClientRect = () => ({ width: 240 }) as DOMRect
      const ref = { current: slider }
      const view = renderHook(() => useSpaceSwipe(ref, 'a', ['a', 'b', 'c']))
      mirror.touches = 1
      for (let i = 0; i < 8; i++) act(() => void root.dispatchEvent(new WheelEvent('wheel', { deltaX: 30, cancelable: true })))
      mirror.lifts = 1
      view.rerender()
      await act(() => vi.advanceTimersByTimeAsync(3000))
      expect(view.result.current.view?.mode).toBe('committing')
      answer()
      await act(() => vi.advanceTimersByTimeAsync(400))
      expect(view.result.current.view?.mode).toBe('committing')
      await act(() => vi.advanceTimersByTimeAsync(200))
      expect(view.result.current.view?.mode).toBe('springing')
      view.unmount()
    } finally {
      vi.useRealTimers()
    }
  })

  const swipe = (order: string[], dx: number) => {
    const root = document.createElement('nav')
    root.className = 'clu-sidebar'
    root.dataset.mode = 'main'
    const slider = document.createElement('div')
    root.append(slider)
    slider.getBoundingClientRect = () => ({ width: 240 }) as DOMRect
    const ref = { current: slider }
    const view = renderHook(() => useSpaceSwipe(ref, 'b', order))
    mirror.touches = 1
    const events = Array.from({ length: 6 }, () => new WheelEvent('wheel', { deltaX: dx, cancelable: true }))
    for (const e of events) act(() => void root.dispatchEvent(e))
    const mode = view.result.current.view?.mode
    view.unmount()
    return { mode, prevented: events.some((e) => e.defaultPrevented) }
  }

  it('tells the browser which way a swipe sets off, so the trackpad ticks only toward a space that is there', () => {
    swipe(['a', 'b', 'c'], 30)
    expect(mirror.begins).toEqual([1])
  })

  it('says 0 when no space is that way', () => {
    swipe(['b', 'c'], -30)
    expect(mirror.begins).toEqual([0])
  })

  it('leaves the wheel alone while Swipe between spaces is off', () => {
    mirror.settings = { 'spaces.swipe': false }
    expect(swipe(['a', 'b', 'c'], 30)).toEqual({ mode: undefined, prevented: false })
    expect(mirror.sent).toEqual([])
  })
})
