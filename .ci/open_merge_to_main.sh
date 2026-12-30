#!/usr/bin/env bash
# Tags the newest commit on develop that passed its tests and opens the PR that merges it into main.
# Run by .github/workflows/merge-to-main.yml in a full checkout of develop. It never merges anything itself.
#
#   GH_REPO     owner/name
#   GH_TOKEN    a token with contents and pull requests write access
#   CHECK_NAME  the check that has to have passed on the commit
#   DRY_RUN     "true" prints what would happen and changes nothing
set -euo pipefail

LABEL="manual review requested"

say() {
  echo "$1"
  if [ -n "${GITHUB_STEP_SUMMARY:-}" ]; then echo "$1" >> "$GITHUB_STEP_SUMMARY"; fi
}

open="$(gh pr list --base main --state open --limit 100 --json number,headRefName \
  --jq '[.[] | select(.headRefName | startswith("merge-to-main/"))][0].number // empty')"
if [ -n "$open" ]; then
  say "PR #$open is still open; merge or close it before opening the next one."
  exit 0
fi

if [ "$(git rev-list --count origin/main..HEAD)" -eq 0 ]; then
  say "develop has nothing new for main."
  exit 0
fi

commit=
# Only one commit a night is tested, and develop gets some 300 a day.
for candidate in $(git rev-list --first-parent --max-count=1000 origin/main..HEAD); do
  result="$(gh api --method GET "repos/$GH_REPO/commits/$candidate/check-runs" \
    -f check_name="$CHECK_NAME" --jq '[.check_runs[] | select(.app.slug == "github-actions")] | max_by(.id).conclusion // empty')"
  if [ "$result" = success ]; then
    commit="$candidate"
    break
  fi
done
if [ -z "$commit" ]; then
  echo "::error::No commit on develop that is new for main has passed \"$CHECK_NAME\"."
  exit 1
fi

name="$(date -u +%F)"
if git ls-remote --exit-code --tags origin "refs/tags/main-$name" > /dev/null; then
  name="$name-$(date -u +%H%M)"
fi
tag="main-$name"
branch="merge-to-main/$name"
short="${commit:0:9}"
count="$(git rev-list --count "origin/main..$commit")"
skipped="$(git rev-list --first-parent --count "$commit..HEAD")"

body="Merges \`develop\` into \`main\` up to $short, tagged \`$tag\` ($count commits).

- It's the newest commit on \`develop\` that passed \"$CHECK_NAME\". $skipped newer merge(s) are left for next time.
- It needs an approval and green checks.
- **Merge it with a merge commit, not a squash.** Squashing would cause conflicts in every later merge into \`main\`.
- The branch stays at this commit, so merges into \`develop\` don't change this PR."

if [ "${DRY_RUN:-false}" = true ]; then
  say "Dry run: would tag $short as $tag and open a PR from $branch:"
  say "$body"
  exit 0
fi

finished=false
cleanup() {
  if [ "$finished" != true ]; then
    gh api --method DELETE "repos/$GH_REPO/git/refs/heads/$branch" > /dev/null 2>&1 || true
    gh api --method DELETE "repos/$GH_REPO/git/refs/tags/$tag" > /dev/null 2>&1 || true
  fi
}
gh api "repos/$GH_REPO/git/refs" -f ref="refs/tags/$tag" -f sha="$commit" > /dev/null
trap cleanup EXIT
gh api "repos/$GH_REPO/git/refs" -f ref="refs/heads/$branch" -f sha="$commit" > /dev/null
url="$(gh pr create --base main --head "$branch" --title "chore(release): merge develop into main ($name)" --body "$body")"
finished=true
say "Tagged $short as $tag and opened $url"

# The label pings on-call in Discord (docs/labels.md). The PR stays open if this fails.
if ! gh api "repos/$GH_REPO/issues/${url##*/}/labels" -f "labels[]=$LABEL" > /dev/null; then
  echo "::warning::Could not add the label \"$LABEL\" to $url, so nobody was pinged about it."
fi
