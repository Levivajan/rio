import { describe, expect, it } from 'vitest'
import { previewGroups, siteKey, tidyGroups, tidyOrder, topicLabel } from './tidy'

const t = (id: string, url: string, splitId: string | null = null) => ({ id, url, splitId })

describe('tidy today', () => {
  it('keys a URL by its site', () => {
    expect(siteKey('https://docs.google.com/a')).toBe('google.com')
    expect(siteKey('https://www.github.com/x')).toBe('github.com')
    expect(siteKey('https://news.bbc.co.uk/')).toBe('bbc.co.uk')
    expect(siteKey('http://127.0.0.1:8080/')).toBe('127.0.0.1')
    expect(siteKey('chrome://settings/')).toBe('settings')
    expect(siteKey('about:blank')).toBe('about:')
    expect(siteKey('not a url')).toBe('other:')
  })

  it('puts tabs of one site together, the biggest group first, singles in their own order', () => {
    const tabs = [
      t('a', 'https://github.com/1'),
      t('b', 'https://news.example.com/'),
      t('c', 'https://docs.google.com/1'),
      t('d', 'https://github.com/2'),
      t('e', 'https://mail.google.com/'),
      t('f', 'https://github.com/3'),
      t('g', 'https://weather.example.org/')
    ]
    expect(tidyOrder(tabs)).toEqual(['a', 'd', 'f', 'c', 'e', 'b', 'g'])
  })

  it('answers null when Today is already tidy, and keeps a split together', () => {
    expect(tidyOrder([t('a', 'https://a.test/1'), t('b', 'https://a.test/2'), t('c', 'https://b.test/')])).toBeNull()
    expect(tidyOrder([])).toBeNull()
    const split = [t('a', 'https://b.test/'), t('x', 'https://a.test/1', 's1'), t('y', 'https://c.test/', 's1'), t('z', 'https://a.test/2')]
    expect(tidyOrder(split)).toEqual(['x', 'y', 'z', 'a'])
  })

  it('groups Today by site for the preview, in the same order Tidy applies', () => {
    const tabs = [t('a', 'https://github.com/1'), t('b', 'https://news.example.com/'), t('c', 'https://github.com/2')]
    expect(tidyGroups(tabs)).toEqual([
      { topic: 'github.com', tabIds: ['a', 'c'] },
      { topic: 'example.com', tabIds: ['b'] }
    ])
    expect(tidyGroups([t('a', 'https://a.test/1'), t('b', 'https://a.test/2')])).toBeNull()
  })

  it('labels topics and drops junk and closed tabs from a preview', () => {
    expect(topicLabel('rio')).toBe('Rio')
    expect(topicLabel('github.com')).toBe('github.com')
    expect(topicLabel('  ')).toBe('Other tabs')
    expect(topicLabel('x'.repeat(80))).toHaveLength(40)
    expect(
      previewGroups([{ topic: 'rio', tabIds: ['a', 'gone', 7] }, { topic: 'news', tabIds: ['gone'] }, null, { topic: 3, tabIds: ['b'] }, { tabIds: 'a' }], ['a', 'b'])
    ).toEqual([
      { topic: 'rio', tabIds: ['a'] },
      { topic: '', tabIds: ['b'] }
    ])
  })
})
