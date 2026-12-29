// Toolbar mode: View > Show Toolbar (⇧⌘D) puts the URL bar across the top of the page.
// The band spans the page card's width right above it (toolbarBand in layout.ts) and drags the window; its field is the URL
// pill, 30 tall and centered on the top row's line. With the sidebar hidden its row's toggle, back, forward and reload
// are gone too, so the band shows them before the field. Absent while the mode is off or in focus mode. A page in Developer
// Mode takes the band for the Developer Mode strip instead.
import { useCluState, useWindowId } from '../../common/useCluState'
import { toolbarBand } from '../../../shared/shell/layout'
import { DevStrip, useDevStripPage } from '../extensions/DevStrip'
import { NavButtons } from './NavButtons'
import { SidebarToggle } from './SidebarToggle'
import { UrlPill } from './UrlPill'

export function Toolbar() {
  const windowId = useWindowId() ?? ''
  const focus = useCluState((s) => !!s.windows[windowId]?.shell.focusMode)
  const shown = useCluState((s) => !!s.windows[windowId]?.shell.toolbar)
  const dev = useDevStripPage(windowId) !== null
  const controls = useCluState((s) => !!s.windows[windowId]?.shell.sidebar.hidden)
  // In split view each pane has its own back, forward and reload, as in the top row.
  const split = useCluState((s) => (s.windows[windowId]?.splitView?.panes.length ?? 0) > 1)
  const rect = useCluState((s) => s.windows[windowId]?.shell.layout.pageRect)
  if (focus || !rect || (!shown && !dev)) return null
  if (dev) return <DevStrip rect={rect} />
  return (
    <div className="clu-toolbar" data-shell="toolbar" data-controls={controls ? (split ? 'toggle' : 'all') : undefined} style={{ left: rect.x, width: rect.width, ...toolbarBand(rect) }}>
      {controls ? (
        <div className="clu-toolbar-nav" data-shell="toolbar-nav">
          <SidebarToggle hidden />
          {split ? null : <NavButtons />}
        </div>
      ) : null}
      <UrlPill placement="toolbar" />
    </div>
  )
}
