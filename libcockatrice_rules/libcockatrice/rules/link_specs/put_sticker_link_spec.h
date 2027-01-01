// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_PUT_STICKER_LINK_SPEC_H
#define COCKATRICE_RULES_PUT_STICKER_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the put sticker code reads from a link. Each has its absent-param default: an empty string, or false.
class PutStickerLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString kind(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Kind"), fallback);
    }

    [[nodiscard]] QString optional(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Optional"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_PUT_STICKER_LINK_SPEC_H
