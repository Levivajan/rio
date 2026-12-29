// The browsers' names the import and the onboarding show. No zod here, as in import-summary.ts: the frame's first-run
// screen reads them before zod's jitless switch.
import type { ImportBrowser } from './ipc/data'

/**
 * What the import and the onboarding call each browser, so a user with several can tell their profiles apart: plain text,
 * never a logo, and nowhere else in the interface (src/shared/banned-words.test.ts keeps it so).
 */
export const IMPORT_BROWSER_NAMES: Record<ImportBrowser, string> = {
  brave: 'Brave',
  braveBeta: 'Brave Beta',
  braveNightly: 'Brave Nightly',
  edge: 'Microsoft Edge',
  vivaldi: 'Vivaldi',
  opera: 'Opera',
  operaGx: 'Opera GX',
  chromium: 'Chromium',
  dia: 'Dia',
  helium: 'Helium',
  yab: 'Yab',
  ardia: 'Ardia',
  phi: 'Phi',
  crest: 'Crest',
  firefox: 'Firefox',
  zen: 'Zen'
}
/** The browser whose sidebar file the import reads, and the one that comes with macOS; named as the ones above. */
export const IMPORT_SIDEBAR_NAME = 'Arc'
export const IMPORT_SYSTEM_NAME = 'Safari'
