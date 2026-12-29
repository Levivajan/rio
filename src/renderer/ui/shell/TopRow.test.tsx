import { act, cleanup, fireEvent, render, screen } from '@testing-library/react'
import { describe, expect, it } from 'vitest'
import { defaultState, defaultTabState, defaultWindowState } from '../../../shared/state'
import type { SplitView } from '../../../shared/split'
import { stubClu } from '../../../test-utils/stubClu'
import { sidebarTitlebarPad, titlebarPad, titlebarShift, TopRow, useTitlebarCover } from './TopRow'

const WIN = '00000000-0000-4000-8000-000000000001'
const A = '00000000-0000-4000-8000-00000000000a'
const B = '00000000-0000-4000-8000-00000000000b'
const RECT = { x: 214, y: 10, width: 500, height: 780 }

function mount(split: boolean, width = 214) {
  const stub = stubClu()
  window.clu = { ...stub.clu, windowId: WIN }
  render(<TopRow />)
  const win = defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: WIN })
  win.shell.layout.sidebarRect = { ...win.shell.layout.sidebarRect, width }
  if (split) {
    const view: SplitView = { splitId: 'S', panes: [A, B].map((tabId) => ({ tabId, rect: RECT, bar: { ...RECT, height: 0 } })), dividers: [] }
    win.splitView = view
  }
  act(() => stub.push({ kind: 'snapshot', rev: 1, state: { ...defaultState(), rev: 1, windows: { [WIN]: win } } }))
}

describe('TopRow', () => {
  // In full screen the row moves down with the bar macOS reveals at the screen's top, and back up.
  it('publishes what the revealed full-screen bar covers and draws no shift of its own over the column', () => {
    const stub = stubClu({ 'shell.toggleSidebar': () => null })
    window.clu = { ...stub.clu, windowId: WIN }
    const view = render(<TopRow />)
    const row = () => view.container.querySelector<HTMLElement>('[data-surface="top-row"]') as HTMLElement
    const push = (rev: number, titlebarReveal: number | undefined) => {
      const win = defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: WIN })
      win.fullscreen = true
      win.shell.titlebarReveal = titlebarReveal
      act(() => stub.push({ kind: 'snapshot', rev, state: { ...defaultState(), rev, windows: { [WIN]: win } } }))
    }
    push(1, 0)
    expect(row().dataset.titlebarReveal).toBe('0')
    push(2, 26)
    expect(row().dataset.titlebarReveal).toBe('26')
    push(3, 52)
    expect(row().dataset.titlebarReveal).toBe('52')
    // The row alone never moves over the address pill and the favorites; the sidebar pads the whole column.
    expect(row().style.transform).toBe('')
    // Still usable where it moved to.
    fireEvent.click(screen.getByRole('button', { name: 'Hide sidebar' }))
    expect(stub.calls.some((c) => c.name === 'shell.toggleSidebar')).toBe(true)
    push(4, undefined)
    expect(row().dataset.titlebarReveal).toBe('0')
  })

  it('pads the whole sidebar column by the bar, from its own top padding, and nothing once it hides', () => {
    expect(titlebarPad(0)).toBeUndefined()
    expect(titlebarPad(52)).toEqual({ paddingTop: 'calc(var(--top-row-y) + 52px)' })
    expect(titlebarPad(titlebarShift(24.4), '0px')).toEqual({ paddingTop: 'calc(0px + 24px)' })
    expect(titlebarPad(titlebarShift(Number.NaN))).toBeUndefined()
  })

  it('Raises the floating sidebar\'s column by its inset while the bar shows, so its row sits on the window buttons\' line', () => {
    expect(sidebarTitlebarPad(30, 78, true)).toEqual({ paddingTop: 'calc(calc(var(--top-row-y) - var(--float-inset)) + 30px)' })
    expect(sidebarTitlebarPad(30, 78, false)).toEqual({ paddingTop: 'calc(var(--top-row-y) + 30px)' })
    expect(sidebarTitlebarPad(0, 0, true)).toBeUndefined()
    expect(sidebarTitlebarPad(0, 0, false)).toBeUndefined()
  })

  // The inset follows the cover, which brings the buttons in, never the row shift. The tokens:
  // --top-row-y 7.5, --float-inset 5, the 32 pt row's controls centered 16 below its top (23.5, kTopRowCenterY); the
  // buttons center 23.75 below the menu bar's bottom edge (the row shift), a quarter point off at most.
  const TOP_ROW_Y = 7.5
  const FLOAT_INSET = 5
  const ROW_HALF = 16
  const BUTTONS = 23.75
  const near = (a: number, b: number) => expect(Math.abs(a - b)).toBeLessThanOrEqual(0.25)
  const floatingCenter = (reveal: number, cover: number) => {
    const pad = sidebarTitlebarPad(reveal, cover, true)?.paddingTop
    const top = pad ? TOP_ROW_Y - FLOAT_INSET + Number(/\+ (-?[\d.]+)px\)$/.exec(pad)?.[1]) : TOP_ROW_Y
    return FLOAT_INSET + top + ROW_HALF
  }
  const dockedCenter = (reveal: number) => {
    const pad = sidebarTitlebarPad(reveal, reveal + 48, false)?.paddingTop
    return (pad ? TOP_ROW_Y + Number(/\+ (-?[\d.]+)px\)$/.exec(pad)?.[1]) : TOP_ROW_Y) + ROW_HALF
  }

  it('Under a notch (shift 0, cover 48) the floating row centers on the buttons\' 23.75 line, not 5 pt low', () => {
    expect(sidebarTitlebarPad(0, 48, true)).toEqual({ paddingTop: 'calc(calc(var(--top-row-y) - var(--float-inset)) + 0px)' })
    near(floatingCenter(0, 48), BUTTONS)
    // The docked row already sits there with no padding of its own.
    expect(sidebarTitlebarPad(0, 48, false)).toBeUndefined()
    near(dockedCenter(0), BUTTONS)
  })

  it('Through AppKit\'s slide in and out the floating row stays on the buttons\' line at every step, with no 4 pt jump', () => {
    // The bar window's top still above the window (cover 28, shift 0), then each step of the menu bar coming in, for
    // 24, 30, 37 and 38 pt menu bars, and the same steps back out.
    for (const menuBar of [24, 30, 37, 38]) {
      const steps: [number, number][] = [[0, 28], [0, 40]]
      for (let shift = 1; shift <= menuBar; shift++) steps.push([shift, Math.round(shift + 2 * BUTTONS)])
      for (const [shift, cover] of [...steps, ...[...steps].reverse()]) {
        near(floatingCenter(shift, cover), shift + BUTTONS)
        near(dockedCenter(shift), shift + BUTTONS)
      }
      // Fully shown: the floating row moved by exactly the menu bar.
      expect(floatingCenter(menuBar, menuBar + 48) - floatingCenter(0, 0)).toBe(menuBar - FLOAT_INSET)
    }
  })

  it('With the bar gone the floating row keeps its resting place below the inset, in every mode', () => {
    // Hidden sidebar, focus mode, toolbar mode, the Developer Mode strip and either theme all publish the same
    // shift and cover; with no bar there is nothing to raise.
    expect(sidebarTitlebarPad(0, 0, true)).toBeUndefined()
    expect(floatingCenter(0, 0)).toBe(FLOAT_INSET + TOP_ROW_Y + ROW_HALF)
    // Junk cover reads as no bar.
    for (const junk of [Number.NaN, -40, '48', null, undefined]) expect(sidebarTitlebarPad(0, titlebarShift(junk), true)).toBeUndefined()
  })

  it('Reads this window\'s published cover, junk as 0', () => {
    const stub = stubClu()
    window.clu = { ...stub.clu, windowId: WIN }
    const Probe = () => <output data-cover={useTitlebarCover()} />
    const view = render(<Probe />)
    const cover = () => view.container.querySelector('output')?.dataset.cover
    const push = (rev: number, titlebarCover: number | undefined) => {
      const win = defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: WIN })
      win.fullscreen = true
      win.shell.titlebarReveal = 0
      win.shell.titlebarCover = titlebarCover
      act(() => stub.push({ kind: 'snapshot', rev, state: { ...defaultState(), rev, windows: { [WIN]: win } } }))
    }
    push(1, 48)
    expect(cover()).toBe('48')
    push(2, 27.6)
    expect(cover()).toBe('28')
    push(3, Number.NaN)
    expect(cover()).toBe('0')
    push(4, undefined)
    expect(cover()).toBe('0')
  })

  it('reads junk as no shift', () => {
    for (const junk of [Number.NaN, -5, '30', null, undefined, Number.POSITIVE_INFINITY]) expect(titlebarShift(junk)).toBe(0)
    expect(titlebarShift(1e6)).toBe(200)
    expect(titlebarShift(27.6)).toBe(28)
  })

  it('shows the sidebar toggle, back, forward and reload', () => {
    mount(false)
    expect(screen.getByRole('button', { name: 'Hide sidebar' })).toBeInTheDocument()
    expect(screen.getByRole('button', { name: 'Go back' })).toBeInTheDocument()
  })

  // Glyphs are drawn at absolute sizes, so nothing is scaled by the traffic lights (14 / 12).
  it('draws the toggle, back, forward and reload in their unscaled 20, 16, 16 and 18 boxes', () => {
    mount(false)
    const box = (name: string) => screen.getByRole('button', { name }).querySelector('svg')
    expect(box('Hide sidebar')?.getAttribute('width')).toBe('20')
    expect(box('Go back')?.getAttribute('width')).toBe('16')
    expect(box('Go forward')?.getAttribute('height')).toBe('16')
    expect(box('Reload')?.getAttribute('width')).toBe('18')
  })

  // The extents clu_look_browsertest checks (CluLookTopRowGlyphsKeepTheirExtents): the geometry's box plus its
  // stroke, the 18.7 x 14.2 toggle and 14.7 x 11.6 arrows.
  it('draws the toggle 18.7 x 14.2 and the arrows 14.7 x 11.6', () => {
    mount(false)
    const svg = (name: string) => screen.getByRole('button', { name }).querySelector('svg') as SVGSVGElement
    const rect = svg('Hide sidebar').querySelector('rect') as SVGRectElement
    const stroke = Number(svg('Hide sidebar').getAttribute('stroke-width'))
    expect(Number(rect.getAttribute('width')) + stroke).toBeCloseTo(18.7, 5)
    expect(Number(rect.getAttribute('height')) + stroke).toBeCloseTo(14.2, 5)
    // Points of an M/L/H/V path with relative lowercase steps, enough for the arrows.
    const extent = (d: string): [number, number] => {
      const xs: number[] = []
      const ys: number[] = []
      let x = 0
      let y = 0
      for (const [, cmd = '', args = ''] of d.matchAll(/([MLHVmlhv])([^MLHVmlhv]*)/g)) {
        const n = (args.match(/-?\d*\.?\d+/g) ?? []).map(Number)
        const at = (i: number) => n[i] ?? 0
        const step = 'HVhv'.includes(cmd) ? 1 : 2
        for (let i = 0; i < n.length; i += step) {
          if (cmd === 'H') x = at(i)
          else if (cmd === 'h') x += at(i)
          else if (cmd === 'V') y = at(i)
          else if (cmd === 'v') y += at(i)
          else if (cmd === cmd.toUpperCase()) [x, y] = [at(i), at(i + 1)]
          else [x, y] = [x + at(i), y + at(i + 1)]
          xs.push(x)
          ys.push(y)
        }
      }
      return [Math.max(...xs) - Math.min(...xs), Math.max(...ys) - Math.min(...ys)]
    }
    for (const name of ['Go back', 'Go forward']) {
      const arrow = svg(name)
      const [w, h] = extent(arrow.querySelector('path')?.getAttribute('d') ?? '')
      const k = Number(arrow.getAttribute('width')) / arrow.viewBox.baseVal.width
      const arrowStroke = Number(arrow.getAttribute('stroke-width'))
      expect((w + arrowStroke) * k).toBeCloseTo(14.7, 5)
      expect((h + arrowStroke) * k).toBeCloseTo(11.6, 5)
    }
  })

  it('keeps only the toggle in split view, where each pane has its own back, forward and reload', () => {
    mount(true)
    expect(screen.getByRole('button', { name: 'Hide sidebar' })).toBeInTheDocument()
    expect(screen.queryByRole('button', { name: 'Go back' })).toBeNull()
    expect(screen.queryByRole('button', { name: 'Reload' })).toBeNull()
  })

  // The breakpoint: up to 211 the toggle and reload fold into "...".
  it('folds the toggle and reload into "..." at 211 and shows them again at 212', () => {
    mount(false, 211)
    expect(screen.queryByRole('button', { name: 'Hide sidebar' })).toBeNull()
    expect(screen.queryByRole('button', { name: 'Reload' })).toBeNull()
    expect(screen.getByRole('button', { name: 'Go back' })).toBeInTheDocument()
    expect(screen.getByRole('button', { name: 'Go forward' })).toBeInTheDocument()
    expect(screen.getByRole('button', { name: 'More options' })).toHaveAttribute('aria-haspopup', 'menu')
  })

  it('opens the "..." menu under its button', async () => {
    const stub = stubClu()
    window.clu = { ...stub.clu, windowId: WIN }
    render(<TopRow />)
    const win = defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: WIN })
    win.shell.layout.sidebarRect = { ...win.shell.layout.sidebarRect, width: 180 }
    act(() => stub.push({ kind: 'snapshot', rev: 1, state: { ...defaultState(), rev: 1, windows: { [WIN]: win } } }))
    await act(async () => screen.getByRole('button', { name: 'More options' }).click())
    expect(stub.calls.filter((c) => c.name === 'tabs.openMenu').map((c) => (c.payload as { menu: string }).menu)).toEqual(['more'])
  })

  it('keeps the toggle, back, forward and reload at 212 and at 500', () => {
    for (const w of [212, 500]) {
      mount(false, w)
      expect(screen.getByRole('button', { name: 'Hide sidebar' })).toBeInTheDocument()
      expect(screen.getByRole('button', { name: 'Reload' })).toBeInTheDocument()
      expect(screen.queryByRole('button', { name: 'More options' })).toBeNull()
      cleanup()
    }
  })
  // The reload swaps reload for stop once the load has run a while; the reload button that comes back must not turn again.
  it('reloads once and turns once per click, and the button back after the load stays at rest', async () => {
    const stub = stubClu({ 'nav.reload': () => null })
    window.clu = { ...stub.clu, windowId: WIN }
    render(<TopRow />)
    const win = defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: WIN })
    win.activeTabId = A
    const state = (rev: number, loading: boolean) => {
      const tab = { ...defaultTabState({ id: A, profileId: WIN, spaceId: WIN, section: 'today', url: 'https://example.com/' }), loading }
      return { ...defaultState(), rev, windows: { [WIN]: win }, tabs: { [A]: tab } }
    }
    act(() => stub.push({ kind: 'snapshot', rev: 1, state: state(1, false) }))
    const glyph = () => screen.getByRole('button', { name: 'Reload' }).querySelector('svg')
    expect(glyph()?.classList.contains('clu-reload-spin')).toBe(false)
    await act(async () => screen.getByRole('button', { name: 'Reload' }).click())
    expect(stub.calls.filter((c) => c.name === 'nav.reload').map((c) => c.payload)).toEqual([{ tabId: A }])
    expect(glyph()?.classList.contains('clu-reload-spin')).toBe(true)
    act(() => stub.push({ kind: 'snapshot', rev: 2, state: state(2, true) }))
    expect(await screen.findByRole('button', { name: 'Stop' })).toBeInTheDocument()
    act(() => stub.push({ kind: 'snapshot', rev: 3, state: state(3, false) }))
    expect(glyph()?.classList.contains('clu-reload-spin')).toBe(false)
    expect(stub.calls.filter((c) => c.name === 'nav.reload')).toHaveLength(1)
    // A turn that finishes before the page reports loading ends at rest as well.
    await act(async () => screen.getByRole('button', { name: 'Reload' }).click())
    expect(glyph()?.classList.contains('clu-reload-spin')).toBe(true)
    // jsdom has no AnimationEvent, so React listens for the prefixed name.
    fireEvent(glyph() as SVGSVGElement, new Event('webkitAnimationEnd', { bubbles: true }))
    expect(glyph()?.classList.contains('clu-reload-spin')).toBe(false)
    expect(stub.calls.filter((c) => c.name === 'nav.reload')).toHaveLength(2)
  })

  it('Cmd+click and middle click on Back and Forward go there in a new tab, Shift in front', async () => {
    const stub = stubClu({ 'nav.back': () => null, 'nav.forward': () => null })
    window.clu = { ...stub.clu, windowId: WIN }
    render(<TopRow />)
    const win = defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: WIN })
    win.activeTabId = A
    const tab = { ...defaultTabState({ id: A, profileId: WIN, spaceId: WIN, section: 'today', url: 'https://example.com/' }), canGoBack: true, canGoForward: true }
    act(() => stub.push({ kind: 'snapshot', rev: 1, state: { ...defaultState(), rev: 1, windows: { [WIN]: win }, tabs: { [A]: tab } } }))
    const back = screen.getByRole('button', { name: 'Go back' })
    fireEvent.click(back)
    fireEvent.click(back, { metaKey: true })
    fireEvent.click(back, { metaKey: true, shiftKey: true })
    fireEvent(screen.getByRole('button', { name: 'Go forward' }), new MouseEvent('auxclick', { bubbles: true, button: 1 }))
    await act(async () => {})
    expect(stub.calls.filter((c) => c.name.startsWith('nav.')).map((c) => [c.name, c.payload])).toEqual([
      ['nav.back', { tabId: A }],
      ['nav.back', { tabId: A, newTab: 'background' }],
      ['nav.back', { tabId: A, newTab: 'foreground' }],
      ['nav.forward', { tabId: A, newTab: 'background' }]
    ])
  })
})
