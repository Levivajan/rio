// Reader's look panel and the translate panel: what each choice sends, what they say when the Mac can't translate, and
// closing.
import { act, fireEvent, render, screen, within } from '@testing-library/react'
import { afterEach, describe, expect, it, vi } from 'vitest'
import { defaultState, defaultTabState, defaultWindowState, type OverlaySurfaceState } from '../../../shared/state'
import { defaultReadingTab, type TranslationState } from '../../../shared/state/reading'
import type { Json } from '../../../shared/types'
import { stubClu } from '../../../test-utils/stubClu'
import { stateMirror } from '../../common/store'
import { SITE_CONTROLS_CLOSE_MS } from '../extensions/SiteControlsPopover'
import { ReaderLookPopover } from './ReaderLookPopover'
import { problemText, TranslatePopover } from './TranslatePopover'

const WIN = '00000000-0000-4000-8000-000000000001'
const TAB = '00000000-0000-4000-8000-000000000002'
const INST = '77777777-7777-4777-8777-777777777777'
const FRENCH: TranslationState = { source: 'fr', target: 'en', status: 'offer', problem: null, progress: 0, alwaysLanguage: false, neverLanguage: false, neverSite: false }
const surface = (name: string): OverlaySurfaceState => ({ instanceId: INST, surface: name, layer: 'top', modality: 'light-dismiss', rect: { x: 200, y: 40, width: 26, height: 26 }, openedFrom: null, focus: true, slot: null, props: {} })

async function mount(name: 'reader-look' | 'translate', translation: TranslationState | null = FRENCH, global: Record<string, Json> = {}) {
  const stub = stubClu({ 'translate.languages': () => ({ languages: ['de', 'en', 'fr'] }), 'translate.start': () => null, 'translate.showOriginal': () => null, 'translate.setRule': () => null, 'translate.openLanguageSettings': () => null, 'settings.set': () => null })
  window.clu = { ...stub.clu, windowId: WIN }
  stateMirror()
  const win = defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: WIN })
  win.activeTabId = TAB
  win.overlay.surfaces = [surface(name)]
  const tabs = { [TAB]: { ...defaultTabState({ id: TAB, profileId: WIN, spaceId: WIN, section: 'today' as const, url: 'https://www.lemonde.example/a' }), ...defaultReadingTab(), translation } }
  act(() => stub.push({ kind: 'snapshot', rev: 1, state: { ...defaultState(), rev: 1, windows: { [WIN]: win }, tabs, settings: { global, byProfile: {} } } }))
  const Panel = name === 'translate' ? TranslatePopover : ReaderLookPopover
  await act(async () => {
    render(<Panel instance={surface(name)} windowId={WIN} />)
    await Promise.resolve()
  })
  return stub
}
const sent = (stub: Awaited<ReturnType<typeof mount>>, name: string) => stub.calls.filter((c) => c.name === name).map((c) => c.payload)
afterEach(() => vi.useRealTimers())

describe('Reader text and colors', () => {
  it('saves each choice as an app-wide setting', async () => {
    const stub = await mount('reader-look')
    expect(screen.getByRole('radio', { name: 'Serif' })).toHaveAttribute('aria-checked', 'true')
    fireEvent.click(screen.getByRole('radio', { name: 'Mono' }))
    fireEvent.click(screen.getByRole('radio', { name: 'Wide' }))
    fireEvent.click(screen.getByRole('radio', { name: 'Sepia' }))
    fireEvent.click(screen.getByRole('button', { name: 'Larger text' }))
    expect(sent(stub, 'settings.set')).toEqual([
      { key: 'reader.font', scope: 'global', value: 'mono' },
      { key: 'reader.width', scope: 'global', value: 'wide' },
      { key: 'reader.theme', scope: 'global', value: 'sepia' },
      { key: 'reader.size', scope: 'global', value: 20 }
    ])
  })
  it('stops at the largest and smallest size', async () => {
    await mount('reader-look', null, { 'reader.size': 32 })
    expect(screen.getByRole('button', { name: 'Larger text' })).toBeDisabled()
    expect(screen.getByRole('button', { name: 'Smaller text' })).toBeEnabled()
  })
  it('closes when the command bar opens over it', async () => {
    const stub = await mount('reader-look')
    vi.useFakeTimers()
    act(() => stub.push({ kind: 'patch', rev: 2, ops: [{ op: 'set', path: ['windows', WIN, 'command'], value: { sessionId: 'a', mode: 'new-tab', targetTabId: null, initialText: '' } }] }))
    act(() => void vi.advanceTimersByTime(SITE_CONTROLS_CLOSE_MS))
    expect(sent(stub, 'overlay.close')).toEqual([{ instanceId: INST }])
  })
  it('closes on Escape', async () => {
    const stub = await mount('reader-look')
    vi.useFakeTimers()
    fireEvent.keyDown(window, { key: 'Escape' })
    act(() => void vi.advanceTimersByTime(SITE_CONTROLS_CLOSE_MS))
    expect(sent(stub, 'overlay.close')).toEqual([{ instanceId: INST }])
  })
})

describe('the translate panel', () => {
  it('translates from and to the languages it shows', async () => {
    const stub = await mount('translate')
    expect(screen.getByRole('combobox', { name: 'From' })).toHaveValue('fr')
    fireEvent.change(screen.getByRole('combobox', { name: 'To' }), { target: { value: 'de' } })
    fireEvent.click(screen.getByRole('button', { name: 'Translate' }))
    expect(sent(stub, 'translate.start')).toEqual([{ tabId: TAB, source: 'fr', target: 'de' }])
  })
  it('asks for the language of a page Rio can’t tell, and has no language rules for it', async () => {
    const stub = await mount('translate', { ...FRENCH, source: null, status: 'none' })
    expect(screen.getByRole('button', { name: 'Translate' })).toBeDisabled()
    expect(screen.queryByRole('switch', { name: /^Always/ })).toBeNull()
    fireEvent.change(screen.getByRole('combobox', { name: 'From' }), { target: { value: 'de' } })
    fireEvent.click(screen.getByRole('button', { name: 'Translate' }))
    expect(sent(stub, 'translate.start')).toEqual([{ tabId: TAB, source: 'de', target: 'en' }])
  })
  it('shows progress and the original while translating and after', async () => {
    const stub = await mount('translate', { ...FRENCH, status: 'translating', progress: 0.42 })
    expect(screen.getByRole('progressbar')).toHaveAttribute('aria-valuenow', '42')
    fireEvent.click(screen.getByRole('button', { name: 'Show Original' }))
    expect(sent(stub, 'translate.showOriginal')).toEqual([{ tabId: TAB }])
    expect(screen.queryByRole('button', { name: 'Translate' })).toBeNull()
  })
  it('offers a translated page in another language', async () => {
    await mount('translate', { ...FRENCH, status: 'translated', progress: 1 })
    expect(screen.queryByRole('button', { name: 'Translate' })).toBeNull()
    fireEvent.change(screen.getByRole('combobox', { name: 'To' }), { target: { value: 'de' } })
    expect(screen.getByRole('button', { name: 'Translate' })).toBeEnabled()
  })
  it('sends the three rules', async () => {
    const stub = await mount('translate')
    fireEvent.click(screen.getByRole('switch', { name: 'Always translate French' }))
    fireEvent.click(screen.getByRole('switch', { name: 'Never translate French' }))
    fireEvent.click(screen.getByRole('switch', { name: 'Never translate lemonde.example' }))
    expect(sent(stub, 'translate.setRule')).toEqual(['always-language', 'never-language', 'never-site'].map((rule) => ({ tabId: TAB, rule, on: true })))
  })
  it('sends the person to System Settings for languages the Mac lacks', async () => {
    const stub = await mount('translate', { ...FRENCH, problem: 'not-installed' })
    expect(within(screen.getByRole('dialog')).getByRole('status')).toHaveTextContent('French and English aren’t both on this Mac yet')
    fireEvent.click(screen.getByRole('button', { name: 'Open System Settings' }))
    expect(sent(stub, 'translate.openLanguageSettings')).toEqual([{}])
    expect(screen.getByRole('button', { name: 'Try Again' })).toBeEnabled()
  })
  it('says plainly that an older macOS can’t translate, and offers nothing it can’t do', async () => {
    await mount('translate', { ...FRENCH, problem: 'old-macos' })
    expect(screen.getByRole('status')).toHaveTextContent('Translating pages needs macOS 26 or later.')
    expect(screen.queryAllByRole('button')).toHaveLength(0)
    expect(screen.queryAllByRole('switch')).toHaveLength(0)
  })
  it('has a sentence for every problem', () => {
    for (const problem of ['old-macos', 'not-installed', 'unsupported', 'no-text', 'failed'] as const) expect(problemText({ ...FRENCH, problem })).toMatch(/\.$/)
    expect(problemText(FRENCH)).toBeNull()
  })
  it('closes when the page goes away', async () => {
    const stub = await mount('translate', null)
    expect(sent(stub, 'overlay.close')).toEqual([{ instanceId: INST }])
  })
})
