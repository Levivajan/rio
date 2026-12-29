// Reader and page translation: the values the settings, the page scripts and the browser
// share. chromium/clu/browser/reading/clu_reading_rules.cc holds the same lists.

export const READER_FONTS = ['serif', 'sans', 'mono'] as const
export type ReaderFont = (typeof READER_FONTS)[number]
export const READER_WIDTHS = ['narrow', 'medium', 'wide'] as const
export type ReaderWidth = (typeof READER_WIDTHS)[number]
export const READER_THEMES = ['auto', 'light', 'sepia', 'dark'] as const
export type ReaderTheme = (typeof READER_THEMES)[number]
/** Text sizes in CSS px that the smaller and larger buttons step through. */
export const READER_TEXT_SIZES = [14, 16, 18, 20, 22, 25, 28, 32] as const
export const DEFAULT_READER_SIZE = 18

export interface ReaderLook { font: ReaderFont; size: number; width: ReaderWidth; theme: ReaderTheme }
export const DEFAULT_READER_LOOK: ReaderLook = { font: 'serif', size: DEFAULT_READER_SIZE, width: 'medium', theme: 'auto' }

export const READER_KEYS = { font: 'reader.font', size: 'reader.size', width: 'reader.width', theme: 'reader.theme' } as const
export const TRANSLATE_OFFER_KEY = 'translate.offer'
/** '' is automatic: the first of the person's languages the Mac can translate into. */
export const TRANSLATE_TARGET_KEY = 'translate.target'

/** The next size down (-1) or up (1), or the same at either end. */
export function stepReaderSize(size: number, by: -1 | 1): number {
  const at = READER_TEXT_SIZES.findIndex((s) => s >= size)
  const index = at < 0 ? READER_TEXT_SIZES.length - 1 : at
  return READER_TEXT_SIZES[Math.min(READER_TEXT_SIZES.length - 1, Math.max(0, index + by))] ?? DEFAULT_READER_SIZE
}

/** A language tag as macOS names it: 'fr', 'zh-TW'. */
const LANGUAGE_TAG = /^[a-z]{2,3}(-[A-Za-z0-9]{2,8}){0,3}$/
export const isLanguageTag = (v: unknown): v is string => typeof v === 'string' && v.length <= 24 && LANGUAGE_TAG.test(v)

/** A language's name in the interface's language; the tag itself for one Intl has no name for. */
export function languageName(tag: string | null | undefined, locale = 'en'): string {
  if (!tag || !isLanguageTag(tag)) return 'an unknown language'
  try {
    return new Intl.DisplayNames([locale], { type: 'language' }).of(tag) ?? tag
  } catch {
    return tag
  }
}
