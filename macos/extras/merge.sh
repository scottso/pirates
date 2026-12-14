#!/bin/bash
# Builds the source of an "extras" release: the exact upstream commit of a release with the fork's extra branches merged
# in (git merge --no-ff, in the order of extras.txt). Used twice per release, by the build job (plan mode) and by the sign job
# (replay mode), which must arrive at the same commit: everything that enters a merge commit (parents, message, author,
# committer, dates) is fixed by the plan.
#
#   merge.sh <srcdir> <upstream commit> <plan file> <report dir>
#
# Plan mode (the plan file does not exist; needs EXTRAS_FILE and GH_TOKEN): reads extras.txt, pins every branch to its
# current commit, asks the upstream API whether a branch's PR is merged, writes the plan file.
# Replay mode (the plan file exists): merges exactly the commits the plan names; EXPECT_HEAD, if set, must come out.
#
# Environment: UPSTREAM (owner/repo, read only), FORK (owner/repo), GH_TOKEN (read access to the fork and the upstream API).
# Output in <report dir>: head (the merged commit), report.tsv (status, branch, sha, pr, pr state, comment), label, conflict.txt.
# Exit codes: 0 done; 10 a merge conflicted (conflict.txt: branch, then files); 11 nothing to merge; other: error.
# With GITHUB_OUTPUT set, "head=" and "label=" go there as well.
set -euo pipefail

die() { echo "::error::$*" >&2; exit 1; }
[ $# -eq 4 ] || die "usage: merge.sh <srcdir> <upstream commit> <plan file> <report dir>"
SRC=$1 COMMIT=$2 PLAN=$3 REPORT=$4
: "${UPSTREAM:?}" "${FORK:?}" "${GH_TOKEN:?}"
[[ "$COMMIT" =~ ^[0-9a-f]{40}$ ]] || die "not a commit id: $COMMIT"
mkdir -p "$REPORT" "$(dirname "$PLAN")"
SRC=$(cd "$(dirname "$SRC")" && pwd)/$(basename "$SRC"); REPORT=$(cd "$REPORT" && pwd); PLAN=$(cd "$(dirname "$PLAN")" && pwd)/$(basename "$PLAN")
if [ -n "${EXTRAS_FILE:-}" ]; then EXTRAS_FILE=$(cd "$(dirname "$EXTRAS_FILE")" && pwd)/$(basename "$EXTRAS_FILE"); fi
: > "$REPORT/report.tsv"

# The token reaches the fork only, never the upstream repository.
auth=$(printf 'x-access-token:%s' "$GH_TOKEN" | base64 | tr -d '\n')
echo "::add-mask::$auth"
git_() { git -c "http.https://github.com/$FORK.git.extraheader=AUTHORIZATION: basic $auth" -c core.hooksPath=/dev/null "$@"; }

rm -rf "$SRC"
git init -q "$SRC"
cd "$SRC"
git remote add upstream "https://github.com/$UPSTREAM.git"
git remote add fork "https://github.com/$FORK.git"

# Without file contents (the repository is large); git fetches the blobs a checkout or a merge needs.
git_ fetch -q --no-tags --filter=blob:none upstream "$COMMIT"
git cat-file -e "$COMMIT^{commit}" || die "the upstream commit $COMMIT was not fetched"
DATE=$(git log -1 --format=%ct "$COMMIT")

fetch_branch() { # <branch>: fetches it, prints its commit
  git_ fetch -q --no-tags --filter=blob:none fork "+refs/heads/$1:refs/remotes/fork/$1" || die "cannot fetch the branch $1 of $FORK"
  git rev-parse --verify -q "refs/remotes/fork/$1^{commit}"
}

if [ ! -f "$PLAN" ]; then
  : "${EXTRAS_FILE:?plan mode needs EXTRAS_FILE}"
  [ -f "$EXTRAS_FILE" ] || die "no $EXTRAS_FILE"
  mkdir -p "$(dirname "$PLAN")"
  { printf 'base\t%s\ndate\t%s\n' "$COMMIT" "$DATE"; } > "$PLAN.tmp"
  seen=" "
  while IFS= read -r line || [ -n "$line" ]; do
    line=${line%%$'\r'}
    read -r b w2 rest <<<"$line" || true
    [ -n "${b:-}" ] || continue
    case "$b" in '#'*) continue;; esac
    [[ "$b" =~ ^[A-Za-z0-9._/-]+$ ]] && [[ "$b" != -* ]] && [[ "$b" != *..* ]] || die "extras.txt: bad branch name '$b'"
    case "$seen" in *" $b "*) die "extras.txt: $b is listed twice";; esac
    seen="$seen$b "
    pr=- state=- comment="${w2:-} ${rest:-}"
    if [[ "${w2:-}" =~ ^#([0-9]+)$ ]]; then
      pr=${BASH_REMATCH[1]} comment=${rest:-}
      state=$(gh api "repos/$UPSTREAM/pulls/$pr" --jq 'if .merged then "merged" else .state end') || die "cannot read PR $UPSTREAM#$pr (branch $b)"
      [[ "$state" =~ ^(merged|open|closed)$ ]] || die "unexpected state '$state' of PR $pr"
    fi
    sha=$(fetch_branch "$b") || die "the branch $b has no commit"
    comment=$(printf '%s' "$comment" | tr '\t' ' ' | sed -e 's/^ *//' -e 's/ *$//'); [ -n "$comment" ] || comment=-
    printf '%s\t%s\t%s\t%s\t%s\n' "$b" "$sha" "$pr" "$state" "$comment" >> "$PLAN.tmp"
  done < "$EXTRAS_FILE"
  mv "$PLAN.tmp" "$PLAN"
  echo "plan:"; cat "$PLAN"
else
  [ "$(sed -n 's/^base\t//p' "$PLAN")" = "$COMMIT" ] || die "the plan is for another commit"
  DATE=$(sed -n 's/^date\t//p' "$PLAN")
  [[ "$DATE" =~ ^[0-9]+$ ]] || die "bad date in the plan"
  while IFS=$'\t' read -r b sha pr state comment; do
    case "$b" in base|date) continue;; esac
    fetch_branch "$b" >/dev/null
    git cat-file -e "$sha^{commit}" 2>/dev/null || die "the plan's commit $sha of $b is no longer on the fork (branch rewritten since the plan)"
  done < "$PLAN"
fi

git checkout -q --detach "$COMMIT"
export GIT_AUTHOR_NAME="pirates-extras-ci" GIT_COMMITTER_NAME="pirates-extras-ci"
export GIT_AUTHOR_EMAIL="pirates-extras-ci@users.noreply.github.com" GIT_COMMITTER_EMAIL="pirates-extras-ci@users.noreply.github.com"
export GIT_AUTHOR_DATE="@$DATE +0000" GIT_COMMITTER_DATE="@$DATE +0000"

merged=0 label=""
while IFS=$'\t' read -r b sha pr state comment; do
  case "$b" in base|date) continue;; esac
  if [ "$state" = merged ]; then
    echo "skip $b: its upstream PR #$pr is merged"
    printf 'skipped-pr-merged\t%s\t%s\t%s\t%s\t%s\n' "$b" "$sha" "$pr" "$state" "$comment" >> "$REPORT/report.tsv"; continue
  fi
  if git merge-base --is-ancestor "$sha" HEAD; then
    echo "skip $b: the release (with the branches before it) already contains its commits"
    printf 'skipped-contained\t%s\t%s\t%s\t%s\t%s\n' "$b" "$sha" "$pr" "$state" "$comment" >> "$REPORT/report.tsv"; continue
  fi
  echo "merge $b ($sha)"
  if ! git -c commit.gpgsign=false merge -q --no-ff -m "Merge branch '$b' (extras build)" "$sha" >"$REPORT/merge.log" 2>&1; then
    cat "$REPORT/merge.log"
    { echo "$b"; git diff --name-only --diff-filter=U; } > "$REPORT/conflict.txt"
    git merge --abort || true
    echo "::error::merging $b conflicts"
    exit 10
  fi
  merged=$((merged + 1))
  printf 'merged\t%s\t%s\t%s\t%s\t%s\n' "$b" "$sha" "$pr" "$state" "$comment" >> "$REPORT/report.tsv"
  label="$label, $b@${sha:0:7}"
done < "$PLAN"

[ "$merged" -gt 0 ] || { echo "::error::nothing to merge: every branch is skipped"; exit 11; }
head=$(git rev-parse HEAD)
if [ -n "${EXPECT_HEAD:-}" ] && [ "$head" != "$EXPECT_HEAD" ]; then die "the replay gave $head, the build used $EXPECT_HEAD"; fi
label="${COMMIT:0:7} + ${label#, }"
echo "$head" > "$REPORT/head"
echo "$label" > "$REPORT/label"
echo "merged commit $head ($label)"
if [ -n "${GITHUB_OUTPUT:-}" ]; then { echo "head=$head"; echo "label=$label"; } >> "$GITHUB_OUTPUT"; fi
