// The settings of profiles other than the window's (settings.readProfile): state carries settings.byProfile for the
// window's own profile only, so the rest are asked for, kept here, and read again after a write and whenever the settings
// window comes back to the front (Chromium's own settings page may have changed them). It also holds each profile's
// list of search engines, which state carries for none.
import { useCallback, useEffect, useSyncExternalStore } from 'react'
import type { ProfileSettings } from '../../../../shared/ipc/data'
import type { Json } from '../../../../shared/types'
import { clu } from '../../../common/clu'
import { invoke } from '../../../common/invoke'

const read = new Map<string, ProfileSettings>()
const listeners = new Set<() => void>()
const subscribe = (fn: () => void) => {
  listeners.add(fn)
  return () => listeners.delete(fn)
}

/** Tests forget every profile between cases. */
export function resetProfileSettings(): void {
  read.clear()
  listeners.forEach((fn) => fn())
}

// The newest read of each profile: an older answer never replaces it.
const newest = new Map<string, number>()

/** Reads the profile's settings again. A profile that can't be read keeps what it had. */
export async function readProfileSettings(profileId: string): Promise<void> {
  const mine = (newest.get(profileId) ?? 0) + 1
  newest.set(profileId, mine)
  const r = await invoke(clu().settings.readProfile({ profileId }))
  if (newest.get(profileId) !== mine || !r.ok || !r.value || !Array.isArray(r.value.engines)) return
  read.set(profileId, r.value)
  listeners.forEach((fn) => fn())
}

export function useProfileSettings(profileId: string | null): ProfileSettings | null {
  useEffect(() => {
    if (!profileId) return
    const load = () => void readProfileSettings(profileId)
    load()
    window.addEventListener('focus', load)
    return () => window.removeEventListener('focus', load)
  }, [profileId])
  const get = useCallback(() => (profileId ? (read.get(profileId) ?? null) : null), [profileId])
  return useSyncExternalStore(subscribe, get, get)
}

/** The read value of a profile setting, or undefined before the read. */
export function profileValue(values: ProfileSettings | null, key: string): Json | undefined {
  if (key === 'search.engineId') return values?.engineId
  if (key === 'tabs.archiveAfterHours') return values?.archiveAfterHours
  return undefined
}
