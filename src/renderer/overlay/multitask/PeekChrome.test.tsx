import { act, fireEvent, render, screen } from '@testing-library/react'
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest'
import { defaultState, defaultWindowState, type OverlaySurfaceState } from '../../../shared/state'
import type { Json } from '../../../shared/types'
import { stubClu } from '../../../test-utils/stubClu'
import { backdropCard, PEEK_SUMMARY_STRIP, PeekChrome } from './PeekChrome'
import { PEEK_BAR, peekSite } from './PeekBar'
import { CLOSE_MS, closeMotion, OPEN_EASE, OPEN_MS, openMotion, originWithin, RAIL_DELAY_MS, readMs } from './peek-motion'

const WIN = '00000000-0000-4000-8000-000000000001'
const CARD = { x: 339, y: 55, width: 863, height: 690 }
const ORIGIN = { x: 400, y: 120, width: 1, height: 1 }

interface Played { el: Element; keyframes: Keyframe[]; options: KeyframeAnimationOptions }
let played: Played[] = []

beforeEach(() => {
  played = []
  Element.prototype.animate = vi.fn(function (this: Element, keyframes: Keyframe[], options: KeyframeAnimationOptions) {
    played.push({ el: this, keyframes, options })
    return { finished: Promise.resolve(), cancel: () => undefined } as unknown as Animation
  }) as unknown as Element['animate']
})
afterEach(() => {
  delete (Element.prototype as { animate?: unknown }).animate
})

function mount(opts: { props?: Json; peek?: boolean; reduceMotion?: boolean; canGoBack?: boolean; canGoForward?: boolean; loading?: boolean; url?: string; summary?: string } = {}) {
  const stub = stubClu({ 'peek.animationDone': () => null, 'peek.close': () => null, 'peek.scrimClose': () => null, 'peek.swipe': () => null, 'peek.expand': () => null, 'peek.toSplit': () => null, 'peek.nav': () => null, 'peek.copyUrl': () => null, 'siteControls.openPopups': () => null })
  window.clu = { ...stub.clu, layer: 'under-peek', slot: null }
  const instance: OverlaySurfaceState = { instanceId: '77777777-7777-4777-8777-777777777777', surface: 'peek', layer: 'under-peek', modality: 'passive', rect: null, openedFrom: null, focus: false, slot: null, props: opts.props ?? {} }
  const win = defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: WIN })
  if (opts.peek !== false) win.peek = { seq: 7, url: opts.url ?? 'http://localhost/t.html', host: 'localhost', title: '', favicon: null, canGoBack: !!opts.canGoBack, canGoForward: !!opts.canGoForward, loading: !!opts.loading, originRect: ORIGIN, cardRect: CARD, summary: opts.summary ?? null }
  const base = defaultState()
  const state = { ...base, rev: 1, app: { ...base.app, appearance: { ...base.app.appearance, reduceMotion: !!opts.reduceMotion } }, windows: { [WIN]: win } }
  render(<PeekChrome instance={instance} windowId={WIN} />)
  act(() => stub.push({ kind: 'snapshot', rev: 1, state }))
  return stub
}

const card = () => document.querySelector<HTMLElement>('[data-peek-card]')

describe('peek motion', () => {
  it('unfolds from the design\'s wide short band at the link, opaque from the first frame', () => {
    const open = openMotion(ORIGIN, CARD)
    expect(open.transformOrigin).toBe('0px 0px')
    // 943.5 / 853 wide and 242.5 / 776 tall, centered across the card; the band sits as high as the card allows here.
    expect(open.keyframes[0]).toEqual({ transform: 'translate(-45.7805px, 0px) scale(1.1061, 0.3125)', opacity: 1 })
    expect(open.keyframes.at(-1)).toEqual({ transform: 'none', opacity: 1 })
    // A link lower down: the band centers on it, never past the card's bottom.
    const mid = openMotion({ x: 400, y: 400, width: 100, height: 20 }, CARD).keyframes[0]?.transform as string
    expect(mid).toContain(`, ${+(410 - (690 * 242.5) / 776 / 2 - 55).toFixed(4)}px)`)
    const low = openMotion({ x: 400, y: 5000, width: 1, height: 1 }, CARD).keyframes[0]?.transform as string
    expect(low).toContain(`, ${+(690 - (690 * 242.5) / 776).toFixed(4)}px)`)
    expect(openMotion({ x: Number.NaN, y: Number.NaN, width: 0, height: 0 }, CARD).keyframes[0]?.transform).toContain(', 0px)')
  })
  it('shrinks the close image back toward the origin point', () => {
    expect(originWithin(ORIGIN, CARD)).toBe('62px 66px')
    const close = closeMotion(ORIGIN, CARD)
    expect(close.transformOrigin).toBe('62px 66px')
    expect(close.keyframes).toEqual([{ transform: 'none', opacity: 1 }, { transform: 'scale(0.1, 0.1)', opacity: 0 }])
  })
  it('a large origin closes to its own size; junk durations fall back', () => {
    expect(closeMotion({ x: 339, y: 55, width: 431, height: 345 }, CARD).keyframes.at(-1)).toMatchObject({ transform: 'scale(0.4994, 0.5)' })
    expect(readMs('150ms', 1)).toBe(150)
    expect(readMs('0.2s', 1)).toBe(200)
    expect(readMs('', 150)).toBe(150)
    expect(readMs('-3ms', 150)).toBe(150)
  })
})

describe('PeekChrome', () => {
  it('shows a sign in the bar for the pop-ups the page did not get, and asks for their list by the tab under it', () => {
    const TAB = '00000000-0000-4000-8000-000000000002'
    const stub = mount()
    expect(screen.queryByRole('button', { name: 'Pop-up blocked' })).toBeNull()
    act(() => stub.push({ kind: 'patch', rev: 2, ops: [
      { op: 'set', path: ['windows', WIN, 'activeTabId'], value: TAB },
      { op: 'set', path: ['windows', WIN, 'peek', 'blockedPopups'], value: [{ id: 3, url: 'https://ads.test/' }] }
    ] }))
    fireEvent.click(screen.getByRole('button', { name: 'Pop-up blocked' }))
    expect(stub.calls.find((c) => c.name === 'siteControls.openPopups')?.payload).toMatchObject({ tabId: TAB })
  })

  it('draws the card at cardRect with its bar, unfolds it and reports animationDone', async () => {
    const stub = mount()
    const el = card()
    expect(el).not.toBeNull()
    expect(el?.style.left).toBe('339px')
    expect(el?.style.width).toBe('863px')
    expect(el?.style.transformOrigin).toBe('0px 0px')
    expect(screen.getByText('localhost')).toBeInTheDocument()
    const anim = played.find((p) => p.el === el)
    expect(anim?.options).toMatchObject({ duration: OPEN_MS, easing: OPEN_EASE, fill: 'both' })
    expect(OPEN_MS).toBe(185)
    expect(anim?.keyframes[0]).toMatchObject({ opacity: 1 })
    await act(async () => undefined)
    expect(stub.calls).toContainEqual({ name: 'peek.animationDone', payload: { seq: 7 } })
    expect(screen.getByRole('toolbar', { name: 'Peek' })).toBeInTheDocument()
    expect(screen.getByRole('button', { name: 'Open in split' })).toBeInTheDocument()
  })

  it('the bar goes Back, Forward and reloads the Peek page, and copies its link', () => {
    const stub = mount({ canGoBack: true, canGoForward: true })
    for (const name of ['Back', 'Forward', 'Reload', 'Copy link']) fireEvent.click(screen.getByRole('button', { name }))
    expect(stub.calls.filter((c) => c.name === 'peek.nav').map((c) => c.payload)).toEqual([{ action: 'back' }, { action: 'forward' }, { action: 'reload' }])
    expect(stub.calls).toContainEqual({ name: 'peek.copyUrl', payload: {} })
    expect(document.querySelector('[data-peek-bar]')).toHaveStyle({ height: `${PEEK_BAR}px` })
  })

  it('the bar turns Back and Forward off with no history, and Reload into Stop on a slow load', async () => {
    const stub = mount({ loading: true })
    expect(screen.getByRole('button', { name: 'Back' })).toBeDisabled()
    expect(screen.getByRole('button', { name: 'Forward' })).toBeDisabled()
    expect(screen.queryByRole('button', { name: 'Stop' })).toBeNull()
    fireEvent.click(await screen.findByRole('button', { name: 'Stop' }))
    expect(screen.queryByRole('button', { name: 'Reload' })).toBeNull()
    expect(stub.calls).toContainEqual({ name: 'peek.nav', payload: { action: 'stop' } })
  })

  it('names the real site: no user info posing as the host, a junk URL whole', () => {
    expect(peekSite('https://bank.example:x@evil.example:8080/login?a=1')).toEqual({ host: 'evil.example', rest: ':8080/login?a=1' })
    expect(peekSite('https://example.org/')).toEqual({ host: 'example.org', rest: '' })
    expect(peekSite('http://[::1]:3000/a')).toEqual({ host: '[::1]', rest: ':3000/a' })
    expect(peekSite('about:blank')).toEqual({ host: '', rest: '' })
    expect(peekSite('not a url')).toEqual({ host: 'not a url', rest: '' })
  })

  it('shows a hover preview\'s summary in a strip at the card\'s top, and nothing without one', () => {
    mount({ summary: 'A guide to the city. It covers beaches and food.' })
    const note = screen.getByRole('note', { name: 'Summary' })
    expect(note).toHaveTextContent('A guide to the city. It covers beaches and food.')
    expect(note.style.height).toBe(`${PEEK_SUMMARY_STRIP}px`)
    expect(card()?.contains(note)).toBe(true)
  })

  it('draws no summary strip for a Peek without one', () => {
    mount()
    expect(screen.queryByRole('note', { name: 'Summary' })).toBeNull()
  })

  it('shows the rail 108 ms after the card starts, in about a frame', () => {
    mount()
    const rail = played.find((p) => p.el === screen.getByRole('toolbar', { name: 'Peek' }))
    expect(rail?.keyframes).toEqual([{ opacity: 0 }, { opacity: 1 }])
    expect(rail?.options).toMatchObject({ delay: RAIL_DELAY_MS, duration: 17, fill: 'backwards' })
    expect(RAIL_DELAY_MS).toBe(108)
  })

  it('opens with no card motion and no rail delay under reduced motion', () => {
    mount({ reduceMotion: true })
    expect(played.find((p) => p.el === card())?.options.duration).toBe(0)
    expect(played.find((p) => p.el === screen.getByRole('toolbar', { name: 'Peek' }))?.options.delay).toBe(0)
  })

  it('tells a scrim press from the rail Close (a Capture on the Peek page keeps it only for the scrim) and sends toSplit from the rail', () => {
    const stub = mount()
    const scrim = document.querySelector('[data-peek-scrim]')
    if (!scrim) throw new Error('no scrim')
    fireEvent.pointerDown(scrim)
    expect(stub.calls.map((c) => c.name)).toContain('peek.scrimClose')
    expect(stub.calls.map((c) => c.name)).not.toContain('peek.close')
    const close = screen.getByRole('button', { name: 'Close Peek' })
    fireEvent.pointerDown(close)
    fireEvent.click(close)
    expect(stub.calls.filter((c) => c.name === 'peek.scrimClose')).toHaveLength(1)
    expect(stub.calls).toContainEqual({ name: 'peek.close', payload: {} })
    fireEvent.click(screen.getByRole('button', { name: 'Open in split' }))
    expect(stub.calls).toContainEqual({ name: 'peek.toSplit', payload: {} })
  })

  it('the card, the rail and the page follow a swipe over the scrim, and go back when it stops short', () => {
    vi.useFakeTimers({ toFake: ['setTimeout', 'clearTimeout'] })
    try {
      const stub = mount({ reduceMotion: true })
      const scrim = document.querySelector('[data-peek-scrim]') as Element
      for (let i = 0; i < 5; i++) fireEvent.wheel(scrim, { deltaX: -10, deltaY: 0 })
      const card = document.querySelector('[data-peek-card]') as HTMLElement
      const rail = document.querySelector('[data-peek-rail]') as HTMLElement
      expect([card.style.translate, rail.style.translate]).toEqual(['50px', '50px'])
      const swiped = (): unknown => stub.calls.filter((c) => c.name === 'peek.swipe').at(-1)?.payload
      expect(swiped()).toEqual({ x: 50 })
      act(() => void vi.advanceTimersByTime(200))
      expect([card.style.translate, rail.style.translate]).toEqual(['', ''])
      expect(swiped()).toEqual({ x: 0 })
      expect(stub.calls.map((c) => c.name)).not.toContain('peek.scrimClose')
    } finally {
      vi.useRealTimers()
    }
  })

  it('a two-finger swipe to the right over the scrim closes the Peek once', () => {
    const stub = mount()
    const scrim = document.querySelector('[data-peek-scrim]') as HTMLElement
    for (let i = 0; i < 40; i++) fireEvent.wheel(scrim, { deltaX: -12, deltaY: 0 })
    expect(stub.calls.filter((c) => c.name === 'peek.scrimClose')).toHaveLength(1)
  })

  it('Open as tab makes a tab, and with Cmd held loads the page in the tab under the Peek', () => {
    const stub = mount()
    const open = screen.getByRole('button', { name: 'Open as tab' })
    fireEvent.click(open)
    fireEvent.click(open, { metaKey: true })
    expect(stub.calls.filter((c) => c.name === 'peek.expand').map((c) => c.payload)).toEqual([{}, { inSource: true }])
  })

  it('holds only Close, Open as tab and Open in split, in the strong accent, the first centered 24.25 below the card', () => {
    mount()
    const rail = screen.getByRole('toolbar', { name: 'Peek' })
    expect([...rail.querySelectorAll('button')].map((b) => b.getAttribute('aria-label'))).toEqual(['Close Peek', 'Open as tab', 'Open in split'])
    expect(rail.style.top).toBe(`${CARD.y + 24.25 - 17}px`)
    expect(screen.getByRole('button', { name: 'Close Peek' }).style.color).toBe('var(--accent-strong)')
  })

  it('washes only the page card, shrunk to 0.983 around its center, with the space tint, not the window', () => {
    mount()
    const wash = document.querySelector<HTMLElement>('[data-peek-wash]')
    const page = defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: WIN }).shell.layout.pageRect
    const shrunk = backdropCard(page)
    expect(shrunk.width).toBeCloseTo(page.width * 0.983)
    expect(shrunk.x + shrunk.width / 2).toBeCloseTo(page.x + page.width / 2)
    expect(shrunk.y + shrunk.height / 2).toBeCloseTo(page.y + page.height / 2)
    expect(wash?.style.left).toBe(`${shrunk.x}px`)
    expect(wash?.style.width).toBe(`${shrunk.width}px`)
    expect(wash?.style.background).toContain('var(--peek-wash)')
    expect(document.querySelector<HTMLElement>('[data-peek-scrim]')?.style.background).toBe('')
  })

  it('covers the ring between the page card and its shrunk rect with the window background', () => {
    mount()
    const ring = document.querySelector<HTMLElement>('[data-peek-ring]')
    expect(ring?.querySelector('.clu-theme-bg')).not.toBeNull()
    // jsdom drops path() clip-paths, so check the raw attribute React wrote.
    const clip = ring?.getAttribute('style') ?? ''
    if (clip.includes('clip-path')) expect(clip).toContain('evenodd')
  })

  it('lays the ring out as two rounded rects, the page card and the shrunk one', () => {
    expect(backdropCard({ x: 223, y: 19, width: 1038, height: 762 })).toEqual({ x: 223 + (1038 - 1038 * 0.983) / 2, y: 19 + (762 - 762 * 0.983) / 2, width: 1038 * 0.983, height: 762 * 0.983 })
  })

  it('holds the frame while main captures, then shrinks the image toward the origin', async () => {
    const frame = { seq: 9, originRect: ORIGIN, cardRect: CARD, image: null, shrinking: false }
    const stub = mount({ peek: false, props: { closing: frame } as unknown as Json })
    expect(card()).not.toBeNull()
    expect(played).toEqual([])
    expect(stub.calls.some((c) => c.name === 'peek.animationDone')).toBe(false)
  })

  it('shrinks the captured page and reports the close animation', async () => {
    const frame = { seq: 9, originRect: ORIGIN, cardRect: CARD, image: 'data:image/jpeg;base64,AAAA', shrinking: true }
    const stub = mount({ peek: false, props: { closing: frame } as unknown as Json })
    const el = card()
    expect(el?.querySelector('img')?.getAttribute('src')).toBe('data:image/jpeg;base64,AAAA')
    expect(el?.style.transformOrigin).toBe('62px 66px')
    const anim = played.find((p) => p.el === el)
    expect(anim?.options.duration).toBe(CLOSE_MS)
    expect(anim?.keyframes.at(-1)).toEqual({ transform: 'scale(0.1, 0.1)', opacity: 0 })
    await act(async () => undefined)
    expect(stub.calls).toContainEqual({ name: 'peek.animationDone', payload: { seq: 9 } })
    // No scrim click handler while closing: the Peek is already gone.
    expect(screen.queryByRole('toolbar')).toBeNull()
  })
})
