#include "life_static.h"

#include "script_support.h"

#include <QSet>

namespace rules
{

LifeStatic LifeStatic::parse(const ScriptAbility &ability)
{
    LifeStatic out;
    const bool both = ability.api == QLatin1String("CantChangeLife");
    out.stopsGain = both || ability.api == QLatin1String("CantGainLife");
    out.stopsLoss = both || ability.api == QLatin1String("CantLoseLife");
    out.stopsPay = ability.api == QLatin1String("CantPayLife");
    out.present = out.stopsGain || out.stopsLoss || out.stopsPay;
    if (!out.present) {
        return out;
    }
    static const QSet<QString> plain = {"Mode", "Description", "Secondary", "ValidPlayer"};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        // CantPayLife reads the cause and whether it is a cost; the checks below judge those values.
        if (!plain.contains(key) &&
            !(out.stopsPay && (key == QLatin1String("ValidCause") || key == QLatin1String("ForCost")))) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
        }
    }
    if (out.stopsPay) {
        // CANT-PAY-LIFE: the server refuses the life payments it prices (costs). It reads Spell/Activated causes
        // with ForCost$ True only; anything else wants a reader at a site that does not exist yet.
        static const QSet<QString> causes = {"Spell", "Activated", "Activated.!ManaAbility"};
        const QString cause = ability.param(QStringLiteral("ValidCause")).trimmed();
        QStringList unknown;
        bool knownCause = false;
        for (const QString &part : cause.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            if (causes.contains(part.trimmed())) {
                knownCause = true;
            } else {
                unknown.append(part.trimmed());
            }
        }
        if (cause.isEmpty() || !knownCause) {
            out.reasons.append(QStringLiteral("cause:") + (cause.isEmpty() ? QStringLiteral("any") : cause));
        } else {
            for (const QString &part : unknown) {
                out.reasons.append(QStringLiteral("cause:") + part);
            }
        }
        const QString forCost = ability.param(QStringLiteral("ForCost")).trimmed();
        if (forCost != QLatin1String("True")) {
            out.reasons.append(QStringLiteral("param:ForCost$ ") +
                               (forCost.isEmpty() ? QStringLiteral("none") : forCost));
        }
    }
    const QString who = ability.param(QStringLiteral("ValidPlayer"), QStringLiteral("Player")).trimmed();
    if (who == QLatin1String("You")) {
        out.players = You;
    } else if (who == QLatin1String("Opponent") || who == QLatin1String("Player.Opponent")) {
        out.players = Opponents;
    } else if (who == QLatin1String("Player")) {
        out.players = Everyone;
    } else {
        out.reasons.append(QStringLiteral("player:") + who);
    }
    return out;
}

} // namespace rules
