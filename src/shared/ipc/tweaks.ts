// Contract for the tweaks module.
import { captureLook, type CapturePreview } from '../captureFrame'
import { id, int, str, url, z } from '../schema'
import { tweakControls, type SiteTweak, type SiteTweakRow } from '../tweaks'
import { MAX_WATCH_LOOK_FOR, type WatchedPage } from '../watches'
import { defineCommand, out } from './define'

// Characters; main checks the 256 KiB byte cap per field (src/main/tweaks/validate.ts) and the envelope caps the total.
const MAX_CODE = 256 * 1024
// A stored site is whatever siteKey made of a URL (it accepts 32 KiB), so a junk long row can still be toggled and deleted.
const site = () => str(32 * 1024)

export const tweaksIpc = {
  'tweaks.get': defineCommand({ input: z.object({ tabId: id() }).strict(), output: out<SiteTweak | null>() }),
  'tweaks.save': defineCommand({ input: z.object({ tabId: id(), css: str(MAX_CODE), js: str(MAX_CODE), controls: tweakControls().optional() }).strict() }),
  'tweaks.previewCss': defineCommand({ input: z.object({ tabId: id(), css: str(MAX_CODE) }).strict() }),
  'tweaks.previewControls': defineCommand({ input: z.object({ tabId: id(), controls: tweakControls() }).strict() }),
  'tweaks.setEnabled': defineCommand({ input: z.object({ tabId: id(), enabled: z.boolean() }).strict() }),
  'tweaks.openEditor': defineCommand({ input: z.object({ tabId: id().optional() }).strict() }),
  'tweaks.startZap': defineCommand({ input: z.object({ tabId: id() }).strict() }),
  'tweaks.stopZap': defineCommand({ input: z.object({ tabId: id() }).strict() }),
  'tweaks.undoZap': defineCommand({ input: z.object({ tabId: id() }).strict() }),
  'tweaks.removeZap': defineCommand({ input: z.object({ tabId: id(), index: int(0, 10_000) }).strict() }),
  'tweaks.clearZaps': defineCommand({ input: z.object({ tabId: id() }).strict() }),
  'tweaks.list': defineCommand({
    input: z.object({ profileId: id() }).strict(),
    output: out<SiteTweakRow[]>(),
    // The Library's Site tweaks section lists them too; toggling and deleting stay in Settings.
    allow: ['internal:settings', 'ui']
  }),
  'tweaks.setEnabledForSite': defineCommand({ input: z.object({ profileId: id(), site: site(), enabled: z.boolean() }).strict(), allow: ['internal:settings'] }),
  'tweaks.deleteForSite': defineCommand({ input: z.object({ profileId: id(), site: site() }).strict(), allow: ['internal:settings'] }),
  // File ▸ Capture with Background: the open dialog's picture small, as chosen, and Copy, which closes the dialog. The
  // choices are the setting capture.frame (captureFrame.ts).
  'capture.preview': defineCommand({ input: captureLook(), output: out<CapturePreview>(), allow: ['overlay'] }),
  'capture.copy': defineCommand({ input: captureLook(), allow: ['overlay'] }),
  // Notify Me of Changes: a profile's watched pages. A page is its address in a container.
  'watches.list': defineCommand({ input: z.object({ profileId: id() }).strict(), output: out<WatchedPage[]>(), allow: ['internal:settings'] }),
  'watches.update': defineCommand({ input: z.object({ profileId: id(), url: url(), container: str(64), lookFor: str(MAX_WATCH_LOOK_FOR), every: int(15, 1440) }).strict(), allow: ['internal:settings'] }),
  'watches.remove': defineCommand({ input: z.object({ profileId: id(), url: url(), container: str(64) }).strict(), allow: ['internal:settings'] })
} as const
