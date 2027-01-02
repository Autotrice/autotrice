// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_LIBRARY_LOOK_SPEC_H
#define COCKATRICE_RULES_EFFECTS_LIBRARY_LOOK_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed form of a `Dig` / `DigMultiple` / `RearrangeTopOfLibrary` link read by `library_look_handler.cpp`.
struct LibraryLookSpec
{
    bool hasAttacking = false;
    QString attacking;
    bool changeLater = false;
    bool hasChangeNum = false;
    QString changeNum;
    QString changeType;
    QString changeValid;
    bool hasChosenZone = false;
    QString chosenZone;
    QString choser;
    bool hasDefined = false;
    QString definedRaw;
    QString defined;
    bool destZone2Optional = false;
    QString destinationZone;
    QString destinationZone2;
    bool exileFaceDown = false;
    QString exileWithCounters;
    bool faceDown = false;
    bool hasFaceDownPower = false;
    bool faceDownPowerOk = false;
    int faceDownPower = 0;
    bool hasFaceDownSetType = false;
    QString faceDownSetTypeRaw;
    bool faceDownToughnessOk = false;
    int faceDownToughness = 0;
    bool hasForEachColorPair = false;
    bool forceRevealToChoser = false;
    bool forceRevealToController = false;
    bool forgetOtherRemembered = false;
    bool fromBottom = false;
    bool gainControl = false;
    bool imprint = false;
    bool imprintRest = false;
    bool imprintRevealed = false;
    bool noReveal = false;
    bool optional = false;
    bool randomChange = false;
    bool rememberChanged = false;
    bool rememberKept = false;
    bool rememberMoved = false;
    bool hasRememberMovedToZone = false;
    QString rememberMovedToZone;
    bool hasRememberRevealed = false;
    bool rememberRevealed = false;
    bool restRandomOrder = false;
    bool reveal = false;
    bool revealOptional = false;
    bool skipReorder = false;
    bool hasStaticEffect = false;
    QString staticEffect;
    bool tapped = false;
    bool hasWithCounters = false;
    QString withCounters;
    bool hasWithCountersAmount = false;
    bool withCountersAmountOk = true;
    int withCountersAmount = 1;
    bool hasWithDifferentPowers = false;
    bool withMayLook = false;

    [[nodiscard]] QString definedOr(const QString &fallback) const
    {
        return hasDefined ? defined : fallback;
    }

    [[nodiscard]] QString destinationZoneOr(const QString &fallback) const
    {
        return destinationZone.isEmpty() ? fallback : destinationZone;
    }

    [[nodiscard]] static bool hasNamed(const ScriptAbility &ability, const QString &key)
    {
        return ability.has(key);
    }

    [[nodiscard]] static QString named(const ScriptAbility &ability, const QString &key, const QString &fallback = {})
    {
        return ability.param(key, fallback);
    }

    static LibraryLookSpec parse(const ScriptAbility &ability)
    {
        const auto saysTrue = [](const QString &value) { return value.trimmed() == QLatin1String("True"); };
        LibraryLookSpec spec;
        spec.hasAttacking = ability.has(QStringLiteral("Attacking"));
        spec.attacking = ability.param(QStringLiteral("Attacking")).trimmed();
        spec.changeLater = saysTrue(ability.param(QStringLiteral("ChangeLater")));
        spec.hasChangeNum = ability.has(QStringLiteral("ChangeNum"));
        spec.changeNum = ability.param(QStringLiteral("ChangeNum")).trimmed();
        spec.changeType = ability.param(QStringLiteral("ChangeType")).trimmed();
        spec.changeValid = ability.param(QStringLiteral("ChangeValid")).trimmed();
        spec.hasChosenZone = ability.has(QStringLiteral("ChosenZone"));
        spec.chosenZone = ability.param(QStringLiteral("ChosenZone")).trimmed();
        spec.choser = ability.param(QStringLiteral("Choser")).trimmed();
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.definedRaw = ability.param(QStringLiteral("Defined"));
        spec.defined = spec.definedRaw.trimmed();
        spec.destZone2Optional = saysTrue(ability.param(QStringLiteral("DestZone2Optional")));
        spec.destinationZone = ability.param(QStringLiteral("DestinationZone")).trimmed();
        spec.destinationZone2 = ability.param(QStringLiteral("DestinationZone2"), QStringLiteral("Library")).trimmed();
        spec.exileFaceDown = saysTrue(ability.param(QStringLiteral("ExileFaceDown")));
        spec.exileWithCounters = ability.param(QStringLiteral("ExileWithCounters")).trimmed();
        spec.faceDown = saysTrue(ability.param(QStringLiteral("FaceDown")));
        spec.hasFaceDownPower = ability.has(QStringLiteral("FaceDownPower"));
        spec.faceDownPower = ability.param(QStringLiteral("FaceDownPower")).trimmed().toInt(&spec.faceDownPowerOk);
        spec.hasFaceDownSetType = ability.has(QStringLiteral("FaceDownSetType"));
        spec.faceDownSetTypeRaw = ability.param(QStringLiteral("FaceDownSetType"));
        spec.faceDownToughness =
            ability.param(QStringLiteral("FaceDownToughness")).trimmed().toInt(&spec.faceDownToughnessOk);
        spec.hasForEachColorPair = ability.has(QStringLiteral("ForEachColorPair"));
        spec.forceRevealToChoser = saysTrue(ability.param(QStringLiteral("ForceRevealToChoser")));
        spec.forceRevealToController = saysTrue(ability.param(QStringLiteral("ForceRevealToController")));
        spec.forgetOtherRemembered = saysTrue(ability.param(QStringLiteral("ForgetOtherRemembered")));
        spec.fromBottom = saysTrue(ability.param(QStringLiteral("FromBottom")));
        spec.gainControl = saysTrue(ability.param(QStringLiteral("GainControl")));
        spec.imprint = saysTrue(ability.param(QStringLiteral("Imprint")));
        spec.imprintRest = saysTrue(ability.param(QStringLiteral("ImprintRest")));
        spec.imprintRevealed = saysTrue(ability.param(QStringLiteral("ImprintRevealed")));
        spec.noReveal = saysTrue(ability.param(QStringLiteral("NoReveal")));
        spec.optional = saysTrue(ability.param(QStringLiteral("Optional")));
        spec.randomChange = saysTrue(ability.param(QStringLiteral("RandomChange")));
        spec.rememberChanged = saysTrue(ability.param(QStringLiteral("RememberChanged")));
        spec.rememberKept = saysTrue(ability.param(QStringLiteral("RememberKept")));
        spec.rememberMoved = saysTrue(ability.param(QStringLiteral("RememberMoved")));
        spec.hasRememberMovedToZone = ability.has(QStringLiteral("RememberMovedToZone"));
        spec.rememberMovedToZone = ability.param(QStringLiteral("RememberMovedToZone")).trimmed();
        spec.hasRememberRevealed = ability.has(QStringLiteral("RememberRevealed"));
        spec.rememberRevealed = saysTrue(ability.param(QStringLiteral("RememberRevealed")));
        spec.restRandomOrder = saysTrue(ability.param(QStringLiteral("RestRandomOrder")));
        spec.reveal = saysTrue(ability.param(QStringLiteral("Reveal")));
        spec.revealOptional = saysTrue(ability.param(QStringLiteral("RevealOptional")));
        spec.skipReorder = saysTrue(ability.param(QStringLiteral("SkipReorder")));
        spec.hasStaticEffect = ability.has(QStringLiteral("StaticEffect"));
        spec.staticEffect = ability.param(QStringLiteral("StaticEffect")).trimmed();
        spec.tapped = saysTrue(ability.param(QStringLiteral("Tapped")));
        spec.hasWithCounters = ability.has(QStringLiteral("WithCounters"));
        spec.withCounters = ability.param(QStringLiteral("WithCounters")).trimmed();
        spec.hasWithCountersAmount = ability.has(QStringLiteral("WithCountersAmount"));
        if (spec.hasWithCountersAmount) {
            spec.withCountersAmount =
                ability.param(QStringLiteral("WithCountersAmount")).trimmed().toInt(&spec.withCountersAmountOk);
        }
        spec.hasWithDifferentPowers = ability.has(QStringLiteral("WithDifferentPowers"));
        spec.withMayLook = saysTrue(ability.param(QStringLiteral("WithMayLook")));
        return spec;
    }

    static std::shared_ptr<const LibraryLookSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<LibraryLookSpec>(ability, &LibraryLookSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_LIBRARY_LOOK_SPEC_H
