// Custom shortcuts: the `shortcuts.custom` setting maps a command id to a
// chord in the table's syntax (`Cmd+Shift+K`) or null (no key). One resolution turns it and the key table into the
// keys each command answers to now; chromium/clu/browser/commands/clu_shortcuts.cc does the same with the same cases.
import { chordKey, commandTable, FUNCTION_KEY, parseChord, type Chord, type CommandEntry, type Variant } from './commands'

export const SHORTCUTS_KEY = 'shortcuts.custom'
/** Who gets a key first: `page` (a page takes a menu key before Rio) or `browser` (Rio runs every key of the table
 *  first); clu_command_routes.cc IsReservedEntry() reads it. */
export const SHORTCUTS_PRIORITY_KEY = 'shortcuts.priority'
export type CustomShortcuts = Record<string, string | null>

const MAX_ENTRIES = 256
const MAX_ID = 64
const MAX_CHORD = 32

/** Keys macOS keeps for itself (quit, hide, minimize, the app switcher, Spotlight, the clipboard, undo). */
export const RESERVED_CHORDS = ['Cmd+Q', 'Cmd+H', 'Cmd+Option+H', 'Cmd+M', 'Cmd+Tab', 'Cmd+Space', 'Cmd+C', 'Cmd+V', 'Cmd+X', 'Cmd+A', 'Cmd+Z', 'Cmd+Shift+Z', 'Cmd+`'] as const
const reserved = new Set<string>(RESERVED_CHORDS.map((c) => chordKey(parseChord(c))))

function tryParse(chord: string): Chord | null {
  try {
    return parseChord(chord)
  } catch {
    return null
  }
}

export function isReservedChord(chord: string): boolean {
  const c = tryParse(chord)
  return !!c && reserved.has(chordKey(c))
}

/** A chord a user may give a command: it parses, has Cmd, Ctrl or Option, and is not one macOS keeps. */
export function isAssignableChord(chord: unknown): chord is string {
  if (typeof chord !== 'string' || chord.length === 0 || chord.length > MAX_CHORD) return false
  const c = tryParse(chord)
  if (!c || (!c.meta && !c.ctrl && !c.alt)) return false
  return !reserved.has(chordKey(c))
}

/** The registry's validator. Unknown command ids pass and are ignored, so a later table change keeps the user's keys. */
export function isCustomShortcuts(value: unknown): value is CustomShortcuts {
  if (typeof value !== 'object' || value === null || Array.isArray(value)) return false
  const entries = Object.entries(value)
  if (entries.length > MAX_ENTRIES) return false
  return entries.every(([id, chord]) => id.length > 0 && id.length <= MAX_ID && (chord === null || isAssignableChord(chord)))
}

const NONE: CustomShortcuts = Object.freeze({})

/** The custom map in a resolved settings dict, or none when it is missing or junk. */
export function customShortcuts(value: unknown): CustomShortcuts {
  return isCustomShortcuts(value) ? value : NONE
}

const meet = (a: Variant, b: Variant) => a === 'both' || b === 'both' || a === b

interface Claim { key: string; variant: Variant }

/** A pinned tab or favorite takes a key too: `tab:<row id>` in the same map. The row keeps it through a rename, a move
 *  and a new URL. It works in windows of the row's profile. */
export const TAB_SHORTCUT_PREFIX = 'tab:'
export const tabShortcutId = (rowId: string): string => TAB_SHORTCUT_PREFIX + rowId
export const isTabShortcutId = (id: string): boolean => id.startsWith(TAB_SHORTCUT_PREFIX) && id.length > TAB_SHORTCUT_PREFIX.length

/** The chords rows answer to, by `tab:` id. A command's custom key keeps its chord, and of two rows on one chord the
 *  first by id does. */
export function tabShortcuts(custom: CustomShortcuts, table: readonly CommandEntry[] = commandTable): Map<string, string> {
  return resolve(custom, table).tabs
}

/**
 * The table with the user's keys in it. A custom entry replaces the command's chord and its alternates (null leaves it
 * none); a command without one keeps its own, minus any chord a custom entry took where both can run (main and both,
 * mini and both); of two custom entries on one chord the first in table order keeps it.
 */
export function effectiveTable(custom: CustomShortcuts, table: readonly CommandEntry[] = commandTable): CommandEntry[] {
  return resolve(custom, table).entries
}

function resolve(custom: CustomShortcuts, table: readonly CommandEntry[]): { entries: CommandEntry[]; tabs: Map<string, string> } {
  const claims: Claim[] = []
  const taken = (key: string, variant: Variant) => claims.some((c) => c.key === key && meet(c.variant, variant))
  const own = new Map<string, string | null>()
  for (const e of table) {
    if (!Object.hasOwn(custom, e.id)) continue
    const chord = custom[e.id]
    if (chord === null || chord === undefined) {
      own.set(e.id, null)
      continue
    }
    if (!isAssignableChord(chord)) continue
    const key = chordKey(parseChord(chord))
    if (taken(key, e.variant)) {
      own.set(e.id, null)
      continue
    }
    claims.push({ key, variant: e.variant })
    own.set(e.id, chord)
  }
  // Rows live in the sidebar, so their keys meet a main window's and never a Mini window's.
  const tabs = new Map<string, string>()
  for (const id of Object.keys(custom).filter(isTabShortcutId).sort()) {
    const chord = custom[id]
    if (!isAssignableChord(chord)) continue
    const key = chordKey(parseChord(chord))
    if (taken(key, 'main')) continue
    claims.push({ key, variant: 'main' })
    tabs.set(id, chord)
  }
  const entries = table.map((e) => {
    if (own.has(e.id)) {
      const chord = own.get(e.id)
      const { accelerator: _a, alt: _alt, ...rest } = e
      return chord ? { ...rest, accelerator: chord } : rest
    }
    const free = (chord: string) => !taken(chordKey(parseChord(chord)), e.variant)
    const { accelerator, alt, ...rest } = e
    const alts = (alt ?? []).filter((a) => free(a.keys))
    return { ...rest, ...(accelerator && free(accelerator) ? { accelerator } : {}), ...(alts.length ? { alt: alts } : {}) }
  })
  return { entries, tabs }
}

const cache = new WeakMap<object, Map<string, CommandEntry>>()

/** The command `id` with the user's keys, for `settings.global['shortcuts.custom']` as state carries it. */
export function effectiveEntry(id: string, customValue: unknown): CommandEntry | undefined {
  const custom = customShortcuts(customValue)
  let byId = cache.get(custom)
  if (!byId) {
    byId = new Map(effectiveTable(custom).map((e) => [e.id, e]))
    cache.set(custom, byId)
  }
  return byId.get(id)
}

/** The command's chords now: its main chord first, then its alternates. */
export function keysOf(entry: CommandEntry | undefined): string[] {
  if (!entry) return []
  return [...(entry.accelerator ? [entry.accelerator] : []), ...(entry.alt ?? []).map((a) => a.keys)]
}

/** The command other than `forId` that answers to `chord` where `forId` could run, if any. */
export function chordOwner(chord: string, forId: string, effective: readonly CommandEntry[]): CommandEntry | undefined {
  const me = effective.find((e) => e.id === forId)
  const c = tryParse(chord)
  if (!me || !c) return undefined
  const key = chordKey(c)
  return effective.find((e) => e.id !== forId && meet(e.variant, me.variant) && keysOf(e).some((k) => chordKey(parseChord(k)) === key))
}

/** Keys that make no character: the same on every layout. */
const NAMED_KEYS: Record<string, string> = {
  ArrowLeft: 'Left', ArrowRight: 'Right', ArrowUp: 'Up', ArrowDown: 'Down', Tab: 'Tab', Backspace: 'Backspace', Enter: 'Enter',
  Escape: 'Escape', Space: 'Space'
}
/** What the punctuation keys make on a US keyboard. */
const US_KEYS: Record<string, string> = {
  BracketLeft: '[', BracketRight: ']', Equal: '=', Minus: '-', Period: '.', Comma: ',', Slash: '/', Semicolon: ';', Quote: "'",
  Backquote: '`', Backslash: '\\'
}
const PUNCTUATION = new Set(Object.values(US_KEYS))

/** A KeyboardEvent's part in a chord. `key` is the typed character. */
export interface KeyLike { code: string; key?: string; keyCode?: number; metaKey: boolean; ctrlKey: boolean; altKey: boolean; shiftKey: boolean }
/** navigator.keyboard's map of the user's layout: a key's `code` to the character it makes without modifiers. */
export type KeyLayout = ReadonlyMap<string, string>

const nameOf = (character: string | undefined): string | undefined =>
  character && /^[a-z0-9]$/i.test(character) ? character.toUpperCase() : character && PUNCTUATION.has(character) ? character : undefined

/** The table's name for a printing key: the character on it in the user's own layout, as the menus match it. `e.code`
 *  names the key's place on a US keyboard, so by itself it reads Cmd+A on AZERTY as Cmd+Q. */
function printedKey(e: KeyLike, layout: KeyLayout | undefined): string | undefined {
  // Option and Shift change the character (å, ?), so what the key makes without them comes first there; a letter and a
  // shifted digit (AZERTY) still name themselves under Shift.
  const typed = e.shiftKey && e.key && PUNCTUATION.has(e.key) ? undefined : nameOf(e.key)
  const plain = nameOf(layout?.get(e.code))
  const us = /^Key([A-Z])$/.exec(e.code)?.[1] ?? /^Digit([0-9])$/.exec(e.code)?.[1] ?? US_KEYS[e.code]
  return e.altKey ? (plain ?? typed ?? us) : (typed ?? plain ?? us)
}

/** `KeyboardEvent.keyCode` of the punctuation keys (Chromium's VKEY_OEM_*). */
const PUNCTUATION_VKEYS: Record<number, string> = { 186: ';', 187: '=', 188: ',', 189: '-', 190: '.', 191: '/', 192: '`', 219: '[', 220: '\\', 221: ']', 222: "'" }

/** The letter or punctuation key by its `keyCode`, the VKEY the browser matches a chord with (KeyboardCodeFromNSEvent),
 *  so a key records as the one it fires on. A digit goes by its place, there and here. Undefined for the rest, and for
 *  Ctrl with a letter where it reports a control key: `printedKey` names those. */
function matchedKey(e: KeyLike): string | undefined {
  const digit = /^Digit([0-9])$/.exec(e.code)?.[1]
  if (digit) return e.keyCode === undefined ? undefined : digit
  const vkey = e.keyCode ?? 0
  return vkey >= 65 && vkey <= 90 ? String.fromCharCode(vkey) : PUNCTUATION_VKEYS[vkey]
}

/** The chord a key press makes, in the table's syntax (Cmd, Ctrl, Option, Shift, then the key), or null for a lone modifier or a key the table cannot name. */
export function chordFromKey(e: KeyLike, layout?: KeyLayout): string | null {
  // The number pad's keys are their own keys, which the table has no names for.
  const key = NAMED_KEYS[e.code] ?? (e.code.startsWith('Numpad') ? undefined : (FUNCTION_KEY.test(e.code) ? e.code : (matchedKey(e) ?? printedKey(e, layout))))
  if (!key) return null
  const mods = [e.metaKey && 'Cmd', e.ctrlKey && 'Ctrl', e.altKey && 'Option', e.shiftKey && 'Shift'].filter(Boolean)
  return [...mods, key].join('+')
}
