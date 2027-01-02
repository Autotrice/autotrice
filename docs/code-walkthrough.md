# Autotrice Code Walkthrough

How Autotrice turns Forge card scripts into live, undoable Commander rules automation in Servatrice without
breaking manual play. A bare file name such as `cost` below is a `.h`/`.cpp` pair; single files keep their
extension.

## 1. Repository Map

| Path | Responsibility |
|---|---|
| `libcockatrice_rules/libcockatrice/rules/` | Forge script parser, spec structs, support checks, `EffectRegistry` (no server dependencies) |
| `libcockatrice_rules/libcockatrice/rules/effects/` | Per-API support/static check modules registered into `EffectRegistry` |
| `libcockatrice_protocol/libcockatrice/protocol/pb/` | Protobuf commands, responses and events shared with [autotrice-web](https://github.com/Autotrice/autotrice-web) |
| `libcockatrice_network/libcockatrice/network/server/remote/game/` | Game loop, command handlers, effect resolver, prompts/pause, triggers, statics, combat, mana, `BoardEvalCache` |
| `servatrice/src/` | Servatrice daemon, DB/auth, rate limits, rooms, runtime Forge folder configuration |
| `servatrice/dev/` | `servatrice-dev` in-memory development server |
| `tests/rules/` | Parser, spec and `forge_coverage_test` unit tests |
| `tests/movecard_tests/` | Server integration tests (effects, triggers, combat, mana, undo, perf parity) |
| `tests/scenarios/` | `scenario_runner` JSON end-to-end 2p and 4p Commander scenarios (`tests/scenarios/README.md`) |
| `tests/sim/` | `sim_runner` 4-player Commander fuzz/telemetry simulator ([docs/sim-telemetry.md](sim-telemetry.md)) |
| `tests/protocol/` | `check_proto_numbers.cmake` (`proto_numbers_test`) collision guard |
| `scripts/` & `tools/` | Coverage/deck triage scripts (`scripts/`), `tools/claude/check.sh` quiet build+test wrapper |
| `cockatrice/` & `oracle/` | Upstream desktop client and card importer (off in headless builds) |

## 2. High-Level Architecture

```mermaid
flowchart TB
    Client["autotrice-web (React/TS Client)"] <-->|"Command_* / Response_* / Event_*"| Proto["libcockatrice_protocol (*.proto)"]
    Proto <--> Transport["servatrice/ (Server & Rooms)"]
    Transport <--> Game["libcockatrice_network/.../server/remote/game/ (Server_Game, Server_Player, CardEffectResolver)"]
    Game -->|"Reads parsed CardScript & FaceSupport"| Rules["libcockatrice_rules/ (CardScriptLibrary, EffectRegistry, *_spec)"]
    Forge["Runtime Forge cardsfolder + tokenscripts"] -->|"Loaded at startup (never vendored)"| Rules
```

Because `libcockatrice_rules` doesn't depend on `Server_Game`, the parser, spec validators and
`forge_coverage_test` run without a server. `Server_Game` is the only authority for live board state and undo
records.

## 3. Layer 1 — Pure Rules Library (`libcockatrice_rules`)

Location: `libcockatrice_rules/libcockatrice/rules/`

### Script Loading & AST
- `card_script_library.{h,cpp}` (`CardScriptLibrary`): Loads Forge `.txt` scripts from `game/forge_cardsfolder`, `game/forge_tokenscripts` and `game/forge_editions` (configured in `servatrice/src/servatrice.cpp`) on demand and indexes faces/split/MDFC/token names.
- `card_script`:
  - `CardScript` holds a card's `CardFace` entries plus `alternateMode` (`Split`, `DoubleFaced`, `Adventure`,
    `Modal`, `Flip`, ...).
  - `CardFace` stores `abilities` (`A:`), `triggers` (`T:`), `statics` (`S:`) and `replacements` (`R:`) as
    `QList<ScriptAbility>`, `keywords` (`K:`) as `QStringList`, `svars` (`SVar:` map) and `unknownKeys`.
  - `ScriptAbility` is one parsed `Key$ Value | ...` line (`api`, `kind`, `params`, `subAbility`, ...).

### Spec Parsers
Value-type parsers that turn Forge strings into typed specs without touching game objects:
- **Costs & payments:** `cost`, `cost_modifier`, `cost_payment`, `unless_spec`
- **Selectors, targets & expressions:** `valid_selector`, `defined_spec`, `count_expr`,
  `target_spec`, `player_spec`, `change_targets.h`
- **Abilities, triggers & replacements:** `trigger_spec`, `trigger_mode`, `trigger_attacks`,
  `trigger_spellcast`, `replacement_spec`, `mana_ability`, `mana_convert_spec`,
  `restricted_mana`
- **Continuous statics & keywords:** `pt_static`, `keyword_grant`, `ability_grant`,
  `lose_abilities`, `control_static.h`, `play_permission_static`, `cast_restriction`,
  `combat_restriction`, `cant_target`, `cant_attach`, `cant_regenerate`,
  `cant_prevent_static`, `hand_size_static`, `land_play_static`, `life_static`,
  `panharmonicon_static`, `static_condition`
- **Effects & card modes:** `zone_move_spec`, `token_effect`, `copy_spec`,
  `animate_spec`, `attach_spec`, `control_spec`, `saga_spec`, `class_spec`,
  `alt_cast_spec`, `etb_counter`, `repeat_each`, `branch_spec`, `flow_spec`,
  `parsed_specs`

### Support Gating & `EffectRegistry`
- `script_support` computes `FaceSupport`: `AbilitySupport` per `A:`/`T:` line, `KeywordSupport` per `K:`
  line, and the domain-scoped vetoes `etbVetoed` and `abilitiesVetoed`. An unsupported `S:` or `R:` line vetoes
  only the domain it can affect. Unsupported shapes stay manual with a `category:detail` reason for
  [docs/forge-coverage.md](forge-coverage.md).
- `effect_registry` (`EffectRegistry`) registers each API family's support check and targeting rules from
  the modules in `effects/`. A link `EffectRegistry` rejects never reaches a server effect handler.

## 4. Layer 2 — Wire Protocol (`libcockatrice_protocol`)

Location: `libcockatrice_protocol/libcockatrice/protocol/pb/`

Autotrice messages live in their own `.proto` files. Numbers are listed in [docs/proto-registry.md](proto-registry.md),
which `scripts/gen_proto_registry.py` generates, and checked by `proto_numbers_test`.

- **Commands (`game_commands.proto` & `command_*.proto`):** `Command_ResolveCard`, `Command_UndoResolve`,
  `Command_ActivateAbility`, `Command_TapForMana`, `Command_UndoMana`, `Command_PayCost`, `Command_PromptResponse`,
  `Command_QueryValidTargets`, `Command_QueryCardSupport`, `Command_DeclareAttacker`, `Command_DeclareBlocker`,
  `Command_ConfirmCombat`, `Command_DealCombatDamage`, `Command_SetDesignation`, `Command_ProposeShortcut`,
  `Command_StopShortcut`, `Command_SetPhaseStops`.
- **Responses (`response.proto` & `response_*.proto`):** `Response_ValidTargets`, `Response_CardSupport`,
  `Response_CardSupportBatch`, `Response_TapForMana`, `Response_CombatDamagePlan`, `Response_PayCost`,
  `Response_Activate`.
- **Events (`game_event.proto` & `event_*.proto`):** `Event_PromptRequest`, `Event_GameLogNotice`,
  `Event_StackChanged`, `Event_ChangeZoneProperties`, `Event_ReverseTurn`, `Event_PlayerOrderChanged`.

`Autotrice/autotrice-web` reads these files from its `vendor/cockatrice` submodule. A web PR that needs a newer protocol
moves the submodule to a commit on this repository's `develop` itself.

## 5. Layer 3 — Server Execution Engine

Location: `libcockatrice_network/libcockatrice/network/server/remote/game/`

### Entry Points & Core Game Objects
- `server_player` (`Server_Player`): dispatches client commands (`cmdResolveCard`, `cmdActivateAbility`,
  `cmdTapForMana`, `cmdPromptResponse`, `cmdDeclareAttacker`, ...).
- `server_game` (`Server_Game`), `server_card` (`Server_Card`), `server_cardzone`
  (`Server_CardZone`): own live zones, card attributes, counters, arrows and trigger recompute hooks.

### Two-Phase Effect Pipeline (`CardEffectResolver`)
`server_card_effects` (`CardEffectResolver`), `effect_handler`, `effect_support`,
`defined_resolver` and `effects/*_handler.cpp`:

1. **Support check:** `CardEffectResolver::resolve()` checks the chain against `EffectRegistry` / `script_support`.
   A spell runs a safe supported prefix (emitting `CARD_PARTIALLY_RESOLVED`) when the skipped tail has no targets,
   or is refused (`RESOLVE_REFUSED`) without changing state.
2. **Plan pass (`plan()`):** each link's handler reads the live board and arrows without changing them, passing
   `RememberedCards` (`RememberChanged$`, `RememberMilled$`, `RememberTokens$`, `Imprint$`, `ChosenCard`, ...) along
   the `SubAbility$` links.
3. **Execute pass:** once the whole chain (or segment) plans cleanly, steps run in order, emit standard
   `GameEvent`s via `GameEventStorage`, and append `ResolveSnapshotCard` / handler steps to a `ResolveRecord`.

### Interactive Prompts & Level 3 Resolve Pause
`resolve_pause` and `server_prompt.h`:
- When an effect needs a player's choice mid-resolution (library search pick, scry/surveil, modal/choose-card,
  replacement order), `resolvepause` runs the planned prefix, holds new triggers per CR 603.3b, snapshots targets
  and `RememberedCards` by player/zone/card ID (`SavedTarget`, `SavedCardRef`, `SavedRemembered`; never raw
  pointers), and emits `Event_PromptRequest`.
- On `Command_PromptResponse`, `server_player` resumes against the live board and folds every executed segment
  into one `ResolveRecord`.

### Atomic Undo
`Command_UndoResolve` calls `CardEffectResolver::undo()` on the top `ResolveRecord`:
1. Runs `checkUndo()` on every recorded step first, refusing if any step can't be cleanly reversed.
2. Runs `undo()` in reverse order, restoring moved cards (`ResolveSnapshotCard`), trigger offer tokens, counters,
   life and card rules state.

### ETB Replacements, Trigger Offers & Card Lifecycles
- **ETB & replacements:** `server_enter_event`, `server_enter_copy`, `server_etb_counters`,
  `effects/replacement_body`, `effects/token_replace` apply enters-tapped/counter/copy
  replacements as cards enter.
- **Trigger offers:** `server_trigger_offers` detects triggers and puts an offer token on the controller's
  stack (`TRIGGER_OFFERED`). Resolving it runs `Command_ResolveCard`; moving it anywhere declines and destroys it.
- **Abilities & special card states:** `server_abilities`, `server_granted_abilities`,
  `server_saga`, `server_morph.cpp`, `server_phasing`, `server_sba`.

### Continuous Static Evaluation & `BoardEvalCache`
Continuous statics are recomputed from the live board inside single-command read scopes:
- **Static evaluators:** `server_pt_statics`, `server_keyword_statics`,
  `server_control_statics`, `server_lost_abilities`, `server_effect_statics`,
  `server_life_statics`, `server_cant_target`, `server_cast_restrictions`,
  `server_combat_restrictions`, `server_play_permissions`, `server_top_card_statics`,
  `server_rules_support`.
- **Performance cache:** `server_eval_cache` provides `BoardEvalScope` and `BoardEvalCache` (indexes for
  statics, replacements, type grants and off-board statics). Rules for using it: principle 11 in
  [rules-design-approach.md](rules-design-approach.md); parity tests are in
  `tests/movecard_tests/rules_recompute_perf_test.cpp`.

### Combat, Mana, Shortcuts & Gap Recording
- **Combat:** `server_combat` (attacker/blocker checks with `force` bypass, combat damage plan and
  resolution).
- **Mana & costs:** `server_mana` (`Command_TapForMana`, `Command_UndoMana`, `Command_PayCost`).
- **Journal & shortcuts:** `server_journal`, `server_shortcut` (turn history, repeatable action
  proposals).
- **Gap telemetry:** `server_gap_recorder` records unautomated card interactions met in live games.

## 6. End-to-End Trace: Resolving and Undoing a Spell

1. The player casts a card by moving it to the stack and drawing targeting arrows (`Server_Arrow`).
2. The client sends `Command_ResolveCard` → `Server_Player::cmdResolveCard()`.
3. `CardEffectResolver::resolve()` opens a `BoardEvalScope`, looks up the `CardFace` in `CardScriptLibrary`, and
   checks the `SP$` + `SubAbility$` chain against `EffectRegistry`.
4. Each link handler plans its steps (passing `RememberedCards`). If a choice is needed mid-chain, `resolve_pause`
   emits `Event_PromptRequest` and waits for `Command_PromptResponse`.
5. Planned steps execute, emitting `GameEvent`s and `CARD_RESOLVED` (or `CARD_PARTIALLY_RESOLVED`), and save one
   `ResolveRecord`.
6. The post-command recompute updates continuous P/T, keywords and types, and offers triggers via
   `server_trigger_offers`.
7. On `Command_UndoResolve`, `CardEffectResolver::undo()` runs `checkUndo()` on every step, reverts them in reverse
   order, and recomputes the board.

## 7. Testing & Verification

| Suite | Location | Purpose |
|---|---|---|
| Rules unit tests | `tests/rules/` | `CardScript`, spec parsers, `EffectRegistry`, `forge_coverage_test` |
| Server integration tests | `tests/movecard_tests/` | Handlers, prompts, triggers, combat, mana, undo, eval-cache parity |
| Protocol guard | `tests/protocol/check_proto_numbers.cmake` | Fails on duplicate protobuf extension or enum numbers |
| JSON scenarios | `tests/scenarios/scenario_runner.cpp` | Replays real `Server_Game` + Forge script sequences for 2p and 4p Commander (`tests/scenarios/README.md`) |
| 4p simulation | `tests/sim/sim_runner.cpp` | Multi-turn 4-player Commander simulation with `--probe-undo` and reconnect parity checks ([docs/sim-telemetry.md](sim-telemetry.md)) |

How to build and run tests: `AGENTS.md` ("Build, test, done").

## 8. Adding a New Rules Slice

Read [rules-design-approach.md](rules-design-approach.md) first; slicing and PR rules are in `AGENTS.md`.

1. Pick the next blocker (open issues by priority, then [docs/forge-coverage.md](forge-coverage.md)).
2. Parsing + `EffectRegistry` checks in `libcockatrice_rules/`, with tests in `tests/rules/`.
3. The server handler (`plan()` + `checkUndo()` + `undo()`) in
   `libcockatrice_network/libcockatrice/network/server/remote/game/effects/`, with tests in `tests/movecard_tests/`
   (and `tests/scenarios/` where relevant).
4. New protobuf numbers: pick free ones from [docs/proto-registry.md](proto-registry.md), then regenerate it with
   `python3 scripts/gen_proto_registry.py` and run `proto_numbers_test`.
