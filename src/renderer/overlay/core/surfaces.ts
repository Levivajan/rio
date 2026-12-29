// Core overlay surfaces. Modules register theirs in src/renderer/overlay/<module>/surfaces.ts.
import { ConfirmSurface } from './Confirm'
import { MenuSurface } from './Menu'
import { ToastSurface } from './Toast'
import type { SurfaceRegistry } from './types'

export const surfaces: SurfaceRegistry = {
  toast: ToastSurface,
  menu: MenuSurface,
  confirm: ConfirmSurface
}
