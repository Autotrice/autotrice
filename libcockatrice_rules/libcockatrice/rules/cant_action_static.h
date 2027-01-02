// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CANT_ACTION_STATIC_H
#define COCKATRICE_RULES_CANT_ACTION_STATIC_H

#include "card_script.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QStringList>

namespace rules
{

/**
 * CANT-ACTION: the non-combat `Mode$ Cant*` statics that stop an action instead of a target, a cast or an activation:
 *   `Mode$ CantDraw | ValidPlayer$ You|Player|Opponent | DrawLimit$ N | EffectZone$ <zone>`
 *   `Mode$ CantSacrifice | ValidCard$ <sel> | ValidCause$ Spell,Activated|... | ForCost$ True|False`
 *   `Mode$ CantPutCounter | ValidCard$ <sel> | CounterType$ <forge names> | ValidPlayer$ <who>`
 *   `Mode$ IgnoreLegendRule | ValidCard$ <sel> | IsPresent$ <sel> | PresentCompare$ <cmp>`
 * Pure parse; the server reads the board each time the action would happen, so nothing is stored and the restriction
 * ends when the static's source leaves. A param, zone, selector or condition it can't read is a reason and the static
 * does nothing.
 */

/// `Mode$ CantDraw | ValidPlayer$ ... | DrawLimit$ N`: the named players draw at most N cards each turn (none without
/// DrawLimit$).
struct CantDrawStatic
{
    bool present = false;
    ValidSelector::PlayerWord who =
        ValidSelector::PlayerWord::Player; ///< ValidPlayer$, relative to the static's controller
    /// DrawLimit$ N: how many cards a named player may draw each turn. 0 (no DrawLimit$) means none at all.
    int drawLimit = 0;
    /// `EffectZone$ Command`: only an Effect (which lives in the command zone) applies it; on a printed card it never
    /// does. Any other zone is a reason.
    bool commandZone = false;
    StaticCondition condition;
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }
    /// Whether the static names @p playerIsController's player.
    [[nodiscard]] bool affects(bool playerIsController) const
    {
        using W = ValidSelector::PlayerWord;
        return who == W::Player || (who == W::You && playerIsController) || (who == W::Opponent && !playerIsController);
    }
    static CantDrawStatic parse(const ScriptAbility &ability);
};

/// `Mode$ DrawFromBottom | ValidPlayer$ ...`: the named players draw from the bottom of their library instead of the
/// top. Pure parse; the server reads the board each time a card is drawn, so nothing is stored and the rule ends when
/// the static's source leaves.
struct DrawFromBottomStatic
{
    bool present = false;
    ValidSelector::PlayerWord who =
        ValidSelector::PlayerWord::Player; ///< ValidPlayer$, relative to the static's controller
    StaticCondition condition;
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }
    /// Whether the static names @p playerIsController's player.
    [[nodiscard]] bool affects(bool playerIsController) const
    {
        using W = ValidSelector::PlayerWord;
        return who == W::Player || (who == W::You && playerIsController) || (who == W::Opponent && !playerIsController);
    }
    static DrawFromBottomStatic parse(const ScriptAbility &ability);
};

/// `Mode$ CantBecomeMonarch | ValidPlayer$ You|Opponent|Player`: the named players can't become the monarch
/// (CR 724). The server refuses the designation when it would be given to one of them.
struct CantBecomeMonarchStatic
{
    bool present = false;
    ValidSelector::PlayerWord who = ValidSelector::PlayerWord::Player; ///< relative to the static's controller
    StaticCondition condition;
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }
    /// Whether the static names a player who is (@p playerIsController) the static's controller or not.
    [[nodiscard]] bool affects(bool playerIsController) const
    {
        using W = ValidSelector::PlayerWord;
        return who == W::Player || (who == W::You && playerIsController) || (who == W::Opponent && !playerIsController);
    }
    static CantBecomeMonarchStatic parse(const ScriptAbility &ability);
};

/// `Mode$ CantBeCopied | ValidCard$ Card.Self | EffectZone$ Stack`: "this spell can't be copied". The server leaves the
/// spell out of any copy effect while it is on the stack. Only the self-on-the-stack form is read.
struct CantBeCopiedStatic
{
    bool present = false;
    StaticCondition condition;
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }
    static CantBeCopiedStatic parse(const ScriptAbility &ability);
};

/// `Mode$ CantDiscard | ValidPlayer$ ... | ValidCause$ SpellAbility.OppCtrl | ForCost$ False`: the named players
/// can't be made to discard by a spell or ability an opponent of the static's controller controls. Only an effect's
/// discard is read (`ForCost$ False` is required), so a static that would also stop a cost stays manual.
struct CantDiscardStatic
{
    bool present = false;
    ValidSelector::PlayerWord who = ValidSelector::PlayerWord::Player; ///< relative to the static's controller
    /// `ValidCause$ SpellAbility.OppCtrl`: only a cause controlled by an opponent of the static's controller.
    bool causeOpponent = false;
    StaticCondition condition;
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }
    /// Whether the static names a player who is (@p playerIsController) the static's controller or not.
    [[nodiscard]] bool affects(bool playerIsController) const
    {
        using W = ValidSelector::PlayerWord;
        return who == W::Player || (who == W::You && playerIsController) || (who == W::Opponent && !playerIsController);
    }
    static CantDiscardStatic parse(const ScriptAbility &ability);
};

/// `Mode$ CantSacrifice | ValidCard$ ... | ValidCause$ ... | ForCost$ True|False`: the matching permanents can't be
/// sacrificed. `Mode$ CantExile` (same shape, `exile` set) stops an exile instead; it reads only the
/// `ValidCause$ Triggered.YouCtrl | ForCost$ False` form.
struct CantSacrificeStatic
{
    /// Which sacrifices the static stops.
    enum class Cause
    {
        Any,     ///< every sacrifice
        ForCost, ///< `ForCost$ True` or `ValidCause$ Spell,Activated`: a sacrifice paid as a cost
        NotCost, ///< `ForCost$ False`: a sacrifice an effect makes
    };

    bool present = false;
    ValidSelector card;   ///< ValidCard$: what can't be sacrificed
    bool hasCard = false; ///< no ValidCard$ means any permanent
    Cause cause = Cause::Any;
    /// `ValidCause$ SpellAbility.OppCtrl`: only a sacrifice caused by an opponent's spell or ability. The server
    /// compares the causing player with the static's controller.
    bool causeOpponent = false;
    /// `ValidCause$ Triggered.YouCtrl`: only a sacrifice or exile a triggered ability the static's controller controls
    /// causes (never a cost).
    bool causeTriggered = false;
    bool exile = false; ///< `Mode$ CantExile`
    StaticCondition condition;
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }
    static CantSacrificeStatic parse(const ScriptAbility &ability);
};

/// `Mode$ CantPhaseIn|CantPhaseOut | ValidCard$ ...`: the matching cards can't phase in or out. A card being phased
/// in is already phased out, so `phasedOutPermanent` only restates that and `phasedOutIsRemembered` is `IsRemembered`.
struct CantPhaseStatic
{
    bool present = false;
    bool phaseOut = false; ///< CantPhaseOut; false is CantPhaseIn
    ValidSelector card;    ///< ValidCard$: which cards can't phase; absent means every card
    bool hasCard = false;
    StaticCondition condition;
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }
    static CantPhaseStatic parse(const ScriptAbility &ability);
};

/// `Mode$ CantPutCounter | ValidCard$ ... | CounterType$ ... | ValidPlayer$ ...`: counters can't be put on the matching
/// permanents (or, with ValidPlayer$, on the named players).
struct CantPutCounterStatic
{
    bool present = false;
    ValidSelector card; ///< ValidCard$: which permanents refuse counters
    bool hasCard = false;
    ValidSelector::PlayerWord who = ValidSelector::PlayerWord::None; ///< ValidPlayer$: player counters (poison, ...)
    bool hasPlayer = false;
    /// `ValidPlayer$ Player.IsRemembered`: the players the hosting Effect remembered (read where the Effect's held
    /// set is known; a printed line has none).
    bool rememberedPlayer = false;
    /// `CounterType$`: Forge counter names (P1P1, M1M1, POISON, ...), lower case; empty means every kind.
    QStringList counterTypes;
    StaticCondition condition;
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }
    /// Whether a counter of @p counterType (any spelling the server uses) is stopped.
    [[nodiscard]] bool stopsCounter(const QString &counterType) const;
    static CantPutCounterStatic parse(const ScriptAbility &ability);
};

/// `Mode$ IgnoreLegendRule | ValidCard$ ... | IsPresent$ ... | PresentCompare$ ...`: the legend rule doesn't apply to
/// the matching permanents (while the condition holds).
struct IgnoreLegendRuleStatic
{
    bool present = false;
    ValidSelector card; ///< ValidCard$: exempt permanents; absent means every permanent
    bool hasCard = false;
    StaticCondition condition;
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }
    static IgnoreLegendRuleStatic parse(const ScriptAbility &ability);
};

/// A card-gated `Mode$ ...<modeName>... | ValidCard$ <sel>` static (e.g. `CantCrew`, `CantTransform`) that may appear
/// alone or inside a comma-separated mode list.
struct CantModeCardStatic
{
    bool present = false;
    ValidSelector card;
    StaticCondition condition;

    static CantModeCardStatic parse(const ScriptAbility &ability, QLatin1String modeName);
};

/// Forge counter name -> the name the server stores counters under (lower case): `P1P1`/`M1M1` and their long forms
/// become `+1/+1`/`-1/-1`, everything else is just case-folded. Matches Server_Card::normalizeCounterType.
QString normalizedCounterName(const QString &forgeName);

} // namespace rules

#endif
