// Open Rio at login (Settings, General, and onboarding's default-browser step). macOS keeps the choice, so the switch
// shows app.openAtLogin and never a value of its own: the user can change it in System Settings too.
import { useState } from 'react'
import type { OpenAtLogin } from '../../shared/state/platform'
import { clu } from './clu'
import { invoke } from './invoke'
import { useCluState } from './useCluState'

const NOTES: Partial<Record<OpenAtLogin | 'failed', string>> = {
  'needs-approval': 'Allow Rio in System Settings ▸ General ▸ Login Items.',
  unavailable: 'This copy of Rio can’t open at login. Move Rio to Applications first.',
  failed: 'macOS didn’t accept the change. Try again.'
}

/** `note` says what stands in the way, if anything; `failed` that macOS refused the last change. */
export function useOpenAtLogin(): { status: OpenAtLogin; note: string | undefined; failed: boolean; busy: boolean; set: (on: boolean) => Promise<void> } {
  const status = useCluState((s) => s.app.openAtLogin)
  const [failed, setFailed] = useState(false)
  const [busy, setBusy] = useState(false)
  const set = async (on: boolean) => {
    setBusy(true)
    const r = await invoke(clu().platform.setOpenAtLogin({ on }))
    setBusy(false)
    setFailed(!r.ok || r.value.status === 'failed')
  }
  return { status, note: NOTES[failed ? 'failed' : status], failed, busy, set }
}
