// The Tidy Tabs preview: with beta.tidyPreview on, the broom shows the proposed groups first;
// Cancel moves nothing, Tidy moves Today into that order in one tabs.bulk move. The key is held in this release, so the
// browser's state carries it off and the broom tidies at once.
import { act, fireEvent, render, screen, waitFor } from '@testing-library/react'
import { afterEach, describe, expect, it } from 'vitest'
import { defaultSpaceState, defaultState, defaultTabState, type CluState } from '../../../shared/state'
import { stubClu } from '../../../test-utils/stubClu'
import { TidyButton } from './TidyButton'

const SPACE = '00000000-0000-4000-8000-0000000000a1'
const PROFILE = '00000000-0000-4000-8000-0000000000b1'
const id = (n: number) => `00000000-0000-4000-8000-${String(n).padStart(12, '0')}`
const URLS = ['https://github.com/1', 'https://news.test/', 'https://github.com/2', 'https://weather.test/', 'https://github.com/3', 'https://news.test/2', 'https://maps.test/']

function state(preview: boolean): CluState {
  const s = defaultState()
  if (preview) s.settings.global['beta.tidyPreview'] = true
  s.spaces[SPACE] = { ...defaultSpaceState({ id: SPACE, name: 'Home', icon: { kind: 'letter' }, color: 'blue', profileId: PROFILE, ephemeral: false }), today: URLS.map((_, i) => id(i + 1)) }
  URLS.forEach((url, i) => {
    s.tabs[id(i + 1)] = defaultTabState({ id: id(i + 1), profileId: PROFILE, spaceId: SPACE, section: 'today', url, title: `Tab ${i + 1}`, lastActiveAt: i })
  })
  return { ...s, rev: 1 }
}

function setup(tidy: unknown, preview = true) {
  const stub = stubClu({ 'tabs.tidyToday': () => tidy, 'tabs.bulk': () => ({ status: 'moved' }) })
  window.clu = { ...stub.clu, layer: null, slot: null }
  render(<TidyButton spaceId={SPACE} count={URLS.length} />)
  act(() => stub.push({ kind: 'snapshot', rev: 1, state: state(preview) }))
  return stub.calls
}

afterEach(() => {
  document.body.innerHTML = ''
})

describe('TidyButton preview', () => {
  it('previews the site groups without a model, and Cancel moves nothing', async () => {
    const calls = setup({ status: 'no-model' })
    fireEvent.click(screen.getByRole('button', { name: 'Tidy Today' }))
    const card = await screen.findByRole('dialog', { name: 'Tidy Tabs preview' })
    expect(calls.find((c) => c.name === 'tabs.tidyToday')?.payload).toEqual({ spaceId: SPACE, preview: true })
    expect([...card.querySelectorAll('[data-tidy-group]')].map((g) => g.getAttribute('data-tidy-group'))).toEqual(['github.com', 'news.test', 'weather.test', 'maps.test'])
    // Tidy only reorders Today: the preview says so and draws no folder.
    expect(card.textContent).toContain('No folders are made.')
    expect(card.querySelector('svg')).toBeNull()
    fireEvent.click(screen.getByRole('button', { name: 'Cancel' }))
    expect(screen.queryByRole('dialog')).toBeNull()
    expect(calls.some((c) => c.name === 'tabs.bulk')).toBe(false)
  })

  it('uses the model topics and Tidy applies them in one move', async () => {
    const calls = setup({ status: 'preview', groups: [{ topic: 'code', tabIds: [id(1), id(3), id(5)] }, { topic: 'news', tabIds: [id(2), id(6), 'gone'] }, { topic: '', tabIds: [id(4), id(7)] }] })
    fireEvent.click(screen.getByRole('button', { name: 'Tidy Today' }))
    const card = await screen.findByRole('dialog', { name: 'Tidy Tabs preview' })
    expect(card.textContent).toContain('Code')
    expect(card.textContent).toContain('Other tabs')
    fireEvent.click(screen.getByRole('button', { name: 'Tidy' }))
    await waitFor(() => expect(calls.some((c) => c.name === 'tabs.bulk')).toBe(true))
    expect(calls.find((c) => c.name === 'tabs.bulk')?.payload).toEqual({ tabIds: [id(1), id(3), id(5), id(2), id(6), id(4), id(7)], action: 'move', target: { section: 'today', spaceId: SPACE, index: 0 }, tidy: true })
    expect(screen.queryByRole('dialog')).toBeNull()
  })

  it('held (beta.tidyPreview off): the broom tidies at once in one move and shows no card', async () => {
    const calls = setup({ status: 'no-model' }, false)
    fireEvent.click(screen.getByRole('button', { name: 'Tidy Today' }))
    await waitFor(() => expect(calls.some((c) => c.name === 'tabs.bulk')).toBe(true))
    expect(screen.queryByRole('dialog')).toBeNull()
    expect(calls.filter((c) => c.name === 'tabs.bulk')).toHaveLength(1)
    expect(calls.find((c) => c.name === 'tabs.bulk')?.payload).toEqual({ tabIds: [id(1), id(3), id(5), id(2), id(6), id(4), id(7)], action: 'move', target: { section: 'today', spaceId: SPACE, index: 0 }, tidy: true })
  })
})
