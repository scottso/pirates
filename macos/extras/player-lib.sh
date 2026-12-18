# Shared by notes.sh and player-check.sh, so the notes and the check before the sign approval cannot disagree. Source it; needs VER.
# player_lookup <key> <body note>: the player-friendly text of a "New since" bullet, or nothing when there is none. In order: the
# maintainer's line in player-notes.txt ("#<PR> <text>" or "<sha7> <text>"; lines starting with "#" and a non-digit are comments),
# then the PR body's "Player note:" (already one clean line, from plan.sh).
PLAYER_NOTES=${PLAYER_NOTES:-$(dirname "${BASH_SOURCE[0]}")/player-notes.txt}
player_lookup() {
  local t=""
  if [ -f "$PLAYER_NOTES" ]; then
    t=$(awk -v k="$1" '{ sub(/\r$/, ""); if ($0 ~ /^[ \t]*#[^0-9]/ || $0 ~ /^[ \t]*#?$/) next
      if ($1 == k) { sub(/^[ \t]*[^ \t]+[ \t]*/, ""); print; exit } }' "$PLAYER_NOTES" | tr '\t' ' ' | tr -d '[:cntrl:]')
  fi
  if [ -z "$t" ]; then t=$(printf '%s' "$2" | tr '\t' ' ' | tr -d '[:cntrl:]'); fi
  printf '%s' "$t"
}
