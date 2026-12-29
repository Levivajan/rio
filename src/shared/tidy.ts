// Tidy Today (the app settings AI tab's ai.tidyTabs): the sidebar's broom puts
// the Today tabs of one site together, the sites with the most tabs first, everything else in its own order. Today
// has no folders in Rio, so the groups have no headings. Pure, so the sidebar and its tests share it.

/** The broom shows when Today holds more than six tabs. */
export const TIDY_MIN_TODAY = 7

export interface TidyTab {
  id: string
  url: string
  splitId?: string | null
}

/** The site a URL belongs to: the host without www, cut to its last two labels (three for "co.uk"-style hosts);
 *  the scheme for anything without a host. */
export function siteKey(url: string): string {
  let u: URL
  try {
    u = new URL(url)
  } catch {
    return 'other:'
  }
  const host = u.hostname.toLowerCase().replace(/^www\./, '').replace(/\.$/, '')
  if (!host) return u.protocol
  if (/^[\d.]+$/.test(host) || host.includes(':')) return host
  const labels = host.split('.')
  const tld = labels.at(-1) ?? ''
  const second = labels.at(-2) ?? ''
  const keep = labels.length >= 3 && tld.length === 2 && second.length <= 3 ? 3 : 2
  return labels.slice(-keep).join('.')
}

/** One group of the Tidy Tabs preview: its topic (a site with the rules, the model's topic in lower case, "" for the
 *  tabs the model left out) and its tabs in tidy order. */
export interface TidyGroup {
  topic: string
  tabIds: string[]
}

/** Today's tabs grouped by site in tidy order (the sites with the most tabs first), or null when they already are in
 *  that order. Tabs of one split stay together under the site of the split's first tab. */
export function tidyGroups(tabs: readonly TidyTab[]): TidyGroup[] | null {
  const splitSite = new Map<string, string>()
  const groups = new Map<string, string[]>()
  for (const t of tabs) {
    let key = siteKey(t.url)
    if (t.splitId) {
      key = splitSite.get(t.splitId) ?? key
      splitSite.set(t.splitId, key)
    }
    const list = groups.get(key)
    if (list) list.push(t.id)
    else groups.set(key, [t.id])
  }
  // Map keeps first-appearance order; the sort is stable, so equal sizes keep it.
  const sorted = [...groups.entries()]
    .map(([topic, tabIds]) => ({ topic, tabIds }))
    .sort((a, b) => (b.tabIds.length > 1 ? b.tabIds.length : 1) - (a.tabIds.length > 1 ? a.tabIds.length : 1))
  const ordered = sorted.flatMap((g) => g.tabIds)
  return ordered.every((id, i) => id === tabs[i]?.id) ? null : sorted
}

/** Today's tabs in tidy order, or null when they already are. */
export function tidyOrder(tabs: readonly TidyTab[]): string[] | null {
  return tidyGroups(tabs)?.flatMap((g) => g.tabIds) ?? null
}

/** The most groups the preview lists; the rest fold into the last line's count. */
export const MAX_PREVIEW_GROUPS = 4

/** A group's heading in the preview: a model topic with its first letter capitalized, a site as it is written,
 *  "Other tabs" for none, cut to 40. */
export function topicLabel(topic: string): string {
  const t = topic.replace(/\s+/g, ' ').trim().slice(0, 40)
  if (!t) return 'Other tabs'
  return t.includes('.') || t.includes(':') ? t : t.charAt(0).toUpperCase() + t.slice(1)
}

/** The preview's groups kept to the tabs still in Today, empty groups dropped. Junk from the browser (a group without a
 *  list, a non-string id) is skipped. */
export function previewGroups(groups: readonly unknown[], today: readonly string[]): TidyGroup[] {
  const live = new Set(today)
  const out: TidyGroup[] = []
  for (const g of groups) {
    if (!g || typeof g !== 'object') continue
    const { topic, tabIds } = g as { topic?: unknown; tabIds?: unknown }
    if (!Array.isArray(tabIds)) continue
    const ids = tabIds.filter((id): id is string => typeof id === 'string' && live.has(id))
    if (ids.length) out.push({ topic: typeof topic === 'string' ? topic : '', tabIds: ids })
  }
  return out
}
