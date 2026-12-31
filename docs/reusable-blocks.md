# Building blocks

How to build reusable pieces in the rules engine. `AGENTS.md` has the short version. This file has the reasons and
the details.

## Why

The same game event was often handled to a different standard depending on which file handled it. "Can't
sacrifice" was checked in five places but in neither cost payer. Battlefield scans used 11 different guard sets.
Damage went through six separate paths. The bugs came from copies that drifted apart, not from file size. Splitting
files, or sharing code because it looks alike, does not fix that. Giving each event one owner does.

## 1. What a block is

A block is **one game event plus the guarantees it enforces**: sacrificing, discarding, dealing damage, leaving the
battlefield, making tokens, paying life.

It owns everything that must hold every time that event happens:

- **Rules checks:** can't-sacrifice, phasing, conceded players, prevention, redirects, replacements.
- **Undo:** if it changes the board, it records the undo steps for that change (principle 5).
- **Refusals:** if it refuses, it records the gap and returns the message for that refusal. The message tells the
  player what to do by hand. Each kind of refusal has one message, wherever it is raised.
- **Uncertainty:** if it can't tell, it refuses or leaves the step manual (principle 4). It never guesses.

A function that only removes duplicate lines is a **helper**, not a block. Helpers are fine, but they follow the
looser rule in section 3.

## 2. Finding one

Blocks live in predictable places. Look there before you write:

| Kind | Where |
|---|---|
| Event planners | `libcockatrice_network/.../server/remote/game/effects/<event>_planner.h` |
| Event and static checks | `server_<concern>.h` next to `server_game.cpp` (`server_cant_actions.h`, `server_life_statics.h`, ...) |
| Small effect helpers | `effect_support_<subsystem>.h` (one per `effect_support_*.cpp`; `effect_support.h` includes them all), `effect_handler.h` |
| Reading and classifying scripts | `libcockatrice_rules/libcockatrice/rules/` |

Then grep by **operation**, not by text: what the code does to the game (`sacrifice`, `discard`, `moveVerdict`,
`recordGap`), not how a line looks. Copies of the same step rarely look alike. If a block exists, call it. Don't
write a local lambda that does the same thing slightly differently.

A new block goes in one of those places, named after its event. A block nobody can find gets copied.

## 3. When to make one

- **Rules checks: one copy, ever.** A check that belongs to an event lives in that event's block, never at a call
  site. A second copy is already a bug, because that is where drift starts. If the block doesn't exist yet, the
  check is the reason to create it.
- **Mechanical helpers: the third copy is a block.** Parameter reading, random picks, zone-word mapping and the like
  can repeat twice. Before writing a third, stop and land the helper first, as its own slice. If that is outside
  the slice's scope, use the nearest existing helper and note the follow-up in the PR body.

### Real differences versus drift

Before merging copies, compare them and say how they differ. Then ask: **does any card actually reach the
difference?**

- If none does, the difference is drift. The block takes the correct behaviour, and the difference is deleted.
- If a card does, the difference is real (for example, combat damage versus effect damage). It becomes a **named
  parameter** of the block, never a second copy.

## 4. Designing a block

- **Survey the callers first.** List every path that handles the event:
  - the resolver and effect handlers;
  - combat;
  - mana and cost payment;
  - unless-costs;
  - entering the battlefield;
  - state-based actions.

  Design for the callers that list finds, not for callers you imagine.
- **Arguments:** take plain arguments (library, players, card, event) and add an `EffectPlanContext` overload. That
  way combat, mana and enter code can call it too, not just effect handlers. If a caller works in batches, such as
  combat damage, take a batch.
- **Layer:** reading and classifying scripts goes in `libcockatrice_rules`, which has no server dependencies. Board
  actions go in the server game layer (section 2).

## 5. Keeping callers on the block

A block that is easy to go around will be gone around by the next agent that doesn't find it.

- When a block takes over an operation, make the raw form hard to reach: move it into the block's `.cpp`, a
  `detail` namespace or a private member, so a new direct call stands out in review.
- In review, treat a direct call to the raw operation, or a new check at a call site for an event that has a block,
  as a defect.

## 6. Slicing

- **A block slice doesn't change behaviour.** It adds the block with its own unit tests and converts one call site
  as proof. Existing tests stay unchanged and pass, along with `effect_handler_test`, `guarded_effect_test`,
  `resolve_pause_test` and `undo_fidelity_test`.
- **A migration slice converts the remaining call sites**, one file at a time, also without behaviour change.
- **Track the migration to the end.** The block slice's PR body lists every call site it didn't convert, as a
  checklist in a follow-up issue. A block with old copies left beside it is worse than the copies alone, because
  the code looks unified when it isn't. The block is finished when that list is empty and the raw form is
  unreachable (section 5).
- **A behaviour change gets its own slice**, with a failing test written first. Never put one inside a block,
  migration or move slice. A move slice relocates code between files without changing it.
- **When a bug and a block share code**, the small bug fix lands first, with its test. The block slice then rebases
  onto it.
- **Delete a dead branch in its own slice.** First make the branch refuse and run the whole suite, then delete it.
- **Ordering:** a slice that needs another slice's block says so in its PR body (`Depends on: #N`). Two slices that
  edit the same function are put in order, not run in parallel.

## 7. Writing a survey or design note

Surveys come before blocks: they find the copies and their differences.

- Label every claim:
  - **Counted:** a grep at a named ref.
  - **Read:** you read those lines.
  - **Estimate:** anything else.
- Give call sites as `file:line` at a named ref.
- Say whether the copies differ, and how. "Drift" means the copies do different things. Say whether any card
  actually reaches the difference (section 3).
- A suspected bug stays suspected until a test confirms it.
- End with a "Looked at and not a finding" section and a "Not examined" section.
