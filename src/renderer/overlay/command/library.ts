// Library search in the command bar (beta "Search the Library", beta.librarySearch). Downloads, screenshots and the
// active profile's archived tabs that match the query join the list as Library rows under one header per source,
// archived tabs headed by the space they came from ("Work · Archived tabs"). Files live in the Mac's folders, which
// no space owns, so they head as "Downloads" and "Screenshots". With the switch off no file is read, and the archived
// tabs that match show as page rows after the history, with a Restore badge.
import { useEffect, useMemo, useState } from 'react'
import type { ArchiveRow } from '../../../shared/ipc/archive'
import type { LibraryFile, LibrarySource } from '../../../shared/ipc/capabilities'
import type { Json } from '../../../shared/types'
import { MAX_SUGGEST_QUERY } from '../../../shared/command/limits'
import { urlTextOf } from '../../../shared/command/match'
import { normalizeForDedupe } from '../../../shared/url'
import { cleanFiles } from '../../ui/archive/libraryModel'
import { clu } from '../../common/clu'
import { invoke } from '../../common/invoke'

/** The beta switch (registered in settings.ts, default false). */
export const LIBRARY_SEARCH_KEY = 'beta.librarySearch'
export const librarySearchOn = (global: Readonly<Record<string, Json | undefined>> | undefined): boolean => global?.[LIBRARY_SEARCH_KEY] === true

/** Library rows next to other results, and the shortest query that searches. */
export const MAX_LIBRARY_ROWS = 3
export const MIN_LIBRARY_QUERY = 2
const ARCHIVE_LIMIT = 20
const ARCHIVE_DEBOUNCE_MS = 60

/** What a Library row opens: a file in its folder (by bare name), or an archived tab to restore. */
export type LibraryHit = { kind: 'file'; source: LibrarySource; name: string } | { kind: 'archived'; archiveId: string }

export interface LibraryRow {
  key: string
  title: string
  /** The header the row sits under. */
  label: string
  /** The short date at the row's end ("Oct 31", "2 weeks ago"). */
  when: string
  hit: LibraryHit
}

const SOURCE_LABEL: Record<LibrarySource, string> = { downloads: 'Downloads', media: 'Screenshots' }
const DAY = 86_400_000

/** "Today", "Yesterday", "3 days ago", "2 weeks ago" within a month, else "Oct 31" (with the year when not this one). */
export function shortWhen(at: number, now = Date.now()): string {
  if (!Number.isFinite(at) || at <= 0) return ''
  const days = Math.floor((now - at) / DAY)
  if (days < 1) return 'Today'
  if (days < 2) return 'Yesterday'
  if (days < 7) return `${days} days ago`
  if (days < 30) return `${Math.floor(days / 7)} ${days < 14 ? 'week' : 'weeks'} ago`
  const d = new Date(at)
  const sameYear = d.getFullYear() === new Date(now).getFullYear()
  return d.toLocaleDateString('en-US', sameYear ? { month: 'short', day: 'numeric' } : { month: 'short', day: 'numeric', year: 'numeric' })
}

/** Every word of the query appears in the text, ignoring case. */
function matches(words: readonly string[], ...texts: string[]): boolean {
  const hay = texts.join(' ').toLowerCase()
  return words.every((w) => hay.includes(w))
}

export function queryWords(query: string): string[] {
  const q = query.trim().slice(0, MAX_SUGGEST_QUERY).toLowerCase()
  return q.length < MIN_LIBRARY_QUERY ? [] : q.split(/\s+/).filter(Boolean)
}

/**
 * The Library rows for `query`, at most MAX_LIBRARY_ROWS: files newest first, then archived tabs newest first,
 * each source's rows kept together so every header shows once. Junk rows (no name, no id) are skipped.
 */
export function libraryRows(
  query: string,
  files: Readonly<Record<LibrarySource, readonly LibraryFile[]>>,
  archived: readonly ArchiveRow[],
  spaceName: (spaceId: string | null) => string | null,
  now = Date.now()
): LibraryRow[] {
  const words = queryWords(query)
  if (words.length === 0) return []
  const out: LibraryRow[] = []
  for (const source of ['downloads', 'media'] as const) {
    for (const f of files[source]) {
      if (!f.name || !matches(words, f.name)) continue
      out.push({ key: `library:${source}:${f.name}`, title: f.name, label: SOURCE_LABEL[source], when: shortWhen(f.modifiedAt, now), hit: { kind: 'file', source, name: f.name } })
    }
  }
  const byLabel = new Map<string, LibraryRow[]>()
  for (const a of [...archived].sort((x, y) => y.archivedAt - x.archivedAt)) {
    if (!a.id || !matches(words, a.title ?? '', a.url ?? '')) continue
    const space = spaceName(a.spaceId)
    const label = space ? `${space} · Archived tabs` : 'Archived tabs'
    const row: LibraryRow = { key: `library:archived:${a.id}`, title: a.title || a.url, label, when: shortWhen(a.archivedAt, now), hit: { kind: 'archived', archiveId: a.id } }
    byLabel.set(label, [...(byLabel.get(label) ?? []), row])
  }
  for (const rows of byLabel.values()) out.push(...rows)
  return out.slice(0, MAX_LIBRARY_ROWS)
}

/** Opens a Library row: the file in its default app, or the archived tab back in its space. */
export function openLibraryHit(hit: LibraryHit): void {
  if (hit.kind === 'file') void clu().download.fileAct({ source: hit.source, name: hit.name, action: 'open' })
  else void clu().archive.restore({ archiveId: hit.archiveId })
}

/** Archived page rows next to other results (the switch off). */
export const MAX_ARCHIVED_ROWS = 2

export interface ArchivedPage { archiveId: string; url: string; title: string; norm: string }

/** The archived tabs matching the query, newest first and one per address, without the pages in `open` (their tab is
 *  the row for them). */
export function archivedPages(query: string, archived: readonly ArchiveRow[], open: { has(norm: string): boolean }): ArchivedPage[] {
  const words = queryWords(query)
  const out: ArchivedPage[] = []
  if (words.length === 0) return out
  const seen = new Set<string>()
  for (const a of [...archived].sort((x, y) => y.archivedAt - x.archivedAt)) {
    if (!a.id || !a.url || !matches(words, a.title ?? '', a.url)) continue
    const norm = normalizeForDedupe(a.url)
    if (open.has(norm) || seen.has(norm)) continue
    seen.add(norm)
    out.push({ archiveId: a.id, url: a.url, title: a.title || urlTextOf(a.url), norm })
    if (out.length === MAX_ARCHIVED_ROWS) break
  }
  return out
}

const NO_FILES: Readonly<Record<LibrarySource, readonly LibraryFile[]>> = { downloads: [], media: [] }
const NO_ARCHIVED: readonly ArchiveRow[] = []

/**
 * The Library's files (read once per session, `on.files`) and the archived tabs matching the query (asked after a short
 * pause, only the newest answer kept, `on.archived`), while a session is open.
 */
export function useLibrarySearch({ files: filesOn, archived: archivedOn }: { files: boolean; archived: boolean }, sessionId: string | null, profileId: string | null, query: string) {
  const [files, setFiles] = useState(NO_FILES)
  const [archived, setArchived] = useState(NO_ARCHIVED)
  useEffect(() => {
    setFiles(NO_FILES)
    if (!filesOn || !sessionId) return
    let live = true
    void Promise.all(
      (['downloads', 'media'] as const).map((source) => invoke(clu().download.files({ source })).then((r) => (r.ok && Array.isArray(r.value) ? cleanFiles(r.value) : [])))
    ).then(([downloads = [], media = []]) => {
      if (live) setFiles({ downloads, media })
    })
    return () => {
      live = false
    }
  }, [filesOn, sessionId])
  const q = queryWords(query).join(' ')
  useEffect(() => {
    if (!archivedOn || !sessionId || !profileId || !q) {
      setArchived(NO_ARCHIVED)
      return
    }
    let live = true
    const timer = setTimeout(() => {
      void invoke(clu().archive.list({ profileId, query: q, limit: ARCHIVE_LIMIT })).then((r) => {
        if (live) setArchived(r.ok && Array.isArray(r.value?.rows) ? r.value.rows : NO_ARCHIVED)
      })
    }, ARCHIVE_DEBOUNCE_MS)
    return () => {
      live = false
      clearTimeout(timer)
    }
  }, [archivedOn, sessionId, profileId, q])
  // One identity per answer: the bar's rows (and the picker's layout effect after them) depend on it.
  return useMemo(() => ({ files, archived }), [files, archived])
}
