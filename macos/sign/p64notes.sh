#!/bin/bash
# The Mac line of the notes of a Pannoniae/pirates64 release, after our signed disk image replaced upstream's un-notarized zip. Used by sign-macos.yml
# (the sign job, right after "Attach to the pirates64 release"). Upstream's notes say the Mac app is not notarized and how to get past that;
# this replaces that one line:
#   **Mac:** download `Pirates64-macOS-arm64.dmg`. It is signed and notarized, so macOS opens it normally.
# A line is replaced only when it starts with "**Mac" (any case; "**macOS" too) AND says it is not notarized / not signed (isn't, is not, not,
# un-, un; ' or ’), and ONLY when exactly one line matches. The rest of the body is kept byte for byte (CRLF, trailing newline). Zero or several
# matches, a body that changed between the two reads, an unreadable release: a ::warning:: and nothing is written. Only the `body` field is
# sent (PATCH by release id), never the title, tag, draft, prerelease or latest flags. Best effort: every outcome exits 0.
# Environment: GH_TOKEN (PIRATES64_TOKEN), PIRATES64 (owner/repo), TAG, PUB_ASSET, SUM_ASSET (our two assets must be on the release),
# REL_ID (optional: the release id detect saw).
set -uo pipefail

: "${PIRATES64:?}" "${TAG:?}" "${PUB_ASSET:?}" "${SUM_ASSET:?}"
REL_ID=${REL_ID:-}
NEW='**Mac:** download `'"$PUB_ASSET"'`. It is signed and notarized, so macOS opens it normally.'
# a line of the Mac paragraph that says the app is not notarized / not signed
RE='^\*\*mac.*\b(isn['"'"'’]t|is not|not|un-?)\s*(notarized|signed)'

warn() { echo "::warning::$TAG: $*; the Mac line of the release notes of $PIRATES64 is left as it is"; exit 0; }

dir=$(mktemp -d "${RUNNER_TEMP:-/tmp}/p64notes.XXXXXX") || warn "no temporary folder"
trap 'rm -rf "$dir"' EXIT

# read <file>: the release JSON of the tag into <file>; 1 when it cannot be read or is not a published release with a text body
read_rel() {
  gh api "repos/$PIRATES64/releases/tags/$TAG" > "$1" 2>/dev/null && [ -s "$1" ] || return 1
  jq -e '(.id | type == "number") and (.body | type == "string") and .draft == false and .prerelease == false' "$1" >/dev/null 2>&1
}

read_rel "$dir/rel1.json" || warn "cannot read the release (or it has no body, or is a draft or prerelease)"
id=$(jq -r '.id' "$dir/rel1.json") || warn "cannot read the release id"
[[ "$id" =~ ^[0-9]+$ ]] || warn "the release id is not a number"
if [ -n "$REL_ID" ] && [ "$id" != "$REL_ID" ]; then warn "the release was replaced since detect"; fi
# our disk image must be there with its checksum (the swap happened or was found done)
jq -e --arg a "$PUB_ASSET" --arg s "$SUM_ASSET" '[.assets[] | select(.state == "uploaded") | .name] as $n | ($n | index($a)) != null and ($n | index($s)) != null' "$dir/rel1.json" >/dev/null 2>&1 \
  || warn "the release does not hold our $PUB_ASSET and $SUM_ASSET"
jq -j '.body' "$dir/rel1.json" > "$dir/body1" || warn "cannot read the notes"
[ -s "$dir/body1" ] || warn "the notes are empty"

n=$(jq -r --arg re "$RE" '[.body | split("\n")[] | select(test($re; "i"))] | length' "$dir/rel1.json") || warn "cannot search the notes"
[[ "$n" =~ ^[0-9]+$ ]] || warn "cannot search the notes"
if [ "$n" = 0 ]; then
  ok=$(jq -r --arg new "$NEW" '[.body | split("\n")[] | sub("\r$"; "") | select(. == $new)] | length' "$dir/rel1.json") || warn "cannot search the notes"
  if [ "$ok" != 0 ]; then echo "$TAG: the Mac line of the release notes of $PIRATES64 is already right; nothing to do"; exit 0; fi
  warn "no line of the notes starts with **Mac and says the app is not notarized"
fi
[ "$n" = 1 ] || warn "$n lines of the notes match (exactly one is expected)"

# the one line replaced, a trailing CR (CRLF notes) kept; everything else untouched, the trailing newline state too (split / join on LF)
jq -j --arg re "$RE" --arg new "$NEW" '.body | split("\n") | map(if test($re; "i") then $new + (if endswith("\r") then "\r" else "" end) else . end) | join("\n")' "$dir/rel1.json" > "$dir/body.new" \
  || warn "cannot build the new notes"
[ -s "$dir/body.new" ] || warn "the new notes are empty"
jq -n --rawfile b "$dir/body.new" '{body: $b}' > "$dir/payload.json" || warn "cannot build the request"

# right before writing: the same release and the same notes as first read
read_rel "$dir/rel2.json" || warn "cannot read the release again before writing"
jq -j '.body' "$dir/rel2.json" > "$dir/body2" || warn "cannot read the notes again"
[ "$(jq -r '.id' "$dir/rel2.json")" = "$id" ] && cmp -s "$dir/body1" "$dir/body2" || warn "the release or its notes changed while this ran, so nothing is written"

gh api -X PATCH "repos/$PIRATES64/releases/$id" --input "$dir/payload.json" > "$dir/patch.json" 2>"$dir/patch.err" \
  || warn "cannot update the notes ($(head -c 300 "$dir/patch.err" | tr '\n' ' '))"

# read back
if read_rel "$dir/rel3.json" && jq -j '.body' "$dir/rel3.json" > "$dir/body3" && cmp -s "$dir/body.new" "$dir/body3"; then
  echo "$TAG: the Mac line of the release notes of $PIRATES64 now says the app is signed and notarized"
else
  echo "::warning::$TAG: the notes of $PIRATES64 were sent but reading them back does not give what was sent; check them by hand: https://github.com/$PIRATES64/releases/tag/$TAG"
fi
exit 0
