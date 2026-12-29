import { describe, expect, it } from 'vitest'
import { compileMyFilters, isMyFilters, MAX_MY_FILTERS, MAX_MY_FILTERS_TEXT, myFiltersText, MY_FILTERS_KEY } from './myFilters'
import { readSetting } from './settings'

describe('compileMyFilters', () => {
  it('blocks a site named on its own, by a hosts line or by a filter', () => {
    const c = compileMyFilters('Ads.example.com\n0.0.0.0 spy.example\n||track.example^$third-party')
    expect(c).toMatchObject({ used: 3, unused: [] })
    expect(c.value?.rules.map((r) => [r.action.type, r.condition.requestDomains, r.condition.domainType])).toEqual([
      ['block', ['ads.example.com', 'spy.example'], undefined],
      ['block', ['track.example'], 'thirdParty']
    ])
  })
  it('hides elements, and allows with @@', () => {
    const c = compileMyFilters('news.example##.promo\n###popup\n@@||cdn.example/player.js')
    expect(c.value?.cosmetic.domains).toEqual({ 'news.example': ['.promo'] })
    expect(c.value?.cosmetic.generic).toEqual(['#popup'])
    expect(c.value?.rules[0]?.action.type).toBe('allow')
  })
  it('names the lines it cannot use and skips comments', () => {
    const c = compileMyFilters('! mine\n# a hosts comment\n\n/ads[0-9]+/\na.com##+js(nowebrtc)\n||ok.example^\ntwo words')
    expect(c).toMatchObject({ used: 1, unused: [4, 5, 7] })
  })
  it('is nothing for blank text, and keeps a comment on its own', () => {
    expect(compileMyFilters(' \n ').value).toBeNull()
    expect(compileMyFilters('! later').value).toMatchObject({ text: '! later', rules: [] })
  })
  it('stays within what the bridge and the setting take', () => {
    const c = compileMyFilters(Array.from({ length: 1_000 }, (_, i) => `/p${i}.js`).join('\n'))
    expect(c.value?.rules).toHaveLength(MAX_MY_FILTERS)
    expect(isMyFilters(c.value)).toBe(true)
  })
})

describe('the setting', () => {
  it('reads back what was saved, and nothing for junk', () => {
    const { value } = compileMyFilters('||ads.example^')
    expect(myFiltersText(readSetting(MY_FILTERS_KEY, value))).toBe('||ads.example^')
    for (const junk of [7, 'x', [], { text: 1 }, { text: 'a', rules: [1], cosmetic: {} }, { text: 'a'.repeat(MAX_MY_FILTERS_TEXT + 1), rules: [], cosmetic: {} }]) {
      expect(readSetting(MY_FILTERS_KEY, junk)).toBeNull()
    }
    expect(myFiltersText(null)).toBe('')
  })
})
