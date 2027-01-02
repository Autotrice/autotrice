// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_MANA_SPEC_H
#define COCKATRICE_RULES_EFFECTS_MANA_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the mana/cost-static keys read by `mana_handler.cpp` and `server_mana.cpp`.
struct ManaSpec
{
    bool hasAddsKeywords = false;
    QString addsKeywordsRaw;
    QString addsKeywordsUntil;
    QString addsKeywordsValid;
    QString amountRaw;
    bool hasDefined = false;
    QString definedRaw;
    QString defined;
    bool drainMana = false;
    bool manaAbility = false;
    QString produced;
    bool hasRestrictValid = false;
    QString restrictValid;
    QString type;
    QString xColorRaw;
    bool hasAddAbility = false;
    bool hasAddTriggersFrom = false;
    QString affectedRaw;
    QString announce;
    QString costRaw;
    QString cost;
    QString costDesc;
    bool hasEffectZone = false;
    QString effectZoneRaw;
    QString effectZone;
    QString execute;
    bool invertValidSource = false;
    QString manaRestriction;
    bool numDmgOk = false;
    int numDmg = 0;
    bool powerUp = false;
    bool hasReduceCost = false;
    bool hasSetType = false;
    bool staticTrue = false;
    QString validCard;
    bool hasValidPlayer = false;
    QString validSA;
    QString validSourceRaw;
    bool hasValidTgts = false;

    [[nodiscard]] QString amountRawOr(const QString &fallback) const
    {
        return amountRaw.isEmpty() ? fallback : amountRaw;
    }

    [[nodiscard]] QString definedOr(const QString &fallback) const
    {
        return hasDefined ? defined : fallback;
    }

    [[nodiscard]] static bool hasNamed(const ScriptAbility &ability, const QString &key)
    {
        return ability.has(key);
    }

    [[nodiscard]] static QString named(const ScriptAbility &ability, const QString &key, const QString &fallback = {})
    {
        return ability.param(key, fallback);
    }

    static ManaSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        ManaSpec spec;
        spec.hasAddsKeywords = ability.has(QStringLiteral("AddsKeywords"));
        spec.addsKeywordsRaw = ability.param(QStringLiteral("AddsKeywords"));
        spec.addsKeywordsUntil = ability.param(QStringLiteral("AddsKeywordsUntil")).trimmed();
        spec.addsKeywordsValid = ability.param(QStringLiteral("AddsKeywordsValid")).trimmed();
        spec.amountRaw = ability.param(QStringLiteral("Amount"));
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.definedRaw = ability.param(QStringLiteral("Defined"));
        spec.defined = spec.definedRaw.trimmed();
        spec.drainMana = saysTrue(ability.param(QStringLiteral("DrainMana")));
        spec.manaAbility = saysTrue(ability.param(QStringLiteral("ManaAbility")));
        spec.produced = ability.param(QStringLiteral("Produced")).trimmed();
        spec.hasRestrictValid = ability.has(QStringLiteral("RestrictValid"));
        spec.restrictValid = ability.param(QStringLiteral("RestrictValid")).trimmed();
        spec.type = ability.param(QStringLiteral("Type")).trimmed();
        spec.xColorRaw = ability.param(QStringLiteral("XColor"));
        spec.hasAddAbility = ability.has(QStringLiteral("AddAbility"));
        spec.hasAddTriggersFrom = ability.has(QStringLiteral("AddTriggersFrom"));
        spec.affectedRaw = ability.param(QStringLiteral("Affected"));
        spec.announce = ability.param(QStringLiteral("Announce")).trimmed();
        spec.costRaw = ability.param(QStringLiteral("Cost"));
        spec.cost = spec.costRaw.trimmed();
        spec.costDesc = ability.param(QStringLiteral("CostDesc")).trimmed();
        spec.hasEffectZone = ability.has(QStringLiteral("EffectZone"));
        spec.effectZoneRaw = ability.param(QStringLiteral("EffectZone"));
        spec.effectZone = spec.effectZoneRaw.trimmed();
        spec.execute = ability.param(QStringLiteral("Execute")).trimmed();
        spec.invertValidSource = saysTrue(ability.param(QStringLiteral("InvertValidSource")));
        spec.manaRestriction = ability.param(QStringLiteral("ManaRestriction")).trimmed();
        spec.numDmg = ability.param(QStringLiteral("NumDmg")).trimmed().toInt(&spec.numDmgOk);
        spec.powerUp =
            ability.param(QStringLiteral("PowerUp")).trimmed().compare(QLatin1String("True"), Qt::CaseInsensitive) == 0;
        spec.hasReduceCost = ability.has(QStringLiteral("ReduceCost"));
        spec.hasSetType = ability.has(QStringLiteral("SetType"));
        spec.staticTrue = saysTrue(ability.param(QStringLiteral("Static")));
        spec.validCard = ability.param(QStringLiteral("ValidCard")).trimmed();
        spec.hasValidPlayer = ability.has(QStringLiteral("ValidPlayer"));
        spec.validSA = ability.param(QStringLiteral("ValidSA")).trimmed();
        spec.validSourceRaw = ability.param(QStringLiteral("ValidSource"));
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        return spec;
    }

    static std::shared_ptr<const ManaSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<ManaSpec>(ability, &ManaSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_MANA_SPEC_H
