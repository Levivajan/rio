// The notch chord as the browser registers it (NotchCommandBarChord, clu_notch_rules.cc) and the beta switch's line,
// which names that chord.
import { describe, expect, it } from 'vitest'
import { commandEntry } from './commands'
import { NOTCH_COMMAND_BAR_CHORD, notchCommandBarChord, notchCommandBarHint } from './notch'

describe('notchCommandBarChord', () => {
  it('defaults to Cmd+Shift+Option+N, since Cmd+Option+N is New Mini Window', () => {
    expect(commandEntry('mini.new')?.accelerator).toBe('Cmd+Option+N')
    expect(NOTCH_COMMAND_BAR_CHORD).toBe('Cmd+Shift+Option+N')
    expect(notchCommandBarChord({})).toBe('Cmd+Shift+Option+N')
  })
  it('takes a custom chord, none for null, and the default for junk', () => {
    expect(notchCommandBarChord({ 'notch.commandBar': 'Ctrl+Option+K' })).toBe('Ctrl+Option+K')
    expect(notchCommandBarChord({ 'notch.commandBar': null })).toBeUndefined()
    expect(notchCommandBarChord({ 'notch.commandBar': 'Hyper+N' })).toBe('Cmd+Shift+Option+N')
    expect(notchCommandBarChord({ 'notch.commandBar': 'Cmd+Q' })).toBe('Cmd+Shift+Option+N')
  })
  it('registers nothing for a chord a command answers to, default keys or custom', () => {
    expect(notchCommandBarChord({ 'notch.commandBar': 'Cmd+Option+N' })).toBeUndefined()
    expect(notchCommandBarChord({ 'mini.new': 'Cmd+Shift+Option+N' })).toBeUndefined()
    // Mini window moved off Cmd+Option+N: the notch may have it.
    expect(notchCommandBarChord({ 'mini.new': 'Ctrl+Option+M', 'notch.commandBar': 'Cmd+Option+N' })).toBe('Cmd+Option+N')
  })
})

describe('notchCommandBarHint', () => {
  it('names the default chord', () => {
    expect(notchCommandBarHint({})).toBe('Press Command, Shift, Option and N in any app to open the command bar from the top of the screen.')
  })
  it('follows a custom chord, in words', () => {
    expect(notchCommandBarHint({ 'notch.commandBar': 'Ctrl+Option+K' })).toMatch(/^Press Control, Option and K in any app/)
    expect(notchCommandBarHint({ 'notch.commandBar': 'Cmd+Option+Space' })).toMatch(/^Press Command, Option and Space in any app/)
    expect(notchCommandBarHint({ 'notch.commandBar': 'Ctrl+Up' })).toMatch(/^Press Control and Up Arrow in any app/)
  })
  it('names no key when none is registered', () => {
    for (const custom of [{ 'notch.commandBar': null }, { 'notch.commandBar': 'Cmd+Option+N' }]) {
      expect(notchCommandBarHint(custom)).toBe('Give it a key in Shortcuts, then press it in any app to open the command bar from the top of the screen.')
    }
  })
})
