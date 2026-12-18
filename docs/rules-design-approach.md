# Rules automation: design approach

This file records the principles behind the Commander rules automation in Servatrice and webatrice, so
that each new slice is designed the same way. [forge-rules.md](forge-rules.md) covers how the Forge
script interpreter works, along with each subsystem's decisions. [proto-registry.md](proto-registry.md)
lists the protocol numbers in use on `commander-rules` (and points to the shared reservation file for
in-flight branches). When a slice raises a question this file doesn't answer, settle it with the person
who owns the project and add the answer here.

## Scope

- Commander comes first, and Commander games here always have three or more players. Nothing needs to
  handle two-player Commander. Other formats get rules support only when it falls out of the Commander work.
- Automation is opt-in per game ("Automate card effects"), independent of the Commander rules flag
  (Commander-specific designations like `BecomeMonarch` and `TakeInitiative` require both). A game with
  automation off behaves like stock Cockatrice, aside from tracking global `stack_order` (`Event_StackChanged`)
  for shared-stack display.

## Principles

### 1. Manual play always works

Automation assists the players. It never takes an action away from them. Every action a player can take
by hand in stock Cockatrice still works with automation on: moving cards, setting P/T, adding counters,
drawing arrows, tapping. If an automated feature and a manual action disagree, the manual action wins and
the automation adapts (see principle 3).

### 2. Advise, don't block

When the server can check a rule, it reports a problem as an *issue* or a notice and lets the player
proceed anyway. Where a combat or advisory legality command can be refused (declaring an attacker that
can't attack, blocking without enough blockers for menace), it carries a `force` flag that the client
shows as "Declare anyway". Refusals without a `force` path are kept for cases where the server can't
compute a valid result (such as an unparsable P/T, an unsupported replacement effect, or a
`Command_ResolveCard` refusal for illegal/missing targets) or where the state structurally can't hold
the request (such as attacking a conceded or non-existent defender, or editing confirmed attackers before
unconfirming). Then the step stays manual.

Some state is tracked and never enforced: the global stack order, priority, and state-based actions,
which are reported as advisory notices. No command is refused because of them.

### 3. No shadow state

The server derives continuous rules state from the live board after every command. It does not keep a
separate shadow model of the game that manual actions could put out of sync. Layer 7a CDAs, additive
static P/T bonuses, named `+1/+1`/`-1/-1` counters, end-of-turn buffs, and (as they land) static keyword
grants are recomputed each time. Ephemeral tracking state that cannot be inferred from card fields alone
(`CombatState`, global `stack_order`, `eotBuffs`, pending prompts, undo histories) stores IDs only and is
pruned or cleared automatically on zone changes, manual overrides, phase or turn changes, and
leave/concede. Values a player set by hand (a P/T override) are sticky until the player clears them, and
recomputes leave them alone.

### 4. When unsure, leave it manual

A wrong number is worse than no number. If the interpreter does not fully understand an ability, or a
card is affected by something outside what's supported (copy effects, face-down cards, layers beyond
Layer 7a CDAs, additive P/T, named `+1/+1`/`-1/-1` counters, and EOT buffs, or selectors that need hidden
information), that card or ability stays manual and the players handle it. Coverage is judged per ability
chain, with domain-scoped vetoes (`etbVetoed` for ETB replacements/counters/choices and `abilitiesVetoed`
for printed abilities and triggers) so an unrelated unsupported static (such as `Station$ 12 | AddAbility$`)
does not block independent ETB-tapped replacements or mana abilities while still reporting the card as
`PARTIAL`. Triggers, statics, and replacements stay manual unless the whole chain is supported. For spells,
`Command_ResolveCard` runs only a safe, in-order supported prefix of the `SubAbility$` chain up to the first
unsupported link (never skipping past an unsupported link or leaving targeted links in the skipped tail),
records the prefix for undo, and emits `CARD_PARTIALLY_RESOLVED` listing what to finish by hand; spells
whose first non-`Cleanup` link is unsupported or whose skipped tail takes targets are refused (`RESOLVE_REFUSED`).
[forge-coverage.md](forge-coverage.md) tracks the counts and the reasons cards stay manual.

### 5. Every automated action can be undone as a unit

Each resolved spell or trigger, combat damage step, or mana tap/payment emits ordinary game events and
records enough to undo itself as one step (offered trigger tokens are declined individually by moving
them off the stack; each resolved trigger undoes individually via `Command_UndoResolve`). An undo is
refused when the board has moved on in a way that makes it unsafe, for example when a milled card has
already left the graveyard. New effect handlers supply planning, execution, and undo together, checking
all preconditions before mutating the board.

### 6. Effects run on explicit commands

Effects run when a player asks for them: resolve, confirm combat, deal damage, tap for mana. Moving a
card by hand never resolves a spell or trigger effect. On a manual move, the server only applies
enter-state replacements (`SelfEntersTapped` / `SelfDoesntUntap`, because skipping them would leave the
board wrong) and a `Moved` redirect the move verdict supports (a replacement that sends the card to
another zone instead), offers matching triggers as stack tokens (never auto-running them), and
recomputes continuous statics.

### 7. Hidden information stays hidden

Anything that reads a hidden zone (library searches, peeking, `Dig`) waits until it can go through the
existing private-reveal paths. The server never sends a player information they could not see at a
physical table.

### 8. Bounded output

Automation must not flood a game. Trigger offers are capped at 25 per command
(`game/trigger_cap_per_command`) and 50 pending per player (`game/trigger_cap_per_player`), both
configurable; token creation is likewise capped at 100 tokens per resolve. Triggers past the cap are
dropped and a notice (`TRIGGER_FLOOD_CAPPED`) tells players to resolve them by hand. New features that
can fan out (mass effects, repeat-each, copies) need a similar cap.

### 9. Forge scripts are read at runtime

The interpreter reads Forge card scripts and token scripts from an operator-configured checkout. They are
GPL-3 and are never copied into this repository. Test fixtures are made-up cards written in Forge's
syntax.

### 10. Rules are generic, never per card

Code doesn't branch on a card's name, in the server or the client. A card is automated because the
parser reads its Forge script into a general shape (a trigger, a static, a replacement, an effect
handler) and the server runs that shape. Any card whose script has the same shape then behaves the same
way, and forge-coverage measures the gain.

If a card needs behaviour that no general shape covers yet, it stays manual until one exists
(principle 4). The fix is a new or wider layer, not a special case for that card.

Client code that predates this rule and keys on card names (enchantress payoffs, Tom Bombadil, the Esper
Terra transform, Saga and land-search tables) is being moved into those layers. A card's client logic is
removed once the server covers it.

A game with automation off automates nothing, from the server or the client. Client helpers for
specific cards don't run there either, so such a game plays like stock Cockatrice.

A phase or step makes an offer or prompt only when something relevant applies to it, or when a player has
turned a stop on for it so they can respond. An empty phase prompts no one, and stops never stop the active
player from moving on.

### 11. Large-board performance and safe evaluation caching

Four-player Commander games routinely reach 150–800+ permanents and tokens with multiple overlapping
type-, keyword-, P/T-, and replacement-effect statics. Because continuous state is recomputed from the
live board rather than shadowed (principle 3), unscoped per-card walks compound into O(N³)–O(N⁴) stalls.
Every new server rule path must scale cleanly without introducing stale-cache bugs:

- **Scope multi-permanent reads:** Open a `serverrules::BoardEvalScope` before any entry point or loop
  that evaluates battlefield permanents (`faceOf`, `factsOf`, `typeGrantsOf`, `grantedKeywordsOf`,
  `combatKeywordsOf`, `abilityLossOf`, `buildBoardShared`, or `Server_Card::getInfo` over multiple
  cards) — including prompt construction, reconnect snapshots, turn/phase/untap hooks, ETB/token
  batches, replacement/restriction scans, and mana/target queries.
- **Pre-filter before full evaluation:** Check `printedFaceOf()` (e.g., `statics.isEmpty()`,
  `replacements.isEmpty()`, `AffectedDefined$ Self`/`Enchanted`/`Equipped`, or relevant ability keys)
  and iterate `BoardEvalCache` indexes (`cardsWithStatics`, `typeGrantCards`, `colorStaticCards`,
  `cantTargetCards`, `offBoardStaticCards`) before calling `faceOf()`, `factsOf()`, or
  `existingCardLoss()`. Use `rules::cached*` spec parsers inside loops and zero-copy
  `serverrules::buildBoardShared()` instead of copying `rules::BoardView` by value (passing
  `source = nullptr` / `includeKeywords = false` via `conditionNeedsSource()` /
  `conditionReadsKeywords()` when provably safe).
- **Never cache across mutations:** `BoardEvalScope` lives strictly within a single command's read
  phase. Never hold a scope open across board mutations (zone moves, counter/attribute changes, copy or
  chosen-type/color changes, EOT buffs, effect statics, life/controller changes) without calling
  `serverrules::invalidateActiveEvalCache(game)` immediately after mutating (or resetting the scope
  before mutating and reopening after). Never persist `BoardEvalCache` pointers or entries past the
  scope.
- **Separate incompatible walk contexts:** Re-entrant walks (`abilityLossWalkActive()`,
  `keywordWalkActive()`, `isGrantingTypes()`) intentionally restrict what `factsOf`/`faceOf`/`typeGrantsOf`
  observe. Key any new cache by walk state (like `BoardViewKey::walkFlags` or distinct maps such as
  `typeGrants` vs. `typeGrantsPrintedKw` and `baseFactsFullKw` vs. `baseFactsPrintedKw`), or bypass
  caching during incompatible walks.
- **Keep indexes complete and short-circuits conservative:** Any new static, replacement, or off-board
  (`Graveyard`/`Exile`) category gated by `BoardEvalCache` fast-path flags must be populated in
  `ensureStaticIndex()`. Any fast-skip or deduplication must preserve `Match::Unknown`,
  `AbilityLossKind::Unknown`, `GrantedSurvival::Unknown`, and layer/timestamp ordering (principle 4).
- **Prove cached/uncached parity:** Whenever adding a cache map, static index, or short-circuit, add a
  regression test in `tests/movecard_tests/rules_recompute_perf_test.cpp` comparing
  `serverrules::setEvalCacheEnabledForTest(true)` against `false` with layered type-changers, keyword
  grants, and ability removal on the board.

## Client (webatrice) choices

- Highlight legal targets only while a player is aiming and while they hover a spell on the shared
  stack. Nothing lights up just because a spell is on the stack.
- Server issues are shown next to the action they're about, with the `force` option where the server
  offers one. They aren't modal errors.
- Rules status and action controls (prompt waiting banner, combat, priority, undo) sit in docked bars and
  do not cover the battlefield; interactive prompt pickers (`ServerPromptDialog`) open in a non-modal
  floating panel for the responding player only.
- Server-backed automated arrows and state (combat, damage, offered triggers) come from the server
  snapshot, so a reconnect restores them. The client doesn't maintain a parallel copy of server-owned
  state.
- The desktop client ignores prompts, so a prompt always has a timeout and a manual fallback.
- Commander-rules games need the `commander_rules_v1` client feature (Dan, 2026-12-06). A session that
  didn't advertise it at login can't create, join, spectate or judge one; the server answers
  `RespFunctionNotAllowed` with a server message naming the feature. Non-commander games and replays
  stay open to every client. Because the only client that can enter these games is webatrice, new
  commander-rules work no longer has to degrade for old clients. The desktop client doesn't advertise
  the feature, so it stays refused.

## Slices and PRs

- Each step is one PR, cut from `commander-rules` (server) or `main` (webatrice). No stacked branches.
- A new rules family usually lands as a parser slice first (a spec type, its own test file, no server
  changes), then a server slice that uses it, then a webatrice slice for the UI.
- Reserve protocol numbers in `cockatrice-plans/proto-numbers.md` before coding, then add them to
  [proto-registry.md](proto-registry.md) in the PR that introduces the `.proto` change.
  `proto_numbers_test` scans `.proto` files and fails on collisions.
- Each slice runs the tests for what it adds or changes (plus `proto_numbers_test` when `.proto` files
  change). Breakage elsewhere is fixed on the base branch after merges.

## Checklist for a new slice

1. What does a player do by hand today, and does that still work unchanged?
2. Which rule checks are advisory, and which refusals have a `force` path?
3. Where does the state come from? It should be recomputed from the board, not cached alongside it.
4. Which cards or cases stay manual, and does forge-coverage report the reason?
5. How is it undone, and when is undo refused?
6. Can it reveal hidden information or produce unbounded output?
7. Which protocol numbers does it need, and are they reserved?
8. Does any code check a card's name? If so, what general layer should carry it instead?
9. Does it stay fast on 150–800+ permanent boards (`BoardEvalScope`, `printedFaceOf()` /
   `BoardEvalCache` pre-filtering, `rules::cached*` parsers, `buildBoardShared()`), and is every new
   cache or short-circuit mutation-invalidated, walk-flag safe, `Unknown`-preserving, and parity-tested
   with `setEvalCacheEnabledForTest(false)`?
