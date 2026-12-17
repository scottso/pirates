#!/bin/bash
# The Mac zip of a Pannoniae/pirates64 release: what may be replaced, and the replacing. Used by sign-macos.yml (detect and the sign job).
#   p64zip.sh check     read only: may the release's $PUB_ASSET be replaced by ours? (exit 0 yes or nothing there, 1 no; says why)
#   p64zip.sh replace   the same check again, then: delete our old checksum, delete the old zip (by asset id), upload $FILE (named
#                       $PUB_ASSET) under the final name, read its digest back, upload the checksum LAST, read it back; then remove our
#                       own legacy $LEGACY_PUB / $LEGACY_SUM if both are there and agree.
# Environment: GH_TOKEN, PIRATES64 (owner/repo), TAG, PUB_ASSET, SUM_ASSET, LEGACY_PUB, LEGACY_SUM, SOURCE (run|build|copy|...),
# WANT_SHA (the SHA-256 of the input signed; only meaningful, and only used, for SOURCE=run: upstream's own artifact), RESIGN (true for
# a manual run), REL_ID (optional: the release id detect saw), FILE (replace), GITHUB_REPOSITORY (for the repair command in messages),
# RETRY_SLEEP (seconds, default 5).
# The old zip is replaced only when its SHA-256 equals WANT_SHA (upstream's unsigned zip, the very file we signed), or when it is our own
# earlier signed one (the checksum asset records its digest) and RESIGN is true. Any other file of that name is never replaced.
set -uo pipefail

mode=${1:-}
case "$mode" in check|replace) ;; *) echo "usage: $(basename "$0") check|replace" >&2; exit 2;; esac
: "${PIRATES64:?}" "${TAG:?}" "${PUB_ASSET:?}" "${SUM_ASSET:?}"
SOURCE=${SOURCE:-} WANT_SHA=${WANT_SHA:-} RESIGN=${RESIGN:-false} REL_ID=${REL_ID:-} LEGACY_PUB=${LEGACY_PUB:-} LEGACY_SUM=${LEGACY_SUM:-}
RETRY_SLEEP=${RETRY_SLEEP:-5}
REPAIR="gh workflow run sign-macos.yml -R ${GITHUB_REPOSITORY:-<this fork>} --ref signing -f release=$TAG"

err() { echo "::error::$*"; }
sha_of() { shasum -a 256 "$1" | cut -d' ' -f1; }

# asset_sha <id> <API digest or -> : the SHA-256 of a release asset, from the API digest, else downloaded by its id
asset_sha() {
  local d=${2#sha256:} f
  if [[ "$d" =~ ^[0-9a-f]{64}$ ]]; then printf '%s\n' "$d"; return 0; fi
  f=$(mktemp "${RUNNER_TEMP:-/tmp}/p64zip.XXXXXX") || return 1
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
# (nothing there, upstream's unsigned zip that we signed, or our own signed zip in a manual re-sign), 1 otherwise (after saying why).
classify() {
  Z_ID="" Z_SHA="" S_ID="" KIND=none
  read_rel || { err "cannot read the release $TAG of $PIRATES64"; return 1; }
  pick "$PUB_ASSET" || { err "cannot read the assets of the release $TAG of $PIRATES64"; return 1; }
  if [ -n "$REL_ID" ] && [ "$(jq -r '.id' <<<"$REL")" != "$REL_ID" ]; then err "the release $TAG of $PIRATES64 was replaced since detect"; return 1; fi
  [ "$(jq -r '.draft == false and .prerelease == false' <<<"$REL")" = true ] || { err "the release $TAG of $PIRATES64 is a draft or a prerelease"; return 1; }
  local zn=$A_N zid=$A_ID zstate=$A_STATE zdig=$A_DIG sn sid sstate
  pick "$SUM_ASSET" || { err "cannot read the assets of the release $TAG of $PIRATES64"; return 1; }     # the same release JSON as the zip's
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
    KIND=upstream
    echo "$TAG: the $PUB_ASSET on $PIRATES64 (sha256 $Z_SHA) is upstream's unsigned zip, the very input signed here: it is replaced"
    return 0
  fi
  if [ -n "$rec" ] && [ "$rec" = "$Z_SHA" ]; then
    if [ "$RESIGN" = true ]; then KIND=ours; echo "$TAG: replacing our earlier signed $PUB_ASSET (sha256 $Z_SHA)"; return 0; fi
    err "already done: the release $TAG already holds our signed $PUB_ASSET (sha256 $Z_SHA); not replacing it (a manual run with release=$TAG signs again)"; return 1
  fi
  if [ "$SOURCE" = run ]; then why="it is not the Mac artifact signed here ($WANT_SHA)"; else why="the input here (source $SOURCE) is not upstream's own Mac artifact, so it cannot be told whether that zip is the one signed"; fi
  err "the release $TAG of $PIRATES64 has a $PUB_ASSET (sha256 $Z_SHA) that is not recognised: $why, and no checksum asset agrees with it, so it is not ours. Nothing is replaced. If it is a half-uploaded file of our own from an interrupted run, delete it by hand: gh release delete-asset $TAG $PUB_ASSET -y -R $PIRATES64   then run: $REPAIR"
  return 1
}

if [ "$mode" = check ]; then classify; exit $?; fi

# ---- replace ----
: "${FILE:?}"
[ -f "$FILE" ] && [ "$(basename "$FILE")" = "$PUB_ASSET" ] || { err "FILE must be a file named $PUB_ASSET"; exit 1; }
classify || exit 1
out_sha=$(sha_of "$FILE")
up=$(mktemp -d "${RUNNER_TEMP:-/tmp}/p64zip.XXXXXX")
(cd "$up" && printf '%s  %s\n' "$out_sha" "$PUB_ASSET" > "$SUM_ASSET")
broken="the release $TAG of $PIRATES64 may now have no signed Mac zip (or one without its checksum). Repair it by running: $REPAIR   (a failed sign job is not retried by the schedule). If a $PUB_ASSET of ours is there without its $SUM_ASSET, delete it first: gh release delete-asset $TAG $PUB_ASSET -y -R $PIRATES64"

# our old checksum first (so no state shows an old zip that still agrees with a checksum), then the old zip, by id
if [ -n "$S_ID" ]; then gh api -X DELETE "repos/$PIRATES64/releases/assets/$S_ID" >/dev/null || { err "cannot delete the old $SUM_ASSET; nothing else was changed"; exit 1; }; fi
if [ -n "$Z_ID" ]; then
  # immediately before: still the very same asset?
  lookup "$PUB_ASSET" || { err "cannot re-read the release, so the old $PUB_ASSET is not deleted (nothing was uploaded either); our old checksum may be gone: run $REPAIR"; exit 1; }
  [ "$A_N" = 1 ] && [ "$A_ID" = "$Z_ID" ] && [ "$(asset_sha "$A_ID" "$A_DIG")" = "$Z_SHA" ] || { err "the $PUB_ASSET changed while we were checking; not deleting it. $broken"; exit 1; }
  gh api -X DELETE "repos/$PIRATES64/releases/assets/$Z_ID" >/dev/null || { err "cannot delete the old $PUB_ASSET (it is still there); $broken"; exit 1; }
fi

# inspect <name> <expected sha256> <kind: zip|sum>: a fresh read; what is on the release under that name now. Sets WHAT:
#   ours       the asset is there, uploaded, with the expected hash
#   absent     nothing of that name (or a leftover of ours that was just deleted)
#   retry      a read or a hash could not be had: nothing is deleted, try again
#   foreign    anything else: a different file, or a half-uploaded one that is not ours. Nothing is deleted; says why.
# Deleted, by id from that very read, and only these: an uploaded zip equal to WANT_SHA (source=run: upstream's unsigned zip, the very
# input signed here), and a not-uploaded leftover whose uploader is the token's own account. A foreign checksum asset is never deleted.
inspect() {
  local n=$1 want=$2 kind=$3 h me
  WHAT=retry
  lookup "$n" || return 0
  [ "$A_N" != 0 ] || { WHAT=absent; return 0; }
  if [ "$A_N" != 1 ]; then err "the release $TAG of $PIRATES64 has several assets named $n; nothing is deleted"; WHAT=foreign; return 0; fi
  if [ "$A_STATE" = uploaded ]; then
    h=$(asset_sha "$A_ID" "$A_DIG") || return 0            # unreadable: retry, never delete
    if [ "$h" = "$want" ]; then WHAT=ours; return 0; fi
    if [ "$kind" = zip ] && [ "$SOURCE" = run ] && [[ "$WANT_SHA" =~ ^[0-9a-f]{64}$ ]] && [ "$h" = "$WANT_SHA" ]; then
      gh api -X DELETE "repos/$PIRATES64/releases/assets/$A_ID" >/dev/null || return 0
      echo "$TAG: upstream's unsigned $n (sha256 $h) is on the release again; deleted (it is the very input signed here)"; WHAT=absent; return 0
    fi
    err "a $n appeared on the release $TAG of $PIRATES64 that is not ours (sha256 $h, expected $want) and not the input signed here; it is NOT deleted and nothing more is uploaded. Our signed zip is not on the release now: decide what to do with that file by hand, then run: $REPAIR"
    WHAT=foreign; return 0
  fi
  # not uploaded (an interrupted upload): ours only when the token's own account made it
  me=$(gh api user --jq .login 2>/dev/null) || me=""
  if [ -n "$me" ] && [ "$A_UP" = "$me" ]; then
    gh api -X DELETE "repos/$PIRATES64/releases/assets/$A_ID" >/dev/null || return 0
    echo "$TAG: deleted our own unfinished upload of $n"; WHAT=absent; return 0
  fi
  err "the $n of the release $TAG is in state '$A_STATE' and was not made by this token's account (uploader ${A_UP:-unknown}); it is NOT deleted and nothing more is uploaded. Our signed zip is not on the release now: decide what to do with that file by hand, then run: $REPAIR"
  WHAT=foreign
}
# upload <file> <name> <expected sha256> <kind>: 0 when the asset is there with that hash; 1 when it could not be had after the retries;
# 2 when something foreign is in the way (nothing of it deleted). Looks BEFORE every attempt, so a file that appeared since the check
# is never overwritten or deleted (except as inspect allows), and after the last attempt.
upload() {
  local f=$1 n=$2 want=$3 kind=$4 i
  for i in 1 2 3 4; do
    inspect "$n" "$want" "$kind"
    case "$WHAT" in ours) return 0;; foreign) return 2;; absent) gh release upload "$TAG" "$f" --repo "$PIRATES64" || echo "upload of $n failed (attempt $i)";; esac
    if [ "$WHAT" = retry ]; then echo "could not read the state of $n (attempt $i)"; fi
    sleep "$RETRY_SLEEP"
  done
  inspect "$n" "$want" "$kind"
  [ "$WHAT" = ours ]
}
rc=0; upload "$FILE" "$PUB_ASSET" "$out_sha" zip || rc=$?
[ "$rc" = 2 ] && exit 1
[ "$rc" = 0 ] || { err "could not upload $PUB_ASSET to the release $TAG of $PIRATES64; $broken"; exit 1; }
echo "$TAG: $PUB_ASSET (sha256 $out_sha) is on $PIRATES64"
sum_sha=$(sha_of "$up/$SUM_ASSET")
rc=0; upload "$up/$SUM_ASSET" "$SUM_ASSET" "$sum_sha" sum || rc=$?
[ "$rc" = 2 ] && exit 1
[ "$rc" = 0 ] || { err "uploaded $PUB_ASSET but could not upload $SUM_ASSET to the release $TAG of $PIRATES64; the release does not read as signed. $broken"; exit 1; }
for i in 1 2 3; do lookup "$SUM_ASSET" && [ "$A_N" = 1 ] && break; sleep "$RETRY_SLEEP"; done
[ "$A_N" = 1 ] || { err "cannot read back $SUM_ASSET. $broken"; exit 1; }
[ "$(recorded "$A_ID")" = "$out_sha" ] || { err "the $SUM_ASSET on the release does not record $out_sha. $broken"; exit 1; }
echo "$TAG: attached $PUB_ASSET (sha256 $out_sha) and $SUM_ASSET to https://github.com/$PIRATES64/releases/tag/$TAG"

# Our own legacy .7z and its checksum (a release signed before the switch to .zip): removed once the zip is in place, only when they agree.
if [ -n "$LEGACY_PUB" ] && [ -n "$LEGACY_SUM" ]; then
  lp_n="" ls_n=""
  if read_rel && pick "$LEGACY_PUB"; then lp_n=$A_N lp_id=$A_ID lp_dig=$A_DIG; pick "$LEGACY_SUM" && { ls_n=$A_N ls_id=$A_ID; }; fi
  if [ -z "$lp_n" ] || [ -z "$ls_n" ]; then
    echo "::warning::could not read the release to remove our legacy $LEGACY_PUB / $LEGACY_SUM; they are left alone"
  elif [ "$lp_n" = 1 ] && [ "$ls_n" = 1 ]; then
    lp_sha=$(asset_sha "$lp_id" "$lp_dig") || lp_sha=""
    if [ -n "$lp_sha" ] && [ "$(recorded "$ls_id")" = "$lp_sha" ]; then
      gh api -X DELETE "repos/$PIRATES64/releases/assets/$ls_id" >/dev/null && gh api -X DELETE "repos/$PIRATES64/releases/assets/$lp_id" >/dev/null \
        && echo "$TAG: removed our legacy $LEGACY_PUB and $LEGACY_SUM" || echo "::warning::could not remove our legacy $LEGACY_PUB / $LEGACY_SUM from $PIRATES64 release $TAG"
    else
      echo "::warning::the release $TAG has a $LEGACY_PUB that is not our signed one; it is left alone"
    fi
  fi
fi
