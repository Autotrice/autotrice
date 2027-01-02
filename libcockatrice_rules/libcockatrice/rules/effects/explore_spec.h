// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_EXPLORE_SPEC_H
#define COCKATRICE_RULES_EFFECTS_EXPLORE_SPEC_H

#include "../card_script.h"
#include "../count_expr.h"
#include "../defined_spec.h"
#include "../target_spec.h"

#include <QMap>
#include <QString>
#include <memory>
#include <optional>

namespace rules
{

/// Parsed form of a `DB$ Explore` link, shared by checkSupport() and explore_handler.cpp.
struct ExploreSpec
{
    bool hasValidTgts = false;
    TargetSpec validTgts;
    bool hasDefined = false;
    DefinedSpec defined; ///< defaults to Self when Defined$ is absent
    bool hasNum = false;
    QString numRaw;
    std::optional<int> fixedNum;
    std::optional<CountExpr> numExpr;
    bool numKnown = true;

    static ExploreSpec parse(const ScriptAbility &link, const QMap<QString, QString> *svars = nullptr);
    static std::shared_ptr<const ExploreSpec> cached(const ScriptAbility &link,
                                                     const QMap<QString, QString> *svars = nullptr);
};

} // namespace rules

#endif // COCKATRICE_RULES_EFFECTS_EXPLORE_SPEC_H
