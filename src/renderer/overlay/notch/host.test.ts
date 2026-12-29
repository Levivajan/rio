import { describe, expect, it } from 'vitest'
import { defaultSpaceState, defaultState, defaultTabState, defaultWindowState, type OverlaySurfaceState } from '../../../shared/state'
import { formatTime, isNotchSurface, notchHost, nowPlayingTab, positionNow, siteOf } from './host'

const WIN = '00000000-0000-4000-8000-000000000001'
const P = '00000000-0000-4000-8000-0000000000b1'
const tab = (n: number) => `00000000-0000-4000-8000-${String(n).padStart(12, '0')}`
const surface = (props: unknown) => ({ instanceId: 'i', surface: 'command', layer: 'top', modality: 'modal', rect: null, openedFrom: null, focus: true, slot: null, props }) as unknown as OverlaySurfaceState

describe('notchHost', () => {
  it('reads the part, the notch and the pill from the URL', () => {
    expect(notchHost('?layer=top')).toBeNull()
    expect(notchHost('?layer=top&host=notch')).toBeNull()
    expect(notchHost('?layer=top&host=notch&part=menu')).toBeNull()
    expect(notchHost('?layer=top&host=notch&part=command&notch=1')).toEqual({ part: 'command', notch: true, pill: { width: 273, height: 32 }, tabId: null })
    expect(notchHost('?layer=top&host=notch&part=command&notch=0')?.notch).toBe(false)
    expect(notchHost('?layer=top&host=notch&part=now-playing&pw=281&ph=38')?.pill).toEqual({ width: 281, height: 38 })
    expect(notchHost(`?host=notch&part=now-playing&tab=${tab(4)}`)?.tabId).toBe(tab(4))
    for (const junk of ['', 'x', '<script>', `${tab(4)}&`.repeat(2)]) {
      expect(notchHost(`?host=notch&part=now-playing&tab=${encodeURIComponent(junk)}`)?.tabId).toBeNull()
    }
  })

  it('reads a junk pill size as the default', () => {
    for (const q of ['pw=-4&ph=0', 'pw=1e9&ph=999', 'pw=abc&ph=2.5', 'pw=&ph=']) {
      expect(notchHost(`?host=notch&part=now-playing&${q}`)?.pill).toEqual({ width: 273, height: 32 })
    }
  })
})

describe('isNotchSurface', () => {
  it('is the session the browser opened for the notch only', () => {
    expect(isNotchSurface(surface({ sessionId: 's', host: 'notch' }))).toBe(true)
    expect(isNotchSurface(surface({ sessionId: 's' }))).toBe(false)
    expect(isNotchSurface(surface({ host: 'window' }))).toBe(false)
    expect(isNotchSurface(surface(null))).toBe(false)
    expect(isNotchSurface(surface(['notch']))).toBe(false)
    expect(isNotchSurface(surface('notch'))).toBe(false)
  })
})

describe('nowPlayingTab', () => {
  const tabOf = (s: ReturnType<typeof defaultState>, id: string) => {
    const t = s.tabs[id]
    if (!t) throw new Error('missing tab')
    return t
  }
  const winOf = (s: ReturnType<typeof defaultState>) => {
    const w = s.windows[WIN]
    if (!w) throw new Error('missing window')
    return w
  }
  const base = () => {
    const s = defaultState()
    s.windows[WIN] = defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: WIN })
    s.spaces[WIN] = defaultSpaceState({ id: WIN, name: 'Home', icon: { kind: 'letter' }, color: 'blue', profileId: P, ephemeral: false })
    for (const n of [1, 2, 3]) s.tabs[tab(n)] = defaultTabState({ id: tab(n), profileId: P, spaceId: null, section: 'today', url: `https://site${n}.example/` })
    return s
  }

  it('prefers the tab the browser picked, then the playing active tab, then a playing tab, then the held card', () => {
    const s = base()
    expect(nowPlayingTab(s, WIN)).toBeUndefined()
    // A held, paused card tab shows only while nothing plays.
    s.windows[WIN] = { ...winOf(s), mediaTabId: tab(1) }
    expect(nowPlayingTab(s, WIN)?.id).toBe(tab(1))
    s.tabs[tab(3)] = { ...tabOf(s, tab(3)), mediaPlaying: true, audible: true }
    expect(nowPlayingTab(s, WIN)?.id).toBe(tab(3))
    s.windows[WIN] = { ...winOf(s), activeTabId: tab(2) }
    s.tabs[tab(2)] = { ...tabOf(s, tab(2)), mediaPlaying: true }
    expect(nowPlayingTab(s, WIN)?.id).toBe(tab(2))
    expect(nowPlayingTab(s, WIN, tab(1))?.id).toBe(tab(1))
    expect(nowPlayingTab(s, WIN, 'gone')?.id).toBe(tab(2))
  })

  it("never names another window's playing tab", () => {
    const s = base()
    s.tabs[tab(3)] = { ...tabOf(s, tab(3)), mediaPlaying: true, audible: true, spaceId: 'other-space' }
    expect(nowPlayingTab(s, WIN)).toBeUndefined()
  })

  it('names nothing for a missing window or a gone card tab with nothing playing', () => {
    const s = base()
    expect(nowPlayingTab(s, 'nope')).toBeUndefined()
    s.windows[WIN] = { ...winOf(s), mediaTabId: 'gone', activeTabId: 'gone' }
    expect(nowPlayingTab(s, WIN)).toBeUndefined()
  })
})

describe('positionNow', () => {
  it('moves on from the last report at its rate and stays inside the duration', () => {
    const p = { positionMs: 60_000, durationMs: 180_000, rate: 1, at: 1_000 }
    expect(positionNow(p, 1_000)).toEqual({ positionMs: 60_000, durationMs: 180_000 })
    expect(positionNow(p, 11_000)?.positionMs).toBe(70_000)
    expect(positionNow({ ...p, rate: 0 }, 11_000)?.positionMs).toBe(60_000)
    expect(positionNow(p, 10_000_000)?.positionMs).toBe(180_000)
    // A clock behind the report does not move it back.
    expect(positionNow(p, 0)?.positionMs).toBe(60_000)
  })

  it('has no position for a live stream, junk or nothing', () => {
    expect(positionNow(null, 0)).toBeNull()
    expect(positionNow({ positionMs: 5, durationMs: 0, rate: 1, at: 0 }, 0)).toBeNull()
    expect(positionNow({ positionMs: Number.NaN, durationMs: 10, rate: 1, at: 0 }, 0)).toBeNull()
  })

  it('formats minutes and hours', () => {
    expect(formatTime(0)).toBe('0:00')
    expect(formatTime(61_000)).toBe('1:01')
    expect(formatTime(3_723_000)).toBe('1:02:03')
    expect(formatTime(-5)).toBe('0:00')
  })
})

describe('siteOf', () => {
  it('shows a web host without www, and nothing for junk', () => {
    expect(siteOf('https://www.youtube.com/watch?v=1')).toBe('youtube.com')
    expect(siteOf('https://music.youtube.com/')).toBe('music.youtube.com')
    expect(siteOf('chrome://clu-settings/')).toBe('')
    expect(siteOf('not a url')).toBe('')
    expect(siteOf('')).toBe('')
  })
})
