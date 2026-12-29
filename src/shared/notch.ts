// The notch's command bar chord (chromium/clu/browser/notch/clu_notch_rules.h, beta.notchCommandBar): a global hot
// key stored under shortcuts.custom like a command's, so the Shortcuts pane records, checks and resets it.
import { chordKey, parseChord } from './commands'
import type { CommandEntry } from './commands/define'
import { effectiveTable, isAssignableChord, keysOf, type CustomShortcuts } from './shortcuts'

export const NOTCH_COMMAND_BAR_ID = 'notch.commandBar'
export const NOTCH_COMMAND_BAR_SWITCH = 'beta.notchCommandBar'
/** No command of the table uses it. The spec's Cmd+Option+N is New Mini Window (mini.new) here and Finder's New Smart Folder. */
export const NOTCH_COMMAND_BAR_CHORD = 'Cmd+Shift+Option+N'

/** The notch chord as a Shortcuts pane row: shipped with its default chord, answering from any app. */
export const notchCommandBarEntry: CommandEntry = {
  id: NOTCH_COMMAND_BAR_ID,
  title: 'Command Bar from the Notch',
  accelerator: NOTCH_COMMAND_BAR_CHORD,
  menu: 'Window',
  variant: 'both',
  route: 'router',
  palette: false
}

/** The row with the chord it answers to now: the custom chord, none for null, else the default. */
export function effectiveNotchEntry(custom: CustomShortcuts): CommandEntry {
  const value = custom[NOTCH_COMMAND_BAR_ID]
  if (value === null) return { ...notchCommandBarEntry, accelerator: undefined }
  return typeof value === 'string' ? { ...notchCommandBarEntry, accelerator: value } : notchCommandBarEntry
}

/**
 * The chord the browser registers (NotchCommandBarChord, clu_notch_rules.cc): the custom chord when it is assignable,
 * none for null, else the default; none when a command answers to it, since a global hot key would take it from Rio.
 */
export function notchCommandBarChord(custom: CustomShortcuts): string | undefined {
  const value = custom[NOTCH_COMMAND_BAR_ID]
  if (value === null) return undefined
  const chord = isAssignableChord(value) ? value : NOTCH_COMMAND_BAR_CHORD
  const key = chordKey(parseChord(chord))
  const taken = effectiveTable(custom).some((e) => keysOf(e).some((k) => chordKey(parseChord(k)) === key))
  return taken ? undefined : chord
}

const MODIFIER_WORDS: [string, string][] = [['Cmd', 'Command'], ['Ctrl', 'Control'], ['Shift', 'Shift'], ['Option', 'Option'], ['Alt', 'Option']]
const KEY_WORDS: Record<string, string> = {
  Left: 'Left Arrow', Right: 'Right Arrow', Up: 'Up Arrow', Down: 'Down Arrow', Enter: 'Return', Esc: 'Escape', Backspace: 'Delete', Plus: 'Plus'
}

/** The beta switch's line, naming the chord the browser registers now (`Cmd+Shift+Option+N`: Command, Shift, Option and N). */
export function notchCommandBarHint(custom: CustomShortcuts): string {
  const chord = notchCommandBarChord(custom)
  if (!chord) return 'Give it a key in Shortcuts, then press it in any app to open the command bar from the top of the screen.'
  const parts = chord.split('+')
  const key = parts.pop() || '+'
  const words = [...new Set(MODIFIER_WORDS.filter(([m]) => parts.includes(m)).map(([, w]) => w))]
  words.push(KEY_WORDS[key] ?? key)
  return `Press ${words.slice(0, -1).join(', ')} and ${words.at(-1)} in any app to open the command bar from the top of the screen.`
}
