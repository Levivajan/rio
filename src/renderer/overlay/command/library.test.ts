import { normalizeForDedupe } from '../../../shared/url'
import { act, renderHook, waitFor } from '@testing-library/react'
import { describe, expect, it } from 'vitest'
import type { ArchiveRow } from '../../../shared/ipc/archive'
import { stubClu } from '../../../test-utils/stubClu'
import { barState, callsOf, PROFILE, SPACE, WIN } from './testing'
import { archivedPages, libraryRows, MAX_LIBRARY_ROWS, shortWhen } from './library'
import { useCommandBar } from './useCommandBar'
import { groups } from './CommandBar'

const NOW = new Date(2026, 10, 12, 18).getTime()
const DAY = 86_400_000
const arch = (id: string, title: string, spaceId: string | null, archivedAt: number): ArchiveRow => ({ id, profileId: PROFILE, spaceId, title, url: `https://${id}.example/`, favicon: null, reason: 'auto', archivedAt })
const names = (id: string | null) => (id === 'work' ? 'Work' : id === 'home' ? 'Home' : null)

describe('libraryRows', () => {
  it('matches every word in files and archived tabs and heads archived tabs by their space', () => {
    const files = {
      downloads: [{ name: 'Invoice-2026-10-Acme.pdf', size: 1, modifiedAt: NOW - 12 * DAY, kind: 'file' as const }, { name: 'notes.txt', size: 1, modifiedAt: NOW, kind: 'file' as const }],
      media: [{ name: 'Stripe invoice settings.png', size: 1, modifiedAt: NOW - 8 * DAY, kind: 'image' as const }]
    }
    const rows = libraryRows('invoice', files, [arch('a1', 'Freelancer invoice template', 'home', NOW - 15 * DAY)], names, NOW)
    expect(rows.map((r) => [r.label, r.title])).toEqual([
      ['Downloads', 'Invoice-2026-10-Acme.pdf'],
      ['Screenshots', 'Stripe invoice settings.png'],
      ['Home · Archived tabs', 'Freelancer invoice template']
    ])
    expect(rows[2]?.hit).toEqual({ kind: 'archived', archiveId: 'a1' })
    expect(rows[2]?.when).toBe('2 weeks ago')
  })

  it('needs two characters, caps the rows and skips junk rows', () => {
    const files = { downloads: [{ name: '', size: 0, modifiedAt: 0, kind: 'file' as const }], media: [] }
    const many = Array.from({ length: 9 }, (_, i) => arch(`r${i}`, `Report ${i}`, 'work', NOW - i))
    expect(libraryRows('r', files, many, names, NOW)).toEqual([])
    const rows = libraryRows('report', files, [...many, arch('', 'Report junk', null, NOW)], names, NOW)
    expect(rows).toHaveLength(MAX_LIBRARY_ROWS)
    expect(rows.every((r) => r.label === 'Work · Archived tabs')).toBe(true)
  })

  it('writes short dates', () => {
    expect(shortWhen(NOW - 1000, NOW)).toBe('Today')
    expect(shortWhen(NOW - 3 * DAY, NOW)).toBe('3 days ago')
    expect(shortWhen(NOW - 9 * DAY, NOW)).toBe('1 week ago')
    expect(shortWhen(new Date(2026, 9, 1).getTime(), NOW)).toBe('Oct 1')
    expect(shortWhen(Number.NaN, NOW)).toBe('')
  })
})

describe('archivedPages', () => {
  it('lists one row per address, newest first, without the pages that are open', () => {
    const rows = [
      arch('a1', 'Report May', null, NOW - DAY),
      { ...arch('a2', 'Report June', null, NOW), url: 'https://x.test/june' },
      { ...arch('a3', 'Report June again', null, NOW - 2 * DAY), url: 'https://x.test/june#top' },
      { ...arch('a4', 'Report July', null, NOW - 3 * DAY), url: 'https://x.test/july' },
      { ...arch('a5', 'Other', null, NOW), url: 'https://x.test/other' }
    ]
    const open = new Set([normalizeForDedupe('https://x.test/july')])
    expect(archivedPages('report', rows, open).map((p) => p.archiveId)).toEqual(['a2', 'a1'])
    expect(archivedPages('r', rows, open)).toEqual([])
  })
})

describe('useCommandBar with Library search', () => {
  function setup(on: boolean, edit: (state: ReturnType<typeof barState>) => void = () => {}) {
    const stub = stubClu({
      'command.syncIndex': () => ({ rev: 1, full: true, upserts: [], deletes: [] }),
      'command.suggest': (p) => ({ requestId: (p as { requestId: number }).requestId, items: [] }),
      'command.actions': () => [],
      'command.close': () => null,
      'download.files': (p) => ((p as { source: string }).source === 'downloads' ? [{ name: 'Invoice-Acme.pdf', size: 10, modifiedAt: Date.now(), kind: 'file' }] : []),
      'download.fileAct': () => null,
      'archive.list': () => ({ rows: [arch('a9', 'Old invoice', SPACE, Date.now())], nextCursor: null }),
      'archive.restore': () => null
    })
    window.clu = { ...stub.clu, layer: 'top', slot: null }
    const hook = renderHook(() => useCommandBar(WIN))
    const state = barState()
    state.settings.global = { ...state.settings.global, 'ai.askRow': false, 'beta.librarySearch': on }
    edit(state)
    act(() => stub.push({ kind: 'snapshot', rev: state.rev, state }))
    return { calls: stub.calls, hook, bar: () => hook.result.current }
  }

  it('lists matching Library rows grouped by source and space, and opens a file from its row', async () => {
    const { calls, bar } = setup(true)
    act(() => bar().input('invoice', { insertedAtEnd: true, composing: false }))
    await waitFor(() => expect(bar().rows.filter((r) => r.group === 'library')).toHaveLength(2))
    const lib = bar().rows.filter((r) => r.group === 'library')
    expect(lib.map((r) => r.groupLabel)).toEqual(['Downloads', 'Home · Archived tabs'])
    expect(groups(bar().rows).filter((g) => g.group === 'library')).toHaveLength(2)
    expect(callsOf(calls, 'archive.list')).toContainEqual({ profileId: PROFILE, query: 'invoice', limit: 20 })
    act(() => bar().run(bar().rows.findIndex((r) => r.library?.kind === 'file')))
    expect(callsOf(calls, 'download.fileAct')).toEqual([{ source: 'downloads', name: 'Invoice-Acme.pdf', action: 'open' }])
    expect(bar().closing).toBe(true)
  })

  it('restores an archived tab from its row', async () => {
    const { calls, bar } = setup(true)
    act(() => bar().input('old invoice', { insertedAtEnd: true, composing: false }))
    await waitFor(() => expect(bar().rows.some((r) => r.library?.kind === 'archived')).toBe(true))
    act(() => bar().run(bar().rows.findIndex((r) => r.library?.kind === 'archived')))
    expect(callsOf(calls, 'archive.restore')).toEqual([{ archiveId: 'a9' }])
  })

  it.each([false, true])('keeps the rows identity across renders that change nothing (switch %s)', async (on) => {
    const { calls, hook, bar } = setup(on)
    act(() => bar().input('invoice', { insertedAtEnd: true, composing: false }))
    if (on) await waitFor(() => expect(bar().rows.some((r) => r.library?.kind === 'archived')).toBe(true))
    // Every answer in (suggestions included) before the render that changes nothing.
    await waitFor(() => expect(callsOf(calls, 'command.suggest').length).toBeGreaterThan(0))
    await act(async () => {})
    const rows = bar().rows
    hook.rerender()
    expect(bar().rows).toBe(rows)
  })

  it('never puts a Library row ahead of the contextual rows and the typed search', async () => {
    const { bar } = setup(true, (state) => {
      const folder = 'ffffffff-ffff-4fff-8fff-ffffffffffff'
      state.folders[folder] = { id: folder, spaceId: SPACE, name: 'Invoices', icon: null, collapsed: true, children: [] }
    })
    act(() => bar().input('invoice', { insertedAtEnd: true, composing: false }))
    await waitFor(() => expect(bar().rows.some((r) => r.group === 'library')).toBe(true))
    await waitFor(() => expect(bar().rows.some((r) => r.context)).toBe(true))
    const first = bar().rows.findIndex((r) => r.group === 'library')
    expect(first).toBeGreaterThan(0)
    expect(bar().rows.slice(0, first).every((r) => r.group === 'top' || r.context)).toBe(true)
    expect(bar().rows.slice(0, first).some((r) => r.result.kind === 'search')).toBe(true)
  })

  it('with the switch off reads no files, and an archived tab is a page row that restores it', async () => {
    const { calls, bar } = setup(false)
    act(() => bar().input('invoice', { insertedAtEnd: true, composing: false }))
    await waitFor(() => expect(bar().rows.some((r) => r.badge === 'Restore')).toBe(true))
    expect(bar().rows.map((r) => [r.group, r.title, r.badge])).toEqual([['top', 'invoice', undefined], ['history', 'Old invoice', 'Restore']])
    expect(callsOf(calls, 'download.files')).toEqual([])
    act(() => bar().run(1))
    expect(callsOf(calls, 'archive.restore')).toEqual([{ archiveId: 'a9' }])
    expect(bar().closing).toBe(true)
  })

  it('asks for no archived tabs in the bar that adds a pane', async () => {
    const { calls, bar } = setup(false, (state) => {
      const command = state.windows[WIN]?.command
      if (command) command.mode = 'split-add'
    })
    act(() => bar().input('invoice', { insertedAtEnd: true, composing: false }))
    await waitFor(() => expect(callsOf(calls, 'command.suggest').length).toBeGreaterThan(0))
    expect(callsOf(calls, 'archive.list')).toEqual([])
  })
})
