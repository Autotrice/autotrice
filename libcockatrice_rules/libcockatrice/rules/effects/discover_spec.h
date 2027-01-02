// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_DISCOVER_SPEC_H
#define COCKATRICE_RULES_EFFECTS_DISCOVER_SPEC_H

#include "../card_script.h"
#include "../count_expr.h"

#include <QMap>
#include <QString>
#include <memory>
#include <optional>

namespace rules
{

/// Parsed form of a `DB$ Discover` link, shared by checkSupport() and discover_handler.cpp.
struct DiscoverSpec
{
    QString defined; ///< defaults to "You" when absent
    bool definedIsYou = true;
    bool definedIsSinglePlayer = true;

    bool hasNum = false;
    QString numRaw; ///< defaults to "1" when absent
    std::optional<int> fixedNum;
    std::optional<CountExpr> numExpr;
    bool numKnown = true;

    ScriptAbility::FlagState rememberDiscovered = ScriptAbility::FlagState::Absent;

    [[nodiscard]] bool remembersDiscovered() const
    {
        return rememberDiscovered == ScriptAbility::FlagState::True;
    }

    static DiscoverSpec parse(const ScriptAbility &link, const QMap<QString, QString> *svars = nullptr);
    static std::shared_ptr<const DiscoverSpec> cached(const ScriptAbility &link,
                                                      const QMap<QString, QString> *svars = nullptr);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_DISCOVER_SPEC_H
