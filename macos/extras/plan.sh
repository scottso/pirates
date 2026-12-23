#!/bin/bash
# The plan and report of an "extras" build. Nothing is merged: the build is the fork's `extras` branch at one commit, which the
# maintainer or the update job made (upstream `main` merged in, then each extra's branch; the maintainer's merges are GPG-signed, the update job's are signed by GitHub). This script only works out and
# checks what that commit is, for the build label and the release notes.
#
#   plan.sh <workdir> <extras commit> <version> <report dir>
#
# It reads extras.txt (EXTRAS_FILE), fetches upstream's `main` and the fork's branches into <workdir> (a scratch clone, no checkout)
# and
#   - pins every branch listed in extras.txt to its commit and requires it to be an ancestor of the extras commit (else:
#     error, `extras` is behind that branch);
#   - takes BASE = git merge-base <extras commit> <upstream main>, the upstream state the extras sit on;
#   - finds the upstream commit of the <version> release (the fork's plain signed release notes, "from the commit <url>", else an
#     upstream tag v<version> or <version>) and counts the commits BASE is newer by; an extras commit older than that release
#     is an error (merge upstream main into `extras`);
#   - asks the upstream API whether each listed PR is merged; a branch counts as in upstream only if its commit (or its PR's
#     merge commit) is an ancestor of BASE.
#
# Environment: UPSTREAM, PIRATES64, FORK (owner/repo; the first two read only), GH_TOKEN (read access to the fork, the upstream API),
# EXTRAS_FILE.
# Test hooks: FORK_GIT_URL (default https://github.com/$FORK.git), UPSTREAM_GIT_URL (default https://github.com/$UPSTREAM.git),
# FETCH_FILTER (default --filter=blob:none, "none" for no filter), FORK_ASSET (default Pirates64-macOS-arm64.dmg: the file that marks
# the fork's plain signed release; not the workflow's PLAIN_ASSET, which is resign.sh's output name), FORK_ASSET_LEGACY (default
# Pirates64-macOS-arm64.zip: the same mark on releases signed before the signed build became a disk image).
# Output in <report dir>: label, meta.tsv (key, value: base, release_commit, release_count, extras, plain), report.tsv (status,
# branch, sha, pr, pr state, comment). Statuses: internal (an internal: line: build plumbing, kept out of the user-facing lists);
# included; in-upstream (already in BASE, so not an extra any more). A merged PR whose commits are not in BASE yet stays
# `included` (state merged). A branch listed without a PR number counts as in upstream only when BASE contains its commit.
# new.tsv (the notes' "New since" list): "unknown" when there is no release commit to count from, else "range <release commit>" and then
# "pr<TAB><number><TAB><sha><TAB><title><TAB><player note>" per upstream PR merged and "commit<TAB><sha><TAB>-<TAB><subject>" per direct commit on upstream
# main's first-parent history in <release>..BASE (oldest first). The player note is the text of the first line of the PR's body that
# starts with "Player note:" (any case; may sit in a list item or bold), or empty. The body is untrusted: it is only read as data here,
# reduced to one line of plain text of at most 300 characters (control characters, markdown emphasis, code ticks and link targets removed).
# notes.sh picks the bullet's text: macos/extras/player-notes.txt first, then this note, then the title. Never an error.
# Every failure, including network errors, is an error (exit 1). With GITHUB_OUTPUT set, "label=" and "base=" go there.
set -euo pipefail

die() { echo "::error::$*" >&2; exit 1; }
[ $# -eq 4 ] || die "usage: plan.sh <workdir> <extras commit> <version> <report dir>"
WORK=$1 XSHA=$2 VER=$3 REPORT=$4
: "${UPSTREAM:?}" "${PIRATES64:?}" "${FORK:?}" "${GH_TOKEN:?}" "${EXTRAS_FILE:?}"
FORK_GIT_URL=${FORK_GIT_URL:-https://github.com/$FORK.git}
UPSTREAM_GIT_URL=${UPSTREAM_GIT_URL:-https://github.com/$UPSTREAM.git}
export FORK_ASSET=${FORK_ASSET:-Pirates64-macOS-arm64.dmg}     # exported: the jq below reads both as env.*
export FORK_ASSET_LEGACY=${FORK_ASSET_LEGACY:-Pirates64-macOS-arm64.zip}
filter=(--filter=blob:none)
[ "${FETCH_FILTER:-}" != none ] || filter=()
[[ "$XSHA" =~ ^[0-9a-f]{40}$ ]] || die "not a commit id: $XSHA"
[[ "$VER" =~ ^[0-9]+(\.[0-9]+)*$ ]] || die "not a version: $VER"
[ -f "$EXTRAS_FILE" ] || die "no $EXTRAS_FILE"
mkdir -p "$REPORT"
WORK=$(cd "$(dirname "$WORK")" && pwd)/$(basename "$WORK"); REPORT=$(cd "$REPORT" && pwd)
EXTRAS_FILE=$(cd "$(dirname "$EXTRAS_FILE")" && pwd)/$(basename "$EXTRAS_FILE")
: > "$REPORT/report.tsv"

# The token reaches the fork only, never the upstream repository.
auth=$(printf 'x-access-token:%s' "$GH_TOKEN" | base64 | tr -d '\n')
echo "::add-mask::$auth"
git_() { git -c "http.$FORK_GIT_URL.extraheader=AUTHORIZATION: basic $auth" -c core.hooksPath=/dev/null "$@"; }
valid_branch() { [[ "$1" =~ ^[A-Za-z0-9._/-]+$ ]] && [[ "$1" != -* ]] && [[ "$1" != *..* ]]; }

rm -rf "$WORK"
git init -q "$WORK"
cd "$WORK"
git remote add upstream "$UPSTREAM_GIT_URL"
git remote add fork "$FORK_GIT_URL"

# Without file contents (the repository is large). Upstream's main is fetched whole (history, no blobs): BASE and the counts need it.
git fetch -q --no-tags ${filter[@]+"${filter[@]}"} upstream "+refs/heads/main:refs/remotes/upstream/main" || die "cannot fetch upstream's main"
fetch_branch() { # <branch>: fetches it, prints its commit
  git_ fetch -q --no-tags ${filter[@]+"${filter[@]}"} fork "+refs/heads/$1:refs/remotes/fork/$1" || die "cannot fetch the branch $1 of $FORK"
  git rev-parse --verify -q "refs/remotes/fork/$1^{commit}" || die "the branch $1 has no commit"
}
fetch_branch extras >/dev/null
git cat-file -e "$XSHA^{commit}" 2>/dev/null || die "the commit $XSHA is not in the fork's extras branch (it was rewritten?)"
git merge-base --is-ancestor "$XSHA" refs/remotes/fork/extras || die "the commit $XSHA is not in the fork's extras branch"
BASE=$(git merge-base "$XSHA" refs/remotes/upstream/main) || die "extras shares no history with upstream's main"
[ "$BASE" != "$XSHA" ] || die "extras adds nothing: upstream's main already contains it"

# The upstream commit of the release: the fork's plain signed release first (its notes, as sign-macos.yml writes them, have the line
# "- Commit: [`<sha>`](<upstream url>/commit/<sha>), built by upstream run ..."), then an upstream tag. Unknown is allowed.
RELC=""
notes=$(gh release view "$VER" --repo "$FORK" --json body,isDraft,isPrerelease,assets \
  --jq 'select(.isDraft == false and .isPrerelease == false and ([.assets[].name] | (index(env.FORK_ASSET) != null) or (index(env.FORK_ASSET_LEGACY) != null))) | .body' 2>/dev/null) || notes=""
PLAIN=official
if [ -n "$notes" ]; then
  PLAIN=signed
  RELC=$(printf '%s\n' "$notes" | sed -n "s#.*https://github.com/$UPSTREAM/commit/\([0-9a-f]\{40\}\).*#\1#p" | head -1)
fi
if [ -z "$RELC" ]; then
  for name in "v$VER" "$VER"; do
    ref=$(gh api "repos/$UPSTREAM/git/ref/tags/$name" --jq '.object.type + " " + .object.sha' 2>/dev/null) || continue
    case "$ref" in
      "commit "*) RELC=${ref#* };;
      "tag "*)    RELC=$(gh api "repos/$UPSTREAM/git/tags/${ref#* }" --jq 'select(.object.type == "commit") | .object.sha' 2>/dev/null) || RELC="";;
    esac
    [ -z "$RELC" ] || break
  done
fi
COUNT=""
if [ -n "$RELC" ]; then
  [[ "$RELC" =~ ^[0-9a-f]{40}$ ]] || die "bad release commit '$RELC'"
  if ! git cat-file -e "$RELC^{commit}" 2>/dev/null; then
    git fetch -q --no-tags ${filter[@]+"${filter[@]}"} upstream "$RELC" || die "cannot fetch the $VER release commit $RELC"
  fi
  git merge-base --is-ancestor "$RELC" "$BASE" || die "extras (on upstream ${BASE:0:7}) is older than the $VER release (${RELC:0:7}): merge upstream's main into extras and push"
  COUNT=$(git rev-list --count "$RELC..$BASE")
fi

# What upstream changed since the release: the first-parent history of upstream main in RELC..BASE. A merge commit "Merge pull request #N
# from ..." has the PR title as the first line of its body; any other commit is listed by its subject. Failures here never fail the plan.
# player_note <pr>: the "Player note:" line of the PR's body, as one clean line (empty when there is none or the PR cannot be read).
player_note() {
  gh api "repos/$UPSTREAM/pulls/$1" --jq '.body // ""' </dev/null 2>/dev/null | tr -d '\r' | awk '
    { l = tolower($0)
      if (match(l, /^[ \t>*+-]*([0-9]+[.)])?[ \t]*[*_]*player note[*_]*[ \t]*:[*_]*[ \t]*/)) { print substr($0, RLENGTH + 1); exit } }' |
    sed -e 's/\[\([^]]*\)\]([^)]*)/\1/g' -e 's/[*`]//g' -e 's/<[^>]*>//g' |
    tr '\t' ' ' | tr -d '[:cntrl:][]@' | sed -e 's/  */ /g' -e 's/^ //' -e 's/ $//' | cut -c1-300 || true
}

if [ -z "$RELC" ]; then
  echo unknown > "$REPORT/new.tsv"
else
  {
    echo "range $RELC"
    git rev-list --first-parent --reverse "$RELC..$BASE" | while IFS= read -r c; do
      subj=$(git show -s --format=%s "$c" | tr '\t' ' ')
      if [[ "$subj" =~ ^Merge\ pull\ request\ \#([0-9]+)\  ]]; then
        title=$(git show -s --format=%b "$c" | tr '\t' ' ' | sed -e '/^[[:space:]]*$/d' -e 's/^ *//' -e 's/ *$//' | head -1)
        printf 'pr\t%s\t%s\t%s\t%s\n' "${BASH_REMATCH[1]}" "$c" "${title:-$subj}" "$(player_note "${BASH_REMATCH[1]}")"
      else
        printf 'commit\t%s\t-\t%s\n' "$c" "$subj"
      fi
    done
  } > "$REPORT/new.tsv.tmp" 2>/dev/null && mv "$REPORT/new.tsv.tmp" "$REPORT/new.tsv" || echo unknown > "$REPORT/new.tsv"
fi

# The branches extras.txt lists.
label=""
seen=" "
while IFS= read -r line || [ -n "$line" ]; do
  line=${line%%$'\r'}
  kind=""
  case "$line" in "includes:"*) kind=includes;; "internal:"*) kind=internal;; "build:"*) read -r _ bt _ <<<"$line"; [ "${bt:-}" = extras ] || die "extras.txt: build: must name extras, not '${bt:-}'"; continue;; *) continue;; esac
  # Only " | " (space, bar, space) starts a private note; strip it before anything else is parsed.
  body=${line%% | *}
  # "--" ends the options of the line as documented: the words after the branch (and the #PR) are the description, taken as is.
  read -r _ b w2 rest <<<"$body" || true
  valid_branch "${b:-}" || die "extras.txt: bad branch name '${b:-}'"
  case "$seen" in *" $b "*) die "extras.txt: $b is listed twice";; esac
  seen="$seen$b "
  pr=- state=- comment="${w2:-}${rest:+ $rest}"
  [ "$kind" != internal ] || state=internal
  mcs=""
  if [ "$kind" = includes ] && [[ "${w2:-}" =~ ^#([0-9]+)$ ]]; then
    pr=${BASH_REMATCH[1]} comment=${rest:-}
    info=$(gh api "repos/$UPSTREAM/pulls/$pr" --jq '(if .merged then "merged" else .state end) + " " + (.merge_commit_sha // "")') || die "cannot read PR $UPSTREAM#$pr (branch $b)"
    state=${info%% *}; mcs=${info#"$state"}; mcs=${mcs# }
    [[ "$state" =~ ^(merged|open|closed)$ ]] || die "unexpected state '$state' of PR $pr"
  fi
  sha=$(fetch_branch "$b")
  git merge-base --is-ancestor "$sha" "$XSHA" || die "extras is behind $b (its commit ${sha:0:7} is not in extras): merge $b into extras (signed) and push"
  comment=$(printf '%s' "$comment" | tr '\t' ' ' | sed -e 's/^ *//' -e 's/^-- *//' -e 's/^— *//' -e 's/^- *//' -e 's/ *$//'); [ -n "$comment" ] || comment=-
  if [ "$state" = internal ]; then st=internal
  elif git merge-base --is-ancestor "$sha" "$BASE"; then st=in-upstream
  elif [ "$state" = merged ] && [ -n "$mcs" ] && git cat-file -e "$mcs^{commit}" 2>/dev/null && git merge-base --is-ancestor "$mcs" "$BASE"; then st=in-upstream
  else st=included; fi
  printf '%s\t%s\t%s\t%s\t%s\t%s\n' "$st" "$b" "$sha" "$pr" "$state" "$comment" >> "$REPORT/report.tsv"
  case "$st" in included|internal) label="$label, $b@${sha:0:7}";; esac
done < "$EXTRAS_FILE"

label="upstream main ${BASE:0:7} + extras@${XSHA:0:7}${label:+ (includes ${label#, })}"
printf 'base\t%s\nrelease_commit\t%s\nrelease_count\t%s\nextras\t%s\nplain\t%s\n' "$BASE" "$RELC" "$COUNT" "$XSHA" "$PLAIN" > "$REPORT/meta.tsv"
echo "$label" > "$REPORT/label"
echo "base $BASE; release ${RELC:-unknown}${COUNT:+ ($COUNT commits older than base)}; $label"
cat "$REPORT/report.tsv"
if [ -n "${GITHUB_OUTPUT:-}" ]; then { echo "base=$BASE"; echo "label=$label"; } >> "$GITHUB_OUTPUT"; fi
