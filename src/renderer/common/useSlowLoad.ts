import { useEffect, useState } from 'react'

/** How long a page loads before reload turns into stop: a fast load never flashes ×, and the reload's turn plays out. */
export const STOP_DELAY_MS = 500

/** Whether the page `tabId` has been loading for STOP_DELAY_MS: the sidebar, the toolbar, the Mini window and the Peek. */
export function useSlowLoad(tabId: string | null, loading: boolean): boolean {
  const [slow, setSlow] = useState<string | null>(null)
  useEffect(() => {
    if (!loading || !tabId) return
    const timer = setTimeout(() => setSlow(tabId), STOP_DELAY_MS)
    return () => {
      clearTimeout(timer)
      setSlow(null)
    }
  }, [tabId, loading])
  return loading && slow !== null && slow === tabId
}
