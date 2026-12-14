#!/bin/bash
# Prints the release notes of an extras release (stdout). All inputs are environment variables:
# UPSTREAM PIRATES64 FORK (owner/repo), VER (upstream version, 1.2.4), EXTRAS_TAG (1.2.4-extras), EXTRAS_SHA (the extras commit that was
# built), REPORT (dir with report.tsv, meta.tsv and label, from plan.sh), PLAIN_URL (the plain release of VER: the fork's signed
# one, or upstream's official one), PLAIN_KIND (signed or official), ZIP_NAME, ZIP_SHA, SIGN_LINE (one line on signing and
# notarization), WORKFLOW_URL.
set -euo pipefail
: "${UPSTREAM:?}" "${PIRATES64:?}" "${FORK:?}" "${VER:?}" "${EXTRAS_TAG:?}" "${EXTRAS_SHA:?}" "${REPORT:?}" "${PLAIN_URL:?}" "${PLAIN_KIND:?}" "${ZIP_NAME:?}" "${ZIP_SHA:?}" "${SIGN_LINE:?}"
label=$(cat "$REPORT/label")
meta() { awk -F'\t' -v k="$1" '$1 == k {print $2}' "$REPORT/meta.tsv"; }
base=$(meta base) relc=$(meta release_commit) count=$(meta release_count)
fork_url="${GITHUB_SERVER_URL:-https://github.com}/$FORK"
rel_url="https://github.com/$PIRATES64/releases/tag/$VER"

echo "Pirates64 $VER + extras (unofficial: upstream plus features not in upstream)"
echo
echo "## What this build is"
echo
if [ -n "$relc" ] && [ "$base" = "$relc" ]; then
  basephrase="upstream's [$VER release]($rel_url) (source commit [\`${base:0:7}\`](https://github.com/$UPSTREAM/commit/$base))"
elif [ -n "$count" ]; then
  basephrase="upstream \`main\` at [\`${base:0:7}\`](https://github.com/$UPSTREAM/commit/$base) ($count commit$([ "$count" = 1 ] || echo s) newer than the [$VER release]($rel_url))"
else
  basephrase="upstream \`main\` at [\`${base:0:7}\`](https://github.com/$UPSTREAM/commit/$base) (newer than the [$VER release]($rel_url))"
fi
echo "An **unofficial** macOS build from the [${FORK%%/*} fork]($fork_url), **not an upstream release**: $basephrase with these extras:"
echo
# group <heading> <pending|other>: the extras of one group
group() {
  local status b sha pr state comment st n=0
  while IFS=$'\t' read -r status b sha pr state comment; do
    [ "$status" = included ] || continue
    if [ "$2" = pending ]; then [ "$state" = open ] || continue; else [ "$state" != open ] || continue; fi
    case "$state" in
      open)   st="[PR #$pr](https://github.com/$UPSTREAM/pull/$pr)";;
      closed) st="closed upstream without merging: [PR #$pr](https://github.com/$UPSTREAM/pull/$pr)";;
      merged) st="merged upstream after this base: [PR #$pr](https://github.com/$UPSTREAM/pull/$pr)";;
      *)      st="";;
    esac
    [ "$comment" != - ] || comment=""
    if [ "$n" = 0 ]; then echo "$1"; echo; fi
    n=$((n + 1))
    echo "- \`$b\` ([\`${sha:0:7}\`]($fork_url/commit/$sha)):${comment:+ $comment.}${st:+ $st.}"
  done < "$REPORT/report.tsv"
  if [ "$n" -gt 0 ]; then echo; fi
}
group "Not in upstream:" other
group "Proposed upstream, not merged yet (if upstream merges one, it will be in the official release too):" pending
skipped=$(awk -F'\t' '$1 == "in-upstream" {print}' "$REPORT/report.tsv")
if [ -n "$skipped" ]; then
  echo "Already in upstream, so not extras any more:"
  echo
  while IFS=$'\t' read -r status b sha pr state comment; do
    if [ "$pr" != - ]; then echo "- \`$b\`: its [PR #$pr](https://github.com/$UPSTREAM/pull/$pr) is merged upstream."
    else echo "- \`$b\`: upstream already contains its commits."; fi
  done <<<"$skipped"
  echo
fi
if [ "$PLAIN_KIND" = signed ]; then
  echo "Who it is for: players who want these extras. Everyone else should use the [plain signed release]($PLAIN_URL)."
else
  echo "Who it is for: players who want these extras. Everyone else should use the [official release]($PLAIN_URL)."
fi
echo
echo "Support: problems with the extras go to [this fork's issues]($fork_url/issues), not upstream's. A problem that also happens on the plain build can be reported upstream."
echo
echo "Version: the app reports $VER, like the plain build. The main menu's version line (bottom right) ends in ($EXTRAS_TAG). The \`PiratesBuild\` key of the app's Info.plist says this is the extras build and what it contains:"
echo
echo "    defaults read /path/to/Pirates64.app/Contents/Info PiratesBuild"
echo
echo "## Technical details"
echo
echo "- Contents: $EXTRAS_TAG ($label)"
echo "- Built from the fork's \`extras\` branch at [\`${EXTRAS_SHA:0:7}\`]($fork_url/commit/$EXTRAS_SHA): upstream \`main\` and the branches above, merged by the maintainer"
echo "- Signing: $SIGN_LINE"
echo "- $ZIP_NAME, SHA-256 \`$ZIP_SHA\`"
echo "- Source: tag \`$EXTRAS_TAG\` on this fork, the \`extras\` branch's commit \`$EXTRAS_SHA\` (GPG-signed by the maintainer; GitHub shows it as Verified). Built in [this run](${WORKFLOW_URL:-https://github.com/$FORK/actions})."
echo "- Apart from the code signing and the \`PiratesBuild\` key, it is a build of exactly that source."
