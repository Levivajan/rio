#!/usr/bin/env bash
# Syncs the Chromium checkout to the tag in chromium/VERSION: shallow, no history,
# 4 fetch jobs, nice -n 15, then gclient runhooks with full Xcode. Writes .gclient on a fresh root.
#
# Usage: sync.sh [--nohooks] [--dry-run]
#   --nohooks  sync only; run hooks later with sync.sh (hooks need Xcode)
#   --dry-run  print the commands, run nothing
# Refuses while a build runs or while Clu is applied (apply.sh --revert first, then apply.sh after the sync).
# Env: CLU_CHROMIUM_ROOT (gclient root, default ~/Developer/clu-chromium.noindex), CLU_CHROMIUM_SRC (default ROOT/src).
set -euo pipefail
# shellcheck source=scripts/chromium/common.sh
source "$(dirname "${BASH_SOURCE[0]}")/common.sh"

hooks=1
dry=0
for arg in "$@"; do
  case "$arg" in
    --nohooks) hooks=0 ;;
    --dry-run) dry=1 ;;
    -h | --help) sed -n '2,9p' "$0" | sed 's/^# \{0,1\}//'; exit 0 ;;
    *) die "unknown argument '$arg' (see --help)" ;;
  esac
done

version=$(pinned_version)
run() {
  if [[ $dry -eq 1 ]]; then say "+ $*"; else "$@"; fi
}

[[ -d "$CLU_CHROMIUM_ROOT" ]] || die "no gclient root at $CLU_CHROMIUM_ROOT (mkdir it and clone depot_tools into it)"
use_depot_tools
if [[ -d "$SRC" ]]; then
  [[ ! -e "$SRC/$MANIFEST_NAME" ]] || die "Clu is applied to $SRC; run scripts/chromium/apply.sh --revert first"
  assert_no_build
fi

gclient_file="$CLU_CHROMIUM_ROOT/.gclient"
if [[ ! -f "$gclient_file" ]]; then
  say "$([[ $dry -eq 1 ]] && echo 'would write' || echo writing) $gclient_file (Mac only, no PGO profiles; release builds need them)"
  [[ $dry -eq 1 ]] || cat >"$gclient_file" <<'EOF'
solutions = [
  {
    "name": "src",
    "url": "https://chromium.googlesource.com/chromium/src.git",
    "managed": False,
    "custom_deps": {},
    "custom_vars": {"checkout_pgo_profiles": False},
  },
]
target_os = ["mac"]
EOF
fi

cd "$CLU_CHROMIUM_ROOT"
say "syncing Chromium $version into $CLU_CHROMIUM_ROOT/src"
if [[ -d "$SRC/.git" ]]; then
  # An existing shallow checkout: fetch only the pinned tag, then let gclient sync DEPS for it. src is unmanaged, so
  # gclient leaves it alone without --revision. A plain gclient fetch of every head can stall for 20+ minutes.
  run git -C "$SRC" fetch --depth=1 --no-tags origin "+refs/tags/$version:refs/tags/$version"
  run git -C "$SRC" checkout --detach "refs/tags/$version"
  # gclient asks the server for origin/HEAD when it is missing locally; on chromium/src that can stall.
  git -C "$SRC" symbolic-ref -q refs/remotes/origin/HEAD >/dev/null || run git -C "$SRC" symbolic-ref refs/remotes/origin/HEAD refs/remotes/origin/main
  # gclient fetches a dependency only when its pinned commit is missing, but then pulls every new commit on that
  # dependency's main branch: hours on a slow link. Fetch each missing pinned commit alone first.
  if [[ $dry -eq 1 ]]; then
    say "+ fetch each dependency's missing pinned commit with git fetch --depth=1"
  else
    (cd "$CLU_CHROMIUM_ROOT" && gclient revinfo 2>/dev/null) |
      awk -F': ' 'NF == 2 && $2 ~ /@[0-9a-f]{40}$/ { split($2, a, "@"); print $1, a[2] }' |
      while read -r dir rev; do
        [[ -d "$CLU_CHROMIUM_ROOT/$dir/.git" ]] || continue
        git -C "$CLU_CHROMIUM_ROOT/$dir" cat-file -e "$rev^{commit}" 2>/dev/null || echo "$CLU_CHROMIUM_ROOT/$dir $rev"
      done |
      xargs -P 6 -n 2 sh -c 'git -C "$0" fetch --depth=1 --no-tags origin "$1" >/dev/null 2>&1 || echo "sync.sh: prefetch of $1 into $0 failed; gclient will fetch it" >&2' || true
  fi
  run nice -n 15 gclient sync --nohooks --no-history --shallow -j 4
else
  run nice -n 15 gclient sync --nohooks --no-history --shallow -j 4 --revision "src@refs/tags/$version"
fi
if [[ $hooks -eq 1 ]]; then
  use_xcode
  run nice -n 15 gclient runhooks
  # From 159 the configure_reclient_cfgs hook writes reproxy.cfg, which upstream does not ignore, and apply.sh refuses a
  # tree with files it did not make. Keep the hook's file out of git status without touching the tree.
  exclude="$SRC/.git/info/exclude"
  grep -qx '/buildtools/reclient_cfgs/reproxy.cfg' "$exclude" 2>/dev/null ||
    run sh -c "echo /buildtools/reclient_cfgs/reproxy.cfg >> '$exclude'"
  # Release builds compile V8's builtins with the PGO profile for V8's exact version, and mksnapshot aborts on another
  # version's (such as 15.8.62.9's profile on 15.8.62.31). The DEPS hook needs checkout_pgo_profiles and gsutil,
  # so fetch the public profiles over https when meta.json names another version.
  v8_profiles="$SRC/v8/tools/builtins-pgo/profiles"
  if [[ $dry -eq 1 ]]; then
    say "+ fetch V8's builtins PGO profiles for its version into $v8_profiles"
  else
    v8_version=$(awk '/^#define V8_(MAJOR_VERSION|MINOR_VERSION|BUILD_NUMBER|PATCH_LEVEL) / { v = v (v == "" ? "" : ".") $3 } END { print v }' "$SRC/v8/include/v8-version.h")
    if ! grep -q "\"version\": \"$v8_version\"" "$v8_profiles/meta.json" 2>/dev/null; then
      tmp_profiles=$(mktemp -d)
      for f in x64.profile x64-rl.profile x86.profile x86-rl.profile meta.json; do
        curl -fsS --retry 3 -o "$tmp_profiles/$f" "https://storage.googleapis.com/chromium-v8-builtins-pgo/by-version/$v8_version/$f" || break
      done
      if [[ -s "$tmp_profiles/meta.json" ]]; then
        cp "$tmp_profiles"/* "$v8_profiles/"
        say "V8 builtins PGO profiles for $v8_version in $v8_profiles"
      else
        say "warning: no V8 builtins PGO profiles for $v8_version yet (they follow a merge by about 20 minutes); a release build fails in mksnapshot until sync.sh fetches them"
      fi
      rm -rf "$tmp_profiles"
    fi
  fi
fi
# .gclient leaves PGO profiles out (checkout_pgo_profiles False), but a release build reads Chrome's Mac profile and V8's
# builtins profiles, and V8's must match its version: stale ones stop mksnapshot with "Rejected profile data"
# Fetch both for the synced version.
run python3 "$CLU_CHROMIUM_ROOT/src/tools/update_pgo_profiles.py" --target=mac-arm update --gs-url-base=chromium-optimization-profiles/pgo_profiles
run python3 "$CLU_CHROMIUM_ROOT/src/v8/tools/builtins-pgo/download_profiles.py" download --depot-tools "$CLU_CHROMIUM_ROOT/src/third_party/depot_tools" --check-v8-revision --quiet
[[ $dry -eq 0 ]] || exit 0

got=$(awk -F= '{ v = v (v == "" ? "" : ".") $2 } END { print v }' "$SRC/chrome/VERSION")
[[ "$got" == "$version" ]] || die "src/chrome/VERSION says $got, expected $version"
say "Chromium $version synced$([[ $hooks -eq 1 ]] && echo ' with hooks')"
