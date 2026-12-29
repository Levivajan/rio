import { act, fireEvent, render, screen } from '@testing-library/react'
import { describe, expect, it, vi } from 'vitest'
import { defaultState, defaultTabState, defaultWindowState } from '../../../shared/state'
import { stubClu } from '../../../test-utils/stubClu'
import { COPIED_CHECK_MS, UrlPill } from './UrlPill'

const WIN = '00000000-0000-4000-8000-000000000001'
const TAB = '00000000-0000-4000-8000-000000000002'
const RECT = { x: 0, y: 0, width: 1, height: 1 }

function mount(peekUrl: string | null, copied: string | null = null, url = 'https://www.a.com/x', toolbar = false, placement: 'sidebar' | 'toolbar' = 'sidebar', global: Record<string, boolean> = {}) {
  const stub = stubClu({ 'siteControls.openPopups': () => null, 'command.copyUrl': () => ({ copied }), 'tabs.openMenu': () => ({ rename: null }) })
  window.clu = { ...stub.clu, windowId: WIN }
  render(<UrlPill placement={placement} />)
  const win = defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: WIN })
  win.activeTabId = TAB
  win.shell.toolbar = toolbar
  if (peekUrl !== null) win.peek = { seq: 1, url: peekUrl, host: '', title: '', favicon: null, canGoBack: false, canGoForward: false, loading: false, originRect: RECT, cardRect: RECT, summary: null }
  const tabs = { [TAB]: defaultTabState({ id: TAB, profileId: WIN, spaceId: WIN, section: 'today', url, title: 'Settings' }) }
  act(() => stub.push({ kind: 'snapshot', rev: 1, state: { ...defaultState(), rev: 1, windows: { [WIN]: win }, tabs, settings: { global, byProfile: {} } } }))
  return stub
}

describe('UrlPill', () => {
  it('shows the blocked pop-up sign while the page has any, and opens their list under it', () => {
    const stub = mount(null)
    expect(document.querySelector('[data-shell="blocked-popups"]')).toBeNull()
    const set = (n: number) =>
      act(() => stub.push({ kind: 'patch', rev: 1 + n, ops: [{ op: 'set', path: ['tabs', TAB, 'blockedPopups'], value: Array.from({ length: n }, (_, id) => ({ id, url: 'https://b.com/' })) }] }))
    set(1)
    expect(screen.getByRole('button', { name: 'Pop-up blocked' })).toBeInTheDocument()
    set(2)
    fireEvent.click(screen.getByRole('button', { name: '2 pop-ups blocked' }))
    expect(stub.calls).toContainEqual({ name: 'siteControls.openPopups', payload: { tabId: TAB, anchor: { x: 0, y: 0, width: 0, height: 0 } } })
  })

  it.each([
    // The default sidebar has room for two; Site controls lists the rest. They act on the tab, so a Peek hides them.
    [null, ['A', 'B'], '56.5px'],
    ['https://b.com/', [], '']
  ])("shows the profile's pinned extensions before the copy button, none over a Peek (%s)", (peek, names, room) => {
    const pinned = (id: string, on: boolean) => ({ id: id.repeat(32), name: id, title: id, icon: null, badge: '', enabled: true, pinned: on })
    const withPins = (peekUrl: string | null) => {
      const stub = mount(peekUrl)
      const win = { ...defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: WIN }), activeTabId: TAB, actionRow: { profileId: WIN, actions: [pinned('a', true), pinned('b', true), pinned('c', true), pinned('d', false)] } }
      if (peekUrl) win.peek = { seq: 1, url: peekUrl, host: '', title: '', favicon: null, canGoBack: false, canGoForward: false, loading: false, originRect: RECT, cardRect: RECT, summary: null }
      const tabs = { [TAB]: defaultTabState({ id: TAB, profileId: WIN, spaceId: WIN, section: 'today', url: 'https://a.com/' }) }
      act(() => stub.push({ kind: 'snapshot', rev: 2, state: { ...defaultState(), rev: 2, windows: { [WIN]: win }, tabs } }))
      return [...document.querySelectorAll('[data-pinned-actions] [data-action]')].map((b) => b.textContent)
    }
    expect(withPins(peek)).toEqual(names)
    expect(document.querySelector<HTMLElement>('[data-shell="url-pill"]')?.style.getPropertyValue('--pill-pins')).toBe(room)
  })

  // Extensions ▸ Toolbar Icons ▸ in the menu bar.
  it.each([
    ['color', undefined, 1],
    ['gray', 'gray', 1],
    ['letter', 'letter', 0]
  ])('draws the pinned icons in the chosen style (%s)', (style, attribute, images) => {
    const stub = mount(null)
    const actions = [{ id: 'a'.repeat(32), name: 'mail', title: 'Mail', icon: 'data:image/png;base64,', badge: '2', enabled: true, pinned: true }]
    const win = { ...defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: WIN }), activeTabId: TAB, actionRow: { profileId: WIN, actions } }
    const tabs = { [TAB]: defaultTabState({ id: TAB, profileId: WIN, spaceId: WIN, section: 'today', url: 'https://a.com/' }) }
    const state = { ...defaultState(), rev: 2, windows: { [WIN]: win }, tabs }
    act(() => stub.push({ kind: 'snapshot', rev: 2, state: { ...state, settings: { ...state.settings, global: { ...state.settings.global, 'extensions.iconStyle': style } } } }))
    const pins = document.querySelector<HTMLElement>('[data-pinned-actions]')
    expect(pins?.dataset.iconStyle).toBe(attribute)
    expect(pins?.querySelectorAll('img')).toHaveLength(images)
    if (images === 0) expect(pins).toHaveTextContent('M')
  })

  it('shows the active tab host with a copy button', () => {
    mount(null)
    expect(document.querySelector('[data-shell="url-host"]')).toHaveTextContent('a.com')
    expect(screen.getByRole('button', { name: 'Copy URL' })).toBeInTheDocument()
  })

  it('leaves the sidebar for the toolbar in toolbar mode', () => {
    mount(null, null, undefined, true)
    expect(document.querySelector('[data-shell="url-pill"]')).toBeNull()
  })

  it('draws in the toolbar only in toolbar mode; its right-click opens the menu at the pointer', () => {
    const stub = mount(null, null, undefined, true, 'toolbar')
    const pill = document.querySelector('[data-shell="url-pill"]')
    expect(pill).toHaveAttribute('data-placement', 'toolbar')
    fireEvent.contextMenu(pill as Element, { clientX: 40.4, clientY: 20.6 })
    expect(stub.calls.filter((c) => c.name === 'tabs.openMenu').map((c) => c.payload)).toEqual([{ menu: 'address', anchor: { x: 40, y: 21 }, light: false }])
  })

  it('shows the whole URL in the toolbar with Show full URL on', () => {
    mount(null, null, 'https://www.a.com/x?q=1', true, 'toolbar', { 'toolbar.fullUrl': true })
    expect(document.querySelector('[data-shell="url-host"]')).toHaveTextContent('https://www.a.com/x?q=1')
  })

  it('shows the host in the toolbar with Show full URL off', () => {
    mount(null, null, 'https://www.a.com/x?q=1', true, 'toolbar')
    expect(document.querySelector('[data-shell="url-host"]')).toHaveTextContent(/^a\.com$/)
  })

  it('keeps the host in the sidebar pill with Show full URL on', () => {
    mount(null, null, 'https://www.a.com/x?q=1', false, 'sidebar', { 'toolbar.fullUrl': true })
    expect(document.querySelector('[data-shell="url-host"]')).toHaveTextContent(/^a\.com$/)
  })

  it('shows Rio\'s settings by their rio: URL, not the page title', () => {
    mount(null, null, 'rio://settings/appearance')
    expect(document.querySelector('[data-shell="url-host"]')).toHaveTextContent('rio://settings/appearance')
  })

  it('swaps the copy icon for a check for a second after a copy, and keeps it after a failed copy', async () => {
    vi.useFakeTimers()
    try {
      mount(null, 'https://www.a.com/x')
      const button = screen.getByRole('button', { name: 'Copy URL' })
      await act(async () => fireEvent.click(button))
      expect(button).toHaveAttribute('data-copied', 'true')
      act(() => vi.advanceTimersByTime(COPIED_CHECK_MS))
      expect(button).not.toHaveAttribute('data-copied')
    } finally {
      vi.useRealTimers()
    }
  })

  it('copies as Markdown on an ⌥-click', async () => {
    const stub = mount(null, 'https://www.a.com/x')
    await act(async () => fireEvent.click(screen.getByRole('button', { name: 'Copy URL' }), { altKey: true }))
    await act(async () => fireEvent.click(screen.getByRole('button', { name: 'Copy URL' })))
    expect(stub.calls.filter((c) => c.name === 'command.copyUrl').map((c) => (c.payload as { format?: string }).format)).toEqual(['markdown', undefined])
  })

  it('gives a second copy its own full second of check', async () => {
    vi.useFakeTimers()
    try {
      mount(null, 'https://www.a.com/x')
      const button = screen.getByRole('button', { name: 'Copy URL' })
      await act(async () => fireEvent.click(button))
      act(() => vi.advanceTimersByTime(COPIED_CHECK_MS - 200))
      await act(async () => fireEvent.click(button))
      act(() => vi.advanceTimersByTime(COPIED_CHECK_MS - 200))
      expect(button).toHaveAttribute('data-copied', 'true')
      act(() => vi.advanceTimersByTime(200))
      expect(button).not.toHaveAttribute('data-copied')
    } finally {
      vi.useRealTimers()
    }
  })

  it('shows no check when nothing was copied', async () => {
    mount(null, null)
    const button = screen.getByRole('button', { name: 'Copy URL' })
    await act(async () => fireEvent.click(button))
    expect(button).not.toHaveAttribute('data-copied')
  })

  it('shows the peeked host while a Peek is open, and no copy button', () => {
    mount('http://b.org/page')
    expect(document.querySelector('[data-shell="url-host"]')).toHaveTextContent('b.org')
    expect(document.querySelector('[data-shell="url-pill"]')).toHaveAttribute('data-security', 'insecure')
    expect(screen.queryByRole('button', { name: 'Copy URL' })).toBeNull()
  })

  it('ignores a junk Peek URL instead of crashing', () => {
    mount('')
    expect(document.querySelector('[data-shell="url-host"]')).toHaveTextContent('a.com')
  })
})
