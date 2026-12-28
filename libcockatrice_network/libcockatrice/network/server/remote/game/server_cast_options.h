// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef SERVER_CAST_OPTIONS_H
#define SERVER_CAST_OPTIONS_H

#include <QList>
#include <QString>
#include <libcockatrice/rules/alt_cast_spec.h>

class Server_Card;
class Server_Game;
class Server_Player;

namespace rules
{
class CardScriptLibrary;
}

namespace serverrules
{

/// CAST-OPTION: the one kind of option a cast can use. One list (`castOptionsFor`) feeds CostPayer, the client's
/// card-support answer (Response_CardSupport.alt_costs) and the option stored on the spell for stack-leave rules.
enum class CastOptionKind
{
    Normal,              ///< the card's own cost
    Alternative,         ///< a printed `Mode$ AlternativeCost` or keyword alternative cost
    GrantedAlternative,  ///< an alternative cost another permanent/effect grants (`forOtherSpells`)
    GraveyardKeyword,    ///< Flashback / Escape / Jump-start / Retrace / Beam me up (printed or granted)
    Permission,          ///< a play permission static: MayPlay, without paying, an alternative mana cost or cast mode
};

QString castOptionKindName(CastOptionKind kind);

struct CastOption
{
    QString key; ///< stable id the client sends back as Command_PayCost.cast_option
    CastOptionKind kind = CastOptionKind::Normal;
    QString text;     ///< display label
    QString costText; ///< cost as written / plain mana
    bool automated = true;
    QString reason;   ///< why not automated (when automated is false)
    bool available = true; ///< holds right now (zone, condition, card filter); false options are listed but not chosen
    QString zone;     ///< origin zone the option was listed for

    // Alternative (printed or granted)
    rules::AlternativeCostStatic alt;
    int index = -1;      ///< index among printed (AlternativeCostStatic::forSpell) or granted costs
    bool forOtherSpells = false;
    bool cleave = false; ///< the second SP line's Cleave cost (listed after the printed alternative costs)

    // Graveyard keyword
    rules::AltCastSpec spec;
    bool grantedKeyword = false; ///< granted (Underworld Breach, a Pump) rather than printed

    // Permission static / grant
    bool free = false; ///< MayPlayWithoutManaCost$ True
    bool priceOnly = false; ///< MayPlayDontGrantZonePermissions$ True: only a price, never picked unnamed
    QString altMana;   ///< MayPlayAltManaCost$ plain mana
    QString castMode;  ///< ValidSA$ Spell.<mode>
    bool plainPermission = false;
    bool exileAfter = false;
    int sourcePlayerId = -1;
    int sourceCardId = -1;
    QString sourceZone;

    // What happens when the spell leaves the stack
    bool exilesOnLeave = false;
    QString leaveReason; ///< reason announced with ALT_CAST_EXILED
};

/// The one list of cast options @p card has in @p zone for @p caster (the zone is the card's own zone, or the zone it
/// was cast from while it is on the stack). Empty for a non-spell, a face-down card or with automation off.
QList<CastOption> castOptionsFor(Server_Game *game,
                                 const rules::CardScriptLibrary &library,
                                 const Server_Player *caster,
                                 const Server_Card *card,
                                 const QString &zone = QString());

/// The options the play-permission statics and stored grants give @p card in @p zone (implemented in
/// server_play_permissions.cpp, which owns the permission book).
QList<CastOption> castPermissionOptions(Server_Game *game,
                                        const rules::CardScriptLibrary &library,
                                        const Server_Player *caster,
                                        const Server_Card *card,
                                        const QString &zone);

/// Records the default cast option on @p card just put on the stack from @p origin by a cast route that does not
/// name one (manual move, Play effect). The option is chosen when only one is possible (or the normal cost when it
/// is among them); every route leaves a non-empty option on the spell.
QString storeDefaultCastOption(Server_Game *game,
                               const rules::CardScriptLibrary *library,
                               const Server_Player *caster,
                               Server_Card *card,
                               const QString &origin);

} // namespace serverrules

#endif
