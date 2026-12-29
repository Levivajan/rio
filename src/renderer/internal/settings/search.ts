// The settings window's search: what each tab holds, by the label its row
// shows, with the other words people type for it. SettingsSearch.test.tsx renders every tab and fails when a row here is
// gone or a switch there is missing.
import { SETTINGS_TABS, TAB_LABELS, type SettingsTab } from './tabs'
import { AI_FEATURES, SHIPPED_BETA_FEATURES } from './panes/AiPane'
import { matchesQuery, shortcutRows } from './panes/ShortcutsPane'

export interface SettingsEntry {
  tab: SettingsTab
  /** The row's label (or a heading's), exactly as the tab shows it. */
  label: string
  /** What the result reads when the label says too little on its own. */
  title?: string
  words?: string
}

const ENTRIES: readonly SettingsEntry[] = [
  { tab: 'general', label: 'Automatically update Rio', words: 'updates version download' },
  { tab: 'general', label: 'Warn before quitting', words: 'quit confirm hold ⌘Q close' },
  { tab: 'general', label: 'Open Rio at login', words: 'startup launch start login items boot' },
  { tab: 'general', label: 'Restore windows from the last session', words: 'startup launch reopen relaunch' },
  { tab: 'general', label: 'Start on a new tab', words: 'startup launch home page blank' },
  { tab: 'general', label: 'Previews', words: 'hover link' },
  { tab: 'profiles', label: 'Your Profiles', words: 'add remove rename accounts people users' },
  { tab: 'profiles', label: 'Search engine', words: 'default google duckduckgo bing' },
  { tab: 'profiles', label: 'Manage search', words: 'custom engines site search keywords suggestions' },
  { tab: 'profiles', label: 'Add a search engine', words: 'custom own engine shortcut keyword address remove' },
  { tab: 'profiles', label: 'Archive tabs after', words: 'auto-archive close old tabs today cleanup' },
  { tab: 'profiles', label: 'Download location', words: 'downloads folder save files' },
  { tab: 'profiles', label: 'Your Data and Settings', words: 'privacy passwords cookies history clear payment addresses' },
  { tab: 'profiles', label: 'Privacy and Security', words: 'cookies third-party safe browsing dns permissions' },
  { tab: 'profiles', label: 'Containers', words: 'separate cookies accounts sign in twice sites isolate' },
  { tab: 'profiles', label: 'Passwords', words: 'autofill logins passkeys' },
  { tab: 'profiles', label: 'Credit Cards', words: 'payment autofill' },
  { tab: 'profiles', label: 'Notifications', words: 'sites permissions alerts' },
  { tab: 'profiles', label: 'Clear Browsing Data', words: 'cache cookies history delete' },
  ...AI_FEATURES.map((f): SettingsEntry => ({ tab: 'ai', label: f.title, words: `ai ${f.text}` })),
  { tab: 'ai', label: 'Automatically enable future features', words: 'ai new' },
  ...SHIPPED_BETA_FEATURES.map((f): SettingsEntry => ({ tab: 'ai', label: f.title, words: `beta ${f.text}` })),
  { tab: 'agents', label: 'Let agents use Rio', words: 'ai mcp control automation claude codex cursor' },
  { tab: 'agents', label: 'Let agents ask to search history', words: 'ai mcp privacy' },
  { tab: 'agents', label: 'On this Mac', title: 'Agents on this Mac', words: 'ai mcp add remove rio connect claude codex cursor' },
  { tab: 'agents', label: 'Spaces agents may ask to use', words: 'ai mcp permissions access always allowed' },
  { tab: 'links', label: 'Links from other apps open in a Mini window', words: 'external small' },
  { tab: 'links', label: 'Open a Peek when clicking links with Shift held', words: 'preview popup' },
  { tab: 'links', label: 'Open a Peek when clicking links to other sites', words: 'pinned favorites preview' },
  { tab: 'links', label: 'Short names', words: 'alias keyword command bar address go' },
  { tab: 'shortcuts', label: 'Custom Shortcuts', words: 'keyboard keys hotkeys reset priority websites pinned tabs favorites' },
  { tab: 'icon', label: 'App icon', words: 'dock logo appearance' },
  { tab: 'advanced', label: 'Haptic feedback when reordering tabs', words: 'trackpad vibration drag' },
  { tab: 'advanced', label: 'Haptic feedback when switching spaces', words: 'trackpad vibration swipe' },
  { tab: 'advanced', label: 'Swipe in the sidebar to switch spaces and open the Library', words: 'trackpad gesture two fingers between' },
  { tab: 'advanced', label: 'Move the window by the top of a page', words: 'drag dragging move title bar webpage' },
  { tab: 'advanced', label: 'Move the window by the sidebar’s empty space', words: 'drag dragging move' },
  { tab: 'advanced', label: 'Show full URL when Toolbar is enabled', words: 'address bar link' },
  { tab: 'advanced', label: 'Enable Picture in Picture when you leave a video tab', words: 'pip video float player' },
  { tab: 'advanced', label: 'Enable Site tweaks on websites you visit', words: 'css custom style' },
  { tab: 'advanced', label: 'Appearance', words: 'dark light mode theme system' },
  { tab: 'advanced', label: 'Show websites dark', words: 'dark mode theme pages force night sites keep light' },
  { tab: 'advanced', label: 'Keep loaded tabs in view in closed folders', words: 'sidebar collapsed active open' },
  { tab: 'advanced', label: 'Show site icons on closed folders', words: 'sidebar collapsed favicons' },
  { tab: 'advanced', label: 'Show the player in the sidebar', words: 'media music now playing sound bar hide' },
  { tab: 'advanced', label: 'Player in the space’s color', words: 'media music now playing theme' },
  { tab: 'advanced', label: 'Show recent tabs before you type', words: 'command bar new tab empty' },
  { tab: 'advanced', label: 'Find only tabs of the space you are in', words: 'command bar other spaces search switch' },
  { tab: 'advanced', label: 'Font', title: 'Reader font', words: 'reading mode article text' },
  { tab: 'advanced', label: 'Text size', title: 'Reader text size', words: 'reading mode article font bigger' },
  { tab: 'advanced', label: 'Column width', title: 'Reader column width', words: 'reading mode article' },
  { tab: 'advanced', label: 'Colors', title: 'Reader colors', words: 'reading mode article dark light sepia theme' },
  { tab: 'advanced', label: 'Offer to translate pages in languages you don’t read', words: 'translation language' },
  { tab: 'advanced', label: 'Translate into', words: 'translation language target' },
  { tab: 'advanced', label: 'Languages on this Mac', title: 'Translation languages on this Mac', words: 'translate download' },
  { tab: 'advanced', label: 'Default browser', words: 'macos links open' },
  { tab: 'advanced', label: 'Put unused tabs to sleep', words: 'memory saver ram performance hibernate discard inactive' },
  { tab: 'advanced', label: 'Sites that always stay awake', words: 'memory saver keep active exceptions' },
  { tab: 'advanced', label: 'Block ads and trackers', words: 'adblock content blocker privacy' },
  { tab: 'advanced', label: 'Ads', title: 'Block ads', words: 'adblock easylist content blocker' },
  { tab: 'advanced', label: 'Trackers', title: 'Block trackers', words: 'easyprivacy privacy analytics tracking' },
  { tab: 'advanced', label: 'Hide cookie banners', words: 'consent gdpr popups notice' },
  { tab: 'advanced', label: 'Filter lists', words: 'adblock easylist subscribe subscription url language regional cookie annoyances hosts' },
  { tab: 'advanced', label: 'My filters', words: 'adblock own custom rules block site domain host hide element allow list' },
  { tab: 'advanced', label: 'Site tweaks', words: 'css custom style' },
  { tab: 'advanced', label: 'Watched pages', words: 'notify me of changes page monitor alert notification' },
  { tab: 'advanced', label: 'Import', words: 'chrome bookmarks move switch transfer' },
  { tab: 'advanced', label: 'More Settings…', words: 'chromium languages site permissions performance memory sleep accessibility system proxy' },
  { tab: 'advanced', label: 'Reset Translated-site Prompts', words: 'translate language' },
  { tab: 'advanced', label: 'Export Data', words: 'backup markdown links save sidebar' }
]

export const SETTINGS_ENTRIES = ENTRIES

export interface SettingsResult extends SettingsEntry { title: string; where: string }

export const MAX_RESULTS = 8

/** Rows for a query: every typed word has to be in the label, its other words or its tab. A label that starts with the
 *  query comes first, then labels that hold it, then the rest, each in tab order; then the shortcuts it names. */
export function searchSettings(query: string): SettingsResult[] {
  const q = query.trim().toLowerCase()
  if (!q) return []
  const words = q.split(/\s+/)
  const rank = (e: SettingsEntry): number => {
    const label = (e.title ?? e.label).toLowerCase()
    if (label.startsWith(q)) return 0
    if (label.includes(q)) return 1
    const all = `${label} ${e.label.toLowerCase()} ${e.words?.toLowerCase() ?? ''} ${TAB_LABELS[e.tab].toLowerCase()}`
    return words.every((w) => all.includes(w)) ? 2 : 3
  }
  const settings = ENTRIES.map((e) => ({ e, r: rank(e) }))
    .filter((x) => x.r < 3)
    .sort((a, b) => a.r - b.r || SETTINGS_TABS.indexOf(a.e.tab) - SETTINGS_TABS.indexOf(b.e.tab))
    .map(({ e }): SettingsResult => ({ ...e, title: e.title ?? e.label, where: TAB_LABELS[e.tab] }))
  const shortcuts = shortcutRows()
    .filter((e) => matchesQuery(e, q))
    .map((e): SettingsResult => ({ tab: 'shortcuts', label: e.title, title: e.title, where: TAB_LABELS.shortcuts }))
  return [...settings, ...shortcuts].slice(0, MAX_RESULTS)
}

const ROWS = '.clu-group-row, li, .clu-group, .clu-btn, h2, h3'

/** The element of the pane whose own text is `label`, as the row it sits in; `null` when the tab does not show it. */
export function findRow(pane: Element, label: string): HTMLElement | null {
  const own = (el: Element) => [...el.childNodes].filter((n) => n.nodeType === Node.TEXT_NODE).map((n) => n.textContent).join('').trim()
  for (const el of pane.querySelectorAll('*')) {
    if (own(el) === label || el.getAttribute('aria-label') === label) return el.closest<HTMLElement>(ROWS) ?? (el as HTMLElement)
  }
  return null
}
