#!/bin/bash
# Packs a signed Pirates64 zip (resign.sh's output: Pirates64.app and, if the input had one, README.txt) as a .7z with both at the
# archive's top level, then proves the .7z round-trips: it is extracted into a fresh folder and the app there must be identical to the
# one in the zip and pass codesign (and, with --full: spctl as a Developer ID app and stapler validate). Needs 7zz or 7z; installs
# sevenzip with brew when neither is there (CI runners).
set -euo pipefail

usage() { echo "Usage: $(basename "$0") <signed.zip> <out.7z> [--full]   |   $(basename "$0") --verify <file.7z> [--full]" >&2; exit 2; }
die() { echo "error: $*" >&2; exit 1; }
VERIFY_ONLY=0 FULL=0
if [ "${1:-}" = --verify ]; then
  [ $# -ge 2 ] && [ $# -le 3 ] || usage
  VERIFY_ONLY=1 OUT=$2
  if [ "${3:-}" = --full ]; then FULL=1; elif [ $# -ge 3 ]; then usage; fi
  [ -f "$OUT" ] || die "no such file: $OUT"
else
  [ $# -ge 2 ] || usage
  IN=$1 OUT=$2
  if [ "${3:-}" = --full ]; then FULL=1; elif [ $# -ge 3 ]; then usage; fi
  [ -f "$IN" ] || die "no such zip: $IN"
fi

SZ=$(command -v 7zz || command -v 7z || true)
if [ -z "$SZ" ]; then
  brew install sevenzip >&2
  SZ=$(command -v 7zz || command -v 7z || true)
fi
[ -n "$SZ" ] || die "no 7zz or 7z, and brew could not install sevenzip"

TMP=$(mktemp -d "${TMPDIR:-/tmp}/pack7z.XXXXXX")
trap 'rm -rf "$TMP"' EXIT
mkdir "$TMP/stage" "$TMP/check"
shopt -s nullglob
# The output's folder is made first (a fresh runner has no such folder); resolving it must succeed, else OUT would end up as "/<name>".
if [ "$VERIFY_ONLY" = 0 ]; then mkdir -p "$(dirname "$OUT")" || die "cannot create the folder of $OUT"; fi
outdir=$(cd "$(dirname "$OUT")" && pwd) || die "cannot use the folder of $OUT"
OUT="$outdir/$(basename "$OUT")"
if [ "$VERIFY_ONLY" = 0 ]; then
  ditto -x -k "$IN" "$TMP/stage"
  apps=("$TMP/stage"/*.app)
  [ "${#apps[@]}" -eq 1 ] || die "expected exactly one .app in $IN, found ${#apps[@]}"
  APP=$(basename "${apps[0]}")
  items=("$APP")
  if [ -f "$TMP/stage/README.txt" ]; then items+=(README.txt); fi
  [ "$(ls -A "$TMP/stage" | wc -l | tr -d ' ')" = "${#items[@]}" ] || die "$IN holds more than the app and README.txt"
  rm -f "$OUT"
  # -snl keeps symbolic links as links (the app's framework links); 7z records the Unix permissions
  (cd "$TMP/stage" && "$SZ" a -t7z -mx=9 -snl "$OUT" "${items[@]}" >/dev/null)
fi

# Round trip: extract the .7z into a fresh folder and check what came out
"$SZ" x -o"$TMP/check" "$OUT" >/dev/null
if [ "$VERIFY_ONLY" = 0 ]; then
  diff -r "$TMP/stage" "$TMP/check" || die "the extracted .7z differs from the signed zip's contents"
else
  apps=("$TMP/check"/*.app)
  [ "${#apps[@]}" -eq 1 ] || die "expected exactly one .app in $OUT, found ${#apps[@]}"
  APP=$(basename "${apps[0]}"); items=("$APP")
  [ ! -f "$TMP/check/README.txt" ] || items+=(README.txt)
fi
[ -x "$TMP/check/$APP/Contents/MacOS/pirates64" ] || die "the extracted executable lost its execute permission"
codesign --verify --deep --strict "$TMP/check/$APP"
if [ "$FULL" = 1 ]; then
  out=$(spctl -a -vv -t exec "$TMP/check/$APP" 2>&1) || die "spctl rejected the extracted app: $out"
  case "$out" in *"source=Notarized Developer ID"*) ;; *) die "spctl did not report Notarized Developer ID for the extracted app: $out";; esac
  xcrun stapler validate "$TMP/check/$APP" >/dev/null
fi
echo "packed:    $OUT (${items[*]}; round trip verified$([ "$FULL" = 1 ] && echo ', spctl and stapler ok'))"
echo "sha256:    $(shasum -a 256 "$OUT" | cut -d' ' -f1)"
