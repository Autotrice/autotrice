# Autotrice Code Walkthrough

This guide walks through how **Autotrice** (`Autotrice/autotrice`) turns Forge card scripts into live, undoable Commander rules automation inside Servatrice without breaking manual Cockatrice play.

---

## 1. Repository Map

| Path | Responsibility |
|---|---|
| `libcockatrice_rules/libcockatrice/rules/` | Pure C++ Forge script parser, spec structs, support checks, and `EffectRegistry` (**zero server dependencies**) |
| `libcockatrice_rules/libcockatrice/rules/effects/` | Per-API support/static check modules (`70` files registered into `EffectRegistry`) |
| `libcockatrice_protocol/libcockatrice/protocol/pb/` | Protobuf commands, responses, and game events shared with [autotrice-web](https://github.com/Autotrice/autotrice-web) |
| `libcockatrice_network/libcockatrice/network/server/remote/game/` | Server game loop, command handlers, two-phase effect resolver, prompts/pause, triggers, statics, combat, mana, and `BoardEvalCache` |
| `servatrice/src/` | Servatrice daemon, DB/auth, rate limits, room management, and runtime Forge folder configuration |
| `servatrice/dev/` | `servatrice-dev` in-memory development server binary |
| `tests/rules/` | Pure parser, spec, and `forge_coverage_test` unit tests |
| `tests/movecard_tests/` | Server-side integration tests (effects, triggers, combat, mana, undo, perf parity) |
| `tests/scenarios/` | `scenario_runner` JSON end-to-end 2p and 4p Commander scenarios (`tests/scenarios/README.md`) |
| `tests/sim/` | `sim_runner` automated 4-player Commander fuzz/telemetry simulator ([docs/sim-telemetry.md](sim-telemetry.md)) |
| `tests/protocol/` | `check_proto_numbers.cmake` (`proto_numbers_test`) collision guard |
| `scripts/` & `tools/` | Coverage/deck triage scripts (`scripts/`) and `tools/claude/check.sh` quiet build+test wrapper |
| `docs/` | Design principles, Forge DSL decisions, coverage report, protocol registry, telemetry docs |
| `cockatrice/` & `oracle/` | Upstream Cockatrice desktop client and card importer (retained from upstream, off in headless builds) |

---

## 2. High-Level Architecture

The rules stack is split into three strict layers:

```mermaid
flowchart TB
    Client["autotrice-web (React/TS Client)"] <-->|"Command_* / Response_* / Event_*"| Proto["libcockatrice_protocol (*.proto)"]
    Proto <--> Transport["servatrice/ (Server & Rooms)"]
    Transport <--> Game["libcockatrice_network/.../server/remote/game/ (Server_Game, Server_Player, CardEffectResolver)"]
    Game -->|"Reads parsed CardScript & FaceSupport"| Rules["libcockatrice_rules/ (CardScriptLibrary, EffectRegistry, *_spec)"]
    Forge["Runtime Forge cardsfolder + tokenscripts"] -->|"Loaded at startup (never vendored)"| Rules
```

Keeping `libcockatrice_rules` independent of `Server_Game` means the parser, spec validators, and `forge_coverage_test` (all 35k+ Forge faces) run in isolation without spinning up a server, while `Server_Game` remains the single authority for live board state and undo records.

---

## 3. Layer 1 — Pure Rules Library (`libcockatrice_rules`)

Location: `libcockatrice_rules/libcockatrice/rules/`

### Script Loading & AST
- `card_script_library.{h,cpp}` (`CardScriptLibrary`): Loads Forge `.txt` scripts from `game/forge_cardsfolder`, `game/forge_tokenscripts` and `game/forge_editions` (configured in `servatrice/src/servatrice.cpp`) on demand and indexes faces/split/MDFC/token names.
- `card_script.{h,cpp}`:
  - `CardScript` holds all `CardFace` entries for a card plus `alternateMode` (`Split`, `DoubleFaced`, `Adventure`, `Modal`, `Flip`, etc.).
  - `CardFace` stores `abilities` (`A:` lines), `triggers` (`T:` lines), `statics` (`S:` lines), and `replacements` (`R:` lines) as `QList<ScriptAbility>`, `keywords` (`K:` lines) as `QStringList`, `svars` (`SVar:` map), and `unknownKeys`.
  - `ScriptAbility` represents parsed `Key$ Value | ...` parameters (`api`, `kind`, `params`, `subAbility`, etc.).

### Spec Parsers
Dedicated value-type parsers translate Forge strings into typed specs without touching game objects:
- **Costs & payments:** `cost.{h,cpp}`, `cost_modifier.{h,cpp}`, `cost_payment.{h,cpp}`, `unless_spec.{h,cpp}`
- **Selectors, targets & expressions:** `valid_selector.{h,cpp}`, `defined_spec.{h,cpp}`, `count_expr.{h,cpp}`, `target_spec.{h,cpp}`, `player_spec.{h,cpp}`, `change_targets.h`
- **Abilities, triggers & replacements:** `trigger_spec.{h,cpp}`, `trigger_mode.{h,cpp}`, `trigger_attacks.{h,cpp}`, `trigger_spellcast.{h,cpp}`, `replacement_spec.{h,cpp}`, `mana_ability.{h,cpp}`, `mana_convert_spec.{h,cpp}`, `restricted_mana.{h,cpp}`
- **Continuous statics & keywords:** `pt_static.{h,cpp}`, `keyword_grant.{h,cpp}`, `ability_grant.{h,cpp}`, `lose_abilities.{h,cpp}`, `control_static.h`, `play_permission_static.{h,cpp}`, `cast_restriction.{h,cpp}`, `combat_restriction.{h,cpp}`, `cant_target.{h,cpp}`, `cant_attach.{h,cpp}`, `cant_regenerate.{h,cpp}`, `cant_prevent_static.{h,cpp}`, `hand_size_static.{h,cpp}`, `land_play_static.{h,cpp}`, `life_static.{h,cpp}`, `panharmonicon_static.{h,cpp}`, `static_condition.{h,cpp}`
- **Effects & card modes:** `zone_move_spec.{h,cpp}`, `token_effect.{h,cpp}`, `copy_spec.{h,cpp}`, `animate_spec.{h,cpp}`, `attach_spec.{h,cpp}`, `control_spec.{h,cpp}`, `saga_spec.{h,cpp}`, `class_spec.{h,cpp}`, `alt_cast_spec.{h,cpp}`, `etb_counter.{h,cpp}`, `repeat_each.{h,cpp}`, `branch_spec.{h,cpp}`, `flow_spec.{h,cpp}`, `parsed_specs.{h,cpp}`

### Support Gating & `EffectRegistry`
- `script_support.{h,cpp}` computes `FaceSupport` (`AbilitySupport` per `A:`/`T:` line, `KeywordSupport` per `K:` line, plus domain-scoped vetoes `etbVetoed` and `abilitiesVetoed`). An unsupported `S:` or `R:` line only vetoes the domain it can affect, while keeping unsupported shapes manual with explicit `category:detail` reasons for [docs/forge-coverage.md](forge-coverage.md).
- `effect_registry.{h,cpp}` (`EffectRegistry`): Registers each API family's support-check and targeting rules from the 70 modules under `libcockatrice_rules/libcockatrice/rules/effects/`. Any link rejected by `EffectRegistry` cannot reach a server effect handler.

---

## 4. Layer 2 — Wire Protocol (`libcockatrice_protocol`)

Location: `libcockatrice_protocol/libcockatrice/protocol/pb/`

Cockatrice's protobuf messages are extended cleanly in dedicated `.proto` files and guarded by [docs/proto-registry.md](proto-registry.md) + `tests/protocol/check_proto_numbers.cmake` (`proto_numbers_test`):

- **Commands (`game_commands.proto` & `command_*.proto`):** `Command_ResolveCard`, `Command_UndoResolve`, `Command_ActivateAbility`, `Command_TapForMana`, `Command_UndoMana`, `Command_PayCost`, `Command_PromptResponse`, `Command_QueryValidTargets`, `Command_QueryCardSupport`, `Command_DeclareAttacker`, `Command_DeclareBlocker`, `Command_ConfirmCombat`, `Command_DealCombatDamage`, `Command_SetDesignation`, `Command_ProposeShortcut`, `Command_StopShortcut`, `Command_SetPhaseStops`.
- **Responses (`response.proto` & `response_*.proto`):** `Response_ValidTargets`, `Response_CardSupport`, `Response_CardSupportBatch`, `Response_TapForMana`, `Response_CombatDamagePlan`, `Response_PayCost`, `Response_Activate`.
- **Events (`game_event.proto` & `event_*.proto`):** `Event_PromptRequest`, `Event_GameLogNotice`, `Event_StackChanged`, `Event_ChangeZoneProperties`, `Event_ReverseTurn`, `Event_PlayerOrderChanged`.

When `libcockatrice_protocol/**` changes on `develop`, `.github/workflows/webatrice-submodule.yml` opens a PR bumping the `vendor/cockatrice` submodule in `Autotrice/autotrice-web`.

---

## 5. Layer 3 — Server Execution Engine

Location: `libcockatrice_network/libcockatrice/network/server/remote/game/`

### Entry Points & Core Game Objects
- `server_player.{h,cpp}` (`Server_Player`): Dispatches client commands (`cmdResolveCard`, `cmdActivateAbility`, `cmdTapForMana`, `cmdPromptResponse`, `cmdDeclareAttacker`, etc.).
- `server_game.{h,cpp}` (`Server_Game`), `server_card.{h,cpp}` (`Server_Card`), `server_cardzone.{h,cpp}` (`Server_CardZone`): Own live zones, card attributes, counters, arrows, and trigger recomputation hooks.

### Two-Phase Effect Pipeline (`CardEffectResolver`)
`server_card_effects.{h,cpp}` (`CardEffectResolver`), `effect_handler.{h,cpp}`, `effect_support.{h,cpp}`, `defined_resolver.{h,cpp}`, and `effects/*_handler.cpp`:

1. **Support check:** `CardEffectResolver::resolve()` checks `EffectRegistry` / `script_support` for the spell or ability chain. Spells can run a safe supported prefix (emitting `CARD_PARTIALLY_RESOLVED`) when the tail has no targets, or refuse cleanly (`RESOLVE_REFUSED`) without mutating state.
2. **Plan pass (`plan()`):** Each link's handler inspects the live board and arrows without mutating anything, threading ephemeral `RememberedCards` (`RememberChanged$`, `RememberMilled$`, `RememberTokens$`, `Imprint$`, `ChosenCard`, etc.) across `SubAbility$` links.
3. **Execute pass:** Once the whole chain (or segment) plans cleanly, steps execute in order, emit standard `GameEvent`s via `GameEventStorage`, and append `ResolveSnapshotCard` / handler steps to a `ResolveRecord`.

### Interactive Prompts & Level 3 Resolve Pause
`resolve_pause.{h,cpp}` and `server_prompt.h`:
- When an effect needs a mid-resolution player choice (library search pick, scry/surveil, modal/choose-card, replacement order), `resolvepause` runs the already-planned prefix, holds newly created triggers per CR 603.3b, snapshots targets and `RememberedCards` by player/zone/card ID (`SavedTarget`, `SavedCardRef`, `SavedRemembered` — never raw pointers), and emits `Event_PromptRequest`.
- On `Command_PromptResponse`, `server_player` resumes the paused resolve against the live board and folds all executed segments into one `ResolveRecord`.

### Atomic Undo
`Command_UndoResolve` invokes `CardEffectResolver::undo()` on the top `ResolveRecord`:
1. Validates `checkUndo()` across every recorded step first (refusing if any step can no longer be cleanly reversed).
2. Runs `undo()` in reverse order, restoring moved cards (`ResolveSnapshotCard`), trigger offer tokens, counters, life, and card rules state.

### ETB Replacements, Trigger Offers & Card Lifecycles
- **ETB & replacements:** `server_enter_event.{h,cpp}`, `server_enter_copy.{h,cpp}`, `server_etb_counters.{h,cpp}`, `effects/replacement_body.{h,cpp}`, `effects/token_replace.{h,cpp}` apply enters-tapped/counter/copy replacements as cards enter the battlefield.
- **Trigger offers:** `server_trigger_offers.{h,cpp}` detects triggered abilities and creates an offer token on the controller's stack (`TRIGGER_OFFERED` notice). Resolving it runs `Command_ResolveCard`; moving it anywhere declines and destroys it.
- **Abilities & special card states:** `server_abilities.{h,cpp}`, `server_granted_abilities.{h,cpp}`, `server_saga.{h,cpp}`, `server_morph.cpp`, `server_phasing.{h,cpp}`, `server_sba.{h,cpp}`.

### Continuous Static Evaluation & `BoardEvalCache`
Because Commander boards routinely grow to 150–800+ permanents, continuous statics are recomputed from the live board inside single-command read scopes:
- **Static evaluators:** `server_pt_statics.{h,cpp}`, `server_keyword_statics.{h,cpp}`, `server_control_statics.{h,cpp}`, `server_lost_abilities.{h,cpp}`, `server_effect_statics.{h,cpp}`, `server_life_statics.{h,cpp}`, `server_cant_target.{h,cpp}`, `server_cast_restrictions.{h,cpp}`, `server_combat_restrictions.{h,cpp}`, `server_play_permissions.{h,cpp}`, `server_top_card_statics.{h,cpp}`, `server_rules_support.{h,cpp}`.
- **Performance cache:** `server_eval_cache.{h,cpp}` provides `BoardEvalScope` and `BoardEvalCache` (pre-filtered indexes for statics, replacements, type grants, and off-board statics). Scopes are strictly read-only, single-command, mutation-invalidated, and parity-tested against uncached evaluation (`setEvalCacheEnabledForTest(false)`) in `tests/movecard_tests/rules_recompute_perf_test.cpp`.

### Combat, Mana, Shortcuts & Gap Recording
- **Combat:** `server_combat.{h,cpp}` (attacker/blocker validation with `force` bypass, combat damage planning & resolution).
- **Mana & costs:** `server_mana.{h,cpp}` (`Command_TapForMana`, `Command_UndoMana`, `Command_PayCost`).
- **Journal & shortcuts:** `server_journal.{h,cpp}`, `server_shortcut.{h,cpp}` (turn history & repeatable action proposals).
- **Gap telemetry:** `server_gap_recorder.{h,cpp}` records unautomated card interactions encountered in live games.

---

## 6. End-to-End Trace: Resolving and Undoing a Spell

1. Player casts a card by moving it to the stack and drawing targeting arrows (`Server_Arrow`).
2. Client sends `Command_ResolveCard` → `Server_Player::cmdResolveCard()`.
3. `CardEffectResolver::resolve()` opens a `BoardEvalScope`, looks up the `CardFace` in `CardScriptLibrary`, and validates the `SP$` + `SubAbility$` chain via `EffectRegistry`.
4. Each link handler plans mutations into steps (threading `RememberedCards`); if a mid-chain choice is required, `resolve_pause` emits `Event_PromptRequest` and waits for `Command_PromptResponse`.
5. Planned steps execute, emitting `GameEvent`s + `CARD_RESOLVED` (or `CARD_PARTIALLY_RESOLVED`), saving one `ResolveRecord`.
6. Post-command recompute updates continuous P/T, keywords, types, and offers any triggered abilities via `server_trigger_offers`.
7. If the player sends `Command_UndoResolve`, `CardEffectResolver::undo()` verifies `checkUndo()` on every step, reverts them in reverse order, and recomputes continuous board state.

---

## 7. Testing & Verification

| Suite | Location | Purpose |
|---|---|---|
| Rules unit tests | `tests/rules/` | 384 test files covering `CardScript`, spec parsers, `EffectRegistry`, and `forge_coverage_test` |
| Server integration tests | `tests/movecard_tests/` | 738 test files covering handlers, prompts, triggers, combat, mana, undo, and eval-cache parity |
| Protocol guard | `tests/protocol/check_proto_numbers.cmake` | Fails on duplicate protobuf extension or enum numbers |
| JSON scenarios | `tests/scenarios/scenario_runner.cpp` | Replays real `Server_Game` + Forge script sequences for 2p and 4p Commander (`tests/scenarios/README.md`) |
| 4p simulation | `tests/sim/sim_runner.cpp` | Multi-turn 4-player Commander simulation with `--probe-undo` and reconnect parity checks ([docs/sim-telemetry.md](sim-telemetry.md)) |

Use the quiet build/test wrapper during development:

```bash
tools/claude/check.sh <test_target> [-R 'Suite.*']
```

---

## 8. Adding a New Rules Slice

1. Pick the next unautomated blocker from [docs/forge-coverage.md](forge-coverage.md) and review [docs/rules-design-approach.md](rules-design-approach.md).
2. Implement generic parsing + `EffectRegistry` checks in `libcockatrice_rules/` with unit tests in `tests/rules/`.
3. Implement the server handler (`plan()` + `checkUndo()` + `undo()`) in `libcockatrice_network/libcockatrice/network/server/remote/game/effects/` with integration tests in `tests/movecard_tests/` (and scenarios in `tests/scenarios/` where relevant).
4. Reserve any new protobuf numbers in [docs/proto-registry.md](proto-registry.md) and verify `proto_numbers_test` passes.
5. Format touched files with `./format.sh` and open a PR against `develop`.
