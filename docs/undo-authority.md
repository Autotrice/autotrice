# Undo authority: the state delta wins

A resolve is undone from the `GameStateDelta` recorded around it. That delta is diffed from two
`GameStateSnapshot`s and put back by `GameStateDelta::reconcile` (`undoentries::reconcileRecord`).

## Rules

1. **Delta wins.** Where a hand-written undo step and the delta disagree, the delta is right.
2. **Missing state goes into `GameStateSnapshot`.** If undo leaves something behind, capture and apply it there
   (and list the field in `game_state_fields_guard.h`). Do not write a handler `undo()` for it.
3. **Refusals come from reconcile (the goal, not yet true).** When later play has moved what the resolve touched,
   reconcile should refuse the undo and change nothing. Today it skips such a card and succeeds, so a handler that
   must refuse still needs its `checkUndo()`.
4. **Journals are not game state.** An undo step that writes the journal or the gap log keeps that write as a note
   made when the record is undone, not as state work.
5. **Never re-record an expected output to match the engine.** A scenario or test that undo now fails is a gap in the
   snapshot.

`EffectHandler::checkUndo()` and `undo()` are being removed (#4657). `undo_authority_guard_test` counts the remaining
overrides; its limit only goes down.
