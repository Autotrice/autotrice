// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_PROLIFERATE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_PROLIFERATE_SPEC_H

#include "../card_script.h"
#include "../count_expr.h"

#include <QMap>
#include <QString>
#include <memory>
#include <optional>

namespace rules
{

/// Parsed form of a `DB$ Proliferate` link, shared by checkSupport() and proliferate_handler.cpp.
struct ProliferateSpec
{
    bool hasAmount = false;
    QString amountRaw;
    std::optional<int> fixedAmount;
    std::optional<CountExpr> amountExpr;
    bool amountKnown = true;
    ScriptAbility::FlagState rememberPut = ScriptAbility::FlagState::Absent;
    bool hasValidTgts = false;

    static ProliferateSpec parse(const ScriptAbility &link, const QMap<QString, QString> *svars = nullptr);
    static std::shared_ptr<const ProliferateSpec> cached(const ScriptAbility &link,
                                                         const QMap<QString, QString> *svars = nullptr);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_PROLIFERATE_SPEC_H
