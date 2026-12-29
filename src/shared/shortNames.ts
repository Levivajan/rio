// Short names (Links): a word the user types whole in the command bar to open one
// address, "gh" for https://github.com/. The setting is a list of {name, url}; the browser checks the same shape
// (IsShortNames() in clu_settings_registry.cc). A tab the user named still wins over a short name (rank.ts).
import { classifyInput } from './command/classify'
import type { Json } from './types'

export const SHORT_NAMES_KEY = 'command.shortNames'
export const MAX_SHORT_NAMES = 100
export const MAX_SHORT_NAME = 24
export const MAX_SHORT_NAME_URL = 2048

export type ShortName = { name: string; url: string }

const isName = (v: unknown): v is string => typeof v === 'string' && v.length > 0 && v.length <= MAX_SHORT_NAME && !/[\s\p{Cc}]/u.test(v) && v === v.toLowerCase()
const isUrl = (v: unknown): v is string => {
  if (typeof v !== 'string' || v.length > MAX_SHORT_NAME_URL) return false
  try {
    return ['http:', 'https:'].includes(new URL(v).protocol)
  } catch {
    return false
  }
}

export function isShortNames(v: unknown): v is ShortName[] {
  return (
    Array.isArray(v) &&
    v.length <= MAX_SHORT_NAMES &&
    v.every((e: unknown) => typeof e === 'object' && e !== null && Object.keys(e).length === 2 && isName((e as ShortName).name) && isUrl((e as ShortName).url)) &&
    new Set(v.map((e: ShortName) => e.name)).size === v.length
  )
}

/** The stored list, or none when it is junk. */
export const shortNamesOf = (value: Json | undefined): readonly ShortName[] => (isShortNames(value) ? value : [])

/** What was typed as an entry, or what is wrong with it. */
export function readShortName(name: string, address: string, list: readonly ShortName[]): ShortName | string {
  const short = name.trim().toLowerCase()
  if (!isName(short)) return `Type a short name without spaces, up to ${MAX_SHORT_NAME} characters.`
  // A name the bar reads as an address would never get here.
  if (classifyInput(short).kind === 'url') return 'That name is an address already. Type another one.'
  if (list.some((e) => e.name === short)) return `“${short}” is taken. Remove it first to change its address.`
  const typed = classifyInput(address)
  if (typed.kind !== 'url' || !isUrl(typed.url)) return 'Type an address, such as example.com.'
  return { name: short, url: typed.url }
}

/** The address of the short name `text` is, whole and in any case. */
export function shortNameUrl(list: readonly ShortName[], text: string): string | null {
  const typed = text.toLowerCase()
  return list.find((e) => e.name === typed)?.url ?? null
}
