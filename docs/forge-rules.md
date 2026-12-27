# Forge card scripts on the server

Status: design agreed, first slice in progress on branch `forge-rules` (based on `commander-rules-2`).

## Goal

Servatrice automates card effects by interpreting [Forge](https://github.com/Card-Forge/forge) card
scripts. Play stays rules-assisted: anything the interpreter does not fully understand stays manual,
and players can always act by hand.

## Licensing and data

Forge is GPL-3. Its scripts are **not** vendored or committed here. An operator points the server at a
local checkout of `forge-gui/res/cardsfolder` and it reads the scripts at runtime. Test fixtures are
made-up cards written in Forge's syntax, not copies of Forge scripts.

Getting the data (shallow, sparse, about 25 MB / 34.5k files):

```
git clone --depth 1 --filter=blob:none --sparse https://github.com/Card-Forge/forge.git forge-cards
cd forge-cards && git sparse-checkout set forge-gui/res/cardsfolder forge-gui/res/tokenscripts forge-gui/res/editions
```

The token scripts (`forge-gui/res/tokenscripts`, 864 files) are read the same way and never vendored. The
server reads them from `game/forge_tokenscripts`, defaulting to the `tokenscripts` folder beside the
cardsfolder.

The edition files (`forge-gui/res/editions`) give the alternate titles cards were printed with (`flavorName`). The
server reads them from `game/forge_editions`, defaulting to the `editions` folder beside the cardsfolder. Without them,
a deck card listed under such a title has no script and stays manual, and the server logs one warning at startup.

A server in a container needs a mount for each of the three folders (see the README and `docker-compose.yml`).

## Why interpret the scripts in C++

- **Not a Forge sidecar.** Forge's engine has to own the whole game state (mana, priority, stack).
  Players here move cards freely (`cmdMoveCard`), and those moves can't be synced back into it.
- **Not a hand-written effect set.** That would throw away 34k scripts of card data.
- So the server interprets the script DSL directly, behind a short whitelist of supported effect types
  that grows over time, driven by the coverage tool.

## Decisions

| Topic | Decision |
|---|---|
| Opt-in | A separate game flag, "Automate card effects", independent of Commander rules. It needs a `Command_CreateGame`/`ServerInfo_Game` field and a webatrice toggle. With no cardsfolder configured, creating a game with the flag is **refused**, never silently ignored. |
| P/T | Server computes, players can override. Each card has a base (the script's P/T, or for cards with no script the P/T the client sent when it entered or was turned face up), the displayed P/T, and a sticky-override flag. Computed = base + additive static bonuses, which all commute in layer 7c. P/T counters are not counted yet (Cockatrice card counters have no names). A player's manual P/T edit sets the override, which recomputes never touch until the player clears it (empty P/T, or the base value). A card touched by anything non-additive (copy/clone, face-down 2/2, "base P/T becomes X", switch), or whose selector needs types the server doesn't know, is left as it is rather than show a wrong number. Statics are recomputed after every command. |
| Resolving | An explicit resolve command and button. Moving a card by hand never runs an effect, with two exceptions: a card entering its mover's battlefield gets its own enter-state replacements (`R:` "enters tapped", "doesn't untap during your untap step") applied before any trigger is offered, announced by an `ENTERED_TAPPED` notice (only the tapped case), and a `Moved` replacement the move verdict can apply (a supported redirect that sends the card to another zone instead) is applied to the move. Triggers (e.g. ETB) are detected and **offered** to their controller; they never auto-run. An offer is a token on the controller's stack, announced by a `TRIGGER_OFFERED` notice (its `card_id` is the token) and an ordinary `Event_CreateToken`. The controller **resolves** it with `Command_ResolveCard` (the token is destroyed and `CARD_RESOLVED` is sent; a refusal keeps it with `RESOLVE_REFUSED`) and **declines** it by moving it anywhere (any move to another zone destroys it, even stack to battlefield). `Command_UndoResolve` brings a resolved offer back. Targets come from arrows drawn from the token. |
| Coverage | Per ability chain, with domain-scoped face vetoes (`etbVetoed` / `abilitiesVetoed`). An ability is fully automated when everything its `SubAbility$`/`Execute$`/SVar chain uses is supported and `abilitiesVetoed` is false; independent ETB replacements (e.g. `SelfEntersTapped`) still run when `etbVetoed` is false, while `Command_QueryCardSupport` reports the face as `PARTIAL`. For spells, when a `SubAbility$` chain starts with a supported non-`Cleanup` prefix followed by unautomated links without targets (or has a spell-level static/replacement), `Command_ResolveCard` runs only the prefix up to the first unsupported link, records it for Undo Resolve, and emits `CARD_PARTIALLY_RESOLVED` with a warning listing what to finish by hand. Spells whose first link is unsupported or whose skipped tail takes targets are refused (`RESOLVE_REFUSED`). |
| Hidden info | Anything that reads a hidden zone (library searches, `Dig`) is unsupported until it goes through the existing private-reveal paths (`cmdRevealCards`, zone visibility) and that is reviewed. `PeekAndReveal` is automated for the caster's own library only (private look through the prompt protocol, or a public reveal notice, optionally remembering the cards); other libraries, `RevealValid`, `RevealOptional` and `ImprintRevealed` stay manual. |
| Undo | Each Resolve emits one batch of ordinary game events and can be undone as a unit ("undo last resolve"). |
| Damage | Marked damage is a `Server_Card` field (`AttrDamage`, `ServerInfo_Card.damage`), not a counter or the annotation; any zone change zeroes it. Toughness is the displayed P/T (else the script's base). Damage destroys a creature only inside the Resolve that dealt it (one last `LeaveBattlefield` step of the same record, so undo brings it back); everywhere else lethal damage is only flagged (`LETHAL_DAMAGE`). With card effects automated, `setActivePlayer` clears all damage. Planeswalkers and battles lose their one counter kind. |
| Drift | No shadow rules state. Statics are recomputed from the live board after every command, so manual actions can't desync automation. |

## Script format (what the parser handles)

- One `Key:Value` per line, split on the **first** colon only (`SVar:X:Count$...` has more).
- Card keys: `Name`, `ManaCost`, `Types`, `PT`, `Loyalty`, `Colors`, `K` (keywords), `A` (spells and
  activated abilities), `T` (triggers), `S` (statics), `R` (replacements), `SVar`, `Oracle`, and
  `ALTERNATE` + `AlternateMode` for multi-face cards (split, transform, adventure, MDFC).
- Ability lines are ` | `-separated `Key$ Value` pairs. The first pair names the kind: `SP$`/`AB$`/`DB$`
  plus an API type (`DealDamage`, `Draw`, ...), or `Mode$` for triggers and statics, or `Event$` for
  replacements. `SubAbility$`/`Execute$` reference SVars.
- **Ignored when judging support** (they don't change what a card does): AI hints (`AILogic$`, `AI:`
  lines, `DeckHints`, `DeckNeeds`, AI-only SVars such as `PlayMain1`, `BuffedBy`), and text-only keys
  (`SpellDescription$`, `StackDescription$`, other `*Description$`, `TgtPrompt$`).
- Names: the index is keyed by each face's `Name:`, not the file name (transform cards are filed
  as `front_back.txt`). Split cards are also indexed under the joined Cockatrice name ("Fire // Ice").
  The server needs a per-card face state to know which face's script applies.

## Architecture

- `libcockatrice_rules` (new, Qt Core only, builds in a server-only configure):
  - `CardScript` / `CardScriptParser`: the parsed form of one script.
  - `CardScriptLibrary`: indexes a cardsfolder by face name at startup and parses a card fully the
    first time it is used, then caches it.
  - `Support`: decides per ability chain (and per card, for `S:`/`R:`) what is supported, and names
    what is not.
  - `ValidSelector`: evaluates `Valid...` expressions (`Creature.OppCtrl`, `Card.Self`,
    `Creature.ChosenType+YouCtrl`, comma = or) against a small `RulesCardView` interface. It serves
    anthems (`Affected$`), targets (`ValidTgts$`), wipes (`ValidCards$`), triggers (`ValidCard$`) and
    later the client's valid-target highlighting.
- Server adapter, in `libcockatrice_network/.../server/remote/game`: implements `RulesCardView` over
  `Server_Card` and zones and runs effects through the existing primitives (move card, set counter,
  set card attribute), so clients see ordinary events. `Server_Card` needs new state for this: base
  P/T, manual override, face state, and later chosen type and remembered objects.
- **Prompt protocol:** a server-to-player request with a player response, for choices the scripts
  ask for: a choice of type or color (`ChooseType`) and dividing amounts (`DividedAsYouChoose`).
  Banner-style cards, Delver and Fire // Ice all need it. Triggers and "you may" no longer wait on
  it: an offered trigger is resolved or declined with the stack token (build order step 7).
- **Targets:** arrows the caster drew from the spell are used only for single-target spells. They
  are read and checked against `ValidTgts$` at Resolve; an illegal or missing target refuses the
  resolve with a reason. Arrows have no order, amounts or target slots, and are deleted when cards
  move or the phase changes, so multi-target and divided spells go through the prompt protocol.
- **Valid-target query:** `Command_QueryValidTargets` (the caster's own stack or hand card) answers
  with `Response_ValidTargets`: the battlefield cards and players the spell could target, plus
  cards the server can't judge. It runs the same legality helpers as Resolve (`TargetSpec`,
  `ValidSelector`, Shroud, Hexproof) and queues no game events, so nothing reaches other players,
  spectators or the replay. It is advisory: arrows to any target stay allowed and Resolve checks
  again. Only table cards are evaluated, and a face-down permanent is a typeless 2/2 with its
  keywords skipped, so the answer can't reveal it. The status is `OK`, `NO_SCRIPT`, `NO_TARGETS`
  or `UNSUPPORTED` (unparsed target part, several spell abilities or targeted effects, split card,
  face-down spell).
- **Coverage tool:** an opt-in test (set `FORGE_CARDSFOLDER`) parses the whole corpus and reports
  support per card, per ability and per whitelisted API, ranked by unknown API types and parameters.
  That ranking is the work queue. Planned: weight it by how often cards see play in Commander, not
  just corpus frequency.
- **Effect handlers:** a new effect API family lives in its own two files instead of growing
  `script_support.cpp` and `server_card_effects.cpp`. The rules library can't see the network library, so:
  - Support side: `libcockatrice/rules/effects/<family>.cpp` defines `register<Family>Checks(EffectRegistry &)`,
    which adds a `rules::EffectCheck` per API (`check(ability, playerChosen)` returning the reasons, plus
    `changesHand`/`changesBoard` for the `prompt:after-<api>` pick-order check). `checkLinkParams()` gives the
    common parameter checks. Declare the function in `effect_registry.h` and call it from the
    `EffectRegistry` constructor (one line each).
  - Resolve side: `game/effects/<family>_handler.cpp` implements `EffectHandler` (`family()`, `apis()`,
    `plan()` returning `PlannedEffect`s that `execute()` after the whole chain is planned, and
    `checkUndo()`/`undo()` for the `ResolveUndoStep::Handler` steps it recorded, with `handler` set to its
    family and extra state in `data`). Declare `make<Family>Handler()` in `effect_handler.h` and add it in
    the `EffectHandlerRegistry` constructor. Add both `.cpp` files to their library's CMakeLists.
  - `TargetOnly` (`effects/target_only.cpp`, `effects/target_only_handler.cpp`) is the targets-only family: the link
    plans nothing and counts as no supported effect, but its `ValidTgts$` arrows are read and rechecked like any targeted
    link's, and stay in the plan context for the links after it (`Defined$ Targeted`/`ParentTarget`), so the chain is
    one resolve and one undo. `TgtZone$ Graveyard` picks the target in any player's graveyard (an `EffectHandler::targetZonesFor`
    list without the battlefield excludes it); `Origin$` and other `TgtZone$` zones (Stack) stay manual. A `ChangeZone` takes
    `TgtZone$` when it equals its `Origin$`.
  - `checkAbilityLink()` and `CardEffectResolver::resolve()`/`undo()` consult the registries first and fall
    back to the built-in code. Tap/Untap (`effects/tap_untap.cpp`, `effects/tap_untap_handler.cpp`) is the
    worked example; `tests/movecard_tests/effect_handler_test.cpp` registers a fake family. What a handler sees
    (`EffectPlanContext`, `game/effect_handler.h`):
    - the target as `targets` (a list, still at most one), `targetZone` and the raw `arrows` the caster drew;
    - the cross-link sets as callbacks: `isLeaving`/`leavingDestination`/`markLeaving` (cards an earlier link
      sends off the battlefield, and where to) and `isDamaged`/`markDamaged` (planned damage). Mark what you
      plan so later links don't act on the same card twice; a card matched by several modes of one spell
      leaves once, so a repeat with the same destination is skipped (a different one is refused). Nothing is
      stored; the context is rebuilt on every resolve;
    - `ask(spec, keys)`: the resolver's own stateless prompt (plan-prompt-protocol.md). It returns the stored
      answer, or false when `plan()` must return an empty string so the resolver can ask (or refuse a stale
      answer) with nothing changed. Ask the same questions in the same order on every re-plan;
    - `effectsupport::amountOf(link, key, ctx, &out, fallback)` reads an amount (integers only for now).
    Optional `EffectHandler::targetZones()` lets a family accept card targets in zones other than the
    battlefield (same `ValidTgts$` selector; the controller is the zone's player), and `legalTargets()` lets it
    answer the valid-target query itself. `game/effect_support.h` exports the helpers the resolver also uses:
    `snapshotCard`, `restoreCardState`, `recreateToken`, `moveCards`, `findOwner`, `blockingReplacer`,
    `forgeZone` and the Token planner `planTokens`.

## Build order

1. Parser + library + tests on fixtures. *(done)*
2. Coverage tool. If per-ability support for the step 3 and 5 effects is low, stop and rethink.
   *(done; whitelisted APIs are 14-47% supported per chain, blocked mostly by `Cleanup`, `NoRegen`,
   `TargetMin`/`TargetMax` and integer-only amounts)*
3. Opt-in flag, server cardsfolder config key, and Resolve for spells with no targets:
   DestroyAll, Draw, GainLife/LoseLife.
   *(done; `game/forge_cardsfolder` in servatrice.ini, `automate_card_effects` on Command_CreateGame
   (refused when the server has no cardsfolder), and `Command_ResolveCard` for a card on the
   caster's own stack. The resolver checks the whole `SubAbility$` chain before changing anything;
   a refusal sends a `RESOLVE_REFUSED` notice with the reason and leaves the game as it was.
   `ValidSelector` landed early, for `DestroyAll`'s `ValidCards$`. Tests: tests/rules and
   tests/movecard_tests/card_effects_test.cpp.)*
4. Prompt protocol (server request, player response, webatrice UI).
   *(slice S1 done on the server; webatrice UI and the Discard/Sacrifice/Scry slices to come.)*
   A resolve that needs a choice stops before anything changes and asks. The server re-plans the
   whole resolve on every answer against the live board (no suspended resolver, no locks), so
   cancel, timeout, leaving the game and stale answers all change nothing. Protocol:
   `Event_PromptRequest` (2024; the responder gets the options, everyone else a copy without them),
   `Event_PromptClosed` (2025; ANSWERED, CANCELLED, TIMEOUT, STALE, SUPERSEDED),
   `Command_PromptResponse` (1303; option indexes into the listed options, `cancel`), and
   `pending_prompt` (field 10) on `Event_GameStateChanged` so a rejoining client sees the open
   question. `RESOLVE_REFUSED` still carries the human reason. One resolve may wait at a time: a new
   `Command_ResolveCard` from its caster supersedes it, another player's is refused. Each question
   times out after `game/prompt_timeout_seconds` (default 120) in servatrice.ini. Manual play and
   `Command_UndoResolve` are never blocked by an open prompt. S1 covers `Optional$ True` /
   `OptionalDecider$ You` (yes/no), `Charm` (`Choices$`, `CharmNum$`, `MinCharmNum$`; the chosen
   modes' SVar chains are spliced in, then the one-arrow rule applies) and `ChoosePlayer` with
   `Defined$ ChosenPlayer`. A choice that depends on an earlier link's outcome can't be asked up
   front and stays manual. The desktop client ignores prompts, so a resolve waits for the timeout
   or the caster's cancel. Tests: PromptTest in tests/movecard_tests/card_effects_test.cpp.
   Slice S2 adds `Discard` with `Mode$ TgtChoose` (`NumCards$`, `Defined$`, `ValidTgts$ Player`,
   `DiscardValid$`) and `Sacrifice` (`SacValid$` is required, `Amount$`, `Defined$`, `ValidTgts$ Player`) as
   `PICK_CARDS` questions: the affected player, not the caster, answers from their own hand or battlefield,
   each player in seat order ("each opponent" is one question per opponent). The caster or a judge can still
   cancel a question someone else answers. Nothing is asked when the player has no more candidates than the
   amount (an empty hand, one creature): they all go. Only the responder's copy lists the cards, so hands stay
   private. Undo adds a `Discard` step (graveyard back to hand); a sacrifice is a `LeaveBattlefield` step. A
   pick that follows a link that changed that hand or battlefield (Draw then Discard) is reported as
   `prompt:after-<api>` and stays manual; other `Mode$` values (Random, Hand, Chooser) stay manual.
5. `ValidSelector` with single-target Resolve (Destroy, ChangeZone, DealDamage to players), with
   targets from arrows checked at resolve.
   *(done; no protocol change. The target is the one arrow the caster drew from the spell on the
   stack; other players' arrows and arrow colours are ignored, and zero or several arrows refuse.
   `TargetSpec` splits `ValidTgts$` into player terms (`Player`, `Opponent`, `Player.Opponent`,
   `Any`) and a `ValidSelector` for cards, and `checkSupport` allows one targeted link per chain.
   Destroy and ChangeZone (battlefield to graveyard, exile, hand, or library top or bottom) send the
   card to its owner's zone, DealDamage and targeted GainLife/LoseLife change a player's life.
   Shroud, Hexproof, Protection and Ward on the target's own script refuse. Tests:
   tests/rules and tests/movecard_tests/card_effects_test.cpp.)*
5c. Counterspells (`Counter`, stack-effects plan S1).
   *(done: `SP$ Counter | TargetType$ Spell | ValidTgts$ ...` targets a spell on any player's stack by the
   same arrow rule. The target must match the selector (`Card`, `Card.nonCreature`, `Instant,Sorcery`, ...), not be
   the counterspell itself or an offered-trigger token, and not say it can't be countered (`K:CantBeCountered` or
   `R:Event$ Counter | ValidCard$ Card.Self`); otherwise the resolve is refused. The spell goes to its owner's
   graveyard, or exile, hand or library per `Destination$`, with notice `SPELL_COUNTERED = 41`. Command_QueryValidTargets
   lists the legal stack cards with `CardRef.zone = "stack"`. Undo (`ResolveUndoStep::CounterSpell`) puts the
   countered spell back at its stack and game-wide stack slot, and is refused if it moved again. Not automated:
   `TargetType$` other than `Spell` (Disallow), `UnlessCost$`, `Defined$ TriggeredSpellAbility`, spells cast from
   another player's zone, and uncounterability granted by other cards. Replacement effects (Rest in Peace)
   are not applied yet: TODO until the replacement layer merges.)*
5b. Damage on permanents.
   *(done: `DealDamage` at creatures, planeswalkers and battles, untargeted `DealDamage` with
   `Defined$`, and `DamageAll`. Creatures get marked damage and, when it is lethal, are destroyed
   in a final step of the same Resolve; the server never destroys anything outside a Resolve.
   Protocol: `AttrDamage = 8`, `ServerInfo_Card.damage = 18`, notices `LETHAL_DAMAGE = 30` and
   `LOYALTY_ZERO = 31`. Tests: tests/rules and tests/movecard_tests/card_effects_test.cpp.)*
5c. Valid-target query for client highlighting (`Command_QueryValidTargets` /
   `Response_ValidTargets`), sharing Resolve's target legality checks. *(done, server side)*
6. Additive P/T statics (`S:Mode$ Continuous` with `AddPower`/`AddToughness`) with the base
   and override fields above.
   *(done; no protocol change, the displayed P/T string and `Event_SetCardAttr` carry the result. After
   every command `Server_Game::recomputeStatics` sums the additive statics of face-up battlefield cards
   onto each face-up creature's base and sends a P/T event, under the controller's id, only when the
   value changed. `rules::PtStatic` classifies each `S:` line as additive, unsupported (sets P/T, X
   amounts, conditions: cards it might affect are left alone) or irrelevant. `ValidSelector` gained
   `EquippedBy`/`EnchantedBy`/`AttachedBy` and now answers Unknown for properties it doesn't know.
   Variable P/T followed: `rules::CountExpr` evaluates `Count$Valid`/`ValidGraveyard`/`ValidBattlefield,Graveyard`
   (selectors with `YouOwn`/`OppOwn` and type-word properties), `ValidHand` (sizes only), `NumInAllHands`,
   `Domain`, `Number$` and `SVar$` with the `Plus`/`Minus`/`Times`/`NMinus`/`LimitMax`/`LimitMin`/`Twice`/`Thrice`/
   `HalfUp`/`HalfDown` suffixes. Additive amounts may be such a count (`AddPower$ X`, `-X`), evaluated once per
   source. A `CharacteristicDefining$ True` static with `SetPower`/`SetToughness` (kind `Cda`) sets its own card's
   base in layer 7a before the anthems apply; any such static is scoped to its own card, so it no longer makes
   other cards manual. A count that can't be known (a counted card of unknown type) leaves what it matches
   manual, and a CDA card that turns manual gets its printed `*/*` back instead of a stale number.
   Tests: tests/rules and tests/movecard_tests/card_effects_test.cpp.)*
7. Offered triggers, `ChangesZone` ETB first.
   *(done; branch `etb-triggers`, not stacked on step 6. A card with a supported `T:Mode$ ChangesZone |
   Destination$ Battlefield | ValidCard$ Card.Self` trigger (`Origin$` absent or `Any`, `Execute$` naming
   a supported chain, `OptionalDecider$` absent or `You`) that enters its mover's own battlefield by a
   `Command_MoveCard` from another zone gets one stack token per trigger. `Server_Player::onCardBeingMoved`
   only records the card; `processGameCommand` makes the offers after a successful move, so resolves and
   undos never offer. Tokens carry server-only `offeredTrigger`/`offeredTriggerSource` state. Tests:
   tests/rules and `OfferedTriggersTest` in tests/movecard_tests/card_effects_test.cpp.)*
7c. Watchers for ETB and dies (trigger-types slice 2). A face-up, scripted permanent whose `ChangesZone`
   trigger has a supported `ValidCard$` selector (`Creature.Other+YouCtrl`, `Creature.OppCtrl`, ...) and
   `TriggerZones$` absent or `Battlefield` is offered when a matching card enters or dies. Offers go on the
   watcher's controller's stack, in turn order from the active player, then event order, then trigger index,
   under the same flood caps. Only a clear match offers: a token with no script and no P/T is of unknown type
   and offers nothing. Cards that left in the same command still watch (a wipe by hand), with null source.
   Attachment props (`EnchantedBy`, ...) stay manual. Tests: `WatcherTriggersTest`, tests/rules/trigger_spec_test.cpp.
7d. Phase triggers (trigger-types slice 3, TRIG-S3b). A face-up, scripted permanent's `Mode$ Phase` trigger
   (`Phase$` Upkeep, Draw, Main1, BeginCombat, EndCombat, Main2 or End of Turn; `ValidPlayer$` You, Opponent,
   Player or absent; `OptionalDecider$ You`) is offered when the turn reaches that phase, judged against the
   turn player. `Server_Game::setActivePhase` offers each phase once per turn (a bitmask reset with the active
   player); skipping ahead passes through the phases in between, and `nextTurn` offers the outgoing player's
   phases it never reached, end step included. Offers use the same path and caps as 7/7c and are sent with
   the phase change, so this does not use the MOVE_CARD command gate; game start, concede and leave offer
   nothing. Known gaps: skipped phases are offered late; Untap, Cleanup, `IsPresent$`, `CheckSVar`,
   `PlayerTurn$`/`OpponentTurn$`, other deciders and `Defined$ TriggeredPlayer` chains stay manual with a
   `trigger-param:Phase.<Key>` or chain reason. Tests: tests/movecard_tests/phase_triggers_test.cpp,
   tests/rules/trigger_spec_test.cpp.
7b. `Token` effect. Creates tokens from Forge token scripts (`TokenScript$` is a file base name, since many
   scripts share a `Name:`). Supported: integer `TokenAmount$`, a list of scripts, `TokenOwner$ You`,
   `TokenTapped$`. Tokens are made on the caster's battlefield face-up with the script's name, colour, P/T and
   keywords and oracle text as annotation, so they are typed for selectors and `DestroyAll`. Undo removes them.
   Tokens never create offered triggers. A missing script refuses the whole resolve before anything changes.
8. Then the frequency list from the coverage tool.
   *(done; [forge-coverage.md](forge-coverage.md) ranks reasons by sole-blocker count, for spells,
   abilities and triggers, and by effect API. A dated snapshot, counts only; regenerate with
   `FORGE_COVERAGE_OUT`.)*
   - 8a: simple effects *(done)*. `Mill` (integer `NumCards$`, `Defined$` or one targeted player),
     `BecomeMonarch` and `TakeInitiative` (reuse the server's monarch/initiative holder, so they need
     Commander rules and a `Defined$` that names exactly one player), and `Tap`/`Untap` of the one
     arrow-targeted permanent. A tap or untap that changes nothing is a no-op. Undo: milled cards go
     back on top of the library in order, tap state is restored, and the previous monarch/initiative
     holder gets the designation back. Each undo is refused if the milled card left the graveyard,
     the permanent's tapped state changed, or the designation moved on since the resolve.

## Combat

Combat is tracked by a `CombatState` on `Server_Game` (`server_combat.h/.cpp`). It holds ids only (attacker,
controller, defender player, defender planeswalker or battle if any) and is pruned from the live board, so it
cannot drift from the table. It needs the game's automate-card-effects option, like Resolve; without it
the combat commands answer `RespFunctionNotAllowed` and nothing else about the game changes.

What slice S1 does:

- `Command_DeclareAttacker` (1310) declares one creature as an attacker, retargets it when declared again, or
  takes it out of combat (`remove`). The server checks: active player, declare attackers step (phase 5), the
  creature is on the sender's battlefield, untapped, a creature (when its types are known) and without
  `Defender` (from the card's own `K:` lines), and that the defender is a living opponent or a planeswalker or
  battle on that opponent's battlefield. A failed check sends a `COMBAT_REFUSED` notice with the reason and
  changes nothing; `force` ("Declare anyway") skips the checks about the creature, the step and the type of the
  attacked permanent. A defender that is not a real, living opponent is always refused, because the state could
  not hold it. A declared attacker gets the ordinary attacking attribute, so old clients show it.
- `Command_ConfirmCombat` (1312, attackers) locks the declaration and taps every attacker without `Vigilance`
  (remembering which ones it tapped); `unconfirm` untaps those again. Declaring or removing is refused while
  the attackers are confirmed.
- `Command_DeclareBlocker` (1311, slice S2) puts one creature of the attacked player in front of an attacker, or
  takes it out of combat (`remove`). One attacker takes any number of blockers; a creature blocks one attacker
  (declaring it again moves the block). Checked: the declare blockers step (phase 6), the sender is the attacked
  player, the creature is untapped and (when known) a creature, and a flying attacker needs a flying or reach
  blocker; `force` skips these. `Command_ConfirmCombat` with `step = BLOCKERS` (any attacked player; needs the
  attackers confirmed) checks menace (at least two blockers; `force` skips it), `unconfirm` reopens the blocks
  until damage. `ServerInfo_Combat.issue` lists what is not checked (other evasion such as shadow, fear,
  landwalk; can't-attack and can't-block statics), named after the card; it never blocks anything.
- `Event_CombatChanged` (2030) carries the whole combat after every change. `Event_GameStateChanged.combat`
  (field 20) carries it on join and reconnect, so a resuming player or spectator sees the same combat.
- Pruning: a creature that leaves the battlefield or changes controller, an attacked permanent that leaves,
  a player who concedes or leaves, setting the attacking attribute off by hand, any phase change outside
  declare attackers to end of combat (5 to 8), and any turn change. Clearing at a phase change also turns the
  attacking attribute off on the declared attackers.

Manual play is never blocked. Phase changes, moves, taps, the attacking toggle, life and counter edits all work
with or without combat state; setting attacking by hand creates no combat entry.

Still manual: blockers (S2), combat damage, first strike, deathtouch, trample, lifelink, commander damage from
combat, deaths from damage, and the attack and damage triggers. Not checked at all: summoning sickness, attack
taxes, "must attack" and goad, "can't attack" statics, and keywords granted by other cards (only a card's own
face is read).

## Known gaps

- Mana spent as though it were another kind (CR 609.4b): a `ManaConvert` static on the battlefield (`X->Y` words,
  `ValidPlayer$ You`, `ValidCard$`, `ValidSA$`) and a play permission's `MayPlayIgnoreColor$` / `MayPlayIgnoreType$` widen
  what each type in the pool pays in `planPayment`/`checkPayment`. A permission's is noted as the card is cast, so its
  source may leave afterwards. The pool, mana restrictions and the colours noted as spent stay real. By hand: `<-` words,
  statics of an Effect or a conspiracy, `ManaConversion$` on `Play` effects, and payments made while resolving
  (`UnlessCost$`, ward), which do not read conversions yet.
- Mana: `Command_TapForMana` taps a permanent for the `AB$ Mana` abilities whose `Cost$` is exactly `T` (and the
  intrinsic basic land types) and adds the mana to the six stock pool counters; `Command_UndoMana` undoes the
  player's newest tap (history is per player). Refused, so the client falls back to its own guess: `Produced$
  Chosen`, `SubAbility$`, conditions, extra cost parts, face-down or split cards, and any board
  holding a face-up `ManaConvert` static with a `<-` word (Celestial Dawn) or a `Continuous` static that removes or sets
  land types or abilities (Blood Moon). MANA-S7 reads the rest: a plain `AddType$` static (`Affected$` a selector, `AffectedDefined$`
  Self/Enchanted/Equipped, no condition) gives its land the type in `factsOf`, so a granted basic land type adds
  its intrinsic ability; `Amount$ X` counted by a supported `Count$` expression is read from the board at the
  tap (a count the server can't answer, such as while type-changing statics are out, is refused);
  `AB$ ManaReflected` with `ReflectProperty$ Produce` and a `Valid$` selector offers the colours (or types) the
  matching permanents could produce (a matching permanent with a mana ability the server can't read refuses
  it); `T:Mode$ TapsForMana` triggers whose effect is `DB$ Mana` with fixed letters add that mana to the tap
  (`Activator$ You`, `ValidCard$`; any other bonus that might apply refuses the tap). `RestrictValid$` mana is added unrestricted and flagged `restriction_not_tracked`. Costs are
  paid only through `Command_PayCost` (below), the pool never empties, and there is no priority or combat model.
- Paying costs: `Command_PayCost` pays the cost of a spell on the sender's stack with `rules::planPayment`. It
  can tap listed sources first (all checked before anything changes), auto-pays only a forced plan, and makes
  a chosen `payment` as given, reporting mismatches as issues; preview changes nothing. Commander tax comes
  from cast info recorded when a commander moves from the command zone onto a stack. Taps, mana and life
  undo as one `Command_UndoMana` step while the spell is still on the stack. Cost statics (`ReduceCost`,
  `RaiseCost`, `SetCost`) and cost keywords are detected, not computed: they turn auto-pay off. X, Phyrexian,
  twobrid, sacrifice and other v2 costs are paid by hand. No `AttrCostPaid` card field yet.
- Damage: no combat damage, no prevention shields, and granted keywords (indestructible, deathtouch,
  regeneration) are not seen. Lethal damage from a later toughness drop is only highlighted by
  clients, never acted on. The loyalty rule for planeswalkers and battles is a heuristic: a target with
  zero or several kinds of counter is refused. Regeneration is unsupported (`NoRegen` is ignored).
- Choices and prompts: Optional, Charm, ChoosePlayer (slice S1), Discard and Sacrifice (slice S2) only;
  Scry, Surveil, Dig, ChooseType/Color and divided damage are not built yet.
- Mill only mills into the graveyard (`Destination$` is refused) and reads only an integer amount.
  `TakeInitiative` does not venture into the Undercity, and the end-step monarch draw stays the
  server's existing hook. `Tap`/`Untap` take one arrow target; `Defined$ Self`-style forms are refused.
  `TapAll`/`UntapAll` (`effects/tap_untap_all.cpp`, `effects/tap_untap_all_handler.cpp`) take only an untargeted
  `ValidCards$`, matched with `factsOf` on the live battlefield at resolve. A selector that answers Unknown for any
  permanent refuses the link; face-down permanents never match. At most 200 permanents change per link (a notice
  says how many were left); one undo step lists every permanent changed, and undo is refused if one has left or
  changed state again.
  `Proliferate` (`effects/proliferate.cpp`, `effects/proliferate_handler.cpp`, MASS-S3) asks the caster one PICK_CARDS
  prompt (min 0) listing every permanent with a counter and every player with a poison, energy, experience or rad
  counter (a player option has card id -1); each pick gets one more of each counter kind it already has. Life,
  mana-pool and commander counters are never proliferated, and more than 150 options refuses the link. `Amount$` repeats
  the question. `RememberPut$ True` remembers the picked permanents that really get a counter, so a later link can name
  them (`Valid Permanent.IsRemembered+YouCtrl`). One undo step; undo is refused if a raised counter has changed since.
  `Phases | Defined$ ... | AnyNumber$ True` lets the caster pick which of the named permanents phase out (none to all).
  `ChangeZone` from the caster's own hand (`effects/zone.cpp`, `effects/zone_handler.cpp`, ZONE-S4) with no target puts
  one card to the battlefield (`Tapped$` honoured) or the top or bottom of the library. The card is picked by the caster
  among the hand cards matching `ChangeType$` through a `PICK_CARDS` prompt whose options go only to the caster; a
  forced choice (one candidate, `Mandatory$ True`, no `Optional$`) asks nothing, and anything else lets the caster
  decline. The pick is stored as a card id and an answer that no longer fits the hand refuses the resolve. Auras,
  planeswalkers, Sagas, Battles and cards with counters or a host stay manual, as do `ChangeNum$` above 1, `Defined$`,
  library origins (SEARCH-S3) and other destinations. Undo returns the card to its slot in the hand.
  `ChangeZoneAll`/`SacrificeAll` (`effects/zone_all.cpp`, `effects/zone_all_handler.cpp`) move every card matching
  `ChangeType$`/`ValidCards$` from the battlefield or the graveyards (`Origin$` is one of them) to the battlefield,
  a graveyard, exile or a hand, chosen from the live zones at resolve and sent to their owners' zones. Hand and
  library origins, library destinations, `Tapped$`, `GainControl$`, `ChangeNum$` and `Defined$` stay manual. Auras
  returning to the battlefield need a host, so they stay in the graveyard and a partial-resolve notice says how many
  (until ATT-S3). At most 100 cards move per link (`ZONE_ALL_CAPPED` says how many were left). Battlefield
  origins undo like `DestroyAll`; graveyard origins record each card's slot, and undo is refused if a moved card has
  left its destination.
- `GainControl` (CTRL-S1b): one targeted permanent moves to the caster's battlefield (a normal move, so it gets a
  new card id and leaves combat); `Untap$ True` untaps it, and `AddKWs$` with `LoseControl$ EOT` grants the
  keywords as until-end-of-turn buffs. An until-end-of-turn gain is registered on the game's return list (ids
  only) and the turn-ended hook gives the card back; an entry whose card has left or moved again no longer
  matches and is dropped. `CONTROL_CHANGED` announces each change. Undo moves the card back and is refused once
  it has left. Player targets, `Defined$` cards, `NewController$`, durations other than `EOT`, `ExchangeControl`,
  `ControlPlayer` (until a client can play the controlled turn) and control statics stay manual.
- Hidden information: peeks and library searches are unsupported until reviewed.
- Undo: `Command_UndoResolve` undoes the most recent resolved spell or trigger as a single atomic unit
  (restoring the spell to the stack, reversing draws in library order, reversing life and player
  damage changes, and restoring permanents moved by `DestroyAll`, `Destroy`, or `ChangeZone` —
  including stolen permanents, counters, tokens and attachments), refusing with
  `UNDO_RESOLVE_FAILED` if any affected card has moved since resolution. Damage and loyalty changes
  are reversed too; damage that a turn change cleared or whose card was moved by hand is skipped, not
  a refusal, while a damaged planeswalker or battle that left the battlefield does refuse.
- Card types come from the card's script. A card with no script (most tokens) is a creature if it
  has P/T and otherwise unknown; a `DestroyAll` that can't tell whether such a card matches is
  refused and names the card.
- Split cards: the half cast (`CardToMove.active_face`, or `face_name` on the resolve command) is the one that resolves; one with no face is still refused. Fuse is not automated. An adventure half that resolves is exiled with the note "On an adventure"; casting the creature half from exile is manual (cost payment is not changed). A countered adventure goes to the graveyard.
- Creating a game with `automate_card_effects` on a server with no cardsfolder is refused, but
  only the resolve-side refusal has a test; the create-game check lives in the protocol handler.
- The desktop client logs resolve notices but has no Resolve button or create-game toggle yet;
  those are in webatrice only.
- P/T counters are not counted: Cockatrice card counters have no names, so a +1/+1 counter is applied by
  editing P/T by hand (which makes the P/T a sticky override) until a counter convention is chosen.
- The desktop client's "+1/+1" and "Set P/T" send absolute values, so a quick pump makes the P/T a sticky
  override. "Reset P/T" sends nothing when the printed and displayed values match; clear an override by
  setting an empty P/T. Setting a value equal to the base also clears it.
- A card left manual (override, face-down, no integer base such as `*/*`, or hit by an unsupported static)
  keeps its last number until edited. Statics from other zones, type-changing statics and granted
  keywords are not seen.
- Copies, face-down and layers beyond additive 7c P/T: cards touched by them stay manual.
- Variable P/T counts that aren't supported (the card stays manual): `CardCounters`, `Devotion`, `Chroma`,
  `YourLifeTotal`, `Compare`, `ValidExile`, `ValidLibrary`, `xPaid`, `ChosenNumber`, `PlayerCount*`, anything
  with a `$` after the selector, and `Remembered$`/`Equipped$` amounts. Hand contents are hidden,
  so only `Count$ValidHand Card.YouOwn`/`YouCtrl`/`OppOwn` (and `NumInAllHands`) work, not typed hand counts.
  Battlefield `YouOwn`/`OppOwn` is unknown (owners aren't tracked there). CDA cards the server can't work out
  (conditions, `AddType$`, other zones, `1+*` written in `PT:`, a base side that isn't a number) go manual and
  show their printed `*/*`. Selector properties are limited to a fixed list of supertypes, card types and
  basic land types; colours, `Token`, subtypes and `cmc`/`power` tests are unsupported.
- Type changes: if any face-up permanent has a Continuous static with `AddType$`, `RemoveType$`, `SetType$`,
  `Remove...Types$` or `AddAllCreatureTypes$`, type tests other than `Card`/`Permanent` are unknown for every
  battlefield card, so counts and anthems that rely on types go manual. A `K:Changeling` card matches any creature
  subtype. `AffectedDefined$ Self` on a P/T static works like `Affected$ Card.Self`; other `AffectedDefined$`
  values are unsupported.
  This check covers P/T only: targeting and `DestroyAll` still read printed types, so a permanent animated by
  a static can be missed by "destroy all creatures".
- Permanents animated or crewed by activated abilities are counted by their printed types.
- Unscripted cards with a P/T (most tokens) are treated as creatures, so an unscripted noncreature with a
  typed-in P/T can be miscounted.
- Command-zone `Effect` objects and `RememberObjects` state (e.g. Palace Jailer) are not modelled.
- Replacement effects (`R:`) are unsupported, and their cards stay manual.
- Owner vs controller: the player whose battlefield a card is on controls it. The owner comes from the
  "Owner:" line Cockatrice adds to the annotation when a card moves to another player's zone, so
  DestroyAll, Destroy and ChangeZone send a stolen card to its owner's zone. Other control-dependent rules
  are not modelled.
- Targets: one per spell, from one arrow drawn from the spell once it is on the stack (cards in hand
  can't be arrow sources). Multi-target, divided and "up to" spells need the prompt protocol; a
  `TargetMin$ 0` spell with no arrow is refused, so a spell cast with no target is moved by hand.
- Targeting restrictions are read only from the target's own script: keywords granted by other
  cards, and tokens without a script, are not seen. Protection and Ward always refuse.
- DealDamage resolves at players, creatures, and planeswalkers or battles with one kind of counter;
  `DamageAll` hits every matching permanent and `ValidPlayers`. `ValidTgts$ Any` is now honest in the
  coverage report. Lifelink, Infect, Wither and Deathtouch sources are refused, and so is any damage
  while a face-up permanent has an `R:` line for `DamageDone`; other prevention (emblems,
  command-zone effects) is not seen.
- A commander moved by Destroy or ChangeZone is not redirected to the command zone; the usual
  commander zone-change notice is raised and its owner moves it by hand.
- Tokens: only the `Token` effect with the params listed in build step 7b. Other params (`RememberTokens`,
  `TokenPower`/`TokenToughness`, `TokenAttacking`, `AtEOT`, `AttachedTo`, `WithCounters`, conditions, ...) keep
  the card manual. Amounts are plain integers (no X or counts), `TokenOwner$` other than `You` is unsupported,
  and a token has no card art. A token script missing on the server refuses the resolve (create by hand).
  At most 100 tokens per resolve. Tokens made by script are typed; tokens made by hand are not.
- Undo of a token-making spell removes its tokens, and is refused if one has moved or is gone (counters and
  tapping are fine).
- Triggers stay manual (no offer is made) for: unsupported shapes and chains (selectors the server can't judge,
  such as `Card.Self+kicked`, `wasCast*`, `CheckSVar`/`IsPresent`/revolt
  conditions, `Static$ True` lines whose chain the server cannot run at the end of the command, other trigger modes),
  face-down and morph entries and turning a card face
  up, tokens and copies, cards another player or a judge puts on your battlefield, control changes,
  split cards, cards with a vetoing `S:` or `R:` line, MDFC and transform back faces, trigger ordering
  and timing, "as enters" replacements, and desktop client users (no Resolve button). A mass move is
  capped (per command and per player; see `TRIGGER_FLOOD_CAPPED`), and identical offers are grouped (below).
- Grouped offers: adjacent offers with the same controller, watcher script and event kind share one stack
  token (`Server_Card::offeredQueue`; the token shows `ServerInfo_Card.offer_count` and an " xN" annotation,
  and `TRIGGER_OFFERED` carries the count in `value`). Each Resolve takes one member and the token stays until
  the last; undoing a resolve puts that member back. Declining the token declines the group. The flood caps
  count groups; `game/trigger_member_limit` (default 1000) caps members per group, and the omitted notice
  counts the leftovers. A trigger with an `ActivationLimit$` or `ResolvedLimit$` groups only members of one
  watcher permanent (each member counts a use on offer; withdrawing the offer gives them all back), and a granted
  (`AddTrigger$`) trigger groups by its granting card and SVar. Wards, attack costs, effect-made triggers and state
  triggers never group. Nor does an optional (`OptionalDecider$`) enters trigger whose effect reads the card that
  entered (`TriggeredCard`): each gets its own token, whose annotation starts with that card and the number read from
  it (`Trigger: [Big Lizard, toughness 7] ...`, kept up to date; a card that entered face down is not named). More than
  ten for one watcher's trigger, or a command whose offers could reach a flood cap, still group.
- Offers are logged as "creates token: <name>" by clients, and webatrice needs a Resolve action on stack
  tokens and to render `TRIGGER_OFFERED` (separate PR).
- Valid-target query: Protection, Ward and cards whose type the server doesn't know (tokens without
  a script) come back as `unknown_cards`; granted keywords, player hexproof and colour-based
  protection are not seen, as in Resolve. Hand, library, graveyard and exile targets are never
  listed. The webatrice highlighting that consumes the query is a separate change; the desktop
  client doesn't send it.
- The stack with conditional auto-pass and priority is later work that builds on `ValidSelector`,
  the prompt protocol and Resolve.

## Global stack order

Stack zones stay per player: a spell lives in its owner's stack zone and every existing command (move, resolve, undo, arrows) keeps working on it. On top of that the server tracks one game-wide order across all players' stacks, bottom to top, as a list of (player id, card id) pairs. Card ids are only unique per player, so the pair is the identity.

- Tracked, never enforced. No command is refused because of the order, and manual play is unchanged.
- Maintained at the one choke point, `Server_CardZone` insert/remove on a zone named `stack`, so moves, tokens, destroy-on-move, concede and undo are all covered. A card that leaves and re-enters a stack in the same command (an owner reordering) keeps its global slot instead of jumping to the top.
- Changes only mark the order dirty. `Server_Game::flushRulesState` emits one `Event_StackChanged` (GameEvent extension 2040, the full list, so applying it is idempotent) after the command's own events. `Server_AbstractParticipant::processGameCommand` calls it after every command (including judge-forwarded ones); `removeParticipant` flushes on its own.
- `Event_GameStateChanged.stack_order` (field 21) carries the same list on join, reconnect and every state refresh.
- `ResolveRecord.globalStackIndex` remembers the spell's slot so `Command_UndoResolve` puts it back where it was, not on top.

## Exile this, return it transformed (SAGA-DFC)

`effects/zone.cpp` and `effects/zone_handler.cpp` resolve one fixed pair: an untargeted self exile (`Origin$ Battlefield |
Destination$ Exile | RememberChanged$ True`) whose `SubAbility$` is `Defined$ Remembered | Origin$ Exile | Destination$
Battlefield | Transformed$ True` (with or without `GainControl$ True`). That is the last chapter of a double-faced Saga.
The card returns through the ordinary move with the second face of its script up, as a new object (no lore counters), so
the Saga sacrifice notice never fires for it. Without `GainControl$ True` it returns under its owner's control even when
another player ran the chapter (a stolen Saga); with it, under the chapter's controller. `WithCountersType$` /
`WithCountersAmount$` counters and `AttachedTo$` or `AttachedToPlayer$` hosts (`ParentTarget`,
`TriggeredCardLKICopy`) are placed or attached as it enters. One undo unit, including the control it was under. Stays
manual: a self exile with any other next link, a card with no back face, a host the server can't find, any other chapter
shape.

## Dice and coins (DICE-AND-COINS)

`RollDice` and `FlipCoin` are automated for the common shape: one die (`Sides$`, six by default) whose result
picks a sub-ability from `ResultSubAbilities$ 1-9:Name,10-20:Name,Else:Name`, or a coin flip that picks
`WinSubAbility$` / `LoseSubAbility$` (heads is the win; the call changes nothing on a fair coin) or, with
`NoCall$ True`, `HeadsSubAbility$` / `TailsSubAbility$`; a plain `SubAbility$` follows either. The parse is
`rules::DiceSpec` (`dice_spec.h`), the checks `effects/dice.cpp` (each branch is checked as a chain, like a Charm
mode), the roll is made while the resolver expands the chain (`server_card_effects.cpp`, because the result picks the
branch, like a Charm answer), and `game/effects/dice_handler.cpp` announces it with the ordinary `Event_RollDie` (a coin
is a two-sided die). The roll uses the server `rng`. Results are kept on the resolving spell
(`CardRulesState::rolledResults`) so planning again after a prompt answer does not re-roll; the field is cleared on
every zone change. Undo reverts the sub-ability's effects through their own steps and never rolls; the roll stays in
the log, and resolving again rolls again. Manual (reason `param:<api>.<key>`): `ResultSVar$` / `StoreResults$`,
`Amount$` above one, `Modifier$`, `Flipper$`, `FlipUntilYouLose$`, `ValidTgts$` on the roll or flip, `ForEachPlayer$`,
`Defined$` other than `You`, reroll and highest/lowest variants, and unreadable result ranges.
