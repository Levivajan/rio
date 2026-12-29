// Import summaries. No zod here: the frame's first-run screen shows them, and a schema
// built there before zod's jitless switch probes `new Function`, which Trusted Types reports.
import type { ImportResult, ImportSkippedItem, SidebarImportResult, SidebarSkips } from './ipc/data'

const plural = (n: number, one: string, many: string) => `${n.toLocaleString('en-US')} ${n === 1 ? one : many}`

/** Why an import left something out, as the skipped list says it. */
export const SKIP_REASONS: Record<ImportSkippedItem['reason'], string> = {
  address: 'Not a web page',
  limit: 'Over the limit',
  kind: 'Rio has no place for it',
  unreadable: 'Couldn’t be read'
}

export const isSidebarResult = (r: ImportResult | SidebarImportResult): r is SidebarImportResult => 'profiles' in r
export const sidebarSkipped = (s: SidebarSkips) => Object.values(s).reduce((a: number, b: number | undefined) => a + (b ?? 0), 0)

type SiteData = { permissions?: number; addresses?: number; siteStorage?: number }
/** Site permissions and saved addresses, when any came over. */
const siteParts = (r: SiteData) => [
  ...((r.permissions ?? 0) > 0 ? [plural(r.permissions ?? 0, 'site permission', 'site permissions')] : []),
  ...((r.addresses ?? 0) > 0 ? [plural(r.addresses ?? 0, 'address', 'addresses')] : [])
]
/** Staged site storage goes into the profile at the next launch, before its storage opens. */
const siteStorage = (r: SiteData) =>
  (r.siteStorage ?? 0) > 0 ? ` Site storage for ${plural(r.siteStorage ?? 0, 'site', 'sites')} finishes on the next launch of Rio.` : ''

const DENIED = 'Passwords and sign-ins were skipped because keychain access wasn’t allowed.'
const LOCKED = 'The passwords have a primary password, so export them to a CSV file there and import that.'
/** The error that stopped an import, and the denied keychain prompt when there was one. */
const stopped = (error: string, denied: boolean | undefined) =>
  `Import stopped: ${error}${denied ? `${/[.!?]$/.test(error) ? '' : '.'} ${DENIED}` : ''}`

/**
 * "Imported 12 bookmarks, 4 history entries, 3 saved passwords, 20 cookies, 2 site permissions and 1 address (2
 * skipped).", or the error that stopped the import. Passwords, cookies, permissions and addresses show when any came
 * over; a denied keychain prompt (stopped or not), a new default search engine and staged site storage each add a
 * sentence.
 */
export function importSummary(r: ImportResult): string {
  if (r.error) return stopped(r.error, r.secretsDenied)
  const skipped = r.skipped > 0 ? ` (${r.skipped.toLocaleString('en-US')} skipped)` : ''
  const parts = [plural(r.bookmarks, 'bookmark', 'bookmarks'), plural(r.history, 'history entry', 'history entries')]
  if ((r.tabs ?? 0) > 0) parts.push(plural(r.tabs ?? 0, 'open tab', 'open tabs'))
  if ((r.spaces ?? 0) > 0) parts.push(plural(r.spaces ?? 0, 'space', 'spaces'))
  if ((r.spaceTabs ?? 0) > 0) parts.push(plural(r.spaceTabs ?? 0, 'tab in them', 'tabs in them'))
  if ((r.favorites ?? 0) > 0) parts.push(plural(r.favorites ?? 0, 'favorite', 'favorites'))
  if ((r.archivedTabs ?? 0) > 0) parts.push(plural(r.archivedTabs ?? 0, 'archived tab', 'archived tabs'))
  if ((r.passwords ?? 0) > 0) parts.push(plural(r.passwords, 'saved password', 'saved passwords'))
  if ((r.cookies ?? 0) > 0) parts.push(plural(r.cookies, 'cookie', 'cookies'))
  parts.push(...siteParts(r))
  const notes = [
    r.secretsDenied ? DENIED : '',
    r.passwordsLocked ? LOCKED : '',
    r.searchEngine ? `${r.searchEngine} is now the default search engine.` : '',
    siteStorage(r).trim()
  ].filter(Boolean)
  return `Imported ${parts.slice(0, -1).join(', ')} and ${parts[parts.length - 1]}${skipped}${notes.length > 0 ? `. ${notes.join(' ')}` : ''}`
}

/** An import that worked and found nothing: a sidebar file with no space in it. */
export const nothingCame = (r: SidebarImportResult) =>
  r.error === null &&
  !r.secretsDenied &&
  sidebarSkipped(r.skipped) === 0 &&
  [r.profiles, r.spaces, r.pinned, r.today, r.favorites, r.history, r.bookmarks, r.passwords, r.cookies, r.archived, r.tweaks].every((n) => (n ?? 0) === 0)

/** What a second try at only the passwords and sign-ins brought. */
export function secretsSummary(r: SidebarImportResult): string {
  if (r.error) return stopped(r.error, r.secretsDenied)
  if (r.secretsDenied) return DENIED
  return `Imported ${plural(r.passwords, 'saved password', 'saved passwords')} and ${plural(r.cookies, 'cookie', 'cookies')}.${siteStorage(r)}`
}

/**
 * "Imported 2 profiles, 4 spaces, 9 pinned tabs, 3 Today tabs, 2 favorites, 120 history entries, 40 saved passwords and
 * 300 cookies (8 skipped)", or the error that stopped it. Passwords and cookies show when any came over; a denied
 * keychain prompt, stopped or not, adds a sentence saying they were skipped.
 */
export function sidebarSummary(r: SidebarImportResult): string {
  if (r.error) return stopped(r.error, r.secretsDenied)
  if (nothingCame(r)) return 'The other browser’s sidebar file has no spaces or tabs to bring over.'
  const n = sidebarSkipped(r.skipped) + (r.secretsSkipped ?? 0)
  const skipped = n > 0 ? ` (${n.toLocaleString('en-US')} skipped)` : ''
  const parts = [
    plural(r.profiles, 'profile', 'profiles'),
    plural(r.spaces, 'space', 'spaces'),
    plural(r.pinned, 'pinned tab', 'pinned tabs'),
    plural(r.today, 'Today tab', 'Today tabs'),
    plural(r.favorites, 'favorite', 'favorites'),
    plural(r.history, 'history entry', 'history entries')
  ]
  if ((r.archived ?? 0) > 0) parts.push(plural(r.archived ?? 0, 'archived tab', 'archived tabs'))
  if ((r.bookmarks ?? 0) > 0) parts.push(plural(r.bookmarks, 'bookmark', 'bookmarks'))
  if ((r.tweaks ?? 0) > 0) parts.push(plural(r.tweaks ?? 0, 'Site tweak', 'Site tweaks'))
  if (r.passwords > 0) parts.push(plural(r.passwords, 'saved password', 'saved passwords'))
  if (r.cookies > 0) parts.push(plural(r.cookies, 'cookie', 'cookies'))
  parts.push(...siteParts(r))
  const denied = r.secretsDenied ? ` ${DENIED}` : ''
  const engine = r.searchEngine ? ` ${r.searchEngine} is now the default search engine.` : ''
  const ext = r.extensions?.length ?? 0
  const extensions = ext > 0 ? ` ${plural(ext, 'extension', 'extensions')} to reinstall below.` : ''
  return `Imported ${parts.slice(0, -1).join(', ')} and ${parts[parts.length - 1]}${skipped}${denied}${engine}${siteStorage(r)}${extensions}`
}
