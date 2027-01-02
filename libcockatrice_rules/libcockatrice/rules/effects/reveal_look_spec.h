// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_REVEAL_LOOK_SPEC_H
#define COCKATRICE_RULES_EFFECTS_REVEAL_LOOK_SPEC_H

#include "../card_script.h"
#include "../player_spec.h"
#include "effect_spec_cache.h"

#include <QString>
#include <memory>

namespace rules
{

/// Parsed fields for `RearrangeTopOfLibrary`, `RevealHand`, `Reveal`, `LookAt`, and `ReorderZone`
/// read by `reveal_look_handler.cpp`.
struct RevealLookSpec
{
    bool hasValidTgts = false;
    QString defined;
    QString definedOrYou;

    bool hasRearrangePlayer = false;
    QString rearrangePlayerRaw;
    PlayerSpec rearrangePlayer;

    bool hasRevealDefined = false;
    QString revealDefinedRaw;

    bool hasRevealAllValid = false;
    QString revealAllValid;

    bool hasRevealValid = false;
    QString revealValidRaw;

    bool payerIsYou = false;
    QString zone;

    static RevealLookSpec parse(const ScriptAbility &ability)
    {
        RevealLookSpec spec;
        spec.hasValidTgts = ability.has(QStringLiteral("ValidTgts"));
        spec.defined = ability.param(QStringLiteral("Defined")).trimmed();
        spec.definedOrYou = ability.param(QStringLiteral("Defined"), QStringLiteral("You"));
        spec.hasRearrangePlayer = ability.has(QStringLiteral("RearrangePlayer"));
        if (spec.hasRearrangePlayer) {
            spec.rearrangePlayerRaw = ability.param(QStringLiteral("RearrangePlayer"));
            spec.rearrangePlayer = PlayerSpec::parse(spec.rearrangePlayerRaw);
        }
        spec.hasRevealDefined = ability.has(QStringLiteral("RevealDefined"));
        if (spec.hasRevealDefined) {
            spec.revealDefinedRaw = ability.param(QStringLiteral("RevealDefined"));
        }
        spec.hasRevealAllValid = ability.has(QStringLiteral("RevealAllValid"));
        if (spec.hasRevealAllValid) {
            spec.revealAllValid = ability.param(QStringLiteral("RevealAllValid")).trimmed();
        }
        spec.hasRevealValid = ability.has(QStringLiteral("RevealValid"));
        if (spec.hasRevealValid) {
            spec.revealValidRaw = ability.param(QStringLiteral("RevealValid"));
        }
        spec.payerIsYou = ability.param(QStringLiteral("PayerIsYou")).trimmed() == QLatin1String("True");
        spec.zone = ability.param(QStringLiteral("Zone")).trimmed();
        return spec;
    }

    static std::shared_ptr<const RevealLookSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<RevealLookSpec>(ability, &RevealLookSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_REVEAL_LOOK_SPEC_H
