// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_PLAY_LINK_SPEC_H
#define COCKATRICE_RULES_PLAY_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the play code reads from a link. Each has its absent-param default: an empty string, or false.
class PlayLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString allowRepeats(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AllowRepeats"), fallback);
    }

    [[nodiscard]] QString amount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Amount"), fallback);
    }

    [[nodiscard]] QString anySupportedCard(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AnySupportedCard"), fallback);
    }

    [[nodiscard]] bool hasConditionCheckSVar() const
    {
        return link.has(QStringLiteral("ConditionCheckSVar"));
    }

    [[nodiscard]] QString controller(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Controller"), fallback);
    }

    [[nodiscard]] bool hasCopyCard() const
    {
        return link.has(QStringLiteral("CopyCard"));
    }

    [[nodiscard]] QString copyCard(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CopyCard"), fallback);
    }

    [[nodiscard]] QString copyFromChosenName(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CopyFromChosenName"), fallback);
    }

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] bool hasForgetPlayed() const
    {
        return link.has(QStringLiteral("ForgetPlayed"));
    }

    [[nodiscard]] QString forgetPlayed(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForgetPlayed"), fallback);
    }

    [[nodiscard]] QString forgetRemembered(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ForgetRemembered"), fallback);
    }

    [[nodiscard]] QString imprintPlayed(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ImprintPlayed"), fallback);
    }

    [[nodiscard]] QString optional(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Optional"), fallback);
    }

    [[nodiscard]] bool hasOrOtherConditionSVarCompare() const
    {
        return link.has(QStringLiteral("OrOtherConditionSVarCompare"));
    }

    [[nodiscard]] QString randomCopied(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RandomCopied"), fallback);
    }

    [[nodiscard]] bool hasRememberPlayed() const
    {
        return link.has(QStringLiteral("RememberPlayed"));
    }

    [[nodiscard]] QString rememberPlayed(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberPlayed"), fallback);
    }

    [[nodiscard]] QString replaceGraveyard(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ReplaceGraveyard"), fallback);
    }

    [[nodiscard]] bool hasReplaceGraveyardValid() const
    {
        return link.has(QStringLiteral("ReplaceGraveyardValid"));
    }

    [[nodiscard]] QString replaceGraveyardValid(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ReplaceGraveyardValid"), fallback);
    }

    [[nodiscard]] QString suspendCast(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SuspendCast"), fallback);
    }

    [[nodiscard]] bool hasTgtZone() const
    {
        return link.has(QStringLiteral("TgtZone"));
    }

    [[nodiscard]] QString tgtZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TgtZone"), fallback);
    }

    [[nodiscard]] bool hasValid() const
    {
        return link.has(QStringLiteral("Valid"));
    }

    [[nodiscard]] QString valid(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Valid"), fallback);
    }

    [[nodiscard]] bool hasValidSA() const
    {
        return link.has(QStringLiteral("ValidSA"));
    }

    [[nodiscard]] QString validSA(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidSA"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }

    [[nodiscard]] bool hasValidZone() const
    {
        return link.has(QStringLiteral("ValidZone"));
    }

    [[nodiscard]] QString validZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidZone"), fallback);
    }

    [[nodiscard]] QString withoutManaCost(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("WithoutManaCost"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_PLAY_LINK_SPEC_H
