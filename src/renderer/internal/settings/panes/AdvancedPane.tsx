// Advanced: cards of switches with colored tiles
// (haptic feedback on reorder and on a space swipe, and the swipe itself; dragging the window by a page's top and by the sidebar; the full URL in the toolbar; picture in picture and Site tweaks everywhere, the
// Boosts-style switch), then the ad and tracker blocker on every site with its lists, the cookie banners and the user's own filters
// (the per-site switch stays in Site controls), then appearance and the default browser, dark websites, what closed folders, the player and the command bar show, Reader and page translation, the tweaks and the watched pages of each profile, the import from
// another browser, and a row of buttons at the foot: More Settings… opens Chromium's own settings,
// Reset Translated-site Prompts lets the translate bubble offer again on every site, and Export Data saves the sidebar
// as a Markdown file of links in Downloads. Window
// restore is in General, When Rio opens. There are no sound effects, Shared Quotes or theme data switches:
// Rio has no such behavior to drive.
import { useState } from 'react'
import { clu } from '../../../common/clu'
import { Button, Card, Row } from '../../../common/controls'
import { useCluState } from '../../../common/useCluState'
import { ImportSection } from '../../../settings-sections/data/import'
import { SettingSelect } from '../../../settings-sections/data/parts/fields'
import { ReaderSection, TranslationSection } from '../../../settings-sections/reading/ReadingSection'
import { SiteTweaksSection } from '../../../settings-sections/tweaks/SiteTweaks'
import { WatchedPagesSection } from '../../../settings-sections/tweaks/WatchedPages'
import { RECENT_TABS_KEY, THIS_SPACE_ONLY_KEY } from '../../../../shared/command/rank'
import { FOLDER_LOADED_TABS_KEY, FOLDER_SITE_ICONS_KEY } from '../../../../shared/tabs'
import { DarkWebsitesCard } from './DarkWebsitesCard'
import { APPEARANCE, DefaultBrowser } from './GeneralPane'
import { FilterListsSection } from './FilterListsSection'
import { MyFiltersSection } from './MyFiltersSection'
import { Heading, SwitchRow, type SwitchTile } from './parts'

const glyph = { width: 14, height: 14, viewBox: '0 0 16 16', 'aria-hidden': true } as const

// The design's SF Symbols, drawn as white glyphs: hand.tap.fill, ellipsis.rectangle, play.square, paintbrush.fill.
const TILES = {
  haptic: {
    tint: 'blue',
    glyph: (
      <svg {...glyph} fill="currentColor">
        <path d="M6.4 8.3V4a1.1 1.1 0 0 1 2.2 0v3.4l2.6.5c.9.2 1.5 1 1.4 1.9l-.4 2.6a1.9 1.9 0 0 1-1.9 1.6H8.2a2 2 0 0 1-1.6-.8L4.3 10.3a1 1 0 0 1 1.5-1.3z" />
        <path d="M4.3 5.4a3.4 3.4 0 0 1 6.4 0" fill="none" stroke="currentColor" strokeWidth="1.2" strokeLinecap="round" />
      </svg>
    )
  },
  swipe: {
    tint: 'blue',
    glyph: (
      <svg {...glyph} fill="none" stroke="currentColor" strokeWidth="1.5" strokeLinecap="round" strokeLinejoin="round">
        <path d="M2.4 8h11.2M5.4 5 2.4 8l3 3M10.6 5l3 3-3 3" />
      </svg>
    )
  },
  window: {
    tint: 'blue',
    glyph: (
      <svg {...glyph} fill="none" stroke="currentColor" strokeWidth="1.3">
        <rect x="2" y="3" width="12" height="10" rx="1.8" />
        <path d="M2.4 5.2h11.2" strokeWidth="2.2" />
      </svg>
    )
  },
  fullUrl: {
    tint: 'red',
    glyph: (
      <svg {...glyph} fill="none" stroke="currentColor" strokeWidth="1.3">
        <rect x="2" y="4.2" width="12" height="7.6" rx="1.8" />
        <circle cx="5.4" cy="8" r=".5" fill="currentColor" />
        <circle cx="8" cy="8" r=".5" fill="currentColor" />
        <circle cx="10.6" cy="8" r=".5" fill="currentColor" />
      </svg>
    )
  },
  pip: {
    tint: 'magenta',
    glyph: (
      <svg {...glyph} fill="none" stroke="currentColor" strokeWidth="1.3">
        <rect x="2.6" y="2.6" width="10.8" height="10.8" rx="2" />
        <path d="M6.6 5.6v4.8L10.4 8z" fill="currentColor" strokeLinejoin="round" />
      </svg>
    )
  },
  tweaks: {
    tint: 'magenta',
    glyph: (
      <svg {...glyph} fill="currentColor">
        <path d="M13.7 2.3a1 1 0 0 0-1.4 0L7.2 7.4l1.4 1.4 5.1-5.1a1 1 0 0 0 0-1.4z" />
        <path d="M6.3 8.4c-1.2 0-2.1.9-2.3 2.1-.1.9-.5 1.5-1.5 1.9 1.7 1.2 4.8 1 5.4-1.2.3-1.1-.3-2.3-1.6-2.8z" />
      </svg>
    )
  }
} satisfies Record<string, SwitchTile>

/** memory.sleepAfterMinutes. */
const SLEEP_AFTER = [
  { value: 30, label: 'After 30 minutes' },
  { value: 60, label: 'After 1 hour' },
  { value: 120, label: 'After 2 hours' },
  { value: 240, label: 'After 4 hours' },
  { value: 0, label: 'Never' }
] as const

/** The blocker everywhere. Its parts keep their values, dimmed, while the whole is off. */
function BlockerCard() {
  const off = useCluState((s) => s.settings.global['blocking.enabled'] === false)
  return (
    <Card>
      <SwitchRow settingKey="blocking.enabled" label="Block ads and trackers" note={off ? 'Off on every site.' : 'To turn it off for one site, use Site controls on that site.'} />
      <SwitchRow settingKey="blocking.ads" label="Ads" info="Uses EasyList. Also hides the empty spaces ads leave." disabled={off} />
      <SwitchRow settingKey="blocking.trackers" label="Trackers" info="Uses EasyPrivacy: analytics, tracking pixels and the like." disabled={off} />
      <SwitchRow settingKey="blocking.cookieBanners" label="Hide cookie banners" info="Hides the banners of common consent tools without answering them, so nothing is accepted for you. If a site stops working, turn blocking off for it in Site controls." disabled={off} />
    </Card>
  )
}

/** What the sidebar's closed folders and its player show. */
function SidebarCard() {
  const player = useCluState((s) => s.settings.global['player.sidebar'] !== false)
  return (
    <Card>
      <SwitchRow settingKey={FOLDER_LOADED_TABS_KEY} label="Keep loaded tabs in view in closed folders" />
      <SwitchRow settingKey={FOLDER_SITE_ICONS_KEY} label="Show site icons on closed folders" />
      <SwitchRow settingKey="player.sidebar" label="Show the player in the sidebar" note={player ? undefined : 'Tabs keep playing. Site controls and the tab’s menu still mute them.'} />
      <SwitchRow settingKey="player.spaceColor" label="Player in the space’s color" disabled={!player} />
    </Card>
  )
}

export function AdvancedPane() {
  const [note, setNote] = useState<{ text: string; error: boolean } | null>(null)
  const resetTranslate = async () => {
    const r = await clu().settings.resetTranslatePrompts()
    setNote(r.ok ? { text: 'Translate will offer again on every site.', error: false } : { text: 'The translate prompts could not be reset.', error: true })
  }
  const exportData = async () => {
    const r = await clu().settings.exportData()
    setNote(r.ok ? { text: `Saved “${r.value.file}” to Downloads.`, error: false } : { text: 'The export could not be saved to Downloads.', error: true })
  }
  return (
    <>
      <Card>
        <SwitchRow settingKey="tabs.reorderHaptic" label="Haptic feedback when reordering tabs" tile={TILES.haptic} />
        <SwitchRow settingKey="spaces.switchHaptic" label="Haptic feedback when switching spaces" tile={TILES.haptic} />
        <SwitchRow settingKey="spaces.swipe" label="Swipe in the sidebar to switch spaces and open the Library" tile={TILES.swipe} />
      </Card>
      <Card>
        <SwitchRow settingKey="window.dragByPageTop" label="Move the window by the top of a page" tile={TILES.window} />
        <SwitchRow settingKey="window.dragBySidebar" label="Move the window by the sidebar’s empty space" tile={TILES.window} />
      </Card>
      <Card>
        <SwitchRow settingKey="toolbar.fullUrl" label="Show full URL when Toolbar is enabled" tile={TILES.fullUrl} />
      </Card>
      <Card>
        <SwitchRow settingKey="general.autoPictureInPicture" label="Enable Picture in Picture when you leave a video tab" tile={TILES.pip} />
        <SwitchRow settingKey="tweaks.enabled" label="Enable Site tweaks on websites you visit" tile={TILES.tweaks} />
      </Card>
      <Card>
        <SettingSelect settingKey="appearance.mode" scope="global" label="Appearance" choices={APPEARANCE} />
        <DefaultBrowser />
      </Card>
      <Heading>Dark websites</Heading>
      <DarkWebsitesCard />
      <Heading>Sidebar</Heading>
      <SidebarCard />
      <Heading>Command bar</Heading>
      <Card>
        <SwitchRow settingKey={RECENT_TABS_KEY} label="Show recent tabs before you type" />
        <SwitchRow settingKey={THIS_SPACE_ONLY_KEY} label="Find only tabs of the space you are in" note="Favorites are always found." />
      </Card>
      <Heading>Memory</Heading>
      <Card>
        <SettingSelect settingKey="memory.sleepAfterMinutes" scope="global" label="Put unused tabs to sleep" hint="A sleeping tab frees its memory and loads again when you open it. Tabs that play sound, share your screen or ask before you leave stay awake." choices={SLEEP_AFTER} />
        <Row label="Sites that always stay awake">
          <Button onClick={() => void clu().settings.openBrowser({ page: 'performance' })}>Choose Sites…</Button>
        </Row>
      </Card>
      <Heading>Reader</Heading>
      <ReaderSection />
      <Heading>Translation</Heading>
      <TranslationSection />
      <Heading>Ads and trackers</Heading>
      <BlockerCard />
      <Heading>Filter lists</Heading>
      <FilterListsSection />
      <Heading>My filters</Heading>
      <MyFiltersSection />
      <Heading>Site tweaks</Heading>
      <SiteTweaksSection />
      <Heading>Watched pages</Heading>
      <WatchedPagesSection />
      <Heading>Import</Heading>
      <ImportSection />
      <div className="clu-sw-buttons">
        <Button onClick={() => void clu().settings.openBrowser({ page: 'root' })}>More Settings…</Button>
        <Button onClick={() => void resetTranslate()}>Reset Translated-site Prompts</Button>
        <Button className="clu-sw-buttons-end" onClick={() => void exportData()}>
          Export Data
        </Button>
      </div>
      {note && (
        <p className={note.error ? 'clu-settings-status clu-settings-error clu-sw-buttons-note' : 'clu-settings-status clu-sw-buttons-note'} role={note.error ? 'alert' : 'status'}>
          {note.text}
        </p>
      )}
    </>
  )
}
