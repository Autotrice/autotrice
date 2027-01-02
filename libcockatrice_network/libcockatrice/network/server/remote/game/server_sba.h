#ifndef SERVER_SBA_H
#define SERVER_SBA_H

#include <QHash>
#include <QList>
#include <QPair>
#include <QSet>
#include <QString>

class GameEventStorage;
class Server_Card;
class Server_Game;

namespace rules
{
class CardScriptLibrary;
}

/**
 * One advisory state-based action the board calls for (docs/rules-design-approach.md, "2. Advise, don't block").
 * The server only reports these; the players carry them out by hand.
 */
struct SbaFinding
{
    enum Kind
    {
        LegendRule,     ///< a player controls two or more legendary permanents with the same name
        ZeroToughness,  ///< a creature's computed toughness is 0 or less
        UnattachedAura, ///< an Aura on the battlefield is attached to nothing
        CounterCancel,  ///< a card has both +1/+1 and -1/-1 counters; amount of each would cancel
        SagaFinished,   ///< a Saga has all its chapters reached and none waiting on the stack; amount is the chapter
                        ///< count
        More,           ///< the findings past the cap: amount of them were left out
    };
    Kind kind = LegendRule;
    int playerId = -1;  ///< the controller of the cards; -1 for More
    QList<int> cardIds; ///< the cards involved, in table order (empty for More)
    /// CounterCancel: min(+1/+1, -1/-1); More: how many findings were left out; UnattachedAura: 1 when what it is
    /// attached to has protection from it (the server moves that Aura), 0 otherwise.
    int amount = 0;
    QString reason; ///< short human-readable description

    bool operator==(const SbaFinding &other) const
    {
        return kind == other.kind && playerId == other.playerId && cardIds == other.cardIds && amount == other.amount;
    }
};

/// The most findings computeAdvisorySbas returns before one More entry stands in for the rest.
constexpr int SBA_FINDING_CAP = 25;

/**
 * Checks the live board for advisory state-based actions (docs/forge-rules.md, "State-based actions")
 * and returns what it finds, deduplicated and capped at SBA_FINDING_CAP plus one More entry. It reads the
 * board fresh on every call, keeps no state and changes nothing.
 *
 * - Legend rule: two or more face-up Legendary permanents with the same name under one controller. Not
 *   checked at all while any face-up permanent has an `IgnoreLegendRule` static.
 * - Zero toughness: a face-up creature whose P/T, as recomputePtStatics (or a player) last set it, has a
 *   toughness of 0 or less. Cards without an integer P/T are skipped. A card without a script counts as a
 *   creature when it has a P/T, as serverrules::factsOf treats it.
 * - Unattached Aura: a face-up Aura on the battlefield with no parent card. Auras that enchant a player
 *   (Curses) are skipped, since the table can't attach a card to a player.
 * - Counter cancellation: a face-up card with both named +1/+1 and -1/-1 counters. Reported only.
 * - Saga finished: a face-up Saga with as many lore counters as chapters and none of its chapters on the stack.
 *
 * Face-down cards are ignored. The legend and Aura checks skip cards without a script, and every check
 * that needs card types is skipped while a face-up static changes types, since the types the server
 * reads may then be wrong.
 */
QList<SbaFinding> computeAdvisorySbas(Server_Game *game, const rules::CardScriptLibrary &library);

/// The most notices runAdvisorySbas sends for one command, before one "N more" notice stands in for the rest.
constexpr int SBA_NOTICE_CAP = 10;

/// A creature's marked damage and toughness as the last state-based pass saw them, and the zone-change count that says
/// which object had them (CR 400.7).
struct SbaSeenDamage
{
    int zoneChanges = 0;
    int damage = 0;
    int toughness = 0;

    bool operator==(const SbaSeenDamage &other) const = default;
};

/// What runAdvisorySbas remembers between commands, kept by Server_Game.
struct SbaState
{
    /// Findings already announced, so a standing one is announced once. Dropped when the board no longer has it.
    QSet<QString> notified;
    /// Zero-toughness creatures a player undid the move of, as "player:card:P/T"; not moved again until their P/T
    /// changes. Also Auras whose move for protection was undone (protectedAuraKey), until they are no longer illegal
    /// there.
    QSet<QString> declined;
    /// +1/+1 / -1/-1 cancellations a player undid, as "player:card:plus:minus"; not redone until the counts change.
    QSet<QString> declinedCancels;
    /// Serials of cards whose P/T recomputePtStatics could not fully work out (filled by
    /// Server_Game::recomputeStatics). Keyed by Server_Card::getSerial(), never by address (#4660).
    QSet<quintptr> ptUncertain;
    /// Creatures with marked damage as the last pass saw them: card -> (damage, toughness). Every trusted creature is
    /// listed, with 0 damage too. A creature dies for lethal damage here only when it was not lethal under its old
    /// toughness (so the damage step that dealt the damage already handled it) and either its damage is unchanged or
    /// the newest resolve record's Damage steps account for the change. Damage a player set by hand is never acted on.
    /// Keyed by Server_Card::getSerial(), not by address; it counts only for the same object (zoneChanges).
    QHash<quintptr, SbaSeenDamage> damageSeen;
    /// A print of the newest resolve record the last pass saw, so its damage steps count as new only once.
    QString recordSeen;
    /// Battlefield cards that had a loyalty counter above 0 when the last pass ended: serial -> zone-change count.
    /// A planeswalker is put into the graveyard for 0 loyalty only when it is listed here, so one whose loyalty
    /// the server never tracked (a manual card, or one a player placed without counters) is left alone. One that left
    /// and came back since is a new object (CR 400.7): it goes only when it is known to enter with no loyalty
    /// (entersWithNoLoyalty), never because of the counters the old one had.
    QHash<quintptr, int> loyaltySeen;
};

/**
 * Why the server can't trust @p card's P/T enough to move it for zero toughness, or an empty string when it can.
 * Trusted only when the card is fully covered by the server (serverrules::faceFullyAutomated), a player did not set
 * its P/T by hand, the last P/T recompute could work it out, its printed P/T is plain numbers, and its script has
 * nothing the server does not model that sets or changes P/T: enters-as-a-copy and other ETB replacements, enters
 * with counters, levels, mutate, a copy or P/T-setting effect. Anything unsure is not trusted.
 */
QString ptUntrustedReason(const rules::CardScriptLibrary &library, const Server_Card *card, const SbaState &state);

/**
 * Run after a command and its statics recompute (Server_Game::applyAdvisorySbas). Does nothing unless the game
 * automates card effects. Zero toughness: each creature whose P/T the server can trust (ptUntrustedReason empty)
 * goes to its owner's graveyard, through the normal move path so dies triggers are offered, as one undo unit (a
 * ResolveRecord pushed on the game's resolve history, undone with Command_UndoResolve). With @p afterUndo the
 * creatures present now are not moved again until their P/T changes. Then notices SBA_LEGEND_RULE,
 * SBA_ZERO_TOUGHNESS and SBA_UNATTACHED_AURA go out for findings not announced before: at most SBA_NOTICE_CAP per
 * command, then one notice with card_id -1 and the number left out. Counter cancellation has no notice.
 * Lethal damage: a creature the server can trust whose toughness dropped to at or below its unchanged marked damage
 * is destroyed through creaturedamage::applyLethal (indestructible, regeneration and the other refusals keep their
 * LETHAL_DAMAGE notice, once), in the same undo unit as the zero-toughness moves.
 * Zero loyalty (CR 704.5i): a face-up planeswalker that had loyalty counters last pass (SbaState::loyaltySeen) and has
 * none now, however they were lost, goes to its owner's graveyard in the same undo unit, with one LOYALTY_ZERO notice.
 */
void runAdvisorySbas(Server_Game *game, const rules::CardScriptLibrary &library, GameEventStorage &ges, bool afterUndo);

#endif
