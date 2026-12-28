// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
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
            const QString token = part.trimmed();
            if (causes.contains(token)) {
                knownCause = true;
                if (token == QLatin1String("Spell")) {
                    out.paySpell = true;
                } else if (token == QLatin1String("Activated")) {
                    out.payActivated = true;
                } else {
                    out.payActivatedNotMana = true;
                }
            } else {
                unknown.append(token);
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
        } else {
            out.payForCost = true;
        }
    }
    const QString who = ability.param(QStringLiteral("ValidPlayer"), QStringLiteral("Player")).trimmed();
    if (who == QLatin1String("You")) {
        out.players = You;
    } else if (who == QLatin1String("Opponent") || who == QLatin1String("Player.Opponent")) {
        out.players = Opponents;
    } else if (who == QLatin1String("Player")) {
        out.players = Everyone;
    } else if (who == QLatin1String("Player.EnchantedBy")) {
        // The player the source enchants: the server reads the source's enchanted player when the life changes.
        out.players = Everyone;
        out.enchantedBy = true;
    } else if (who == QLatin1String("Player.IsRemembered")) {
        out.players = Everyone;
        out.rememberedPlayer = true;
    } else {
        out.reasons.append(QStringLiteral("player:") + who);
    }
    return out;
}

bool LifeStatic::stopsPayment(LifePayment payment) const
{
    if (!stopsPay) {
        return false;
    }
    if (payment == LifePayment::Any) {
        return true; // a cause-less query keeps the old, cautious answer
    }
    if (!payForCost || payment == LifePayment::NotACost) {
        return false; // ForCost$ True names only spell and ability costs
    }
    switch (payment) {
        case LifePayment::Spell:
            return paySpell;
        case LifePayment::Activated:
            return payActivated || payActivatedNotMana;
        case LifePayment::ManaAbility:
            // A mana ability is an activated ability (CR 605.1a), but not one Activated.!ManaAbility names.
            return payActivated;
        default:
            return false;
    }
}

} // namespace rules
