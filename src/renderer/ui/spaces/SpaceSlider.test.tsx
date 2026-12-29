// A key or click switch that replaced a same-profile commit's settle never sent settled, so the browser kept the
// page covered until the cover's 8 s cap.
import { act, render } from '@testing-library/react'
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest'
import { defaultSpaceState, defaultState, defaultWindowState, type CluState } from '../../../shared/state'
import type { SpaceTheme } from '../../../shared/theme/types'
import { stubClu } from '../../../test-utils/stubClu'
import { setStateMirrorForTest, stateMirror } from '../../common/store'
import { SpaceSlider } from './SpaceSlider'
import type { SwipeView } from './useSpaceSwipe'

const WIN = '00000000-0000-4000-8000-000000000001'
const HOME = '00000000-0000-4000-8000-000000000002'
const WORK = '00000000-0000-4000-8000-000000000003'
const PLAY = '00000000-0000-4000-8000-000000000004'
const P1 = '00000000-0000-4000-8000-000000000011'

let swipe: SwipeView | null = null
// The swipes begun so far (useSpaceSwipe's send('begin')).
let begun = 0
const settledSent = vi.hoisted(() => vi.fn())
vi.mock(import('./useSpaceSwipe'), async (importOriginal) => ({
  ...(await importOriginal()),
  sendSettled: settledSent,
  swipeGeneration: () => begun,
  useSpaceSwipe: () => ({ view: swipe, settled: () => undefined, dropped: () => undefined, springBack: () => undefined, handOff: () => undefined })
}))

const pastel: SpaceTheme = { colors: [{ h: 330, s: 0.95 }], intensity: 0.5, grain: 0 }
const deep: SpaceTheme = { colors: [{ h: 240, s: 0 }], intensity: 0.5, grain: 0 }

function state(isPrivate = false): CluState {
  const space = (id: string, name: string, theme: SpaceTheme | null = null) => ({
    ...defaultSpaceState({ id, name, icon: { kind: 'letter' }, color: 'blue', profileId: P1, ephemeral: false }),
    theme
  })
  const base = defaultState()
  return {
    ...base,
    rev: 1,
    app: { ...base.app, appearance: { ...base.app.appearance, resolved: 'light' } },
    windows: { [WIN]: defaultWindowState({ id: WIN, kind: 'main', private: isPrivate, activeSpaceId: HOME }) },
    spaceOrder: [HOME, WORK, PLAY],
    spaces: { [HOME]: space(HOME, 'Home', pastel), [WORK]: space(WORK, 'Work', deep), [PLAY]: space(PLAY, 'Play') }
  }
}

beforeEach(() => {
  // A slide that never ends by itself, so the test decides what replaces it.
  HTMLElement.prototype.animate = vi.fn(() => ({ finished: new Promise(() => undefined), cancel: () => undefined, currentTime: 0 }) as unknown as Animation)
  settledSent.mockClear()
  swipe = null
  begun = 1
  const stub = stubClu()
  window.clu = { ...stub.clu, windowId: WIN }
  setStateMirrorForTest(null)
  stateMirror()
  act(() => stub.push({ kind: 'snapshot', rev: 1, state: state() }))
})
afterEach(() => {
  delete (HTMLElement.prototype as Partial<HTMLElement>).animate
})

describe('SpaceSlider settle', () => {
  it('a click switch that replaces a swipe\'s settle shows the page again at once', () => {
    swipe = { mode: 'committing', travel: 120, width: 256, peer: WORK, at: performance.now() }
    const view = render(<SpaceSlider spaceId={HOME}><div /></SpaceSlider>)
    // The swipe's switch lands: the panels carry on from where the fingers left them, and the swipe's view ends.
    view.rerender(<SpaceSlider spaceId={WORK}><div /></SpaceSlider>)
    swipe = null
    view.rerender(<SpaceSlider spaceId={WORK}><div /></SpaceSlider>)
    expect(view.container.querySelector('[data-outgoing]')?.getAttribute('data-space-panel')).toBe(HOME)
    expect(settledSent).not.toHaveBeenCalled()
    // A space dot or Ctrl+3 before the settle ended: its own slide replaces it, and the page is uncovered now.
    view.rerender(<SpaceSlider spaceId={PLAY}><div /></SpaceSlider>)
    expect(view.container.querySelector('[data-outgoing]')?.getAttribute('data-space-panel')).toBe(WORK)
    expect(settledSent).toHaveBeenCalledTimes(1)
    // The click's own slide sends nothing when it ends.
    view.unmount()
    expect(settledSent).toHaveBeenCalledTimes(1)
  })

  it('a drag that takes over a swipe\'s settle keeps its cover until its own settle ends', () => {
    swipe = { mode: 'committing', travel: 120, width: 256, peer: WORK, at: performance.now() }
    const view = render(<SpaceSlider spaceId={HOME}><div /></SpaceSlider>)
    view.rerender(<SpaceSlider spaceId={WORK}><div /></SpaceSlider>)
    swipe = null
    view.rerender(<SpaceSlider spaceId={WORK}><div /></SpaceSlider>)
    expect(view.container.querySelector('[data-outgoing]')?.getAttribute('data-space-panel')).toBe(HOME)
    // The fingers touch down again before the settle ends: the new drag has sent begin and drops the settle.
    begun += 1
    swipe = { mode: 'dragging', travel: 40, width: 256, peer: PLAY }
    view.rerender(<SpaceSlider spaceId={WORK}><div /></SpaceSlider>)
    expect(view.container.querySelector('[data-outgoing]')).toBeNull()
    expect(settledSent).not.toHaveBeenCalled()
    // That drag commits and its switch lands: its own settle runs, and only its end uncovers the page.
    swipe = { mode: 'committing', travel: 120, width: 256, peer: PLAY, at: performance.now() }
    view.rerender(<SpaceSlider spaceId={WORK}><div /></SpaceSlider>)
    view.rerender(<SpaceSlider spaceId={PLAY}><div /></SpaceSlider>)
    swipe = null
    view.rerender(<SpaceSlider spaceId={PLAY}><div /></SpaceSlider>)
    expect(view.container.querySelector('[data-outgoing]')?.getAttribute('data-space-panel')).toBe(WORK)
    expect(settledSent).not.toHaveBeenCalled()
    view.unmount()
    expect(settledSent).toHaveBeenCalledTimes(1)
  })

  it('each pane wears its own space\'s colors, so a dark space swipes in with its light text', () => {
    swipe = { mode: 'dragging', travel: 64, width: 256, peer: WORK }
    const view = render(<SpaceSlider spaceId={HOME}><div /></SpaceSlider>)
    const pane = (id: string) => view.container.querySelector<HTMLElement>(`[data-space-panel="${id}"]`)
    // A pastel space in light mode: the light set with its own near-black ink; the deep neighbour: the dark set.
    expect(pane(HOME)?.dataset.chrome).toBe('light')
    expect(pane(HOME)?.style.getPropertyValue('--ink')).toMatch(/^#/)
    expect(pane(HOME)?.style.getPropertyValue('--tint')).toMatch(/^#/)
    expect(pane(WORK)?.dataset.chrome).toBe('dark')
    expect(pane(WORK)?.style.getPropertyValue('--ink')).toBe('')
    expect(pane(WORK)?.style.getPropertyValue('--accent')).not.toBe('')
    view.unmount()
  })

  it('a private window keeps its one dark set on every pane', () => {
    const stub = stubClu()
    window.clu = { ...stub.clu, windowId: WIN }
    setStateMirrorForTest(null)
    stateMirror()
    act(() => stub.push({ kind: 'snapshot', rev: 1, state: state(true) }))
    const view = render(<SpaceSlider spaceId={HOME}><div /></SpaceSlider>)
    expect(view.container.querySelector('[data-chrome]')).toBeNull()
    view.unmount()
  })
})
