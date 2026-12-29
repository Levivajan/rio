import { act, fireEvent, render, screen } from '@testing-library/react'
import { describe, expect, it } from 'vitest'
import { defaultState, defaultTabState, defaultWindowState, type OverlaySurfaceState } from '../../../shared/state'
import { stubClu } from '../../../test-utils/stubClu'
import { stateMirror } from '../../common/store'
import { BlockedPopups, popupLabel } from './BlockedPopups'

const WIN = '00000000-0000-4000-8000-000000000001'
const TAB = '00000000-0000-4000-8000-000000000002'
const OTHER = '00000000-0000-4000-8000-000000000003'
const INST = '77777777-7777-4777-8777-777777777777'
const instance: OverlaySurfaceState = { instanceId: INST, surface: 'blocked-popups', layer: 'top', modality: 'light-dismiss', rect: { x: 10, y: 40, width: 26, height: 26 }, openedFrom: null, focus: true, slot: null, props: { tabId: TAB } }

function mount(popups: { id: number; url: string }[], site: string | null = 'a.com', active = TAB) {
  const stub = stubClu({ 'siteControls.showPopups': () => null, 'siteControls.allowPopups': () => null, 'overlay.close': () => null })
  window.clu = { ...stub.clu, windowId: WIN }
  stateMirror()
  const win = { ...defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: WIN }), activeTabId: active }
  const tabs = { [TAB]: { ...defaultTabState({ id: TAB, profileId: WIN, spaceId: WIN, section: 'today', url: 'https://a.com/' }), site, blockedPopups: popups } }
  act(() => stub.push({ kind: 'snapshot', rev: 1, state: { ...defaultState(), rev: 1, windows: { [WIN]: win }, tabs } }))
  render(<BlockedPopups instance={instance} windowId={WIN} />)
  return stub
}

describe('BlockedPopups', () => {
  it('opens one by its id, all of them, or allows the site', () => {
    const stub = mount([{ id: 4, url: 'https://www.ads.test/' }, { id: 7, url: 'https://pay.test/step?x=1' }])
    expect(screen.getByRole('heading')).toHaveTextContent('2 pop-ups blocked on this page')
    fireEvent.click(screen.getByRole('button', { name: 'Open pay.test/step?x=1' }))
    fireEvent.click(screen.getByRole('button', { name: 'Open All 2 Pop-ups' }))
    fireEvent.click(screen.getByRole('button', { name: 'Always Allow Pop-ups from a.com' }))
    expect(stub.calls.filter((c) => c.name.startsWith('siteControls.'))).toEqual([
      { name: 'siteControls.showPopups', payload: { tabId: TAB, popupId: 7 } },
      { name: 'siteControls.showPopups', payload: { tabId: TAB } },
      { name: 'siteControls.allowPopups', payload: { tabId: TAB } }
    ])
  })

  it('lists a single one without Open All, and offers no site to allow on a page without one', () => {
    mount([{ id: 1, url: 'about:blank' }], null)
    expect(screen.getByRole('heading')).toHaveTextContent('1 pop-up blocked on this page')
    expect(screen.getByRole('button', { name: 'Open about:blank' })).toBeInTheDocument()
    expect(screen.queryByRole('button', { name: /All|Always/ })).toBeNull()
  })

  it("lists a Mini window's page, which is no tab row", () => {
    const stub = stubClu({ 'siteControls.allowPopups': () => null, 'overlay.close': () => null })
    window.clu = { ...stub.clu, windowId: WIN }
    stateMirror()
    const win = defaultWindowState({ id: WIN, kind: 'mini', private: false, activeSpaceId: WIN })
    win.mini = { tabId: TAB, targetSpaceId: WIN, targetSpaceName: 'Space', profileMismatch: false, confirming: false, moving: false, url: 'https://a.com/', title: '', favicon: null, loading: false, progress: 1, canGoBack: false }
    win.miniPage = { site: 'a.com', blockedCount: 0, blockingEnabled: true, devMode: false, ignoreCache: false, blockedPopups: [{ id: 2, url: 'https://pay.test/' }] }
    act(() => stub.push({ kind: 'snapshot', rev: 1, state: { ...defaultState(), rev: 1, windows: { [WIN]: win } } }))
    render(<BlockedPopups instance={instance} windowId={WIN} />)
    expect(screen.getByRole('button', { name: 'Open pay.test' })).toBeInTheDocument()
    fireEvent.click(screen.getByRole('button', { name: 'Always Allow Pop-ups from a.com' }))
    expect(stub.calls).toContainEqual({ name: 'siteControls.allowPopups', payload: { tabId: TAB } })
  })

  it.each([
    ['the last one opened', [], TAB],
    ['another tab is in front', [{ id: 1, url: 'https://b.test/' }], OTHER]
  ])('closes itself when %s', (_, popups, active) => {
    const stub = mount(popups, 'a.com', active)
    expect(stub.calls).toContainEqual({ name: 'overlay.close', payload: { instanceId: INST } })
    expect(screen.queryByRole('dialog')).toBeNull()
  })
})

describe('popupLabel', () => {
  it('shows the address without its scheme, www. and a lone slash', () => {
    expect(popupLabel('https://www.a.com/')).toBe('a.com')
    expect(popupLabel('http://a.com/b/')).toBe('a.com/b/')
    expect(popupLabel('about:blank')).toBe('about:blank')
    expect(popupLabel('https://')).toBe('https://')
  })
})
