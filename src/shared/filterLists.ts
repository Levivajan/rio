// Filter lists the user added (Settings ▸ Advanced ▸ Filter lists): each is an address the browser
// reads, compiles and keeps current (chromium/clu/browser/site/clu_filter_lists.h). The setting holds the addresses; the
// browser checks the same shape (IsFilterLists() in clu_settings_registry.cc). EasyList and EasyPrivacy come with Rio
// and are the Ads and Trackers switches.
import type { Json } from './types'

export const FILTER_LISTS_KEY = 'blocking.lists'
export const MAX_FILTER_LISTS = 40
export const MAX_FILTER_LIST_NAME = 80
export const MAX_FILTER_LIST_URL = 2048

export type FilterListEntry = { url: string; name: string; on: boolean }

/** How the browser gets on with a list. */
export interface FilterListStatus {
  url: string
  state: 'ok' | 'loading' | 'failed'
  /** Lines in use; 0 while the list is off. */
  filters: number
  /** When the copy in use was read, in ms; null for none. */
  updatedAt: number | null
}

export interface KnownList { group: string; name: string; note: string; url: string }

const DOWNLOADS = 'https://easylist-downloads.adblockplus.org'

/** Lists to pick from: well-known ones Rio does not carry. */
export const KNOWN_LISTS: readonly KnownList[] = [
  { group: 'Annoyances', name: 'EasyList Cookie List', note: 'Cookie notices', url: 'https://secure.fanboy.co.nz/fanboy-cookiemonster.txt' },
  { group: 'Annoyances', name: 'Fanboy’s Annoyance List', note: 'Overlays, social buttons and cookie notices', url: `${DOWNLOADS}/fanboy-annoyance.txt` },
  { group: 'Annoyances', name: 'Fanboy’s Social Blocking List', note: 'Social buttons and widgets', url: `${DOWNLOADS}/fanboy-social.txt` },
  { group: 'Hosts', name: 'StevenBlack Unified Hosts', note: 'Ad and tracker domains', url: 'https://raw.githubusercontent.com/StevenBlack/hosts/master/hosts' },
  { group: 'By language', name: 'Liste AR', note: 'Arabic', url: `${DOWNLOADS}/Liste_AR.txt` },
  { group: 'By language', name: 'EasyList China', note: 'Chinese', url: `${DOWNLOADS}/easylistchina.txt` },
  { group: 'By language', name: 'EasyList Dutch', note: 'Dutch', url: `${DOWNLOADS}/easylistdutch.txt` },
  { group: 'By language', name: 'Liste FR', note: 'French', url: `${DOWNLOADS}/liste_fr.txt` },
  { group: 'By language', name: 'EasyList Germany', note: 'German', url: 'https://easylist.to/easylistgermany/easylistgermany.txt' },
  { group: 'By language', name: 'IndianList', note: 'Indian languages', url: `${DOWNLOADS}/indianlist.txt` },
  { group: 'By language', name: 'EasyList Italy', note: 'Italian', url: `${DOWNLOADS}/easylistitaly.txt` },
  { group: 'By language', name: 'Japanese Filters', note: 'Japanese', url: `${DOWNLOADS}/japanese-filters.txt` },
  { group: 'By language', name: 'EasyList Polish', note: 'Polish', url: `${DOWNLOADS}/easylistpolish.txt` },
  { group: 'By language', name: 'EasyList Portuguese', note: 'Portuguese', url: `${DOWNLOADS}/easylistportuguese.txt` },
  { group: 'By language', name: 'EasyList Spanish', note: 'Spanish', url: `${DOWNLOADS}/easylistspanish.txt` },
  { group: 'By language', name: 'Turkish Filters', note: 'Turkish', url: `${DOWNLOADS}/turkish-filters.txt` }
]

/** https, or http on this Mac (a list being written). */
const isListUrl = (v: unknown): v is string => {
  if (typeof v !== 'string' || v.length > MAX_FILTER_LIST_URL) return false
  try {
    const u = new URL(v)
    return !u.username && !u.password && (u.protocol === 'https:' || (u.protocol === 'http:' && (u.hostname === 'localhost' || u.hostname === '127.0.0.1')))
  } catch {
    return false
  }
}

const isEntry = (v: unknown): v is FilterListEntry => {
  if (typeof v !== 'object' || v === null || Object.keys(v).length !== 3) return false
  const e = v as Partial<FilterListEntry>
  return isListUrl(e.url) && typeof e.name === 'string' && e.name.length > 0 && e.name.length <= MAX_FILTER_LIST_NAME && typeof e.on === 'boolean'
}

export function isFilterLists(v: unknown): v is FilterListEntry[] {
  return Array.isArray(v) && v.length <= MAX_FILTER_LISTS && v.every(isEntry) && new Set(v.map((e: FilterListEntry) => e.url)).size === v.length
}

export const filterListsOf = (value: Json | undefined): readonly FilterListEntry[] => (isFilterLists(value) ? value : [])

/** A typed address as an entry named by its file or site, or what is wrong with it. */
export function readFilterList(typed: string, list: readonly FilterListEntry[]): FilterListEntry | string {
  const text = typed.trim()
  let url: URL
  try {
    url = new URL(/^[a-z][a-z0-9+.-]*:\/\//i.test(text) ? text : `https://${text}`)
  } catch {
    return 'Type the address of a list, such as https://example.com/list.txt.'
  }
  if (!isListUrl(url.href)) return url.protocol === 'http:' ? 'Use the list’s https address, so nobody can change it on the way.' : 'Type the address of a list, such as https://example.com/list.txt.'
  if (/^https:\/\/easylist\.to\/easylist\/(easylist|easyprivacy)\.txt$/.test(url.href)) return 'Rio has that list already: it is the Ads or Trackers switch above.'
  if (list.some((e) => e.url === url.href)) return 'That list is here already.'
  const known = KNOWN_LISTS.find((k) => k.url === url.href)
  const file = url.pathname.split('/').at(-1)
  return { url: url.href, name: (known?.name ?? (file ? `${url.hostname}, ${file}` : url.hostname)).slice(0, MAX_FILTER_LIST_NAME), on: true }
}
