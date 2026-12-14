#!/bin/bash
# Prints the release notes of an extras release (stdout). All inputs are environment variables:
# UPSTREAM PIRATES64 FORK (owner/repo), TAG (upstream version, 1.2.4), EXTRAS_TAG (1.2.4-extras), COMMIT (upstream source commit),
# HEAD_SHA (the merged commit), REPORT (dir with report.tsv and label, from merge.sh), PLAIN_URL (the plain signed release),
# ZIP_NAME, ZIP_SHA, SIGN_LINE (one line on signing and notarization), WORKFLOW_URL.
set -euo pipefail
: "${UPSTREAM:?}" "${PIRATES64:?}" "${FORK:?}" "${TAG:?}" "${EXTRAS_TAG:?}" "${COMMIT:?}" "${HEAD_SHA:?}" "${REPORT:?}" "${PLAIN_URL:?}" "${ZIP_NAME:?}" "${ZIP_SHA:?}" "${SIGN_LINE:?}"
label=$(cat "$REPORT/label")

echo "Pirates64 $TAG + extras (unofficial: upstream $TAG plus features not in upstream)"
echo
echo "## What this build is"
echo
fork_url="${GITHUB_SERVER_URL:-https://github.com}/$FORK"
echo "An **unofficial** macOS build from the [${FORK%%/*} fork]($fork_url), **not an upstream release**: upstream's [$TAG release](https://github.com/$PIRATES64/releases/tag/$TAG) (source commit [\`${COMMIT:0:7}\`](https://github.com/$UPSTREAM/commit/$COMMIT)) with these extras merged in:"
echo
# group <heading> <pending|other>: the merged branches of one group
group() {
  local status b sha pr state comment st n=0 line
  while IFS=$'\t' read -r status b sha pr state comment; do
    [ "$status" = included ] || continue
    if [ "$2" = pending ]; then [ "$state" = open ] || continue; else [ "$state" != open ] || continue; fi
    case "$state" in
      open)   st="[PR #$pr](https://github.com/$UPSTREAM/pull/$pr)";;
      closed) st="closed upstream without merging: [PR #$pr](https://github.com/$UPSTREAM/pull/$pr)";;
      *)      st="";;
    esac
    [ "$comment" != - ] || comment=""
    if [ "$n" = 0 ]; then echo "$1"; echo; fi
    n=$((n + 1))
    echo "- \`$b\` ([\`${sha:0:7}\`]($fork_url/commit/$sha)):${comment:+ $comment.}${st:+ $st.}"
  done < "$REPORT/report.tsv"
  if [ "$n" -gt 0 ]; then echo; fi
}
group "Not in upstream (rejected, or fork only):" other
group "Proposed upstream, not merged yet (if upstream merges one, it will be in the official release too):" pending
skipped=$(awk -F'\t' '$1 == "in-upstream" || $1 == "in-release" {print}' "$REPORT/report.tsv")
if [ -n "$skipped" ]; then
  echo "Already in upstream, so not extras any more:"
  echo
  while IFS=$'\t' read -r status b sha pr state comment; do
    case "$status" in
      in-upstream) echo "- \`$b\`: its [PR #$pr](https://github.com/$UPSTREAM/pull/$pr) is merged upstream.";;
      *)           echo "- \`$b\`: the release already contains its commits.";;
    esac
  done <<<"$skipped"
else
  echo "Nothing the fork's \`extras\` branch includes is in upstream yet."
fi
echo
echo "Who it is for: players who want these extras. Everyone else should use the [plain signed release]($PLAIN_URL)."
echo
echo "Support: problems with the extras go to [this fork's issues]($fork_url/issues), not upstream's. A problem that also happens on the plain build can be reported upstream."
echo
echo "Version: the app reports $TAG, like the plain build. The main menu's version line (bottom right) ends in ($EXTRAS_TAG). The \`PiratesBuild\` key of the app's Info.plist says this is the extras build and what it contains:"
echo
echo "    defaults read /path/to/Pirates64.app/Contents/Info PiratesBuild"
echo
echo "## Technical details"
echo
echo "- Contents: $EXTRAS_TAG ($label)"
if [ -f "$REPORT/plan.tsv" ]; then
  read -r mb msha < <(awk -F'\t' '$1=="merge"{print $2, $3}' "$REPORT/plan.tsv")
  echo "- Merged: the fork's \`$mb\` branch at [\`${msha:0:7}\`]($fork_url/commit/$msha), which already holds the extras above with their conflicts resolved"
fi
echo "- Signing: $SIGN_LINE"
echo "- $ZIP_NAME, SHA-256 \`$ZIP_SHA\`"
echo "- Source: tag \`$EXTRAS_TAG\` on this fork, commit \`$HEAD_SHA\`. That is a merge commit made by CI in [this run](${WORKFLOW_URL:-https://github.com/$FORK/actions}): it is **not GPG-signed** and GitHub shows it as unverified. The upstream commit and the \`extras\` branch's own commits are unchanged."
echo "- Apart from the code signing and the \`PiratesBuild\` key, it is a build of exactly that source."
