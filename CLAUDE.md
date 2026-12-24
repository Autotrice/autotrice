# Autotrice (server + rules engine)

Fork of Cockatrice (`Autotrice/autotrice`). Default branch: `develop` (see [README.md](README.md) and [docs/code-walkthrough.md](docs/code-walkthrough.md)).
Work here = Forge-script rules automation for Servatrice; the web client is the sibling repo
`../webatrice` (`Autotrice/autotrice-web`).

## Read only what the task needs
- Principles + slice checklist: `docs/rules-design-approach.md` (short; read before a new slice).
- Rules status/plan: `docs/forge-rules.md` — grep the heading or API you need, don't read all 470 lines.
- What to build next: open issues by priority label first (`p0:urgent` drops everything; see `docs/labels.md`,
  which also says how to label untagged issues), then `docs/forge-coverage.md` "Sole blockers" tables (generated;
  never hand-edit).
- Protocol numbers: `docs/proto-registry.md`; `proto_numbers_test` enforces no collisions.

## Code map
- Parser/specs (no server deps): `libcockatrice_rules/libcockatrice/rules/` (`*_spec.{h,cpp}`, `effects/`,
  `effect_registry.*`). Tests: `tests/rules/<name>_test.cpp`.
- Server resolve/triggers/prompts: `libcockatrice_network/libcockatrice/network/server/remote/game/`
  (`server_game.cpp` is huge — grep, then read ranges). Tests: `tests/movecard_tests/*_test.cpp`.
- Protobuf: `libcockatrice_protocol/libcockatrice/protocol/pb/*.proto`.

## Build & test (always via the quiet wrapper)
```
tools/claude/check.sh <test_target> [-R 'Suite.*']   # builds target, runs matching ctest, prints failures only
tools/claude/check.sh                                # build everything, no tests
```
`build/` is a configured Ninja tree (Release, server + TEST). Never `cat`/grep inside `build/`.
Format with `./format.sh` on touched files only.

## Conventions
- One slice = one PR from `develop`; no stacked branches. Parser slice, then server slice, then
  webatrice slice. Branch names are the slice tag (e.g. `mana-sub`), PR titles `TAG: summary`.
- Rules are generic: never branch on a card name. Unsupported → stay manual with a coverage reason.
- Every automated action undoable as one unit; refusals change nothing.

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
