// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TRANSFORM_LINES_LINK_SPEC_H
#define COCKATRICE_RULES_TRANSFORM_LINES_LINK_SPEC_H

#include "../link_spec.h"

namespace rules
{

/// The keys the transform lines code reads from a script line. Each has its absent-param default: an empty string, or
/// false.
class TransformLinesLinkSpec : public LinkSpec
{
public:
    using LinkSpec::LinkSpec;

    [[nodiscard]] QString description(const QString &fallback = {}) const
    {
        return link.param(QStringLiteral("Description"), fallback);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_TRANSFORM_LINES_LINK_SPEC_H
