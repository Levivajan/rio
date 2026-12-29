import { act, fireEvent, render, screen } from '@testing-library/react'
import { describe, expect, it } from 'vitest'
import { DARK_WEBSITES_KEY, LIGHT_SITES_KEY } from '../../../../shared/darkPages'
import { defaultState } from '../../../../shared/state'
import { stubClu } from '../../../../test-utils/stubClu'
import { DarkWebsitesCard } from './DarkWebsitesCard'

function mount(on: boolean, sites: string[]) {
  const stub = stubClu({ 'settings.set': () => null })
  window.clu = stub.clu
  render(<DarkWebsitesCard />)
  const state = { ...defaultState(), rev: 1 }
  Object.assign(state.settings.global, { [DARK_WEBSITES_KEY]: on, [LIGHT_SITES_KEY]: sites })
  act(() => stub.push({ kind: 'snapshot', rev: 1, state }))
  return () => stub.calls.filter((c) => c.name === 'settings.set').map((c) => c.payload)
}
const add = (text: string) => {
  fireEvent.change(screen.getByRole('textbox', { name: 'Site to keep light' }), { target: { value: text } })
  fireEvent.click(screen.getByRole('button', { name: 'Keep Light' }))
}

describe('DarkWebsitesCard', () => {
  it('keeps the list out of the way while websites are not shown dark', () => {
    const sent = mount(false, ['a.com'])
    expect(screen.queryByRole('textbox')).toBeNull()
    expect(screen.queryByText('a.com')).toBeNull()
    fireEvent.click(screen.getByRole('switch', { name: 'Show websites dark' }))
    expect(sent()).toEqual([{ key: DARK_WEBSITES_KEY, scope: 'global', value: true }])
  })

  it('adds the site of what was typed, says when it is none, and removes one', () => {
    const sent = mount(true, ['b.com'])
    add('not a site')
    expect(screen.getByRole('alert')).toHaveTextContent('Type a site’s address')
    expect(sent()).toEqual([])
    add('https://www.a.com/page')
    expect(screen.queryByRole('alert')).toBeNull()
    fireEvent.click(screen.getByRole('button', { name: 'Remove b.com' }))
    expect(sent().map((c) => (c as { value: string[] }).value.length)).toEqual([2, expect.any(Number)])
    expect((sent()[0] as { value: string[] }).value).toContain('a.com')
  })
})
