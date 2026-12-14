#!/bin/bash
# Builds the source of an "extras" release: the exact upstream commit of a release with the fork's pre-merged branch `extras`
# merged in (one git merge --no-ff). extras.txt also lists what `extras` includes; that list is metadata for the notes and the
# PiratesBuild label, never a merge target. Used twice per release, by the build job (plan mode) and by the sign job (replay
# mode), which must arrive at the same commit: everything that enters the merge commit (parents, message, author, committer,
# dates) is fixed by the plan.
#
#   merge.sh <srcdir> <upstream commit> <plan file> <report dir>
#
# Plan mode (the plan file does not exist; needs EXTRAS_FILE and GH_TOKEN): reads extras.txt, pins `extras` and every included
# branch to its current commit, checks that each included branch is an ancestor of `extras` (else: error, `extras` is behind it),
# asks the upstream API whether an included branch's PR is merged, writes the plan.
# Replay mode (the plan file exists): merges exactly the commit the plan names; EXPECT_HEAD, if set, must come out.
#
# Environment: UPSTREAM (owner/repo, read only), FORK (owner/repo), GH_TOKEN (read access to the fork and the upstream API).
# Test hooks: FORK_GIT_URL (default https://github.com/$FORK.git), FETCH_FILTER (default --filter=blob:none, "none" for no filter).
# Output in <report dir>: head (the merged commit), label, report.tsv (status, branch, sha, pr, pr state, comment), conflict.txt.
# Statuses: internal (an internal: line: build plumbing, kept out of the user-facing lists); included; in-upstream (its PR is merged upstream; still inside `extras`, listed apart in the notes); in-release
# (its commits are already in the release commit). Exit codes: 0 done; 10 the merge conflicted (conflict.txt: the branch, then
# the files); 11 `extras` adds nothing to the release commit; other: error. With GITHUB_OUTPUT set, "head=" and "label=" go there.
set -euo pipefail

die() { echo "::error::$*" >&2; exit 1; }
[ $# -eq 4 ] || die "usage: merge.sh <srcdir> <upstream commit> <plan file> <report dir>"
SRC=$1 COMMIT=$2 PLAN=$3 REPORT=$4
: "${UPSTREAM:?}" "${FORK:?}" "${GH_TOKEN:?}"
FORK_GIT_URL=${FORK_GIT_URL:-https://github.com/$FORK.git}
filter=(--filter=blob:none)
[ "${FETCH_FILTER:-}" != none ] || filter=()
[[ "$COMMIT" =~ ^[0-9a-f]{40}$ ]] || die "not a commit id: $COMMIT"
mkdir -p "$REPORT" "$(dirname "$PLAN")"
SRC=$(cd "$(dirname "$SRC")" && pwd)/$(basename "$SRC"); REPORT=$(cd "$REPORT" && pwd); PLAN=$(cd "$(dirname "$PLAN")" && pwd)/$(basename "$PLAN")
if [ -n "${EXTRAS_FILE:-}" ]; then EXTRAS_FILE=$(cd "$(dirname "$EXTRAS_FILE")" && pwd)/$(basename "$EXTRAS_FILE"); fi
: > "$REPORT/report.tsv"

# The token reaches the fork only, never the upstream repository.
auth=$(printf 'x-access-token:%s' "$GH_TOKEN" | base64 | tr -d '\n')
echo "::add-mask::$auth"
git_() { git -c "http.$FORK_GIT_URL.extraheader=AUTHORIZATION: basic $auth" -c core.hooksPath=/dev/null "$@"; }

rm -rf "$SRC"
git init -q "$SRC"
cd "$SRC"
git remote add upstream "https://github.com/$UPSTREAM.git"
git remote add fork "$FORK_GIT_URL"

# Without file contents (the repository is large); git fetches the blobs a checkout or a merge needs.
git_ fetch -q --no-tags ${filter[@]+"${filter[@]}"} upstream "$COMMIT"
git cat-file -e "$COMMIT^{commit}" || die "the upstream commit $COMMIT was not fetched"
DATE=$(git log -1 --format=%ct "$COMMIT")

fetch_branch() { # <branch>: fetches it, prints its commit
  git_ fetch -q --no-tags ${filter[@]+"${filter[@]}"} fork "+refs/heads/$1:refs/remotes/fork/$1" || die "cannot fetch the branch $1 of $FORK"
  git rev-parse --verify -q "refs/remotes/fork/$1^{commit}"
}
valid_branch() { [[ "$1" =~ ^[A-Za-z0-9._/-]+$ ]] && [[ "$1" != -* ]] && [[ "$1" != *..* ]]; }

if [ ! -f "$PLAN" ]; then
  : "${EXTRAS_FILE:?plan mode needs EXTRAS_FILE}"
  [ -f "$EXTRAS_FILE" ] || die "no $EXTRAS_FILE"
  target=""
  mkdir -p "$(dirname "$PLAN")"
  # Pass 1: the merge target, so the included branches can be checked against it.
  while IFS= read -r line || [ -n "$line" ]; do
    line=${line%%$'\r'}
    case "$line" in
      "merge:"*) [ -z "$target" ] || die "extras.txt: more than one merge: line"
                 read -r _ target _ <<<"$line"
                 valid_branch "${target:-}" || die "extras.txt: bad merge: branch '${target:-}'";;
    esac
  done < "$EXTRAS_FILE"
  [ -n "$target" ] || die "extras.txt has no merge: line"
  tsha=$(fetch_branch "$target") || die "the branch $target has no commit"
  { printf 'base\t%s\ndate\t%s\n' "$COMMIT" "$DATE"; printf 'merge\t%s\t%s\n' "$target" "$tsha"; } > "$PLAN.tmp"
  seen=" "
  while IFS= read -r line || [ -n "$line" ]; do
    line=${line%%$'\r'}
    kind=""
    case "$line" in "includes:"*) kind=includes;; "internal:"*) kind=internal;; *) continue;; esac
    read -r _ b w2 rest <<<"$line" || true
    valid_branch "${b:-}" || die "extras.txt: bad branch name '${b:-}'"
    case "$seen" in *" $b "*) die "extras.txt: $b is listed twice";; esac
    seen="$seen$b "
    pr=- state=- comment="${w2:-} ${rest:-}"
    [ "$kind" != internal ] || state=internal
    if [ "$kind" = includes ] && [[ "${w2:-}" =~ ^#([0-9]+)$ ]]; then
      pr=${BASH_REMATCH[1]} comment=${rest:-}
      state=$(gh api "repos/$UPSTREAM/pulls/$pr" --jq 'if .merged then "merged" else .state end') || die "cannot read PR $UPSTREAM#$pr (branch $b)"
      [[ "$state" =~ ^(merged|open|closed)$ ]] || die "unexpected state '$state' of PR $pr"
    fi
    sha=$(fetch_branch "$b") || die "the branch $b has no commit"
    git merge-base --is-ancestor "$sha" "$tsha" || die "$target is behind $b (its commit $sha is not in $target): merge $b into $target and push, then run again"
    comment=$(printf '%s' "$comment" | tr '\t' ' ' | sed -e 's/^ *//' -e 's/ *|.*$//' -e 's/^— *//' -e 's/^- *//' -e 's/ *$//'); [ -n "$comment" ] || comment=-
    printf '%s\t%s\t%s\t%s\t%s\n' "$b" "$sha" "$pr" "$state" "$comment" >> "$PLAN.tmp"
  done < "$EXTRAS_FILE"
  mv "$PLAN.tmp" "$PLAN"
  echo "plan:"; cat "$PLAN"
else
  [ "$(sed -n 's/^base\t//p' "$PLAN")" = "$COMMIT" ] || die "the plan is for another commit"
  DATE=$(sed -n 's/^date\t//p' "$PLAN")
  [[ "$DATE" =~ ^[0-9]+$ ]] || die "bad date in the plan"
  read -r target tsha < <(awk -F'\t' '$1=="merge"{print $2, $3}' "$PLAN")
  [ -n "${target:-}" ] && [ -n "${tsha:-}" ] || die "no merge line in the plan"
  fetch_branch "$target" >/dev/null
  git cat-file -e "$tsha^{commit}" 2>/dev/null || die "the plan's commit $tsha of $target is no longer on the fork (branch rewritten since the plan)"
fi

git checkout -q --detach "$COMMIT"
export GIT_AUTHOR_NAME="pirates-extras-ci" GIT_COMMITTER_NAME="pirates-extras-ci"
export GIT_AUTHOR_EMAIL="pirates-extras-ci@users.noreply.github.com" GIT_COMMITTER_EMAIL="pirates-extras-ci@users.noreply.github.com"
export GIT_AUTHOR_DATE="@$DATE +0000" GIT_COMMITTER_DATE="@$DATE +0000"

# The report: what `extras` includes, as of the merged commit.
label=""
while IFS=$'\t' read -r b sha pr state comment; do
  case "$b" in base|date|merge) continue;; esac
  if [ "$state" = internal ]; then st=internal
  elif [ "$state" = merged ]; then st=in-upstream
  elif git merge-base --is-ancestor "$sha" "$COMMIT"; then st=in-release
  else st=included; fi
  printf '%s\t%s\t%s\t%s\t%s\t%s\n' "$st" "$b" "$sha" "$pr" "$state" "$comment" >> "$REPORT/report.tsv"
  case "$st" in included|internal) label="$label, $b@${sha:0:7}";; esac
done < "$PLAN"

if git merge-base --is-ancestor "$tsha" HEAD; then echo "::error::$target adds nothing: the release commit already contains it"; exit 11; fi
echo "merge $target ($tsha)"
if ! git -c commit.gpgsign=false merge -q --no-ff -m "Merge branch '$target' (extras build)" "$tsha" >"$REPORT/merge.log" 2>&1; then
  cat "$REPORT/merge.log"
  { echo "$target"; git diff --name-only --diff-filter=U; } > "$REPORT/conflict.txt"
  git merge --abort || true
  echo "::error::merging $target conflicts with the release commit; $target needs main merged into it"
  exit 10
fi
head=$(git rev-parse HEAD)
if [ -n "${EXPECT_HEAD:-}" ] && [ "$head" != "$EXPECT_HEAD" ]; then die "the replay gave $head, the build used $EXPECT_HEAD"; fi
label="${COMMIT:0:7} + $target@${tsha:0:7}${label:+ (includes ${label#, })}"
echo "$head" > "$REPORT/head"
echo "$label" > "$REPORT/label"
echo "merged commit $head ($label)"
if [ -n "${GITHUB_OUTPUT:-}" ]; then { echo "head=$head"; echo "label=$label"; } >> "$GITHUB_OUTPUT"; fi
