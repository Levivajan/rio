import { useEffect, useRef } from 'react'
import { useCluState } from './useCluState'

/** Calls `onOpen` when the window's command bar opens after this mounted, so a popover doesn't stay above it. */
export function useCommandBarOpened(windowId: string, onOpen: () => void): void {
  const session = useCluState((s) => s.windows[windowId]?.command?.sessionId ?? null)
  const seen = useRef(session)
  useEffect(() => {
    if (session !== null && session !== seen.current) onOpen()
    seen.current = session
  }, [session, onOpen])
}
