/** @file sim_scenario_emit.h
 *  @brief Telemetry, the probe's issue ledger, and writing and shrinking scenario_runner repros.
 *  @ingroup Tests
 */

#ifndef SIM_SCENARIO_EMIT_H
#define SIM_SCENARIO_EMIT_H

#include "sim_env.h"

namespace sim
{

/// One game's telemetry as JSON (fields are described in docs/sim-telemetry.md).
QJsonObject telemetryOf(const Options &opt, const Result &r, const QString &tier);

void emitTelemetry(const Options &opt, const Result &r, const QString &tier);

// ----- issue ledger and scenario emitter (--ledger, --emit-scenario)
// --------------------------------------------------

struct Issue
{
    QString id;     ///< short hash of the signature
    QString cls;    ///< outcome class
    QString api;    ///< Forge API of the ability involved (best effort)
    QString detail; ///< normalized detail
};

/// Strips what differs between cards and runs: the card's name, "Name#id", digits and extra blanks.
QString normalizeDetail(const QString &detail, const QString &card);

/// The API of the ability the finding is about: a granted ability's key names it, else the script's first ability line.
QString apiOf(const Options &opt, const Result &r);

Issue issueOf(const Options &opt, const Result &r);

/// Line-shape keys of the cards named in CARD_SHAPES_TSV rows (samples column), at most 8.
QJsonArray shapesOf(const QString &card);

QString slug(const QString &s);

// ----- shrinking an emitted scenario
// ------------------------------------------------------------------------------------

/// Plays @p scenario through scenario_runner (which reports XFAIL with the failing step's error). Returns the failure
/// key
/// ("(verb): normalized error", without the step number) or "" when it passes or cannot be run.
QString failureKey(const QJsonObject &scenario, const QString &card);

/// True when the first failure @p key of a scenario ("(verb): normalized error") is the finding it was written for
/// (class
/// @p cls, normalized detail @p detail) and not a mistake of the scenario itself: a step the runner cannot play ("no
/// card X in stack", "no offered trigger", an undo with nothing to undo) or a failure of another kind. An empty @p cls
/// skips the check.
bool failureFitsFinding(const QString &key, const QString &cls, const QString &detail);

/// Verbs that resolve, activate or attack: what an undo takes back and a resolve_offer answers.
bool stepMakesState(const QString &verb);

QJsonObject sizesOf(const QJsonObject &o);

/// Removes, one at a time, setup entries (opponent first, then your own, from the end of each zone), steps and unused
/// card names, keeping a removal only when the scenario still fails with the same key. At most @p cap scenario_runner
/// runs. Returns false when the unshrunk scenario does not reproduce, or (with @p cls) its first failure is not the
/// finding
/// @p cls / @p detail (nothing changed then); @p firstFailure gets that failure.
bool shrinkScenario(QJsonObject &o,
                    const QString &card,
                    int cap,
                    int *attempts,
                    const QString &cls = {},
                    const QString &detail = {},
                    QString *firstFailure = nullptr);

/// Writes the scenario for @p is into @p dir unless a file for the signature exists. Returns its path, or "" with @p
/// why.
QString emitScenario(const Options &opt,
                     const Result &r,
                     const QString &policy,
                     const Issue &is,
                     const QString &dir,
                     QString *why);

/// The repository root, taken from the ledger path (<repo>/tests/sim/issues.jsonl); scenario paths are stored relative
/// to it.
QString repoRelative(const QString &path);

/// Merges one probe into the ledger (JSON lines, one entry per signature id).
void updateLedger(const Options &opt, const Issue &is, const QString &policy, const QString &scenarioPath);

/// One probe as a JSON line: card, policy, seed, outcome, detail and the commands sent (and, with the ledger,
/// the signature id and scenario file).
void emitProbe(const Options &opt, const Result &r, const QString &policy, const QJsonObject &extra = {});

} // namespace sim

#endif
