#!/usr/bin/env bash
# Publishes what package.sh wrote as a GitHub release of the repository CLU_RELEASES_REPO
# (owner/name, from the environment or ~/.clu/package.env; no default), whose latest release serves the feed:
#   https://github.com/<CLU_RELEASES_REPO>/releases/latest/download/appcast.xml
# Each build is its own release, tagged v<CFBundleVersion> (v8127.18.1322) and titled "Rio <short>",
# because every build shares Chromium's short version. Its assets are Rio-<CFBundleVersion>.zip (Sparkle's signed
# update), appcast.xml, Rio.dmg (first installs) and package.txt; the appcast names the zip under this release's own
# .../releases/download/<tag>/, so a client reading an older appcast still gets the zip that matches its signature.
# A release carries the official identity (CLU_BUNDLE_ID and CLU_SIGN_IDENTIFIER, no placeholder), the same bundle id
# and designated requirement as the latest release (its package.txt, else the app in its Rio-*.zip), so macOS and
# Sparkle take it as the same app, and an archive that verifies with the EdDSA key of the latest release's app.
# package.sh signs the app as CLU_SIGN_IDENTIFIER in both modes and checks the signature it got on the Developer ID path.
#
# Usage: publish-release.sh [--out DIR] [--new-identity] [--publish]
#   --out           what package.sh wrote (default: <repo>/out/package)
#   --new-identity  the one deliberate move from the self-signed release to a Developer ID one: the designated
#                   requirement may differ from the latest release's, and must be a Developer ID one. Sparkle 2 takes
#                   an app with a new signing identity only when the archive's EdDSA signature verifies with the key
#                   the installed app carries, so the app in the latest release's archive must carry the same
#                   SUPublicEDKey as this one, and this archive must verify with it
#   --publish       create the release; without it, print the checks and the command and change nothing
# Needs `gh` signed in to an account that can write CLU_RELEASES_REPO. Run it only to publish a release.
set -euo pipefail
# shellcheck source=scripts/chromium/common.sh
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"

REPO_SLUG=${CLU_RELEASES_REPO:-}
out="$REPO/out/package"
publish=0
new_identity=0
while [[ $# -gt 0 ]]; do
  case "$1" in
    --out) [[ $# -ge 2 && -n "$2" ]] || die "--out needs a directory"; out=$2; shift ;;
    --publish) publish=1 ;;
    --new-identity) new_identity=1 ;;
    -h | --help) sed -n '2,22p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) die "unknown option '$1' (see --help)" ;;
  esac
  shift
done

[[ "$REPO_SLUG" =~ ^[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+$ ]] ||
  die "set CLU_RELEASES_REPO to the releases repository (owner/name), in the environment or ~/.clu/package.env"
[[ -f "$out/package.txt" ]] || die "no $out/package.txt: run scripts/chromium/package.sh first"
require_release_identity
package_id=$(sed -n 's/^bundle id: //p' "$out/package.txt")
requirement=$(sed -n 's/^designated requirement: //p' "$out/package.txt")
[[ "$package_id" == "$BUNDLE_ID" ]] || die "the package's bundle id is '$package_id', not $BUNDLE_ID (CLU_BUNDLE_ID)"
[[ "$requirement" == *"identifier \"$SIGN_IDENTIFIER\""* ]] ||
  die "the package's designated requirement is '$requirement', not for $SIGN_IDENTIFIER (CLU_SIGN_IDENTIFIER)"
previous=$(mktemp -d)
trap 'rm -rf "$previous"' EXIT
# Only a repository with no published release skips the comparison: a gh failure (no sign-in, the network, a rate
# limit) stops the release. A latest release without package.txt (every release before 1342) is compared through the
# designated requirement of the app in its own update archive.
old_zip=
latest_zip() {
  [[ -z "$old_zip" ]] || return 0
  mkdir -p "$previous/archive"
  gh release download --repo "$REPO_SLUG" --pattern 'Rio-*.zip' --dir "$previous/archive" >/dev/null ||
    die "gh could not download the latest release's update archive from $REPO_SLUG"
  old_zip=$(find "$previous/archive" -maxdepth 1 -name 'Rio-*.zip' -type f | head -n 1)
  [[ -n "$old_zip" ]] || die "the latest release of $REPO_SLUG has no Rio-*.zip to compare with"
}
releases=$(gh release list --repo "$REPO_SLUG" --exclude-drafts --exclude-pre-releases --limit 1 --json tagName --jq length) ||
  die "gh could not list the releases of $REPO_SLUG to compare the identity with"
if [[ "$releases" == 0 ]]; then
  say "$REPO_SLUG has no release yet: no identity to compare with"
else
  [[ "$releases" == 1 ]] || die "gh listed '$releases' releases of $REPO_SLUG, not a count"
  assets=$(gh release view --repo "$REPO_SLUG" --json assets --jq '.assets[].name') ||
    die "gh could not read the latest release of $REPO_SLUG to compare the identity with"
  if grep -qx 'package.txt' <<<"$assets"; then
    gh release download --repo "$REPO_SLUG" --pattern package.txt --dir "$previous" >/dev/null ||
      die "gh could not download the latest release's package.txt from $REPO_SLUG"
  else
    latest_zip
    mkdir -p "$previous/app"
    ditto -x -k "$old_zip" "$previous/app" || die "cannot unpack the latest release's $(basename "$old_zip")"
    [[ -d "$previous/app/Rio.app" ]] || die "the latest release's $(basename "$old_zip") holds no Rio.app"
    old_id=$(plutil -extract CFBundleIdentifier raw -o - "$previous/app/Rio.app/Contents/Info.plist" 2>/dev/null) ||
      die "the app in the latest release's $(basename "$old_zip") has no bundle id"
    old_requirement=$(codesign -d -r- "$previous/app/Rio.app" 2>&1 | sed -n 's/^designated => //p')
    [[ -n "$old_requirement" ]] || die "codesign reads no designated requirement from the app in the latest release's $(basename "$old_zip")"
    printf 'bundle id: %s\ndesignated requirement: %s\n' "$old_id" "$old_requirement" >"$previous/package.txt"
    say "the latest release of $REPO_SLUG has no package.txt: comparing with the app in its $(basename "$old_zip")"
  fi
  for key in 'bundle id' 'designated requirement'; do
    was=$(sed -n "s/^$key: //p" "$previous/package.txt")
    now=$(sed -n "s/^$key: //p" "$out/package.txt")
    if [[ "$key" == 'designated requirement' && $new_identity -eq 1 ]]; then
      [[ "$was" != "$now" ]] || die "--new-identity, but the designated requirement is the latest release's: drop the flag"
      [[ "$now" == *"anchor apple generic"* ]] ||
        die "--new-identity moves to a Developer ID requirement, not '$now'"
      say "new identity: the designated requirement moves from '$was' to '$now'"
      continue
    fi
    [[ "$was" == "$now" ]] || die "the package's $key is '$now', the latest release's is '$was' (--new-identity for a deliberate move to Developer ID)"
  done
fi
feed=$(sed -n 's/^feed: //p' "$out/package.txt")
[[ "$feed" == "https://github.com/$REPO_SLUG/releases/latest/download/appcast.xml" ]] ||
  die "the package's feed is '$feed', not $REPO_SLUG's latest release: set CLU_UPDATE_FEED_URL and package again"
archive=$(sed -n 's/^update archive: //p' "$out/package.txt")
short=$(sed -n '1s/^Rio \([^ ]*\) .*/\1/p' "$out/package.txt")
version=$(sed -n '1s/^Rio [^ ]* (\([^)]*\))$/\1/p' "$out/package.txt")
[[ "$version" =~ ^[0-9]{1,9}(\.[0-9]{1,9}){1,4}$ && -n "$short" ]] ||
  die "package.txt's first line names no 'Rio <short> (<CFBundleVersion>)': '$(sed -n 1p "$out/package.txt")'"
[[ "$archive" == "Rio-$version.zip" ]] || die "the update archive is '$archive', not Rio-$version.zip: package again"
tag="v$version"
for f in "$archive" appcast.xml Rio.dmg; do
  [[ -n "$f" && -f "$out/$f" ]] || die "missing $out/$f"
done
url="https://github.com/$REPO_SLUG/releases/download/$tag/$archive"
grep -Fq "url=\"$url\"" "$out/appcast.xml" || die "appcast.xml does not name $url: package again"
grep -q 'sparkle:edSignature=' "$out/appcast.xml" || die "appcast.xml has no EdDSA signature"
if [[ "$releases" != 0 ]]; then
  # Sparkle 2.10.1 (SUUpdateValidator, SUVerifyUpdateBeforeExtraction on in every installed build): an update is taken
  # only when its archive's EdDSA signature verifies with the installed app's key, for every release, and with a new
  # signing identity that check is all Sparkle has. The installed key comes from the latest release's own app.
  latest_zip
  ed_key() { unzip -p "$1" 'Rio.app/Contents/Info.plist' 2>/dev/null | plutil -extract SUPublicEDKey raw -o - - 2>/dev/null; }
  old_key=$(ed_key "$old_zip") || die "the app in the latest release's $(basename "$old_zip") carries no SUPublicEDKey"
  new_key=$(ed_key "$out/$archive") || die "the app in $archive carries no SUPublicEDKey"
  [[ $new_identity -eq 0 || "$new_key" == "$old_key" ]] ||
    die "the new app's SUPublicEDKey is '$new_key', the installed one is '$old_key': Sparkle takes a new signing identity or a new EdDSA key, never both"
  verified=$(node "$REPO/scripts/chromium/sparkle.mjs" verify "$out/$archive" --appcast "$out/appcast.xml" --url "$url" --pubkey "$old_key" 2>&1) ||
    die "the installed builds would refuse this update: ${verified#sparkle.mjs: error: }"
  say "the archive verifies with the installed builds' EdDSA key"
  [[ $new_identity -eq 0 ]] || say "new identity: Sparkle takes the Developer ID app on that signature"
fi

title="Rio $short (build ${version##*.})"
cmd=(gh release create "$tag" --repo "$REPO_SLUG" --title "$title" --notes "$title"
  "$out/$archive" "$out/appcast.xml" "$out/Rio.dmg" "$out/package.txt")
if [[ $publish -eq 0 ]]; then
  say "would run: ${cmd[*]}"
  say "nothing published (pass --publish)"
  exit 0
fi
"${cmd[@]}"
say "published $title as $tag to $REPO_SLUG"
