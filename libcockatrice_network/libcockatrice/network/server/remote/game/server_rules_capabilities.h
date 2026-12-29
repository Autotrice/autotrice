#ifndef SERVER_RULES_CAPABILITIES_H
#define SERVER_RULES_CAPABILITIES_H

#include <QString>
#include <QtGlobal>
#include <memory>

class Response_CardSupport;
class Server_Card;
class Server_Game;

namespace rules
{
class CardScriptLibrary;
struct CardFace;
struct CardScript;
} // namespace rules

/**
 * What a client can learn about the server's rules automation without probing: the capability bitmask on
 * ServerInfo_Game and the card support verdict behind Command_QueryCardSupport.
 */
namespace serverrules
{

/// Bit positions of ServerInfo_Game.rules_capabilities. A bit is only ever set by the slice that ships the
/// feature, so older servers simply leave it clear. Never renumber.
enum RulesCapability : int
{
    CapForgeScriptsLoaded = 0, ///< a cardsfolder is loaded and not empty
    CapActiveFace = 1,         ///< Server_Card::activeFace, CardToMove.active_face, AttrActiveFace
    CapCreatureDamage = 2,     ///< AttrDamage and lethal-damage notices
    CapValidTargets = 3,       ///< Command_QueryValidTargets
    CapPromptProtocol = 4,     ///< Event_PromptRequest / Command_PromptResponse
    CapCombatModel = 5,        ///< Command_DeclareAttacker / Blocker, Event_CombatChanged
    CapStackOrder = 6,         ///< Event_StackChanged
    CapPriorityPassing = 7,    ///< priority passing
    CapNamedCounters = 8,      ///< counter_type on card counters
    CapManaCosts = 9,          ///< Command_TapForMana and mana cost handling
    CapCardSupportQuery = 10,  ///< Command_QueryCardSupport
    CapTurnStartSteps = 11,    ///< the server untaps (untap step) and draws (draw step) for the active player itself
};

constexpr quint64 capabilityBit(RulesCapability bit)
{
    return quint64(1) << bit;
}

/// The capability mask of a game. @p library is the server's card script library (may be null);
/// @p automateCardEffects is the game's own setting. Features that need card scripts are only offered when the
/// game automates card effects and a non-empty library is loaded.
quint64 rulesCapabilities(const rules::CardScriptLibrary *library, bool automateCardEffects);

/// True when the card face is fully covered by the server: nothing on it vetoes it and every ability and static on it
/// is automated (the AUTOMATED verdict of describeCardSupport, for one face).
bool faceFullyAutomated(const rules::CardFace &face);

/// Fills @p out with the checkSupport verdict for @p cardName. With @p faceName empty a card that has several faces
/// is reported by its least automated face; a name that is one face of a card selects that face. Returns false
/// when @p faceName names no face of the card (out is then NO_SCRIPT). @p tokenScript, when set, is the script of a
/// token on the table (cockatrice-commander#1199): it is judged instead of looking @p cardName up, since a script-made
/// token ("Treasure Token") is no cardsfolder card.
bool describeCardSupport(const rules::CardScriptLibrary *library,
                         const QString &cardName,
                         const QString &faceName,
                         Response_CardSupport &out,
                         std::shared_ptr<const rules::CardScript> tokenScript = nullptr);

/// Appends to @p out the non-mana activated abilities @p card has from statics on the battlefield right now
/// (`AddAbility$`, `GainsAbilitiesOf$` and an Animate's `Abilities$`), each addressed by its `ability_key` and
/// activated from the battlefield. @p activatorId is the player asking (the card's controller for a key to be
/// usable). Each entry is judged like Command_ActivateAbility: `automated` when the key would put a token on the
/// stack, else `reason` says why. Mana abilities are left to Command_TapForMana.
void appendGrantedAbilities(Server_Game *game, int activatorId, const Server_Card *card, Response_CardSupport &out);

/// CAST-OPTION: appends to @p out the cast options @p card has in @p zone for @p askerId (normal cost, printed and
/// granted alternative costs, graveyard keyword costs, permission statics), each with the Command_PayCost key.
void appendCastOptions(Server_Game *game,
                       int askerId,
                       const Server_Card *card,
                       const QString &zone,
                       Response_CardSupport &out);

} // namespace serverrules

#endif
