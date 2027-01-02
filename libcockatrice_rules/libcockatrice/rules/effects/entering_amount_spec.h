// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_ENTERING_AMOUNT_SPEC_H
#define COCKATRICE_RULES_EFFECTS_ENTERING_AMOUNT_SPEC_H

#include "../card_script.h"
#include "effect_spec_cache.h"

#include <QHash>
#include <QString>
#include <memory>

namespace rules
{

/// Parsed key map of a link read by `entering_amount.h` for a caller-supplied dynamic amount key.
struct EnteringAmountSpec
{
    QHash<QString, QString> firstValues;

    [[nodiscard]] QString value(const QString &key) const
    {
        return firstValues.value(key);
    }

    static EnteringAmountSpec parse(const ScriptAbility &ability)
    {
        EnteringAmountSpec spec;
        for (const auto &[k, v] : ability.params) {
            // Preserve ScriptAbility::param first-match semantics.
            if (!spec.firstValues.contains(k)) {
                spec.firstValues.insert(k, v);
            }
        }
        return spec;
    }

    static std::shared_ptr<const EnteringAmountSpec> cached(const ScriptAbility &ability)
    {
        return detail::cachedLinkSpec<EnteringAmountSpec>(ability, &EnteringAmountSpec::parse);
    }
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_ENTERING_AMOUNT_SPEC_H
