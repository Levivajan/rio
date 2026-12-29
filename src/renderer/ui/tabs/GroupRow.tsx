// The header row of a tab group: a dot in the group's color, the name in semibold, how
// many tabs a closed group holds, and a close button under the pointer that closes the group's tabs. A click opens or
// closes the group, a double-click or its menu renames it, and a press past 4 px drags the group whole.
import { useRef } from 'react'
import { groupTabs } from '../../../shared/groups'
import type { TabGroupState } from '../../../shared/state'
import { clu } from '../../common/clu'
import { CloseIcon } from '../../common/icons'
import { IconButton } from '../../common/IconButton'
import { TreeRow } from '../../common/TreeRow'
import { useCluState } from '../../common/useCluState'
import { indent } from './FolderRow'
import { folderPeekCancel } from './folderPeek'
import { hoverLeave } from './hoverCard'
import { RenameField } from './RenameField'
import { openGroupMenu, setRenaming, useRenaming } from './renaming'
import { rowHoverEnter, rowHoverLeave, rowHoverReset } from './rowHover'
import { pressRow } from './useSidebarDrag'
import './groups.css'

export function GroupRow({ group, level, dragEnabled = true }: { group: TabGroupState; level: number; dragEnabled?: boolean }) {
  const count = useCluState((s) => groupTabs(s, group.id).length)
  const renaming = useRenaming(group.id)
  const setCollapsed = (collapsed: boolean) => void clu().groups.update({ groupId: group.id, collapsed })
  // A double-click renames: its first click toggled, the second is ignored, and the group goes back as it was.
  const before = useRef(group.collapsed)
  const rename = (next: string | null) => {
    setRenaming(null)
    if (next && next !== group.name) void clu().groups.update({ groupId: group.id, name: next })
  }
  const tabs = `${count} ${count === 1 ? 'tab' : 'tabs'}`
  return (
    <TreeRow
      selected={false}
      level={level}
      expanded={!group.collapsed}
      aria-label={`${group.name}, tab group, ${tabs}`}
      data-group-id={group.id}
      data-group-color={group.color}
      data-collapsed={String(group.collapsed)}
      data-renaming={String(renaming)}
      className="clu-group-row"
      style={indent(level)}
      onClick={(e) => {
        if (e.detail > 1) return
        before.current = group.collapsed
        setCollapsed(!group.collapsed)
      }}
      onDoubleClick={() => {
        setCollapsed(before.current)
        setRenaming(group.id)
      }}
      onPointerEnter={(e) => {
        rowHoverEnter(e.currentTarget)
        folderPeekCancel()
      }}
      onPointerLeave={(e) => rowHoverLeave(e, () => undefined)}
      onPointerDown={(e) => {
        rowHoverReset()
        hoverLeave()
        if (dragEnabled) pressRow(e, group.id, [])
      }}
      onContextMenu={(e) => {
        e.preventDefault()
        void openGroupMenu(group.id, e.clientX, e.clientY)
      }}
      onKeyDown={(e) => {
        if (e.target !== e.currentTarget) return
        if (e.key === 'Enter' || (e.key === 'ArrowLeft' && !group.collapsed) || (e.key === 'ArrowRight' && group.collapsed)) setCollapsed(!group.collapsed)
      }}
    >
      <span className="clu-group-dot" aria-hidden="true" />
      {renaming ? <RenameField value={group.name} label="Group name" onDone={rename} /> : <span className="clu-row-title">{group.name}</span>}
      {group.collapsed && !renaming ? (
        <span className="clu-group-count" aria-hidden="true">
          {count}
        </span>
      ) : null}
      {renaming ? null : (
        <IconButton
          aria-label={`Close group, ${tabs}`}
          className="clu-row-close"
          data-close="group"
          tabIndex={-1}
          onPointerDown={(e) => e.stopPropagation()}
          onDoubleClick={(e) => e.stopPropagation()}
          onClick={(e) => {
            e.stopPropagation()
            void clu().groups.close({ groupId: group.id })
          }}
        >
          <CloseIcon />
        </IconButton>
      )}
    </TreeRow>
  )
}
