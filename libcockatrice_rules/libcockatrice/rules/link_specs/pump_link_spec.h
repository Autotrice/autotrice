// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_PUMP_LINK_SPEC_H
#define COCKATRICE_RULES_PUMP_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the pump code reads from a link. Each has its absent-param default: an empty string, or false.
class PumpLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString atEOT(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("AtEOT"), fallback);
    }

    [[nodiscard]] QString canBlockAmount(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CanBlockAmount"), fallback);
    }

    [[nodiscard]] QString canBlockAny(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CanBlockAny"), fallback);
    }

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] bool hasDefinedKW() const
    {
        return link.has(QStringLiteral("DefinedKW"));
    }

    [[nodiscard]] QString definedKW(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DefinedKW"), fallback);
    }

    [[nodiscard]] QString duration(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Duration"), fallback);
    }

    [[nodiscard]] QString kw(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("KW"), fallback);
    }

    [[nodiscard]] QString kwChoice(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("KWChoice"), fallback);
    }

    [[nodiscard]] QString leaveBattlefield(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("LeaveBattlefield"), fallback);
    }

    [[nodiscard]] QString pumpZone(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("PumpZone"), fallback);
    }

    [[nodiscard]] QString rememberPumped(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RememberPumped"), fallback);
    }

    [[nodiscard]] bool hasReplaceDyingDefined() const
    {
        return link.has(QStringLiteral("ReplaceDyingDefined"));
    }

    [[nodiscard]] bool hasSharedKeywordsZone() const
    {
        return link.has(QStringLiteral("SharedKeywordsZone"));
    }

    [[nodiscard]] QString thisDefinedAndTgts(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ThisDefinedAndTgts"), fallback);
    }

    [[nodiscard]] bool hasValidCard() const
    {
        return link.has(QStringLiteral("ValidCard"));
    }

    [[nodiscard]] QString validCard(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCard"), fallback);
    }

    [[nodiscard]] QString validCards(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ValidCards"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_PUMP_LINK_SPEC_H
