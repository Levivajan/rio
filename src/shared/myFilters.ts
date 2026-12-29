// Settings ▸ Advanced ▸ My filters: the user's own filters, one a line, in
// the syntax of the common filter lists. The settings window compiles them (filters.ts), and the text and what it
// compiled to are one setting, so the browser needs no parser: it reads the rules back as defensively as the built-in
// lists' (clu_blocker_rules.h ReadMyFilters).
import { compileFilters, isCosmeticLine, isHost, parseCosmetic, parseNetwork, type Cosmetic, type DnrRule } from './filters'
import type { Json } from './types'

export const MY_FILTERS_KEY = 'blocking.myFilters'
export const MAX_MY_FILTERS_TEXT = 20_000
/** Under the bridge's 1,000 items an array. */
export const MAX_MY_FILTERS = 900

export type MyFilters = { text: string; rules: DnrRule[]; cosmetic: Cosmetic }

const isDict = (v: unknown): v is Record<string, unknown> => typeof v === 'object' && v !== null && !Array.isArray(v)

/** The stored setting: null for none. */
export function isMyFilters(v: unknown): v is Json {
  if (v === null) return true
  return isDict(v) && typeof v.text === 'string' && v.text.length <= MAX_MY_FILTERS_TEXT && Array.isArray(v.rules) && v.rules.length <= MAX_MY_FILTERS && v.rules.every(isDict) && isDict(v.cosmetic)
}

export const myFiltersText = (v: unknown): string => (isDict(v) && typeof v.text === 'string' ? v.text : '')

/** A line as a filter: a site on its own, or a hosts file's line, blocks that site. Empty for a comment. */
function asFilter(raw: string): string {
  const line = raw.trim()
  if (!line || line.startsWith('!') || line.startsWith('[') || /^#(\s|$)/.test(line)) return ''
  const host = (/^(?:0\.0\.0\.0|127\.0\.0\.1|::1?)\s+(\S+)$/.exec(line)?.[1] ?? line).toLowerCase()
  return host.includes('.') && isHost(host) ? `||${host}^` : line
}

const usable = (line: string) => typeof (isCosmeticLine(line) ? parseCosmetic(line) : parseNetwork(line)) !== 'string'

/** The setting for `text` (null when it holds no filter and no comment), how many lines are filters, and the numbers of
 *  the lines that are none Rio can use. */
export function compileMyFilters(text: string): { value: MyFilters | null; used: number; unused: number[] } {
  const lines = text.split(/\r?\n/).map(asFilter)
  const unused: number[] = []
  const used = lines.filter((line, i) => {
    if (!line) return false
    if (usable(line)) return true
    unused.push(i + 1)
    return false
  })
  if (!text.trim()) return { value: null, used: 0, unused }
  const { rules, cosmetic } = compileFilters([used.join('\n')], { maxRules: MAX_MY_FILTERS, maxGeneric: MAX_MY_FILTERS })
  return { value: { text, rules, cosmetic }, used: used.length, unused }
}
