import { describe, expect, it } from 'vitest'
import { filterListsOf, FILTER_LISTS_KEY, isFilterLists, KNOWN_LISTS, MAX_FILTER_LISTS, readFilterList } from './filterLists'
import { readSetting } from './settings'

const A = { url: 'https://lists.example/a.txt', name: 'A', on: true }

describe('readFilterList', () => {
  it('takes an address, with or without its scheme, and names it', () => {
    expect(readFilterList(' lists.example/dir/a.txt ', [])).toEqual({ url: 'https://lists.example/dir/a.txt', name: 'lists.example, a.txt', on: true })
    expect(readFilterList('https://lists.example', [])).toMatchObject({ name: 'lists.example' })
    expect(readFilterList(KNOWN_LISTS[0]?.url ?? '', [])).toMatchObject({ name: KNOWN_LISTS[0]?.name })
    expect(readFilterList('http://127.0.0.1:8000/a.txt', [])).toMatchObject({ on: true })
  })
  it('says what is wrong', () => {
    expect(readFilterList('two words', [])).toMatch(/^Type the address/)
    expect(readFilterList('file:///etc/hosts', [])).toMatch(/^Type the address/)
    expect(readFilterList('http://lists.example/a.txt', [])).toMatch(/https/)
    expect(readFilterList('https://me:pw@lists.example/a.txt', [])).toMatch(/^Type the address/)
    expect(readFilterList('https://easylist.to/easylist/easylist.txt', [])).toMatch(/already/)
    expect(readFilterList(A.url, [A])).toMatch(/already/)
  })
})

describe('the setting', () => {
  it('holds lists once each, and reads junk as none', () => {
    expect(isFilterLists([A])).toBe(true)
    expect(readSetting(FILTER_LISTS_KEY, undefined)).toEqual([])
    for (const junk of [7, [7], [A, A], [{ ...A, on: 1 }], [{ ...A, name: '' }], [{ ...A, url: 'http://lists.example/a.txt' }], [{ ...A, more: 1 }], Array.from({ length: MAX_FILTER_LISTS + 1 }, (_, i) => ({ ...A, url: `https://lists.example/${i}` }))]) {
      expect(isFilterLists(junk)).toBe(false)
      expect(filterListsOf(junk as never)).toEqual([])
    }
  })
  it('offers known lists that can all be added at once', () => {
    expect(isFilterLists(KNOWN_LISTS.map(({ url, name }) => ({ url, name, on: true })))).toBe(true)
  })
})
