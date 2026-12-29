// Dark websites (Settings ▸ Advanced ▸ Dark websites): while Rio looks dark, pages without a dark design of their own
// are drawn dark by Chromium. The sites here keep their own colors. The browser checks the same shape (IsLightSites() in
// clu_settings_registry.cc).
import { siteKey } from './site'

export const DARK_WEBSITES_KEY = 'pages.darkWebsites'
export const LIGHT_SITES_KEY = 'pages.lightSites'
export const MAX_LIGHT_SITES = 200
/** A host name's own limit. */
const MAX_SITE = 253

const isSite = (v: unknown): v is string => typeof v === 'string' && v.length <= MAX_SITE && siteKey(`http://${v}/`) === v

export function isLightSites(v: unknown): v is string[] {
  return Array.isArray(v) && v.length <= MAX_LIGHT_SITES && v.every(isSite) && new Set(v).size === v.length
}

export const lightSitesOf = (v: unknown): readonly string[] => (isLightSites(v) ? v : [])

/** The site a typed address or host names, or null. */
export function readLightSite(text: string): string | null {
  const t = text.trim()
  const web = /^https?:\/\//i.test(t)
  if (!web && t.includes('://')) return null
  const site = siteKey(web ? t : `http://${t}`)
  return isSite(site) ? site : null
}

/** The list with `site` in it or not; null when it is full. */
export function withLightSite(list: readonly string[], site: string, on: boolean): string[] | null {
  if (!on) return list.filter((s) => s !== site)
  if (list.includes(site)) return [...list]
  return list.length >= MAX_LIGHT_SITES ? null : [...list, site].sort()
}
