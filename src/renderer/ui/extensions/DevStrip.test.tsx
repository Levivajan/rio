import { act, cleanup, fireEvent, render, screen } from '@testing-library/react'
import { afterEach, describe, expect, it } from 'vitest'
import { defaultState, defaultTabState, defaultWindowState, type TabState } from '../../../shared/state'
import type { MiniWindowState } from '../../../shared/state/multitask'
import { stubClu } from '../../../test-utils/stubClu'
import { MiniApp } from '../multitask/MiniApp'
import { Toolbar } from '../shell/Toolbar'
import { sendPageFade, sendSettled } from '../spaces/useSpaceSwipe'
import { setSwipeCover } from '../theme/swipeBlend'

const WIN = '00000000-0000-4000-8000-000000000001'
const TAB = '00000000-0000-4000-8000-000000000002'
const URL = 'http://localhost:3000/app?debug=1#top'

function mount(tab: { site: string | null; devMode: boolean; url?: string; security?: TabState['security'] }, opts: { toolbar?: boolean; focusMode?: boolean; pageHeld?: boolean; pageY?: number } = {}) {
  const stub = stubClu()
  window.clu = { ...stub.clu, windowId: WIN }
  render(<Toolbar />)
  const win = defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: WIN })
  win.activeTabId = TAB
  win.pageHeld = !!opts.pageHeld
  win.shell = { ...win.shell, toolbar: !!opts.toolbar, focusMode: !!opts.focusMode, layout: { ...win.shell.layout, pageRect: { x: 214, y: opts.pageY ?? 48, width: 1056, height: 742 } } }
  const t = { ...defaultTabState({ id: TAB, profileId: WIN, spaceId: WIN, section: 'today', url: tab.url ?? URL }), site: tab.site, devMode: tab.devMode, ...(tab.security ? { security: tab.security } : {}) }
  act(() => stub.push({ kind: 'snapshot', rev: 1, state: { ...defaultState(), rev: 1, windows: { [WIN]: win }, tabs: { [TAB]: t } } }))
  return stub
}

afterEach(cleanup)

describe('Developer Mode strip', () => {
  it('takes the band above the card with the full URL, port and query included, in a monospace field', () => {
    mount({ site: 'localhost', devMode: true })
    const strip = document.querySelector<HTMLElement>('[data-shell="dev-strip"]')
    expect(strip).not.toBeNull()
    expect(strip?.style.left).toBe('214px')
    expect(strip?.style.width).toBe('1056px')
    expect(strip?.style.height).toBe('48px')
    expect(document.querySelector('[data-dev-url]')?.textContent).toBe(URL)
    expect(document.querySelector('[data-shell="toolbar"]')).toBeNull()
  })

  it('has the designed groups in order: link | capture window, screenshot | console, globe, crosshair | puzzle, split', () => {
    mount({ site: 'localhost', devMode: true })
    const groups = [...document.querySelectorAll('.clu-dev-strip-group')].map((g) => [...g.querySelectorAll('button')].map((b) => b.getAttribute('aria-label')))
    expect(groups).toEqual([['Copy link'], ['Capture window', 'Screenshot'], ['Console', 'Network', 'Inspect element'], ['Extensions', 'Split']])
    expect(screen.queryByRole('button', { name: 'Hard reload' })).toBeNull()
    // Sizes follow the strip height under the card inset; the icons are vector line drawings.
    const strip = document.querySelector<HTMLElement>('[data-shell="dev-strip"]')
    expect(strip?.style.getPropertyValue('--dev-h')).not.toBe('')
    expect(document.querySelectorAll('.clu-dev-strip-tools button svg')).toHaveLength(8)
    expect(document.querySelector('.clu-dev-strip-tools img')).toBeNull()
  })

  it('runs each tool on the page the window shows', () => {
    const stub = mount({ site: 'localhost', devMode: true })
    const click = (name: string) => fireEvent.click(screen.getByRole('button', { name }))
    click('Capture window')
    click('Console')
    click('Network')
    click('Inspect element')
    expect(stub.calls.filter((c) => c.name === 'siteControls.devTool').map((c) => c.payload)).toEqual([{ tool: 'capture' }, { tool: 'console' }, { tool: 'network' }, { tool: 'inspect' }])
    click('Copy link')
    expect(stub.calls).toContainEqual({ name: 'command.copyUrl', payload: { tabId: TAB } })
    click('Screenshot')
    expect(stub.calls.some((c) => c.name === 'siteControls.screenshot')).toBe(true)
    click('Extensions')
    expect(stub.calls.some((c) => c.name === 'extensions.openMenu')).toBe(true)
    click('Split')
    expect(stub.calls.find((c) => c.name === 'tabs.openMenu')?.payload).toMatchObject({ menu: 'split' })
  })

  it('is absent for a site out of Developer Mode, a page without a site and focus mode', () => {
    mount({ site: 'a.com', devMode: false })
    expect(document.querySelector('[data-shell="dev-strip"]')).toBeNull()
    cleanup()
    mount({ site: null, devMode: true, url: 'chrome://clu-settings/' })
    expect(document.querySelector('[data-shell="dev-strip"]')).toBeNull()
    cleanup()
    mount({ site: 'localhost', devMode: true }, { focusMode: true })
    expect(document.querySelector('[data-shell="dev-strip"]')).toBeNull()
  })

  // The strip is its page's, so it never flips to the next space's colors at a swipe's end.
  it('fades with its page through a swipe', () => {
    mount({ site: 'localhost', devMode: true })
    const strip = () => document.querySelector<HTMLElement>('[data-shell="dev-strip"]')
    expect(strip()?.dataset.held).toBeUndefined()
    act(() => setSwipeCover(true))
    expect(strip()?.dataset.swiping).toBe('true')
    sendPageFade(0.125)
    expect(document.documentElement.style.getPropertyValue('--page-fade')).toBe('0.5')
    act(() => sendSettled())
    expect(document.documentElement.style.getPropertyValue('--page-fade')).toBe('')
    expect(strip()?.dataset.swiping).toBeUndefined()
  })

  it('stays out while the page a swipe switched to waits for its first paint', () => {
    mount({ site: 'localhost', devMode: true }, { pageHeld: true })
    expect(document.querySelector<HTMLElement>('[data-shell="dev-strip"]')?.dataset.held).toBe('true')
  })

  // The browser reserves the band in a task after the page turns up in state.
  it('waits for the band the browser reserves, so it never draws over the window\'s top edge', () => {
    mount({ site: 'localhost', devMode: true }, { pageY: 10 })
    expect(document.querySelector('[data-shell="dev-strip"]')).toBeNull()
  })

  // A bare origin has no slash, a safe IDN host is readable and a lookalike stays punycode.
  it.each([
    ['http://localhost:3000/', 'http://localhost:3000'],
    ['https://xn--mnchen-3ya.de/a?b=1', 'https://münchen.de/a?b=1'],
    ['https://xn--pple-43d.com/', 'https://xn--pple-43d.com']
  ])('shows %s as %s', (url, text) => {
    mount({ site: 'x.test', devMode: true, url })
    expect(document.querySelector('[data-dev-url]')?.textContent).toBe(text)
  })

  it.each([
    ['https://a.com/', 'secure', 'Site controls. Secure connection'],
    ['http://localhost:3000/', 'local', 'Site controls. Local page on this Mac'],
    ['http://a.com/', 'insecure', 'Site controls. Not secure']
  ])('tells %s apart as %s, and its glyph opens Site controls', (url, security, name) => {
    const stub = mount({ site: 'x.test', devMode: true, url, security: security === 'secure' ? 'secure' : 'none' })
    const glyph = screen.getByRole('button', { name })
    expect(glyph.dataset.security).toBe(security)
    fireEvent.click(glyph)
    expect(stub.calls.some((c) => c.name === 'siteControls.open')).toBe(true)
  })

  it('edits the URL in the command bar on a click or Enter', () => {
    const stub = mount({ site: 'localhost', devMode: true })
    const url = screen.getByRole('button', { name: 'Edit URL' })
    fireEvent.click(url)
    fireEvent.keyDown(url, { key: 'Enter' })
    expect(stub.calls.filter((c) => c.name === 'command.open').map((c) => c.payload)).toEqual([{ mode: 'edit-url' }, { mode: 'edit-url' }])
  })

  it('leaves toolbar mode its URL pill when the page is not in Developer Mode', () => {
    mount({ site: 'a.com', devMode: false }, { toolbar: true })
    expect(document.querySelector('[data-shell="toolbar"]')).not.toBeNull()
  })
})

describe('Developer Mode strip in a Mini window', () => {
  const mini: MiniWindowState = {
    tabId: TAB, targetSpaceId: WIN, targetSpaceName: 'Work', profileMismatch: false, confirming: false, moving: false,
    url: URL, title: 'App', favicon: null, loading: false, progress: 1, canGoBack: false
  }
  function mountMini(devMode: boolean, pageY: number, confirming = false) {
    const stub = stubClu({ 'siteControls.devTool': () => null })
    window.clu = { ...stub.clu, windowId: WIN }
    render(<MiniApp />)
    const win = defaultWindowState({ id: WIN, kind: 'mini', private: false, activeSpaceId: WIN })
    win.mini = { ...mini, confirming }
    win.miniPage = { site: 'localhost', blockedCount: 0, blockingEnabled: true, devMode, ignoreCache: false, blockedPopups: [] }
    win.shell = { ...win.shell, layout: { ...win.shell.layout, pageRect: { x: 8, y: pageY, width: 864, height: 538 } } }
    act(() => stub.push({ kind: 'snapshot', rev: 1, state: { ...defaultState(), rev: 1, windows: { [WIN]: win } } }))
    return stub
  }
  const strip = () => document.querySelector<HTMLElement>('[data-shell="dev-strip"]')
  const cardTop = () => document.querySelector<HTMLElement>('[data-surface="page-card"]')?.style.top

  it('sits between the toolbar and the page, with the tools that work without a sidebar', () => {
    const stub = mountMini(true, 74)
    expect(strip()?.style.top).toBe('36px')
    expect(strip()?.style.height).toBe('38px')
    expect(cardTop()).toBe('74px')
    expect(document.querySelector('[data-dev-url]')?.textContent).toBe(URL)
    expect(screen.queryByRole('button', { name: 'Edit URL' })).toBeNull()
    const groups = [...document.querySelectorAll('.clu-dev-strip-group')].map((g) => [...g.querySelectorAll('button')].map((b) => b.getAttribute('aria-label')))
    expect(groups).toEqual([['Copy link'], ['Capture window', 'Screenshot'], ['Console', 'Network', 'Inspect element']])
    fireEvent.click(screen.getByRole('button', { name: 'Console' }))
    expect(stub.calls).toContainEqual({ name: 'siteControls.devTool', payload: { tool: 'console' } })
  })

  it('sits under the confirm strip', () => {
    mountMini(true, 114, true)
    expect(strip()?.style.top).toBe('76px')
    expect(cardTop()).toBe('114px')
  })

  it('waits for the browser to give it its band, and is out with Developer Mode off', () => {
    mountMini(true, 36)
    expect(strip()).toBeNull()
    expect(cardTop()).toBe('36px')
    cleanup()
    mountMini(false, 36)
    expect(strip()).toBeNull()
  })
})
