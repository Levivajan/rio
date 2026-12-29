// State fields of the platform module.

/**
 * Sparkle updates. `unavailable` means this build has no update feed (a dev build, or a
 * package made without one). `ready` stays until Clu relaunches: the update installs on quit or on Relaunch.
 */
export type UpdateStatus = 'unavailable' | 'idle' | 'checking' | 'downloading' | 'ready' | 'up-to-date' | 'error'
export interface UpdateState {
  status: UpdateStatus
  /** The update found or ready as the browser shows it, its short version and build ("158.0.8127.18"); null before one is found. */
  version: string | null
  /** Epoch ms of the last finished check, or null. */
  checkedAt: number | null
  /** The user closed the update card for this ready version; it still installs on quit. */
  dismissed: boolean
  /** Restart to update handed the update to the updater, which quits Rio into it; false again when that quit is cancelled. */
  installing: boolean
}
export const defaultUpdateState = (): UpdateState => ({ status: 'unavailable', version: null, checkedAt: null, dismissed: false, installing: false })

/** The crash card: the previous run of Rio quit unexpectedly and the user has not dismissed the card. */
export interface CrashNoticeState {
  show: boolean
  /** A crash report was written during that run, so the card offers Show crash report. */
  report: boolean
}

/** Whether Rio is a login item. `needs-approval`: the user turned it off in System Settings, and only they can allow it
 *  again. `unavailable`: this build does not run from an app bundle. */
export type OpenAtLogin = 'on' | 'off' | 'needs-approval' | 'unavailable'

export interface PlatformAppFields {
  openAtLogin: OpenAtLogin
  defaultBrowser: 'default' | 'not-default' | 'unavailable'
  update: UpdateState
  crashNotice: CrashNoticeState
}
export const defaultPlatformApp = (): PlatformAppFields => ({
  openAtLogin: 'unavailable',
  defaultBrowser: 'unavailable',
  update: defaultUpdateState(),
  crashNotice: { show: false, report: false }
})
