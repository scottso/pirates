#!/bin/bash
# The published form of the signed Mac build: a disk image with Pirates64.app, an Applications shortcut, README.txt (if the input zip
# had one) and the window layout of macos/dmg (background.tiff and DS_Store, made by hand with macos/dmg/make_layout.py).
#   dmg.sh make <resign.sh's zip> <out.dmg> --identity <name>
#               [--notary-profile <profile> | --notary-key <AuthKey.p8> --notary-key-id <id> --notary-issuer <uuid> | --no-notarize]
#       builds the image from the zip (its app is already signed, notarized and stapled), signs, notarizes and staples the image.
#       --identity - (with --no-notarize) leaves the image unsigned: a dry run.
#   dmg.sh check <file.dmg> [--full]
#       verifies the image, mounts it read-only and checks what players get. --full: also the signatures, spctl (Notarized Developer
#       ID) and the stapled tickets of the image and the app.
#   dmg.sh extract <file.dmg> <folder>
#       copies the app and README.txt out of the image, for checks of their contents.
#   dmg.sh unpack <file.dmg> <out.zip>
#       the same as a zip, the form resign.sh takes: for an unsigned image made by upstream's build.
set -euo pipefail

VOLUME=Pirates64      # the window layout finds its background through this name
APP_NAME=Pirates64.app
layout="$(cd "$(dirname "$0")/../dmg" && pwd)"
die() { echo "error: $*" >&2; exit 1; }
usage() { sed -n '4,15s/^# \{0,1\}//p' "$0" >&2; exit 2; }

TMP=$(mktemp -d "${TMPDIR:-/tmp}/dmg.XXXXXX")
mounted=""
# hdiutil often says "Resource busy" on runners
retry() {
  local i
  for i in 1 2 3 4 5; do
    "$@" && return 0
    echo "attempt $i of '$1 $2' failed" >&2
    sleep 3
  done
  return 1
}
unmount() {
  [ -n "$mounted" ] || return 0
  if retry hdiutil detach "$mounted" >/dev/null || hdiutil detach -force "$mounted" >/dev/null; then mounted=""; else return 1; fi
}
# never delete the temporary folder while an image is still mounted in it
trap 'if unmount; then rm -rf "$TMP"; else echo "warning: could not unmount $mounted" >&2; fi' EXIT
mount_image() {
  mkdir "$TMP/mnt"
  retry hdiutil attach -readonly -nobrowse -noautoopen -mountpoint "$TMP/mnt" "$1" >/dev/null || die "cannot mount $1"
  mounted="$TMP/mnt"
}
# assess <what> <spctl arguments...>: spctl must accept it as notarized
assess() {
  local what=$1 out; shift
  out=$(spctl -a -vv "$@" 2>&1) || die "spctl rejected $what: $out"
  case "$out" in *"source=Notarized Developer ID"*) ;; *) die "spctl did not report Notarized Developer ID for $what: $out";; esac
}

cmd_make() {
  [ $# -ge 2 ] || usage
  local zip=$1 dmg=$2 identity="" profile="" key="" keyid="" issuer="" notarize=1 rc=0 status sid
  shift 2
  while [ $# -gt 0 ]; do
    case "$1" in
      --no-notarize) notarize=0; shift; continue;;
    esac
    [ $# -ge 2 ] || usage
    case "$1" in
      --identity) identity=$2;; --notary-profile) profile=$2;;
      --notary-key) key=$2;; --notary-key-id) keyid=$2;; --notary-issuer) issuer=$2;; *) usage;;
    esac
    shift 2
  done
  [ -f "$zip" ] || die "no such file: $zip"
  case "$dmg" in *.dmg) ;; *) die "the output must be a .dmg";; esac
  [ -n "$identity" ] || usage
  local auth=()
  if [ "$notarize" = 1 ]; then
    [ "$identity" != - ] || die "an unsigned image cannot be notarized; use --no-notarize"
    if [ -n "$profile" ]; then auth=(--keychain-profile "$profile")
    else
      [ -n "$key" ] && [ -n "$keyid" ] && [ -n "$issuer" ] || die "notarization needs --notary-profile or all of --notary-key, --notary-key-id, --notary-issuer (or pass --no-notarize)"
      auth=(--key "$key" --key-id "$keyid" --issuer "$issuer")
    fi
  fi

  mkdir "$TMP/stage"
  ditto -x -k "$zip" "$TMP/stage"
  case "$(ls -A "$TMP/stage" | LC_ALL=C sort | tr '\n' ' ')" in
    "$APP_NAME " | "$APP_NAME README.txt ") ;;
    *) die "$zip must hold $APP_NAME and optionally README.txt, nothing else";;
  esac
  codesign --verify --deep --strict "$TMP/stage/$APP_NAME"
  ln -s /Applications "$TMP/stage/Applications"
  mkdir "$TMP/stage/.background"
  cp "$layout/background.tiff" "$TMP/stage/.background/background.tiff"
  cp "$layout/DS_Store" "$TMP/stage/.DS_Store"
  mkdir -p "$(dirname "$dmg")"
  rm -f "$dmg"
  retry hdiutil create -volname "$VOLUME" -srcfolder "$TMP/stage" -fs HFS+ -format UDZO -ov "$dmg" >/dev/null || die "cannot create $dmg"

  if [ "$identity" != - ]; then
    codesign --force --timestamp -s "$identity" "$dmg"
  fi
  if [ "$notarize" = 1 ]; then
    xcrun notarytool submit "$dmg" "${auth[@]}" --wait --output-format plist > "$TMP/notary.plist" || rc=$?
    status=$(plutil -extract status raw -o - "$TMP/notary.plist" 2>/dev/null || echo unknown)
    sid=$(plutil -extract id raw -o - "$TMP/notary.plist" 2>/dev/null || true)
    echo "notarization of the disk image: submission ${sid:-unknown}, status $status"
    if [ "$rc" != 0 ] || [ "$status" != Accepted ]; then
      cat "$TMP/notary.plist" >&2
      [ -z "$sid" ] || xcrun notarytool log "$sid" "${auth[@]}" >&2 || true
      die "the disk image was not notarized (status $status, exit $rc)"
    fi
    xcrun stapler staple "$dmg"
  fi
  echo "output:    $dmg"
  echo "sha256:    $(shasum -a 256 "$dmg" | cut -d' ' -f1)"
}

cmd_check() {
  [ $# -ge 1 ] && [ $# -le 2 ] || usage
  local dmg=$1 full=0 top app
  if [ "${2:-}" = --full ]; then full=1; elif [ $# = 2 ]; then usage; fi
  [ -f "$dmg" ] || die "no such file: $dmg"
  hdiutil verify -quiet "$dmg" || die "$dmg is damaged"
  if [ "$full" = 1 ]; then
    codesign --verify --strict "$dmg"
    xcrun stapler validate "$dmg" >/dev/null || die "no valid ticket is stapled to the disk image"
    assess "the disk image" -t open --context context:primary-signature "$dmg"
  fi
  mount_image "$dmg"
  top=$(ls -A "$mounted" | LC_ALL=C sort | tr '\n' ' ')
  case "$top" in
    ".DS_Store .background Applications $APP_NAME " | ".DS_Store .background Applications $APP_NAME README.txt ") ;;
    *) die "unexpected contents of the disk image: $top";;
  esac
  [ "$(ls -A "$mounted/.background")" = background.tiff ] || die "unexpected contents of .background"
  [ "$(readlink "$mounted/Applications")" = /Applications ] || die "Applications is not a link to /Applications"
  app="$mounted/$APP_NAME"
  [ -d "$app" ] && [ ! -L "$app" ] || die "$APP_NAME is not a folder"
  [ -x "$app/Contents/MacOS/pirates64" ] || die "the app's executable has no execute permission"
  codesign --verify --deep --strict "$app"
  if [ "$full" = 1 ]; then
    assess "the app" -t exec "$app"
    xcrun stapler validate "$app" >/dev/null || die "no valid ticket is stapled to the app"
  fi
  unmount || die "cannot unmount $dmg"
  echo "dmg ok:    $dmg (codesign ok$([ "$full" = 1 ] && echo ', spctl and stapler ok for the image and the app'))"
  echo "sha256:    $(shasum -a 256 "$dmg" | cut -d' ' -f1)"
}

cmd_extract() {
  [ $# = 2 ] || usage
  [ -f "$1" ] || die "no such file: $1"
  mkdir -p "$2"
  mount_image "$1"
  ditto "$mounted/$APP_NAME" "$2/$APP_NAME"
  if [ -f "$mounted/README.txt" ]; then cp "$mounted/README.txt" "$2/README.txt"; fi
  unmount || die "cannot unmount $1"
}

cmd_unpack() {
  [ $# = 2 ] || usage
  cmd_extract "$1" "$TMP/unpacked"
  mkdir -p "$(dirname "$2")"
  rm -f "$2"
  ditto -c -k --norsrc --noextattr "$TMP/unpacked" "$2"
}

cmd=${1:-}
[ $# = 0 ] || shift
case "$cmd" in make) cmd_make "$@";; check) cmd_check "$@";; extract) cmd_extract "$@";; unpack) cmd_unpack "$@";; *) usage;; esac
