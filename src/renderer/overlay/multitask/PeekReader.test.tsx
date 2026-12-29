import { act, fireEvent, render, screen } from '@testing-library/react'
import { afterEach, beforeEach, describe, expect, it, vi } from 'vitest'
import { defaultState, defaultWindowState, type OverlaySurfaceState } from '../../../shared/state'
import type { PeekReader as Article } from '../../../shared/state/multitask'
import { stubClu } from '../../../test-utils/stubClu'
import { PeekChrome } from './PeekChrome'
import { READER_SIZES, resetReaderSizeForTesting, runs } from './PeekReader'

const WIN = '00000000-0000-4000-8000-000000000001'
const CARD = { x: 339, y: 55, width: 863, height: 690 }
const ARTICLE: Article = {
  title: 'The case for slow software',
  byline: 'A. Writer',
  minutes: 8,
  blocks: [
    { kind: 'p', text: 'Most tools get faster every year.' },
    { kind: 'h', text: 'Quiet things' },
    { kind: 'li', text: 'It holds your place.' },
    { kind: 'li', text: 'It gets out of the way.' },
    { kind: 'quote', text: 'They wait for you.' },
    { kind: 'p', text: '<img src=x onerror=alert(1)>' }
  ]
}

beforeEach(() => {
  resetReaderSizeForTesting()
  Element.prototype.animate = vi.fn(() => ({ finished: Promise.resolve(), cancel: () => undefined }) as unknown as Animation) as unknown as Element['animate']
})
afterEach(() => {
  delete (Element.prototype as { animate?: unknown }).animate
})

function mount(opts: { on: boolean; article?: Article | null }) {
  const stub = stubClu({ 'peek.animationDone': () => null, 'peek.close': () => null, 'peek.reader': () => null })
  window.clu = { ...stub.clu, layer: 'under-peek', slot: null }
  const instance: OverlaySurfaceState = { instanceId: '77777777-7777-4777-8777-777777777777', surface: 'peek', layer: 'under-peek', modality: 'passive', rect: null, openedFrom: null, focus: false, slot: null, props: {} }
  const win = defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: WIN })
  win.peek = { seq: 3, url: 'https://example.org/essays/slow-software', host: 'example.org', title: 'Slow', favicon: null, canGoBack: false, canGoForward: false, loading: false, originRect: { x: 400, y: 120, width: 1, height: 1 }, cardRect: CARD, summary: 'A summary', reader: opts.article ?? null }
  const base = defaultState()
  const state = { ...base, rev: 1, settings: { ...base.settings, global: { ...base.settings.global, 'beta.peekReader': opts.on } }, windows: { [WIN]: win } }
  render(<PeekChrome instance={instance} windowId={WIN} />)
  act(() => stub.push({ kind: 'snapshot', rev: 1, state }))
  return stub
}

const calls = (stub: ReturnType<typeof stubClu>, name: string) => stub.calls.filter((c) => c.name === name).map((c) => c.payload)

describe('Reader in Peek', () => {
  it('shows no Reader button and no column with the switch off, even when the state holds an article', () => {
    mount({ on: false, article: ARTICLE })
    expect(screen.queryByRole('button', { name: 'Reader' })).toBeNull()
    expect(document.querySelector('[data-peek-reader]')).toBeNull()
    expect(document.querySelector('[data-peek-summary]')).not.toBeNull()
  })

  it('the Reader button in the rail asks the browser for the article', () => {
    const stub = mount({ on: true })
    const button = screen.getByRole('button', { name: 'Reader' })
    expect(button.getAttribute('aria-pressed')).toBe('false')
    fireEvent.click(button)
    expect(calls(stub, 'peek.reader')).toEqual([{ on: true }])
  })

  it('draws the article as text in a column, lists grouped, and the button turns Reader off', () => {
    const stub = mount({ on: true, article: ARTICLE })
    const reader = document.querySelector<HTMLElement>('[data-peek-reader]')
    expect(reader).not.toBeNull()
    expect(screen.getByRole('heading', { level: 1 }).textContent).toBe('The case for slow software')
    expect(reader?.textContent).toContain('A. Writer · 8 min read')
    expect(reader?.querySelectorAll('ul > li')).toHaveLength(2)
    // Page text is text: markup in it never becomes elements.
    expect(reader?.querySelector('img')).toBeNull()
    expect(reader?.textContent).toContain('<img src=x onerror=alert(1)>')
    // The summary strip makes way for the column.
    expect(document.querySelector('[data-peek-summary]')).toBeNull()
    const button = screen.getByRole('button', { name: 'Reader' })
    expect(button.getAttribute('aria-pressed')).toBe('true')
    fireEvent.click(button)
    expect(calls(stub, 'peek.reader')).toEqual([{ on: false }])
  })

  it('steps the text size within its range and Escape closes the Peek', () => {
    const stub = mount({ on: true, article: ARTICLE })
    const col = () => document.querySelector<HTMLElement>('.clu-reader-col')
    expect(col()?.style.fontSize).toBe(`${READER_SIZES[2]}px`)
    fireEvent.click(screen.getByRole('button', { name: 'Larger text' }))
    expect(col()?.style.fontSize).toBe(`${READER_SIZES[3]}px`)
    const smaller = screen.getByRole('button', { name: 'Smaller text' })
    for (let i = 0; i < 6; i++) fireEvent.click(smaller)
    expect(col()?.style.fontSize).toBe(`${READER_SIZES[0]}px`)
    expect((smaller as HTMLButtonElement).disabled).toBe(true)
    fireEvent.keyDown(document.querySelector('[data-peek-reader]') as HTMLElement, { key: 'Escape' })
    expect(calls(stub, 'peek.close')).toEqual([{}])
  })

  it('groups consecutive list items only', () => {
    expect(runs(ARTICLE.blocks).map((r) => [r.at, r.list, r.blocks.length])).toEqual([
      [0, false, 1],
      [1, false, 1],
      [2, true, 2],
      [4, false, 1],
      [5, false, 1]
    ])
  })
})
