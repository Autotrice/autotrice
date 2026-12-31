// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_RESOLVE_SEGMENT_SUPPORT_LINK_SPEC_H
#define COCKATRICE_RULES_RESOLVE_SEGMENT_SUPPORT_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the resolve segment support code reads from a link. Each has its absent-param default: an empty string, or
/// false.
class ResolveSegmentSupportLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] bool hasChangeType() const
    {
        return link.has(QStringLiteral("ChangeType"));
    }

    [[nodiscard]] QString changeType(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("ChangeType"), fallback);
    }

    [[nodiscard]] QString damageSource(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("DamageSource"), fallback);
    }

    [[nodiscard]] bool hasDefined() const
    {
        return link.has(QStringLiteral("Defined"));
    }

    [[nodiscard]] QString defined(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Defined"), fallback);
    }

    [[nodiscard]] QString destination(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Destination"), fallback);
    }

    [[nodiscard]] QString noShuffle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("NoShuffle"), fallback);
    }

    [[nodiscard]] QString origin(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Origin"), fallback);
    }

    [[nodiscard]] bool hasReorder() const
    {
        return link.has(QStringLiteral("Reorder"));
    }

    [[nodiscard]] bool hasRepeatTypesFrom() const
    {
        return link.has(QStringLiteral("RepeatTypesFrom"));
    }

    [[nodiscard]] QString shuffle(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Shuffle"), fallback);
    }

    [[nodiscard]] bool hasValidTgts() const
    {
        return link.has(QStringLiteral("ValidTgts"));
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_RESOLVE_SEGMENT_SUPPORT_LINK_SPEC_H
