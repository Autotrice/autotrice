# 4-player Commander simulator (`tests/sim/sim_runner`)

`tests/sim/sim_runner.cpp` runs hands-off, multi-turn 4-player Commander games against the real server code to catch
crashes, mana bugs, state-lifecycle leaks, reconnect drift, undo mismatches and multiplayer combat/prompt regressions.
Its telemetry fields, flags and probe details are in [sim-telemetry.md](sim-telemetry.md). The same folder holds the
rest of the program: `sim_env` (RNG, client, server, script loading), `sim_driver` (the bot), `sim_probes` (state
dumps, invariant, reconnect and undo checks, known xfails) and `sim_scenario_emit` (failure ledger and scenarios).

## Core rule

Every action the bot takes goes strictly through `Server_Player::processGameCommand` using the protobuf commands a
client sends. Setup uses `Command_DeckSelect` + `Command_ReadyStart`; the bot discovers legal plays with
`Command_QueryCardSupport` / `Command_QueryValidTargets` and pays only with `Command_TapForMana` + `Command_PayCost`.
It reuses `Server_Game`, `ScriptedServer`, `CardScriptLibrary`, `CardRulesState` and the real command/event paths, so
automation, prompts, combat, stack resolution and state cleanup are tested together with no duplicated rules logic.
Simulation uses `SeededRng(seed)` so a failure prints an exact CLI invocation that reproduces it bit-for-bit.

## Decks and tiers

- **Tier A (synthetic pod):** committed clean-room fixture decks and scripts (`tests/sim/fixtures/`), so CI runs
  full 4-player games even without `FORGE_CARDSFOLDER`. They cover mana sources, ETB-tapped replacements, triggers,
  counters, prompts, combat and tokens.
- **Tier B (curated real-card pods):** decks under `tests/sim/decks/`, using real Forge scripts from `--cards` or
  `FORGE_CARDSFOLDER`; they skip when the cardsfolder is absent and fail under `VERIFY_STRICT=1`.

Personal multi-deck sweeps are not part of repeatable testing; ad-hoc runs can point `--decks` / `--decks-dir` at
custom decks.

## Policies and invariants

Policies are `normal`, `random` (seeded shuffle over legal plays) and `adversarial` (unusual but legal choices, e.g.
min/max prompt answers, declined optional costs, split attacks and random blocks). Always-on invariants check action
budgets, card conservation/pointer integrity, `CardRulesState` lifecycle hygiene, and reconnect snapshot parity with
hidden-zone privacy. `--probe-undo` runs undo/redo round-trips on resolves, mana taps and combat-damage steps;
completed actions are strict, a resolve paused on a prompt is a soft warning. See [sim-telemetry.md](sim-telemetry.md)
for the fields, flags, XFAIL list and repro command.
