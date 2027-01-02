// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_LAND_PLAY_STATIC_H
#define COCKATRICE_RULES_LAND_PLAY_STATIC_H

#include "card_script.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QMap>
#include <QString>
#include <QStringList>
#include <optional>

namespace rules
{

/**
 * A continuous static that changes how many lands a player may play each turn:
 * `S:Mode$ Continuous | Affected$ You|Player|Opponent | AdjustLandPlays$ <N>|Unlimited`.
 *
 * A player's land plays per turn are 1 plus the sum of the statics that affect them, or unlimited when one says so.
 * `S:Mode$ CantPlayLand | Player$ You|Player|Opponent` (no Player$ means every player) forbids land plays instead and
 * wins over any extra plays. `Player$ Player.IsRemembered` names the players an Effect remembered (only an Effect
 * hosting the line reads it, see @ref forEffect). A `ValidCard$` (a set, a chosen name) or `Origin$` leaves it manual.
 * A condition (`IsPresent$`, `CheckSVar$`, ...) is carried: the server judges it from the board each time it counts
 * the plays. `EffectZone$ Command` marks a line that applies from the command zone (a conspiracy), not the battlefield.
 * Lines with a dynamic amount (an SVar name), an `Affected$` that is not a bare player word, or other continuous
 * effects stay unsupported and keep a specific reason.
 */
struct LandPlayStatic
{
    bool present = false;
    bool unlimited = false;
    bool forbids = false; ///< `Mode$ CantPlayLand | Player$ You|Player|Opponent`: the plays drop to none
    int extra = 0;        ///< additional plays; ignored when unlimited
    /// `AdjustLandPlays$ Z` with `Z:Count$ChosenNumber` (Nahiri's Lithoforming): the extra plays are the number the
    /// hosting Effect stamped with `SetChosenNumber$`. Read only where the SVars are given (@ref forEffect).
    bool chosenAmount = false;
    /// `Origin$ <zone>`: the line forbids plays only from that zone (empty: from every zone). The word is a Forge zone
    /// word ("Hand", "Graveyard", "Exile", "Library", "Battlefield", "Stack", "Command"; `All` is every zone). Read
    /// where the zone a card is played from is known (the land-play notice); a zone-less count does not apply it.
    QString originZone;
    /// `EffectZone$ Command`: the static applies from the command zone (a conspiracy), not from the battlefield.
    bool commandZone = false;
    /// `Player$ Player.IsRemembered`: only the players the hosting Effect remembered (read by @ref forEffect; a
    /// printed line keeps its reason).
    bool rememberedPlayer = false;
    /// `ValidCard$ Card.NamedCard` (Conjurer's Ban): only the lands with the name the hosting Effect's spell chose are
    /// forbidden. Read by @ref forEffect; a printed line keeps its reason. @ref namedCard is the selector the played
    /// land is matched against, with the chosen name supplied by the Effect.
    bool namedCardOnly = false;
    ValidSelector namedCard;
    /// `ValidCard$ Land.nonBasic+sharesNameWith NonToken` (Cornered Market): the forbid names only the lands this
    /// selector matches, judged against the land being played (a board-dependent test such as a shared name). A play
    /// with no card to judge, or an answer the facts can't give, never forbids.
    bool filtered = false;
    ValidSelector playedFilter;
    ValidSelector::PlayerTerm target;
    /// `...attackedWithCreaturesThisTurn` in the Player$/Affected$ term: the player must have declared an attack
    /// with a creature this turn. The shared PlayerTerm reader keeps to the player words, so this static takes the
    /// property off the text itself and enforces it in @ref affects.
    bool attackedWithCreaturesThisTurn = false;
    StaticCondition condition; ///< a gate (`IsPresent$`, `CheckSVar$`, ...): the static applies only while it holds
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }

    /// Whether the static changes the plays of the player it is controlled by (@p isController) or of another one.
    /// @p moreLands: for a `withMoreLandsThanYou` Player$, whether that player controls more lands than the static's
    /// controller (unset: the board can't be read). An unreadable count never restricts. @p isRememberedPlayer: for a
    /// `Player.IsRemembered` line, whether that player is one the hosting Effect remembered.
    /// @p attackedWithCreatures: for an `attackedWithCreaturesThisTurn` term, whether that player declared an attack
    /// with a creature this turn. @p mostPermanents: for a `withMostPermanentInPlay` Player$, whether that player
    /// controls more permanents than each other player (unset: the board can't be read).
    [[nodiscard]] bool affects(bool isController,
                               std::optional<bool> moreLands = std::nullopt,
                               bool isRememberedPlayer = false,
                               bool attackedWithCreatures = false,
                               std::optional<bool> mostPermanents = std::nullopt) const
    {
        return (!rememberedPlayer || isRememberedPlayer) && target.allows(isController) &&
               target.moreLands(moreLands) == Match::Yes && target.mostPermanentsMatch(mostPermanents) == Match::Yes &&
               (!attackedWithCreaturesThisTurn || attackedWithCreatures);
    }

    /// Whether a forbid applies to a play from @p fromZone, a Forge zone word ("Hand", "Graveyard", ...): one without
    /// an `Origin$` applies to every zone, and an origin-scoped one only when the zone is known and matches.
    [[nodiscard]] bool appliesFrom(const QString &fromZone) const
    {
        return originZone.isEmpty() || (!fromZone.isEmpty() && fromZone.compare(originZone, Qt::CaseInsensitive) == 0);
    }

    /// Lines without `AdjustLandPlays$` are not this static (present false).
    /// @p svars: the SVars of the face the line comes from, to read an amount SVar naming `Count$ChosenNumber`.
    static LandPlayStatic parse(const ScriptAbility &ability, const QMap<QString, QString> *svars = nullptr);

    /// The line as an Effect hosts it: a `Player$ Player.IsRemembered` is read from the Effect's remembered players
    /// instead of keeping its reason (the Effect supplies them).
    [[nodiscard]] static LandPlayStatic forEffect(const ScriptAbility &ability,
                                                  const QMap<QString, QString> *svars = nullptr);

private:
    static LandPlayStatic parseForbid(const ScriptAbility &ability, bool forEffect = false);
    static LandPlayStatic parseImpl(const ScriptAbility &ability, const QMap<QString, QString> *svars, bool forEffect);
};

} // namespace rules

#endif
