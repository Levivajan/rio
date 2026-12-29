import { describe, expect, it } from 'vitest'
import { isLightSites, MAX_LIGHT_SITES, readLightSite, withLightSite } from './darkPages'

describe('sites kept light', () => {
  it('reads the site from an address or a host', () => {
    expect(readLightSite(' https://www.News.example/a?b ')).toBe('news.example')
    expect(readLightSite('docs.example')).toBe('docs.example')
    expect(readLightSite('localhost:3000')).toBe('localhost')
    for (const junk of ['', '   ', 'a b', 'http://', 'chrome://settings', `${'a'.repeat(300)}.example`]) expect(readLightSite(junk), junk).toBeNull()
  })

  it('takes only sites, each once, and only so many', () => {
    expect(isLightSites([])).toBe(true)
    expect(isLightSites(['a.example', 'b.example'])).toBe(true)
    for (const junk of [null, {}, 'a.example', [1], ['a.example', 'a.example'], ['www.a.example'], ['A.example'], ['https://a.example'], ['']]) expect(isLightSites(junk), JSON.stringify(junk)).toBe(false)
    const full = Array.from({ length: MAX_LIGHT_SITES }, (_, i) => `s${i}.example`)
    expect(isLightSites(full)).toBe(true)
    expect(isLightSites([...full, 'one-more.example'])).toBe(false)
    expect(withLightSite(full, 'one-more.example', true)).toBeNull()
  })

  it('adds a site in order and drops it', () => {
    expect(withLightSite(['b.example'], 'a.example', true)).toEqual(['a.example', 'b.example'])
    expect(withLightSite(['b.example'], 'b.example', true)).toEqual(['b.example'])
    expect(withLightSite(['a.example', 'b.example'], 'a.example', false)).toEqual(['b.example'])
  })
})
