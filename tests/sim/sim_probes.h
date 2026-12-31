/** @file sim_probes.h
 *  @brief Which refusals a card probe expects, and which step of a repro a finding belongs to.
 *  @ingroup Tests
 */

#ifndef SIM_PROBES_H
#define SIM_PROBES_H

#include "sim_env.h"

namespace sim
{

/// Index in @p steps of the step that raised the finding described by @p detail.
int findingStepFor(const QList<QJsonObject> &steps, const QString &detail);

/// A refused undo of several records (to_record_id) may have rewound the records after the blocking one; a
/// single-record refusal must change nothing.
bool refusedUndoIsPartialRewind(int recordsUndone);

/// True when @p detail names a refusal the rules require, so the probe reached a limit of its own (it tried something a
/// player may not do) and the server is right: a cost nobody can pay, a forbidden timing, an activation condition that
/// is not met, an ability that works only from another zone, or an illegal or missing target. Matched on the server's
/// refusal text ("server: ..." or the pay/cast issue), never on a card name. "... by hand" refusals (the engine's own
/// gaps, such as "can only be activated by hand: its activation limit can't be counted") are not matched.
bool refusalIsByTheRules(const QString &detail, bool arrowFromServerList = false);

/// First command-log line of a probe that records a refusal the rules do not require, or empty when none does.
/// Skips three expected probe paths:
/// - a refused Command_UndoResolve (`-> code 11` with no `[refused: ...]`), which probeResolve() already judges
///   (unchanged state counts as probeUndoRefused; a multi-record partial rewind counts as probeUndoPartial; a
///   single-record state change raises a finding);
/// - an intermediate Command_PromptResponse (`-> code 11` with no `[refused: ...]`) when a contiguous subsequent
///   non-cancel Command_PromptResponse for the same `prompt_id` succeeds (`-> code 1`), as happens when
///   answerPrompts() probes candidates for an open prompt (e.g. PICK_TEXT filtered by nameFilter);
/// - the initial `Command_ResolveCard` refusal asking to "draw an arrow" when resolveStack() retries it with
///   "(arrow drawn)" (if the retry itself is refused, that later line is still reported).
QString firstProbeRefusal(const QStringList &commands, bool arrowFromServerList = false);

} // namespace sim

#endif
