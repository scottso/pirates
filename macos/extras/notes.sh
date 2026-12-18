#!/bin/bash
# Prints the release notes of an extras release (stdout). All inputs are environment variables:
# UPSTREAM PIRATES64 FORK (owner/repo), VER (upstream version, 1.2.4), EXTRAS_TAG (1.2.4-extras), EXTRAS_SHA (the extras commit that was
# built), REPORT (dir with report.tsv, meta.tsv and label, from plan.sh), PLAIN_URL (the official release of VER), ZIP_NAME, ZIP_SHA, SIGN_LINE (one line on signing and
# notarization), WORKFLOW_URL.
# Optional, for the Linux and Windows .zip files when they were built and are attached: LINUX_NAME and LINUX_SHA, WINDOWS_NAME and
# WINDOWS_SHA (each pair set or both unset). PLAYER_NOTES (default: player-notes.txt next to this script): see "player_text" below. With neither pair the notes are those of a macOS-only release (the same text, without
# the sections that name several files).
set -euo pipefail
: "${UPSTREAM:?}" "${PIRATES64:?}" "${FORK:?}" "${VER:?}" "${EXTRAS_TAG:?}" "${EXTRAS_SHA:?}" "${REPORT:?}" "${PLAIN_URL:?}" "${ZIP_NAME:?}" "${ZIP_SHA:?}" "${SIGN_LINE:?}"
label=$(cat "$REPORT/label")
LINUX_NAME=${LINUX_NAME:-} LINUX_SHA=${LINUX_SHA:-} WINDOWS_NAME=${WINDOWS_NAME:-} WINDOWS_SHA=${WINDOWS_SHA:-}
[ -z "$LINUX_NAME" ] || [ -n "$LINUX_SHA" ] || { echo "LINUX_NAME without LINUX_SHA" >&2; exit 1; }
[ -z "$WINDOWS_NAME" ] || [ -n "$WINDOWS_SHA" ] || { echo "WINDOWS_NAME without WINDOWS_SHA" >&2; exit 1; }
others=false
if [ -n "$LINUX_NAME" ] || [ -n "$WINDOWS_NAME" ]; then others=true; fi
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
if [ "$others" = true ]; then
  echo "An **unofficial** build from the [${FORK%%/*} fork]($fork_url), **not an upstream release**: $basephrase with these extras:"
else
  echo "An **unofficial** macOS build from the [${FORK%%/*} fork]($fork_url), **not an upstream release**: $basephrase with these extras:"
fi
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
# player_text <key> <fallback title> <body note>: the words of a "New since" bullet. In order: the maintainer's line in player-notes.txt
# ("#<PR> <text>" or "<sha7> <text>"; lines starting with "#" and a non-digit are comments), the PR body's "Player note:" (already one
# clean line, from plan.sh), the raw title. The raw title gets a ::warning:: on stderr (notes go to stdout), so the maintainer can add a line.
PLAYER_NOTES=${PLAYER_NOTES:-$(dirname "$0")/player-notes.txt}
player_text() {
  local t=""
  if [ -f "$PLAYER_NOTES" ]; then
    t=$(awk -v k="$1" '{ sub(/\r$/, ""); if ($0 ~ /^[ \t]*#[^0-9]/ || $0 ~ /^[ \t]*#?$/) next
      if ($1 == k) { sub(/^[ \t]*[^ \t]+[ \t]*/, ""); print; exit } }' "$PLAYER_NOTES" | tr '\t' ' ' | tr -d '[:cntrl:]')
  fi
  if [ -z "$t" ]; then t=$(printf '%s' "$3" | tr '\t' ' ' | tr -d '[:cntrl:]'); fi
  if [ -z "$t" ]; then
    t=$2
    echo "::warning::New since $VER: $1 has no player-friendly text (no line in macos/extras/player-notes.txt, no \"Player note:\" in the PR); the release notes use its raw title: $2" >&2
  fi
  printf '%s\n' "$t"
}
# What upstream changed since the release (new.tsv from plan.sh: one line per upstream PR merged or direct commit between the release and the built main)
echo "New since $VER (upstream changes in this build):"
echo
if [ -s "$REPORT/new.tsv" ] && [ "$(head -1 "$REPORT/new.tsv" | cut -d' ' -f1)" = range ]; then
  nn=0
  while IFS=$'\t' read -r kind a b title pnote; do
    case "$kind" in
      pr)     echo "- $(player_text "#$a" "$title" "${pnote:-}") ([#$a](https://github.com/$UPSTREAM/pull/$a))"; nn=$((nn + 1));;
      commit) echo "- $(player_text "${a:0:7}" "$title" "") ([\`${a:0:7}\`](https://github.com/$UPSTREAM/commit/$a))"; nn=$((nn + 1));;
    esac
  done < "$REPORT/new.tsv"
  if [ "$nn" = 0 ]; then echo "Nothing new upstream since $VER."; fi
else
  echo "Not listed: the $VER release's commit could not be found, so the upstream changes since it could not be worked out."
fi
echo
if [ "$others" = true ]; then
  # Which file is for which system, and what is signed
  echo "## Which file is for which system"
  echo
  echo "- \`$ZIP_NAME\`: **macOS** (Apple silicon): \`Pirates64.app\` and a \`README.txt\`. Developer ID signed and notarized."
  if [ -n "$LINUX_NAME" ]; then
    echo "- \`$LINUX_NAME\`: **Linux** x86-64, the AppImage and a \`README.txt\`. The .zip stores the AppImage's executable permission; if your unpacker drops it, \`chmod +x\` it. It needs your own copy of the game (the folder with \`Assets\`): it looks for a Steam or GOG install and asks if it finds none."
  fi
  if [ -n "$WINDOWS_NAME" ]; then
    echo "- \`$WINDOWS_NAME\`: **Windows** x64, with its readme as \`pirates64_readme.txt\`. Unpack it into your Pirates! install folder (nothing of the game's own files is replaced)."
  fi
  echo
  echo "Only the macOS file is signed and notarized. The Linux and Windows files are built by this workflow from the same source but are not code-signed (Windows SmartScreen may warn)."
  echo
  if awk -F'\t' '$1 == "included" && $2 == "high-res-assets" {f = 1} END {exit !f}' "$REPORT/report.tsv"; then
    echo "The optional High Res Textures setting reads a \`High Res Assets\` folder that you make from your own game files (each \`README.txt\` says how). On all three systems it goes in your Pirates! folder, next to \`Assets\`."
    echo
  fi
fi
echo "Who it is for: players who want these extras. Everyone else should use the [official release]($PLAIN_URL)."
echo
echo "Support: problems with the extras go to [this fork's issues]($fork_url/issues), not upstream's. A problem that also happens on the plain build can be reported upstream."
echo
if [ "$others" = true ]; then
  echo "Version: the main menu's version line (bottom right) ends in ($EXTRAS_TAG) on every system; before it come the game version and the build's date and commit, as in \`1, 0, 2, 0, (<date>-<commit>)\`. On macOS the app also reports $VER, like the plain build, and the \`PiratesBuild\` key of its Info.plist says this is the extras build and what it contains:"
else
  echo "Version: the app reports $VER, like the plain build. The main menu's version line (bottom right) ends in ($EXTRAS_TAG). The \`PiratesBuild\` key of the app's Info.plist says this is the extras build and what it contains:"
fi
echo
echo "    defaults read /path/to/Pirates64.app/Contents/Info PiratesBuild"
echo
echo "## Technical details"
echo
echo "- Contents: $EXTRAS_TAG ($label)"
echo "- Built from the fork's \`extras\` branch at [\`${EXTRAS_SHA:0:7}\`]($fork_url/commit/$EXTRAS_SHA): upstream \`main\` and the branches above, merged"
if [ "$others" = true ]; then echo "- Signing (macOS file): $SIGN_LINE"; else echo "- Signing: $SIGN_LINE"; fi
echo "- $ZIP_NAME, SHA-256 \`$ZIP_SHA\`"
if [ -n "$LINUX_NAME" ]; then echo "- $LINUX_NAME, SHA-256 \`$LINUX_SHA\`"; fi
if [ -n "$WINDOWS_NAME" ]; then echo "- $WINDOWS_NAME, SHA-256 \`$WINDOWS_SHA\`"; fi
echo "- Source: tag \`$EXTRAS_TAG\` on this fork, the \`extras\` branch's commit \`$EXTRAS_SHA\` (a signed commit, which GitHub shows as Verified). Built in [this run](${WORKFLOW_URL:-https://github.com/$FORK/actions})."
if [ "$others" = true ]; then
  echo "- Apart from the code signing, the \`README.txt\` text written by this workflow and the macOS \`PiratesBuild\` key, they are builds of exactly that source."
else
  echo "- Apart from the code signing, the \`README.txt\` text written by this workflow and the \`PiratesBuild\` key, it is a build of exactly that source."
fi
