// URL pill: the active tab's host only (no path, no www., no
// security glyph; data-security still marks http for the browser tests), a copy button (command.copyUrl strips tracking
// parameters and shows the "Copied Current URL" toast; the button shows a ✓ for a second after) and the extensions-owned SiteControlsButton slot, with Reader and Translate right of them (ReadingButtons). The two buttons show only while
// the pointer is over the sidebar or one of them has focus, fading in and out. Clicking the host edits the URL in the command bar. Loading shows above the page card
// (CardLoading), not in the pill. The profile's pinned extensions sit before the copy button (PinnedActions). While a Peek is open the pill shows the peeked page's host,
// and copies nothing (the copy acts on the tab). In toolbar mode (⇧⌘D) the pill leaves the sidebar for the
// toolbar above the page card, with the whole URL when Advanced's toolbar.fullUrl is on; a right-click on either opens the
// native address menu (AddressMenuItems).
import { fullUrlText, pillText, security } from '../../../shared/shell/urlDisplay'
import { SIDEBAR_WIDTH } from '../../../shared/shell/layout'
import { pillPlaceholder } from '../../../shared/shell/sidebarMetrics'
import { IconButton } from '../../common/IconButton'
import { menuLight } from '../../common/menuChrome'
import { useCluState, useWindowId } from '../../common/useCluState'
import { PIN_PITCH, PinnedActions, pinsThatFit } from '../extensions/PinnedActions'
import { SiteControlsButton } from '../extensions/SiteControlsButton'
import { ReaderButton, TranslateButton, useReadingShown } from '../reading/ReadingButtons'
import { AgentStop } from '../agent/AgentSheet'
import { useAgentHold } from '../agent/useAgent'
import { BlockedPopupsSign } from './BlockedPopupsSign'
import { CheckIcon, CopyLinkIcon } from './NavIcons'
import { clu } from '../../common/clu'
import { useEffect, useMemo, useState, type CSSProperties, type MouseEvent } from 'react'
import type { ActionButton } from '../../../shared/state/extensions'

const NO_ACTIONS: ActionButton[] = []
/** The sidebar pill's margins, 8 on each side. */
const PILL_MARGINS = 16

/** How long a copy button shows its ✓ after a copy. */
export const COPIED_CHECK_MS = 1000

/** A copy button's ✓: `copied` counts up from 1 while it shows, and a copy made meanwhile starts its second (and the
 *  check's drawing, keyed by the count) again. */
export function useCopiedCheck(): { copied: number; mark: () => void } {
  const [copied, setCopied] = useState(0)
  useEffect(() => {
    if (!copied) return
    const timer = setTimeout(() => setCopied(0), COPIED_CHECK_MS)
    return () => clearTimeout(timer)
  }, [copied])
  return { copied, mark: () => setCopied((n) => n + 1) }
}

/** Opens the address menu at the pointer: Copy URL, Capture…, Manage Extensions…, Show Full URL, Show as Toolbar. */
export function openAddressMenu(e: MouseEvent<HTMLElement>): void {
  e.preventDefault()
  void clu().tabs.openMenu({ menu: 'address', anchor: { x: Math.round(e.clientX), y: Math.round(e.clientY) }, light: menuLight() })
}

export function UrlPill({ placement = 'sidebar' }: { placement?: 'sidebar' | 'toolbar' }) {
  const windowId = useWindowId() ?? ''
  const toolbar = useCluState((s) => s.windows[windowId]?.shell.toolbar ?? false)
  const tabId = useCluState((s) => s.windows[windowId]?.activeTabId ?? null)
  const url = useCluState((s) => (tabId ? (s.tabs[tabId]?.url ?? '') : ''))
  const title = useCluState((s) => (tabId ? (s.tabs[tabId]?.title ?? '') : ''))
  const peek = useCluState((s) => s.windows[windowId]?.peek ?? null)
  const width = useCluState((s) => s.windows[windowId]?.shell.layout.sidebarRect.width ?? SIDEBAR_WIDTH)
  // Advanced, Show full URL when Toolbar is enabled: the toolbar's pill shows the whole URL.
  const fullUrl = useCluState((s) => s.settings.global['toolbar.fullUrl'] === true)
  const shown = peek?.url || url
  const shownTitle = peek ? peek.title : title
  const host = shown ? (placement === 'toolbar' && fullUrl ? fullUrlText(shown, shownTitle) : pillText(shown, shownTitle)) : ''
  const sec = shown ? security(shown) : 'internal'
  const agentHold = useAgentHold(tabId)
  // Reader and Translate act on the tab, so a peeked page shows neither, as with Copy URL.
  const shownReading = useReadingShown()
  const reading = host && !peek ? shownReading : null
  const resting = (reading?.reader === 'on' ? 1 : 0) + (reading?.translate ? 1 : 0)
  const hovering = reading?.reader === 'hover' ? 1 : 0
  const readingWidth = (resting + hovering) * PIN_PITCH
  const actions = useCluState((s) => s.windows[windowId]?.actionRow?.actions ?? NO_ACTIONS)
  const cardWidth = useCluState((s) => s.windows[windowId]?.shell.layout.pageRect.width ?? 0)
  // They act on the tab, as the copy button does, so a Peek hides them too.
  const pins = useMemo(
    () => (tabId && !peek ? actions.filter((a) => a.pinned).slice(0, pinsThatFit((placement === 'toolbar' ? cardWidth : width - PILL_MARGINS) - readingWidth, placement)) : NO_ACTIONS),
    [actions, tabId, peek, placement, cardWidth, width, readingWidth]
  )
  const { copied, mark } = useCopiedCheck()
  const copy = async (markdown: boolean) => {
    if (!tabId) return
    const r = await clu().command.copyUrl({ tabId, ...(markdown ? { format: 'markdown' as const } : {}) })
    if (r.ok && r.value.copied) mark()
  }
  if (toolbar !== (placement === 'toolbar')) return null
  const pillStyle = {
    ...(pins.length ? { '--pill-pins': `${pins.length * PIN_PITCH}px` } : {}),
    ...(readingWidth > 0 ? { '--reading-rest': resting, '--reading-hover': hovering } : {})
  } as CSSProperties
  return (
    <div className="clu-url-pill" data-shell="url-pill" data-placement={placement} data-security={sec} data-peek={peek ? true : undefined} data-agent={agentHold ? 'held' : undefined} data-reading={resting + hovering > 0 ? true : undefined} onContextMenu={openAddressMenu} style={pillStyle}>
      {peek ? null : <BlockedPopupsSign tabId={tabId} />}
      <button type="button" className="clu-url-host" data-shell="url-host" data-empty={!host} onClick={() => void clu().command.open({ mode: 'edit-url' })}>
        {host ? (
          host
        ) : (
          <>
            {/* With no page the pill shows a magnifier and a placeholder that grows with the width at 228. */}
            <svg className="clu-url-search-icon" width="12" height="12" viewBox="0 0 16 16" fill="none" stroke="currentColor" strokeWidth="1.8" strokeLinecap="round" aria-hidden="true">
              <circle cx="7" cy="7" r="5" />
              <path d="m10.75 10.75 3.5 3.5" />
            </svg>
            {pillPlaceholder(placement === 'toolbar' ? Number.MAX_SAFE_INTEGER : width)}
          </>
        )}
      </button>
      <PinnedActions actions={pins} />
      {host && !peek ? (
        <IconButton aria-label="Copy URL" altLabel="Copy URL as Markdown" className="clu-url-action clu-reveal" data-shell="copy-url" data-copied={copied > 0 || undefined} onClick={(e) => void copy(e.altKey)}>
          {copied ? <CheckIcon key={copied} className="clu-copied-check" /> : <CopyLinkIcon />}
        </IconButton>
      ) : null}
      <AgentStop tabId={tabId} />
      <span className="clu-url-slot clu-reveal" data-slot="site-controls">
        <SiteControlsButton />
      </span>
      {reading?.tabId && resting + hovering > 0 ? (
        <span className="clu-url-reading">
          {reading.reader ? <ReaderButton tabId={reading.tabId} on={reading.reader === 'on'} className={reading.reader === 'on' ? '' : 'clu-reveal'} /> : null}
          {reading.translate ? <TranslateButton status={reading.translate} /> : null}
        </span>
      ) : null}
    </div>
  )
}
