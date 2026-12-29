// Developer Mode strip: a site in Developer Mode (the Developer Mode row in Site controls;
// on by default for localhost and 127.0.0.1) shows this band above the page card instead of the toolbar's pill.
// On faint diagonal stripes of the space color: the
// red padlock (it opens Site controls) and the full URL (port, path and query) in a monospace font at the left, which a
// click edits; at the right, line icons in the
// space's dark tone, in groups split by thin separators: copy link | capture window, screenshot | console, network,
// inspect element | extensions, split.
import type { KeyboardEvent, MouseEvent, ReactNode } from 'react'
import { MINI_DEV_STRIP_H, miniPageRect } from '../../../shared/multitask'
import { CARD_INSET, toolbarBand } from '../../../shared/shell/layout'
import { devUrlText, isLoopbackUrl } from '../../../shared/shell/urlDisplay'
import { siteControlsPage } from '../../../shared/state/extensions'
import { clu } from '../../common/clu'
import { IconButton } from '../../common/IconButton'
import { invoke } from '../../common/invoke'
import { menuLight } from '../../common/menuChrome'
import { useCluState, useWindowId } from '../../common/useCluState'
import { useSwipeCover } from '../theme/swipeBlend'
import { CheckIcon } from '../shell/NavIcons'
import { useCopiedCheck } from '../shell/UrlPill'
import './devStrip.css'

type Tool = 'capture' | 'console' | 'network' | 'inspect'

const Icon = ({ children }: { children: ReactNode }) => (
  <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="1.6" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
    {children}
  </svg>
)
const LINK = 'M10.6 13.4a3.2 3.2 0 0 0 4.5 0l3.4-3.4a3.2 3.2 0 0 0-4.5-4.5l-1.3 1.3M13.4 10.6a3.2 3.2 0 0 0-4.5 0L5.5 14a3.2 3.2 0 0 0 4.5 4.5l1.3-1.3'
const CAMERA = 'M3 8.5A1.5 1.5 0 0 1 4.5 7h2.3l1.4-2h7.6l1.4 2h2.3A1.5 1.5 0 0 1 21 8.5v9a1.5 1.5 0 0 1-1.5 1.5h-15A1.5 1.5 0 0 1 3 17.5z'
const TERMINAL = 'M6.5 8.6l2.4 1.9-2.4 1.9M10.6 12.6h3.4'
const GLOBE = 'M12 3v18M12 3c-2.8 2.4-4.2 5.4-4.2 9s1.4 6.6 4.2 9M12 3c2.8 2.4 4.2 5.4 4.2 9s-1.4 6.6-4.2 9M3 12h18M4.3 7.5h15.4M4.3 16.5h15.4'
const CROSSHAIR_TICKS = 'M12 2.5v5M12 16.5v5M2.5 12h5M16.5 12h5'
const PUZZLE = 'M5 8h4.5a2.5 2.5 0 0 1 5 0H19v2.5a2.5 2.5 0 0 1 0 5V18h-4.5a2.5 2.5 0 0 1-5 0H5v-2.5a2.5 2.5 0 0 1 0-5z'
const SPLIT = 'M12 3.5v17'
const SHACKLE = 'M8 10.5V7.8a4 4 0 0 1 8 0v2.7'
const OPEN_SHACKLE = 'M8 10.5V7.8a4 4 0 0 1 7.6-1.7'
const TULIP = 'M10 9.4l1 1.1 1-1.5 1 1.5 1-1.1v1.9a2 2 0 0 1-4 0z'
const STEM = 'M12 13.2v3.4M12 15.6c-1-.2-1.7-.7-2.1-1.4M12 15.6c1-.2 1.7-.7 2.1-1.4'
// The framed picture's dotted fill: a grid inside the frame, clear of the flower.
const DOTS = [6, 8.4, 15.6, 18].flatMap((x) => [8, 10.7, 13.3, 16].map((y) => [x, y] as const))

type Security = 'secure' | 'local' | 'insecure'
const SECURITY_LABEL: Record<Security, string> = { secure: 'Secure connection', local: 'Local page on this Mac', insecure: 'Not secure' }

/** The padlock, open for a page over plain http. A page this Mac serves itself gets a computer instead: its http never
 *  leaves the Mac, so it is not the warning an open padlock is. */
const SecurityGlyph = ({ security }: { security: Security }) => security === 'local' ? (
  <svg viewBox="0 0 24 24" fill="none" stroke="currentColor" strokeWidth="2.2" strokeLinecap="round" strokeLinejoin="round" aria-hidden="true">
    <rect x="4" y="4" width="16" height="11.5" rx="2" />
    <path d="M2 20h20" />
  </svg>
) : (
  <Lock secure={security === 'secure'} />
)

const Lock = ({ secure }: { secure: boolean }) => (
  <svg viewBox="0 0 24 24" aria-hidden="true">
    <path d={secure ? SHACKLE : OPEN_SHACKLE} fill="none" stroke="currentColor" strokeWidth="2.2" strokeLinecap="round" />
    <rect x="5.5" y="10.5" width="13" height="10.5" rx="2" fill="currentColor" />
  </svg>
)

const rectOf = (e: MouseEvent<HTMLElement>) => {
  const r = e.currentTarget.getBoundingClientRect()
  return { x: r.x, y: r.y, width: r.width, height: r.height }
}

const editUrl = () => void invoke(clu().command.open({ mode: 'edit-url' }))

/** The URL as a button that edits it. */
const EDIT_URL = {
  role: 'button',
  tabIndex: 0,
  'aria-label': 'Edit URL',
  onClick: () => {
    // A drag over the URL selects text to copy; only a plain click edits.
    if (window.getSelection()?.isCollapsed !== false) editUrl()
  },
  onKeyDown: (e: KeyboardEvent) => {
    if (e.key !== 'Enter' && e.key !== ' ') return
    e.preventDefault()
    editUrl()
  }
} as const

const Group = ({ children }: { children: ReactNode }) => <div className="clu-dev-strip-group">{children}</div>

/** The front page when its site is in Developer Mode, else null. */
export function useDevStripPage(windowId: string) {
  const id = useCluState((s) => {
    const page = siteControlsPage(s, windowId)
    if (!page?.site || !page.devMode) return null
    // The browser reserves the band for the strip right after the page turns up in state. Until then there is no room
    // for it, and it would draw over the window's top edge.
    const w = s.windows[windowId]
    const rect = w?.shell.layout.pageRect
    if (w?.mini) return rect && rect.y >= miniPageRect({ width: 0, height: 0 }, w.mini.confirming, true).y ? page.id : null
    return rect && toolbarBand(rect).height > CARD_INSET ? page.id : null
  })
  // A Mini window's page has no row.
  const url = useCluState((s) => (id ? (s.tabs[id]?.url ?? siteControlsPage(s, windowId)?.url) : undefined))
  const security = useCluState((s) => (id ? s.tabs[id]?.security : undefined))
  if (!id) return null
  const shown = url ?? ''
  const secure = security === 'secure' || (security === undefined && shown.startsWith('https:'))
  return { id, url: shown, security: (secure ? 'secure' : isLoopbackUrl(shown) ? 'local' : 'insecure') satisfies Security as Security }
}

/** `mini`: in a Mini window, right above the page at `rect`. It leaves out what needs a sidebar or a space: Extensions
 *  (they are in Site controls there), Split and editing the URL. */
export function DevStrip({ rect, mini = false }: { rect: { x: number; y: number; width: number }; mini?: boolean }) {
  const windowId = useWindowId() ?? ''
  const page = useDevStripPage(windowId)
  // The strip is its page's, so it fades with the page through a swipe (--page-fade) and stays
  // out while the page a swipe switched to waits for its first paint, then comes in with it.
  const swiping = useSwipeCover()
  const held = useCluState((s) => s.windows[windowId]?.pageHeld === true)
  const { copied, mark } = useCopiedCheck()
  if (!page) return null
  const copy = async () => {
    const r = await invoke(clu().command.copyUrl({ tabId: page.id }))
    if (r.ok && r.value.copied) mark()
  }
  const tool = (t: Tool) => void invoke(clu().siteControls.devTool({ tool: t }))
  const band = mini ? { top: rect.y - MINI_DEV_STRIP_H, height: MINI_DEV_STRIP_H } : toolbarBand(rect)
  const inset = mini ? 0 : Math.min(CARD_INSET, band.height)
  // Every size in the strip is a ratio of its height (the band below the card inset), as measured on the design.
  const vars = { '--dev-inset': `${inset}px`, '--dev-h': `${Math.max(0, band.height - inset)}px` }
  return (
    <div className="clu-toolbar clu-dev-strip" data-shell="dev-strip" role="toolbar" aria-label="Developer Mode" data-swiping={swiping || undefined} data-held={held || undefined} style={{ left: rect.x, width: rect.width, ...band, ...vars }}>
      <div className="clu-dev-strip-url" title={page.url}>
        {/* As in the sidebar's pill: the glyph opens Site controls and the URL is edited in the command bar. */}
        <IconButton
          aria-label={`Site controls. ${SECURITY_LABEL[page.security]}`}
          className="clu-dev-strip-lock"
          data-security={page.security}
          onClick={(e) => void invoke(clu().siteControls.open({ anchor: rectOf(e) }))}
        >
          <SecurityGlyph security={page.security} />
        </IconButton>
        <span className="clu-dev-strip-text" data-dev-url {...(mini ? {} : EDIT_URL)}>
          {devUrlText(page.url)}
        </span>
      </div>
      <div className="clu-dev-strip-tools">
        <Group>
          <IconButton aria-label="Copy link" data-copied={copied > 0 || undefined} onClick={() => void copy()}>
            {copied ? (
              <CheckIcon key={copied} className="clu-copied-check" />
            ) : (
              <Icon>
                <path d={LINK} />
              </Icon>
            )}
          </IconButton>
        </Group>
        <Group>
          <IconButton aria-label="Capture window" data-dev-tool="capture" onClick={() => tool('capture')}>
            <Icon>
              <rect x="2.5" y="5" width="19" height="14" rx="2" />
              <g fill="currentColor" stroke="none" opacity="0.6">
                {DOTS.map(([x, y]) => (
                  <circle key={`${x}-${y}`} cx={x} cy={y} r="0.6" />
                ))}
              </g>
              <path d={TULIP} fill="currentColor" stroke="none" />
              <path d={STEM} strokeWidth="1.2" />
            </Icon>
          </IconButton>
          <IconButton aria-label="Screenshot" onClick={() => void invoke(clu().siteControls.screenshot())}>
            <Icon>
              <path d={CAMERA} />
              <circle cx="12" cy="13" r="3.6" />
              <circle cx="17.6" cy="9.6" r="0.5" fill="currentColor" />
            </Icon>
          </IconButton>
        </Group>
        <Group>
          <IconButton aria-label="Console" data-dev-tool="console" onClick={() => tool('console')}>
            <Icon>
              <rect x="2.5" y="5" width="19" height="14" rx="2.5" />
              <path d={TERMINAL} />
            </Icon>
          </IconButton>
          <IconButton aria-label="Network" data-dev-tool="network" onClick={() => tool('network')}>
            <Icon>
              <circle cx="12" cy="12" r="9" />
              <path d={GLOBE} strokeWidth="1.3" />
            </Icon>
          </IconButton>
          <IconButton aria-label="Inspect element" data-dev-tool="inspect" onClick={() => tool('inspect')}>
            <Icon>
              <circle cx="12" cy="12" r="6.5" />
              <path d={CROSSHAIR_TICKS} />
            </Icon>
          </IconButton>
        </Group>
        {mini ? null : (
          <Group>
            <IconButton aria-label="Extensions" onClick={(e) => void invoke(clu().extensions.openMenu({ anchor: rectOf(e) }))}>
              <Icon>
                <path d={PUZZLE} />
              </Icon>
            </IconButton>
            <IconButton aria-label="Split" onClick={(e) => void invoke(clu().tabs.openMenu({ menu: 'split', anchor: rectOf(e), light: menuLight() }))}>
              <Icon>
                <rect x="6.5" y="3.5" width="11" height="17" rx="2" />
                <path d={SPLIT} />
              </Icon>
            </IconButton>
          </Group>
        )}
      </div>
    </div>
  )
}
