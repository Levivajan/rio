// FakeBridge handlers and seed for Reader and page translation, answered as CluReadingPage
// does, with no page under them: the state changes are what the harness shows. `?reading=1` seeds an article in French
// on the window's page.
import type { TranslateRule, TranslateRules } from '../../../shared/ipc/reading'
import type { CluState, OverlaySurfaceState } from '../../../shared/state'
import { defaultReadingTab, readingPageId, type ReadingTabFields, type TranslationState } from '../../../shared/state/reading'
import type { Rect } from '../../../shared/types'
import { FAKE } from './fake-seed'

export const FAKE_LANGUAGES = ['de', 'en', 'es', 'fr', 'it', 'ja', 'pt', 'zh', 'zh-TW']
const OFFER: TranslationState = { source: 'fr', target: 'en', status: 'offer', problem: null, progress: 0, alwaysLanguage: false, neverLanguage: false, neverSite: false }

export function withReadingSeed(state: CluState): CluState {
  const tabId = state.windows[FAKE.window]?.activeTabId
  const tab = tabId ? state.tabs[tabId] : undefined
  if (!tabId || !tab) return state
  return { ...state, tabs: { ...state.tabs, [tabId]: { ...tab, reader: { available: true, on: false }, translation: OFFER } } }
}

export interface ReadingHost {
  state(): CluState
  set(path: string[], value: unknown): void
  openSurface(windowId: string, spec: Omit<OverlaySurfaceState, 'instanceId' | 'slot' | 'openedFrom' | 'layer'>): string
  toast(windowId: string, text: string): void
}
type Ctx = { windowId: string }

export function createFakeReading(host: ReadingHost) {
  const rules: TranslateRules = { always: ['es'], never: ['de'], sites: ['news.example.com'] }
  const popover = (surface: string, rect: Rect) => ({ surface, modality: 'light-dismiss' as const, rect, focus: true, props: {} })
  /** The fields of the window's page and how to write one of them back. */
  const page = (windowId: string, tabId?: string) => {
    const s = host.state()
    const w = s.windows[windowId]
    const id = tabId ?? readingPageId(s, windowId)
    if (!w || !id) return null
    const mini = w.mini?.tabId === id
    const fields: Partial<ReadingTabFields> | null | undefined = mini ? w.miniPage : s.tabs[id]
    if (!fields) return null
    return { ...defaultReadingTab(), ...fields, put: (key: keyof ReadingTabFields, value: unknown) => host.set(mini ? ['windows', windowId, 'miniPage', key] : ['tabs', id, key], value) }
  }
  const change = (windowId: string, tabId: string, to: Partial<TranslationState>) => {
    const p = page(windowId, tabId)
    if (!p?.translation) return { __fakeError: { code: 'not-found' } }
    p.put('translation', { ...p.translation, ...to })
    return null
  }
  const toggle = (windowId: string, tabId?: string) => {
    const p = page(windowId, tabId)
    if (!p) return { __fakeError: { code: 'not-found' } }
    if (!p.reader.on && !p.reader.available) host.toast(windowId, 'Reader found no article on this page')
    else p.put('reader', { ...p.reader, on: !p.reader.on })
    return null
  }
  const listOf = (rule: TranslateRule) => (rule === 'always-language' ? rules.always : rule === 'never-language' ? rules.never : rules.sites)
  /** Where the pill draws the button: Translate at its right end, Reader there or left of it. */
  const anchor = (windowId: string, button: 'reader' | 'translate'): Rect => {
    const side = host.state().windows[windowId]?.shell.layout.sidebarRect
    const left = button === 'reader' && (page(windowId)?.translation?.status ?? 'none') !== 'none' ? 28 : 0
    return { x: (side?.x ?? 0) + (side?.width ?? 0) - 40 - left, y: 51, width: 26, height: 26 }
  }
  const start = (windowId: string, tabId: string, ask: { source?: string; target?: string }) => {
    const now = page(windowId, tabId)?.translation
    if (!now) return { __fakeError: { code: 'not-found' } }
    const source = ask.source ?? now.source
    const target = ask.target ?? now.target
    // Languages the Mac doesn't have, as a real Mac answers; Japanese stands for one not downloaded yet.
    if (source === 'ja' || target === 'ja') return change(windowId, tabId, { source, target, status: 'offer', problem: 'not-installed' })
    change(windowId, tabId, { source, target, status: 'translating', problem: null, progress: 0.4 })
    setTimeout(() => {
      if (page(windowId, tabId)?.translation?.status === 'translating') change(windowId, tabId, { status: 'translated', progress: 1 })
    }, 400)
    return null
  }
  return {
    /** The menu's and the command bar's commands; false for another module's. */
    runCommand(windowId: string, id: string): boolean {
      if (id === 'reader.toggle') toggle(windowId)
      else if (id === 'reader.look') host.openSurface(windowId, popover('reader-look', anchor(windowId, 'reader')))
      else if (id === 'translate.page') {
        if (page(windowId)?.translation) host.openSurface(windowId, popover('translate', anchor(windowId, 'translate')))
        else host.toast(windowId, 'This page can’t be translated')
      } else if (id === 'translate.original') {
        const tabId = readingPageId(host.state(), windowId)
        if (tabId) change(windowId, tabId, { status: 'offer', problem: null, progress: 0 })
      } else return false
      return true
    },
    handlers: {
      'reader.toggle': (p: { tabId?: string }, { windowId }: Ctx) => toggle(windowId, p.tabId),
      'reader.openLook': (p: { anchor: Rect }, { windowId }: Ctx) => void host.openSurface(windowId, popover('reader-look', p.anchor)),
      'translate.open': (p: { anchor: Rect }, { windowId }: Ctx) => void host.openSurface(windowId, popover('translate', p.anchor)),
      'translate.start': (p: { tabId: string; source?: string; target?: string }, { windowId }: Ctx) => start(windowId, p.tabId, p),
      'translate.showOriginal': (p: { tabId: string }, { windowId }: Ctx) => change(windowId, p.tabId, { status: 'offer', problem: null, progress: 0 }),
      'translate.setRule': (p: { tabId: string; rule: TranslateRule; on: boolean }, { windowId }: Ctx) => {
        if (p.rule === 'never-site') return change(windowId, p.tabId, { neverSite: p.on })
        if (p.rule === 'always-language') {
          const failed = change(windowId, p.tabId, { alwaysLanguage: p.on, ...(p.on ? { neverLanguage: false } : {}) })
          // Asking for it always asks for it here too.
          return failed ?? (p.on && page(windowId, p.tabId)?.translation?.status === 'offer' ? start(windowId, p.tabId, {}) : null)
        }
        return change(windowId, p.tabId, { neverLanguage: p.on, ...(p.on ? { alwaysLanguage: false } : {}) })
      },
      'translate.languages': () => ({ languages: FAKE_LANGUAGES }),
      'translate.openLanguageSettings': () => null,
      'translate.rules': () => structuredClone(rules),
      'translate.removeRule': (p: { rule: TranslateRule; value: string }) => {
        const list = listOf(p.rule)
        const at = list.indexOf(p.value)
        if (at < 0) return { __fakeError: { code: 'not-found' } }
        list.splice(at, 1)
        return null
      }
    }
  }
}
