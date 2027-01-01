// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_LIBRARY_LOOK_LINK_SPEC_H
#define COCKATRICE_RULES_LIBRARY_LOOK_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the library look code reads from a link. Each has its absent-param default: an empty string, or false.
class LibraryLookLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasAttacking() const
    {
        return link.has(QStringLiteral("Attacking"));
    }

    [[nodiscard]] QString attacking(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Attacking"), fallback);
    }

    [[nodiscard]] QString changeLater(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChangeLater"), fallback);
    }

    [[nodiscard]] bool hasChangeNum() const
    {
        return link.has(QStringLiteral("ChangeNum"));
    }

    [[nodiscard]] QString changeNum(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChangeNum"), fallback);
    }

    [[nodiscard]] QString changeType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChangeType"), fallback);
    }

    [[nodiscard]] QString changeValid(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChangeValid"), fallback);
    }

    [[nodiscard]] bool hasChosenZone() const
    {
        return link.has(QStringLiteral("ChosenZone"));
    }

    [[nodiscard]] QString chosenZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChosenZone"), fallback);
    }

    [[nodiscard]] QString choser(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Choser"), fallback);
    }

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString destZone2Optional(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DestZone2Optional"), fallback);
    }

    [[nodiscard]] QString destinationZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DestinationZone"), fallback);
    }

    [[nodiscard]] QString destinationZone2(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DestinationZone2"), fallback);
    }

    [[nodiscard]] QString exileFaceDown(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ExileFaceDown"), fallback);
    }

    [[nodiscard]] QString exileWithCounters(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ExileWithCounters"), fallback);
    }

    [[nodiscard]] QString faceDown(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("FaceDown"), fallback);
    }

    [[nodiscard]] bool hasFaceDownPower() const
    {
        return link.has(QStringLiteral("FaceDownPower"));
    }

    [[nodiscard]] QString faceDownPower(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("FaceDownPower"), fallback);
    }

    [[nodiscard]] bool hasFaceDownSetType() const
    {
        return link.has(QStringLiteral("FaceDownSetType"));
    }

    [[nodiscard]] QString faceDownSetType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("FaceDownSetType"), fallback);
    }

    [[nodiscard]] QString faceDownToughness(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("FaceDownToughness"), fallback);
    }

    [[nodiscard]] bool hasForEachColorPair() const
    {
        return link.has(QStringLiteral("ForEachColorPair"));
    }

    [[nodiscard]] QString forceRevealToChoser(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForceRevealToChoser"), fallback);
    }

    [[nodiscard]] QString forceRevealToController(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForceRevealToController"), fallback);
    }

    [[nodiscard]] QString forgetOtherRemembered(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForgetOtherRemembered"), fallback);
    }

    [[nodiscard]] QString fromBottom(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("FromBottom"), fallback);
    }

    [[nodiscard]] QString gainControl(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("GainControl"), fallback);
    }

    [[nodiscard]] QString imprint(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Imprint"), fallback);
    }

    [[nodiscard]] QString imprintRest(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ImprintRest"), fallback);
    }

    [[nodiscard]] QString imprintRevealed(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ImprintRevealed"), fallback);
    }

    [[nodiscard]] QString noReveal(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NoReveal"), fallback);
    }

    [[nodiscard]] QString optional(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Optional"), fallback);
    }

    [[nodiscard]] QString randomChange(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RandomChange"), fallback);
    }

    [[nodiscard]] QString rememberChanged(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberChanged"), fallback);
    }

    [[nodiscard]] QString rememberKept(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberKept"), fallback);
    }

    [[nodiscard]] QString rememberMoved(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberMoved"), fallback);
    }

    [[nodiscard]] bool hasRememberMovedToZone() const
    {
        return link.has(QStringLiteral("RememberMovedToZone"));
    }

    [[nodiscard]] QString rememberMovedToZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberMovedToZone"), fallback);
    }

    [[nodiscard]] bool hasRememberRevealed() const
    {
        return link.has(QStringLiteral("RememberRevealed"));
    }

    [[nodiscard]] QString rememberRevealed(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberRevealed"), fallback);
    }

    [[nodiscard]] QString restRandomOrder(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RestRandomOrder"), fallback);
    }

    [[nodiscard]] QString reveal(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Reveal"), fallback);
    }

    [[nodiscard]] QString revealOptional(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RevealOptional"), fallback);
    }

    [[nodiscard]] QString skipReorder(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SkipReorder"), fallback);
    }

    [[nodiscard]] bool hasStaticEffect() const
    {
        return link.has(QStringLiteral("StaticEffect"));
    }

    [[nodiscard]] QString staticEffect(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("StaticEffect"), fallback);
    }

    [[nodiscard]] QString tapped(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Tapped"), fallback);
    }

    [[nodiscard]] bool hasWithCounters() const
    {
        return link.has(QStringLiteral("WithCounters"));
    }

    [[nodiscard]] QString withCounters(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("WithCounters"), fallback);
    }

    [[nodiscard]] bool hasWithCountersAmount() const
    {
        return link.has(QStringLiteral("WithCountersAmount"));
    }

    [[nodiscard]] QString withCountersAmount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("WithCountersAmount"), fallback);
    }

    [[nodiscard]] bool hasWithDifferentPowers() const
    {
        return link.has(QStringLiteral("WithDifferentPowers"));
    }

    [[nodiscard]] QString withMayLook(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("WithMayLook"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_LIBRARY_LOOK_LINK_SPEC_H
