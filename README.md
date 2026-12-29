<div align="center">

<img src=".github/assets/icon.png" width="128" height="128" alt="Rio app icon">

# Rio

**The open-source Arc alternative for Mac.**<br>
Arc stopped working on December 22, 2026. Rio brings your Arc spaces, pinned tabs, folders and favorites over in one step, reading the files Arc left on your Mac. Free, no account, built on Chromium.

[![Download Rio for macOS](https://img.shields.io/badge/Download-Rio%20for%20macOS-2f6bff?style=for-the-badge)](https://github.com/Levivajan/rio-releases/releases/latest/download/Rio.dmg)
[![License: GPL-3.0](https://img.shields.io/badge/license-GPL--3.0-blue)](LICENSE)

[![Latest release](https://img.shields.io/github/v/release/Levivajan/rio-releases?label=release)](https://github.com/Levivajan/rio-releases/releases/latest)
[![macOS 13+](https://img.shields.io/badge/macOS-13%2B%20Apple%20silicon-lightgrey)](#requirements)
[![Chromium 160](https://img.shields.io/badge/Chromium-160.0.8195.45-4285f4?logo=chromium&logoColor=white)](chromium/VERSION)

<picture>
  <source media="(prefers-color-scheme: dark)" srcset=".github/assets/hero-dark.jpg">
  <img src=".github/assets/hero-light.jpg" alt="Rio with its sidebar: favorites, pinned tabs in a Work space, a folder and Today tabs" width="100%">
</picture>

</div>

## Why Rio

Rio puts your tabs in a sidebar and gives each kind of work its own space. If you used Arc, the layout will look familiar, and Rio brings your Arc spaces, pinned tabs, folders and favorites over in one step. It runs on Chromium, so your Chrome extensions work, including current MV3 extensions from the Chrome Web Store. Updates arrive through Sparkle from [rio-releases](https://github.com/Levivajan/rio-releases). The source is here under GPL-3.0.

Rio is signed with an Apple Developer ID and notarized by Apple. It has no account and sends no analytics.

## What you get

### Spaces, pinned tabs and favorites

Each space has its own pinned tabs, folders and Today tabs, and its own theme color. A pinned tab remembers the page it was pinned on, so you can wander off and come back. Favorites sit in a grid at the top of the sidebar.

<img src=".github/assets/spaces.jpg" alt="A Studio space with a soft green theme and three space icons in the bottom bar" width="100%">

### Command bar

Press Cmd+T to search your open tabs, type a URL or ask a question. The screenshot shows the query "design" with tab matches, a search row and an Ask ChatGPT row.

<img src=".github/assets/command-bar.jpg" alt="The command bar over a page, with tab matches for the query design" width="100%">

### Library

Downloads, media and screenshots live in one place, so you stop digging through the Downloads folder.

<img src=".github/assets/library.jpg" alt="The Library open on its Media section with six images" width="100%">

### Split view and Peek

Put two pages side by side, each pane with its own address bar. Open a link in Peek to look at it without leaving the page you are on, then close it, expand it or split it next to your page.

<img src=".github/assets/split-view.jpg" alt="Split view with two pages side by side" width="100%">

<img src=".github/assets/peek.jpg" alt="A GitHub link opened in Peek over a page" width="100%">

### A color for each space

Pick a theme color per space in the theme editor, so you can tell Work from Studio without reading the tab titles.

<img src=".github/assets/theme-editor.jpg" alt="The theme editor open on a soft green Studio space" width="100%">

### And the rest

- **Containers.** Stay signed in to one site with two accounts, side by side in the same space.
- **Tab groups** with a name and a color, on Today tabs and pinned tabs.
- **Reader** (Cmd+Option+R) with its own font, size, width and colors.
- **Page alerts.** Rio checks a page you follow and tells you when its text changes.
- **Capture** an area, or a whole page from top to bottom.
- **An ad and tracker blocker** that is on by default.
- **Site tweaks:** colors, font and hidden elements per site.
- **Agents, if you allow them.** Coding agents can work in a space you pick. Rio asks first.

What each release added is in the [changelog](https://riobrowser.app/changelog).

## Coming from Arc?

On first run, Rio offers "Bring everything over": spaces, profiles, pinned tabs, folders, favorites, history, bookmarks, saved passwords and sign-ins. Arc doesn't have to open; its files only have to still be on your Mac. Nothing is uploaded. Skipped it? It is in Settings, General, Import from Arc.

<img src=".github/assets/import-arc.jpg" alt="The first-run import screen, Bring everything over" width="100%">

Arc is a trademark of The Browser Company of New York. Rio is not affiliated with or endorsed by The Browser Company, Google or Apple. Websites shown in screenshots belong to their owners.

## Speed and memory

**Speedometer 3.1.** Rio scored 97.8 against Chrome's 100 on the same Mac (3 runs each, Apple M4 Max, November 9, 2026). [BrowseRating](https://browserating.com)'s published scores put Arc at 91.0 and Dia at 89.3 of its Chrome score, on a different Mac.

**Memory.** With the same 10 public sites open on one MacBook Pro, Rio added 3,573 MB and Chrome added 4,363 MB (mean of 3 runs each, November 11, 2026).

How both were measured: [Speedometer](https://riobrowser.app/blog/rio-speedometer-3-1), [memory](https://riobrowser.app/blog/rio-memory-vs-arc).

## Requirements

- A Mac with Apple silicon. Intel Macs are not supported.
- macOS 13 (Ventura) or newer.

## Install

1. [Download Rio.dmg](https://github.com/Levivajan/rio-releases/releases/latest/download/Rio.dmg) and drag Rio to Applications.
2. Open Rio. It is signed and notarized by Apple, so macOS asks once whether to open an app from the internet. Click Open.
3. Updates are delivered inside the app through Sparkle.

## Open source

Rio is a set of small patches against Chromium ([chromium/patches](chromium/patches), for the version in [chromium/VERSION](chromium/VERSION)) plus new code under `chromium/clu`, released under the [GPL-3.0 license](LICENSE). "Clu" is the code name that directories, namespaces and targets keep. Forks are welcome under the GPL: if you distribute one, you release its source under GPL-3.0 too. Whatever you ship, rename it and use your own bundle id, update feed and update key.

To report a bug, open an [issue](https://github.com/Levivajan/rio/issues/new/choose) and fill in the template. For a question or an idea, use [Discussions](https://github.com/Levivajan/rio/discussions). Security problems go through the private form described in [SECURITY.md](SECURITY.md). Code changes are covered in [CONTRIBUTING.md](CONTRIBUTING.md).

## FAQ

**Is Rio Chrome?**
Rio is built on Chromium, the open source project behind Chrome, so pages render the same way and Chrome extensions work. It is a separate browser with its own interface.

**Which Chrome extensions work?**
Extensions from the Chrome Web Store, including current MV3 extensions.

**Does it run on Intel Macs or Windows?**
No. Rio is for Apple silicon Macs on macOS 13 or newer.

**How do I update?**
Rio checks for updates itself through Sparkle, using the feed in [rio-releases](https://github.com/Levivajan/rio-releases).

**Can I fork it?**
Yes, under GPL-3.0, which means you publish the source of what you distribute. Rename your fork and change the bundle id, update feed and update key.

**Where is "clu" from?**
Clu is the code name. You see it in `chromium/clu`, `chrome://clu-frame` and test target names.

## Build from source

### Work on the UI without building Chromium

You need Node 24 and npm.

```sh
npm install
npm run typecheck
npm run lint
npm run test:unit                 # Vitest: shared logic, scripts, React components
npm run gen:chromium -- --check   # generated mojom, wire table and command table are current
npm run build:webui               # out/webui/{frame,overlay} plus their .grd files
npm run test:webui                # headless Chromium against the fake-bridge harness
npm run verify                    # all of the above in order
```

`npm run ui:fake` serves the WebUIs with an in-memory fake browser on `http://127.0.0.1:4178/`.

### Build the browser

Requirements:

- A Mac with Apple Silicon. The build scripts target arm64 only, and the app itself needs macOS 13 or newer.
- Full Xcode (not only the command line tools) at `/Applications/Xcode.app`, with a macOS SDK 15 or newer. Run `sudo xcode-select -s /Applications/Xcode.app/Contents/Developer` and `sudo xcodebuild -license accept`.
- Node 24 and npm, Python 3, git, and `gh` only if you publish releases.
- Disk: the shallow Chromium checkout is about 31 GB and the hooks add 5 to 10 GB. A dev build needs 40 to 60 GB, a release build 20 to 30 GB more. `build.sh` refuses to start with less than 60 GB free. Plan on about 180 GB.
- RAM: peak 12 to 16 GB while compiling, 15 to 25 GB for the final link of a release build.
- Time (estimates for an M4 Max with 14 cores): a first `dev` build takes 2.5 to 4 hours, a first official `release` build with ThinLTO and PGO 4 to 6 hours. Rebuilding after one `.cc` edit takes 1 to 3 minutes. The build is slow on a laptop and uses most of its cores.

Steps. The Chromium checkout lives outside this repository, default `~/Developer/clu-chromium.noindex`; set `CLU_CHROMIUM_ROOT` to change it. `sync.sh` needs `depot_tools` in that folder first:

```sh
mkdir -p ~/Developer/clu-chromium.noindex && cd ~/Developer/clu-chromium.noindex
git clone https://chromium.googlesource.com/chromium/tools/depot_tools.git
cd -

# For release builds, set checkout_pgo_profiles to True in ~/Developer/clu-chromium.noindex/.gclient after the first sync,
# then run sync.sh again.
scripts/chromium/sync.sh          # shallow gclient sync to chromium/VERSION, then runhooks (needs Xcode)
scripts/chromium/apply.sh --dry-run   # optional: checks every patch against the checkout, writes nothing
scripts/chromium/apply.sh         # patches, branding and chromium/clu into the checkout; a rerun reverts and reapplies
scripts/chromium/build.sh dev     # build:webui, gn gen, autoninja into out/Dev   (also: fast, release)
```

`build.sh` runs `npm run build:webui` itself, so run `npm install` once first. It fetches EasyList and EasyPrivacy for the ad blocker before each build. Add `--away` for an overnight build (higher priority on all cores, keeps the Mac awake). The app lands in `out/<Profile>/Rio.app` inside the checkout.

Notes on what a source build does not have:

- API keys. Safe Browsing on live pages needs a Google API key. Put `google_api_key = "<your key>"` in `~/.clu/keys.gn` and `build.sh` appends it. Without one, the browser builds and runs without that feature.
- Widevine. Builds set `ignore_missing_widevine_signing_cert = true`, so DRM video works only as far as an unsigned host allows.
- Google services. Chrome Sync, Translate and the Chrome Web Store sign-in are not available to forks.
- Updates. `enable_updater = false`; Rio updates itself through Sparkle only in packaged builds that have a feed and an update key.

#### Signing and packaging

`scripts/chromium/sign-dev.sh out/Release/Rio.app` signs the app. With `CLU_SIGN_KEYCHAIN` and `CLU_SIGN_IDENTITY` set it uses a self-signed identity, which is enough to run on your own Mac and keeps Keychain grants across your rebuilds. With no identity it signs ad hoc. Distributing to other Macs needs your own Apple Developer ID and notarization (`CLU_NOTARY_PROFILE`). `scripts/chromium/package.sh` builds `Rio.dmg` and a Sparkle update archive from a built app. Its settings come from the environment or `~/.clu/package.env`; run any script with `--help` or `--dry-run` first. If you ship a fork, use your own bundle id, update feed and Sparkle key.

#### Tests of the browser code

`scripts/chromium/test.sh` builds and runs `clu_unittests` and `clu_browsertests` through the Chromium build. Browser tests open windows, so run them on a Mac you are not using.


## What is in this repository

| Path | What it holds |
|---|---|
| `chromium/` | Chromium-side code: `clu/` (copied to `src/clu` in the checkout), `patches/`, `branding/`, `args/`, `VERSION` |
| `scripts/chromium/` | `sync.sh`, `apply.sh`, `build.sh`, `package.sh`, the mojom generator and the WebUI build |
| `src/renderer` | The React UI, shown as two Chromium WebUIs |
| `src/shared` | The zod contract, the state shape, the command and key table |
| `e2e/chromium-webui` | Playwright specs for the WebUI harness |

## Licensing

Rio is licensed under the GNU General Public License v3.0 only (GPL-3.0-only), see [LICENSE](LICENSE).

Chromium and the third-party components in the app keep their own licenses, see [NOTICE](NOTICE).

Made by [Levon Adamyan](https://www.linkedin.com/in/levon-adamyan), Founder of Rio and [Clu](https://clugtm.com).
