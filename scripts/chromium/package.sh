#!/usr/bin/env bash
# Packages a built Rio.app into Rio.dmg with Sparkle updates. It never
# builds: another stage makes out/Release, and this works from whatever .app it is given.
#
# Usage: package.sh [--app PATH] [--out DIR] [--dry-run]
#   --app      the built app (default: <checkout>/out/Release/Rio.app)
#   --out      where Rio.dmg, the update archive, appcast.xml and package.txt go (default: <repo>/out/package)
#   --dry-run  print the checks and the commands, change nothing
#
# Configuration comes from the environment, else from ~/.clu/package.env (KEY=VALUE lines; CLU_PACKAGE_ENV names
# another file). None of it lives in the repo, and none of it is a switch: what is configured is what happens.
#   CLU_BUNDLE_ID, CLU_SIGN_IDENTIFIER  the build's identity (scripts/chromium/common.sh); the app must carry the id
#   CLU_SIGN_IDENTITY    the signing identity: a self-signed one with CLU_SIGN_KEYCHAIN, else a "Developer ID
#                        Application: ..." identity. Unset: an ad-hoc signature.
#   CLU_SIGN_KEYCHAIN    the keychain holding the self-signed identity (~/.clu/signing/rio-signing.keychain-db, its
#                        password in keychain-password beside it): the same designated requirement for every build, no
#                        notarization.
#   CLU_SIGN_PROFILE     with a Developer ID: the Developer ID provisioning profile for <team>.<bundle id> (default
#                        ~/.clu/signing/Rio.provisionprofile), embedded as Contents/embedded.provisionprofile. It gives
#                        the app its Apple app identifier, and grants the restricted entitlements the app is signed with
#                        (scripts/chromium/entitlements.mjs).
#   CLU_NOTARY_PROFILE   a notarytool keychain profile (xcrun notarytool store-credentials). Needs a Developer ID.
#   CLU_UPDATE_FEED_URL  the appcast the app checks: https, or http to 127.0.0.1 for the local update test. Unset:
#                        the package carries Sparkle but checks nothing.
#   CLU_UPDATE_KEY_FILE  the EdDSA key the update archives are signed with (default ~/.clu/sparkle/ed25519.key;
#                        make one with scripts/chromium/sparkle.mjs keygen). Needed with a feed.
#   CLU_UPDATE_BASE_URL  where the update archive will be served (default: the feed URL's directory; for a feed at
#                        https://github.com/<owner>/<repo>/releases/latest/download/, the release v<CFBundleVersion>
#                        that publish-release.sh creates, so each build's appcast names its own archive).
#   CLU_APPCAST_FROM     the appcast published so far; this release is added to it (default: a new appcast).
# The default browser is never touched, and every app bundle this script copies is unregistered from LaunchServices
# at the end.
set -euo pipefail
# shellcheck source=scripts/chromium/common.sh
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"
require_identity_pair

app=
out="$REPO/out/package"
dry=0
while [[ $# -gt 0 ]]; do
  case "$1" in
    --app) [[ $# -ge 2 && -n "$2" ]] || die "--app needs a path"; app=$2; shift ;;
    --out) [[ $# -ge 2 && -n "$2" ]] || die "--out needs a directory"; out=$2; shift ;;
    --dry-run) dry=1 ;;
    -h | --help) sed -n '2,29p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) die "unknown option '$1' (see --help)" ;;
  esac
  shift
done
app=${app:-$SRC/out/Release/Rio.app}
app=${app%/}

# ---- configuration --------------------------------------------------------------------------------------------------
KEYS=(CLU_SIGN_IDENTITY CLU_SIGN_KEYCHAIN CLU_SIGN_PROFILE CLU_NOTARY_PROFILE CLU_UPDATE_FEED_URL CLU_UPDATE_KEY_FILE CLU_UPDATE_BASE_URL CLU_APPCAST_FROM)
load_package_env "${KEYS[@]}"
identity=${CLU_SIGN_IDENTITY:-}
keychain=${CLU_SIGN_KEYCHAIN:-}
profile=${CLU_SIGN_PROFILE:-$HOME/.clu/signing/Rio.provisionprofile}
notary=${CLU_NOTARY_PROFILE:-}
feed=${CLU_UPDATE_FEED_URL:-}
key_file=${CLU_UPDATE_KEY_FILE:-$HOME/.clu/sparkle/ed25519.key}
base_url=${CLU_UPDATE_BASE_URL:-}
appcast_from=${CLU_APPCAST_FROM:-}
SPARKLE_JS="$REPO/scripts/chromium/sparkle.mjs"
ENTITLEMENTS_JS="$REPO/scripts/chromium/entitlements.mjs"

problems=0
refuse() {
  if [[ $dry -eq 1 ]]; then
    say "would refuse: $*"
    problems=$((problems + 1))
  else
    die "$*"
  fi
}
run() {
  if [[ $dry -eq 1 ]]; then
    say "+ $*"
  else
    "$@"
  fi
}
plist() { plutil -extract "$1" raw -o - "$2" 2>/dev/null || true; }
VERSION_RE='^[0-9]{1,9}(\.[0-9]{1,9}){0,4}$'

# ---- the app --------------------------------------------------------------------------------------------------------
[[ -d "$app" ]] || die "no app at $app (build it with scripts/chromium/build.sh release, or pass --app)"
[[ "$(basename "$app")" == "Rio.app" ]] || die "the app must be named Rio.app, not $(basename "$app")"
info="$app/Contents/Info.plist"
[[ -f "$info" ]] || die "$app has no Contents/Info.plist"
bundle_id=$(plist CFBundleIdentifier "$info")
is_rio_id "$bundle_id" || die "bundle id '$bundle_id' is not this build's ($BUNDLE_ID, CLU_BUNDLE_ID)"
# The code-signing identifier every signed mode gives the app: CLU_SIGN_IDENTIFIER plus the bundle id's suffix.
app_identifier=$SIGN_IDENTIFIER${bundle_id#"$BUNDLE_ID"}
exe=$(plist CFBundleExecutable "$info")
[[ -n "$exe" && -x "$app/Contents/MacOS/$exe" ]] || die "$app has no executable Contents/MacOS/$exe"
archs=$(lipo -archs "$app/Contents/MacOS/$exe" 2>/dev/null || true)
[[ " $archs " == *" arm64 "* || " $archs " == *" arm64e "* ]] || die "Contents/MacOS/$exe is not an arm64 binary ($archs)"
version=$(plist CFBundleVersion "$info")
short=$(plist CFBundleShortVersionString "$info")
[[ "$version" =~ $VERSION_RE ]] || die "bad CFBundleVersion '$version'"
[[ "$short" =~ $VERSION_RE ]] || die "bad CFBundleShortVersionString '$short'"
min_system=$(plist LSMinimumSystemVersion "$info")
[[ "$min_system" =~ ^[0-9]+(\.[0-9]+){0,2}$ && ${min_system%%.*} -ge 12 ]] ||
  die "LSMinimumSystemVersion '$min_system' is below 12.0, which Sparkle 2 needs"

# What built it: args.gn sits beside the app in an out directory.
args_gn="$(dirname "$app")/args.gn"
build_kind="unknown (no args.gn beside the app)"
if [[ -f "$args_gn" ]]; then
  gn_true() { grep -Eq "^[[:space:]]*$1[[:space:]]*=[[:space:]]*$2" "$args_gn"; }
  ! gn_true is_component_build true ||
    die "$app is a component build: it loads its libraries from the out directory; package a release build"
  build_kind="not official"
  if gn_true is_official_build true; then
    build_kind="official"
    ! gn_true chrome_pgo_phase 2 || build_kind="official, PGO"
  fi
fi

# ---- signing and updates --------------------------------------------------------------------------------------------
[[ -z "$notary" || -n "$identity" ]] || refuse "CLU_NOTARY_PROFILE needs CLU_SIGN_IDENTITY: notarization takes a Developer ID signature"
packaging="$(dirname "$app")/Rio Packaging"
decoded_profile=$(mktemp)
trap 'rm -f "$decoded_profile"; close_signing_keychain' EXIT
if [[ -n "$keychain" ]]; then
  [[ -z "$notary" ]] || refuse "CLU_NOTARY_PROFILE with CLU_SIGN_KEYCHAIN: notarization takes a Developer ID signature, not a self-signed one"
  open_signing_keychain "$identity" "$keychain" || refuse "$SIGN_PROBLEM"
elif [[ -n "$identity" ]]; then
  [[ "$identity" == "Developer ID Application:"* ]] || refuse "CLU_SIGN_IDENTITY must be a Developer ID Application identity"
  [[ -f "$packaging/sign_chrome.py" ]] ||
    refuse "no '$packaging/sign_chrome.py': build the release with the chrome/installer/mac target"
  # The chrome target alone leaves an older Chromium's signing scripts beside the app (on 160 they still listed 158's
  # Aperitif helper apps, which 160 no longer builds), so each copied script must match the app's checkout.
  signing_src="$(dirname "$app")/../../chrome/installer/mac/signing"
  if [[ -d "$signing_src" && -d "$packaging/signing" ]]; then
    for script in "$packaging"/signing/*.py; do
      name=$(basename "$script")
      [[ ! -f "$signing_src/$name" ]] || cmp -s "$script" "$signing_src/$name" || {
        refuse "'$packaging/signing/$name' differs from the checkout's: build the release with the chrome/installer/mac target"
        break
      }
    done
  fi
  security find-identity -v -p codesigning 2>/dev/null | grep -Fq "\"$identity\"" ||
    refuse "the keychain has no valid identity \"$identity\""
  # The SHA-1 of the identity's certificate (find-identity -v lists only valid identities, by that hash; codesign
  # refuses a name two of them share), which the profile's DeveloperCertificates must list.
  cert_sha1=$(security find-identity -v -p codesigning 2>/dev/null | grep -F "\"$identity\"" | awk '{print $2}' | sort -u || true)
  [[ "$cert_sha1" =~ ^[0-9A-F]{40}$ ]] || cert_sha1=
  # The profile must be a Developer ID one for this app (<team>.<bundle id>), of the identity's team, listing its
  # certificate, and unexpired: macOS refuses to launch an app whose profile does not match its signature.
  team=$(node --input-type=module -e "import { teamOf } from '$ENTITLEMENTS_JS'; process.stdout.write(teamOf(process.argv[1]))" "$identity")
  app_id="$team.$bundle_id"
  if [[ ! -f "$profile" ]]; then
    refuse "no provisioning profile at $profile (CLU_SIGN_PROFILE): a Developer ID app needs one for $app_id"
  elif ! security cms -D -i "$profile" -o "$decoded_profile" >/dev/null 2>&1; then
    refuse "$profile is not a provisioning profile (security cms -D cannot read it)"
  elif ! profile_check=$(node "$ENTITLEMENTS_JS" profile "$decoded_profile" --team "$team" --bundle-id "$bundle_id" --cert-sha1 "${cert_sha1:-none}" 2>&1); then
    refuse "the provisioning profile $profile: ${profile_check#entitlements.mjs: error: }"
  fi
  # Chromium's Touch ID keychain group is compiled as MAC_TEAM_ID.<bundle id>.webauthn; build.sh compiles the team in
  # from this same signing setup. A build without it loses Touch ID passkeys.
  framework_bin=$(find "$app/Contents/Frameworks" -maxdepth 4 -type f -path '*.framework/Versions/*' -name 'Rio Framework' 2>/dev/null | head -n 1 || true)
  if [[ -z "$framework_bin" ]]; then
    refuse "$app has no Contents/Frameworks/Rio Framework.framework binary to read the compiled team from"
  elif ! team_check=$(node "$ENTITLEMENTS_JS" team "$framework_bin" --team "$team" --bundle-id "$bundle_id" 2>&1); then
    refuse "${team_check#entitlements.mjs: error: }"
  fi
fi
if [[ -n "$feed" ]]; then
  node --input-type=module -e "import { isAllowedFeedUrl } from '$SPARKLE_JS'; process.exit(isAllowedFeedUrl(process.argv[1]) ? 0 : 1)" "$feed" ||
    refuse "CLU_UPDATE_FEED_URL must be https, or http to 127.0.0.1, ::1 or localhost: $feed"
  public_key=$(node "$SPARKLE_JS" pubkey "$key_file" 2>&1) || refuse "the update key: ${public_key#sparkle.mjs: error: }"
  if [[ -z "$base_url" && "$feed" =~ ^(https://github\.com/[A-Za-z0-9_.-]+/[A-Za-z0-9_.-]+/releases)/latest/download/appcast\.xml$ ]]; then
    base_url="${BASH_REMATCH[1]}/download/v$version"
  fi
  base_url=${base_url:-${feed%/*}}
  base_url=${base_url%/}
  [[ -z "$appcast_from" || -f "$appcast_from" ]] || refuse "CLU_APPCAST_FROM: no file at $appcast_from"
fi
# dmgbuild and its hash-pinned wheels need Python 3.10 or later; the Command Line Tools' python3 is 3.9.
dmg_python=
for candidate in python3 python3.14 python3.13 python3.12 python3.11 python3.10; do
  found=$(command -v "$candidate" 2>/dev/null) || continue
  if "$found" -I -c 'import sys; sys.exit(sys.version_info < (3, 10))' 2>/dev/null; then
    dmg_python=$found
    break
  fi
done
[[ -n "$dmg_python" ]] ||
  refuse "the install window needs Python 3.10 or later for dmgbuild, and python3 on PATH is $(python3 -V 2>&1 || echo missing); install one (for example brew install python) or put it first on PATH"
if [[ $dry -eq 1 ]]; then
  sparkle=$("$REPO/scripts/chromium/fetch-sparkle.sh" --offline 2>/dev/null) || sparkle="(fetch-sparkle.sh downloads it)"
else
  sparkle=$("$REPO/scripts/chromium/fetch-sparkle.sh")
fi
sparkle_version=$(sed -n 's/^version=//p' "$CHROMIUM_DIR/sparkle.pin")

say "Rio $short ($version), $bundle_id, $archs, build: $build_kind"
if [[ -n "$keychain" ]]; then
  say "signature: $identity, self-signed from $keychain; no notarization (Gatekeeper asks before the first launch)"
elif [[ -n "$identity" ]]; then
  say "signature: $identity, through Chromium's sign_chrome.py; notarization: ${notary:-not configured}"
  say "app identifier: $app_id, from the provisioning profile $profile"
else
  say "signature: ad-hoc (no CLU_SIGN_IDENTITY; Gatekeeper on other Macs asks before the first launch)"
fi
if [[ -n "$feed" ]]; then
  say "updates: Sparkle $sparkle_version, feed $feed, archives at $base_url/"
else
  say "updates: Sparkle $sparkle_version embedded, no feed configured, so this package never checks"
fi

stage="$out/stage"
signed_root="$out/signed"
dmg_root="$out/dmg-root"
dmg="$out/Rio.dmg"
archive="$out/Rio-$version.zip"
LSREGISTER=/System/Library/Frameworks/CoreServices.framework/Frameworks/LaunchServices.framework/Support/lsregister

# Copying an app makes LaunchServices list it; nothing this script made may stay listed as a browser on this Mac.
unregister_copies() {
  [[ -d "$out" ]] || return 0
  local real
  real=$(cd "$out" && pwd -P)
  "$LSREGISTER" -dump 2>/dev/null | sed -n 's/^path: *//p' | sed 's/ (0x[0-9a-f]*)$//' |
    grep -F -e "$out/" -e "$real/" | sort -u | while IFS= read -r path; do
      "$LSREGISTER" -u "$path" 2>/dev/null || true
    done || true
}

# codesign, quiet unless it fails ("replacing existing signature" is every call here).
adhoc_sign() {
  local log
  log=$(codesign --force --sign - --timestamp=none --preserve-metadata=entitlements "$1" 2>&1) || {
    printf '%s\n' "$log" >&2
    return 1
  }
}

sign_adhoc() {
  local bundle=$1 f
  # Loose Mach-O files first, then nested bundles deepest first, then the app: each seal covers signed code.
  while IFS= read -r -d '' f; do
    if file -b "$f" | grep -q 'Mach-O'; then
      adhoc_sign "$f"
    fi
  done < <(find "$bundle/Contents" -type f \( -perm -u+x -o -name '*.dylib' -o -name '*.so' \) -print0)
  find "$bundle/Contents" -type d \( -name '*.app' -o -name '*.framework' -o -name '*.xpc' -o -name '*.appex' \
    -o -name '*.bundle' -o -name '*.plugin' -o -name '*.docktileplugin' \) |
    awk -F/ '{ print NF "\t" $0 }' | sort -rn -k1,1 | cut -f2- | while IFS= read -r f; do
      adhoc_sign "$f"
    done
  adhoc_sign "$bundle"
}

# Sparkle's own parts, inside out, as Sparkle's documentation signs them for a Developer ID app.
sign_sparkle_devid() {
  local fw="$1/Contents/Frameworks/Sparkle.framework"
  run codesign -f -s "$identity" -o runtime --timestamp "$fw/Versions/B/XPCServices/Installer.xpc"
  run codesign -f -s "$identity" -o runtime --timestamp --preserve-metadata=entitlements "$fw/Versions/B/XPCServices/Downloader.xpc"
  run codesign -f -s "$identity" -o runtime --timestamp "$fw/Versions/B/Autoupdate"
  run codesign -f -s "$identity" -o runtime --timestamp "$fw/Versions/B/Updater.app"
  run codesign -f -s "$identity" -o runtime --timestamp "$fw"
}

# Removes every earlier signature from the staged app (sign-dev.sh signs out/Release): sign_chrome.py signs without
# --force and stops at code that is already signed. The Mach-O files lose theirs, the bundles their sealed resources.
strip_signatures() {
  local bundle=$1 f
  while IFS= read -r -d '' f; do
    file -b "$f" | grep -q 'Mach-O' || continue
    codesign --remove-signature "$f" 2>/dev/null || ! codesign -d "$f" 2>/dev/null ||
      die "could not remove the signature of $f"
  done < <(find "$bundle/Contents" -type f \( -perm -u+x -o -name '*.dylib' -o -name '*.so' \) -print0)
  find "$bundle" -type d -name _CodeSignature -prune -exec rm -rf {} +
}

# Rio's own code that Chromium's signing parts do not list: rio-ai (chromium/clu/browser/ai), rio-translate
# (chromium/clu/browser/reading) and rio, the agents' tool (chromium/clu/browser/agent).
sign_extras_devid() {
  local tool
  for tool in rio-ai rio-translate rio; do
    [[ $dry -eq 1 || -f "$1/Contents/Helpers/$tool" ]] || continue
    run codesign -f -s "$identity" -o runtime --timestamp --identifier "$SIGN_IDENTIFIER.$tool" "$1/Contents/Helpers/$tool"
  done
}

# sign_chrome.py's driver run from the packaging directory (argv[1]). Its parts sign the outer app as the build's bundle
# id; this signs it as argv[2] instead, and the driver gets the rest of the arguments.
SIGN_CHROME_PY='import sys
sys.path.insert(0, sys.argv[1])
from signing import config, driver, parts
config.CodeSignConfig.run_spctl_assess = property(lambda self: False)
chrome_parts = parts.get_parts
def rio_parts(cfg):
    p = chrome_parts(cfg)
    p["app"].identifier = sys.argv[2]
    p["app"].sign_with_identifier = True
    return p
parts.get_parts = rio_parts
driver.main(sys.argv[3:])'

notarize() {
  local path=$1 result id
  result=$(xcrun notarytool submit "$path" --keychain-profile "$notary" --wait --output-format json) ||
    die "notarytool failed for $path: $result"
  if [[ "$result" != *'"status":"Accepted"'* ]]; then
    id=$(printf '%s' "$result" | sed -n 's/.*"id":"\([0-9a-f-]*\)".*/\1/p')
    [[ -z "$id" ]] || xcrun notarytool log "$id" --keychain-profile "$notary" >&2 || true
    die "notarization of $(basename "$path") was not accepted: $result"
  fi
}

# Gatekeeper's verdict on a notarized, stapled item; dies unless it is accepted and the ticket validates.
gatekeeper_check() { # path spctl-args...
  local path=$1 verdict
  shift
  verdict=$(spctl -a -vv "$@" "$path" 2>&1) || die "Gatekeeper rejects $(basename "$path"): $verdict"
  [[ "$verdict" == *"source=Notarized Developer ID"* ]] || die "Gatekeeper does not see $(basename "$path") as notarized: $verdict"
  xcrun stapler validate -q "$path" || die "the stapled ticket on $(basename "$path") does not validate"
  printf '%s\n' "$verdict" | sed '1s|^.*: ||' | paste -sd ';' - | sed 's/;/; /g; s/$/; stapled ticket validates/'
}

if [[ $dry -eq 1 ]]; then
  say "+ ditto $app $stage/Rio.app; embed Sparkle.framework (arm64); write the update keys into Info.plist"
  if [[ -n "$keychain" ]]; then
    say "+ codesign --force --sign '$identity' --keychain $keychain --timestamp=none (every Mach-O file and bundle, inside out; Chromium's entitlements for the app and the renderer and GPU helpers)"
  elif [[ -n "$identity" ]]; then
    say "+ codesign --remove-signature (every Mach-O file in the staged copy, before Sparkle is embedded); rm -rf every _CodeSignature"
    say "+ cp $profile $stage/Rio.app/Contents/embedded.provisionprofile"
    say "+ entitlements.mjs merge (Chromium's app-entitlements.plist plus chromium/clu/app/app-entitlements-clu.plist for $app_id, each restricted entitlement only when the profile grants it) --out '$stage/Rio Packaging/app-entitlements.plist'"
    sign_extras_devid "$stage/Rio.app"
    sign_sparkle_devid "$stage/Rio.app"
    say "+ python3 (sign_chrome.py's driver, its spctl assessment left to after notarization, the app signed as $app_identifier) '$packaging' --input $stage --output $signed_root --identity '$identity' --disable-packaging --notarize none"
    say "+ entitlements.mjs signed (Rio.app's entitlements, embedded profile and signing certificate agree, com.apple.application-identifier must be $app_id, the compiled Touch ID group names $team); codesign --verify --deep --strict Rio.app"
    [[ -z "$notary" ]] || say "+ xcrun notarytool submit Rio.zip --keychain-profile '$notary' --wait; xcrun stapler staple Rio.app; spctl -a -vv -t exec Rio.app; xcrun stapler validate Rio.app"
  else
    say "+ codesign --force --sign - (every Mach-O file and bundle, inside out)"
  fi
  say "+ layout: osascript -l JavaScript dmg-background.js (1x, 2x); tiffutil -cathidpicheck; ${dmg_python:-python3} -m venv (throwaway); pip install --require-hashes -r dmg-requirements.txt; dmgbuild -s dmg-settings.py (640 x 400 window, icon view at 128 pt, Rio at 160,210, Applications at 480,210, .background) Rio $dmg"
  say "+ hdiutil verify $dmg"
  if [[ -n "$keychain" ]]; then
    say "+ codesign --sign '$identity' --keychain $keychain --timestamp=none $dmg"
  elif [[ -n "$identity" ]]; then
    say "+ codesign --sign '$identity' --timestamp $dmg"
  fi
  [[ -z "$notary" ]] || say "+ xcrun notarytool submit $dmg --keychain-profile '$notary' --wait; xcrun stapler staple $dmg; spctl -a -vv -t open --context context:primary-signature $dmg; xcrun stapler validate $dmg"
  [[ -z "$feed" ]] || say "+ ditto -c -k --keepParent Rio.app $archive; sparkle.mjs appcast --out $out/appcast.xml --url $base_url/$(basename "$archive")"
  say "+ $LSREGISTER -u <every app copied under $out>"
  [[ $problems -eq 0 ]] || exit 1
  exit 0
fi

mkdir -p "$out"
rm -rf "$stage" "$signed_root" "$dmg_root" "$dmg" "$archive" "$out/appcast.xml" "$out/package.txt"
trap 'unregister_copies; rm -rf "$stage" "$signed_root" "$dmg_root" "$out/dmg-layout"; rm -f "$decoded_profile"; close_signing_keychain' EXIT
mkdir -p "$stage"
ditto "$app" "$stage/Rio.app"
staged="$stage/Rio.app"
[[ -n "$keychain" || -z "$identity" ]] || strip_signatures "$staged"

embed_sparkle "$staged" "$sparkle" "$feed" "${public_key:-}"

if [[ -n "$keychain" ]]; then
  sign_self_signed "$staged"
  final=$staged
elif [[ -n "$identity" ]]; then
  # The profile goes in before the app is signed, so the app's seal covers it. Helpers keep their own entitlements and
  # get no profile; the outer app's entitlements replace the copied packaging's app-entitlements.plist, which
  # sign_chrome.py signs the app with (with the hardened runtime).
  cp "$profile" "$staged/Contents/embedded.provisionprofile"
  sign_extras_devid "$staged"
  sign_sparkle_devid "$staged"
  ditto "$packaging" "$stage/Rio Packaging"
  left_out=$(node "$ENTITLEMENTS_JS" merge --chromium "$packaging/app-entitlements.plist" \
    --clu "$CHROMIUM_DIR/clu/app/app-entitlements-clu.plist" --profile "$decoded_profile" --team "$team" \
    --bundle-id "$bundle_id" --cert-sha1 "$cert_sha1" --out "$stage/Rio Packaging/app-entitlements.plist")
  for key in $left_out; do say "left out $key: the provisioning profile does not grant it"; done
  mkdir -p "$signed_root"
  # sign_chrome.py's driver, without the spctl assessment its validate_app runs right after signing: Gatekeeper
  # rejects a Developer ID app until it is notarized, so gatekeeper_check assesses it after notarization instead.
  python3 -I -c "$SIGN_CHROME_PY" "$stage/Rio Packaging" "$app_identifier" --input "$stage" --output "$signed_root" \
    --identity "$identity" --disable-packaging --notarize none
  final=$(find "$signed_root" -maxdepth 3 -type d -name Rio.app | head -n 1)
  [[ -n "$final" ]] || die "sign_chrome.py left no Rio.app under $signed_root"
  # The default Developer ID designated requirement is this identifier plus the team, so it holds from build to build
  # only while the identifier does.
  signed_as=$(codesign -dv "$final" 2>&1 | sed -n 's/^Identifier=//p')
  [[ "$signed_as" == "$app_identifier" ]] ||
    die "sign_chrome.py signed the app as '$signed_as', not '$app_identifier' (CLU_SIGN_IDENTIFIER plus the bundle id's suffix)"
  cmp -s "$profile" "$final/Contents/embedded.provisionprofile" || die "the signed app does not carry the provisioning profile"
  # What macOS checks at launch, read from the signed app itself: its entitlements are all granted by the embedded
  # Developer ID profile, that profile lists the certificate the app is signed with, and the compiled Touch ID group
  # names the team. A broken Developer ID package stops here, not on every Mac Sparkle updates.
  check="$out/signed-check"
  rm -rf "$check" && mkdir -p "$check"
  codesign -d --entitlements - --xml "$final" 2>/dev/null >"$check/entitlements.plist" ||
    die "codesign cannot read the signed app's entitlements"
  security cms -D -i "$final/Contents/embedded.provisionprofile" -o "$check/profile.plist" >/dev/null 2>&1 ||
    die "the signed app's embedded.provisionprofile is not a provisioning profile"
  (cd "$check" && codesign -d --extract-certificates "$final" >/dev/null 2>&1) && [[ -f "$check/codesign0" ]] ||
    die "codesign cannot read the signed app's certificates"
  signed_bin=$(find "$final/Contents/Frameworks" -maxdepth 4 -type f -path '*.framework/Versions/*' -name 'Rio Framework' 2>/dev/null | head -n 1 || true)
  signed_check=$(node "$ENTITLEMENTS_JS" signed --entitlements "$check/entitlements.plist" --profile "$check/profile.plist" \
    --cert "$check/codesign0" --binary "${signed_bin:-none}" --team "$team" --bundle-id "$bundle_id" 2>&1) || {
    rm -rf "$check"
    die "the signed app would not launch: ${signed_check#entitlements.mjs: error: }"
  }
  # package.txt names the App ID the app is signed with, read from the signed app.
  signed_app_id=$(plutil -extract 'com\.apple\.application-identifier' raw -o - "$check/entitlements.plist")
  rm -rf "$check"
else
  sign_adhoc "$staged"
  final=$staged
fi
codesign --verify --deep --strict "$final" || die "the signed app does not verify"
signature=$(codesign -dvv "$final" 2>&1 | sed -n 's/^Signature=//p; s/^Authority=//p' | head -n 1)
requirement=$(codesign -d -r- "$final" 2>&1 | sed -n 's/^designated => //p')

notarized=no
if [[ -n "$notary" ]]; then
  ditto -c -k --keepParent "$final" "$out/notarize-app.zip"
  notarize "$out/notarize-app.zip"
  rm -f "$out/notarize-app.zip"
  xcrun stapler staple "$final"
  app_gatekeeper=$(gatekeeper_check "$final" -t exec)
  notarized=yes
fi

# Widevine: the release build writes the VMP signature next to the framework when Google's cert is set up.
widevine=$(find "$final/Contents/Frameworks" -maxdepth 5 -path '*/Resources/*.sig' -type f 2>/dev/null | wc -l | tr -d ' ')

# The install window: the background drawn at 1x and 2x and joined, and dmgbuild, pinned by hash in a throwaway
# venv, writing the image with its .DS_Store (window, icon view, icon spots, background) without driving Finder.
mkdir -p "$dmg_root"
ditto "$final" "$dmg_root/Rio.app"
layout="$out/dmg-layout"
rm -rf "$layout" && mkdir -p "$layout"
osascript -l JavaScript "$REPO/scripts/chromium/dmg-background.js" "$layout/background.png" 1
osascript -l JavaScript "$REPO/scripts/chromium/dmg-background.js" "$layout/background@2x.png" 2
tiffutil -cathidpicheck "$layout/background.png" "$layout/background@2x.png" -out "$layout/background.tiff" >/dev/null
"$dmg_python" -I -m venv "$layout/venv"
"$layout/venv/bin/python" -I -m pip install --quiet --disable-pip-version-check --no-deps --only-binary :all: \
  --require-hashes -r "$REPO/scripts/chromium/dmg-requirements.txt"
"$layout/venv/bin/python" -I -m dmgbuild -s "$REPO/scripts/chromium/dmg-settings.py" \
  -D app="$dmg_root/Rio.app" -D background="$layout/background.tiff" Rio "$dmg" >/dev/null
rm -rf "$layout"
hdiutil verify -quiet "$dmg"
if [[ -n "$keychain" ]]; then
  self_sign "$dmg"
elif [[ -n "$identity" ]]; then
  codesign --sign "$identity" --timestamp "$dmg"
fi
if [[ -n "$notary" ]]; then
  notarize "$dmg"
  xcrun stapler staple "$dmg"
  dmg_gatekeeper=$(gatekeeper_check "$dmg" -t open --context context:primary-signature)
fi
gatekeeper=$(spctl -a -vv -t install "$dmg" 2>&1 | head -n 1 || true)

if [[ -n "$feed" ]]; then
  ditto -c -k --sequesterRsrc --keepParent "$final" "$archive"
  appcast_args=(appcast --out "$out/appcast.xml" --archive "$archive" --url "$base_url/$(basename "$archive")"
    --version "$version" --short "$short" --min-system "$min_system" --key "$key_file")
  [[ -z "$appcast_from" ]] || appcast_args+=(--from "$appcast_from")
  node "$SPARKLE_JS" "${appcast_args[@]}" >/dev/null
fi

{
  printf 'Rio %s (%s)\n' "$short" "$version"
  printf 'bundle id: %s\narchitectures: %s\nbuild: %s\n' "$bundle_id" "$archs" "$build_kind"
  printf 'signature: %s\ndesignated requirement: %s\n' "${signature:-unknown}" "${requirement:-unknown}"
  [[ -z "${signed_app_id:-}" ]] || printf 'application identifier: %s\n' "$signed_app_id"
  printf 'notarized: %s\ngatekeeper: %s\n' "$notarized" "$gatekeeper"
  [[ -z "$notary" ]] || printf 'app (spctl -t exec, stapler validate): %s\ndmg (spctl -t open, stapler validate): %s\n' \
    "$app_gatekeeper" "$dmg_gatekeeper"
  printf 'widevine signatures: %s\n' "$widevine"
  printf 'sparkle: %s\nfeed: %s\n' "$sparkle_version" "${feed:-none}"
  printf 'dmg: %s\n' "$(basename "$dmg")"
  [[ -z "$feed" ]] || printf 'update archive: %s\nappcast: appcast.xml\n' "$(basename "$archive")"
} >"$out/package.txt"
say "wrote $dmg"
sed 's/^/  /' "$out/package.txt"
