#!/bin/bash
# Makes the downloadable disk image: Pirates64.app, an Applications shortcut, README.txt and the window layout of
# macos/package/dmg (background.tiff and DS_Store, made by hand with make_layout.py there). Then mounts it and checks
# what a player gets. Run by the app-dmg target (macos/CMakeLists.txt).
#   macos/package/make-dmg.sh <Pirates64.app> <README.txt> <out.dmg>
set -euo pipefail
[ $# = 3 ] || { echo "usage: $(basename "$0") <Pirates64.app> <README.txt> <out.dmg>" >&2; exit 2; }
APP=$1 README=$2 DMG=$3
LAYOUT="$(cd "$(dirname "$0")" && pwd)/dmg"
die() { echo "make-dmg: $*" >&2; exit 1; }

TMP=$(mktemp -d "${TMPDIR:-/tmp}/pirates-dmg.XXXXXX")
mounted=""
# hdiutil often says "Resource busy" on CI machines
retry() {
  local i
  for i in 1 2 3 4 5; do
    "$@" && return 0
    echo "make-dmg: attempt $i of '$1 $2' failed" >&2
    sleep 3
  done
  return 1
}
unmount() {
  [ -n "$mounted" ] || return 0
  if retry hdiutil detach "$mounted" >/dev/null || hdiutil detach -force "$mounted" >/dev/null; then mounted=""; else return 1; fi
}
# never delete the temporary folder while the image is still mounted in it
trap 'if unmount; then rm -rf "$TMP"; else echo "make-dmg: could not unmount $mounted" >&2; fi' EXIT

# ditto keeps the code signature and the bundle's structure
mkdir -p "$TMP/stage/.background" "$TMP/mnt"
ditto --norsrc --noextattr "$APP" "$TMP/stage/Pirates64.app"
cp "$README" "$TMP/stage/README.txt"
ln -s /Applications "$TMP/stage/Applications"
cp "$LAYOUT/background.tiff" "$TMP/stage/.background/background.tiff"
cp "$LAYOUT/DS_Store" "$TMP/stage/.DS_Store"
rm -f "$DMG"
# The layout finds its background through the volume's name: keep it "Pirates64".
retry hdiutil create -volname Pirates64 -srcfolder "$TMP/stage" -fs HFS+ -format UDZO -ov "$DMG" >/dev/null || die "cannot create $DMG"

retry hdiutil attach -readonly -nobrowse -noautoopen -mountpoint "$TMP/mnt" "$DMG" >/dev/null || die "cannot mount $DMG"
mounted="$TMP/mnt"
[ "$(readlink "$mounted/Applications")" = /Applications ] || die "no Applications shortcut in the image"
cmp "$README" "$mounted/README.txt" || die "README.txt in the image is not the build's"
codesign --verify --deep --strict "$mounted/Pirates64.app" || die "the app in the image does not verify"
unmount || die "cannot unmount $DMG"
echo "$DMG"
