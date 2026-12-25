// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CANT_PREVENT_STATIC_H
#define COCKATRICE_RULES_CANT_PREVENT_STATIC_H

#include "card_script.h"
#include "static_condition.h"

#include <QMap>
#include <QString>
#include <QStringList>

namespace rules
{

/// `Mode$ CantPreventDamage` (CR 615.12): which damage a static keeps from being prevented.
struct CantPreventStatic
{
    enum Source
    {
        Any,          ///< no `ValidSource$`
        Self,         ///< `ValidSource$ Card.Self`: damage the permanent itself deals
        YourCreatures ///< `ValidSource$ Creature.YouCtrl`, combat damage only (whatever deals that is a creature)
    };

    bool present = false;
    bool combatOnly = false;
    Source source = Any;
    /// S5a: `EffectZone$ Stack`: the line works while the card carrying it is on the stack (a spell's own line,
    /// Banefire: "if X is 5 or more, the damage can't be prevented"). Only `Stack` is read.
    bool stackOnly = false;
    /// `Affected$ Creature.IsRemembered`: only damage dealt to a card the carrying Effect remembers can't be prevented
    /// (Whippoorwill). Meaningful on an Effect's line only; the damaged card is read from the Effect's remembered set.
    bool affectedRemembered = false;
    /// S5a: the `CheckSVar$` / `SVarCompare$` gate, measured when the damage is dealt (the spell's X, the cards in a
    /// player's hand, ...). A gate that can't be measured keeps the line manual.
    StaticCondition condition;
    QStringList reasons; ///< why the static stays manual

    [[nodiscard]] bool supported() const
    {
        return present && reasons.isEmpty();
    }
    /// @p svars (the face's SVars), when given, lets a `CheckSVar$` gate be judged as measurable.
    static CantPreventStatic parse(const ScriptAbility &ability, const QMap<QString, QString> *svars = nullptr);
};

/// Why the Effect @p link, which makes the CantPreventDamage static @p spec, stays manual; empty when it can run.
/// The server works out a whole spell's damage before its Effect exists, so damage the same card deals after the Effect
/// must be a case preventionStopper() answers.
QStringList
cantPreventEffectReasons(const CantPreventStatic &spec, const ScriptAbility &link, const QMap<QString, QString> &svars);

/// The supported Effect the spell @p face makes first that keeps all damage from being prevented, so that the damage
/// the spell itself deals afterwards can't be prevented either; null when there is none. The caller measures its
/// condition (LinkGate), if it has one: when that fails, nothing is stopped.
const ScriptAbility *preventionStopper(const CardFace &face);

/// Whether the Effect @p link, run in a plan, keeps all later damage of that plan from being prevented (a supported
/// unconditioned line with no `ValidSource$`, `IsCombat$` or `Affected$`). Read by the resolver for the damage links
/// that follow the Effect in the same resolve (Charm modes, sub-abilities).
bool effectStopsAllPrevention(const ScriptAbility &link, const QMap<QString, QString> &svars);

/// Whether the spell @p face, a `SP$ Charm`, has a mode whose Effect link stops all prevention
/// (effectStopsAllPrevention): only the modes in @p chosen when given (the modes picked at cast), else any of its
/// `Choices$`. False for any other first spell ability. Conservative: a mode's own condition is not measured here.
bool charmModeStopsPrevention(const CardFace &face, const QStringList *chosen = nullptr);

} // namespace rules

#endif
