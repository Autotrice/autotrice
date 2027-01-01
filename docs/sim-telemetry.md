# sim_runner telemetry and Suite 3 flags

`tests/sim/sim_runner.cpp` prints one line per game, `[  TELEMETRY ] {json}`, and appends the same JSON line to the file
given by `--telemetry <file>`. Fields:

| Field | Meaning |
|---|---|
| `tier` | `A` (synthetic pod), `B` (real Forge decks) or `single` (a `--decks` run) |
| `seed`, `turns_requested`, `policy`, `probe_undo`, `invariants` | the run's inputs (also in the failure bundle's repro line) |
| `result`, `error` | `pass` or `fail`; the first failing invariant, with its diff |
| `turns_played`, `spells_cast`, `attacks` | game length and activity (`turns_played` counts every seat's turn) |
| `wall_ms` | wall-clock time of the game |
| `invariant_checks`, `parity_checks` | how often Invariants 2+3 and the reconnect-parity check 4 ran |
| `mana.taps` | `Command_TapForMana` sent for automated payments |
| `mana.produced` | mana the taps added to pools (pool total after minus before) |
| `mana.spent` | mana `Command_PayCost` took from pools |
| `mana.floating_lost` | mana the server emptied from a pool when the step changed. `0` means none was floating (or the server does not drain it) |
| `mana.tap_refused`, `mana.pay_refused` | automated taps or payments the server refused (a not-paid answer counts) |
| `mana.refusals` | one `MANA_REFUSED` / `PAY_NOT_PAID` / `PAY_REFUSED` line per refusal |
| `probe.resolve`, `probe.combat_damage`, `probe.mana` | undo/redo probes run |
| `probe.attack` | attacks made by `--probe-card` to test the card's own attack trigger |
| `probe.undo_refused` | probes where the server refused the undo (and the state was verified unchanged) |
| `probe.rewind_votes` | undos that opened a rewind vote, which the probe approved as the other seats |
| `probe.prompt_undo_warnings` | resolves that paused on a prompt whose undo or redo did not restore the state: gaps, not failures |
| `probe.xfails` | known server bugs the probe hit, with a note; not failures |
| `adversarial_responses` | instants cast by the adversarial policy out of turn or in response |

## Flags

- `--probe-undo [--probe-rate N]`: at N percent (default 25) of resolves, mana taps and combat-damage steps, capture the
  full state (every card of every zone as `ServerInfo_Card`, counters, mana pool, and the omniscient snapshot without its
  player list), undo, assert the state equals the one before the action, then redo and assert it equals the state before
  the undo. Strict for completed resolves, combat damage and `Command_UndoMana`; a resolve that paused on a prompt is a
  soft warning. Library order is compared only when the resolve did not use the rng. Trigger offers are compared by
  source, not id. A mismatch fails with invariant `5 undo probe`, the action and the diff in `violation.txt` and
  `last30.txt`.
- `--policy=adversarial`: legal but unusual choices: random targets (self included), prompt answers at the min or max,
  declined UNLESS_PAY, lopsided DIVIDE, shuffled orders, X at 0 or the maximum, instants held back and cast in response to
  every spell and at every step change, partial and split attacks, random blocks.
- `--invariants=every|turn|end` (default `turn`): `every` checks after each command (reconnect parity once per phase),
  `turn` after each turn, `end` once at the end of the game. Failures found by `turn` or `end` still have the full
  command log. Seed 1, Tier A, in parallel with other games: `every` 48.6 s, `turn` about 26 s, `end` 15.9 s.
- `SIM_SUITE3=1` enables the `Suite3*` gtest cases (probe on Tier A and B, adversarial on Tier A). CI's sim gate and
  `tools/claude/full_suite.py` set it and require the two Tier A ones with the plain Tier A games (`GATE_TESTS` in
  `.ci/server_test_shards.py`).

## Known server bugs the probe reports (XFAIL)

The list is `Sim::knownXfails()` in `sim_probes.cpp`. Each entry matches only the exact shape of its bug (trigger-offer
ids only, or the pt field only), so any other mismatch still fails.

- `refused-undo-combat-pt`: a refused undo after combat damage changes a creature's pt (3/1 becomes 1/1). Seed 5
  normal, seed 8 adversarial.

Repro: `sim_runner --decks tests/sim/decks/*.cod --cards $FORGE_CARDSFOLDER --seed N --turns 8 --policy P --probe-undo
--probe-rate 100` (4 players).
