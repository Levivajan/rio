import { act, fireEvent, render, screen, within } from '@testing-library/react'
import { afterEach, describe, expect, it, vi } from 'vitest'
import { defaultState, defaultWindowState, type CluState } from '../../../shared/state'
import { stubClu } from '../../../test-utils/stubClu'
import { AgentLabel, AgentSheet, AgentStop } from './AgentSheet'
import { AgentLog } from './AgentLog'
import { fromLine, pauseLine } from './useAgent'

const WIN = '00000000-0000-4000-8000-0000000000a1'
const TAB = '00000000-0000-4000-8000-0000000000b1'
const SPACE = '00000000-0000-4000-8000-0000000000c1'
const REQ = '00000000-0000-4000-8000-0000000000d1'
const PAUSE = '00000000-0000-4000-8000-0000000000e1'
const NEWER = '00000000-0000-4000-8000-0000000000e2'

type Agent = Omit<CluState['agent'], 'alwaysAllowed' | 'working'> & { working?: CluState['agent']['working'] }

function mount(on: boolean, agent: Agent, opts: { hidden?: boolean } = {}) {
  const stub = stubClu({
    'agent.decide': () => null,
    'agent.stop': () => null,
    'agent.stopSession': () => null,
    'agent.resume': () => null,
    'agent.copyLog': () => ({ copied: true }),
    'tabs.activate': () => null,
    'shell.setSidebarPeek': () => ({ kept: false })
  })
  window.clu = { ...stub.clu, windowId: WIN }
  render(
    <>
      <AgentSheet reveal />
      <AgentLabel tabId={TAB} />
      <AgentStop tabId={TAB} />
      <AgentLog />
    </>
  )
  const base = defaultState()
  const plain = defaultWindowState({ id: WIN, kind: 'main', private: false, activeSpaceId: SPACE })
  const shell = { ...plain.shell, sidebar: { ...plain.shell.sidebar, hidden: opts.hidden ?? false } }
  const win = { ...plain, shell, activeTabId: TAB }
  act(() =>
    stub.push({
      kind: 'snapshot',
      rev: 1,
      state: { ...base, rev: 1, windows: { [WIN]: win }, agent: { working: [], ...agent, alwaysAllowed: [] }, settings: { global: on ? { 'beta.agentControl': true } : {}, byProfile: {} } }
    })
  )
  return stub
}

const held: Agent = {
  request: { id: REQ, client: 'Claude Code', spaceId: SPACE, spaceName: 'Work' },
  holds: { [TAB]: { client: 'Claude Code', paused: null, action: null } },
  sessions: []
}

// Continue counts only once its card has shown 500 ms.
function later(ms = 500) {
  vi.setSystemTime(Date.now() + ms)
}

describe('AgentSheet', () => {
  afterEach(() => {
    vi.useRealTimers()
  })

  it('shows nothing with the switch off', () => {
    mount(false, held)
    expect(screen.queryByRole('alertdialog')).toBeNull()
    expect(screen.queryByText('Stop')).toBeNull()
    expect(screen.queryByText('Claude Code')).toBeNull()
  })

  it('asks once and answers Allow and Don\'t Allow for the request', () => {
    const stub = mount(true, held)
    expect(screen.getByRole('alertdialog', { name: 'Claude Code wants to use Work' })).toBeTruthy()
    // The answer lasts for the program until Rio quits, not until its connection closes.
    expect(screen.getByText('Read and click in this space until Rio quits.')).toBeTruthy()
    expect(screen.queryByText(/until it disconnects/)).toBeNull()
    fireEvent.click(screen.getByText('Allow'))
    fireEvent.click(screen.getByText("Don't Allow"))
    expect(stub.calls.filter((c) => c.name === 'agent.decide').map((c) => c.payload)).toEqual([
      { requestId: REQ, allow: true },
      { requestId: REQ, allow: false }
    ])
  })

  it('offers Always allow for a verified app, beside Allow and Don\'t Allow', () => {
    const stub = mount(true, { ...held, request: { id: REQ, client: 'Claude Code', spaceId: SPACE, spaceName: 'Work', alwaysApp: 'Claude' } })
    const sheet = within(screen.getByRole('alertdialog', { name: 'Claude Code wants to use Work' }))
    expect(sheet.getAllByRole('button').map((b) => b.textContent)).toEqual(["Don't Allow", 'Always allow Claude', 'Allow'])
    // What the agent can do stays on the sheet; how long depends on the button.
    expect(sheet.getByText('Read and click in this space.')).toBeTruthy()
    fireEvent.click(sheet.getByRole('button', { name: 'Always allow Claude' }))
    fireEvent.click(sheet.getByRole('button', { name: 'Allow' }))
    expect(stub.calls.filter((c) => c.name === 'agent.decide').map((c) => c.payload)).toEqual([
      { requestId: REQ, allow: true, always: true },
      { requestId: REQ, allow: true }
    ])
  })

  it('never offers Always allow for an app it could not verify', () => {
    mount(true, held)
    const sheet = within(screen.getByRole('alertdialog', { name: 'Claude Code wants to use Work' }))
    expect(sheet.getAllByRole('button').map((b) => b.textContent)).toEqual(["Don't Allow", 'Allow'])
    expect(sheet.queryByText(/Always allow/)).toBeNull()
  })

  it('labels the held row and stops it from the pill', () => {
    const stub = mount(true, held)
    expect(document.querySelector('[data-agent="label"]')?.textContent).toBe('Claude Code')
    fireEvent.click(screen.getByText('Stop'))
    expect(stub.calls.find((c) => c.name === 'agent.stop')?.payload).toEqual({ tabId: TAB })
  })

  it('pauses before a purchase until the user clicks, naming the action it approves', () => {
    vi.useFakeTimers({ toFake: ['Date'] })
    const target = 'click "Place order" (e4) on shop.example'
    const stub = mount(true, { request: null, holds: { [TAB]: { client: 'Claude Code', paused: 'purchase', pauseId: PAUSE, action: 'click', target } }, sessions: [] })
    expect(screen.getByText('Claude Code paused before a purchase.')).toBeTruthy()
    expect(screen.getByText('Wants to click "Place order" (e4) on shop.example.')).toBeTruthy()
    later()
    fireEvent.click(screen.getByText('Continue'))
    expect(stub.calls.find((c) => c.name === 'agent.resume')?.payload).toEqual({ tabId: TAB, pauseId: PAUSE, allow: true })
  })

  it('answers only the pause it shows: a newer pause on the tab carries its own id', () => {
    const stub = mount(true, { request: null, holds: { [TAB]: { client: 'Claude Code', paused: 'purchase', pauseId: PAUSE, action: 'click', target: 'click "Add to cart" (e3)' } }, sessions: [] })
    act(() =>
      stub.push({
        kind: 'patch',
        rev: 2,
        ops: [{ op: 'set', path: ['agent', 'holds', TAB], value: { client: 'Claude Code', paused: 'purchase', pauseId: NEWER, action: 'click', target: 'click "Place order" (e9)' } }]
      })
    )
    expect(screen.queryByText('Wants to click "Add to cart" (e3).')).toBeNull()
    expect(screen.getByText('Wants to click "Place order" (e9).')).toBeTruthy()
    const card = screen.getByRole('alertdialog', { name: 'Agent paused' })
    fireEvent.click(within(card).getByText('Stop'))
    expect(stub.calls.filter((c) => c.name === 'agent.resume').map((c) => c.payload)).toEqual([{ tabId: TAB, pauseId: NEWER, allow: false }])
  })

  it('shows the pause card of a background tab with Show, and marks its row waiting', () => {
    vi.useFakeTimers({ toFake: ['Date'] })
    const OTHER = '00000000-0000-4000-8000-0000000000b2'
    const stub = mount(true, {
      request: null,
      holds: { [TAB]: { client: 'Claude Code', paused: null, action: null }, [OTHER]: { client: 'Claude Code', paused: 'sign-in', pauseId: PAUSE, action: 'click' } },
      sessions: []
    })
    expect(screen.getByText('Claude Code paused before a sign-in.')).toBeTruthy()
    expect(screen.getByText('In another tab. It continues only when you allow it.')).toBeTruthy()
    fireEvent.click(screen.getByText('Show'))
    expect(stub.calls.find((c) => c.name === 'tabs.activate')?.payload).toEqual({ tabId: OTHER })
    later()
    fireEvent.click(screen.getByText('Continue'))
    expect(stub.calls.find((c) => c.name === 'agent.resume')?.payload).toEqual({ tabId: OTHER, pauseId: PAUSE, allow: true })
  })

  it('keeps the card on the pause it showed when another tab pauses, until that pause is answered', () => {
    vi.useFakeTimers({ toFake: ['Date'] })
    const X = '00000000-0000-4000-8000-0000000000b9'
    const Y = '00000000-0000-4000-8000-0000000000b0'
    const login = { client: 'Claude Code', paused: 'sign-in' as const, pauseId: PAUSE, action: 'click', target: 'click "Log in" (e3) on example.com' }
    const order = { client: 'Claude Code', paused: 'purchase' as const, pauseId: NEWER, action: 'click', target: 'click "Place order" (e9) on shop.example' }
    const stub = mount(true, { request: null, holds: { [X]: login }, sessions: [] })
    expect(screen.getByText('Wants to click "Log in" (e3) on example.com.')).toBeTruthy()
    // Y pauses and comes first in the holds: the card stays on X's pause, and Continue answers that one.
    act(() => stub.push({ kind: 'patch', rev: 2, ops: [{ op: 'set', path: ['agent', 'holds'], value: { [Y]: order, [X]: login } }] }))
    expect(screen.getByText('Wants to click "Log in" (e3) on example.com.')).toBeTruthy()
    expect(screen.queryByText('Wants to click "Place order" (e9) on shop.example.')).toBeNull()
    later()
    fireEvent.click(screen.getByText('Continue'))
    expect(stub.calls.filter((c) => c.name === 'agent.resume').map((c) => c.payload)).toEqual([{ tabId: X, pauseId: PAUSE, allow: true }])
    // X's pause is answered: Y's card takes its place, and a click that lands at once answers nothing.
    act(() => stub.push({ kind: 'patch', rev: 3, ops: [{ op: 'set', path: ['agent', 'holds', X], value: { client: 'Claude Code', paused: null, action: null } }] }))
    expect(screen.getByText('Wants to click "Place order" (e9) on shop.example.')).toBeTruthy()
    fireEvent.click(screen.getByText('Continue'))
    expect(stub.calls.filter((c) => c.name === 'agent.resume')).toHaveLength(1)
    later()
    fireEvent.click(screen.getByText('Continue'))
    expect(stub.calls.filter((c) => c.name === 'agent.resume').map((c) => c.payload)).toEqual([
      { tabId: X, pauseId: PAUSE, allow: true },
      { tabId: Y, pauseId: NEWER, allow: true }
    ])
  })

  it('shows the agent\'s app icon in the badge\'s place and before the row\'s name', () => {
    const icon = `data:image/png;base64,${btoa('\x89PNG\r\n\x1a\n\0\0\0\r')}`
    mount(true, {
      request: { id: REQ, client: 'Claude Code', spaceId: SPACE, spaceName: 'Work', icon },
      holds: { [TAB]: { client: 'Claude Code', paused: null, action: null, icon } },
      sessions: []
    })
    const sheet = screen.getByRole('alertdialog', { name: 'Claude Code wants to use Work' })
    expect(sheet.querySelector('img.clu-agent-icon')?.getAttribute('src')).toBe(icon)
    expect(sheet.querySelector('.clu-agent-badge')).toBeNull()
    const label = document.querySelector('[data-agent="label"]')
    expect(label?.querySelector('img.clu-agent-label-icon')?.getAttribute('src')).toBe(icon)
    expect(label?.textContent).toBe('Claude Code')
  })

  it('says who is really asking, and that it is not the program allowed before under that name', () => {
    mount(true, {
      request: { id: REQ, client: 'Claude Code', spaceId: SPACE, spaceName: 'Work', from: '/tmp/tool in Terminal', newCaller: true },
      holds: {},
      sessions: []
    })
    const sheet = screen.getByRole('alertdialog', { name: 'Claude Code wants to use Work' })
    expect(within(sheet).getByText('From /tmp/tool in Terminal')).toBeTruthy()
    expect(sheet.querySelector('[data-agent="new"]')?.textContent).toBe('Not the Claude Code you allowed before.')
  })

  it('cuts a long program path in the middle, keeps its name and the full path as a tooltip', () => {
    const from = '/Library/Developer/CommandLineTools/Library/Frameworks/Python3.framework/Versions/3.9/Resources/Python.app/Contents/MacOS/Python'
    mount(true, { request: { id: REQ, client: 'Terminal', spaceId: SPACE, spaceName: 'Work', from, newCaller: true }, holds: {}, sessions: [] })
    const line = document.querySelector('[data-agent="from"]')
    expect(line?.getAttribute('title')).toBe(from)
    expect(line?.textContent).toBe(`From ${fromLine(from)}`)
    expect(fromLine(from)).toHaveLength(56)
    expect(fromLine(from).startsWith('/Library/Developer/')).toBe(true)
    expect(fromLine(from).endsWith('Python.app/Contents/MacOS/Python')).toBe(true)
    expect(fromLine('/tmp/tool in Terminal')).toBe('/tmp/tool in Terminal')
    // Both answers stay in the sheet.
    const sheet = screen.getByRole('alertdialog', { name: 'Terminal wants to use Work' })
    expect(within(sheet).getByRole('button', { name: 'Allow' })).toBeTruthy()
    expect(within(sheet).getByRole('button', { name: "Don't Allow" })).toBeTruthy()
  })

  it('shows no new-program line for the program allowed before', () => {
    mount(true, { request: { id: REQ, client: 'Claude Code', spaceId: SPACE, spaceName: 'Work', from: 'Claude', newCaller: false }, holds: {}, sessions: [] })
    expect(screen.getByText('From Claude')).toBeTruthy()
    expect(document.querySelector('[data-agent="new"]')).toBeNull()
  })

  it('draws the letter for no icon or one that is not a PNG', () => {
    mount(true, {
      request: { id: REQ, client: 'Codex', spaceId: SPACE, spaceName: 'Work', icon: 'data:image/svg+xml;base64,PHN2Zy8+' },
      holds: { [TAB]: { client: 'Codex', paused: null, action: null } },
      sessions: []
    })
    const sheet = screen.getByRole('alertdialog', { name: 'Codex wants to use Work' })
    expect(sheet.querySelector('img')).toBeNull()
    expect(sheet.querySelector('.clu-agent-badge')?.textContent).toBe('C')
    expect(document.querySelector('[data-agent="label"] img')).toBeNull()
  })

  it('names the paused row "waiting"', () => {
    mount(true, { request: null, holds: { [TAB]: { client: 'Claude Code', paused: 'bank', action: 'click' } }, sessions: [] })
    expect(document.querySelector('[data-agent="label"]')?.textContent).toBe('Claude Code, waiting')
  })

  it('asks for history as its own thing and says it is every space\'s, never with Always allow', () => {
    mount(true, { request: { id: REQ, kind: 'history', client: 'Claude Code', spaceId: SPACE, spaceName: 'Work' }, holds: {}, sessions: [] })
    const sheet = within(screen.getByRole('alertdialog', { name: 'Claude Code wants to search your history' }))
    expect(sheet.getByText('Titles and addresses of every page you visited in the profile of Work, in all its spaces, until Rio quits.')).toBeTruthy()
    expect(sheet.queryByText(/Read and click/)).toBeNull()
    expect(sheet.getAllByRole('button').map((b) => b.textContent)).toEqual(["Don't Allow", 'Allow'])
  })

  it('names the files before a page gets them', () => {
    mount(true, { request: null, holds: { [TAB]: { client: 'Codex', paused: 'upload', pauseId: PAUSE, action: 'upload', target: 'add ~/cv.pdf to "Resume" (e5) on jobs.example' } }, sessions: [] })
    expect(screen.getByText('Codex paused before adding files.')).toBeTruthy()
    expect(screen.getByText('Wants to add ~/cv.pdf to "Resume" (e5) on jobs.example.')).toBeTruthy()
  })

  it('names the address before a file is saved', () => {
    mount(true, { request: null, holds: { [TAB]: { client: 'Codex', paused: 'download', pauseId: PAUSE, action: 'download', target: 'download https://evil.example/Update.dmg on news.example' } }, sessions: [] })
    expect(screen.getByText('Codex paused before a download.')).toBeTruthy()
    expect(screen.getByText('Wants to download https://evil.example/Update.dmg on news.example.')).toBeTruthy()
  })

  it('hands a page to the user in the agent\'s own quoted words, and Done answers it', () => {
    vi.useFakeTimers({ toFake: ['Date'] })
    const stub = mount(true, { request: null, holds: { [TAB]: { client: 'Codex', paused: 'handoff', pauseId: PAUSE, action: 'handoff', target: 'Sign in, then press Done' } }, sessions: [] })
    const card = within(screen.getByRole('alertdialog', { name: 'Agent needs you' }))
    expect(card.getByText('Codex needs you.')).toBeTruthy()
    expect(card.getByText('“Sign in, then press Done”')).toBeTruthy()
    expect(card.queryByText('Continue')).toBeNull()
    later()
    fireEvent.click(card.getByText('Done'))
    expect(stub.calls.find((c) => c.name === 'agent.resume')?.payload).toEqual({ tabId: TAB, pauseId: PAUSE, allow: true })
  })

  describe('while an agent works', () => {
    const SESSION = '00000000-0000-4000-8000-0000000000e7'
    const work = { sessionId: SESSION, client: 'Claude Code', tabId: null, text: 'Clicking', paused: false }

    it('says what it does, and Stop ends the whole session', () => {
      const stub = mount(true, { request: null, holds: {}, sessions: [], working: [work] })
      const card = within(screen.getByRole('group', { name: 'Claude Code is using Rio' }))
      expect(card.getByText('Claude Code')).toBeTruthy()
      expect(card.getByText('Clicking')).toBeTruthy()
      expect(card.queryByText('Show')).toBeNull()
      fireEvent.click(card.getByRole('button', { name: 'Stop Claude Code' }))
      expect(stub.calls.find((c) => c.name === 'agent.stopSession')?.payload).toEqual({ sessionId: SESSION })
    })

    it('names the tab, with Show when it is not the one in front', () => {
      const OTHER = '00000000-0000-4000-8000-0000000000b2'
      const stub = mount(true, { request: null, holds: {}, sessions: [], working: [{ ...work, tabId: OTHER }] })
      const tab = { id: OTHER, title: 'Shop', url: 'https://shop.example/', section: 'today' }
      act(() => stub.push({ kind: 'patch', rev: 2, ops: [{ op: 'set', path: ['tabs', OTHER], value: tab }] }))
      const card = within(screen.getByRole('group', { name: 'Claude Code is using Rio' }))
      expect(card.getByText('Shop')).toBeTruthy()
      fireEvent.click(card.getByRole('button', { name: 'Show Shop' }))
      expect(stub.calls.find((c) => c.name === 'tabs.activate')?.payload).toEqual({ tabId: OTHER })
    })

    it('gives way to the pause card', () => {
      mount(true, { request: null, holds: {}, sessions: [], working: [{ ...work, paused: true }] })
      expect(screen.queryByRole('group')).toBeNull()
    })

    it('never slides a hidden sidebar out', () => {
      const stub = mount(true, { request: null, holds: {}, sessions: [], working: [work] }, { hidden: true })
      expect(screen.getByRole('group')).toBeTruthy()
      expect(stub.calls.some((c) => c.name === 'shell.setSidebarPeek')).toBe(false)
    })

    it('shows nothing with the switch off', () => {
      mount(false, { request: null, holds: {}, sessions: [], working: [work] })
      expect(screen.queryByRole('group')).toBeNull()
    })
  })

  it('slides a hidden sidebar out for a request', () => {
    const stub = mount(true, held, { hidden: true })
    expect(stub.calls.find((c) => c.name === 'shell.setSidebarPeek')?.payload).toEqual({ open: true })
  })

  it('leaves a shown sidebar alone', () => {
    const stub = mount(true, held)
    expect(stub.calls.some((c) => c.name === 'shell.setSidebarPeek')).toBe(false)
  })

  it('writes the pause line per reason', () => {
    expect(pauseLine({ client: 'Codex', paused: 'bank', action: null })).toBe('Codex paused before a banking page.')
    expect(pauseLine({ client: 'Codex', paused: null, action: null })).toBe('')
  })

  it('lists each session\'s actions in the Library and copies them', () => {
    const SESSION = '00000000-0000-4000-8000-0000000000e1'
    const stub = mount(true, {
      request: null,
      holds: {},
      sessions: [{ id: SESSION, client: 'Claude Code', startedAt: 0, endedAt: null, log: [{ at: 0, action: 'click', target: 'e2', outcome: 'done' }] }]
    })
    const log = screen.getByRole('region', { name: 'Claude Code actions' })
    expect(log.textContent).toContain('Claude Code, now')
    expect(log.textContent).toContain('click e2, done')
    fireEvent.click(screen.getByText('Copy'))
    expect(stub.calls.find((c) => c.name === 'agent.copyLog')?.payload).toEqual({ sessionId: SESSION })
  })

  it('keeps the log hidden with the switch off', () => {
    mount(false, { request: null, holds: {}, sessions: [{ id: '00000000-0000-4000-8000-0000000000e1', client: 'Codex', startedAt: 0, endedAt: 1, log: [] }] })
    expect(document.querySelector('[data-agent="log"]')).toBeNull()
  })
})
