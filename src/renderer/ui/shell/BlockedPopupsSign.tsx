// The sign that the page asked for pop-ups and did not get them (PopupBlockerTabHelper, tabs[id].blockedPopups), in the URL
// field and in the Mini window toolbar.
// It stays while there are any, unlike the field's other buttons, and opens the list with Open and Always Allow.
import { blockedPopupsOf } from '../../../shared/state/extensions'
import { clu } from '../../common/clu'
import { IconButton } from '../../common/IconButton'
import { invoke } from '../../common/invoke'
import { useCluState, useWindowId } from '../../common/useCluState'

export function BlockedPopupsSign({ tabId }: { tabId: string | null }) {
  const windowId = useWindowId() ?? ''
  const count = useCluState((s) => blockedPopupsOf(s, windowId, tabId).length)
  const open = useCluState((s) => s.windows[windowId]?.overlay.surfaces.some((o) => o.surface === 'blocked-popups') ?? false)
  if (!tabId || count === 0) return null
  return (
    <span className="clu-url-sign">
      <IconButton
        aria-label={count === 1 ? 'Pop-up blocked' : `${count} pop-ups blocked`}
        aria-haspopup="dialog"
        aria-expanded={open}
        className="clu-url-action"
        data-shell="blocked-popups"
        onClick={(e) => {
          const r = e.currentTarget.getBoundingClientRect()
          void invoke(clu().siteControls.openPopups({ tabId, anchor: { x: r.x, y: r.y, width: r.width, height: r.height } }))
        }}
      >
        {/* A window behind a window, with a bar across. */}
        <svg width="16" height="16" viewBox="0 0 16 16" fill="none" stroke="currentColor" strokeWidth="1.4" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
          <path d="M5.5 4V3a1 1 0 0 1 1-1h6.5a1 1 0 0 1 1 1v5.5a1 1 0 0 1-1 1h-1" />
          <rect x="2" y="5.5" width="8.5" height="8" rx="1.2" />
          <path d="m4.4 11.6 3.7-4.2" />
        </svg>
      </IconButton>
    </span>
  )
}
