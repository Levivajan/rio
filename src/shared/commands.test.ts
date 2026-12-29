import { describe, expect, it } from 'vitest'
import { chordKey, chordKeys, commandEntry, commandTable, formatChord, parseChord, routerBindings, type CommandEntry } from './commands'

const BANNED = ['Arc', 'Browser Company', 'Little Arc', 'Boost', 'Boosts', 'Easel', 'Arc Max']
const variants = (e: CommandEntry) => (e.variant === 'both' ? ['main', 'mini'] : [e.variant])

describe('command table', () => {
  it('has unique ids', () => {
    const ids = commandTable.map((e) => e.id)
    expect(new Set(ids).size).toBe(ids.length)
  })
  it('has no duplicate chord per variant (code plus exact modifiers)', () => {
    const seen = new Map<string, string>()
    for (const e of commandTable) {
      const chords = [e.accelerator, ...(e.alt ?? []).map((a) => a.keys)].filter((c): c is string => !!c)
      for (const chord of chords) {
        for (const v of variants(e)) {
          const key = `${v}|${chordKey(parseChord(chord))}`
          expect(seen.get(key), `${chord} in ${v}: ${e.id} vs ${seen.get(key)}`).toBeUndefined()
          seen.set(key, e.id)
        }
      }
    }
  })
  it('gives every router entry a menu item', () => {
    for (const b of routerBindings()) expect(commandTable.find((e) => e.id === b.id)?.menu).toBeTruthy()
  })
  it('contains no banned word in titles (Import from Arc names the browser it imports from)', () => {
    for (const e of commandTable.filter((c) => c.id !== 'settings.importArc')) for (const w of BANNED) expect(new RegExp(`\\b${w}\\b`).test(e.title), `${e.id}: ${e.title}`).toBe(false)
  })
  it.each([
    ['Ctrl+1', 'Ctrl+Shift+1'],
    ['Cmd+]', 'Cmd+Shift+]'],
    ['Cmd+=', 'Ctrl+Shift+=']
  ])('keeps %s and %s apart', (a, b) => {
    expect(chordKey(parseChord(a))).not.toBe(chordKey(parseChord(b)))
  })
  it('parses punctuation by code', () => {
    expect(parseChord('Cmd+Shift+[')).toEqual({ code: 'BracketLeft', meta: true, ctrl: false, shift: true, alt: false })
    expect(parseChord('Cmd+Plus')).toMatchObject({ code: 'Equal', shift: true })
    expect(() => parseChord('Hyper+X')).toThrow()
  })
  it('parses { and } as the shifted brackets and shows them as braces', () => {
    expect(chordKey(parseChord('Cmd+}'))).toBe(chordKey(parseChord('Cmd+Shift+]')))
    expect(chordKey(parseChord('Cmd+{'))).toBe(chordKey(parseChord('Cmd+Shift+[')))
    expect(formatChord('Cmd+}')).toBe('⌘}')
    expect(formatChord('Cmd+Plus')).toBe('⌘+')
    expect(formatChord('Ctrl+Shift+=')).toBe('⌃⇧=')
    expect(formatChord('Cmd+Shift+2')).toBe('⇧⌘2')
  })
  it('names F1 to F12, one keycap each, as Space', () => {
    expect(parseChord('F12')).toEqual({ code: 'F12', meta: false, ctrl: false, shift: false, alt: false })
    expect(formatChord('Cmd+Shift+F5')).toBe('⇧⌘F5')
    expect(chordKeys('Cmd+F5')).toEqual(['⌘', 'F5'])
    expect(chordKeys('Ctrl+Space')).toEqual(['⌃', 'Space'])
    expect(chordKeys('Cmd+Shift+F')).toEqual(['⇧', '⌘', 'F'])
    expect(() => parseChord('F13')).toThrow()
  })
  it("Next Tab, Previous Tab, Zoom In and Open Extensions have their default keys", () => {
    const keys = (id: string) => {
      const e = commandEntry(id)
      return [e?.accelerator, ...(e?.alt ?? []).map((a) => a.keys)].filter((k): k is string => !!k).map(formatChord)
    }
    expect(keys('tabs.next')).toEqual(['⌘}', '⌥⌘↓'])
    expect(keys('tabs.prev')).toEqual(['⌥⌘↑', '⌘{'])
    expect(keys('zoom.in')).toEqual(['⌘+', '⌘='])
    expect(keys('extensions.open')).toEqual(['⌘E'])
  })
  it('Rename Current Item, Toggle Developer Mode on ⌃D, and the split panes by name', () => {
    expect(commandEntry('tabs.renameCurrent')).toMatchObject({ title: 'Rename Current Item', menu: 'Tabs', route: 'menu', palette: true })
    expect(commandEntry('tabs.renameCurrent')?.accelerator).toBeUndefined()
    expect(commandEntry('devMode.toggle')).toMatchObject({ title: 'Toggle Developer Mode', accelerator: 'Ctrl+D', route: 'menu', palette: true })
    for (const n of [1, 2, 3, 4]) expect(commandEntry(`split.focus${n}`)?.aliases).toContain(`Switch to Split View ${n}`)
    expect(commandEntry('split.next')?.aliases).toContain('Switch to next Split View')
    expect(commandEntry('split.prev')?.aliases).toContain('Switch to previous Split View')
    for (const d of ['Left', 'Right', 'Up', 'Down']) expect(commandEntry(`split.focus${d}`)).toMatchObject({ accelerator: `Ctrl+Cmd+${d}`, route: 'menu', menu: 'View' })
  })
})
