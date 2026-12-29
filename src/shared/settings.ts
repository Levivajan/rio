// Settings registry (scaffold-owned). Lanes add keys inside their own block.
import { CAPTURE_FRAME_KEY, DEFAULT_CAPTURE_LOOK, isCaptureLook } from './captureFrame'
import { DARK_WEBSITES_KEY, isLightSites, LIGHT_SITES_KEY } from './darkPages'
import { FILTER_LISTS_KEY, isFilterLists } from './filterLists'
import { isMyFilters, MY_FILTERS_KEY } from './myFilters'
import { isShortNames, SHORT_NAMES_KEY } from './shortNames'
import { APP_ICONS, DEFAULT_APP_ICON } from './appIcons'
import { ARCHIVE_NEVER } from './archive'
import { isEngineId } from './search/engines'
import { DEFAULT_READER_LOOK, isLanguageTag, READER_FONTS, READER_KEYS, READER_TEXT_SIZES, READER_THEMES, READER_WIDTHS, TRANSLATE_OFFER_KEY, TRANSLATE_TARGET_KEY } from './reading'
import { isCustomShortcuts } from './shortcuts'
import type { Json } from './types'

export type SettingScope = 'global' | 'profile'
export interface SettingDef<T extends Json = Json> {
  key: string
  scope: SettingScope
  default: T
  /** Returns true when the stored value is valid; invalid values read as the default. */
  validate: (value: unknown) => value is T
  /** A beta feature held back from this release until it is polished: Settings shows
   *  no row for it and the key reads its default (off) whatever is stored. The browser's registry holds the same mark. */
  held?: true
}

const oneOf =
  <T extends string | number>(...values: T[]) =>
  (v: unknown): v is T =>
    (values as unknown[]).includes(v)
const isBool = (v: unknown): v is boolean => typeof v === 'boolean'
const intIn =
  (min: number, max: number) =>
  (v: unknown): v is number =>
    typeof v === 'number' && Number.isInteger(v) && v >= min && v <= max

/** One of the five engines Rio names, or another engine of the profile by its id in Chromium's list (a lowercase UUID). */
const isEngineSetting = (v: unknown): v is string =>
  isEngineId(v) || (typeof v === 'string' && /^[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}$/.test(v))

export const settingsRegistry: readonly SettingDef[] = [
  // #region clu:theme (edit only inside this block)
  { key: 'appearance.mode', scope: 'global', default: 'auto', validate: oneOf('auto', 'light', 'dark') },
  {
    key: 'onboarding.completedAt',
    scope: 'global',
    default: null,
    // Junk counts as completed, so any stored JSON value (objects and arrays too) is kept as-is.
    validate: (v: unknown): v is Json => v !== undefined
  },
  // #endregion clu:theme
  // #region clu:settings (edit only inside this block)
  // The app settings window: New features (beta), the Links tab, custom shortcuts.
  { key: 'ai.tidyTabs', scope: 'global', default: true, validate: isBool },
  { key: 'ai.instantLinks', scope: 'global', default: true, validate: isBool },
  { key: 'ai.hoverPreviews', scope: 'global', default: true, validate: isBool },
  { key: 'ai.tidyTitles', scope: 'global', default: true, validate: isBool },
  { key: 'ai.tidyDownloads', scope: 'global', default: true, validate: isBool },
  { key: 'ai.askRow', scope: 'global', default: true, validate: isBool },
  // AI features, Automatically enable future features: a feature added later starts on only while this is on.
  { key: 'ai.autoEnable', scope: 'global', default: true, validate: isBool },
  { key: 'ai.askAssistant', scope: 'global', default: 'chatgpt', validate: oneOf('chatgpt', 'claude', 'grok') },
  // New features (beta), the Beta group: each feature's own switch, off by default.
  { key: 'beta.agentControl', scope: 'global', default: false, validate: isBool },
  // Agents may ask to search the browsing history.
  { key: 'beta.agentHistory', scope: 'global', default: false, validate: isBool },
  { key: 'beta.notchCommandBar', scope: 'global', default: false, validate: isBool },
  { key: 'beta.notchNowPlaying', scope: 'global', default: false, validate: isBool, held: true },
  { key: 'beta.spotlight', scope: 'global', default: false, validate: isBool, held: true },
  { key: 'beta.focusFilters', scope: 'global', default: false, validate: isBool, held: true },
  { key: 'beta.menuBarExtra', scope: 'global', default: false, validate: isBool },
  { key: 'beta.shortcuts', scope: 'global', default: false, validate: isBool },
  { key: 'beta.skills', scope: 'global', default: false, validate: isBool, held: true },
  { key: 'beta.shareToRio', scope: 'global', default: false, validate: isBool },
  { key: 'beta.peekReader', scope: 'global', default: false, validate: isBool },
  { key: 'beta.librarySearch', scope: 'global', default: false, validate: isBool },
  { key: 'beta.spacePrivacy', scope: 'global', default: false, validate: isBool, held: true },
  { key: 'beta.askOnPage', scope: 'global', default: false, validate: isBool, held: true },
  // Tidy Tabs' preview card (Cancel and Tidy before anything moves). Held, so it has no row and the broom tidies at once.
  { key: 'beta.tidyPreview', scope: 'global', default: false, validate: isBool, held: true },
  { key: 'links.miniFromOtherApps', scope: 'global', default: true, validate: isBool },
  // General, Automatically update Rio: the updater's hourly checks and silent downloads, on by default.
  { key: 'general.autoUpdate', scope: 'global', default: true, validate: isBool },
  // Advanced, Enable Site tweaks on websites you visit: off, no page shows a saved tweak, on by default.
  { key: 'tweaks.enabled', scope: 'global', default: true, validate: isBool },
  // Advanced, Memory: minutes in the background after which a page sleeps; 0 is never, and
  // turns Chromium's Memory Saver off with it.
  { key: 'memory.sleepAfterMinutes', scope: 'global', default: 30, validate: oneOf(30, 60, 120, 240, 0) },
  // Advanced, Ads and trackers: the blocker on every site, its two lists, and the consent tools' cookie banners.
  { key: 'blocking.enabled', scope: 'global', default: true, validate: isBool },
  { key: 'blocking.ads', scope: 'global', default: true, validate: isBool },
  { key: 'blocking.trackers', scope: 'global', default: true, validate: isBool },
  { key: 'blocking.cookieBanners', scope: 'global', default: false, validate: isBool },
  // Advanced, Ads and trackers, My filters: the user's own, with what they compiled to (myFilters.ts).
  { key: MY_FILTERS_KEY, scope: 'global', default: null, validate: isMyFilters },
  // Filter lists: the ones the user added (filterLists.ts).
  { key: FILTER_LISTS_KEY, scope: 'global', default: [], validate: isFilterLists },
  // Advanced, Show full URL when Toolbar is enabled: the toolbar's pill shows the whole URL, not the host; off by default.
  { key: 'toolbar.fullUrl', scope: 'global', default: false, validate: isBool },
  // File ▸ Capture with Background: what the page sits on, as last chosen in its dialog.
  { key: CAPTURE_FRAME_KEY, scope: 'global', default: DEFAULT_CAPTURE_LOOK, validate: isCaptureLook },
  // Extensions menu, Toolbar Icons: how the pinned extensions' icons draw in the URL field.
  { key: 'extensions.iconStyle', scope: 'global', default: 'color', validate: oneOf('color', 'gray', 'letter') },
  // Advanced, Haptic feedback when reordering tabs: a sidebar drop that moves tabs ticks the trackpad, on by default.
  { key: 'tabs.reorderHaptic', scope: 'global', default: true, validate: isBool },
  // Advanced, Swipe in the sidebar to switch spaces and open the Library: off, a sideways swipe there does nothing.
  { key: 'spaces.swipe', scope: 'global', default: true, validate: isBool },
  // Advanced, Haptic feedback when switching spaces: a swipe that sets off toward a space ticks the trackpad.
  { key: 'spaces.switchHaptic', scope: 'global', default: true, validate: isBool },
  // Advanced, Move the window by the top of a page: a drag there with the ordinary arrow moves the window.
  { key: 'window.dragByPageTop', scope: 'global', default: true, validate: isBool },
  // Advanced, Move the window by the sidebar's empty space: the space under the tabs and the bottom bar's gaps.
  { key: 'window.dragBySidebar', scope: 'global', default: true, validate: isBool },
  // Advanced, Dark websites (darkPages.ts): off by default; and the sites that keep their own colors.
  { key: DARK_WEBSITES_KEY, scope: 'global', default: false, validate: isBool },
  { key: LIGHT_SITES_KEY, scope: 'global', default: [], validate: isLightSites },
  // Advanced, Sidebar: a closed folder lists its loaded tabs, or shows its first sites' icons; both off by default.
  { key: 'folders.loadedTabs', scope: 'global', default: false, validate: isBool },
  { key: 'folders.siteIcons', scope: 'global', default: false, validate: isBool },
  // Advanced, Sidebar: the now-playing bar, on by default, and its background in the space's color.
  { key: 'player.sidebar', scope: 'global', default: true, validate: isBool },
  { key: 'player.spaceColor', scope: 'global', default: false, validate: isBool },
  // Advanced, Command bar: Recent tabs before anything is typed, on by default; and tabs of other spaces left out.
  { key: 'commandBar.recentTabs', scope: 'global', default: true, validate: isBool },
  { key: 'commandBar.thisSpaceOnly', scope: 'global', default: false, validate: isBool },
  // General, Warn before quitting: ⌘Q asks to be held, on by default.
  { key: 'general.warnBeforeQuit', scope: 'global', default: true, validate: isBool },
  // General, When Rio opens: the windows of the last quit come back, on by default.
  { key: 'general.restoreWindows', scope: 'global', default: true, validate: isBool },
  // General, When Rio opens: the command bar opens for a new tab over the tab used last, off by default.
  { key: 'general.startOnNewTab', scope: 'global', default: false, validate: isBool },
  // General, Picture in picture when leaving a tab: a playing video pops out when its tab stops showing, on by default.
  { key: 'general.autoPictureInPicture', scope: 'global', default: true, validate: isBool },
  { key: 'links.peekOnShiftClick', scope: 'global', default: true, validate: isBool },
  { key: 'links.peekOtherSites', scope: 'global', default: true, validate: isBool },
  { key: 'shortcuts.custom', scope: 'global', default: {}, validate: isCustomShortcuts },
  // Shortcuts, the "…" beside Reset All Shortcuts: a page gets a menu key first, or Rio takes every key of the table first.
  { key: 'shortcuts.priority', scope: 'global', default: 'page', validate: oneOf('page', 'browser') },
  // #endregion clu:settings
  // #region clu:shell (edit only inside this block)
  { key: 'shell.lastSidebarWidth', scope: 'global', default: 214, validate: intIn(164, 500) },
  // #endregion clu:shell
  // #region clu:archive (edit only inside this block)
  { key: 'tabs.archiveAfterHours', scope: 'profile', default: 12, validate: oneOf(12, 24, 168, 720, ARCHIVE_NEVER) },
  // #endregion clu:archive
  // #region clu:command (edit only inside this block)
  { key: 'search.engineId', scope: 'profile', default: 'google', validate: isEngineSetting },
  // Links, Short names: a word typed whole in the command bar opens its address.
  { key: SHORT_NAMES_KEY, scope: 'global', default: [], validate: isShortNames },
  // #endregion clu:command
  // #region clu:icons (edit only inside this block)
  { key: 'appearance.appIcon', scope: 'global', default: DEFAULT_APP_ICON, validate: oneOf(...APP_ICONS.map((i) => i.id)) },
  // #endregion clu:icons
  // #region clu:reading (edit only inside this block)
  // Reader's look, one for the whole app, and page translation.
  { key: READER_KEYS.font, scope: 'global', default: DEFAULT_READER_LOOK.font, validate: oneOf(...READER_FONTS) },
  { key: READER_KEYS.size, scope: 'global', default: DEFAULT_READER_LOOK.size, validate: oneOf(...READER_TEXT_SIZES) },
  { key: READER_KEYS.width, scope: 'global', default: DEFAULT_READER_LOOK.width, validate: oneOf(...READER_WIDTHS) },
  { key: READER_KEYS.theme, scope: 'global', default: DEFAULT_READER_LOOK.theme, validate: oneOf(...READER_THEMES) },
  // Offer to translate pages in languages the person doesn't read, on by default; the language to translate into, '' for
  // the first of their languages the Mac can translate into.
  { key: TRANSLATE_OFFER_KEY, scope: 'global', default: true, validate: isBool },
  { key: TRANSLATE_TARGET_KEY, scope: 'global', default: '', validate: (v: unknown): v is string => v === '' || isLanguageTag(v) }
  // #endregion clu:reading
]

const defs = new Map(settingsRegistry.map((d) => [d.key, d]))
export function settingDef(key: string): SettingDef | undefined {
  return defs.get(key)
}

/** The stored value when it is valid for the key, else the default; a held key always reads its default. Unknown keys
 *  give undefined. */
export function readSetting(key: string, stored: unknown): Json | undefined {
  const def = defs.get(key)
  if (!def) return undefined
  return stored !== undefined && !def.held && def.validate(stored) ? (stored as Json) : def.default
}
