// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_ZONE_ALL_SPEC_H
#define COCKATRICE_RULES_EFFECTS_ZONE_ALL_SPEC_H

#include "../card_script.h"
#include "../rules_primitives.h"
#include "effect_spec_cache.h"

#include <QString>
#include <QStringList>
#include <memory>

namespace rules
{

/// Parsed form of `ChangeZoneAll` / `SacrificeAll` links (and shuffle-safety follow-up checks)
/// shared by `rules/effects/zone_all.cpp` and `zone_all_handler.cpp`.
struct ZoneAllSpec
{
    bool hasAtEOT = false;
    QString atEOTRaw;
    QString changeTypeRaw;
    QString controller;

    bool hasDefined = false;
    QString definedRaw;
    QString defined;
    QString definedPlayer;

    QString destination;
    QString duration;
    bool forgetChanged = false;
    bool forgetOtherRemembered = false;
    bool imprint = false;
    bool imprintSacrificed = false;

    bool hasLibraryPosition = false;
    QString libraryPosition;
    bool noShuffleTrue = false;

    QString originRaw;
    QString origin;
    bool originHasComma = false;
    QStringList originParts;

    bool hasRandomOrder = false;
    bool randomOrderTrue = false;

    bool hasRememberChanged = false;
    QString rememberChanged;
    bool rememberChangedTrue = false;
    bool rememberSacrificedTrue = false;
    bool rememberLKI = false;
    bool hasReorder = false;

    bool hasShuffle = false;
    QString shuffle;
    bool shuffleTrue = false;
    bool shuffleFalse = false;

    QString subAbility;

    bool hasUseAllOriginZones = false;
    bool useAllOriginZonesTrue = false;

    QString validRaw;
    bool hasValidCards = false;
    QString validCardsRaw;
    bool hasValidTgts = false;
    QString validTgtsRaw;
    QString validZoneRaw;

    static ZoneAllSpec parse(const ScriptAbility &ability)
    {
        ZoneAllSpec spec;
        spec.hasAtEOT = ability.has(QStringLiteral("AtEOT"));
        if (spec.hasAtEOT) {
            spec.atEOTRaw = ability.param(QStringLiteral("AtEOT"));
        }
        spec.changeTypeRaw = ability.param(QStringLiteral("ChangeType"));
        spec.controller = ability.param(QStringLiteral("Controller")).trimmed();

        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        if (spec.hasDefined) {
            spec.definedRaw = ability.param(QStringLiteral("Defined"));
            spec.defined = spec.definedRaw.trimmed();
        }
        spec.definedPlayer = ability.param(QStringLiteral("DefinedPlayer")).trimmed();

        spec.destination = ability.param(QStringLiteral("Destination")).trimmed();
        spec.duration = ability.param(QStringLiteral("Duration")).trimmed();
        spec.forgetChanged = ability.param(QStringLiteral("ForgetChanged")).trimmed() == QLatin1String("True");
        spec.forgetOtherRemembered =
            ability.param(QStringLiteral("ForgetOtherRemembered")).trimmed() == QLatin1String("True");
        spec.imprint = ability.param(QStringLiteral("Imprint")).trimmed() == QLatin1String("True");
        spec.imprintSacrificed = ability.param(QStringLiteral("ImprintSacrificed")).trimmed() == QLatin1String("True");

        spec.hasLibraryPosition = ability.has(QStringLiteral("LibraryPosition"));
        spec.libraryPosition = ability.param(QStringLiteral("LibraryPosition")).trimmed();
        spec.noShuffleTrue = ability.param(QStringLiteral("NoShuffle")).trimmed() == QLatin1String("True");

        spec.originRaw = ability.param(QStringLiteral("Origin"));
        spec.origin = spec.originRaw.trimmed();
        spec.originHasComma = spec.originRaw.contains(QLatin1Char(','));
        spec.originParts = splitTrimmed(spec.originRaw, QLatin1Char(','), Qt::KeepEmptyParts);

        spec.hasRandomOrder = ability.has(QStringLiteral("RandomOrder"));
        spec.randomOrderTrue = ability.param(QStringLiteral("RandomOrder")).trimmed() == QLatin1String("True");

        spec.hasRememberChanged = ability.has(QStringLiteral("RememberChanged"));
        spec.rememberChanged = ability.param(QStringLiteral("RememberChanged")).trimmed();
        spec.rememberChangedTrue = spec.rememberChanged == QLatin1String("True");
        spec.rememberSacrificedTrue =
            ability.param(QStringLiteral("RememberSacrificed")).trimmed() == QLatin1String("True");
        spec.rememberLKI = ability.param(QStringLiteral("RememberLKI")).trimmed() == QLatin1String("True");
        spec.hasReorder = ability.has(QStringLiteral("Reorder"));

        spec.hasShuffle = ability.has(QStringLiteral("Shuffle"));
        spec.shuffle = ability.param(QStringLiteral("Shuffle")).trimmed();
        spec.shuffleTrue = spec.shuffle == QLatin1String("True");
        spec.shuffleFalse = spec.shuffle == QLatin1String("False");

        spec.subAbility = ability.param(QStringLiteral("SubAbility")).trimmed();

        spec.hasUseAllOriginZones = ability.has(QStringLiteral("UseAllOriginZones"));
        spec.useAllOriginZonesTrue =
            ability.param(QStringLiteral("UseAllOriginZones")).trimmed() == QLatin1String("True");

        spec.validRaw = ability.param(QStringLiteral("Valid"));
        spec.hasValidCards = ability.has(QStringLiteral("ValidCards"));
        if (spec.hasValidCards) {
            spec.validCardsRaw = ability.param(QStringLiteral("ValidCards"));
        }
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        if (spec.hasValidTgts) {
            spec.validTgtsRaw = ability.param(QStringLiteral("ValidTgts"));
        }
        spec.validZoneRaw = ability.param(QStringLiteral("ValidZone"));
        return spec;
    }

    static std::shared_ptr<const ZoneAllSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<ZoneAllSpec>(ability, &ZoneAllSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_ZONE_ALL_SPEC_H
