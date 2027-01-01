// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_ZONE_LINK_SPEC_H
#define COCKATRICE_RULES_ZONE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the zone code reads from a link. Each has its absent-param default: an empty string, or false.
class ZoneLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString anyNumber(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AnyNumber"), fallback);
    }

    [[nodiscard]] QString attacking(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Attacking"), fallback);
    }

    [[nodiscard]] bool hasChangeNum() const
    {
        return link.has(QStringLiteral("ChangeNum"));
    }

    [[nodiscard]] QString changeType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChangeType"), fallback);
    }

    [[nodiscard]] bool hasChooseFromDefined() const
    {
        return link.has(QStringLiteral("ChooseFromDefined"));
    }

    [[nodiscard]] bool hasChooser() const
    {
        return link.has(QStringLiteral("Chooser"));
    }

    [[nodiscard]] QString chooser(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Chooser"), fallback);
    }

    [[nodiscard]] QString craft(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Craft"), fallback);
    }

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] bool hasDefinedPlayer() const
    {
        return link.has(QStringLiteral("DefinedPlayer"));
    }

    [[nodiscard]] QString definedPlayer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DefinedPlayer"), fallback);
    }

    [[nodiscard]] QString destination(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Destination"), fallback);
    }

    [[nodiscard]] QString destinationZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DestinationZone"), fallback);
    }

    [[nodiscard]] bool hasDifferentCMC() const
    {
        return link.has(QStringLiteral("DifferentCMC"));
    }

    [[nodiscard]] QString forgetChanged(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForgetChanged"), fallback);
    }

    [[nodiscard]] QString gainControl(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("GainControl"), fallback);
    }

    [[nodiscard]] QString haunting(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Haunting"), fallback);
    }

    [[nodiscard]] bool hasHidden() const
    {
        return link.has(QStringLiteral("Hidden"));
    }

    [[nodiscard]] bool hasMandatory() const
    {
        return link.has(QStringLiteral("Mandatory"));
    }

    [[nodiscard]] QString mandatory(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Mandatory"), fallback);
    }

    [[nodiscard]] bool hasMinTotalCMC() const
    {
        return link.has(QStringLiteral("MinTotalCMC"));
    }

    [[nodiscard]] QString optional(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Optional"), fallback);
    }

    [[nodiscard]] QString origin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Origin"), fallback);
    }

    [[nodiscard]] QString reveal(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Reveal"), fallback);
    }

    [[nodiscard]] QString shuffle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Shuffle"), fallback);
    }

    [[nodiscard]] QString subAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SubAbility"), fallback);
    }

    [[nodiscard]] QString tapped(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Tapped"), fallback);
    }

    [[nodiscard]] QString targetUnique(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetUnique"), fallback);
    }

    [[nodiscard]] QString targetingPlayer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TargetingPlayer"), fallback);
    }

    [[nodiscard]] bool hasTgtZone() const
    {
        return link.has(QStringLiteral("TgtZone"));
    }

    [[nodiscard]] QString tgtZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TgtZone"), fallback);
    }

    [[nodiscard]] QString unimprint(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Unimprint"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] QString validTgts(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidTgts"), fallback);
    }

    [[nodiscard]] QString withMayLook(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("WithMayLook"), fallback);
    }

    [[nodiscard]] QString withTotalCardTypes(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("WithTotalCardTypes"), fallback);
    }

    [[nodiscard]] bool hasWithTotalPower() const
    {
        return link.has(QStringLiteral("WithTotalPower"));
    }

    [[nodiscard]] QString choices(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Choices"), fallback);
    }

    [[nodiscard]] QString cost(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Cost"), fallback);
    }

    [[nodiscard]] QString definedCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DefinedCards"), fallback);
    }

    [[nodiscard]] QString gainsAbilitiesOf(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("GainsAbilitiesOf"), fallback);
    }

    [[nodiscard]] QString gainsTriggerAbsOf(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("GainsTriggerAbsOf"), fallback);
    }

    [[nodiscard]] QString spellDescription(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SpellDescription"), fallback);
    }

    [[nodiscard]] QString valid(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Valid"), fallback);
    }

    [[nodiscard]] QString validCard(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCard"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_ZONE_LINK_SPEC_H
