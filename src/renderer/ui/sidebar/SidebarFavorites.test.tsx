// The favorites belong to the profile, so a space switch (a swipe, Ctrl+1..9, a dot) slides only the space's
// own section. One strip sits outside the slider; it never doubles mid-swipe and changes at the switch to another profile.
import { act, render } from '@testing-library/react'
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest'
import { defaultSpaceState, defaultState, defaultTabState, defaultWindowState, type CluState, type TabState } from '../../../shared/state'
import { stubClu } from '../../../test-utils/stubClu'
import { setStateMirrorForTest, stateMirror } from '../../common/store'
import type { SwipeView } from '../spaces/useSpaceSwipe'
import { Sidebar } from './Sidebar'

const WIN = '00000000-0000-4000-8000-000000000001'
const HOME = '00000000-0000-4000-8000-000000000002'
const WORK = '00000000-0000-4000-8000-000000000003'
const OTHER = '00000000-0000-4000-8000-000000000004'
const P1 = '00000000-0000-4000-8000-000000000011'
const P2 = '00000000-0000-4000-8000-000000000012'
const A = '00000000-0000-4000-8000-00000000000a'
const B = '00000000-0000-4000-8000-00000000000b'
const C = '00000000-0000-4000-8000-00000000000c'

// The swipe the slider sees: set per test, so a frame mid-swipe can be checked without trackpad events.
let swipe: SwipeView | null = null
vi.mock(import('../spaces/useSpaceSwipe'), async (importOriginal) => ({
  ...(await importOriginal()),
  useSpaceSwipe: () => ({ view: swipe, settled: () => undefined, dropped: () => undefined, springBack: () => undefined, handOff: () => undefined })
}))

function state(active: string): CluState {
  const tab = (id: string, profileId: string, title: string): TabState => defaultTabState({ id, profileId, spaceId: null, section: 'favorite', url: 'https://example.com/', title })
  const space = (id: string, name: string, profileId: string) => defaultSpaceState({ id, name, icon: { kind: 'letter' }, color: 'blue', profileId, ephemeral: false })
  return {
    ...defaultState(),
    rev: 1,
    windows: { [WIN]: defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: active }) },
    spaceOrder: [HOME, WORK, OTHER],
    spaces: { [HOME]: space(HOME, 'Home', P1), [WORK]: space(WORK, 'Work', P1), [OTHER]: space(OTHER, 'Other', P2) },
    tabs: { [A]: tab(A, P1, 'Mail'), [B]: tab(B, P1, 'Calendar'), [C]: tab(C, P2, 'Docs') },
    favorites: { [P1]: [A, B], [P2]: [C] }
  }
}

function mount(active: string) {
  const stub = stubClu()
  window.clu = { ...stub.clu, windowId: WIN }
  setStateMirrorForTest(null)
  stateMirror()
  // The window opens on its spaces (a snapshot after the first render reads as a new space and shows its card).
  act(() => stub.push({ kind: 'snapshot', rev: 1, state: state(active) }))
  const view = render(<Sidebar mode="main" />)
  const strips = () => [...view.container.querySelectorAll<HTMLElement>('.clu-favorites')]
  const tiles = () => [...view.container.querySelectorAll<HTMLElement>('.clu-favorite[data-tab-id]')].map((el) => el.dataset.tabId)
  const panels = () => [...view.container.querySelectorAll<HTMLElement>('.clu-space-panel')]
  return { stub, view, strips, tiles, panels }
}

beforeEach(() => {
  vi.stubGlobal('ResizeObserver', class { observe() {} unobserve() {} disconnect() {} })
  // A slide that never ends, so the frame is held mid-switch (jsdom has no Web Animations).
  HTMLElement.prototype.animate = vi.fn(() => ({ finished: new Promise(() => undefined), cancel: () => undefined, currentTime: 0 }) as unknown as Animation)
  swipe = null
})
afterEach(() => {
  vi.unstubAllGlobals()
  delete (HTMLElement.prototype as Partial<HTMLElement>).animate
})

describe('Sidebar favorites during a space switch (issue #3)', () => {
  it('mid-swipe between spaces of one profile: both panels slide, one favorites strip stays outside them', () => {
    swipe = { mode: 'dragging', travel: -120, width: 240, peer: WORK }
    const { strips, tiles, panels } = mount(HOME)
    expect(panels().map((p) => p.dataset.spacePanel)).toEqual([HOME, WORK])
    expect(strips()).toHaveLength(1)
    expect(strips()[0]?.closest('.clu-space-slider')).toBeNull()
    for (const p of panels()) expect(p.querySelector('.clu-favorites')).toBeNull()
    expect(tiles()).toEqual([A, B])
  })

  it('mid-swipe toward a space of another profile: both sidebars side by side, each with its own favorites', () => {
    swipe = { mode: 'dragging', travel: 120, width: 240, peer: OTHER, cross: true }
    const { strips, tiles, panels, view } = mount(WORK)
    expect(panels().map((p) => p.dataset.spacePanel)).toEqual([WORK, OTHER])
    // The window's profile's strip outside the slider, the neighbour's own strip inside its panel.
    expect(strips()).toHaveLength(2)
    expect(strips()[0]?.closest('.clu-space-slider')).toBeNull()
    const peer = panels()[1]
    expect(peer?.dataset.cross).toBe('true')
    expect([...(peer?.querySelectorAll<HTMLElement>('.clu-favorite[data-tab-id]') ?? [])].map((el) => el.dataset.tabId)).toEqual([C])
    expect(tiles()).toEqual([A, B, C])
    expect(view.container.querySelector('.clu-space-slider')?.getAttribute('data-cross')).toBe('true')
  })

  it('held for the swap to another profile: only the neighbour shows, as the other window draws it, no tail of this space', () => {
    swipe = { mode: 'committing', travel: 240, width: 240, peer: OTHER, cross: true, handedOff: true }
    const { strips, panels } = mount(WORK)
    expect(panels().map((p) => p.dataset.spacePanel)).toEqual([WORK, OTHER])
    expect(panels()[0]?.style.visibility).toBe('hidden')
    expect(panels()[1]?.style.visibility).toBe('')
    // The window's own favorites rest off the strip and hide; the neighbour's own grid shows.
    expect(strips()[0]?.style.visibility).toBe('hidden')
    expect(strips()[1]?.style.visibility).toBe('')
  })

  it('a commit to another profile fades this space out over the settle\'s tail; one in the profile only slides', () => {
    swipe = { mode: 'committing', travel: 150, width: 240, peer: OTHER, cross: true, at: performance.now() }
    mount(WORK)
    const frames = vi.mocked(HTMLElement.prototype.animate).mock.calls.map(([k]) => k as Keyframe[])
    const faded = frames.filter((k) => k.some((f) => f.opacity === 0))
    // This space's panel and the window's favorites, never the neighbour.
    expect(faded).toHaveLength(2)
    for (const k of faded) expect(k[0]?.opacity).toBe(1)
    vi.mocked(HTMLElement.prototype.animate).mockClear()
    swipe = { mode: 'committing', travel: 150, width: 240, peer: HOME, at: performance.now() }
    mount(WORK)
    expect(vi.mocked(HTMLElement.prototype.animate).mock.calls.some(([k]) => (k as Keyframe[]).some((f) => 'opacity' in f))).toBe(false)
  })

  it('the neighbour of another profile draws its rows from spacePreviews, never from this profile\'s', () => {
    swipe = { mode: 'dragging', travel: 120, width: 240, peer: OTHER, cross: true }
    const D = '00000000-0000-4000-8000-00000000000d'
    const E = '00000000-0000-4000-8000-00000000000e'
    const base = state(WORK)
    const notes = defaultTabState({ id: D, profileId: P2, spaceId: OTHER, section: 'today', url: 'https://notes.example/', title: 'Notes' })
    const docs = defaultTabState({ id: C, profileId: P2, spaceId: null, section: 'favorite', url: 'https://docs.example/', title: 'Docs' })
    const pin = defaultTabState({ id: E, profileId: P2, spaceId: OTHER, section: 'pinned', url: 'https://pin.example/', title: 'Pinned row' })
    const { [C]: _gone, ...ownTabs } = base.tabs
    const stub = stubClu()
    window.clu = { ...stub.clu, windowId: WIN }
    setStateMirrorForTest(null)
    stateMirror()
    act(() =>
      stub.push({
        kind: 'snapshot',
        rev: 1,
        state: {
          ...base,
          tabs: ownTabs,
          favorites: { [P1]: [A, B] },
          spacePreviews: { [OTHER]: { profileId: P2, favorites: [C], pinned: [{ kind: 'tab', id: E }], today: [D], pinnedCollapsed: false, activeTabId: D, tabs: { [C]: docs, [D]: notes, [E]: pin }, folders: {}, groups: {} } }
        }
      })
    )
    const view = render(<Sidebar mode="main" />)
    const peer = view.container.querySelector<HTMLElement>('.clu-space-panel[data-peer]')
    expect(peer?.textContent).toContain('Notes')
    expect(peer?.textContent).toContain('Pinned row')
    expect(peer?.textContent).toContain('Other')
    expect(peer?.querySelector('.clu-favorite[data-tab-id]')?.getAttribute('data-tab-id')).toBe(C)
    // The window's own pane keeps its profile's rows; the preview's rows never show there.
    const own = view.container.querySelector<HTMLElement>('.clu-space-panel:not([data-peer])')
    expect(own?.textContent).not.toContain('Notes')
    expect(view.container.querySelectorAll('.clu-sidebar > .clu-favorites .clu-favorite[data-tab-id]')).toHaveLength(2)
  })

  it('the switch to another profile lands in the other window: this frame shows the new profile\'s favorites once', () => {
    const { stub, strips, tiles } = mount(WORK)
    act(() => stub.push({ kind: 'patch', rev: 2, ops: [{ op: 'set', path: ['windows', WIN, 'activeSpaceId'], value: OTHER }] }))
    expect(strips()).toHaveLength(1)
    expect(tiles()).toEqual([C])
  })

  it('a click or key switch to another profile\'s space changes the one strip in place, frame by frame', () => {
    const { stub, strips, tiles, panels } = mount(WORK)
    const strip = strips()[0]
    expect(tiles()).toEqual([A, B])
    act(() => stub.push({ kind: 'patch', rev: 2, ops: [{ op: 'set', path: ['windows', WIN, 'activeSpaceId'], value: OTHER }] }))
    // The same strip element, now with the other profile's tiles only; the leaving panel carries none.
    expect(strips()).toEqual([strip])
    expect(tiles()).toEqual([C])
    expect(panels().find((p) => p.dataset.outgoing === 'true')?.querySelector('.clu-favorite')).toBeNull()
    // And back: the first profile's tiles return to the same strip, never both sets at once.
    act(() => stub.push({ kind: 'patch', rev: 3, ops: [{ op: 'set', path: ['windows', WIN, 'activeSpaceId'], value: HOME }] }))
    expect(strips()).toEqual([strip])
    expect(tiles()).toEqual([A, B])
  })

  it('a click or key switch slides the leaving panel without a favorites copy', () => {
    const { stub, strips, panels } = mount(HOME)
    act(() => stub.push({ kind: 'patch', rev: 2, ops: [{ op: 'set', path: ['windows', WIN, 'activeSpaceId'], value: WORK }] }))
    const leaving = panels().find((p) => p.dataset.outgoing === 'true')
    expect(leaving?.dataset.spacePanel).toBe(HOME)
    expect(leaving?.querySelector('.clu-space-header, [data-space-id]')).not.toBeNull()
    expect(leaving?.querySelector('.clu-favorites')).toBeNull()
    expect(strips()).toHaveLength(1)
  })

  it('a space taken while the window was hidden lands without a slide (a cross-profile switch shows it next)', () => {
    const { stub, view, panels } = mount(WORK)
    act(() => stub.push({ kind: 'patch', rev: 2, ops: [
      { op: 'set', path: ['windows', WIN, 'spaceJump'], value: true },
      { op: 'set', path: ['windows', WIN, 'activeSpaceId'], value: HOME }
    ] }))
    // The first frame already shows the new space alone: no outgoing panel, the slider idle.
    expect(panels().map((p) => p.dataset.spacePanel)).toEqual([HOME])
    expect(view.container.querySelector('.clu-space-slider')?.getAttribute('data-state')).toBe('idle')
    // Back on screen, a switch slides again.
    act(() => stub.push({ kind: 'patch', rev: 3, ops: [
      { op: 'set', path: ['windows', WIN, 'spaceJump'], value: false },
      { op: 'set', path: ['windows', WIN, 'activeSpaceId'], value: WORK }
    ] }))
    expect(panels().find((p) => p.dataset.outgoing === 'true')?.dataset.spacePanel).toBe(HOME)
  })
})
