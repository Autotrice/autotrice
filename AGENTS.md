# Autotrice (server + rules engine)

Fork of Cockatrice. Work here = Forge-script rules automation for Servatrice; the web client is
`Autotrice/autotrice-web`. Branch from and target `develop`.

## Read only what the task needs
- Principles + slice checklist: `docs/rules-design-approach.md` (short; read before a new slice).
- Reusable pieces: `docs/reusable-blocks.md` (read before writing code that reads a script, scans the board or
  changes it).
- Rules status/plan: `docs/forge-rules.md` — grep the heading or API you need, don't read it all (~470 lines).
- What to build next: open issues by priority label first (`p0:urgent` drops everything; see `docs/labels.md`,
  which also says how to label untagged issues), then `docs/forge-coverage.md` "Sole blockers" tables.
- Protocol numbers: `docs/proto-registry.md` is generated (grep it; after a `.proto` change run
  `python3 scripts/gen_proto_registry.py`); `proto_numbers_test` enforces no collisions.

## Layers and where tests go
- `libcockatrice_rules/` parses and classifies scripts. It links only Qt Core: never include server or network
  headers there (the build fails). Server code may include rules, not the reverse. Tests: `tests/rules/<name>_test.cpp`.
- `libcockatrice_network/libcockatrice/network/server/remote/game/` resolves effects, triggers and prompts.
  `server_game.cpp` is huge: grep, then read ranges. Tests: `tests/movecard_tests/<name>_test.cpp`; each file is a
  test target named after the file, built into a grouped program `movecard_suite_N` (just add the file; don't define
  `rng` or `main`, and the configure step says so if you do). Grouped files share one program: put a file's own
  helpers and classes in an unnamed namespace or make them `static`
  (CI runs `python scripts/movecard_group_codemod.py --check`).

## Don't edit, don't read
- `docs/forge-coverage.md` is generated: see "Regenerating coverage".
- Don't read `build/`, `build-*/`, `vcpkg/`, `external/`, `cockatrice/resources/`, `cockatrice/themes/`,
  `cockatrice/cockatrice_en@source.ts`. They are generated, vendored or huge.

## Build, test, done
Always use the quiet wrapper from the repo root. Raw `cmake`/`ctest` output costs tens of thousands of tokens.
`build/` is already configured (Ninja, Release, server + tests).
```
tools/claude/check.sh <test_target> [-R 'Suite.*']   # builds the target, runs its tests, prints failures only
tools/claude/check.sh                                # builds everything, no tests
```
- **While iterating:** run only the target you are changing (e.g. `check.sh card_effects_test -R 'PromptTest.*'`).
- **Before opening the PR:** run every target you touched, plus `effect_handler_test`, `guarded_effect_test`,
  `resolve_pause_test` and `undo_fidelity_test` if you touched the server game layer. Run `./format.sh` on the
  files you changed (CI checks formatting).
- **Leave the full suite to CI.** `Server Tests` runs every server test on each PR into `develop` that isn't a draft,
  and sets the status `Tests passed`. Merges into `develop` aren't tested again, only its newest commit once a night.
- **Or run it yourself:** `git fetch origin develop pull/<N>/head`, check out the PR's head merged with the newest
  `develop` (commit the merge), then `tools/claude/full_suite.py run --pr <N> --by <name>`. It announces the run,
  cancels the one on GitHub, builds, tests and sets `Tests passed`. No result after 90 minutes: GitHub tests again.

## Regenerating coverage
A coverage PR refreshes three things, and its body gives old → new figures for each.
1. **Face coverage** (`docs/forge-coverage.md`, never hand-edited). Build `forge_coverage_test`, then run the binary
   from the repo root, not through `check.sh`: ctest runs it from `build/tests/rules/corpus/` with a 60 s timeout.
   ```
   FORGE_CARDSFOLDER=<forge checkout>/forge-gui/res/cardsfolder FORGE_COVERAGE_SHA=$(git rev-parse --short HEAD) \
   FORGE_COVERAGE_OUT="$PWD/docs/forge-coverage.md" build/tests/rules/corpus/forge_coverage_test
   ```
   Without `FORGE_CARDSFOLDER` the test skips, passes and writes nothing: check the header's date and commit changed.
   Report full / partly / manual totals.
2. **Keyword coverage.** The same `forge_coverage_test` run as step 1 writes the honest keyword figure into the
   Totals block of `docs/forge-coverage.md`, from `keywordAutomationTable()`, `stillManualNotes()` and
   `knownProblems()` (`keyword_automation.h`): fully automated faces minus faces blocked by a keyword that isn't
   really automated. The report's "Keyword lines" and "Keyword status" sections come from the parser and the table.
   Print the generated line and report it next to the tier totals (no separate keyword run is needed):
   ```
   grep 'Honest keyword figure:' docs/forge-coverage.md
   ```
3. **Still manual.** List the open wiki `Still-Manual` rows PRs merged since the last regen may have resolved, using
   the forge-coverage commit in the current header as the base:
   ```
   python tools/coverage/still-manual.py --range <last-regen-sha>..origin/develop
   ```
   It reads the wiki page through `gh api` and merged PRs through read-only `gh` commands (`--page Still-Manual.md`
   for a local wiki checkout; `python tools/coverage/still-manual.py --self-test` runs the fixture check without
   network). Close the rows its candidates confirm, keep the rest, and summarise both in the PR body's
   `## Still manual` section. That section lists only rules still played by hand; put other unfinished work under
   `## Not done in this PR`.

## Building reusable pieces
- A block is one game event (sacrifice, damage, leaving the battlefield, tokens...) plus the guarantees it enforces:
  rules checks, undo steps, the gap record and refusal message. Look for one before writing your own: event blocks
  are `effects/<event>_planner.h` and `server_<concern>.h` in the server game layer, small helpers are in
  `effect_support.h`.
- A rules check that belongs to an event lives only in its block, never at a call site. When you add or fix one,
  cover every path that handles the event, or list the paths you didn't cover as gaps in the PR body.
- Judge duplication against the whole codebase, not your diff. Before adding a check, rg every caller of the event's
  path. A check added only at the call sites you happened to find leaves the other paths open, even when its tests
  pass (#4310 added `canExile` at three sites). Put it in the one function every path goes through (#4353 puts it in
  `moveVerdict`), and if there is none, make one.
- When you find a rule already checked at several call sites, move it into the block and delete the copies. If that
  is too big for the PR, file an issue for it and name the gap under `## Still manual`.
- Once a block exists, add a test that fails when a caller bypasses it, or one that lists the allowed exceptions,
  each with a reason.
- The third copy of a mechanical helper becomes a block. A real difference between two paths becomes a named
  parameter of the block, not a copy.

## Conventions
- One slice = one PR from `develop`; no stacked branches. Parser slice, then server slice, then
  webatrice slice. Branch names are the slice tag (e.g. `mana-sub`), PR titles `TAG: summary`.
- A slice either changes behaviour or moves code, never both. Behaviour changes start with a failing test.
- Don't credit an agent anywhere: no agent `Co-Authored-By`/`Signed-off-by` or "Generated with" lines in commits or
  the PR body, and no agent account as commit author. The `No agent attribution` check fails the PR.
- Rules are generic: never branch on a card name. Unsupported → stay manual with a coverage reason.
- Comments explain the rule or invariant the code keeps (cite the CR number). No slice, wave or ticket ids (`t8-123`,
  `W23-6`, `KW-X`, `#123`) and no PR history: that belongs in the commit and the PR. Remove old tags when you see them.
- Every automated action undoable as one unit; refusals change nothing.

## Writing issues

Follow `docs/writing-issues.md`. In short:
- Search open issues for the same general case first. If one exists, add your case to it.
- Name the shared code path or rule, not the card. Cards go under Example, with any others on the same path.
- Sections: Problem / Example / Expected / Tests, then `Supersedes #…` or `Related: #…`, and how it was found (`read on develop at <sha>; not run`).
- When a general issue replaces a narrow one, close the narrow one with "Superseded by #N, which covers the general case: …". Never close an issue an open PR says it fixes; link it instead.
- Player reports keep their submission IDs, game IDs and versions.

## Performance & caching (large Commander boards)
Commander games routinely reach 150–800+ permanents/tokens with layered statics; unscoped scans go O(N^3)–O(N^4).
- **Scope every multi-permanent read path** with `serverrules::BoardEvalScope` (prompts, snapshots, turn/phase/untap
  hooks, ETB/token batches, replacement/restriction scans, mana/target queries) before calling `faceOf`, `factsOf`,
  `typeGrantsOf`, `grantedKeywordsOf`, `combatKeywordsOf`, `abilityLossOf`, `buildBoardShared`, or `getInfo`.
- **Pre-filter cheaply before evaluating**: check `printedFaceOf()` (`statics.isEmpty()`, `replacements.isEmpty()`,
  `AffectedDefined$ Self|Enchanted|Equipped`) or iterate `BoardEvalCache` indexes (`cardsWithStatics`,
  `typeGrantCards`, `offBoardStaticCards`) before calling `faceOf()`/`factsOf()`/`existingCardLoss()`. Use
  `rules::cached*` parsers and zero-copy `serverrules::buildBoardShared()` (passing `source = nullptr` /
  `includeKeywords = false` via `conditionNeedsSource()` / `conditionReadsKeywords()` when safe).
- **Avoid caching bugs**:
  - `BoardEvalScope` is read-only/single-command only — never hold it across board mutations (zone moves, counters,
    attrs, EOT buffs, effect statics, copy/chosen state, life/control) without calling
    `serverrules::invalidateActiveEvalCache(game)` or resetting the scope first.
  - Never share cache entries across incompatible walk states (`abilityLossWalkActive()`, `keywordWalkActive()`,
    `isGrantingTypes()`).
  - Register any new static/replacement/off-board category in `ensureStaticIndex()`; keep short-circuits
    `Unknown`- and timestamp-preserving (Principle 4).
  - Add a cached vs. uncached parity test (`serverrules::setEvalCacheEnabledForTest(true/false)`) in
    `tests/movecard_tests/rules_recompute_perf_test.cpp` whenever adding cache fields, indexes, or short-circuits.
