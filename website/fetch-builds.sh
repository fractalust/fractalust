#!/usr/bin/env bash
# SPDX-FileCopyrightText: Ingo Ruhnke
# SPDX-License-Identifier: GPL-3.0-or-later
#
# fetch-builds.sh DIR
#
# Fill DIR with the newest build of every target, in the layout
# assemble.sh reads: versions/<target>.json, which names the target's
# download in "file", that file in DIR, and wasm/ (the unpacked browser
# edition).
#
# Builds come from the rolling `continuous` release of
# fractalust/fractalust (publish-build.sh), where each target is replaced
# only when its own build succeeds. A target the release lacks (or that
# fails to download) is copied from the live site instead, so one missing
# build never takes the other downloads offline. A target neither place has
# fails this script: deploying would drop a download the previous site
# still served.
#
# from_release and from_site run as the condition of an if, which disables
# set -e inside them. Their steps are chained with && instead.
set -euo pipefail

dir=$1
release=${FRACTALUST_RELEASE:-https://github.com/fractalust/fractalust/releases/download/continuous}
site=${FRACTALUST_SITE:-https://fractalust.github.io}
mkdir -p "$dir/versions"
work=$(mktemp -d)
trap 'chmod -R u+w "$work"; rm -rf "$work"' EXIT

get() { curl -fsSL --retry 3 --retry-delay 2 -o "$2" "$1"; }

file_of() { jq -er '.file' "$1"; }

# Move a complete target from its work directory into DIR.
accept() {
  local target=$1 tmp=$2 file=$3
  if [ "$target" = wasm ]; then
    test -s "$tmp/wasm/index.html" && test -s "$tmp/wasm/fractalust.js" \
      && test -s "$tmp/wasm/fractalust.wasm" \
      && rm -rf "$dir/wasm" && mv "$tmp/wasm" "$dir/wasm" || return 1
  else
    test -s "$tmp/$file" && mv "$tmp/$file" "$dir/$file" || return 1
  fi
  mv "$tmp/$target.json" "$dir/versions/$target.json"
}

from_release() {
  local target=$1 tmp=$work/release-$1 file
  mkdir "$tmp" \
    && get "$release/$target.json" "$tmp/$target.json" \
    && file=$(file_of "$tmp/$target.json") \
    && get "$release/$file" "$tmp/$file" || return 1
  if [ "$target" = wasm ]; then
    mkdir "$tmp/wasm" && tar -C "$tmp/wasm" -xzf "$tmp/$file" \
      && chmod -R u+w "$tmp/wasm" || return 1
  fi
  accept "$target" "$tmp" "$file"
}

# The live site serves downloads/<file>, downloads/r36s/<file> and wasm/.
from_site() {
  local target=$1 tmp=$work/site-$1 file f
  mkdir "$tmp" \
    && get "$site/downloads/versions/$target.json" "$tmp/$target.json" \
    && file=$(file_of "$tmp/$target.json") || return 1
  case $target in
    wasm)
      mkdir "$tmp/wasm" || return 1
      for f in index.html fractalust.html fractalust.js fractalust.wasm; do
        get "$site/wasm/$f" "$tmp/wasm/$f" || return 1
      done ;;
    r36s) get "$site/downloads/r36s/$file" "$tmp/$file" || return 1 ;;
    *) get "$site/downloads/$file" "$tmp/$file" || return 1 ;;
  esac
  accept "$target" "$tmp" "$file"
}

failed=0
for target in win64 r36s wasm; do
  if from_release "$target"; then
    echo "$target: release, $(jq -r .version "$dir/versions/$target.json")"
  elif from_site "$target"; then
    echo "::warning::$target: not on the release, kept the live site's copy ($(jq -r .version "$dir/versions/$target.json"))"
  else
    echo "::error::$target: neither the release nor the live site has it"
    failed=1
  fi
done
exit $failed
