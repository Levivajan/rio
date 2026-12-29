// The Watched pages settings section against a stub window.clu.
import { act, fireEvent, render, screen, waitFor, within } from '@testing-library/react'
import { createElement } from 'react'
import { beforeEach, describe, expect, it } from 'vitest'
import { defaultState, type CluState } from '../../../shared/state'
import type { WatchedPage } from '../../../shared/watches'
import { stubClu } from '../../../test-utils/stubClu'
import { resetProfileChoice } from '../data/parts/profile'
import { WatchedPagesSection } from './WatchedPages'

const P = '11111111-1111-4111-8111-111111111111'
const NEWS: WatchedPage = { url: 'https://news.test/', title: 'News', container: '', containerName: '', lookFor: '', every: 60, checkedAt: 1 }
const LAMP: WatchedPage = { url: 'https://shop.test/lamp', title: '', container: 'c1', containerName: 'Shopping', lookFor: 'in stock', every: 360, checkedAt: null }

function mount(pages: () => WatchedPage[], overrides: Record<string, (p: unknown) => unknown> = {}) {
  const stub = stubClu({ 'watches.list': () => pages(), 'watches.update': () => null, 'watches.remove': () => null, ...overrides })
  window.clu = stub.clu
  render(createElement(WatchedPagesSection))
  const state = { ...defaultState(), rev: 1, profiles: { [P]: { id: P, name: 'Personal', isDefault: true, ephemeral: false } as CluState['profiles'][string] } }
  act(() => stub.push({ kind: 'snapshot', rev: 1, state }))
  return stub
}
const sent = (stub: ReturnType<typeof stubClu>, name: string) => stub.calls.filter((c) => c.name === name).map((c) => c.payload)

beforeEach(() => resetProfileChoice())

describe('Watched pages settings section', () => {
  it('says how to watch a page when there is none', async () => {
    mount(() => [])
    expect(await screen.findByText(/choose View, Notify Me of Changes/)).toBeInTheDocument()
  })

  it('lists each page with its host, container, words and how often', async () => {
    mount(() => [NEWS, LAMP])
    const [news, lamp] = within(await screen.findByRole('list', { name: 'Watched pages' })).getAllByRole('listitem') as [HTMLElement, HTMLElement]
    expect(within(news).getByText('News')).toHaveAttribute('title', NEWS.url)
    expect(within(news).getByRole('combobox')).toHaveValue('60')
    expect(within(lamp).getByText('shop.test')).toBeInTheDocument()
    expect(within(lamp).getByText('Shopping')).toBeInTheDocument()
    expect(within(lamp).getByRole('textbox')).toHaveValue('in stock')
  })

  it('saves the words on Enter, once, and how often at once', async () => {
    const stub = mount(() => [LAMP])
    const words = await screen.findByRole('textbox', { name: 'Words to look for on shop.test' })
    fireEvent.change(words, { target: { value: '  sold out ' } })
    expect(sent(stub, 'watches.update')).toEqual([])
    fireEvent.keyDown(words, { key: 'Enter' })
    fireEvent.blur(words)
    fireEvent.change(screen.getByRole('combobox', { name: 'How often Rio looks at shop.test' }), { target: { value: '15' } })
    const { url, container } = LAMP
    await waitFor(() =>
      expect(sent(stub, 'watches.update')).toEqual([
        { profileId: P, url, container, lookFor: 'sold out', every: 360 },
        { profileId: P, url, container, lookFor: 'in stock', every: 15 }
      ])
    )
  })

  it('stops watching, and reads the list again when the window comes back', async () => {
    let pages = [NEWS]
    const stub = mount(() => pages, { 'watches.remove': () => ((pages = []), null) })
    fireEvent.click(await screen.findByRole('button', { name: 'Stop watching News' }))
    expect(await screen.findByText(/No watched pages/)).toBeInTheDocument()
    expect(sent(stub, 'watches.remove')).toEqual([{ profileId: P, url: NEWS.url, container: '' }])
    pages = [LAMP]
    act(() => void window.dispatchEvent(new Event('focus')))
    expect(await screen.findByText('shop.test')).toBeInTheDocument()
  })
})
