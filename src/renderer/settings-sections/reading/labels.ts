// What Reader's choices are called, in its panel and in the settings.
import type { ReaderFont, ReaderTheme, ReaderWidth } from '../../../shared/reading'

export const FONT_LABELS: Record<ReaderFont, string> = { serif: 'Serif', sans: 'Sans', mono: 'Mono' }
export const WIDTH_LABELS: Record<ReaderWidth, string> = { narrow: 'Narrow', medium: 'Medium', wide: 'Wide' }
export const THEME_LABELS: Record<ReaderTheme, string> = { auto: 'Match the Mac', light: 'Light', sepia: 'Sepia', dark: 'Dark' }
