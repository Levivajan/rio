// The Reader and Translate buttons in the URL pill and the Mini window toolbar.
import { act, fireEvent, render, screen } from '@testing-library/react'
import { describe, expect, it } from 'vitest'
import { defaultState, defaultTabState, defaultWindowState, type TabState } from '../../../shared/state'
import { defaultReadingTab, type ReadingTabFields, type TranslationState } from '../../../shared/state/reading'
import { stubClu } from '../../../test-utils/stubClu'
import { MiniToolbar } from '../multitask/MiniToolbar'
import { UrlPill } from '../shell/UrlPill'

const WIN = '00000000-0000-4000-8000-000000000001'
const TAB = '00000000-0000-4000-8000-000000000002'
const RECT = { x: 0, y: 0, width: 1, height: 1 }
const FRENCH: TranslationState = { source: 'fr', target: 'en', status: 'offer', problem: null, progress: 0, alwaysLanguage: false, neverLanguage: false, neverSite: false }

function mount(fields: Partial<ReadingTabFields>, { mini = false, peek = false } = {}) {
  const stub = stubClu({ 'reader.toggle': () => null, 'reader.openLook': () => null, 'translate.open': () => null, 'tabs.openMenu': () => null })
  window.clu = { ...stub.clu, windowId: WIN }
  const win = defaultWindowState({ id: WIN, kind: mini ? 'mini' : 'main', private: false, activeSpaceId: WIN })
  const reading = { ...defaultReadingTab(), ...fields }
  if (mini) {
    win.mini = { tabId: TAB, targetSpaceId: WIN, targetSpaceName: 'Home', profileMismatch: false, confirming: false, moving: false, url: 'https://a.com/x', title: '', favicon: null, loading: false, progress: 1, canGoBack: false }
    win.miniPage = { site: 'a.com', blockedCount: 0, blockingEnabled: true, devMode: false, ignoreCache: false, blockedPopups: [], ...reading }
  } else win.activeTabId = TAB
  if (peek) win.peek = { seq: 1, url: 'https://b.com/', host: '', title: '', favicon: null, canGoBack: false, canGoForward: false, loading: false, originRect: RECT, cardRect: RECT, summary: null }
  const tabs: Record<string, TabState> = mini ? {} : { [TAB]: { ...defaultTabState({ id: TAB, profileId: WIN, spaceId: WIN, section: 'today' as const, url: 'https://a.com/x', title: 'A' }), ...reading } }
  render(mini ? <MiniToolbar mini={win.mini} /> : <UrlPill />)
  act(() => stub.push({ kind: 'snapshot', rev: 1, state: { ...defaultState(), rev: 1, windows: { [WIN]: win }, tabs } }))
  return stub
}
const pill = () => document.querySelector<HTMLElement>('[data-shell="url-pill"]')

describe('the Reader button', () => {
  it('is absent on a page that is no article', () => {
    mount({})
    expect(screen.queryByRole('button', { name: /Reader/ })).toBeNull()
    expect(pill()).not.toHaveAttribute('data-reading')
  })
  it('shows on hover for an article, and toggles it', () => {
    const stub = mount({ reader: { available: true, on: false } })
    const button = screen.getByRole('button', { name: 'Show Reader' })
    expect(button).toHaveClass('clu-reveal')
    expect(button).toHaveAttribute('aria-pressed', 'false')
    fireEvent.click(button)
    expect(stub.calls).toContainEqual({ name: 'reader.toggle', payload: { tabId: TAB } })
  })
  it('stays in sight and pressed while Reader is on, as the way back', () => {
    mount({ reader: { available: false, on: true } })
    const button = screen.getByRole('button', { name: 'Close Reader' })
    expect(button).not.toHaveClass('clu-reveal')
    expect(button).toHaveAttribute('aria-pressed', 'true')
    expect(pill()?.style.getPropertyValue('--reading-rest')).toBe('1')
  })
  it('opens text and colors on a right-click, not the toolbar menu under it', () => {
    const stub = mount({ reader: { available: true, on: false } })
    fireEvent.contextMenu(screen.getByRole('button', { name: 'Show Reader' }))
    expect(stub.calls.map((c) => c.name)).toContain('reader.openLook')
    expect(stub.calls.map((c) => c.name)).not.toContain('tabs.openMenu')
  })
  it('hides while a Peek is open: it would act on the tab under it', () => {
    mount({ reader: { available: true, on: true }, translation: FRENCH }, { peek: true })
    expect(document.querySelector('[data-reader-button], [data-translate-button]')).toBeNull()
  })
})

describe('the Translate button', () => {
  it('is absent until there is something to offer', () => {
    mount({ translation: { ...FRENCH, status: 'none' } })
    expect(document.querySelector('[data-translate-button]')).toBeNull()
  })
  it('names the language and opens the panel under itself', () => {
    const stub = mount({ translation: FRENCH })
    fireEvent.click(screen.getByRole('button', { name: 'Translate from French' }))
    expect(stub.calls.find((c) => c.name === 'translate.open')?.payload).toMatchObject({ anchor: { x: expect.any(Number), width: expect.any(Number) } })
  })
  it('says when it is at work and when the page is a translation', () => {
    mount({ translation: { ...FRENCH, status: 'translating', progress: 0.5 } })
    expect(screen.getByRole('button', { name: 'Translating…' })).toBeInTheDocument()
  })
  it('names the language of a translated page', () => {
    mount({ translation: { ...FRENCH, status: 'translated' } })
    expect(screen.getByRole('button', { name: 'Translated to English' })).toBeInTheDocument()
  })
})

it('gives the Mini window both buttons for its page', () => {
  const stub = mount({ reader: { available: true, on: false }, translation: FRENCH }, { mini: true })
  fireEvent.click(screen.getByRole('button', { name: 'Show Reader' }))
  expect(stub.calls).toContainEqual({ name: 'reader.toggle', payload: { tabId: TAB } })
  expect(screen.getByRole('button', { name: 'Translate from French' })).toBeInTheDocument()
})
