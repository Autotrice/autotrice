// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_LIBRARY_SEARCH_SPEC_H
#define COCKATRICE_RULES_EFFECTS_LIBRARY_SEARCH_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed library-search / shuffle chain fields shared by `rules/effects/library_search.cpp` and
/// `library_search_handler.cpp`.
struct LibrarySearchSpec
{
    bool hasChooser = false;
    bool hasDefined = false;
    QString defined;
    QString definedOrYou;
    QString definedPlayer;

    QString destination;
    QString origin;
    QString subAbility;
    QString trueSubAbility;
    QString falseSubAbility;

    bool hasOptional = false;
    bool optional = false;
    bool hasUnlessCost = false;
    bool hasValidTgts = false;

    bool mandatory = false;
    bool noLooking = false;
    bool noReveal = false;
    bool revealTrue = false;
    bool revealFalse = false;
    bool forgetChanged = false;
    bool shuffleTrue = false;
    bool shuffleFalse = false;
    bool noShuffleTrue = false;
    bool shuffleChangedPile = false;

    static LibrarySearchSpec parse(const ScriptAbility &ability)
    {
        LibrarySearchSpec spec;
        spec.hasChooser = ability.has(QStringLiteral("Chooser"));
        spec.hasDefined = ability.has(QStringLiteral("Defined"));
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.definedOrYou = ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed();
        spec.definedPlayer = ability.param(QStringLiteral("DefinedPlayer")).trimmed();

        spec.destination = ability.param(QStringLiteral("Destination")).trimmed();
        spec.origin = ability.param(QStringLiteral("Origin")).trimmed();
        spec.subAbility = ability.param(QStringLiteral("SubAbility"));
        spec.trueSubAbility = ability.param(QStringLiteral("TrueSubAbility"));
        spec.falseSubAbility = ability.param(QStringLiteral("FalseSubAbility"));

        spec.hasOptional = ability.has(QStringLiteral("Optional"));
        spec.optional = ability.param(QStringLiteral("Optional")).trimmed() == QLatin1String("True");
        spec.hasUnlessCost = ability.has(QStringLiteral("UnlessCost"));
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));

        spec.mandatory = ability.param(QStringLiteral("Mandatory")).trimmed() == QLatin1String("True");
        spec.noLooking = ability.param(QStringLiteral("NoLooking")).trimmed() == QLatin1String("True");
        spec.noReveal = ability.param(QStringLiteral("NoReveal")).trimmed() == QLatin1String("True");
        const QString reveal = ability.param(QStringLiteral("Reveal")).trimmed();
        spec.revealTrue = reveal == QLatin1String("True");
        spec.revealFalse = reveal == QLatin1String("False");
        spec.forgetChanged = ability.param(QStringLiteral("ForgetChanged")).trimmed() == QLatin1String("True");
        const QString shuffle = ability.param(QStringLiteral("Shuffle")).trimmed();
        spec.shuffleTrue = shuffle == QLatin1String("True");
        spec.shuffleFalse = shuffle == QLatin1String("False");
        spec.noShuffleTrue = ability.param(QStringLiteral("NoShuffle")).trimmed() == QLatin1String("True");
        spec.shuffleChangedPile =
            ability.param(QStringLiteral("ShuffleChangedPile")).trimmed() == QLatin1String("True");
        return spec;
    }

    static std::shared_ptr<const LibrarySearchSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<LibrarySearchSpec>(ability, &LibrarySearchSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_LIBRARY_SEARCH_SPEC_H
