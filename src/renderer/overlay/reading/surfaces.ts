// Overlay surfaces of Reader and page translation.
import type { SurfaceRegistry } from '../core/types'
import { ReaderLookPopover } from './ReaderLookPopover'
import { TranslatePopover } from './TranslatePopover'

export const surfaces: SurfaceRegistry = { 'reader-look': ReaderLookPopover, translate: TranslatePopover }
