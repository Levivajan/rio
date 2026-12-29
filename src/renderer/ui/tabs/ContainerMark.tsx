// The mark of a tab's container on its row or tile: a bar in the container's color, with the name for screen readers and
// on hover. A tab in the profile's own data shows nothing, and so does one whose container is gone.
import type { TabState } from '../../../shared/state'
import { useCluState } from '../../common/useCluState'
import './groups.css'

export function ContainerMark({ tab, className = 'clu-row-container' }: { tab: Pick<TabState, 'containerId' | 'profileId'>; className?: string }) {
  const container = useCluState((s) => (tab.containerId ? (s.containers[tab.profileId]?.find((c) => c.id === tab.containerId) ?? null) : null))
  if (!container) return null
  return <span className={className} role="img" aria-label={`In container ${container.name}`} title={container.name} data-container={container.id} data-group-color={container.color} />
}
