#ifndef COCKATRICE_RULES_ATTACK_RESTRICT_H
#define COCKATRICE_RULES_ATTACK_RESTRICT_H

#include "card_script.h"
#include "script_support.h"

#include <QString>
#include <QStringList>

namespace rules
{

/// `Mode$ AttackRestrict | MaxAttackers$ N [| ValidDefender$ You|Card.Self]`: at most N creatures can attack each
/// combat (or attack the controller / this permanent). Pure parse; the server reports excess attackers as advisory
/// issues.
struct AttackRestrict
{
    enum Defender
    {
        AnyDefender,    ///< no ValidDefender$: every attacker counts
        Controller,     ///< `You`: attackers of the static's controller
        SourcePermanent ///< `Card.Self`: attackers of this planeswalker or battle
    };

    int max = 0;
    Defender defender = AnyDefender;
    QStringList reasons; ///< why the server can't use it (`param:IsPresent`, `MaxAttackers`, `ValidDefender:...`)

    [[nodiscard]] bool isSupported() const
    {
        return reasons.isEmpty();
    }

    static AttackRestrict parse(const ScriptAbility &ability)
    {
        AttackRestrict result;
        bool ok = false;
        result.max = ability.param(QStringLiteral("MaxAttackers")).trimmed().toInt(&ok);
        if (!ok || result.max < 0) {
            result.reasons.append(QStringLiteral("MaxAttackers"));
        }
        for (const auto &[key, value] : ability.params) {
            if (key == QLatin1String("Mode") || key == QLatin1String("MaxAttackers") ||
                key == QLatin1String("Secondary") || isIgnoredParam(key)) {
                continue;
            }
            if (key == QLatin1String("EffectZone")) {
                if (value.trimmed() != QLatin1String("Battlefield") && value.trimmed() != QLatin1String("Command")) {
                    result.reasons.append(QStringLiteral("zone:") + value.trimmed());
                }
            } else if (key == QLatin1String("ValidDefender")) {
                if (value.trimmed() == QLatin1String("You")) {
                    result.defender = Controller;
                } else if (value.trimmed() == QLatin1String("Card.Self")) {
                    result.defender = SourcePermanent;
                } else {
                    result.reasons.append(QStringLiteral("ValidDefender:") + value.trimmed());
                }
            } else {
                result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
            }
        }
        return result;
    }
};

} // namespace rules

#endif
