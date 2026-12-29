import { describe, expect, it } from 'vitest'
import { defaultState, defaultTabState, defaultWindowState, type CluState } from '../state'
import type { MiniWindowState } from './multitask'
import { blockedPopupsOf, extensionsMenuProfileId, siteControlsPage } from './extensions'

const mini = (url: string): MiniWindowState => ({
  tabId: 'page', targetSpaceId: 's', targetSpaceName: 'Space', profileMismatch: false, confirming: false, moving: false, url, title: '', favicon: null, loading: false, progress: 1, canGoBack: false
})

function state(): CluState {
  const main = defaultWindowState({ id: 'w1', kind: 'main', private: false, activeSpaceId: 's' })
  main.activeTabId = 't1'
  const miniWin = defaultWindowState({ id: 'w2', kind: 'mini', private: false, activeSpaceId: 's' })
  miniWin.mini = mini('https://a.com/x')
  const tab = { ...defaultTabState({ id: 't1', profileId: 'p', spaceId: 's', section: 'today', url: 'https://b.com/' }), site: 'b.com', blockedCount: 5 }
  return { ...defaultState(), windows: { w1: main, w2: miniWin }, tabs: { t1: tab } }
}

describe('siteControlsPage', () => {
  it('is the active tab in a main window', () => {
    expect(siteControlsPage(state(), 'w1')).toEqual({ id: 't1', url: 'https://b.com/', site: 'b.com', blockedCount: 5, blockingEnabled: true, devMode: false, ignoreCache: false })
  })

  it('is the page of a Mini window, with defaults until its fields are written', () => {
    const s = state()
    expect(siteControlsPage(s, 'w2')).toEqual({ id: 'page', url: 'https://a.com/x', site: null, blockedCount: 0, blockingEnabled: true, devMode: false, ignoreCache: false })
    const w2 = s.windows.w2
    if (w2) w2.miniPage = { site: 'a.com', blockedCount: 2, blockingEnabled: false, devMode: false, ignoreCache: false, blockedPopups: [] }
    expect(siteControlsPage(s, 'w2')).toEqual({ id: 'page', url: 'https://a.com/x', site: 'a.com', blockedCount: 2, blockingEnabled: false, devMode: false, ignoreCache: false })
  })

  it('is null for a missing window, no active tab or a tab record that is gone', () => {
    const s = state()
    expect(siteControlsPage(s, 'nope')).toBeNull()
    const w1 = s.windows.w1
    if (w1) w1.activeTabId = 'gone'
    expect(siteControlsPage(s, 'w1')).toBeNull()
    if (w1) w1.activeTabId = null
    expect(siteControlsPage(s, 'w1')).toBeNull()
  })
})

describe('blockedPopupsOf', () => {
  const popup = { id: 3, url: 'https://pay.test/' }

  it("is the active tab's, or a Mini window's page's, for the page the window shows", () => {
    const s = state()
    const t1 = s.tabs.t1
    if (t1) t1.blockedPopups = [popup]
    expect(blockedPopupsOf(s, 'w1', 't1')).toEqual([popup])
    expect(blockedPopupsOf(s, 'w2', 'page')).toEqual([])
    const w2 = s.windows.w2
    if (w2) w2.miniPage = { site: 'a.com', blockedCount: 0, blockingEnabled: true, devMode: false, ignoreCache: false, blockedPopups: [popup] }
    expect(blockedPopupsOf(s, 'w2', 'page')).toEqual([popup])
  })

  it('is empty for a page that is not in front, no page and a window that is gone', () => {
    const s = state()
    const t1 = s.tabs.t1
    if (t1) t1.blockedPopups = [popup]
    const w1 = s.windows.w1
    if (w1) w1.activeTabId = 't2'
    expect(blockedPopupsOf(s, 'w1', 't1')).toEqual([])
    expect(blockedPopupsOf(s, 'w1', null)).toEqual([])
    expect(blockedPopupsOf(s, 'w2', 't1')).toEqual([])
    expect(blockedPopupsOf(s, 'nope', 't1')).toEqual([])
  })
})

describe('extensionsMenuProfileId', () => {
  it("is the action row's profile, else the profile of the window's space", () => {
    const s = state()
    s.spaces = { s: { id: 's', name: 'Space', icon: { kind: 'letter' }, color: 'gray', profileId: 'p', ephemeral: false } } as never
    expect(extensionsMenuProfileId(s, 'w1')).toBe('p')
    const w1 = s.windows.w1
    if (w1) w1.actionRow = { profileId: 'q', actions: [] }
    expect(extensionsMenuProfileId(s, 'w1')).toBe('q')
  })

  it('is null for a window that is gone or a space nobody knows', () => {
    const s = state()
    expect(extensionsMenuProfileId(s, 'gone')).toBeNull()
    expect(extensionsMenuProfileId(s, 'w1')).toBeNull()
  })
})
