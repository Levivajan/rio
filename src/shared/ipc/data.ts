// Contract for the data module. settings.set is seeded.
import { empty, id, int, json, str, url, z } from '../schema'
import type { SpaceTheme } from '../types'
import { defineCommand, out } from './define'

export interface HistoryRow { id: number; urlId: number; url: string; title: string; visitedAt: number; transition: string; favicon: string | null }
/** Google Chrome's release channels on macOS; each keeps its own data folder. */
export const CHROME_CHANNELS = ['stable', 'beta', 'dev', 'canary'] as const
export type ChromeChannel = (typeof CHROME_CHANNELS)[number]
/** The channel's app name. */
export const CHROME_CHANNEL_NAMES: Record<ChromeChannel, string> = {
  stable: 'Google Chrome',
  beta: 'Google Chrome Beta',
  dev: 'Google Chrome Dev',
  canary: 'Google Chrome Canary'
}
/**
 * The browsers `import.run` with source 'browser' reads (chromium/clu/browser/importer/clu_import_sources.cc); src/shared/import-names.ts
 * has what the import calls them.
 */
export const IMPORT_BROWSERS = [
  'brave', 'braveBeta', 'braveNightly', 'edge', 'vivaldi', 'opera', 'operaGx', 'chromium', 'dia', 'helium', 'yab', 'ardia', 'phi', 'crest', 'firefox', 'zen'
] as const
export type ImportBrowser = (typeof IMPORT_BROWSERS)[number]
export interface ImportBrowserFound {
  browser: ImportBrowser
  /** Whether the passwords of any of its profiles can come over directly; else from a CSV file it exports. */
  passwords: boolean
  /** Whether it keeps addresses, site permissions and a search engine the way Rio does. */
  siteData: boolean
  /** `hasSpaces`: the browser keeps spaces of its own for the profile, which `spaces` brings over. */
  profiles: { dir: string; name: string; hasBookmarks: boolean; hasHistory: boolean; hasTabs: boolean; hasPasswords?: boolean; hasSpaces?: boolean }[]
  /** Epoch ms; null when nothing says. */
  lastUsedAt: number | null
}
/** Something an import left out, and why: not a web page, past a cap, a kind Rio has no place for, or unreadable. */
export interface ImportSkippedItem { title: string; reason: 'address' | 'limit' | 'kind' | 'unreadable' }
export interface ImportDetect {
  /**
   * `installed`: the channels LaunchServices finds or whose data folder exists. `profiles`: every channel's profiles
   * that hold data, stable first.
   */
  chrome: {
    installed: ChromeChannel[]
    profiles: { channel: ChromeChannel; dir: string; name: string; hasBookmarks: boolean; hasHistory: boolean }[]
  }
  /** Other browsers with a profile that holds data, the one used last first. */
  sources: ImportBrowserFound[]
  /** macOS's own browser: 'denied' until the user gives Rio Full Disk Access. */
  system: 'none' | 'readable' | 'denied'
  /** Whether a sidebar file from another browser exists; its contents are read only on import or to pick its spaces. */
  /** `previous`: Rio profiles an earlier import made (and "Imported N" ones a broken run left); a new import asks to replace them. */
  arc: { found: boolean; previous: number }
  /** The space of the settings tab that asked, the default import target. */
  currentSpaceId: string | null
  /**
   * Whether Google Chrome's folder, or any other browser's, is on this Mac. All a `quick` look says besides `arc`.
   * `browsers` and `system` (the one that comes with macOS) say which the others are.
   */
  seen?: { chrome: boolean; other: boolean; browsers?: ImportBrowser[]; system?: boolean }
}
/**
 * `error` is set when the import stopped early; what was imported before it stays. `passwords` and `cookies` (the
 * sign-ins) came over with the key from the keychain item "Chrome Safe Storage"; `secretsDenied` when the user didn't
 * allow it, so none did.
 */
export interface ImportResult {
  bookmarks: number
  history: number
  passwords: number
  cookies: number
  secretsDenied: boolean
  /** Site data: sites whose Local Storage or IndexedDB was staged (it goes in at the next launch), site permissions and saved addresses written, and the default search engine when it became Rio's. */
  siteStorage?: number
  permissions?: number
  addresses?: number
  searchEngine?: string | null
  /** Open tabs of the last session, now Today tabs. */
  tabs?: number
  /** The browser's own spaces: how many Rio made, the tabs in them, and the favorites their profile got. */
  spaces?: number
  spaceTabs?: number
  /** Tabs that browser had archived, now in the archives of the spaces. */
  archivedTabs?: number
  favorites?: number
  /** Its passwords are behind a primary password, so they come over only from the CSV file it exports. */
  passwordsLocked?: boolean
  skipped: number
  /** The bookmarks and tabs among `skipped`, at most 200. */
  skippedItems?: ImportSkippedItem[]
  error: string | null
}

/** The app settings window's tabs, in toolbar order. */
export const SETTINGS_TABS = ['general', 'profiles', 'ai', 'agents', 'links', 'shortcuts', 'icon', 'advanced'] as const
export type SettingsTab = (typeof SETTINGS_TABS)[number]
/** The pages of Chromium's own settings the app settings link to (their URLs: clu_browser_pages.cc). */
export const BROWSER_SETTINGS_PAGES = ['root', 'privacy', 'passwords', 'payments', 'notifications', 'siteSettings', 'search', 'downloads', 'performance', 'about'] as const


/** A profile's own settings as they are now (settings.readProfile): state carries them for the window's profile only. `engines`: every engine the profile can search with, as search.engineId values with their names. */
export interface ProfileSettings { archiveAfterHours: number; engineId: string; engines: ProfileEngine[] }
/** `site`: the host it searches on. `own`: the user's own engine, which Settings can remove unless it is the default. */
export interface ProfileEngine { id: string; name: string; site?: string; own?: boolean }

/** A favorite or pinned tab (`spaceId`) of any saved profile, for Settings > Shortcuts. */
export interface ProfileTab { id: string; title: string; url: string; spaceId?: string }

/** `historyFiles`: source profiles whose History file couldn't be read. `archive`: archived tabs left out, or the archive unread. */
export interface SidebarSkips { unsupported: number; missing: number; cycles: number; badUrls: number; overCap: number; duplicates: number; historyFiles: number; archive?: number }
/**
 * The sidebar-file import (`import.run` with source 'arc'): profiles, spaces with pinned and Today tabs, favorites, then
 * each source profile's history, then (when asked) its saved passwords and cookies. A file Rio can't take writes nothing: with `error` set, the counts are 0.
 */
export interface SidebarImportResult {
  profiles: number
  spaces: number
  pinned: number
  today: number
  favorites: number
  /** Tabs the source had archived in the last 90 days, now in the archive. */
  archived?: number
  /** What the other browser changed on sites, now Site tweaks. */
  tweaks?: number
  history: number
  /** Bookmarks from each source profile, as a pinned "Imported bookmarks" folder in its first space. */
  bookmarks: number
  /** The source's default search engine, when it set one and Rio made it the default. */
  searchEngine: string | null
  /** Web Store extensions the source had, for one-click reinstall. */
  extensions: { id: string; name: string }[]
  /** Saved passwords and cookies, decrypted with the other browser's keychain key. */
  passwords: number
  cookies: number
  /** The user denied the keychain prompt (or there was no key): no passwords or cookies came over. */
  secretsDenied: boolean
  /** Site data: sites whose Local Storage or IndexedDB was staged (it goes in at the next launch), site permissions and saved addresses. */
  siteStorage?: number
  permissions?: number
  addresses?: number
  /** Passwords and cookies that didn't decrypt, junk rows and rows past the caps. */
  secretsSkipped: number
  skipped: SidebarSkips
  /** The tabs, notes and bookmarks among the skipped, at most 200. */
  skippedItems?: ImportSkippedItem[]
  /** The Rio space the source's first space became; setup's look step edits it. */
  mainSpaceId?: string | null
  error: string | null
}
/** A space of the sidebar file, before anything is imported. */
export interface ImportSpacePreview {
  key: string
  name: string
  emoji: string | null
  pinned: number
  today: number
  profileKey?: string
  theme?: SpaceTheme | null
  /** The first rows as the sidebar will show them; what is in a closed folder is left out. */
  pinnedRows?: ImportPreviewRow[]
  todayRows?: ImportPreviewRow[]
}
export interface ImportPreviewRow { title: string; folder: boolean; depth: number; icon: string | null }
/** A profile of the sidebar file; `name` is empty when the file has none. */
export interface ImportProfilePreview { key: string; name: string; favorites: string[] }
// The summaries live in a module with no zod, so the frame can show them without building schemas.
export { importSummary, isSidebarResult, sidebarSkipped, sidebarSummary } from '../import-summary'

/** Any folder a browser can make: one path component, no control characters, not starting with a dot. */
const profileFolder = () =>
  z
    .string()
    .min(1)
    .max(255)
    // eslint-disable-next-line no-control-regex
    .regex(/^[^./\x00-\x1f\x7f][^/\x00-\x1f\x7f]*$/)

export const dataIpc = {
  'history.query': defineCommand({
    input: z
      .object({
        text: str(200).optional(),
        cursor: z.object({ visitedAt: int(0, Number.MAX_SAFE_INTEGER), id: int(0, Number.MAX_SAFE_INTEGER) }).strict().optional(),
        limit: int(1, 200).optional()
      })
      .strict(),
    output: out<{ rows: HistoryRow[]; nextCursor: { visitedAt: number; id: number } | null }>(),
    allow: ['internal:history', 'overlay']
  }),
  'history.deleteVisits': defineCommand({ input: z.object({ ids: z.array(int(0, Number.MAX_SAFE_INTEGER)).min(1).max(1000) }).strict(), allow: ['internal:history'] }),
  'history.deleteUrl': defineCommand({ input: z.object({ url: url() }).strict(), allow: ['internal:history'] }),
  'history.open': defineCommand({ input: empty() }),
  /** The app settings window, at one of its tabs; it opens or comes to the front. */
  'settings.open': defineCommand({ input: z.object({ section: z.enum(SETTINGS_TABS).optional() }).strict(), allow: ['ui', 'overlay', 'internal:settings'] }),
  /**
   * Chromium's own settings (rio://settings) or Password Manager at one of its pages, as a row of the window's space.
   * With `profileId` (Settings > Profiles), in a window of that profile; a profile no space uses has none: rejected 'no-space'.
   */
  'settings.openBrowser': defineCommand({ input: z.object({ page: z.enum(BROWSER_SETTINGS_PAGES).optional(), profileId: id().optional() }).strict(), allow: ['ui', 'overlay', 'internal:settings'] }),
  /** Advanced's Reset Translated-site Prompts: every Rio profile's "Never translate this site" list and translate offer counts. */
  'settings.resetTranslatePrompts': defineCommand({ input: empty(), allow: ['internal:settings'] }),
  /** Advanced's Export Data: the sidebar of every space as "Rio Data Export.md" in Downloads, shown in Finder. */
  'settings.exportData': defineCommand({ input: empty(), output: out<{ file: string }>(), allow: ['internal:settings'] }),
  /** The Profiles intro's Learn more.: Rio's page about spaces and profiles on riobrowser.app, as a new row. */
  'settings.openProfilesHelp': defineCommand({ input: empty(), allow: ['internal:settings'] }),
  /** Settings > Profiles: any saved profile's search engine and archive time, loading the profile when it isn't in use. */
  'settings.readProfile': defineCommand({ input: z.object({ profileId: id() }).strict(), output: out<ProfileSettings>(), allow: ['internal:settings'] }),
  /**
   * Settings > Profiles' Add a search engine. `url` is a web address with %s where the words go. Rejected 'engine-url' (no web
   * address, or no %s) or 'engine-cap'. Chromium's keyword for it is its host: the command bar has no keyword mode, so nobody types one.
   */
  'settings.addEngine': defineCommand({
    input: z.object({ profileId: id(), name: str(80), url: str(2048) }).strict(),
    output: out<{ id: string }>(),
    allow: ['internal:settings']
  }),
  /** Removes an engine the user added. Rejected 'engine-in-use' for the profile's default. */
  'settings.removeEngine': defineCommand({ input: z.object({ profileId: id(), engineId: str(64) }).strict(), allow: ['internal:settings'] }),
  /** Settings > Shortcuts: a saved profile's favorites and pinned tabs in sidebar order (at most 1000), loading the profile when it isn't in use. */
  'settings.readProfileTabs': defineCommand({ input: z.object({ profileId: id() }).strict(), output: out<{ tabs: ProfileTab[] }>(), allow: ['internal:settings'] }),
  'settings.set': defineCommand({
    input: z.object({ key: str(64), scope: z.union([z.literal('global'), id()]), value: json() }).strict(),
    allow: ['ui', 'overlay', 'internal:settings']
  }),
  'browsingData.open': defineCommand({ input: z.object({ profileId: id().optional() }).strict(), allow: ['ui', 'overlay', 'internal:history', 'internal:settings'] }),
  'browsingData.clear': defineCommand({
    input: z
      .object({
        profileId: id(),
        range: z.enum(['hour', 'day', 'week', 'month', 'all']),
        types: z.object({ history: z.boolean(), cookies: z.boolean(), cache: z.boolean(), downloads: z.boolean(), permissions: z.boolean(), archive: z.boolean() }).strict()
      })
      .strict(),
    allow: ['overlay']
  }),
  // The first-run screen (the frame) asks too.
  // `quick`: only whether each browser's folder is there. The first-run screen asks so: macOS warns about an app that
  // reads inside another app's folder before anyone asked it to.
  'import.detect': defineCommand({ input: z.object({ quick: z.boolean().optional() }).strict(), output: out<ImportDetect>(), allow: ['ui', 'internal:settings'] }),
  'import.run': defineCommand({
    input: z.union([
      z
        .object({
          source: z.literal('chrome'),
          channel: z.enum(CHROME_CHANNELS),
          // Default, Profile N or a --profile-directory name. The browser also refuses System Profile and Guest Profile.
          profileDir: profileFolder(),
          bookmarks: z.boolean(),
          history: z.boolean(),
          // The last session's open tabs, as Today tabs.
          tabs: z.boolean().optional(),
          // Saved passwords and sign-ins (cookies): macOS asks the user for the keychain item "Chrome Safe Storage".
          passwords: z.boolean(),
          cookies: z.boolean(),
          // Saved addresses into Autofill, and Google Chrome's default search engine as Rio's.
          autofill: z.boolean(),
          searchEngine: z.boolean(),
          targetSpaceId: id()
        })
        .strict(),
      // One checkbox per item; an item left out comes over.
      z
        .object({
          source: z.literal('arc'),
          passwords: z.boolean(),
          cookies: z.boolean(),
          favorites: z.boolean().optional(),
          pinned: z.boolean().optional(),
          today: z.boolean().optional(),
          history: z.boolean().optional(),
          bookmarks: z.boolean().optional(),
          searchEngine: z.boolean().optional(),
          extensions: z.boolean().optional(),
          // What the other browser changes on sites, as Site tweaks.
          tweaks: z.boolean().optional(),
          // Saved addresses into Autofill.
          autofill: z.boolean().optional(),
          // The user said yes to replacing the previous import. Without effect beside `spaces` or `secretProfiles`: what
          // they leave out would be gone for good.
          replace: z.boolean().optional(),
          // Tabs archived in the last 90 days.
          archive: z.boolean().optional(),
          // The spaces to bring (import.preview's keys); left out, all of them.
          spaces: z.array(str(200)).min(1).max(500).optional(),
          // Only the passwords and sign-ins, into the profiles an earlier import made: a second try after a denied
          // keychain prompt. It makes no profile or space, and replaces nothing.
          secretsOnly: z.boolean().optional(),
          // The profiles (import.preview's keys) whose passwords and sign-ins to bring; left out, all of them.
          secretProfiles: z.array(str(200)).max(500).optional()
        })
        .strict(),
      // Another browser's profile, as from Google Chrome.
      z
        .object({
          source: z.literal('browser'),
          browser: z.enum(IMPORT_BROWSERS),
          profileDir: profileFolder(),
          bookmarks: z.boolean(),
          history: z.boolean(),
          tabs: z.boolean(),
          // The browser's own spaces for this profile, as spaces of the target space's profile.
          spaces: z.boolean().optional(),
          passwords: z.boolean(),
          cookies: z.boolean(),
          autofill: z.boolean(),
          searchEngine: z.boolean(),
          targetSpaceId: id()
        })
        .strict(),
      // What a browser exported: the browser process asks for the .html or .zip file (or the folder) in its own open
      // panel, so no path is ever in the payload. Rejected 'cancelled' when the user picks none.
      z.object({ source: z.literal('file'), folder: z.boolean(), targetSpaceId: id() }).strict(),
      // macOS's own browser: bookmarks and history, once Rio has Full Disk Access.
      z.object({ source: z.literal('system'), targetSpaceId: id() }).strict()
    ]),
    output: out<ImportResult | SidebarImportResult>(),
    allow: ['ui', 'internal:settings']
  }),
  /** The sidebar file's spaces, to pick among; nothing is imported. */
  'import.preview': defineCommand({ input: empty(), output: out<{ spaces: ImportSpacePreview[]; profiles?: ImportProfilePreview[]; error: string | null }>(), allow: ['ui', 'internal:settings'] }),
  /** System Settings at Privacy & Security, Full Disk Access. */
  'import.openDiskAccess': defineCommand({ input: empty(), allow: ['ui', 'internal:settings'] }),
  /** Chromium's own password import from a CSV file (chrome://password-manager/settings?import=true) in the window's space. */
  'import.openPasswords': defineCommand({ input: empty(), allow: ['ui', 'internal:settings'] })
} as const
