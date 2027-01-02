// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CHECK_CONTEXT_H
#define COCKATRICE_RULES_CHECK_CONTEXT_H

#include "effect_registry.h"
#include "refusal_reason.h"
#include "script_support.h"

#include <QMap>
#include <QString>
#include <functional>
#include <initializer_list>
#include <type_traits>
#include <utility>

namespace rules
{

/// @p ability with every parameter named in @p keys removed, for checks that judge those keys themselves instead of
/// letting a shared reader raise and then settle a refusal for them.
inline ScriptAbility withoutParams(const ScriptAbility &ability, std::initializer_list<const char *> keys)
{
    ScriptAbility rest = ability;
    rest.params.removeIf([&](const QPair<QString, QString> &pair) {
        for (const char *key : keys) {
            if (pair.first == QLatin1String(key)) {
                return true;
            }
        }
        return false;
    });
    return rest;
}

/// What an effect family's check may read about the link it judges. `svars` and `scope` are null when the
/// caller has no face or offered trigger.
struct CheckContext
{
    const ScriptAbility &ability;
    const QMap<QString, QString> *svars = nullptr;
    const TriggerScope *scope = nullptr;
    bool playerChosen = false;
    bool hasTarget = false;
    bool loneParentTarget = false;

    /// The offered trigger, or an empty one when the caller has none.
    [[nodiscard]] TriggerScope trigger() const
    {
        return scope ? *scope : TriggerScope{};
    }
};

using CheckFn = std::function<void(const CheckContext &, CheckResult &)>;
using AnswerFn = std::function<bool(const CheckContext &, const RefusalReason &)>;

/// @p base, then @p context on the same result: the family settles and raises what only the offered trigger or an
/// earlier link's target can judge. @p answered runs upfront before @p base (only when the caller offers a trigger
/// scope, matching @p context), so reasons the trigger or chain already answers are never added to @p out.
inline CheckFn inContext(CheckFn base, CheckFn context, AnswerFn answered = {})
{
    return [base = std::move(base), context = std::move(context), answered = std::move(answered)](const CheckContext &c,
                                                                                                  CheckResult &out) {
        if (c.scope && answered) {
            auto prev = std::move(out.answered);
            out.answered = [&](const RefusalReason &reason) { return answered(c, reason) || (prev && prev(reason)); };
            base(c, out);
            out.answered = std::move(prev);
        } else {
            base(c, out);
        }
        if (c.scope && context) {
            context(c, out);
        }
    };
}

/// An EffectCheck::check made from a checker that returns its reasons as a list. It may take any of
/// `(ability, playerChosen)`, `(..., svars)`, `(..., svars, triggerScope)` or
/// `(..., svars, hasTarget, loneParentTarget)`.
template <class F> std::function<void(const CheckContext &, CheckResult &)> listCheck(F f)
{
    return [f = std::move(f)](const CheckContext &c, CheckResult &out) {
        using Ability = const ScriptAbility &;
        using Svars = const QMap<QString, QString> *;
        if constexpr (std::is_invocable_v<F, Ability, bool, Svars, bool, bool>) {
            out.refuse(f(c.ability, c.playerChosen, c.svars, c.hasTarget, c.loneParentTarget));
        } else if constexpr (std::is_invocable_v<F, Ability, bool, Svars, const TriggerScope &>) {
            out.refuse(f(c.ability, c.playerChosen, c.svars, c.scope ? *c.scope : TriggerScope{}));
        } else if constexpr (std::is_invocable_v<F, Ability, bool, Svars>) {
            out.refuse(f(c.ability, c.playerChosen, c.svars));
        } else {
            out.refuse(f(c.ability, c.playerChosen));
        }
    };
}

/// The reasons @p family raises for one link asked about outside checkAbilityLink(): nothing re-judges them.
inline QStringList runCheck(const EffectCheck &family,
                            const ScriptAbility &ability,
                            bool playerChosen,
                            const QMap<QString, QString> *svars = nullptr,
                            const TriggerScope *scope = nullptr)
{
    CheckResult result;
    family.check({ability, svars, scope, playerChosen}, result);
    return result.legacyStrings();
}

} // namespace rules

#endif
