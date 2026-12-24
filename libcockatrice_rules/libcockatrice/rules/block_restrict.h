// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_BLOCK_RESTRICT_H
#define COCKATRICE_RULES_BLOCK_RESTRICT_H

#include "card_script.h"
#include "script_support.h"

#include <QString>
#include <QStringList>

namespace rules
{

/// `Mode$ BlockRestrict | MaxBlockers$ N [| ValidDefender$ You|Opponent|Card.Self]`: no more than N creatures can block
/// each combat (or block the controller's / an opponent's / this permanent's attackers). Pure parse; the server
/// reports a combat with more blockers as an advisory issue.
struct BlockRestrict
{
    enum Defender
    {
        AnyDefender,    ///< no ValidDefender$: the cap is over all defending players
        Controller,     ///< `You`: the cap is on the controller's own blocks
        Opponent,       ///< `Opponent`: each opponent's blocks
        SourcePermanent ///< `Card.Self`: blocks of this planeswalker or battle
    };

    int max = 0;
    Defender defender = AnyDefender;
    QStringList reasons; ///< why the server can't use it (`param:ValidDefender`, `MaxBlockers`, `zone:...`)

    [[nodiscard]] bool isSupported() const
    {
        return reasons.isEmpty();
    }

    static BlockRestrict parse(const ScriptAbility &ability)
    {
        BlockRestrict result;
        bool ok = false;
        result.max = ability.param(QStringLiteral("MaxBlockers")).trimmed().toInt(&ok);
        if (!ok || result.max < 0) {
            result.reasons.append(QStringLiteral("MaxBlockers"));
        }
        for (const auto &[key, value] : ability.params) {
            if (key == QLatin1String("Mode") || key == QLatin1String("MaxBlockers") ||
                key == QLatin1String("Secondary") || isIgnoredParam(key)) {
                continue;
            }
            if (key == QLatin1String("ValidDefender")) {
                if (value.trimmed() == QLatin1String("You")) {
                    result.defender = Controller;
                } else if (value.trimmed() == QLatin1String("Opponent")) {
                    result.defender = Opponent;
                } else if (value.trimmed() == QLatin1String("Card.Self")) {
                    result.defender = SourcePermanent;
                } else {
                    result.reasons.append(QStringLiteral("ValidDefender:") + value.trimmed());
                }
            } else if (key != QLatin1String("EffectZone")) {
                result.reasons.append(attributedParamReason(ability.api, QStringLiteral("param:") + key));
            } else if (value.trimmed() != QLatin1String("Battlefield") && value.trimmed() != QLatin1String("Command")) {
                result.reasons.append(QStringLiteral("zone:") + value.trimmed());
            }
        }
        return result;
    }
};

} // namespace rules

#endif
