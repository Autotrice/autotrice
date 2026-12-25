# Server releases

A release is an annotated `prod-X.Y.Z` tag on `main` with a GitHub Release. Each one is named after a flower that no
earlier release used, the way `autotrice-web` releases are named after minerals. The client's About page shows the two
together, e.g. `Agate - Acacia`.

1. Merge `develop` into `main` (the **Merge to Main** workflow opens the PR).
2. Run the **Promote** workflow. It picks the next minor version and the next unused flower in
   [`scripts/release_plan.py`](../scripts/release_plan.py), or takes yours. "Only show the version and name" is a dry run.

It deploys nothing. To run a release, build the server from its tag:

```
git fetch --tags && git checkout prod-X.Y.Z
cmake -S . -B build && cmake --build build
```

CMake reads the version and name from the tag on the checked-out commit, so configure again after switching. The server
sends them to clients in `Event_ServerIdentification`. Any other build has no name.

The tags are the record of which names are used: `git tag -n9 --list 'prod-*'`.
