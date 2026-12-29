// The sidebar toggle of the top row, and of the toolbar while the sidebar is hidden.
import { clu } from '../../common/clu'
import { IconButton } from '../../common/IconButton'
import { SidebarIcon } from './SidebarIcon'

export function SidebarToggle({ hidden }: { hidden: boolean }) {
  return (
    <IconButton aria-label={hidden ? 'Show sidebar' : 'Hide sidebar'} data-shell="sidebar-toggle" command="sidebar.toggle" onClick={() => void clu().shell.toggleSidebar()}>
      <SidebarIcon />
    </IconButton>
  )
}
