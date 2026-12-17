#!/bin/bash
# Checks the published form of the signed Mac build: a .zip (resign.sh's output, which is made with ditto) holding Pirates64.app and,
# if the input had one, README.txt at the top level and nothing else. The zip is unpacked with ditto into a fresh folder and what comes
# out must be right: no __MACOSX or ._ entries, the symbolic links of the zip are links on disk, the executable keeps its execute
# permission, and codesign --verify --deep --strict passes (and, with --full: spctl says Notarized Developer ID, stapler validate).
set -euo pipefail

usage() { echo "Usage: $(basename "$0") <file.zip> [--full]" >&2; exit 2; }
die() { echo "error: $*" >&2; exit 1; }
[ $# -ge 1 ] && [ $# -le 2 ] || usage
ZIP=$1 FULL=0
if [ "${2:-}" = --full ]; then FULL=1; elif [ $# -ge 2 ]; then usage; fi
[ -f "$ZIP" ] || die "no such file: $ZIP"

TMP=$(mktemp -d "${TMPDIR:-/tmp}/checkzip.XXXXXX")
trap 'rm -rf "$TMP"' EXIT
mkdir "$TMP/check"

# The entry names: nothing a Finder-made zip adds
names=$(zipinfo -1 "$ZIP") || die "cannot read $ZIP"
junk=$(printf '%s\n' "$names" | grep -E '(^|/)(__MACOSX|\._[^/]*|\.DS_Store)(/|$)' || true)
[ -z "$junk" ] || die "$ZIP holds resource-fork or Finder entries: $(printf '%s\n' "$junk" | head -3 | tr '\n' ' ')"
top=$(printf '%s\n' "$names" | cut -d/ -f1 | sort -u | tr '\n' ' ')
case "$top" in "Pirates64.app " | "Pirates64.app README.txt ") ;; *) die "the top level of $ZIP is '$top', not Pirates64.app and optionally README.txt";; esac

ditto -x -k "$ZIP" "$TMP/check"
APP="$TMP/check/Pirates64.app"
[ -d "$APP" ] || die "no Pirates64.app after unpacking"
[ -x "$APP/Contents/MacOS/pirates64" ] || die "the unpacked executable lost its execute permission"
# every link in the zip is a link on disk (the app's framework links)
want=$(zipinfo "$ZIP" | grep -c '^l' || true)
have=$(find "$APP" -type l | wc -l | tr -d ' ')
[ "$want" = "$have" ] || die "the zip stores $want symbolic links, $have came out"
codesign --verify --deep --strict "$APP"
if [ "$FULL" = 1 ]; then
  out=$(spctl -a -vv -t exec "$APP" 2>&1) || die "spctl rejected the unpacked app: $out"
  case "$out" in *"source=Notarized Developer ID"*) ;; *) die "spctl did not report Notarized Developer ID for the unpacked app: $out";; esac
  xcrun stapler validate "$APP" >/dev/null
fi
echo "zip ok:    $ZIP (${top% }; $have symbolic links; codesign ok$([ "$FULL" = 1 ] && echo ', spctl and stapler ok'))"
echo "sha256:    $(shasum -a 256 "$ZIP" | cut -d' ' -f1)"
