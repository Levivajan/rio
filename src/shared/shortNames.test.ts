import { describe, expect, it } from 'vitest'
import { readSetting } from './settings'
import { isShortNames, MAX_SHORT_NAMES, readShortName, SHORT_NAMES_KEY, shortNameUrl } from './shortNames'

const gh = { name: 'gh', url: 'https://github.com/' }

describe('short names', () => {
  it('reads what was typed, or says what is wrong', () => {
    expect(readShortName(' GH ', 'github.com', [])).toMatchObject({ name: 'gh', url: expect.stringMatching(/^https?:\/\/github\.com\/?$/) as string })
    expect(readShortName('gh', 'gitlab.com', [gh])).toContain('taken')
    expect(readShortName('two words', 'a.com', [])).toContain('without spaces')
    expect(readShortName('', 'a.com', [])).toContain('Type a short name')
    expect(readShortName('a.com', 'b.com', [])).toContain('an address already')
    for (const bad of ['', 'just words', 'javascript:alert(1)', 'file:///etc/hosts']) expect(readShortName('x', bad, [])).toContain('Type an address')
  })

  it('keeps only a list of plain entries', () => {
    expect(isShortNames([])).toBe(true)
    expect(isShortNames([gh])).toBe(true)
    for (const junk of [null, {}, 'gh', [gh, gh], [{ name: 'GH', url: gh.url }], [{ name: 'gh' }], [{ ...gh, more: 1 }], [{ name: 'x', url: 'javascript:1' }], [{ name: 'a b', url: gh.url }]]) {
      expect(isShortNames(junk)).toBe(false)
      expect(readSetting(SHORT_NAMES_KEY, junk)).toEqual([])
    }
    const many = Array.from({ length: MAX_SHORT_NAMES + 1 }, (_, i) => ({ name: `n${i}`, url: gh.url }))
    expect(isShortNames(many.slice(1))).toBe(true)
    expect(isShortNames(many)).toBe(false)
  })

  it('answers for the whole word only', () => {
    expect(shortNameUrl([gh], 'GH')).toBe(gh.url)
    expect(shortNameUrl([gh], 'ghs')).toBeNull()
    expect(shortNameUrl([gh], 'gh ')).toBeNull()
  })
})
