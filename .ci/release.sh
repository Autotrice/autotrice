#!/usr/bin/env bash
# Tags HEAD as a server release and creates its GitHub Release. Run by .github/workflows/promote.yml with the values
# from scripts/release_plan.py in VERSION, CODENAME, TAG and PREVIOUS (empty for the first release).
set -euo pipefail

if ! git rev-parse --quiet --verify "refs/tags/$TAG" > /dev/null; then
  git config user.name > /dev/null || git config user.name "github-actions[bot]"
  git config user.email > /dev/null || git config user.email "41898282+github-actions[bot]@users.noreply.github.com"
  # The build reads the codename from this message (cmake/getversion.cmake).
  git tag -a "$TAG" -m "Server release $VERSION" -m "Codename: $CODENAME"
  git push origin "refs/tags/$TAG"
fi

if gh release view "$TAG" > /dev/null 2>&1; then
  echo "The release for $TAG already exists"
  exit 0
fi
if [ -n "$PREVIOUS" ]; then
  # GitHub refuses notes over 125,000 characters.
  notes="$(gh api "repos/{owner}/{repo}/releases/generate-notes" -f tag_name="$TAG" -f previous_tag_name="$PREVIOUS" \
    --jq '.body[:120000]')"
else
  notes="The first named release of the Autotrice server."
fi
gh release create "$TAG" --verify-tag --latest --title "Autotrice Server $VERSION ($CODENAME)" --notes "$notes"
