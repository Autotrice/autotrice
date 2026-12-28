// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_LIFE_STATIC_H
#define COCKATRICE_RULES_LIFE_STATIC_H

#include "card_script.h"

#include <QStringList>

namespace rules
{

/// What a life payment is for: a `CantPayLife` static's `ValidCause$` / `ForCost$` is judged against it.
enum class LifePayment
{
    Any,         ///< the caller does not say: a CantPayLife that covers the player applies
    NotACost,    ///< not a spell or ability cost (a shockland's "pay 2 life or it enters tapped" choice)
    Spell,       ///< a spell's cost
    Activated,   ///< an activated ability's cost that is not a mana ability
    ManaAbility, ///< a mana ability's cost
};

/// `Mode$ CantChangeLife / CantGainLife / CantLoseLife / CantPayLife` (CR 119.4, 119.7, 119.8): which players' life
/// totals a static locks, relative to the static's controller.
struct LifeStatic
{
    enum Players
    {
        You,
        Opponents,
        Everyone
    };

    bool present = false;
    bool stopsGain = false;
    bool stopsLoss = false;
    bool stopsPay = false;     ///< CantPayLife: no life may be paid (the server refuses the cost payments it prices)
    bool payForCost = false;   ///< ForCost$ True: the static stops life paid as a cost
    bool paySpell = false;     ///< ValidCause$ names Spell
    bool payActivated = false; ///< ValidCause$ names Activated (a mana ability is an activated ability too)
    bool payActivatedNotMana = false; ///< ValidCause$ names Activated.!ManaAbility
    Players players = You;
    /// `ValidPlayer$ Player.EnchantedBy`: the player the static's source enchants (a Curse attached to a player).
    /// Judged beside @ref players: the source must enchant @p player.
    bool enchantedBy = false;
    /// `ValidPlayer$ Player.IsRemembered`: the players the hosting Effect remembered. A printed line has no such set,
    /// so the printed reader refuses it; the Effect-hosted reader accepts it where the link remembers players.
    bool rememberedPlayer = false;
    QStringList reasons; ///< why the static stays manual

    [[nodiscard]] bool supported() const
    {
        return present && reasons.isEmpty();
    }
    /// Whether this static stops a life payment made for @p payment (CR 119.4, 119.8).
    [[nodiscard]] bool stopsPayment(LifePayment payment) const;
    static LifeStatic parse(const ScriptAbility &ability);
};

} // namespace rules

#endif
