// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_DICE_LINK_SPEC_H
#define COCKATRICE_RULES_DICE_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the dice code reads from a link. Each has its absent-param default: an empty string, or false.
class DiceLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString chosenSVar(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChosenSVar"), fallback);
    }

    [[nodiscard]] QString differentResults(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DifferentResults"), fallback);
    }

    [[nodiscard]] QString evenOddResults(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("EvenOddResults"), fallback);
    }

    [[nodiscard]] QString expression(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Expression"), fallback);
    }

    [[nodiscard]] QString maxRollsResults(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("MaxRollsResults"), fallback);
    }

    [[nodiscard]] QString noCall(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NoCall"), fallback);
    }

    [[nodiscard]] QString noteDoubles(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NoteDoubles"), fallback);
    }

    [[nodiscard]] QString otherSVar(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("OtherSVar"), fallback);
    }

    [[nodiscard]] QString resultSVar(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ResultSVar"), fallback);
    }

    [[nodiscard]] QString sVar(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SVar"), fallback);
    }

    [[nodiscard]] QString type(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Type"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_DICE_LINK_SPEC_H
