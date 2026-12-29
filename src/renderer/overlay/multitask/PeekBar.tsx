// The Peek's bar, the top 32 px of the card: Back, Forward, Reload (Stop
// on a slow load), the site with its path dimmed, the blocked pop-ups sign when there are any, and Copy link. The Peek page sits below it. The browser gives the
// keyboard back to the page after every press here.
import type { ReactNode } from 'react'
import { displayHostname } from '../../../shared/command/normalize'
import type { PeekNavAction } from '../../../shared/multitask'
import { clu } from '../../common/clu'
import { IconButton } from '../../common/IconButton'
import { BackIcon, ForwardIcon } from '../../common/icons'
import { useSlowLoad } from '../../common/useSlowLoad'
import { BlockedPopupsSign } from '../../ui/shell/BlockedPopupsSign'
import { CopyLinkIcon, StopIcon, ToolbarReloadIcon } from '../../ui/shell/NavIcons'
import './peek-bar.css'

/** The bar's height; the browser lays the page out below it (CluPeek::kBarHeight). */
export const PEEK_BAR = 32

/** The site as the bar shows it: the host, then the port, path and query dimmed; never the user info, which could pose as
 *  the host. A URL that is not http(s) shows whole. */
export function peekSite(url: string): { host: string; rest: string } {
  if (!url || url === 'about:blank') return { host: '', rest: '' }
  let parsed: URL
  try {
    parsed = new URL(url)
  } catch {
    return { host: url, rest: '' }
  }
  if (!/^https?:$/.test(parsed.protocol)) return { host: url, rest: '' }
  const path = `${parsed.pathname}${parsed.search}${parsed.hash}`
  return { host: displayHostname(parsed.hostname), rest: `${parsed.port ? `:${parsed.port}` : ''}${path === '/' ? '' : path}` }
}

function BarButton({ label, onClick, disabled, children }: { label: string; onClick: () => void; disabled?: boolean; children: ReactNode }) {
  return (
    <IconButton aria-label={label} disabled={disabled} className="clu-peek-bar-button" onClick={onClick}>
      {children}
    </IconButton>
  )
}

export function PeekBar({ tabId, url, canGoBack, canGoForward, loading }: { tabId: string | null; url: string; canGoBack: boolean; canGoForward: boolean; loading: boolean }) {
  const nav = (action: PeekNavAction) => () => void clu().peek.nav({ action })
  const site = peekSite(url)
  const stop = useSlowLoad('peek', loading)
  return (
    <div data-peek-bar role="toolbar" aria-label="Peek page" className="clu-peek-bar" style={{ height: PEEK_BAR }}>
      <div className="clu-peek-bar-nav">
        <BarButton label="Back" disabled={!canGoBack} onClick={nav('back')}>
          <BackIcon />
        </BarButton>
        <BarButton label="Forward" disabled={!canGoForward} onClick={nav('forward')}>
          <ForwardIcon />
        </BarButton>
        {stop ? (
          <BarButton label="Stop" onClick={nav('stop')}>
            <StopIcon width={13} height={13} />
          </BarButton>
        ) : (
          <BarButton label="Reload" onClick={nav('reload')}>
            <ToolbarReloadIcon width={15} height={15} />
          </BarButton>
        )}
      </div>
      <div data-peek-site className="clu-peek-bar-site" title={`${site.host}${site.rest}` || undefined}>
        <span>{site.host}</span>
        {site.rest ? <span className="clu-peek-bar-rest">{site.rest}</span> : null}
      </div>
      <div className="clu-peek-bar-end">
        <BlockedPopupsSign tabId={tabId} />
        <BarButton label="Copy link" onClick={() => void clu().peek.copyUrl({})}>
          <CopyLinkIcon width={14} height={14} />
        </BarButton>
      </div>
    </div>
  )
}
