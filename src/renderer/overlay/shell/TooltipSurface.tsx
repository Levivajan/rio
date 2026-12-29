// The frame's tooltip pill, drawn here so the page card never covers it: the passive view is the pill plus
// its shadow margin, placed where the frame laid the pill out (shell.tooltip). Never focused and takes no pointer input.
import type { SurfaceProps } from '../core/types'
import { TIP_MARGIN, TooltipBody } from '../../common/Tooltip'

export function TooltipSurface({ instance }: SurfaceProps) {
  const p = (instance.props ?? {}) as { label?: unknown; chip?: unknown; detail?: unknown; keys?: unknown; above?: unknown; closing?: unknown }
  if (typeof p.label !== 'string' || !p.label) return null
  const keys = Array.isArray(p.keys) ? p.keys.filter((k): k is string => typeof k === 'string') : []
  const text = (v: unknown) => (typeof v === 'string' && v ? v : undefined)
  const detail = text(p.detail)
  return (
    <span
      role="tooltip"
      className="clu-tooltip"
      style={{ position: 'relative', left: 0, top: 0, margin: TIP_MARGIN }}
      data-placed="overlay"
      data-above={p.above === true || undefined}
      data-detail={detail ? true : undefined}
      data-closing={p.closing === true || undefined}
    >
      <TooltipBody label={p.label} chip={text(p.chip)} detail={detail} keys={keys} />
    </span>
  )
}
