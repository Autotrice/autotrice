// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_BRANCH_SPEC_H
#define COCKATRICE_RULES_BRANCH_SPEC_H

#include "card_script.h"
#include "script_support.h"

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

namespace rules
{

/**
 * `DB$ Branch` (BRANCH-SUB): `TrueSubAbility$` runs when the `BranchConditionSVar$` count passes its compare
 * (`BranchConditionSVarCompare$`, Forge's default GE1), `FalseSubAbility$` when it does not.
 *
 * The resolver plans every link before anything moves, so a Branch is rewritten into plain links that carry the
 * condition as `ConditionCheckSVar$` / `ConditionSVarCompare$` (the false side with the compare inverted). The
 * existing per-link condition gate then keeps or drops each one. The links of a sub-ability chain are flattened
 * (their own `SubAbility$` removed); the Branch's own `SubAbility$` is followed by the caller afterwards.
 */
struct BranchPlan
{
    QList<ScriptAbility> links; ///< the true side's links then the false side's, each carrying its condition
    QStringList reasons;        ///< why the Branch can't be automated; empty when it can

    /// @p scope and @p hasTarget are given by the support check and left out by the resolver (which only runs a Branch
    /// the check passed). They say what the chain can read when the condition is worked out: the trigger event's
    /// values (`TriggeredCard$Valid ...`) and an earlier link's target (`Targeted$Valid ...`).
    static BranchPlan parse(const ScriptAbility &branch,
                            const QMap<QString, QString> &svars,
                            const TriggerScope *scope = nullptr,
                            bool hasTarget = false);
    /// The whole support verdict for a Branch link: the plan's reasons, else the reasons of each side's links, judged
    /// with the trigger scope and the target the chain has.
    static QStringList check(const ScriptAbility &branch,
                             bool playerChosen,
                             const QMap<QString, QString> *svars,
                             const TriggerScope &scope,
                             bool hasTarget);
    /// "GE1" -> "LT1", "EQ2" -> "NE2", "GTY" -> "LEY". Empty when @p compare has no known operator.
    static QString inverted(const QString &compare);

    /// The parameter each side's links carry: "true <count>" or "false <count>". Only one side of a Branch ever runs,
    /// so the other one's links are no earlier effects to it. (Parameters ending in Description are ignored as text.)
    static QString sideKey()
    {
        return QStringLiteral("BranchSideDescription");
    }
};

} // namespace rules

#endif
