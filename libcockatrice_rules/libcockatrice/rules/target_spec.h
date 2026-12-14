#ifndef COCKATRICE_RULES_TARGET_SPEC_H
#define COCKATRICE_RULES_TARGET_SPEC_H

#include "valid_selector.h"

#include <QString>
#include <QStringList>

namespace rules
{

/**
 * A `ValidTgts$` expression split into the players and the cards it allows, e.g. `Any`,
 * `Player`, `Opponent`, `Creature,Player`, `Creature.OppCtrl`. `Any` is any player plus a
 * creature, planeswalker or battle. Player terms other than `Player`, `Opponent`,
 * `Player.Opponent`, `Player.Other` and `Player.Opponent+Active` are unsupported, as is anything the card selector
 * can't evaluate.
 */
struct TargetSpec
{
    enum Players
    {
        None,
        Any,
        OpponentsOnly,
    };
    Players players = None;
    /// `Player.Opponent+Active`: the targeted player must also be the one whose turn it is.
    bool activeOnly = false;
    bool hasCards = false;
    ValidSelector cards;
    /// The terms that allow cards, as written (`Any` included).
    QStringList cardTerms;
    /// Parts the server can't evaluate, e.g. `Player.!CardOwner` or `cmcLE3`.
    QStringList unsupported;

    static TargetSpec parse(const QString &text, bool allowX = false);

    [[nodiscard]] bool isSupported() const
    {
        return unsupported.isEmpty();
    }
};

/**
 * `TargetType$` of a Counter link: which stack objects the effect may target, written as a comma list of `Spell`,
 * `Activated` and `Triggered` (CR 701.6a). The dotted forms (`Spell.nonCreature`, `Activated.YouDontCtrl`) and any other
 * word are listed in `unsupported`, so the link stays manual.
 */
struct CounterKinds
{
    bool spell = false;
    bool activated = false;
    bool triggered = false;
    QStringList unsupported;

    static CounterKinds parse(const QString &text);

    [[nodiscard]] bool isSupported() const
    {
        return unsupported.isEmpty() && (spell || activated || triggered);
    }
};

} // namespace rules

#endif
