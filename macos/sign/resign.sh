#!/bin/bash
# Re-signs the macOS release bundle with a Developer ID, notarizes and staples it, locally.
# See macos/README.md, "Signing a release locally". The input is never modified.
set -euo pipefail

BUNDLE_ID="org.pirates64.Pirates64"
OUT_NAME="Pirates64-macOS-arm64-signed.zip"

usage() {
  cat >&2 <<USAGE
Usage: $(basename "$0") <Pirates64-macOS-arm64.zip | Pirates64.app> --identity <name>
           [--notary-profile <keychain profile> | --notary-key <AuthKey.p8> --notary-key-id <id> --notary-issuer <uuid>]
           [--no-notarize] [--out <dir>] [--entitlements <plist>]

  --identity         codesign identity, e.g. "Developer ID Application: Name (TEAMID)"; "-" is ad hoc (testing only)
  --notary-profile   keychain profile made with: xcrun notarytool store-credentials <profile> ...
  --notary-key       App Store Connect API key (.p8), with --notary-key-id and --notary-issuer: the alternative to
                     --notary-profile for machines without a keychain profile (CI). The values are never printed.
                     One of the two forms is required unless --no-notarize
  --no-notarize      sign only: no notarization, no stapling
  --entitlements     entitlements plist for every signature (default: none; see the README)
  --out <dir>        where $OUT_NAME is written (default: the input's folder)
USAGE
  exit 2
}
die() { echo "error: $*" >&2; exit 1; }

INPUT="" IDENTITY="" PROFILE="" NKEY="" NKEYID="" NISSUER="" NOTARIZE=1 OUT_DIR="" ENTITLEMENTS=""
while [ $# -gt 0 ]; do
  case "$1" in
    --identity)       [ $# -ge 2 ] || usage; IDENTITY=$2; shift 2;;
    --notary-profile) [ $# -ge 2 ] || usage; PROFILE=$2; shift 2;;
    --notary-key)     [ $# -ge 2 ] || usage; NKEY=$2; shift 2;;
    --notary-key-id)  [ $# -ge 2 ] || usage; NKEYID=$2; shift 2;;
    --notary-issuer)  [ $# -ge 2 ] || usage; NISSUER=$2; shift 2;;
    --out)            [ $# -ge 2 ] || usage; OUT_DIR=$2; shift 2;;
    --entitlements)   [ $# -ge 2 ] || usage; ENTITLEMENTS=$2; shift 2;;
    --no-notarize)    NOTARIZE=0; shift;;
    -h|--help)        usage;;
    -*)               echo "unknown option: $1" >&2; usage;;
    *)                [ -z "$INPUT" ] || usage; INPUT=$1; shift;;
  esac
done
[ -n "$INPUT" ] && [ -n "$IDENTITY" ] || usage
[ -e "$INPUT" ] || die "no such input: $INPUT"
if [ -n "$ENTITLEMENTS" ]; then [ -f "$ENTITLEMENTS" ] || die "no such entitlements file: $ENTITLEMENTS"; fi
if [ "$NOTARIZE" = 1 ]; then
  if [ -n "$PROFILE" ]; then
    [ -z "$NKEY$NKEYID$NISSUER" ] || die "use either --notary-profile or the --notary-key set, not both"
    NOTARY_AUTH=(--keychain-profile "$PROFILE")
  else
    [ -n "$NKEY" ] && [ -n "$NKEYID" ] && [ -n "$NISSUER" ] || die "notarization needs --notary-profile or all of --notary-key, --notary-key-id, --notary-issuer (or pass --no-notarize)"
    [ -f "$NKEY" ] || die "no such notary key file"
    NOTARY_AUTH=(--key "$NKEY" --key-id "$NKEYID" --issuer "$NISSUER")
  fi
  [ "$IDENTITY" != "-" ] || die "an ad hoc identity cannot be notarized; use --no-notarize"
fi
for tool in codesign ditto otool plutil shasum xcrun; do
  command -v "$tool" >/dev/null || die "$tool not found"
done

INPUT_DIR="$(cd "$(dirname "$INPUT")" && pwd)"
INPUT_ABS="$INPUT_DIR/$(basename "$INPUT")"
if [ -z "$OUT_DIR" ]; then OUT_DIR=$INPUT_DIR; fi
mkdir -p "$OUT_DIR"
OUT_DIR="$(cd "$OUT_DIR" && pwd)"
OUT_ZIP="$OUT_DIR/$OUT_NAME"
[ "$OUT_ZIP" != "$INPUT_ABS" ] || die "the output would overwrite the input"

TMP="$(mktemp -d "${TMPDIR:-/tmp}/resign.XXXXXX")"
trap 'rm -rf "$TMP"' EXIT

# 1. Unpack (a copy; the input stays as it is)
mkdir "$TMP/work"
if [ -d "$INPUT_ABS" ]; then
  APP_NAME="$(basename "$INPUT_ABS")"
  ditto --norsrc --noextattr "$INPUT_ABS" "$TMP/work/$APP_NAME"
else
  ditto -x -k "$INPUT_ABS" "$TMP/work" || die "cannot unpack $INPUT_ABS"
fi
shopt -s nullglob
apps=("$TMP/work"/*.app)
[ "${#apps[@]}" -eq 1 ] || die "expected exactly one .app in the input, found ${#apps[@]}"
APP="${apps[0]}"
# Nothing in a bundle needs xattrs (signatures are embedded, seals and the ticket are files); quarantine and provenance must not travel into the zip
xattr -cr "$APP"
FW="$APP/Contents/Frameworks"
EXE="$APP/Contents/MacOS/pirates64"
[ -x "$EXE" ] || die "missing Contents/MacOS/pirates64"

# 2. Check the input; stop if anything is off
plist() { plutil -extract "$1" raw -o - "$APP/Contents/Info.plist"; }
bid="$(plist CFBundleIdentifier)" || die "cannot read Info.plist"
[ "$bid" = "$BUNDLE_ID" ] || die "bundle id is '$bid', expected $BUNDLE_ID"
codesign --verify --deep --strict "$APP" 2>"$TMP/verify.err" || die "the input's signature does not verify: $(cat "$TMP/verify.err")"

problems=0
# Every Mach-O in the bundle must be the executable or a dylib directly in Contents/Frameworks (anything else would be left unsigned)
libs=()
while IFS= read -r -d '' f; do
  kind="$(file -b "$f")" || die "cannot inspect ${f#"$APP"/}"
  case "$kind" in
    *Mach-O*)
      case "$f" in
        "$EXE") ;;
        "$FW"/*.dylib) case "${f#"$FW"/}" in */*) echo "problem: Mach-O not directly in Contents/Frameworks: ${f#"$APP"/}" >&2; problems=1;; *) libs+=("$f");; esac;;
        *) echo "problem: unexpected Mach-O file: ${f#"$APP"/}" >&2; problems=1;;
      esac;;
  esac
done < <(find "$APP" -type f -print0)
[ "$problems" = 0 ] || die "the input is not a clean bundle (see above)"
check_rpaths() {
  local out p
  out=$(otool -l "$1") || die "otool failed on ${1#"$APP"/}"
  while IFS= read -r p; do
    [ -n "$p" ] || continue
    case "$p" in @*) ;; *) echo "problem: absolute rpath $p in ${1#"$APP"/}" >&2; problems=1;; esac
  done < <(printf '%s\n' "$out" | awk '$1=="cmd" && $2=="LC_RPATH"{r=1} r && $1=="path"{print $2; r=0}')
}
check_rpaths "$EXE"
for f in ${libs[@]+"${libs[@]}"}; do check_rpaths "$f"; done
[ "$problems" = 0 ] || die "the input is not a clean bundle (see above)"

echo "version:   $(plist CFBundleShortVersionString) ($(plist CFBundleVersion 2>/dev/null || echo '?'))"
echo "input:     $INPUT_ABS"
if [ -f "$INPUT_ABS" ]; then echo "input sha: $(shasum -a 256 "$INPUT_ABS" | cut -d' ' -f1)"; fi

# 3. Re-sign inside out: libraries, executable, bundle. No --deep.
# The hardened runtime only for a real identity: an ad hoc signature has no Team ID, so library validation under
# the runtime rejects the app's own libraries. Notarization needs the runtime; ad hoc builds are never notarized.
flags=(--force)
if [ "$IDENTITY" = "-" ]; then flags+=(--timestamp=none); else flags+=(--options runtime --timestamp); fi
[ -z "$ENTITLEMENTS" ] || flags+=(--entitlements "$ENTITLEMENTS")
for f in ${libs[@]+"${libs[@]}"}; do codesign "${flags[@]}" -s "$IDENTITY" "$f"; done
codesign "${flags[@]}" -s "$IDENTITY" "$EXE"
codesign "${flags[@]}" -s "$IDENTITY" "$APP"
codesign --verify --deep --strict --verbose=2 "$APP"

# 4. Notarize
if [ "$NOTARIZE" = 1 ]; then
  ditto -c -k --norsrc --noextattr --keepParent "$APP" "$TMP/notarize.zip"
  rc=0
  xcrun notarytool submit "$TMP/notarize.zip" "${NOTARY_AUTH[@]}" --wait --output-format plist >"$TMP/notary.plist" || rc=$?
  status="$(plutil -extract status raw -o - "$TMP/notary.plist" 2>/dev/null || echo unknown)"
  sid="$(plutil -extract id raw -o - "$TMP/notary.plist" 2>/dev/null || true)"
  echo "notarization: submission ${sid:-unknown}, status $status"
  if [ -n "$sid" ] && [ "$status" != "Accepted" ]; then
    cat "$TMP/notary.plist" >&2
    xcrun notarytool log "$sid" "${NOTARY_AUTH[@]}" >&2 || true
    die "notarization status: $status (submission $sid)"
  fi
  if [ "$rc" != 0 ]; then cat "$TMP/notary.plist" >&2; die "notarytool submit failed (exit $rc)"; fi
  [ "$status" = "Accepted" ] || die "notarization status: $status"
  # 5. Staple and check
  xcrun stapler staple "$APP"
  xcrun stapler validate "$APP"
  spctl_out="$(spctl -a -vv -t exec "$APP" 2>&1)" || { echo "$spctl_out" >&2; die "spctl rejected the app"; }
  echo "$spctl_out"
  case "$spctl_out" in *"source=Notarized Developer ID"*) ;; *) die "spctl did not report source=Notarized Developer ID";; esac
else
  echo "(--no-notarize: not notarized, not stapled)"
fi

# 6. Output
rm -f "$OUT_ZIP"
# The input zip's README.txt (next to the .app) travels on, unchanged; the app is copied in with ditto, signature intact
mkdir "$TMP/stage"
ditto --norsrc --noextattr "$APP" "$TMP/stage/$(basename "$APP")"
if [ -f "$TMP/work/README.txt" ]; then cp "$TMP/work/README.txt" "$TMP/stage/README.txt"; fi
ditto -c -k --norsrc --noextattr "$TMP/stage" "$OUT_ZIP"
echo "output:    $OUT_ZIP"
echo "sha256:    $(shasum -a 256 "$OUT_ZIP" | cut -d' ' -f1)"
