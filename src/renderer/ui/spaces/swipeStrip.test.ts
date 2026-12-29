// swipeStrip: the strip across profiles, the color blend through drag, settle and spring back, the commit and
// cancel thresholds a cross-profile swipe shares, and the preview lens.
import { describe, expect, it } from 'vitest'
import { defaultSpaceState, defaultState, defaultTabState, defaultWindowState, type CluState } from '../../../shared/state'
import { blendOf } from '../theme/swipeBlend'
import { initialSwipe, SWIPE, swipeReducer, type SwipeState } from './swipeReducer'
import { crossProfile, leftBlend, pageFade, previewLens, settleBlend, springBlend, STRIP_GAP, stripLayout, stripShift } from './swipeStrip'

const WIN = 'w1'
const P1 = '00000000-0000-4000-8000-000000000011'
const P2 = '00000000-0000-4000-8000-000000000012'
const HOME = '00000000-0000-4000-8000-000000000001'
const WORK = '00000000-0000-4000-8000-000000000002'
const OTHER = '00000000-0000-4000-8000-000000000003'
const A = '00000000-0000-4000-8000-00000000000a'
const C = '00000000-0000-4000-8000-00000000000c'
const D = '00000000-0000-4000-8000-00000000000d'

function state(): CluState {
  const space = (id: string, name: string, profileId: string) => defaultSpaceState({ id, name, icon: { kind: 'letter' }, color: 'blue', profileId, ephemeral: false })
  return {
    ...defaultState(),
    windows: { [WIN]: { ...defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: WORK }), activeTabId: A } },
    spaceOrder: [HOME, WORK, OTHER],
    spaces: { [HOME]: space(HOME, 'Home', P1), [WORK]: { ...space(WORK, 'Work', P1), today: [A] }, [OTHER]: space(OTHER, 'Other', P2) },
    tabs: { [A]: defaultTabState({ id: A, profileId: P1, spaceId: WORK, section: 'today', url: 'https://a.example/', title: 'A' }) },
    favorites: { [P1]: [] }
  }
}

describe('crossProfile', () => {
  it('is true only for a neighbour of another profile', () => {
    const s = state()
    expect(crossProfile(s, WORK, OTHER)).toBe(true)
    expect(crossProfile(s, WORK, HOME)).toBe(false)
    expect(crossProfile(s, WORK, null)).toBe(false)
    expect(crossProfile(s, WORK, WORK)).toBe(false)
    // Junk: an unknown space, a state without spaces.
    expect(crossProfile(s, WORK, 'gone')).toBe(false)
    expect(crossProfile({} as CluState, WORK, OTHER)).toBe(false)
  })
})

describe('the gap between spaces', () => {
  it('is two sidebar insets, so the neighbour rests wholly past the slider\'s clip', () => {
    // The slider clips one inset (8) past each edge of a 224 px panel; the neighbour's first column starts at 224 + 16.
    expect(STRIP_GAP).toBe(16)
    const pitch = 224 + STRIP_GAP
    const clipRight = 224 + 8
    expect(stripLayout(0, pitch, false).peer).toBeGreaterThan(clipRight)
    // It enters from the clipped edge only once the fingers have moved it there, and is gone again at rest.
    expect(stripLayout(8, pitch, false).peer).toBe(clipRight)
    expect(stripLayout(4, pitch, false).peer).toBeGreaterThan(clipRight)
    // One full step rests the neighbour where the pane was, and the space it left wholly past the left clip.
    expect(stripLayout(pitch, pitch, true)).toEqual({ current: -pitch, peer: 0, favorites: -pitch })
    expect(-pitch + 224).toBeLessThan(-8)
  })

  it('steps the slider\'s % transforms by a panel and a gap', () => {
    expect(stripShift(1)).toBe('translateX(calc(100% + 16px))')
    expect(stripShift(-0.5)).toBe('translateX(calc(-50% + -8px))')
    expect(stripShift(0)).toBe('translateX(calc(0% + 0px))')
  })
})

describe('pageFade', () => {
  it('fades the page out over the first quarter of a step, never at the first frame', () => {
    expect(pageFade(0)).toBe(1)
    expect(pageFade(0.01)).toBeCloseTo(0.96)
    expect(pageFade(0.125)).toBeCloseTo(0.5)
    expect(pageFade(0.25)).toBe(0)
    expect(pageFade(0.7)).toBe(0)
    expect(pageFade(1)).toBe(0)
  })

  it('brings it back with a spring back\'s blend, and survives junk', () => {
    expect([0, 0.5, 1].map((p) => pageFade(springBlend(0.2, p)))).toEqual([pageFade(0.2), pageFade(0.1), 1])
    expect(pageFade(Number.NaN)).toBe(1)
    expect(pageFade(-0.1)).toBeCloseTo(0.6)
  })
})

describe('stripLayout', () => {
  it('slides the current pane and the neighbour as one strip, 1:1 with the travel', () => {
    expect(stripLayout(60, 240, false)).toEqual({ current: -60, peer: 180, favorites: null })
    expect(stripLayout(-60, 240, false)).toEqual({ current: 60, peer: -180, favorites: null })
  })

  it('across profiles the favorites ride with the current pane', () => {
    expect(stripLayout(60, 240, true)).toEqual({ current: -60, peer: 180, favorites: -60 })
    expect(stripLayout(-200, 240, true)).toEqual({ current: 200, peer: -40, favorites: 200 })
    // At the end of the settle the neighbour rests where the pane was, exactly where its own window draws it.
    expect(stripLayout(240, 240, true)).toEqual({ current: -240, peer: 0, favorites: -240 })
  })

  it('clamps to one width and survives junk', () => {
    expect(stripLayout(900, 240, true)).toEqual({ current: -240, peer: 0, favorites: -240 })
    expect(stripLayout(Number.NaN, 240, true)).toEqual({ current: -0, peer: 240, favorites: -0 })
    expect(stripLayout(50, 0, false)).toEqual({ current: -0, peer: 0, favorites: null })
  })
})

describe('the color blend', () => {
  it('follows the fingers while dragging toward a space of either profile', () => {
    expect(blendOf({ mode: 'dragging', travel: 72, width: 240, peer: OTHER })).toEqual({ targetSpaceId: OTHER, fraction: 0.3 })
    expect(blendOf({ mode: 'dragging', travel: -120, width: 240, peer: HOME })).toEqual({ targetSpaceId: HOME, fraction: 0.5 })
  })

  it('carries on through the settle from the lift to the target, with no step', () => {
    expect(settleBlend(0.4, 0)).toBeCloseTo(0.4)
    expect(settleBlend(0.4, 0.5)).toBeCloseTo(0.7)
    expect(settleBlend(0.4, 1)).toBe(1)
    // A same-profile switch lands mid-settle: the blend back toward the space it left is the rest of the settle.
    expect(leftBlend(0.4, 0)).toBeCloseTo(0.6)
    expect(leftBlend(0.4, 0.5)).toBeCloseTo(0.3)
    expect(leftBlend(0.4, 1)).toBe(0)
    // So the color at the same moment is the same either way.
    for (const p of [0, 0.25, 0.5, 0.9]) expect(1 - leftBlend(0.4, p)).toBeCloseTo(settleBlend(0.4, p))
  })

  it('springs back with the strip instead of snapping at the lift', () => {
    expect(springBlend(0.25, 0)).toBeCloseTo(0.25)
    expect(springBlend(0.25, 0.6)).toBeCloseTo(0.1)
    expect(springBlend(0.25, 1)).toBe(0)
    expect(springBlend(Number.NaN, 0.5)).toBe(0)
  })
})

describe('commit and cancel thresholds across profiles', () => {
  // The reducer never reads profiles: a swipe toward another profile's space commits and cancels exactly as one in
  // the same profile (30% of the width, or 0.6 px/ms toward it).
  const W = 240
  function release(total: number, n: number, gap: number): SwipeState {
    let s = initialSwipe()
    let t = 1000
    for (let i = 0; i < n; i++) {
      s = swipeReducer(s, { kind: 'wheel', dx: total / n, dy: 0, ctrlKey: false, shiftKey: false, width: W, hasPrev: true, hasNext: true }, t)
      t += gap
    }
    return swipeReducer(s, { kind: 'tick' }, t - gap + SWIPE.idleMs)
  }

  it('a slow drag past 30% commits, under it springs back', () => {
    expect(release(W * 0.35, 14, 30).effect).toMatchObject({ kind: 'commit', step: 1 })
    expect(release(W * 0.2, 14, 30).effect).toMatchObject({ kind: 'cancel' })
    expect(release(-W * 0.35, 14, 30).effect).toMatchObject({ kind: 'commit', step: -1 })
  })
})

describe('previewLens', () => {
  const GROUP = '00000000-0000-4000-8000-000500000001'
  it('draws the neighbour from spacePreviews: its favorites, lists, rows and selected row', () => {
    const s = state()
    const notes = { ...defaultTabState({ id: D, profileId: P2, spaceId: OTHER, section: 'today', url: 'https://notes.example/', title: 'Notes' }), groupId: GROUP }
    const fav = defaultTabState({ id: C, profileId: P2, spaceId: null, section: 'favorite', url: 'https://docs.example/', title: 'Docs' })
    s.spacePreviews = { [OTHER]: { profileId: P2, favorites: [C], pinned: [], today: [D], pinnedCollapsed: true, activeTabId: D, tabs: { [C]: fav, [D]: notes }, folders: {}, groups: { [GROUP]: { id: GROUP, spaceId: OTHER, name: 'Trip', color: 'green', collapsed: false } } } }
    const lens = previewLens(OTHER, WIN)
    const seen = lens(s)
    expect(seen.windows[WIN]?.activeSpaceId).toBe(OTHER)
    expect(seen.windows[WIN]?.activeTabId).toBe(D)
    expect(seen.favorites[P2]).toEqual([C])
    expect(seen.spaces[OTHER]?.today).toEqual([D])
    expect(seen.spaces[OTHER]?.pinnedCollapsed).toBe(true)
    expect(seen.tabs[D]?.title).toBe('Notes')
    expect(seen.groups[GROUP]?.name).toBe('Trip')
    expect(s.groups[GROUP]).toBeUndefined()
    // The window's own rows stay as they are, and the real state is untouched.
    expect(seen.tabs[A]).toBe(s.tabs[A])
    expect(s.windows[WIN]?.activeSpaceId).toBe(WORK)
    expect(s.tabs[D]).toBeUndefined()
    // Memoized: the same state gives the same object, so selectors keep their values.
    expect(lens(s)).toBe(seen)
    expect(previewLens(OTHER, WIN)).toBe(lens)
  })

  it('without a preview (the profile is not loaded) the neighbour draws its name and nothing of this profile', () => {
    const seen = previewLens(OTHER, WIN)(state())
    expect(seen.windows[WIN]?.activeSpaceId).toBe(OTHER)
    expect(seen.windows[WIN]?.activeTabId).toBeNull()
    expect(seen.favorites[P2]).toEqual([])
    expect(seen.spaces[OTHER]?.today).toEqual([])
  })
})
