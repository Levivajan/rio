// State fields of the data module.
import type { Json, ProfileId } from '../types'

export interface DataAppFields {
  dataHealth: { recovered: 'backup' | 'fresh' | 'newer' | 'unsaved' | null; persistent: boolean }
  import: { source: 'chrome' | 'arc' | 'browser'; phase: string; done: number; total: number; skipped: number; steps?: ImportStep[] } | null
}
/** One thing the running import brings, and how far it is; `count` is what came over so far. */
export interface ImportStep { id: string; state: 'waiting' | 'working' | 'done' | 'failed'; count: number }
export const defaultDataApp = (): DataAppFields => ({ dataHealth: { recovered: null, persistent: true }, import: null })

export interface DataTopFields {
  settings: { global: Record<string, Json>; byProfile: Record<ProfileId, Record<string, Json>> }
  historyRevision: number
}
export const defaultDataTop = (): DataTopFields => ({ settings: { global: {}, byProfile: {} }, historyRevision: 0 })
