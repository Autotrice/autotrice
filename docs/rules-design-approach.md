# Rules automation: design approach

The principles every rules slice follows, in Servatrice and webatrice. How the Forge interpreter works:
[forge-rules.md](forge-rules.md). Protocol numbers: [proto-registry.md](proto-registry.md). If a slice raises a
question this file doesn't answer, settle it with the project owner and add the answer here.

## Scope

- Commander first, always three or more players. Nothing needs to handle two-player Commander. Other formats get
  rules support only when it falls out of the Commander work.
- Automation is opt-in per game ("Automate card effects"), separate from the Commander rules flag. Commander
  designations like `BecomeMonarch` and `TakeInitiative` need both. With automation off a game behaves like stock
  Cockatrice, except that it tracks global `stack_order` (`Event_StackChanged`) for shared-stack display.

## Principles

### 1. Manual play always works

Automation never takes an action away. Everything a player can do by hand in stock Cockatrice still works with
automation on: moving cards, setting P/T, adding counters, drawing arrows, tapping. If automation and a manual
action disagree, the manual action wins and the automation adapts (principle 3).

### 2. Advise, don't block

When the server can check a rule, it reports a problem as an *issue* or notice and lets the player go ahead. A
combat or advisory legality command that can be refused (an attacker that can't attack, too few blockers for
menace) carries a `force` flag, shown as "Declare anyway". Refusals with no `force` path are only for cases where
the server can't compute a valid result (an unparsable P/T, an unsupported replacement, a `Command_ResolveCard`
with illegal or missing targets) or where the state can't hold the request (attacking a conceded or missing
defender, editing confirmed attackers before unconfirming). Then the step stays manual.

Stack order, priority and state-based actions are tracked, never enforced: they produce advisory notices, and no
command is refused because of them.

### 3. No shadow state

The server derives continuous rules state from the live board after every command. It keeps no separate model
that manual actions could desync. Layer 7a CDAs, additive static P/T, named `+1/+1`/`-1/-1` counters, end-of-turn
buffs and static keyword grants are recomputed each time. Tracking state that card fields can't hold
(`CombatState`, global `stack_order`, `eotBuffs`, pending prompts, undo histories) stores IDs only and is pruned
or cleared on zone changes, manual overrides, phase or turn changes, and leave/concede. A value a player set by
hand (a P/T override) stays until the player clears it; recomputes leave it alone.

### 4. When unsure, leave it manual

A wrong number is worse than no number. If the interpreter doesn't fully understand an ability, or a card is
affected by something unsupported (copy effects, face-down cards, layers beyond Layer 7a CDAs, additive P/T, named
`+1/+1`/`-1/-1` counters and EOT buffs, or selectors that need hidden information), that card or ability stays
manual.

Coverage is judged per ability chain, with domain-scoped vetoes: `etbVetoed` (ETB replacements, counters,
choices) and `abilitiesVetoed` (printed abilities and triggers). An unrelated unsupported static (such as
`Station$ 12 | AddAbility$`) doesn't block independent ETB-tapped replacements or mana abilities, but the card is
still reported `PARTIAL`. Triggers, statics and replacements stay manual unless the whole chain is supported.

For spells, `Command_ResolveCard` runs only a safe, in-order supported prefix of the `SubAbility$` chain, up to the
first unsupported link. It never skips past an unsupported link or leaves targeted links in the skipped tail. It
records the prefix for undo and emits `CARD_PARTIALLY_RESOLVED` listing what to finish by hand. A spell whose
first non-`Cleanup` link is unsupported, or whose skipped tail takes targets, is refused (`RESOLVE_REFUSED`).
[forge-coverage.md](forge-coverage.md) tracks the counts and the reasons cards stay manual.

### 5. Every automated action can be undone as a unit

Each resolved spell or trigger, combat damage step, or mana tap/payment emits ordinary game events and records
enough to undo itself as one step. Offered trigger tokens are declined one by one by moving them off the stack;
each resolved trigger undoes on its own via `Command_UndoResolve`. Undo is refused when the board has moved on
in a way that makes it unsafe (a milled card has already left the graveyard). New effect handlers supply
planning, execution and undo together, and check every precondition before changing the board.

### 6. Effects run on explicit commands

Effects run when a player asks: resolve, confirm combat, deal damage, tap for mana. Moving a card by hand never
resolves a spell or trigger effect. On a manual move the server only:

- applies enter-state replacements (`SelfEntersTapped` / `SelfDoesntUntap`; skipping them leaves the board wrong)
  and a `Moved` redirect the move verdict supports (a replacement that sends the card to another zone);
- offers matching triggers as stack tokens, never running them;
- recomputes continuous statics.

### 7. Hidden information stays hidden

Anything that reads a hidden zone (library searches, peeking, `Dig`) waits until it can use the existing
private-reveal paths. The server never shows a player what they couldn't see at a physical table.

### 8. Bounded output

Automation must not flood a game. Trigger offers are capped at 25 per command (`game/trigger_cap_per_command`)
and 50 pending per player (`game/trigger_cap_per_player`), both configurable. Token creation is capped at 100
tokens per resolve. Triggers past the cap are dropped and `TRIGGER_FLOOD_CAPPED` tells players to resolve them by
hand. New features that can fan out (mass effects, repeat-each, copies) need a similar cap.

### 9. Forge scripts are read at runtime

The interpreter reads Forge card and token scripts from an operator-configured checkout. They are GPL-3 and are
never copied into this repository. Test fixtures are made-up cards in Forge's syntax.

### 10. Rules are generic, never per card

Code never branches on a card's name, in the server or the client. A card is automated because the parser reads
its script into a general shape (trigger, static, replacement, effect handler) and the server runs that shape.
Every card with the same shape then behaves the same, and forge-coverage measures the gain.

If no general shape covers a card yet, it stays manual (principle 4). The fix is a new or wider layer, not a
special case.

Client code that predates this rule and keys on card names (enchantress payoffs, Tom Bombadil, the Esper Terra
transform, Saga and land-search tables) is being moved into those layers. A card's client logic is removed once
the server covers it.

A game with automation off automates nothing, from the server or the client; card-specific client helpers don't
run there either.

A phase or step makes an offer or prompt only when something relevant applies to it, or a player has turned a
stop on for it. An empty phase prompts no one, and stops never stop the active player from moving on.

### 11. Large-board performance and safe evaluation caching

Four-player Commander boards reach 150–800+ permanents and tokens with overlapping type, keyword, P/T and
replacement statics. Since state is recomputed from the board (principle 3), unscoped per-card walks compound
into O(N³)–O(N⁴) stalls. Every new server rule path must scale without stale-cache bugs:

- **Scope multi-permanent reads:** open a `serverrules::BoardEvalScope` before any entry point or loop that
  evaluates battlefield permanents (`faceOf`, `factsOf`, `typeGrantsOf`, `grantedKeywordsOf`, `combatKeywordsOf`,
  `abilityLossOf`, `buildBoardShared`, or `Server_Card::getInfo` over several cards). This includes prompt
  construction, reconnect snapshots, turn/phase/untap hooks, ETB/token batches, replacement/restriction scans and
  mana/target queries.
- **Pre-filter before full evaluation:** check `printedFaceOf()` (`statics.isEmpty()`, `replacements.isEmpty()`,
  `AffectedDefined$ Self`/`Enchanted`/`Equipped`, relevant ability keys) and iterate `BoardEvalCache` indexes
  (`cardsWithStatics`, `typeGrantCards`, `colorStaticCards`, `cantTargetCards`, `offBoardStaticCards`) before
  calling `faceOf()`, `factsOf()` or `existingCardLoss()`. In loops use `rules::cached*` spec parsers and
  zero-copy `serverrules::buildBoardShared()`, not a `rules::BoardView` copied by value. Pass `source = nullptr` /
  `includeKeywords = false` via `conditionNeedsSource()` / `conditionReadsKeywords()` only when provably safe.
- **Never cache across mutations:** a `BoardEvalScope` lives only within one command's read phase. Don't hold one
  across board mutations (zone moves, counter/attribute changes, copy or chosen-type/color changes, EOT buffs,
  effect statics, life/controller changes) without calling `serverrules::invalidateActiveEvalCache(game)` right
  after the mutation, or resetting the scope before and reopening after. Never keep `BoardEvalCache` pointers or
  entries past the scope.
- **Separate incompatible walk contexts:** re-entrant walks (`abilityLossWalkActive()`, `keywordWalkActive()`,
  `isGrantingTypes()`) deliberately limit what `factsOf`/`faceOf`/`typeGrantsOf` see. Key any new cache by walk
  state (like `BoardViewKey::walkFlags`, or separate maps such as `typeGrants` vs `typeGrantsPrintedKw` and
  `baseFactsFullKw` vs `baseFactsPrintedKw`), or skip caching during incompatible walks.
- **Keep indexes complete and short-circuits conservative:** any new static, replacement or off-board
  (`Graveyard`/`Exile`) category gated by `BoardEvalCache` fast-path flags must be populated in
  `ensureStaticIndex()`. Any fast skip or dedup must preserve `Match::Unknown`, `AbilityLossKind::Unknown`,
  `GrantedSurvival::Unknown` and layer/timestamp order (principle 4).
- **Prove cached/uncached parity:** when adding a cache map, static index or short-circuit, add a test in
  `tests/movecard_tests/rules_recompute_perf_test.cpp` comparing `serverrules::setEvalCacheEnabledForTest(true)`
  with `false`, with layered type-changers, keyword grants and ability removal on the board.

## Client (webatrice) choices

- Highlight legal targets only while a player is aiming or hovering a spell on the shared stack. A spell on the
  stack lights nothing up by itself.
- Server issues appear next to the action they're about, with the `force` option where offered, never as modal
  errors.
- Rules status and action controls (prompt waiting banner, combat, priority, undo) sit in docked bars and don't
  cover the battlefield. Prompt pickers (`ServerPromptDialog`) open in a non-modal floating panel for the
  responding player only.
- Server-backed arrows and state (combat, damage, offered triggers) come from the server snapshot, so a reconnect
  restores them. The client keeps no parallel copy of server-owned state.
- The desktop client ignores prompts, so every prompt has a timeout and a manual fallback.
- Commander-rules games need the `commander_rules_v1` client feature (Dan, 2026-12-06). A session that didn't
  advertise it at login can't create, join, spectate or judge one; the server answers `RespFunctionNotAllowed`
  with a message naming the feature. Other games and replays stay open to every client. Only webatrice can enter
  these games, so new commander-rules work needn't degrade for old clients. The desktop client doesn't advertise
  the feature and stays refused.

## Slices and PRs

Branching, slice order (parser, server, webatrice) and which tests to run: see `AGENTS.md`. Both repos branch from
and target `develop`. In addition:

- A parser slice adds a spec type with its own test file and no server changes.
- Reserve protocol numbers before coding, as [proto-registry.md](proto-registry.md) describes, and add them to
  the registry in the PR that adds the `.proto` change. Run `proto_numbers_test` when `.proto` files change.
- Breakage outside what a slice touched is fixed on the base branch after merges.

## Checklist for a new slice

1. What does a player do by hand today, and does that still work unchanged?
2. Which rule checks are advisory, and which refusals have a `force` path?
3. Where does the state come from? It should be recomputed from the board, not cached alongside it.
4. Which cards or cases stay manual, and does forge-coverage report the reason?
5. How is it undone, and when is undo refused?
6. Can it reveal hidden information or produce unbounded output?
7. Which protocol numbers does it need, and are they reserved?
8. Does any code check a card's name? If so, what general layer should carry it instead?
9. Does it stay fast on 150–800+ permanent boards (`BoardEvalScope`, `printedFaceOf()` / `BoardEvalCache`
   pre-filtering, `rules::cached*` parsers, `buildBoardShared()`), and is every new cache or short-circuit
   mutation-invalidated, walk-flag safe, `Unknown`-preserving, and parity-tested with
   `setEvalCacheEnabledForTest(false)`?
