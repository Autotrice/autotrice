// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TRIGGER_OFFERS_LINK_SPEC_H
#define COCKATRICE_RULES_TRIGGER_OFFERS_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the trigger offers code reads from a script line. Each has its absent-param default: an empty string, or
/// false.
class TriggerOffersLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString description(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Description"), fallback);
    }

    [[nodiscard]] QString execute(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Execute"), fallback);
    }

    [[nodiscard]] QString triggerDescription(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("TriggerDescription"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_TRIGGER_OFFERS_LINK_SPEC_H
