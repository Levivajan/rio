// New features (beta): the master card first
// (Turn Off All or Enable All for every AI feature, and the switch for future features), then one row per feature with
// Rio's own picture, its name, a line on what it does, and a switch for its global setting. The six AI features come
// first, then the Beta group, each off until switched on. Tidy Tabs' line shows the broom inline,
// Instant Links has a link on a line under its text and Hover Previews one inside it; Rio's links open the settings tab
// that goes with the feature. Other modules build the features; this tab owns the
// switches and the keys.
import { Fragment, useState, type ReactNode } from 'react'
import { aiOn, type AiSwitch } from '../../../../shared/ai'
import { notchCommandBarHint, NOTCH_COMMAND_BAR_SWITCH } from '../../../../shared/notch'
import { customShortcuts, SHORTCUTS_KEY } from '../../../../shared/shortcuts'
import { settingDef } from '../../../../shared/settings'
import type { CluState } from '../../../../shared/state'
import { clu } from '../../../common/clu'
import { Button, Row, Toggle } from '../../../common/controls'
import { BroomIcon } from '../../../common/icons'
import { invoke } from '../../../common/invoke'
import { useCluState } from '../../../common/useCluState'
import { saveError, useSetting } from '../../../settings-sections/data/parts/useSetting'
import { Heading, Intro, SwitchRow } from './parts'

const W = 94
const H = 62
const art = (bg: string, children: ReactNode) => (
  <svg width={W} height={H} viewBox={`0 0 ${W} ${H}`} aria-hidden="true">
    <rect width={W} height={H} fill={bg} />
    {children}
  </svg>
)

/** Rio's pictures: small scenes of each feature in Rio's own shapes, no other app's art. */
const ART: Record<string, ReactNode> = {
  // A sidebar's loose rows folding into one tidy group.
  'ai.tidyTabs': art(
    '#d9efe3',
    <>
      <rect x="12" y="10" width="30" height="7" rx="3.5" fill="#fff" />
      <rect x="12" y="22" width="24" height="7" rx="3.5" fill="#fff" opacity="0.8" />
      <rect x="12" y="34" width="28" height="7" rx="3.5" fill="#fff" opacity="0.6" />
      <rect x="12" y="46" width="20" height="7" rx="3.5" fill="#fff" opacity="0.4" />
      <path d="M48 31h10m-3-3 3 3-3 3" stroke="#3b8d62" strokeWidth="1.6" fill="none" strokeLinecap="round" strokeLinejoin="round" />
      <rect x="62" y="20" width="22" height="22" rx="6" fill="#3b8d62" />
      <path d="M67 27h12M67 31h12M67 35h8" stroke="#fff" strokeWidth="1.6" strokeLinecap="round" />
    </>
  ),
  // The command bar with Shift and Return keycaps.
  'ai.instantLinks': art(
    '#dce7fb',
    <>
      <rect x="9" y="14" width="76" height="16" rx="8" fill="#fff" />
      <circle cx="18" cy="22" r="3" fill="none" stroke="#4d7ee8" strokeWidth="1.4" />
      <rect x="25" y="20" width="30" height="4" rx="2" fill="#c3d3f4" />
      <rect x="27" y="38" width="18" height="14" rx="3.5" fill="#fff" stroke="#9fb7ea" />
      <text x="36" y="48.5" fontSize="9" textAnchor="middle" fill="#4d7ee8" fontFamily="-apple-system, system-ui">⇧</text>
      <rect x="49" y="38" width="18" height="14" rx="3.5" fill="#fff" stroke="#9fb7ea" />
      <text x="58" y="48.5" fontSize="9" textAnchor="middle" fill="#4d7ee8" fontFamily="-apple-system, system-ui">↩</text>
    </>
  ),
  // A link with a small preview card rising from it.
  'ai.hoverPreviews': art(
    '#fbe3d4',
    <>
      <rect x="10" y="44" width="30" height="3" rx="1.5" fill="#e4885a" />
      <rect x="44" y="44" width="38" height="3" rx="1.5" fill="#f2c4ab" />
      <rect x="20" y="9" width="56" height="28" rx="5" fill="#fff" />
      <rect x="26" y="15" width="30" height="4" rx="2" fill="#e4885a" />
      <rect x="26" y="23" width="44" height="3" rx="1.5" fill="#f2d6c7" />
      <rect x="26" y="29" width="36" height="3" rx="1.5" fill="#f2d6c7" />
      <path d="M30 37l4 5 4-5z" fill="#fff" />
    </>
  ),
  // A pinned row whose long title becomes a short one.
  'ai.tidyTitles': art(
    '#e7defa',
    <>
      <rect x="10" y="12" width="74" height="14" rx="5" fill="#fff" opacity="0.65" />
      <rect x="16" y="17" width="4" height="4" rx="1" fill="#9a83e0" opacity="0.6" />
      <rect x="24" y="17.5" width="54" height="3" rx="1.5" fill="#b7a6ec" />
      <path d="M22 19h58" stroke="#9a83e0" strokeWidth="1" opacity="0.7" />
      <rect x="10" y="36" width="50" height="14" rx="5" fill="#fff" />
      <rect x="16" y="41" width="4" height="4" rx="1" fill="#7a5fd6" />
      <rect x="24" y="41.5" width="28" height="3" rx="1.5" fill="#7a5fd6" />
      <path d="M68 37l1.5 3.5L73 42l-3.5 1.5L68 47l-1.5-3.5L63 42l3.5-1.5z" fill="#7a5fd6" />
    </>
  ),
  // A download chip whose camera-roll name becomes a readable one.
  'ai.tidyDownloads': art(
    '#d5eef0',
    <>
      <rect x="12" y="11" width="70" height="40" rx="6" fill="#fff" />
      <rect x="19" y="18" width="10" height="13" rx="2" fill="#3a9aa5" />
      <rect x="34" y="19" width="40" height="4" rx="2" fill="#2f7f88" />
      <rect x="34" y="27" width="28" height="3" rx="1.5" fill="#b9dfe3" />
      <path d="M33 28.5h30" stroke="#8cc8ce" strokeWidth="1" />
      <rect x="19" y="38" width="55" height="6" rx="3" fill="#e2f3f4" />
      <rect x="19" y="38" width="38" height="6" rx="3" fill="#3a9aa5" />
    </>
  ),
  // The command bar's Ask row with the picked assistant's chip.
  'ai.askRow': art(
    '#dff1d9',
    <>
      <rect x="9" y="12" width="76" height="16" rx="8" fill="#fff" />
      <rect x="15" y="16" width="22" height="8" rx="4" fill="#4f9d45" />
      <rect x="41" y="18.5" width="34" height="3" rx="1.5" fill="#c8e2c2" />
      <rect x="9" y="34" width="76" height="16" rx="8" fill="#fff" opacity="0.7" />
      <circle cx="19" cy="42" r="3" fill="#4f9d45" opacity="0.6" />
      <circle cx="27" cy="42" r="3" fill="#4f9d45" opacity="0.4" />
      <circle cx="35" cy="42" r="3" fill="#4f9d45" opacity="0.25" />
    </>
  ),
  // Beta: a terminal prompt beside a sidebar row with the agent's soft ring.
  'beta.agentControl': art(
    '#dfe3f7',
    <>
      <rect x="8" y="12" width="40" height="38" rx="5" fill="#2d3250" />
      <path d="M14 22l4 3-4 3" stroke="#a9b4f2" strokeWidth="1.6" fill="none" strokeLinecap="round" strokeLinejoin="round" />
      <rect x="21" y="24" width="18" height="3" rx="1.5" fill="#a9b4f2" />
      <rect x="14" y="34" width="26" height="3" rx="1.5" fill="#5d6699" />
      <rect x="54" y="22" width="32" height="12" rx="4" fill="#fff" stroke="#5b6be0" strokeWidth="1.6" />
      <rect x="59" y="26" width="4" height="4" rx="1" fill="#5b6be0" />
      <rect x="66" y="26.5" width="15" height="3" rx="1.5" fill="#b6bdf0" />
      <rect x="56" y="38" width="20" height="5" rx="2.5" fill="#5b6be0" opacity="0.5" />
    </>
  ),
  // Beta: the command bar dropping out of a notch at the top of the screen.
  'beta.notchCommandBar': art(
    '#e3e6ea',
    <>
      <path d="M33 0h28v6a5 5 0 0 1-5 5H38a5 5 0 0 1-5-5z" fill="#1d1d1f" />
      <rect x="13" y="20" width="68" height="16" rx="8" fill="#fff" />
      <circle cx="22" cy="28" r="3" fill="none" stroke="#6b7280" strokeWidth="1.4" />
      <rect x="29" y="26" width="30" height="4" rx="2" fill="#c9cdd3" />
      <rect x="13" y="40" width="68" height="12" rx="5" fill="#fff" opacity="0.6" />
    </>
  ),
  // Beta: artwork to the left of the notch and a small waveform to its right.
  'beta.notchNowPlaying': art(
    '#f6dfe6',
    <>
      <rect x="12" y="14" width="70" height="16" rx="8" fill="#1d1d1f" />
      <rect x="16" y="17" width="10" height="10" rx="3" fill="#e0607e" />
      <path d="M66 22v0M69 19v6M72 17v10M75 20v4" stroke="#f3a3b6" strokeWidth="1.6" strokeLinecap="round" />
      <rect x="20" y="38" width="54" height="3" rx="1.5" fill="#efbccb" />
      <rect x="20" y="38" width="22" height="3" rx="1.5" fill="#e0607e" />
    </>
  ),
  // Beta: a Spotlight field with a Rio tab as the top hit.
  'beta.spotlight': art(
    '#e2e8f3',
    <>
      <rect x="10" y="12" width="74" height="16" rx="8" fill="#fff" />
      <circle cx="19" cy="20" r="3.2" fill="none" stroke="#7a8597" strokeWidth="1.4" />
      <path d="M21.4 22.4l2 2" stroke="#7a8597" strokeWidth="1.4" strokeLinecap="round" />
      <rect x="27" y="18" width="26" height="4" rx="2" fill="#cbd3e0" />
      <rect x="10" y="32" width="74" height="18" rx="6" fill="#4a7bd8" />
      <rect x="16" y="37" width="8" height="8" rx="2" fill="#fff" />
      <rect x="28" y="38" width="34" height="3" rx="1.5" fill="#fff" />
      <rect x="28" y="43" width="22" height="2.5" rx="1.25" fill="#bcd0f5" />
    </>
  ),
  // Beta: a moon for Focus, picking one space dot out of three.
  'beta.focusFilters': art(
    '#e6e0f4',
    <>
      <circle cx="28" cy="31" r="13" fill="#fff" />
      <path d="M32 23a9 9 0 1 0 2 15 7 7 0 0 1-2-15z" fill="#7b5ccf" />
      <path d="M46 31h8m-3-3 3 3-3 3" stroke="#7b5ccf" strokeWidth="1.6" fill="none" strokeLinecap="round" strokeLinejoin="round" />
      <circle cx="62" cy="31" r="4" fill="#c9bfe6" />
      <circle cx="73" cy="31" r="5.5" fill="#7b5ccf" />
      <circle cx="84" cy="31" r="4" fill="#c9bfe6" />
    </>
  ),
  // Beta: the menu bar with Rio's icon and its small menu below.
  'beta.menuBarExtra': art(
    '#dcecf2',
    <>
      <rect width="94" height="10" fill="#fff" opacity="0.8" />
      <rect x="54" y="3" width="6" height="4" rx="1" fill="#2f8bab" />
      <rect x="66" y="3.5" width="18" height="3" rx="1.5" fill="#9cc6d5" />
      <rect x="38" y="14" width="44" height="38" rx="6" fill="#fff" />
      <rect x="44" y="20" width="26" height="3" rx="1.5" fill="#2f8bab" />
      <rect x="44" y="28" width="32" height="3" rx="1.5" fill="#bcdbe6" />
      <rect x="44" y="36" width="22" height="3" rx="1.5" fill="#bcdbe6" />
      <rect x="44" y="44" width="28" height="3" rx="1.5" fill="#bcdbe6" />
    </>
  ),
  // Beta: two Shortcuts action blocks joined into a run.
  'beta.shortcuts': art(
    '#fbe6d6',
    <>
      <rect x="14" y="10" width="66" height="16" rx="5" fill="#fff" />
      <rect x="19" y="14" width="8" height="8" rx="2.5" fill="#e8743b" />
      <rect x="31" y="16.5" width="30" height="3" rx="1.5" fill="#f2b896" />
      <path d="M47 26v10" stroke="#e8743b" strokeWidth="1.6" strokeLinecap="round" />
      <rect x="14" y="36" width="66" height="16" rx="5" fill="#fff" />
      <rect x="19" y="40" width="8" height="8" rx="2.5" fill="#d9534f" />
      <rect x="31" y="42.5" width="38" height="3" rx="1.5" fill="#f2b896" />
    </>
  ),
  // Beta: a slash typed in the command bar with saved prompts under it.
  'beta.skills': art(
    '#e0efe6',
    <>
      <rect x="9" y="10" width="76" height="16" rx="8" fill="#fff" />
      <text x="19" y="22" fontSize="11" textAnchor="middle" fill="#2f8f5b" fontFamily="-apple-system, system-ui">/</text>
      <rect x="26" y="16" width="20" height="4" rx="2" fill="#bfe0cc" />
      <rect x="9" y="30" width="76" height="22" rx="6" fill="#fff" opacity="0.85" />
      <rect x="15" y="35" width="40" height="3" rx="1.5" fill="#2f8f5b" />
      <rect x="15" y="43" width="30" height="3" rx="1.5" fill="#bfe0cc" />
    </>
  ),
  // Beta: a share sheet sending a link into a space.
  'beta.shareToRio': art(
    '#dde9fa',
    <>
      <rect x="10" y="12" width="40" height="38" rx="6" fill="#fff" />
      <path d="M30 34V20m-5 5 5-5 5 5" stroke="#3d78d8" strokeWidth="1.6" fill="none" strokeLinecap="round" strokeLinejoin="round" />
      <path d="M23 30v8h14v-8" stroke="#3d78d8" strokeWidth="1.6" fill="none" strokeLinecap="round" strokeLinejoin="round" />
      <path d="M55 31h8m-3-3 3 3-3 3" stroke="#3d78d8" strokeWidth="1.6" fill="none" strokeLinecap="round" strokeLinejoin="round" />
      <rect x="68" y="18" width="16" height="26" rx="4" fill="#3d78d8" />
      <rect x="71" y="22" width="10" height="3" rx="1.5" fill="#fff" />
    </>
  ),
  // Beta: a Peek card showing a clean column of text.
  'beta.peekReader': art(
    '#f3ead9',
    <>
      <rect x="16" y="6" width="62" height="50" rx="6" fill="#fffaf0" />
      <rect x="28" y="14" width="30" height="5" rx="2.5" fill="#8a6a3a" />
      <rect x="28" y="24" width="38" height="2.5" rx="1.25" fill="#cdb98f" />
      <rect x="28" y="30" width="38" height="2.5" rx="1.25" fill="#cdb98f" />
      <rect x="28" y="36" width="32" height="2.5" rx="1.25" fill="#cdb98f" />
      <rect x="28" y="42" width="36" height="2.5" rx="1.25" fill="#cdb98f" />
    </>
  ),
  // Beta: Library results grouped under two space dots.
  'beta.librarySearch': art(
    '#e7e4dc',
    <>
      <rect x="10" y="8" width="74" height="13" rx="6.5" fill="#fff" />
      <rect x="18" y="12.5" width="24" height="4" rx="2" fill="#c9c2b3" />
      <circle cx="16" cy="29" r="3" fill="#d27a3c" />
      <rect x="23" y="27.5" width="34" height="3" rx="1.5" fill="#8a7f6a" />
      <rect x="23" y="34" width="44" height="3" rx="1.5" fill="#c9c2b3" />
      <circle cx="16" cy="44" r="3" fill="#3f8f7a" />
      <rect x="23" y="42.5" width="30" height="3" rx="1.5" fill="#8a7f6a" />
      <rect x="23" y="49" width="40" height="3" rx="1.5" fill="#c9c2b3" />
    </>
  ),
  // Beta: a shield over one space's sidebar.
  'beta.spacePrivacy': art(
    '#dcefe9',
    <>
      <rect x="12" y="10" width="34" height="42" rx="6" fill="#fff" />
      <rect x="17" y="17" width="22" height="4" rx="2" fill="#bfe1d6" />
      <rect x="17" y="25" width="18" height="4" rx="2" fill="#bfe1d6" />
      <rect x="17" y="33" width="20" height="4" rx="2" fill="#bfe1d6" />
      <path d="M67 13l14 5v10c0 9-6 15-14 18-8-3-14-9-14-18V18z" fill="#2f8f78" />
      <path d="M61 29l4 4 8-8" stroke="#fff" strokeWidth="1.8" fill="none" strokeLinecap="round" strokeLinejoin="round" />
    </>
  ),
  // Beta: the find bar with an Ask row and a highlight on the page.
  'beta.askOnPage': art(
    '#fbf0cf',
    <>
      <rect x="9" y="8" width="76" height="14" rx="7" fill="#fff" />
      <rect x="16" y="13" width="22" height="4" rx="2" fill="#d9c486" />
      <rect x="9" y="25" width="76" height="12" rx="5" fill="#fff" opacity="0.85" />
      <path d="M17 28l1 2.4 2.4 1-2.4 1-1 2.4-1-2.4-2.4-1 2.4-1z" fill="#c99a1a" />
      <rect x="24" y="29.5" width="36" height="3" rx="1.5" fill="#c99a1a" />
      <rect x="14" y="43" width="40" height="3" rx="1.5" fill="#e6d7a8" />
      <rect x="56" y="41.5" width="20" height="6" rx="2" fill="#f4d35e" />
    </>
  )
}

/** `{broom}` in a line draws the broom; a link goes at `{link}` in the line, or on a line under it when there is none. */
interface Feature<K extends string = string> { key: K; title: string; text: string; link?: { label: string; href: string } }

export const AI_FEATURES: readonly Feature<AiSwitch>[] = [
  { key: 'ai.tidyTabs', title: 'Tidy Tabs', text: 'Press the {broom} icon to let your sidebar sort itself into groups whenever you have more than six Today tabs.' },
  { key: 'ai.instantLinks', title: 'Instant Links', text: 'Press Shift and Return on a search in the command bar to go straight to the top result.', link: { label: 'Pick the search engine in Profiles.', href: '#profiles' } },
  { key: 'ai.hoverPreviews', title: 'Hover Previews', text: 'Hold Shift over a link for a moment to see the page in {link}, with a short summary, before you open it.', link: { label: 'Peek', href: '#links' } },
  { key: 'ai.tidyTitles', title: 'Tidy Titles', text: 'Tabs you pin get shorter, clearer titles. Double-click a title to change it yourself.' },
  { key: 'ai.tidyDownloads', title: 'Tidy Downloads', text: 'Downloads get names that say what they are, so you can find them again later.' },
  { key: 'ai.askRow', title: 'Ask in the Command Bar', text: 'An Ask row sends what you typed to ChatGPT, Claude or Grok. Pick one with the menu on the row.' }
]

/** The Beta group: newer features, each off until its switch is on. */
export const BETA_FEATURES: readonly Feature[] = [
  { key: 'beta.agentControl', title: 'Let agents use Rio', text: 'Coding agents can open, read and act in tabs (click, type, take screenshots) in a space you allow, from the rio command or an MCP server.', link: { label: 'Set agents up in Agents.', href: '#agents' } },
  { key: 'beta.notchCommandBar', title: 'Command bar from the notch', text: notchCommandBarHint({}) },
  { key: 'beta.notchNowPlaying', title: 'Now playing in the notch', text: 'Music or video playing in a Rio tab shows beside the notch, with controls when you hover.' },
  { key: 'beta.spotlight', title: 'Tabs in Spotlight', text: 'Find pinned tabs, open tabs and recent history from Spotlight. Each opens in its own space.' },
  { key: 'beta.focusFilters', title: 'Spaces for Focus modes', text: 'Pick a space for each Focus in System Settings, and Rio switches to it when that Focus turns on.' },
  { key: 'beta.menuBarExtra', title: 'Rio in the menu bar', text: 'A small menu bar icon shows the current space and what is playing, and opens a new tab in any space.' },
  { key: 'beta.shortcuts', title: 'Shortcuts and Siri', text: 'Rio actions in the Shortcuts app open a space, open a link in a space or save a page to the Library.' },
  { key: 'beta.skills', title: 'Skills in the command bar', text: 'Type a slash in the command bar for saved prompts that run on the page or your selection.' },
  { key: 'beta.shareToRio', title: 'Send to Rio', text: 'Open a link in Rio, or send it to a space, from any app’s Services menu or by dropping it on the Dock icon.' },
  { key: 'beta.peekReader', title: 'Reader in Peek', text: 'A Reader button in Peek shows the article as a clean column of text you can resize.' },
  { key: 'beta.librarySearch', title: 'Search the Library', text: 'The command bar also finds downloads, screenshots and archived tabs, grouped by space.' },
  { key: 'beta.spacePrivacy', title: 'Privacy per space', text: 'Each space can block third-party cookies, keep no history or archive tabs sooner, set in the space editor.' },
  { key: 'beta.askOnPage', title: 'Ask this page', text: 'The find bar gets a row that answers a question from the page and shows where the answer came from.' }
]

/** The Beta rows this release shows: a held feature (its registry key marked held) has none. */
export const SHIPPED_BETA_FEATURES = BETA_FEATURES.filter((f) => !settingDef(f.key)?.held)

/** The line with its broom and inline link drawn; a link with no `{link}` goes on its own line after it. */
function FeatureLine({ feature }: { feature: Feature }) {
  const { link } = feature
  const parts = feature.text.split(/(\{broom\}|\{link\})/)
  const anchor = (under: boolean) =>
    link && (
      <a
        className="clu-sw-feature-link"
        href={link.href}
        data-under={under ? 'true' : undefined}
        onClick={(e) => {
          // The window follows its hash to the tab, as settings.open does.
          e.preventDefault()
          location.hash = link.href
        }}
      >
        {link.label}
      </a>
    )
  return (
    <>
      {parts.map((part, i) =>
        part === '{broom}' ? (
          <BroomIcon key={i} className="clu-sw-feature-glyph" role="img" aria-hidden={false} aria-label="broom" />
        ) : part === '{link}' ? (
          <Fragment key={i}>{anchor(false)}</Fragment>
        ) : (
          part
        )
      )}
      {!parts.includes('{link}') && anchor(true)}
    </>
  )
}

function FeatureRow({ feature }: { feature: Feature }) {
  const { value, error, set } = useSetting(feature.key, 'global')
  // The notch row names the chord the browser registers now, which the Shortcuts tab can change or remove.
  const custom = useCluState((s) => s.settings.global[SHORTCUTS_KEY])
  const text = feature.key === NOTCH_COMMAND_BAR_SWITCH ? notchCommandBarHint(customShortcuts(custom)) : feature.text
  const id = feature.key.replace('.', '-')
  return (
    <li className="clu-sw-feature" data-feature={feature.key}>
      <span className="clu-sw-feature-art">{ART[feature.key]}</span>
      <div className="clu-sw-feature-text">
        <span id={`${id}-title`} className="clu-sw-feature-title">
          {feature.title}
        </span>
        <p id={`${id}-text`} className="clu-sw-feature-line">
          <FeatureLine feature={{ ...feature, text }} />
        </p>
        {error && (
          <p className="clu-settings-error" role="alert">
            {error}
          </p>
        )}
      </div>
      <Toggle label={feature.title} checked={value === true} onChange={(next) => set(next)} aria-describedby={`${id}-text`} />
    </li>
  )
}

/** The tab's banner: a 684 x 128 band with a wavy foot and sparkles. */
function Banner() {
  const scallops = Array.from({ length: 58 }, () => 'a6 6 0 0 1 12 0').join(' ')
  const sparkle = (x: number, y: number, r: number, fill: string) => (
    <path d={`M${x} ${y - r}C${x + r * 0.18} ${y - r * 0.18} ${x + r * 0.18} ${y - r * 0.18} ${x + r} ${y}C${x + r * 0.18} ${y + r * 0.18} ${x + r * 0.18} ${y + r * 0.18} ${x} ${y + r}C${x - r * 0.18} ${y + r * 0.18} ${x - r * 0.18} ${y + r * 0.18} ${x - r} ${y}C${x - r * 0.18} ${y - r * 0.18} ${x - r * 0.18} ${y - r * 0.18} ${x} ${y - r}Z`} fill={fill} />
  )
  return (
    <div className="clu-sw-hero" aria-hidden="true">
      <svg width="684" height="128" viewBox="0 0 684 128">
        <rect width="684" height="128" fill="#e7defa" />
        {sparkle(342, 58, 34, '#7a5fd6')}
        {sparkle(392, 34, 13, '#9a83e0')}
        {sparkle(296, 86, 10, '#b7a6ec')}
        {sparkle(120, 44, 9, '#c9bcf2')}
        {sparkle(560, 78, 11, '#c9bcf2')}
        {sparkle(470, 26, 6, '#b7a6ec')}
        {sparkle(212, 98, 6, '#b7a6ec')}
        <path d={`M0 128 V123 ${scallops} V128 Z`} className="clu-sw-hero-edge" />
      </svg>
    </div>
  )
}

const selectGlobal = (s: CluState) => s.settings.global
/**
 * The master card: a 24 pt tile and the name, then one button that turns every feature off while
 * any is on, or all on when none is; under it the switch for features added later (ai.autoEnable).
 */
function MasterCard() {
  const global = useCluState(selectGlobal)
  const anyOn = AI_FEATURES.some((f) => aiOn(global, f.key))
  const [error, setError] = useState<string | null>(null)
  const setAll = async (value: boolean) => {
    setError(null)
    const results = await Promise.all(AI_FEATURES.map((f) => invoke(clu().settings.set({ key: f.key, scope: 'global', value }))))
    const failed = results.find((r) => !r.ok)
    if (failed && !failed.ok) setError(saveError(failed.code, failed.disabled))
  }
  return (
    <div className="clu-group clu-sw-ai-master">
      <Row
        className="clu-sw-ai-master-row"
        label={
          <span className="clu-sw-tile-label">
            <span className="clu-sw-ai-tile" aria-hidden="true">
              <svg width="16" height="16" viewBox="0 0 16 16">
                <path d="M8 1C8.4 6.6 9.4 7.6 15 8 9.4 8.4 8.4 9.4 8 15 7.6 9.4 6.6 8.4 1 8 6.6 7.6 7.6 6.6 8 1Z" />
              </svg>
            </span>
            Enable AI Features
          </span>
        }
        hint={error ?? undefined}
        hintRole={error ? 'alert' : undefined}
      >
        <Button className="clu-sw-ai-master-btn" onClick={() => void setAll(!anyOn)}>
          {anyOn ? 'Turn Off All' : 'Enable All'}
        </Button>
      </Row>
      <SwitchRow settingKey="ai.autoEnable" label="Automatically enable future features" />
    </div>
  )
}

export function AiPane() {
  return (
    <>
      <Banner />
      <Intro>Tidy Tabs, Tidy Titles, Tidy Downloads and the summaries in Hover Previews come from Apple’s on-device model on this Mac, so what you browse stays on it. Without it (before macOS 26, or with Apple Intelligence off), Rio tidies with its own rules and previews show no summary. The Ask row opens the assistant you pick with what you typed. The Beta features below are newer and stay off until you turn them on.</Intro>
      <MasterCard />
      <ul className="clu-group clu-sw-features" aria-label="AI features">
        {AI_FEATURES.map((f) => (
          <FeatureRow key={f.key} feature={f} />
        ))}
      </ul>
      <Heading>Beta</Heading>
      <ul className="clu-group clu-sw-features" aria-label="Beta">
        {SHIPPED_BETA_FEATURES.map((f) => (
          <FeatureRow key={f.key} feature={f} />
        ))}
      </ul>
    </>
  )
}
