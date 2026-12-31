# Scenario files

`scenario_runner` plays every `*.json` here (and under `matrix/`) in-process: a real `Server_Game`, two quiet players,
fixed RNG, real Forge scripts from `FORGE_CARDSFOLDER`, commands through `Server_Player::processGameCommand`. A file holds
one scenario object or an array of them. Run `verify.sh server <worktree>` (build and run) or `verify.sh scenarios
<worktree>` (run only). Under bare ctest the cases skip without `FORGE_CARDSFOLDER`; `VERIFY_STRICT=1` makes that a failure.
`ScenarioFiles.AllRegistered` always runs, and fails when no scenario file is found, a file can't be read, a scenario has no
name or a name twice, or `FORGE_CARDSFOLDER` names a folder that isn't there.

CI has no card scripts, so it skips every scenario, the `xfail` ones included: a fix for one of them gets no signal
there. Running them is manual. Whoever changes rules code for a card or issue that has a scenario runs
`verify.sh scenarios <worktree>` with `FORGE_CARDSFOLDER` set before merging, and removes `xfail` from each scenario
that now passes (such a run fails until it is removed). Run the whole folder the same way after a probe sweep.

Setup may shortcut, steps may not: a step must be a command the client really sends for that gesture.

```
name, origin, automate (default true)
xfail          optional: a reason. The scenario is expected to fail; it is reported XFAIL. If it passes, the run fails
               ("remove xfail"). Use it for a scenario that waits on an unmerged PR.
cards          names, or {"name":..,"file":"v/valakut_awakening_valakut_stoneforge.txt"} when the script path differs
tokens         token script names (tokenscripts/<name>.txt)
setup          active "A"|"B", phase (untap upkeep draw main1 begin_combat declare_attackers declare_blockers
               combat_damage end_combat main2 end), and per player "A"/"B": hand, battlefield, graveyard, exile, stack
               (names, or {"name":..,"tapped":true}), library_top (first = top). "Name#2" is the second copy.
steps[]        by ("A"), do, ui (documentation of the client gesture), expect
  do           set_attr {card, attr: tapped|active_face|annotation, value}   move {card, from, to, face?, face_down?}
               declare_attacker {card, defender:{player}}   confirm_combat   activate {card, index}   tap_for_mana {card, index, choice[]}
               resolve {card}   resolve_offer {source}   answer_prompt {pick:[names] | options:[ints], cancel?}
  expect       zones {"A.hand":[names]} (exact multiset; "A.library_top" is a prefix), cards [{name, owner?, zone?,
               tapped?, face?, zone_is?, counters?}], offers [{owner, source}] (exact), prompt {kind, min, max},
               life {"A":39}, refused "substring" (the command must be refused with that reason)
```

`xfail_baseline.txt` caps how many `xfail` scenarios `found/` may hold in each category (`support-mismatch`,
`undo-mismatch`, `invariant`, `other`); `xfail_ratchet_test` fails above it, with no card scripts needed. Lower the
number when you fix one. `invariant` and `undo-mismatch` may never go up.

4-player Commander scenarios live in `commander4p/` (see [docs/sim-runner.md](../../docs/sim-runner.md)). Extra keys: `players` (2 default; 4 seats A-D),
`commander` (true turns on commander rules: command zone, tax and commander-damage counters; life is 40 either way), setup
`command` (cards put in the command zone, which designates them commanders). Extra verbs: `next_turn`, `set_phase {phase}`,
`next_phase`, `concede`, `pay_cost {card, from?, preview?, sources:[{card,index,choice[]}]}`, `declare_blocker {card, attacker,
attacker_owner}`, `confirm_blockers`, `deal_combat_damage`, `undo {what: resolve|mana}`, `assert_reconnect_parity` (every seat's
snapshot reproducible, no seat sees another's hand or library names). Extra expects: `tax {"A:Name":n}`, `commander_damage
{"victim:owner:Name":n}`, `conceded {"B":true}`, `active "C"`, `phase`, `offer_order ["A","B",..]` (stack order of offered triggers).

Matrix files (`matrix/`) list every path that changes one piece of state. `matrix/taps.json` rows: by hand, by attacking,
for mana. Still missing (a new way to tap a permanent needs a new row): a T-cost ability, a Tap effect, tap-all.

Found scenarios (`found/`): written by `sim_runner --probe-card <name> [--probe-lore N] --ledger tests/sim/issues.jsonl
--emit-scenario tests/scenarios/found` (`--shapes <CARD_SHAPES_TSV>` fills the ledger's shape keys). One file per issue
signature (`<card>-<class>-<id>.json`), `xfail` starts with the signature id and says what failed, so a fix turns it into "remove xfail". Ledger entries
(id, class, api, normalized detail, count, first_seen, last_seen, shapes, up to 5 cards, repro, scenario) merge by id.
`scenario_runner` collects every `*.json` below its folder, so `found/` needs no registration. Setup entries may carry
`"ready": true` (battlefield: not summoning sick). Verbs added for the emitter: `create_arrow {card, from?, target:{player,
card?, zone?}}`, `set_counter {card, counter, value}`, `snapshot {name}`; `activate` takes `key` (granted ability; `{id:Name#2}`
stands for that card's id), `pay_cost`, `x`; `pay_cost` takes `payment {w,u,b,r,g,c}` and `x`. Expectations added: `accepted`
(not refused, no RESOLVE_REFUSED notice), `invariants` (sim_runner's invariants 2 and 3, shared in `tests/sim/game_invariants.h`),
`matches_snapshot "<name>"` (the board equals the earlier snapshot: undo restores state). Invariant 4 is `assert_reconnect_parity`.

Emitted scenarios are shrunk (`sim_runner --no-shrink` turns it off): setup entries, steps and unused `cards` are removed one at a
time, by spawning `scenario_runner` (`--scenario-runner <exe>`, default `../scenarios/scenario_runner.exe` beside sim_runner), and a
removal stays only if the failing verb and the normalized error are unchanged (at most 200 runs). `shrunk_from` holds the counts before.
Steps with an `expect`, `snapshot` and `assert_reconnect_parity` are never removed.

An `activate` with `pay_cost` first checks the server's payment: if the ability's notice says "cost not paid" (pool short, choice needed), the step fails
with `payment failed: ...` before any other expectation, so a shrinker cannot drop the mana sources. `tap_for_mana` with a bare card name
(no `#k`) taps an untapped copy when the first match is tapped.

Setup features (scenarios `setup-*.json`): a battlefield (or any zone) entry may carry `"damage": n` (damage marked),
`"attach_to": "Name"` with optional `"attach_owner": "B"` (an Aura, Umbra or Equipment attached through the server's own
Command_AttachCard once everything is placed), and `"owner": "C"` (the card is C's, placed in this seat's zone with the "Owner: C" annotation
the server uses for a change of control). A seat may set `"poison": n` and `"life": n`. `players` 3 or 4 seats several actors (`by`).
Expectations added: `poison {"B":3}`; in `cards[]` `damage`, `pt` ("2/2"), `annotation` (substring), `attached_to` (host name; "" for none)
and `controller` (the seat whose zone holds the card; same as `owner`, which it overrides).
`deal_combat_damage` takes `preview: true` (the server's damage plan, nothing changes) and `assignments` (the client's edited plan: `[{source, source_owner?,
target_player, target?, target_owner?, amount, poison?, trample_over?, lifelink?, deathtouch?}]`). `expect.plan {can_deal, poison_delta {"B":3}, life_delta,
assignments [{source, target?, amount, poison?, trample_over?}]}` checks the plan of the step's preview. A COMBAT_REFUSED notice now counts as a refusal reason.

`expect.mana_pool` `{"A": {"r": 2, "g": 0}}` checks a seat's floating mana by colour (w u b r g c) from the pool counters; colours not listed are not
checked, so list `"r": 0` to assert the mana is gone.

Verbs and keys added for the still-manual probe (2026-12-28):
- `from` on `activate` and `set_counter`: the zone the card is in (`hand graveyard exile library command stack battlefield`, default battlefield); it is also the command's zone. The server decides whether it acts there (hand: cycle/channel-style, grave: unearth); a refusal is the server's answer, not a runner limit.
- `move` takes `intent`: `cast | plot | foretell | companion | none` (Command_MoveCard.intent; foretell needs `face_down: true`).
- `pay_cost` takes `alt_cost`, `force`, `cast_option` ("normal", "alt:0", "granted-alt:0", "kw:Flashback:0", "perm:...", "cleave"), `zone` + `active_face` (price a card still in another zone, with `preview`), `life`, `restriction_refusals`. Convoke/tap-creature payment: a `sources` entry with `index: -2` (the server's kConvokeAbilityIndex) names the creature in `card` (a worker's workaround, not proven here).
- `pay_cost` is strict when `sources[]` is given (or `strict: true`) and the step is not a preview: if the server answers `paid: false` (INSUFFICIENT, NEEDS_CHOICE, UNSUPPORTED) the step fails with the status, reasons and issues. `strict: false` turns it off. `expect.paid: true|false` asserts the answer instead.
- `declare_attacker` and `declare_blocker` take `force` ("Declare anyway"). `expect.combat_issues: ["substr", ...]` checks the advisory issues of the newest Event_CombatChanged (each substring must appear in some issue; `[]` means no issue at all).
- Pregame: scenario key `pregame: true` skips the automatic Command_KeepHand. Verbs `mulligan {number?}` and `keep_hand`.
- Not possible without server changes: fuse (no protocol field for casting both halves), omen/other alt faces beyond `active_face`.

Round 2 (2026-12-28):
- Library cards are sent by position (`move`, `activate`, `set_counter`, `query_targets`), as the server addresses hidden zones.
- Setup entry keys: `counters {"time": 3}` (any zone), `prepared: true`, `token: "c_a_treasure_sac"` (battlefield; also list it in `tokens`), `owner` now works in hand and stack too. Seat keys: `counters {"energy": 3}`, `mana_pool {"g": 2}`, `restricted_mana [{color, count, restriction, source?}]`.
- Verbs: `shuffle {start?, end?}`, `query_targets {card, from?}` (default hand), `unless {pay: true|false}` (by the payer), `activate {cast_prepared: true}`.
- Expects: `targets {status?, cards ["B:Name"], players ["A"]}` (status OK, NO_SCRIPT, NO_TARGETS, UNSUPPORTED), `gaps [{code?, card?, api?, site?, detail?}]` (substrings; `[]` = none), `counters {"A": {"energy": 3}}`, `restricted_mana {"A": [..]}` (exact), and in `cards[]` `face_down`, `keywords`, `lacks_keywords`, `types`, `colors` (exact), `pt` (any zone), `counters` by name.
- `set_counter` outside the battlefield is refused by the server (the zone has no coordinates); use setup `counters`.

## Round 3

- `activate` `unearth: true` (with `from: "graveyard"`).
- `answer_prompt` answers the sending seat's own pending prompt even after other commands (else the last prompt).
  Expect `prompt_shown {"B": {kind?, min?, max?, text?, options?}}`: B's copy of another seat's prompt.
- `move` `from_player` / `to_player`: whose zones the card leaves and enters. The server's permissions still apply:
  another seat's hand or graveyard is not writable.
- `tap_for_mana` `ability_key` (granted mana abilities); keys expand `{id:Name}` and `{pid:A}`.
- `assert_reconnect_parity` evaluates its `expect`.
- `random: [n, ...]` in `setup` or on a step: the next RNG draws take these values (clamped to the range asked).
- Expect `view {"A": {"B.exile": ["Swamp"]}}`: card names seat A is sent for a zone (`""` = hidden).
