// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_ZONE_LINE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_ZONE_LINE_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of the `ChangeZone` / exile-tracking link keys read by `zone_handler.cpp`.
struct ZoneLineSpec
{
    bool anyNumber = false;
    QString attacking;
    bool hasChangeNum = false;
    QString changeTypeRaw;
    bool hasChooseFromDefined = false;
    bool hasChooser = false;
    QString chooser;
    QString craftRaw;
    bool hasDefined = false;
    QString defined;
    bool hasDefinedPlayer = false;
    QString definedPlayerRaw;
    QString definedPlayer;
    QString destination;
    QString destinationZone;
    bool hasDifferentCMC = false;
    bool forgetChanged = false;
    QString gainControl;
    bool haunting = false;
    bool hasHidden = false;
    bool hasMandatory = false;
    bool mandatory = false;
    bool hasMinTotalCMC = false;
    QString optional;
    QString originRaw;
    QString origin;
    bool reveal = false;
    QString shuffle;
    QString subAbility;
    bool tapped = false;
    bool targetUnique = false;
    QString targetingPlayer;
    bool hasTgtZone = false;
    QString tgtZoneRaw;
    bool unimprint = false;
    bool hasValidTgts = false;
    QString validTgts;
    bool withMayLook = false;
    int withTotalCardTypes = 0;
    bool hasWithTotalPower = false;
    QString choicesRaw;
    QString costRaw;
    QString definedCards;
    QString gainsAbilitiesOfRaw;
    QString gainsTriggerAbsOfRaw;
    QString spellDescriptionRaw;
    QString validRaw;
    QString valid;
    QString validCardRaw;

    [[nodiscard]] static bool hasNamed(const ScriptAbility &ability, const QString &key)
    {
        return ability.has(key);
    }

    static ZoneLineSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        ZoneLineSpec spec;
        spec.anyNumber = saysTrue(ability.param(QStringLiteral("AnyNumber")));
        spec.attacking = ability.param(QStringLiteral("Attacking")).trimmed();
        spec.hasChangeNum = ability.has(QStringLiteral("ChangeNum"));
        spec.changeTypeRaw = ability.param(QStringLiteral("ChangeType"));
        spec.hasChooseFromDefined = ability.has(QStringLiteral("ChooseFromDefined"));
        spec.hasChooser = ability.has(QStringLiteral("Chooser"));
        spec.chooser = ability.param(QStringLiteral("Chooser")).trimmed();
        spec.craftRaw = ability.param(QStringLiteral("Craft"));
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.hasDefinedPlayer = ability.has(QStringLiteral("DefinedPlayer"));
        spec.definedPlayerRaw = ability.param(QStringLiteral("DefinedPlayer"));
        spec.definedPlayer = spec.definedPlayerRaw.trimmed();
        spec.destination = ability.param(QStringLiteral("Destination")).trimmed();
        spec.destinationZone = ability.param(QStringLiteral("DestinationZone")).trimmed();
        spec.hasDifferentCMC = ability.has(QStringLiteral("DifferentCMC"));
        spec.forgetChanged = saysTrue(ability.param(QStringLiteral("ForgetChanged")));
        spec.gainControl = ability.param(QStringLiteral("GainControl")).trimmed();
        spec.haunting = saysTrue(ability.param(QStringLiteral("Haunting")));
        spec.hasHidden = ability.has(QStringLiteral("Hidden"));
        spec.hasMandatory = ability.has(QStringLiteral("Mandatory"));
        spec.mandatory = saysTrue(ability.param(QStringLiteral("Mandatory")));
        spec.hasMinTotalCMC = ability.has(QStringLiteral("MinTotalCMC"));
        spec.optional = ability.param(QStringLiteral("Optional")).trimmed();
        spec.originRaw = ability.param(QStringLiteral("Origin"));
        spec.origin = spec.originRaw.trimmed();
        spec.reveal = saysTrue(ability.param(QStringLiteral("Reveal")));
        spec.shuffle = ability.param(QStringLiteral("Shuffle")).trimmed();
        spec.subAbility = ability.param(QStringLiteral("SubAbility")).trimmed();
        spec.tapped = saysTrue(ability.param(QStringLiteral("Tapped")));
        spec.targetUnique = saysTrue(ability.param(QStringLiteral("TargetUnique")));
        spec.targetingPlayer = ability.param(QStringLiteral("TargetingPlayer")).trimmed();
        spec.hasTgtZone = ability.has(QStringLiteral("TgtZone"));
        spec.tgtZoneRaw = ability.param(QStringLiteral("TgtZone"));
        spec.unimprint = saysTrue(ability.param(QStringLiteral("Unimprint")));
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        spec.validTgts = ability.param(QStringLiteral("ValidTgts")).trimmed();
        spec.withMayLook = saysTrue(ability.param(QStringLiteral("WithMayLook")));
        spec.withTotalCardTypes = ability.param(QStringLiteral("WithTotalCardTypes")).trimmed().toInt();
        spec.hasWithTotalPower = ability.has(QStringLiteral("WithTotalPower"));
        spec.choicesRaw = ability.param(QStringLiteral("Choices"));
        spec.costRaw = ability.param(QStringLiteral("Cost"));
        spec.definedCards = ability.param(QStringLiteral("DefinedCards")).trimmed();
        spec.gainsAbilitiesOfRaw = ability.param(QStringLiteral("GainsAbilitiesOf"));
        spec.gainsTriggerAbsOfRaw = ability.param(QStringLiteral("GainsTriggerAbsOf"));
        spec.spellDescriptionRaw = ability.param(QStringLiteral("SpellDescription"));
        spec.validRaw = ability.param(QStringLiteral("Valid"));
        spec.valid = spec.validRaw.trimmed();
        spec.validCardRaw = ability.param(QStringLiteral("ValidCard"));
        return spec;
    }

    static std::shared_ptr<const ZoneLineSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<ZoneLineSpec>(ability, &ZoneLineSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_ZONE_LINE_SPEC_H
