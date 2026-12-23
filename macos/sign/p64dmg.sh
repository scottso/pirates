#!/bin/bash
# The Mac disk image of a Pannoniae/pirates64 release: may ours go up, and the uploading. Used by sign-macos.yml (detect and the sign job).
#   p64dmg.sh check     read only: may our $PUB_ASSET go on the release? (exit 0 yes, 1 no; says why)
#   p64dmg.sh replace   the same check again, then: delete our old checksum and disk image (a re-sign), upload $FILE (named $PUB_ASSET), read
#                       its digest back, upload the checksum LAST, read it back; then remove the Mac zip it replaces ($OLD_ZIP).
# Environment: GH_TOKEN, PIRATES64 (owner/repo), TAG, PUB_ASSET, SUM_ASSET, OLD_ZIP, OLD_ZIP_SUM, SOURCE (run|build|copy|...),
# WANT_SHA (the SHA-256 of the input signed; only meaningful, and only used, for SOURCE=run: upstream's own artifact), RESIGN (true for
# a manual run), REL_ID (optional: the release id detect saw), FILE (replace), GITHUB_REPOSITORY (for the repair command in messages),
# RETRY_SLEEP (seconds, default 5).
# A disk image already there is replaced only when its SHA-256 equals WANT_SHA (upstream's unsigned one, the very file we signed), or when it
# is our own earlier one (the checksum asset records its digest) and RESIGN is true.
# The zip is removed, after the disk image is in place, only when its SHA-256 equals WANT_SHA (upstream's unsigned zip, the very file we
# signed) or it is our own earlier signed one ($OLD_ZIP_SUM records its digest). Any other file is left alone, with a warning.
set -uo pipefail

mode=${1:-}
case "$mode" in check|replace) ;; *) echo "usage: $(basename "$0") check|replace" >&2; exit 2;; esac
: "${PIRATES64:?}" "${TAG:?}" "${PUB_ASSET:?}" "${SUM_ASSET:?}"
SOURCE=${SOURCE:-} WANT_SHA=${WANT_SHA:-} RESIGN=${RESIGN:-false} REL_ID=${REL_ID:-} OLD_ZIP=${OLD_ZIP:-} OLD_ZIP_SUM=${OLD_ZIP_SUM:-}
RETRY_SLEEP=${RETRY_SLEEP:-5}
REPAIR="gh workflow run sign-macos.yml -R ${GITHUB_REPOSITORY:-<this fork>} --ref signing -f release=$TAG"

err() { echo "::error::$*"; }
sha_of() { shasum -a 256 "$1" | cut -d' ' -f1; }

# asset_sha <id> <API digest or -> : the SHA-256 of a release asset, from the API digest, else downloaded by its id
asset_sha() {
  local d=${2#sha256:} f
  if [[ "$d" =~ ^[0-9a-f]{64}$ ]]; then printf '%s\n' "$d"; return 0; fi
  f=$(mktemp "${RUNNER_TEMP:-/tmp}/p64dmg.XXXXXX") || return 1
  if gh api -H 'Accept: application/octet-stream' "repos/$PIRATES64/releases/assets/$1" > "$f" 2>/dev/null && [ -s "$f" ]; then
    sha_of "$f"; rm -f "$f"; return 0
  fi
  rm -f "$f"; return 1
}
# recorded <id>: the first field of the first line of a checksum asset
recorded() { gh api -H 'Accept: application/octet-stream' "repos/$PIRATES64/releases/assets/$1" 2>/dev/null | awk 'NR == 1 {print $1}'; }

# read_rel: reads the release into REL (empty after a failed read, which returns 1)
read_rel() { REL=""; REL=$(gh api "repos/$PIRATES64/releases/tags/$TAG" 2>/dev/null) || { REL=""; return 1; }; [ -n "$REL" ]; }
# pick <name>: from the release JSON in REL (no API call) sets A_N (how many assets have exactly that name), A_ID, A_STATE, A_DIG ("-" when
# none), A_UP (the uploader's login). Everything is reset first, so a name that is not there never leaves another asset's values behind.
pick() {
  A_N="" A_ID="" A_STATE="" A_DIG="-" A_UP=""
  local line
  A_N=$(N=$1 jq -r '[.assets[] | select(.name == env.N)] | length' <<<"$REL") || { A_N=""; return 1; }
  [[ "$A_N" =~ ^[0-9]+$ ]] || { A_N=""; return 1; }
  line=$(N=$1 jq -r '[.assets[] | select(.name == env.N)] | first // empty | "\(.id) \(.state) \(.digest // "-") \(.uploader.login // "-")"' <<<"$REL") || return 1
  if [ -n "$line" ]; then read -r A_ID A_STATE A_DIG A_UP <<<"$line"; fi
  return 0
}
# lookup <name>: a fresh read of the release, then pick. Returns 1 when the read failed (A_N is then empty: nothing stale to use).
lookup() { A_N="" A_ID="" A_STATE="" A_DIG="-" A_UP=""; read_rel || return 1; pick "$1"; }

# classify: reads the release and decides. Sets Z_ID Z_SHA S_ID (empty when there is no such asset). Returns 0 when replacing is allowed
# (nothing there, upstream's unsigned image that we signed, or our own in a manual re-sign), 1 otherwise (after saying why).
classify() {
  Z_ID="" Z_SHA="" S_ID=""
  read_rel || { err "cannot read the release $TAG of $PIRATES64"; return 1; }
  pick "$PUB_ASSET" || { err "cannot read the assets of the release $TAG of $PIRATES64"; return 1; }
  if [ -n "$REL_ID" ] && [ "$(jq -r '.id' <<<"$REL")" != "$REL_ID" ]; then err "the release $TAG of $PIRATES64 was replaced since detect"; return 1; fi
  [ "$(jq -r '.draft == false and .prerelease == false' <<<"$REL")" = true ] || { err "the release $TAG of $PIRATES64 is a draft or a prerelease"; return 1; }
  local zn=$A_N zid=$A_ID zstate=$A_STATE zdig=$A_DIG sn sid sstate
  pick "$SUM_ASSET" || { err "cannot read the assets of the release $TAG of $PIRATES64"; return 1; }     # the same release JSON as the disk image's
  sn=$A_N sid=$A_ID sstate=$A_STATE
  [ "$sn" -le 1 ] && [ "$zn" -le 1 ] || { err "the release $TAG of $PIRATES64 has several assets named $PUB_ASSET or $SUM_ASSET; nothing is replaced"; return 1; }
  if [ "$sn" = 1 ]; then S_ID=$sid; fi
  if [ "$zn" = 0 ]; then
    if [ "$sn" = 1 ]; then echo "$TAG: no $PUB_ASSET on $PIRATES64; the lone $SUM_ASSET is ours and is replaced"; else echo "$TAG: no $PUB_ASSET on $PIRATES64 yet"; fi
    return 0
  fi
  if [ "$zstate" != uploaded ]; then
    err "the $PUB_ASSET of the release $TAG is in state '$zstate' (an interrupted upload?). Delete it by hand: gh release delete-asset $TAG $PUB_ASSET -y -R $PIRATES64   then run: $REPAIR"; return 1
  fi
  Z_ID=$zid
  Z_SHA=$(asset_sha "$zid" "$zdig") || { err "cannot read the SHA-256 of the $PUB_ASSET of $PIRATES64 release $TAG"; return 1; }
  local rec=""
  if [ "$sn" = 1 ] && [ "$sstate" = uploaded ]; then rec=$(recorded "$sid"); fi
  if [ "$SOURCE" = run ] && [[ "$WANT_SHA" =~ ^[0-9a-f]{64}$ ]] && [ "$Z_SHA" = "$WANT_SHA" ]; then
    echo "$TAG: the $PUB_ASSET on $PIRATES64 (sha256 $Z_SHA) is upstream's unsigned one, the very input signed here: it is replaced"; return 0
  fi
  if [ -n "$rec" ] && [ "$rec" = "$Z_SHA" ]; then
    if [ "$RESIGN" = true ]; then echo "$TAG: replacing our earlier signed $PUB_ASSET (sha256 $Z_SHA)"; return 0; fi
    err "already done: the release $TAG already holds our signed $PUB_ASSET (sha256 $Z_SHA); not replacing it (a manual run with release=$TAG signs again)"; return 1
  fi
  err "the release $TAG of $PIRATES64 has a $PUB_ASSET (sha256 $Z_SHA) that is not recognised: it is not the input signed here, and no checksum asset agrees with it, so it is not ours. Nothing is replaced. If it is a half-uploaded file of our own from an interrupted run, delete it by hand: gh release delete-asset $TAG $PUB_ASSET -y -R $PIRATES64   then run: $REPAIR"
  return 1
}

if [ "$mode" = check ]; then classify; exit $?; fi

# ---- replace ----
: "${FILE:?}"
[ -f "$FILE" ] && [ "$(basename "$FILE")" = "$PUB_ASSET" ] || { err "FILE must be a file named $PUB_ASSET"; exit 1; }
classify || exit 1
out_sha=$(sha_of "$FILE")
up=$(mktemp -d "${RUNNER_TEMP:-/tmp}/p64dmg.XXXXXX")
(cd "$up" && printf '%s  %s\n' "$out_sha" "$PUB_ASSET" > "$SUM_ASSET")
broken="the release $TAG of $PIRATES64 may now have no signed Mac disk image (or one without its checksum). Repair it by running: $REPAIR   (a failed sign job is not retried by the schedule). If a $PUB_ASSET of ours is there without its $SUM_ASSET, delete it first: gh release delete-asset $TAG $PUB_ASSET -y -R $PIRATES64"

# our old checksum first (so no state shows an old image that still agrees with a checksum), then the old image, by id
if [ -n "$S_ID" ]; then gh api -X DELETE "repos/$PIRATES64/releases/assets/$S_ID" >/dev/null || { err "cannot delete the old $SUM_ASSET; nothing else was changed"; exit 1; }; fi
if [ -n "$Z_ID" ]; then
  # immediately before: still the very same asset?
  lookup "$PUB_ASSET" || { err "cannot re-read the release, so the old $PUB_ASSET is not deleted (nothing was uploaded either); our old checksum may be gone: run $REPAIR"; exit 1; }
  [ "$A_N" = 1 ] && [ "$A_ID" = "$Z_ID" ] && [ "$(asset_sha "$A_ID" "$A_DIG")" = "$Z_SHA" ] || { err "the $PUB_ASSET changed while we were checking; not deleting it. $broken"; exit 1; }
  gh api -X DELETE "repos/$PIRATES64/releases/assets/$Z_ID" >/dev/null || { err "cannot delete the old $PUB_ASSET (it is still there); $broken"; exit 1; }
fi

# inspect <name> <expected sha256>: a fresh read; what is on the release under that name now. Sets WHAT:
#   ours       the asset is there, uploaded, with the expected hash
#   absent     nothing of that name (or a leftover of ours that was just deleted)
#   retry      a read or a hash could not be had: nothing is deleted, try again
#   foreign    anything else: a different file, or a half-uploaded one that is not ours. Nothing is deleted; says why.
# Deleted, by id from that very read, and only that: a not-uploaded leftover whose uploader is the token's own account.
inspect() {
  local n=$1 want=$2 h me
  WHAT=retry
  lookup "$n" || return 0
  [ "$A_N" != 0 ] || { WHAT=absent; return 0; }
  if [ "$A_N" != 1 ]; then err "the release $TAG of $PIRATES64 has several assets named $n; nothing is deleted"; WHAT=foreign; return 0; fi
  if [ "$A_STATE" = uploaded ]; then
    h=$(asset_sha "$A_ID" "$A_DIG") || return 0            # unreadable: retry, never delete
    if [ "$h" = "$want" ]; then WHAT=ours; return 0; fi
    err "a $n appeared on the release $TAG of $PIRATES64 that is not ours (sha256 $h, expected $want); it is NOT deleted and nothing more is uploaded. Our disk image is not on the release now: decide what to do with that file by hand, then run: $REPAIR"
    WHAT=foreign; return 0
  fi
  # not uploaded (an interrupted upload): ours only when the token's own account made it
  me=$(gh api user --jq .login 2>/dev/null) || me=""
  if [ -n "$me" ] && [ "$A_UP" = "$me" ]; then
    gh api -X DELETE "repos/$PIRATES64/releases/assets/$A_ID" >/dev/null || return 0
    echo "$TAG: deleted our own unfinished upload of $n"; WHAT=absent; return 0
  fi
  err "the $n of the release $TAG is in state '$A_STATE' and was not made by this token's account (uploader ${A_UP:-unknown}); it is NOT deleted and nothing more is uploaded. Our disk image is not on the release now: decide what to do with that file by hand, then run: $REPAIR"
  WHAT=foreign
}
# upload <file> <name> <expected sha256>: 0 when the asset is there with that hash; 1 when it could not be had after the retries;
# 2 when something foreign is in the way (nothing of it deleted). Looks BEFORE every attempt, so a file that appeared since the check
# is never overwritten or deleted (except as inspect allows), and after the last attempt.
upload() {
  local f=$1 n=$2 want=$3 i
  for i in 1 2 3 4; do
    inspect "$n" "$want"
    case "$WHAT" in ours) return 0;; foreign) return 2;; absent) gh release upload "$TAG" "$f" --repo "$PIRATES64" || echo "upload of $n failed (attempt $i)";; esac
    if [ "$WHAT" = retry ]; then echo "could not read the state of $n (attempt $i)"; fi
    sleep "$RETRY_SLEEP"
  done
  inspect "$n" "$want"
  [ "$WHAT" = ours ]
}
rc=0; upload "$FILE" "$PUB_ASSET" "$out_sha" || rc=$?
[ "$rc" = 2 ] && exit 1
[ "$rc" = 0 ] || { err "could not upload $PUB_ASSET to the release $TAG of $PIRATES64; $broken"; exit 1; }
echo "$TAG: $PUB_ASSET (sha256 $out_sha) is on $PIRATES64"
sum_sha=$(sha_of "$up/$SUM_ASSET")
rc=0; upload "$up/$SUM_ASSET" "$SUM_ASSET" "$sum_sha" || rc=$?
[ "$rc" = 2 ] && exit 1
[ "$rc" = 0 ] || { err "uploaded $PUB_ASSET but could not upload $SUM_ASSET to the release $TAG of $PIRATES64; the release does not read as signed. $broken"; exit 1; }
for i in 1 2 3; do lookup "$SUM_ASSET" && [ "$A_N" = 1 ] && break; sleep "$RETRY_SLEEP"; done
[ "$A_N" = 1 ] || { err "cannot read back $SUM_ASSET. $broken"; exit 1; }
[ "$(recorded "$A_ID")" = "$out_sha" ] || { err "the $SUM_ASSET on the release does not record $out_sha. $broken"; exit 1; }
echo "$TAG: attached $PUB_ASSET (sha256 $out_sha) and $SUM_ASSET to https://github.com/$PIRATES64/releases/tag/$TAG"

# The Mac zip that the disk image replaces: upstream's unsigned one when it is the very input signed here, or our own earlier signed one.
# Our disk image is in place, so a problem from here on is a warning.
[ -n "$OLD_ZIP" ] || exit 0
keep() { echo "::warning::$TAG: the $OLD_ZIP on $PIRATES64 is left there: $*. To remove it by hand: gh release delete-asset $TAG $OLD_ZIP -y -R $PIRATES64"; exit 0; }
lookup "$OLD_ZIP" || keep "the release could not be read"
[ "$A_N" != 0 ] || exit 0
[ "$A_N" = 1 ] && [ "$A_STATE" = uploaded ] || keep "it is not one complete file"
oz_id=$A_ID
oz_sha=$(asset_sha "$A_ID" "$A_DIG") || keep "its SHA-256 could not be read"
os_id="" what=""
if [ -n "$OLD_ZIP_SUM" ] && pick "$OLD_ZIP_SUM" && [ "$A_N" = 1 ] && [ "$(recorded "$A_ID")" = "$oz_sha" ]; then os_id=$A_ID what="our earlier signed"; fi
if [ -z "$what" ] && [ "$SOURCE" = run ] && [[ "$WANT_SHA" =~ ^[0-9a-f]{64}$ ]] && [ "$oz_sha" = "$WANT_SHA" ]; then what="upstream's unsigned"; fi
[ -n "$what" ] || keep "its SHA-256 ($oz_sha) is neither the input signed here nor our earlier signed zip"
if [ -n "$os_id" ]; then gh api -X DELETE "repos/$PIRATES64/releases/assets/$os_id" >/dev/null || keep "its checksum could not be deleted"; fi
gh api -X DELETE "repos/$PIRATES64/releases/assets/$oz_id" >/dev/null || keep "it could not be deleted"
echo "$TAG: removed $what $OLD_ZIP (sha256 $oz_sha), which the disk image replaces"
