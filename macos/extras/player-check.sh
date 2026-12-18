#!/bin/bash
# Before the sign approval: which "New since" bullets will have no player text. Reads <report dir>/new.tsv (from plan.sh) and uses the same
# lookup as notes.sh (player-lib.sh). One ::warning:: each, plus a section appended to $GITHUB_STEP_SUMMARY. Never fails.
#   player-check.sh <report dir>      (env: VER, optional PLAYER_NOTES)
set -uo pipefail
{
  REPORT=${1:-}; VER=${VER:-?}
  . "$(dirname "$0")/player-lib.sh"
  missing=()
  if [ -s "$REPORT/new.tsv" ] && [ "$(head -1 "$REPORT/new.tsv" | cut -d' ' -f1)" = range ]; then
    while IFS=$'\t' read -r kind a b title pnote; do
      case "$kind" in
        pr)     key="#$a"; ref="#$a"; pn=${pnote:-};;
        commit) key="${a:0:7}"; ref="${a:0:7}"; pn="";;
        *)      continue;;
      esac
      [ -z "$(player_lookup "$key" "$pn")" ] || continue
      title=$(printf '%s' "$title" | tr -d '[:cntrl:]')
      missing+=("$ref $title")
      echo "::warning::New since $VER: $ref has no player-friendly text (\"$title\"); add a line \"$key <text>\" to macos/extras/player-notes.txt on the signing branch before approving the sign job"
    done < "$REPORT/new.tsv"
  fi
  if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then
    {
      echo "### New since bullets"
      echo
      if [ "${#missing[@]}" = 0 ]; then
        echo "All New since bullets have player text."
      else
        echo "New since bullets without player text (the release notes would show the raw title):"
        echo
        for m in "${missing[@]}"; do echo "- $m"; done
        echo
        echo "Add a line \`#<PR> <text>\` (or \`<sha7> <text>\`) to \`macos/extras/player-notes.txt\` on the \`signing\` branch, and push, before approving the sign job."
      fi
      echo
    } >> "$GITHUB_STEP_SUMMARY"
  fi
} || true
exit 0
