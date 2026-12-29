import { describe, expect, it } from 'vitest'
import { listNote } from './FilterListsSection'

const entry = { url: 'https://lists.example/a.txt', name: 'A', on: true }
const status = { url: entry.url, state: 'ok' as const, filters: 4212, updatedAt: Date.UTC(2026, 10, 8, 12) }

describe('listNote', () => {
  it('says how a list does', () => {
    expect(listNote({ ...entry, on: false }, status)).toBe('Off')
    expect(listNote(entry, undefined)).toBe('Reading the list…')
    expect(listNote(entry, { ...status, state: 'loading' })).toBe('Reading the list…')
    expect(listNote(entry, { ...status, updatedAt: null })).toBe('Reading the list…')
    expect(listNote(entry, status)).toMatch(/^4,212 filters, from .*8/)
    expect(listNote(entry, { ...status, filters: 1 })).toMatch(/^1 filter,/)
  })
  it('says when it cannot be read, or updated', () => {
    expect(listNote(entry, { ...status, state: 'failed', filters: 0, updatedAt: null })).toMatch(/can’t read/)
    expect(listNote(entry, { ...status, state: 'failed' })).toMatch(/^Couldn’t be updated\. 4,212 filters in use/)
  })
})
