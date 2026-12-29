// File ▸ Capture with Background: what the captured page sits on. The
// browser draws it (chromium/clu/browser/ui/webui/clu_framed_picture.h); the dialog keeps the last choice in the
// setting capture.frame.
import { int, z } from './schema'
import type { Json } from './types'

export const CAPTURE_FRAME_KEY = 'capture.frame'
export const CAPTURE_BACKGROUNDS = ['site', 'color', 'wallpaper'] as const
export type CaptureBackground = (typeof CAPTURE_BACKGROUNDS)[number]

/** `hue` in degrees is the picked color's, for 'color'; `mark` is the line "Captured with Rio" under the page. */
export type CaptureLook = { background: CaptureBackground; hue: number; mark: boolean }
export const DEFAULT_CAPTURE_LOOK: CaptureLook = { background: 'site', hue: 225, mark: false }

export const captureLook = () => z.object({ background: z.enum(CAPTURE_BACKGROUNDS), hue: int(0, 359), mark: z.boolean() }).strict()

export interface CapturePreview {
  /** A data: URL; '' when it could not be drawn. */
  image: string
  /** False when the wallpaper was asked for and Rio cannot read it: the site's color stands in. */
  wallpaper: boolean
}

export const isCaptureLook = (v: unknown): v is CaptureLook => captureLook().safeParse(v).success
export const captureLookOf = (value: Json | undefined): CaptureLook => (isCaptureLook(value) ? value : DEFAULT_CAPTURE_LOOK)
