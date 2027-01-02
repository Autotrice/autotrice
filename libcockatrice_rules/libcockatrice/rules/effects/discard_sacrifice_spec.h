// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_DISCARD_SACRIFICE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_DISCARD_SACRIFICE_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `Discard` / `Sacrifice` link read by `discard_sacrifice_arm.cpp`.
struct DiscardSacrificeSpec
{
    bool hasAmount = false;
    bool hasChangeNum = false;
    bool hasRevealNumber = false;

    bool hasDiscardValid = false;
    QString discardValid;
    bool hasSacValid = false;
    QString sacValid;
    bool hasValidCard = false;
    QString validCard;

    bool anyNumber = false;
    QString definedCards;
    bool destroy = false;
    bool exploit = false;
    bool optional = false;
    bool payerIsYou = false;
    bool random = false;
    bool rememberDiscarded = false;
    bool rememberDiscardingPlayers = false;
    bool rememberSacrificed = false;
    bool sacEachValid = false;
    bool strictAmount = false;
    QString unlessType;

    static DiscardSacrificeSpec parse(const ScriptAbility &ability)
    {
        DiscardSacrificeSpec spec;
        spec.hasAmount = ability.has(QStringLiteral("Amount"));
        spec.hasChangeNum = ability.has(QStringLiteral("ChangeNum"));
        spec.hasRevealNumber = ability.has(QStringLiteral("RevealNumber"));

        spec.hasDiscardValid = ability.has(QStringLiteral("DiscardValid"));
        spec.discardValid = ability.param(QStringLiteral("DiscardValid")).trimmed();
        spec.hasSacValid = ability.has(QStringLiteral("SacValid"));
        spec.sacValid = ability.param(QStringLiteral("SacValid")).trimmed();
        spec.hasValidCard = ability.has(QStringLiteral("ValidCard"));
        spec.validCard = ability.param(QStringLiteral("ValidCard")).trimmed();

        spec.anyNumber = ability.param(QStringLiteral("AnyNumber")).trimmed() == QLatin1String("True");
        spec.definedCards = ability.param(QStringLiteral("DefinedCards")).trimmed();
        spec.destroy = ability.param(QStringLiteral("Destroy")).trimmed() == QLatin1String("True");
        spec.exploit = ability.param(QStringLiteral("Exploit")).trimmed() == QLatin1String("True");
        spec.optional = ability.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True");
        spec.payerIsYou = ability.param(QStringLiteral("PayerIsYou")).trimmed() == QLatin1String("True");
        spec.random = ability.param(QStringLiteral("Random")).trimmed() == QLatin1String("True");
        spec.rememberDiscarded = ability.param(QStringLiteral("RememberDiscarded")).trimmed() == QLatin1String("True");
        spec.rememberDiscardingPlayers =
            ability.param(QStringLiteral("RememberDiscardingPlayers")).trimmed() == QLatin1String("True");
        spec.rememberSacrificed =
            ability.param(QStringLiteral("RememberSacrificed")).trimmed() == QLatin1String("True");
        spec.sacEachValid = ability.param(QStringLiteral("SacEachValid")).trimmed() == QLatin1String("True");
        spec.strictAmount = ability.param(QStringLiteral("StrictAmount")).trimmed() == QLatin1String("True");
        spec.unlessType = ability.param(QStringLiteral("UnlessType")).trimmed();
        return spec;
    }

    static std::shared_ptr<const DiscardSacrificeSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<DiscardSacrificeSpec>(ability, &DiscardSacrificeSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_DISCARD_SACRIFICE_SPEC_H
