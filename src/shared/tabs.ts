// Tabs types shared by main and renderers.
import type { CluState, NodeRef, TabState } from './state'
import { displayHost, tabUrlOrNull } from './url'
export type { NodeRef, TabSection, FolderState } from './state/tabs'
export type DropTarget =
  | { section: 'favorite'; index: number }
  | { section: 'pinned'; spaceId: string; parentId: string | null; index: number; groupId?: string }
  | { section: 'today'; spaceId: string; index: number; groupId?: string }
export const MAX_FAVORITES = 48
/** Folder levels: a root folder is level 1, so a folder at level 8 can hold tabs but no folder. */
export const MAX_FOLDER_DEPTH = 8
export const MAX_FOLDER_NAME = 200
export const DEFAULT_FOLDER_NAME = 'Untitled'
/** Section rules: which sections a node kind may enter. */
export const SECTION_ACCEPTS: Record<DropTarget['section'], readonly ('tab' | 'folder')[]> = {
  favorite: ['tab'],
  pinned: ['tab', 'folder'],
  today: ['tab']
}

/** Why TabStore refused a structural change (IpcError reason), with the toast the UI shows for it. */
export type MoveRejection = 'not-found' | 'bad-target' | 'folder-not-allowed' | 'favorites-full' | 'too-deep' | 'cycle' | 'private'
export const MOVE_REJECTION_TEXT: Record<MoveRejection, string> = {
  'not-found': "That item no longer exists",
  'bad-target': "Can't move there",
  'folder-not-allowed': 'Folders can only go in Pinned',
  'favorites-full': 'Favorites are full',
  'too-deep': 'Folders can nest 8 levels deep',
  cycle: "A folder can't go inside itself",
  private: "Tabs can't move in or out of a private window"
}

const KEYCAP = /^[0-9#*]️?⃣$/u
const PICTOGRAPH = /\p{Extended_Pictographic}|\p{Regional_Indicator}/u

/** True for exactly one emoji grapheme (custom icons on folders and pinned rows, tabs `0201`). */
export function isOneEmoji(value: unknown): value is string {
  if (typeof value !== 'string' || value.length === 0 || value.length > 32) return false
  const graphemes = [...new Intl.Segmenter(undefined, { granularity: 'grapheme' }).segment(value)]
  if (graphemes.length !== 1) return false
  return KEYCAP.test(value) || PICTOGRAPH.test(value)
}

/** Inline error for a custom icon that is not exactly one emoji. */
export const ICON_ERROR = 'Use a single emoji'

/** Control characters become spaces, runs of white space collapse, then trimmed and capped at 200. */
export function cleanName(raw: string): string {
  // eslint-disable-next-line no-control-regex
  return raw.replace(/[\u0000-\u001f\u007f-\u009f\u2028\u2029]/g, ' ').replace(/\s+/g, ' ').trim().slice(0, MAX_FOLDER_NAME)
}

function comparable(url: string): string {
  try {
    const u = new URL(url)
    u.hash = ''
    if (u.pathname.length > 1 && u.pathname.endsWith('/')) u.pathname = u.pathname.slice(0, -1)
    return u.href
  } catch {
    return url
  }
}

const CALENDAR_VIEWS = new Set(['day', 'week', 'month', 'year', 'agenda', 'customday', 'customweek'])

/** Google Calendar rewrites its URL on every view (/r, /r/week/2026/11/11), so its views of one account are
 *  the same pinned page: the account's /u/N segment ("0" for /calendar/r and Calendar's root), else null (as
 *  CalendarAccountView() in clu_tab_rules.cc). */
function calendarAccountView(url: string): string | null {
  try {
    const u = new URL(url)
    if (u.protocol !== 'https:' || u.hostname !== 'calendar.google.com' || u.search) return null
    const parts = u.pathname.split('/').filter(Boolean)
    if (parts.length === 0) return '0'
    if (parts[0] !== 'calendar') return null
    if (parts.length === 1) return '0'
    let account = '0'
    let view = 2
    if (parts[1] === 'u' && parts.length >= 3) {
      account = (parts[2] ?? '').toLowerCase()
      if (parts.length === 3) return account
      if (parts[3] !== 'r') return null
      view = 4
    } else if (parts[1] !== 'r') return null
    if (parts.length === view) return account
    // A view name, then only its date (/week/2026/11/11); settings and the event editor are off the pinned page.
    if (!CALENDAR_VIEWS.has(parts[view] ?? '')) return null
    return parts.slice(view + 1).every((p) => /^\d{1,4}$/.test(p)) ? account : null
  } catch {
    return null
  }
}

/** An anchored tab is off its pinned URL when the current URL differs after dropping the fragment and a trailing
 *  slash. Google Calendar's views of the pinned account are the pinned page. */
export function isOffPinned(url: string, pinnedUrl: string | null): boolean {
  if (pinnedUrl === null) return false
  const view = calendarAccountView(url)
  if (view !== null && view === calendarAccountView(pinnedUrl)) return false
  return comparable(url) !== comparable(pinnedUrl)
}

/** Typed pinned URL: trims the text and adds https:// when it has no scheme; the URL policy still runs in main. */
export function typedPinnedUrl(text: string): string | null {
  const v = text.trim()
  if (!v || /\s/.test(v)) return null
  const candidate = /^[a-z][a-z0-9+.-]*:/i.test(v) && !/^[^:/]+:\d+(\/|$)/.test(v) ? v : `https://${v}`
  return tabUrlOrNull(candidate)
}

// ---- hover card --------------------------------------------------------------------------

export type HoverChip = 'Playing' | 'Muted' | 'Asleep'

/** Chips: Muted wins over Playing, and a tab without a live page is Asleep. */
export function hoverChips(t: { audible: boolean; muted: boolean; lifecycle: string }): HoverChip[] {
  const chips: HoverChip[] = []
  if (t.muted) chips.push('Muted')
  else if (t.audible) chips.push('Playing')
  if (t.lifecycle === 'unloaded' || t.lifecycle === 'hibernated') chips.push('Asleep')
  return chips
}

/** Keeps the start and the end of `text` around one ellipsis so it fits `max` characters (code points, never split). */
export function middleTruncate(text: string, max: number): string {
  const chars = Array.from(text)
  if (chars.length <= max) return text
  if (max <= 1) return '…'
  const keep = max - 1
  const head = Math.ceil(keep / 2)
  return `${chars.slice(0, head).join('')}…${chars.slice(chars.length - (keep - head)).join('')}`
}

/** Host and path of a URL without the scheme (query and fragment dropped); the raw text when it does not parse. */
export function hostAndPath(url: string): string {
  const raw = url.slice(0, 4096)
  try {
    const u = new URL(raw)
    if (u.protocol !== 'http:' && u.protocol !== 'https:') return u.protocol === 'rio:' ? `rio://${u.host}${u.pathname === '/' ? '' : u.pathname}` : raw
    return `${u.host.replace(/^www\./, '')}${u.pathname === '/' ? '' : u.pathname}`
  } catch {
    return raw
  }
}

/** The hover card is a title pill: 28 tall, 11 in, at most `maxPill` wide, hung `offsetX`/`offsetY`
 *  right of and below the pointer. Its view adds `margin` on every side for the shadow. */
export const HOVER_CARD = { pill: 28, padX: 11, maxPill: 320, margin: 8, offsetX: 11, offsetY: 12, locationChars: 44 } as const

export interface HoverCardModel { title: string; titleLines: 1 | 2; location: string; pinned: string | null; chips: HoverChip[]; width: number; height: number; kind: 'title' | 'mail' | 'preview'; unread: number; site: string | null; mailSource?: MailSource; mailItems?: MailItem[]; icon?: boolean; grown?: boolean }

/** Where Gmail's card has its count from: the account's Atom feed (the count and the newest messages), the
 *  tab title's count (the feed unavailable), or neither (an asleep row whose stored title has no count). */
export type MailSource = 'feed' | 'title' | 'unknown'
/** One unread message from the feed: `issued` is ISO 8601, `url` the message on mail.google.com or empty. */
export interface MailItem { author: string; title: string; issued: string; url: string }

/** Gmail's card, 239 wide: 64 tall for one or two lines ("No unread emails, you can exhale!"),
 *  else a 30 tall header over a 44 tall row per message, at most 5, inside 6 of padding.
 *  MailCardHeight() in clu_overlay_rects.cc. It hangs from the tile's lower right corner, 3.5 over it (the
 *  first tile's card at left 65, top 133.5). */
export const MAIL_CARD = { width: 239, short: 64, header: 30, row: 44, pad: 6, maxRows: 5 } as const
export function mailCardHeight(rows: number): number {
  const n = Math.max(0, Math.min(Number.isFinite(rows) ? Math.floor(rows) : 0, MAIL_CARD.maxRows))
  return n === 0 ? MAIL_CARD.short : 2 * MAIL_CARD.pad + MAIL_CARD.header + n * MAIL_CARD.row
}

/** A mail favorite's preview card, 239 x 64 with radius 15, hung from the tile's lower right corner 230 ms after
 *  the hover (235). It shows the unread count the page's title carries. */
export const MAIL_PREVIEW = { width: 239, height: 64, delayMs: 230, overlap: 3.5 } as const

/** Where a preview favorite's card hangs (Gmail's, Calendar's; the hover anchor, before HOVER_CARD's offsets),
 *  From the tile's lower
 *  right corner, 3.5 over it (the first tile's card at left 65, top 133.5). A tile in a later column hangs
 *  it at the first column's place instead, so every card starts inside the sidebar just under its own tile, over the
 *  sidebar, never out over the page. `firstRight` is the grid's first tile's right edge; junk falls back to the tile. */
export function mailCardAnchor(tile: { right: number; bottom: number }, firstRight: number): { x: number; y: number } {
  const right = Number.isFinite(firstRight) && firstRight > 0 ? Math.min(tile.right, firstRight) : tile.right
  return { x: right - MAIL_PREVIEW.overlap - HOVER_CARD.offsetX, y: tile.bottom - MAIL_PREVIEW.overlap - HOVER_CARD.offsetY }
}

/** Whether the page has the mail preview card: Gmail. */
export function isMailPreview(url: string): boolean {
  return previewSite(url) === 'Gmail'
}

/** A favorite or pinned row on one of these sites opens a preview card with a small live view of the site's
 *  compact page (the browser lays it over the card, loaded in the tab's own profile; LivePreviewUrl() in
 *  clu_overlay_rects.cc). Every other site keeps the title card. 240 x 257 (with its hairline),
 *  hung
 *  beside a row, centered on it, 12.5 right. */
export const LIVE_PREVIEW = { width: 240, height: 257, rowGap: 12.5 } as const
const PREVIEW_SITES: Record<string, string> = {
  'mail.google.com': 'Gmail',
  'calendar.google.com': 'Google Calendar'
}

/** The preview site a page belongs to, or null (junk URLs and other sites). */
export function previewSite(url: string): string | null {
  let host: string
  try {
    const u = new URL(url)
    if (u.protocol !== 'https:' && u.protocol !== 'http:') return null
    host = u.hostname.replace(/^www\./, '')
  } catch {
    return null
  }
  return Object.hasOwn(PREVIEW_SITES, host) ? (PREVIEW_SITES[host] ?? null) : null
}

/** A Google account selector as /u/ or authuser= carries it (GmailAccount() in clu_live_feed.cc): an index of 1 or 2
 *  digits, or an email address (its "@" may come escaped), lowercased. Null for anything else. */
function accountSelector(raw: string): string | null {
  if (raw.length === 0 || raw.length > 254 * 3) return null
  if (/^\d{1,2}$/.test(raw)) return raw
  const email = raw.toLowerCase().replaceAll('%40', '@')
  const at = email.indexOf('@')
  if (email.length > 254 || at <= 0 || at !== email.lastIndexOf('@') || at + 1 === email.length) return null
  for (let i = 0; i < email.length; i++) {
    const c = email[i] ?? ''
    if (!(/[a-z0-9.-]/.test(c) || (i < at && (c === '_' || c === '+')) || i === at)) return null
  }
  return email
}

/** The Google account a Google page addresses, as GoogleAccount() in clu_live_feed.cc: the path's /u/ segment, plus
 *  every ?authuser= and ?account_id=, else "0". Null for a Workspace /a/<domain>/ page (/a/, /mail/a/, /calendar/a/),
 *  a selector that cannot be read and selectors that disagree. */
export function googleAccount(url: string): string | null {
  let u: URL
  try {
    u = new URL(url)
  } catch {
    return null
  }
  const path = u.pathname
  const second = path.indexOf('/', 1)
  if (path.startsWith('/a/') || (second !== -1 && path.slice(second).startsWith('/a/'))) return null
  const found: string[] = []
  const at = path.indexOf('/u/')
  if (at !== -1) {
    const rest = path.slice(at + 3)
    const slash = rest.indexOf('/')
    const account = accountSelector(slash === -1 ? rest : rest.slice(0, slash))
    if (account === null) return null
    found.push(account)
  }
  for (const pair of u.search.slice(1).split('&')) {
    for (const key of ['authuser=', 'account_id=']) {
      if (!pair.startsWith(key)) continue
      const account = accountSelector(pair.slice(key.length))
      if (account === null) return null
      found.push(account)
    }
  }
  if (found.some((account) => account !== found[0])) return null
  return found[0] ?? '0'
}

/** The hidden page a Calendar row's card reads today's events from, as LivePreviewUrl() in clu_overlay_rects.cc:
 *  Google Calendar's day view of today on the row's account; the card draws the day itself. Null for
 *  other sites (Meet has no card) and for a row whose account cannot be read. */
export function livePreviewUrl(url: string): string | null {
  const site = previewSite(url)
  if (site !== 'Google Calendar') return null
  const account = googleAccount(url)
  if (account === null) return null
  return `https://calendar.google.com/calendar/u/${account}/r/day`
}

/** The unread count in a page title, as mail and social sites put it ("(3) Inbox"); 0 without one. */
export function unreadCount(title: string): number {
  const m = /(?:^|\s)\((\d{1,6})\+?\)(?=\s|$)/.exec(title.slice(0, 300))
  return m ? Number(m[1]) : 0
}

/** Whether url is the inbox view of a Gmail account: the account's root ("/mail/", "/mail/u/1/", "/a/<domain>/") with
 *  no fragment or "#inbox", and no message, search, label, settings or compose view after it. A view addressed by the
 *  query on the root ("?view=cm", "?message_id=...&view=conv", "?search=...") is not the inbox; other parameters
 *  ("?ogbl", "?tab=rm") are. As IsGmailInbox() in clu_overlay_rects.cc. */
function isGmailInbox(url: string): boolean {
  let u: URL
  try { u = new URL(url.slice(0, 8192)) } catch { return false }
  if ((u.protocol !== 'https:' && u.protocol !== 'http:') || u.hostname !== 'mail.google.com' || (u.hash !== '' && u.hash !== '#inbox')) return false
  if (u.search.slice(1).split('&').some(p => ['view', 'search', 'message_id'].includes(p.split('=')[0] ?? ''))) return false
  const parts = u.pathname.split('/').filter(Boolean)
  return (parts.length === 1 && parts[0] === 'mail') || (parts.length === 3 && parts[0] === 'mail' && parts[1] === 'u') ||
    (parts.length === 2 && parts[0] === 'a') || (parts.length === 3 && parts[0] === 'mail' && parts[1] === 'a')
}

/** The count in Gmail's inbox title in any language while url is a Gmail account's inbox view,
 *  "<label> (N) - <address> - <product>" ("Inbox (3) - me@x.com - Gmail", "Posteingang (1.234) - ...",
 *  "Recibidos (1 234) - me@acme.com - Acme Mail"), 0 for "<label> - <address> - <product>", null for any other title
 *  or view: a message, search, label, settings or compose view says nothing. As GmailTitleUnread() in
 *  clu_overlay_rects.cc. */
export function gmailTitleUnread(url: string, title: string): number | null {
  if (!isGmailInbox(url)) return null
  const t = title.slice(0, 1200)
  const sep = t.indexOf(' - ')
  if (sep <= 0) return null
  const rest = t.slice(sep + 3)
  const product = rest.indexOf(' - ')
  if (product < 0 || product + 3 === rest.length) return null
  const account = rest.slice(0, product)
  const at = account.indexOf('@')
  if (account.length > 254 || at <= 0 || at !== account.lastIndexOf('@') || at + 1 === account.length || /[ \t\n\v\f\r]/.test(account)) return null
  const label = t.slice(0, sep)
  const open = label.indexOf('(')
  if (open < 0) return 0
  if (!label.endsWith(')')) return null
  // "(3)", "(99+)", "(1,234)", "(1.234)", "(1 234)" with a space, a no-break, narrow no-break or thin space, or
  // "(1'234)" with an apostrophe: digits, one group separator between digits, and Gmail's "+" for a capped count.
  let inside = label.slice(open + 1, label.length - 1)
  if (inside.endsWith('+')) inside = inside.slice(0, -1)
  if (!/^\d+(?:[,. '\u00A0\u202F\u2009\u2019]\d+)*$/.test(inside)) return null
  const digits = inside.replace(/\D/g, '')
  return digits.length > 6 ? null : Number(digits)
}

/** What a Gmail row's tile dot and hover card both show: the count (null for no dot and the plain card; the dot is on
 *  above 0), where it comes from ("feed" lists the feed's messages), and whether the feed is read again now. */
export interface GmailShown { unread: number | null; source: 'feed' | 'title' | null; askFeed: boolean }

/** The newer of a Gmail row's two sources decides, as GmailUnreadShown() in clu_overlay_rects.cc: mailUnread, a fresh
 *  feed answer for the row's own account that arrived at mailAt, and titleUnread, a live page's gmailTitleUnread that
 *  last changed at titleAt (both on the browser's clock). The feed decides when it is newer, as new, or agrees with the
 *  title. A newer title that disagrees shows its count and asks the feed again. A title alone shows its count only
 *  above 0, so the card never claims zero on a title alone. */
export function gmailUnread(t: { mailUnread?: number | null; mailAt?: number | null; titleUnread?: number | null; titleAt?: number | null }): GmailShown {
  const feed = t.mailUnread ?? null
  const title = t.titleUnread ?? null
  if (feed !== null && title !== null && (t.titleAt ?? 0) > (t.mailAt ?? 0) && title !== Math.max(feed, 0)) return { unread: Math.max(title, 0), source: 'title', askFeed: true }
  if (feed !== null) return { unread: Math.max(feed, 0), source: 'feed', askFeed: false }
  if (title !== null && title > 0) return { unread: title, source: 'title', askFeed: false }
  return { unread: null, source: null, askFeed: false }
}

/** What the hover card knows and its view's exact size (the overlay view is sized to it). It draws the title only. */
export function hoverCardModel(t: { title: string; titleOverride: string | null; url: string; pinnedUrl: string | null; offPinned: boolean; audible: boolean; muted: boolean; lifecycle: string; mailUnread?: number | null; mailAt?: number | null; titleUnread?: number | null; titleAt?: number | null }): HoverCardModel {
  // eslint-disable-next-line no-control-regex
  const clean = (t.titleOverride || t.title || '').replace(/[\u0000-\u001f\u007f-\u009f]/g, ' ').trim().slice(0, 300)
  const location = middleTruncate(hostAndPath(t.url), HOVER_CARD.locationChars)
  const title = clean || displayHost(t.url) || location || 'Untitled'
  const pinned = t.offPinned && t.pinnedUrl ? middleTruncate(hostAndPath(t.pinnedUrl), HOVER_CARD.locationChars - 8) : null
  const { maxPill, pill, margin } = HOVER_CARD
  const site = previewSite(t.url)
  // As BuildHoverCard: Gmail's card shows the count the row's tile dot shows (gmailUnread), the newer of the feed's
  // answer and the live page's title count; the feed's messages come from the browser. With neither it is the plain
  // card and never claims zero on a title alone.
  if (site === 'Gmail') {
    const shown = gmailUnread(t)
    if (shown.unread !== null && shown.source !== null) {
      return { title, titleLines: 1, location, pinned, chips: [], width: MAIL_CARD.width + 2 * margin, height: MAIL_CARD.short + 2 * margin, kind: 'mail', unread: shown.unread, site, mailSource: shown.source, mailItems: [] }
    }
    return { title, titleLines: 1, location, pinned, chips: hoverChips(t), width: maxPill + 2 * margin, height: pill + 2 * margin, kind: 'title', unread: 0, site: null }
  }
  // As BuildHoverCard: a preview site gets the live preview whether its tab is loaded or asleep (the browser
  // lays the compact page over it): a restored favorite or pinned row is asleep until opened. A page whose account
  // cannot be read has no live page, so it keeps the pill.
  if (site && livePreviewUrl(t.url) !== null) return { title, titleLines: 1, location, pinned, chips: [], width: LIVE_PREVIEW.width + 2 * margin, height: LIVE_PREVIEW.height + 2 * margin, kind: 'preview', unread: 0, site }
  return { title, titleLines: 1, location, pinned, chips: hoverChips(t), width: maxPill + 2 * margin, height: pill + 2 * margin, kind: 'title', unread: 0, site: null }
}

/** The card's view in window coordinates: hung from the pointer (`anchor`'s origin), kept inside the window. */
export function hoverCardRect(content: { width: number; height: number }, anchor: { x: number; y: number }, model: Pick<HoverCardModel, 'width' | 'height'>): { x: number; y: number; width: number; height: number } {
  const clamp = (v: number, max: number) => Math.max(0, Math.min(Number.isFinite(v) ? Math.round(v) : 0, Math.max(0, max)))
  return {
    x: clamp(anchor.x + HOVER_CARD.offsetX - HOVER_CARD.margin, content.width - model.width),
    y: clamp(anchor.y + HOVER_CARD.offsetY - HOVER_CARD.margin, content.height - model.height),
    width: model.width,
    height: model.height
  }
}

// ---- sidebar order ----------------------------------------------------------------------
/**
 * Favorites left to right, then the window's current space's visible pinned rows top to bottom, then Today.
 * Folder rows do not count. A collapsed folder (or a collapsed Pinned section) hides its tabs except the window's
 * active tab, which shows beneath it and counts at that place. A collapsed tab group does the same.
 */
export function sidebarOrder(state: CluState, windowId: string): string[] {
  const w = state.windows[windowId]
  const space = w ? state.spaces[w.activeSpaceId] : undefined
  if (!w || !space) return []
  const active = w.activeTabId
  const loadedToo = state.settings.global[FOLDER_LOADED_TABS_KEY] === true
  const out: string[] = [...(state.favorites[space.profileId] ?? [])]

  /** A row of a collapsed group shows only while it is the active tab. */
  const shows = (id: string): boolean => {
    const group = state.tabs[id]?.groupId
    return id === active || !group || !state.groups[group]?.collapsed
  }

  const contains = (refs: readonly NodeRef[], tabId: string, guard: Set<string>): boolean =>
    refs.some((r) => {
      if (r.kind === 'tab') return r.id === tabId
      if (guard.has(r.id)) return false
      guard.add(r.id)
      return contains(state.folders[r.id]?.children ?? [], tabId, guard)
    })

  const walk = (refs: readonly NodeRef[], guard: Set<string>): void => {
    for (const r of refs) {
      if (r.kind === 'tab') {
        if (shows(r.id)) out.push(r.id)
        continue
      }
      const folder = state.folders[r.id]
      if (!folder || guard.has(r.id)) continue
      guard.add(r.id)
      if (!folder.collapsed) walk(folder.children, guard)
      else out.push(...folderTabs(state.folders, r.id).filter((id) => id === active || (loadedToo && isLoaded(state.tabs[id]))))
    }
  }

  if (!space.pinnedCollapsed) walk(space.pinned, new Set())
  else if (active && contains(space.pinned, active, new Set())) out.push(active)
  out.push(...space.today.filter(shows))
  return out.filter((id) => state.tabs[id] !== undefined)
}

/** Most tabs one multi-select bulk action takes (tabs.bulk). */
export const MAX_BULK = 200

// ---- closed folders --------------------------------------------------------------------------------------------------
/** Advanced ▸ Sidebar: a closed folder lists its loaded tabs. The browser's row keys follow it (RowOrder()). */
export const FOLDER_LOADED_TABS_KEY = 'folders.loadedTabs'
/** Advanced ▸ Sidebar: a closed folder's row shows the icons of its first sites. */
export const FOLDER_SITE_ICONS_KEY = 'folders.siteIcons'
/** Icons a closed folder's row shows at most. */
export const MAX_FOLDER_ICONS = 3

/** The tab has its page in memory; a sleeping one does not. */
export const isLoaded = (tab: Pick<TabState, 'lifecycle'> | undefined): boolean => tab?.lifecycle === 'live' || tab?.lifecycle === 'restoring'

/** Every tab in a folder and its subfolders, depth first. */
export function folderTabs(folders: CluState['folders'], folderId: string): string[] {
  const out: string[] = []
  const seen = new Set<string>()
  const walk = (id: string) => {
    if (seen.has(id)) return
    seen.add(id)
    for (const r of folders[id]?.children ?? []) {
      if (r.kind === 'tab') out.push(r.id)
      else walk(r.id)
    }
  }
  walk(folderId)
  return out
}

/** The different icons of a folder's first tabs, for its closed row. */
export function folderIcons(state: Pick<CluState, 'folders' | 'tabs'>, folderId: string): string[] {
  const icons = new Set<string>()
  for (const id of folderTabs(state.folders, folderId)) {
    const icon = state.tabs[id]?.favicon
    if (icon) icons.add(icon)
    if (icons.size >= MAX_FOLDER_ICONS) break
  }
  return [...icons]
}

// ---- collapsed folder popover ---------------------------------------------------------------------------------------
/**
 * Geometry of the popover a collapsed folder opens beside the sidebar: 4 right of the sidebar, a 43 tall
 * search header (with its hairline), 39 tall rows inset 4, 3 below the last; centered on the folder row and kept 10
 * from the window top and 25.5 from its bottom. 213 wide.
 */
export const FOLDER_PEEK = {
  gap: 4, width: 213, header: 43, row: 39, inset: 4, bottom: 3, marginTop: 10, marginBottom: 25.5, delayMs: 300, closeMs: 250, maxRows: 50,
  /** Room the passive view keeps around the card for its shadow; none toward the sidebar, so the rows stay reachable. */
  shadow: { top: 8, right: 16, bottom: 20 }
} as const

/** The tabs a folder's popover lists: its tabs and its subfolders' tabs, depth first, at most FOLDER_PEEK.maxRows. */
export function folderPeekTabs(state: CluState, folderId: string): string[] {
  const out: string[] = []
  const seen = new Set<string>()
  const walk = (id: string) => {
    if (seen.has(id)) return
    seen.add(id)
    for (const r of state.folders[id]?.children ?? []) {
      if (out.length >= FOLDER_PEEK.maxRows) return
      if (r.kind === 'folder') walk(r.id)
      else if (state.tabs[r.id]) out.push(r.id)
    }
  }
  walk(folderId)
  return out
}

type Box = { x: number; y: number; width: number; height: number }

/** The popover card's rect for a folder row, the sidebar's right edge and the window height (one row when empty). */
export function folderPeekCard(row: { y: number; height: number }, sidebarRight: number, windowHeight: number, rows: number): Box {
  const { gap, width, header, row: rowH, inset, bottom, marginTop, marginBottom } = FOLDER_PEEK
  const room = Math.max(header + inset + rowH + bottom, windowHeight - marginTop - marginBottom)
  const height = Math.min(header + inset + Math.max(1, rows) * rowH + bottom, room)
  const y = Math.min(Math.max(marginTop, row.y + row.height / 2 - height / 2), marginTop + room - height)
  return { x: sidebarRight + gap, y: Math.round(y * 2) / 2, width, height }
}

/** The passive view's rect: the card plus room for its shadow (FOLDER_PEEK.shadow). */
export function folderPeekRect(row: { y: number; height: number }, sidebarRight: number, windowHeight: number, rows: number): Box {
  const card = folderPeekCard(row, sidebarRight, windowHeight, rows)
  const { top, right, bottom } = FOLDER_PEEK.shadow
  return { x: card.x, y: card.y - top, width: card.width + right, height: card.height + top + bottom }
}

/** "Just now", "5 minutes ago", "17 hours ago", "4 days ago", "3 months ago", "2 years ago", as the label of
 *  a row; an empty string for a missing time. A time ahead of `now` reads as now. */
export function timeAgo(ms: number, now: number): string {
  if (!Number.isFinite(ms) || ms <= 0 || !Number.isFinite(now)) return ''
  const s = Math.max(0, now - ms) / 1000
  const steps: [number, string][] = [[60, 'minute'], [3600, 'hour'], [86_400, 'day'], [2_629_800, 'month'], [31_557_600, 'year']]
  if (s < 60) return 'Just now'
  let unit = steps[0] as [number, string]
  for (const step of steps) if (s >= step[0]) unit = step
  const n = Math.floor(s / unit[0])
  return `${n} ${unit[1]}${n === 1 ? '' : 's'} ago`
}
