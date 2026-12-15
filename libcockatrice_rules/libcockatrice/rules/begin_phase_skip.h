#ifndef BEGIN_PHASE_SKIP_H
#define BEGIN_PHASE_SKIP_H

#include "card_script.h"
#include "script_support.h"

#include <QSet>
#include <QString>

namespace rules
{

/// BEGINPHASE-SKIP: a permanent's `R:Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Phase$ Draw |
/// Skip$ True` line ("Skip your draw step"). The server skips that step of its controller's turn when it would begin.
/// Only the draw step and "You" are read; any other phase, player filter, or extra key is not (supported stays false).
struct BeginPhaseSkip
{
    /// Server phase number of the step skipped (0 untap, 1 upkeep, 2 draw, ...); -1 when not supported.
    int phase = -1;
    bool supported = false;

    static BeginPhaseSkip parse(const ScriptAbility &line)
    {
        BeginPhaseSkip out;
        if (!line.isValid() || line.kind != QLatin1String("Event") || line.api != QLatin1String("BeginPhase")) {
            return out;
        }
        static const QSet<QString> lineKeys = {"Event", "ActiveZones", "ValidPlayer", "Phase", "Skip"};
        for (const auto &[key, value] : line.params) {
            Q_UNUSED(value);
            if (!lineKeys.contains(key) && !isIgnoredParam(key)) {
                return out;
            }
        }
        if (line.param(QStringLiteral("ActiveZones")).trimmed() != QLatin1String("Battlefield") ||
            line.param(QStringLiteral("ValidPlayer")).trimmed() != QLatin1String("You") ||
            line.param(QStringLiteral("Skip")).trimmed() != QLatin1String("True") ||
            line.param(QStringLiteral("Phase")).trimmed() != QLatin1String("Draw")) {
            return out;
        }
        out.phase = 2;
        out.supported = true;
        return out;
    }
};

} // namespace rules

#endif // BEGIN_PHASE_SKIP_H
