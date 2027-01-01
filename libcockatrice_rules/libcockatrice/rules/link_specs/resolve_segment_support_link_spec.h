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

    [[nodiscard]] QString affected(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Affected"), fallback);
    }

    [[nodiscard]] QString characteristicDefining(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("CharacteristicDefining"), fallback);
    }

    [[nodiscard]] QString choices(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Choices"), fallback);
    }

    [[nodiscard]] bool hasConniveStage() const
    {
        return link.has(QStringLiteral("ConniveStage"));
    }

    [[nodiscard]] bool hasDefinedPlayer() const
    {
        return link.has(QStringLiteral("DefinedPlayer"));
    }

    [[nodiscard]] QString execute(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Execute"), fallback);
    }

    [[nodiscard]] bool hasOptionalDecider() const
    {
        return link.has(QStringLiteral("OptionalDecider"));
    }

    [[nodiscard]] bool hasRepeatPlayers() const
    {
        return link.has(QStringLiteral("RepeatPlayers"));
    }

    [[nodiscard]] QString repeatSubAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("RepeatSubAbility"), fallback);
    }

    [[nodiscard]] bool hasSetPower() const
    {
        return link.has(QStringLiteral("SetPower"));
    }

    [[nodiscard]] bool hasSetToughness() const
    {
        return link.has(QStringLiteral("SetToughness"));
    }

    [[nodiscard]] QString subAbility(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("SubAbility"), fallback);
    }

    [[nodiscard]] QString tokenRemembered(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TokenRemembered"), fallback);
    }

    [[nodiscard]] bool hasUnlessCost() const
    {
        return link.has(QStringLiteral("UnlessCost"));
    }

    [[nodiscard]] QString unlessPayer(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("UnlessPayer"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_RESOLVE_SEGMENT_SUPPORT_LINK_SPEC_H
