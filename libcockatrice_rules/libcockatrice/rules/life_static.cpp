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
    out.present = out.stopsGain || out.stopsLoss;
    if (!out.present) {
        return out;
    }
    static const QSet<QString> plain = {"Mode", "Description", "Secondary", "ValidPlayer"};
    for (const auto &[key, value] : ability.params) {
        Q_UNUSED(value);
        if (!plain.contains(key)) {
            out.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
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
