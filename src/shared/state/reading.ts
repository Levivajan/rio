// State fields of Reader and page translation, published by CluReadingPage.
import type { CluState } from '../state'

/** `available`: the page reads as an article, so the button shows; Reader can be asked for on any web page. */
export interface ReaderState { available: boolean; on: boolean }

export type TranslationStatus = 'none' | 'offer' | 'translating' | 'translated'
/** Why the page can't be translated: this Mac's macOS has no translation for apps, the languages are not on the Mac
 * yet, Apple has no such pair, the page has no text, or the translation stopped. */
export type TranslationProblem = 'old-macos' | 'not-installed' | 'unsupported' | 'no-text' | 'failed'

export interface TranslationState {
  /** The page's language, null when Rio can't tell. */
  source: string | null
  /** The language it would be, or is, translated into. */
  target: string
  status: TranslationStatus
  problem: TranslationProblem | null
  /** 0 to 1 while translating. */
  progress: number
  alwaysLanguage: boolean
  neverLanguage: boolean
  neverSite: boolean
}

/** `translation` is null on a page with nothing to translate (Rio's own pages, PDFs). */
export interface ReadingTabFields { reader: ReaderState; translation: TranslationState | null }
export const defaultReadingTab = (): ReadingTabFields => ({ reader: { available: false, on: false }, translation: null })

const NOT_READING: ReaderState = { available: false, on: false }

/** The id of the page Reader and Translate act on: a main window's active tab, or a Mini window's page. */
export function readingPageId(s: CluState, windowId: string): string | null {
  const w = s.windows[windowId]
  return w?.mini?.tabId ?? w?.activeTabId ?? null
}

/** That page's Reader; the same object for the same state, as useCluState needs. */
export function readerOf(s: CluState, windowId: string): ReaderState {
  const w = s.windows[windowId]
  if (w?.mini) return w.miniPage?.reader ?? NOT_READING
  return (w?.activeTabId ? s.tabs[w.activeTabId]?.reader : undefined) ?? NOT_READING
}

/** That page's translation, null when there is nothing to translate. */
export function translationOf(s: CluState, windowId: string): TranslationState | null {
  const w = s.windows[windowId]
  if (w?.mini) return w.miniPage?.translation ?? null
  return (w?.activeTabId ? s.tabs[w.activeTabId]?.translation : undefined) ?? null
}
