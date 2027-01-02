// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_PUMP_SPEC_H
#define COCKATRICE_RULES_EFFECTS_PUMP_SPEC_H

#include "../card_script.h"
#include "../player_spec.h"
#include "../rules_primitives.h"
#include "effect_spec_cache.h"

#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed form of a `Pump` / `PumpAll` link read by `pump_arm.cpp`.
struct PumpSpec
{
    QString numAtt;
    QString numDef;
    int attMultiple = 0; ///< 1 for Double, 2 for Triple
    int defMultiple = 0; ///< 1 for Double, 2 for Triple

    QString atEOT;
    int canBlockExtra = 0;
    bool canBlockAny = false;

    bool hasDefined = false;
    QString definedRaw;
    QString defined;
    PlayerSpec definedPlayer;

    bool hasDefinedKW = false;
    QString definedKWRaw;
    PlayerSpec definedKWPlayer;

    QString duration;
    bool perpetual = false;

    QString kwRaw;
    QStringList kwParts;
    QString kwChoice;
    bool exileOnLeave = false;
    QStringList pumpZones;
    bool rememberPumped = false;
    bool hasReplaceDyingDefined = false;
    bool hasSharedKeywordsZone = false;
    bool thisDefinedIsSelf = false;

    bool hasValidCard = false;
    QString validCard;
    QString validCardsRaw;

    static int statMultipleOf(const QString &word)
    {
        return word == QLatin1String("Double") ? 1 : (word == QLatin1String("Triple") ? 2 : 0);
    }

    static PumpSpec parse(const ScriptAbility &ability)
    {
        PumpSpec spec;
        spec.numAtt = ability.param(QStringLiteral("NumAtt"), QStringLiteral("0")).trimmed();
        spec.numDef = ability.param(QStringLiteral("NumDef"), QStringLiteral("0")).trimmed();
        spec.attMultiple = statMultipleOf(ability.param(QStringLiteral("NumAtt")).trimmed());
        spec.defMultiple = statMultipleOf(ability.param(QStringLiteral("NumDef")).trimmed());

        spec.atEOT = ability.param(QStringLiteral("AtEOT")).trimmed();
        spec.canBlockAny = ability.param(QStringLiteral("CanBlockAny")).trimmed() == QLatin1String("True");
        spec.canBlockExtra = qMax(0, ability.param(QStringLiteral("CanBlockAmount")).trimmed().toInt());

        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        if (spec.hasDefined) {
            spec.definedRaw = ability.param(QStringLiteral("Defined"));
            spec.defined = spec.definedRaw.trimmed();
            spec.definedPlayer = PlayerSpec::parse(spec.definedRaw);
        }
        spec.hasDefinedKW = ability.has(QStringLiteral("DefinedKW"));
        if (spec.hasDefinedKW) {
            spec.definedKWRaw = ability.param(QStringLiteral("DefinedKW"));
            spec.definedKWPlayer = PlayerSpec::parse(spec.definedKWRaw);
        }
        spec.duration = ability.param(QStringLiteral("Duration")).trimmed();
        spec.perpetual = spec.duration == QLatin1String("Perpetual");

        spec.kwRaw = ability.param(QStringLiteral("KW"));
        spec.kwParts = splitTrimmed(spec.kwRaw, QLatin1Char('&'));
        spec.kwChoice = ability.param(QStringLiteral("KWChoice")).trimmed();
        spec.exileOnLeave = ability.param(QStringLiteral("LeaveBattlefield")).trimmed() == QLatin1String("Exile");
        spec.pumpZones = splitTrimmed(ability.param(QStringLiteral("PumpZone")), QLatin1Char(','));
        spec.rememberPumped = ability.param(QStringLiteral("RememberPumped")).trimmed() == QLatin1String("True");
        spec.hasReplaceDyingDefined = ability.has(QStringLiteral("ReplaceDyingDefined"));
        spec.hasSharedKeywordsZone = ability.has(QStringLiteral("SharedKeywordsZone"));
        spec.thisDefinedIsSelf = ability.param(QStringLiteral("ThisDefinedAndTgts")).trimmed() == QLatin1String("Self");

        spec.hasValidCard = ability.has(QStringLiteral("ValidCard"));
        spec.validCard = ability.param(QStringLiteral("ValidCard")).trimmed();
        spec.validCardsRaw = ability.param(QStringLiteral("ValidCards"));
        return spec;
    }

    static std::shared_ptr<const PumpSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<PumpSpec>(ability, &PumpSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_PUMP_SPEC_H
