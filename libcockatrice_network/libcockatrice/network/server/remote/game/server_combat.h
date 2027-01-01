#ifndef SERVER_COMBAT_H
#define SERVER_COMBAT_H

#include "server_card_effects.h"
#include "server_effect_statics.h"

#include <QList>
#include <QMap>
#include <QPair>
#include <QPointer>
#include <QSet>
#include <QString>
#include <QStringList>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <memory>

class Command_ConfirmCombat;
class Command_DeclareAttacker;
class Command_DealCombatDamage;
class Command_DeclareBlocker;
class GameEventStorage;
class PromptCursor;
class Response_CombatDamagePlan;
class Server_Game;
class Server_Player;
class ServerInfo_Combat;

namespace rules
{
class CardScriptLibrary;
}
class Server_Card;
struct PendingResolve;
struct ResolveRecord;

/// A RemoveKeyword$ walk is judging its lines: a card read now still shows the keywords it may be about to lose.
bool keywordRemovalWalkActive();

/// The keywords (K: lines) of the card's own face, plus those granted until end of turn (Pump/PumpAll) and those
/// granted by continuous statics on the battlefield (computed from the board on each call, only in an automated
/// game). Script-less tokens are unseen; face-down cards have none. When @p unknown is given it is set if a
/// static grant or selector could not be evaluated, so the list may be incomplete. @p uncertain gets the keywords that
/// is about: each may or may not be there, listed or not. A caller that asks about one keyword reads this instead of
/// @p unknown, so a doubt about another keyword doesn't stop it.
/// The keywords a face-down permanent has before anything is granted to it (CR 708.2a): none of its hidden face's,
/// only the ward {2} of one cloaked or cast for its disguise cost (CR 701.58a, 702.168a). Empty off the battlefield.
QStringList faceDownBaseKeywords(const Server_Card *card);
/// Whether @p card's own face has Disguise, hidden or not. Asked once, as a face-down spell becomes a permanent; what
/// it says is hidden, so nothing else may read it from a face-down permanent.
bool hasDisguise(const rules::CardScriptLibrary &library, const Server_Card *card);

QStringList combatKeywordsOf(const rules::CardScriptLibrary &library,
                             const Server_Card *card,
                             bool *unknown = nullptr,
                             QStringList *uncertain = nullptr);

/// One attacking creature and what it attacks. Ids only: the cards stay in the players' zones, so the
/// state can't drift from the board (docs/forge-rules.md, "Drift").
struct CombatAttack
{
    int attackerPlayerId = -1;
    int attackerCardId = -1;
    int defenderPlayerId = -1;
    int defenderCardId = -1;         ///< a planeswalker or battle of the defender, or -1 for the player
    QList<QPair<int, int>> blockers; ///< (player id, card id), in declaration order
    /// Blockers were declared for it. Stays set when they leave combat (rule 509.1h), so the attacker then
    /// deals no combat damage unless it has trample.
    bool blocked = false;
    /// Put onto the battlefield attacking (rule 508.4): never declared as an attacker, so no attack triggers.
    bool enteredAttacking = false;
    /// BANDING (CR 702.22): attackers sharing a non-zero band id attack as one band, formed when attackers are
    /// declared. 0 = not in a band. Blocking one member blocks the whole band.
    int bandId = 0;
    /// BANDING (CR 702.22c): the controller chose not to band this attacker with any other.
    bool declineBanding = false;
    /// Blockers whose declaration named this attacker, rather than being copied to it from a bandmate. Menace is
    /// judged against the member the blocker was declared on (CR 702.22h).
    QList<QPair<int, int>> declaredBlockers;
};

/// Something combat can't check, named after the card it concerns (shown to the players, never enforced).
struct CombatIssue
{
    int playerId = -1;
    int cardId = -1;
    QString reason;
};

/// One block an effect made: @p attacker became blocked (@p blockerCardId is -1 when no creature blocked it)
/// and/or @p blocker blocks it.
struct BlockChange
{
    int attackerPlayerId = -1;
    int attackerCardId = -1;
    int blockerPlayerId = -1;
    int blockerCardId = -1;
    /// Offer AttackerBlocked too: the attacker was not blocked before this change.
    bool becomesBlocked = true;
};

namespace combat
{
using BlockChange = ::BlockChange;
}

/// The combat of the current turn. Pure bookkeeping: it never touches cards and never refuses
/// anything. The commands in the combat namespace do the checking and keep the board in step.
namespace gamestate
{
struct RulesAccess;
}

class CombatState
{
    friend struct gamestate::RulesAccess; // game_state_rules.cpp: whole-state comparison for undo snapshots
private:
    QList<CombatAttack> attacks;
    bool attackersConfirmed_ = false;
    bool blockersConfirmed_ = false;
    QSet<int> blockConfirmedBy_;
    int damageStep_ = 0;
    QSet<QPair<int, int>> dealtFirstStrike_;
    QSet<QPair<int, int>> tappedByDeclare_;
    /// ATTACK-REQ (#4306): the (player id, card id) requirements that were already unmet when the attackers were
    /// confirmed. A creature that became able or required to attack later is not reported, but these stay unmet.
    QSet<QPair<int, int>> attackRequirementsAtConfirm_;
    QList<CombatIssue> issues_;
    QList<QPair<int, int>> attackOffers_;
    QList<QPair<int, int>> blockOffers_;
    /// #2069: block events an effect raised before the blockers were confirmed (Noble Ox entering in the declare
    /// attackers step, Dazzling Beauty before the defender confirms). Confirming the blockers offers the whole combat,
    /// so it skips these to fire each event once: the attackers (player id, card id) that already offered "becomes
    /// blocked", and the (attacker, blocker) pairs that already offered "blocked by" / "blocks". Per combat.
    QSet<QPair<int, int>> effectBlockedOffered_;
    QSet<QPair<QPair<int, int>, QPair<int, int>>> effectBlockPairsOffered_;
    /// (attacker, blocker) pairs whose blocker was put onto the battlefield blocking and never declared: its
    /// "whenever this blocks" never fires (CR 509.3a). Per combat.
    QSet<QPair<QPair<int, int>, QPair<int, int>>> putBlockingPairs_;
    /// KW-NINJUTSU / KW-SNEAK: (payer player id, card id) (an ability token on the activator's stack, or a spell cast
    /// for its Sneak cost) -> (defender player id, defender card id) of the attacker returned to pay for it; the card
    /// put onto the battlefield attacks the same defender. Card ids are only unique per player, so the payer is part of
    /// the key. Per combat, so it clears with it.
    QMap<QPair<int, int>, QPair<int, int>> ninjutsuDefenders_;

public:
    /// The trigger tokens (player id, card id) confirming the attackers offered; unconfirming removes them.
    const QList<QPair<int, int>> &getAttackOffers() const
    {
        return attackOffers_;
    }
    void setAttackOffers(const QList<QPair<int, int>> &offers)
    {
        attackOffers_ = offers;
    }
    /// The trigger tokens (player id, card id) confirming the blockers offered; unconfirming removes them.
    const QList<QPair<int, int>> &getBlockOffers() const
    {
        return blockOffers_;
    }
    void setBlockOffers(const QList<QPair<int, int>> &offers)
    {
        blockOffers_ = offers;
    }
    /// #2069: the block events an effect already offered before the blockers were confirmed.
    bool effectOfferedBlocked(const QPair<int, int> &attacker) const
    {
        return effectBlockedOffered_.contains(attacker);
    }
    bool effectOfferedBlockPair(const QPair<int, int> &attacker, const QPair<int, int> &blocker) const
    {
        return effectBlockPairsOffered_.contains({attacker, blocker});
    }
    void noteEffectOfferedBlocked(const QPair<int, int> &attacker)
    {
        effectBlockedOffered_.insert(attacker);
    }
    void noteEffectOfferedBlockPair(const QPair<int, int> &attacker, const QPair<int, int> &blocker)
    {
        effectBlockPairsOffered_.insert({attacker, blocker});
    }
    bool putOntoBattlefieldBlocking(const QPair<int, int> &attacker, const QPair<int, int> &blocker) const
    {
        return putBlockingPairs_.contains({attacker, blocker});
    }
    void notePutBlocking(const QPair<int, int> &attacker, const QPair<int, int> &blocker)
    {
        putBlockingPairs_.insert({attacker, blocker});
    }
    /// A block taken back: its pair's events may fire again if it is made again, and an attacker left unblocked
    /// may become blocked again (CR 509.3c).
    void forgetEffectOffers(const QPair<int, int> &attacker, const QPair<int, int> &blocker, bool nowUnblocked)
    {
        effectBlockPairsOffered_.remove({attacker, blocker});
        putBlockingPairs_.remove({attacker, blocker});
        if (nowUnblocked) {
            effectBlockedOffered_.remove(attacker);
        }
    }
    /// BANDING: sets each attack's band id (0 = none) in attack order.
    void setBands(const QList<int> &bandOf);
    /// BANDING: clears the band id of an attack left alone in its band.
    void dropLoneBands();
    bool isActive() const
    {
        return !attacks.isEmpty() || attackersConfirmed_ || blockersConfirmed_;
    }
    const QList<CombatAttack> &getAttacks() const
    {
        return attacks;
    }
    bool getAttackersConfirmed() const
    {
        return attackersConfirmed_;
    }
    bool getBlockersConfirmed() const
    {
        return blockersConfirmed_;
    }
    int getDamageStep() const
    {
        return damageStep_;
    }
    /// 0 = nothing dealt yet, 1 = first-strike damage dealt, 2 = regular damage dealt
    void setDamageStep(int step)
    {
        damageStep_ = step;
    }
    /// Creatures (player id, card id) that already dealt their damage in the first-strike step.
    const QSet<QPair<int, int>> &getDealtFirstStrike() const
    {
        return dealtFirstStrike_;
    }
    void setDealtFirstStrike(const QSet<QPair<int, int>> &dealt)
    {
        dealtFirstStrike_ = dealt;
    }
    const QSet<QPair<int, int>> &getTappedByDeclare() const
    {
        return tappedByDeclare_;
    }
    const QMap<QPair<int, int>, QPair<int, int>> &getNinjutsuDefenders() const
    {
        return ninjutsuDefenders_;
    }
    void setNinjutsuDefender(int payerId, int tokenId, int defenderPlayerId, int defenderCardId)
    {
        ninjutsuDefenders_.insert({payerId, tokenId}, {defenderPlayerId, defenderCardId});
    }
    void clearNinjutsuDefender(int payerId, int tokenId)
    {
        ninjutsuDefenders_.remove({payerId, tokenId});
    }
    const CombatAttack *findAttack(int attackerPlayerId, int attackerCardId) const;
    /// Adds the attack, or retargets the one by the same attacker.
    void setAttack(const CombatAttack &attack);
    void setAttackersConfirmed(bool confirmed)
    {
        attackersConfirmed_ = confirmed;
    }
    const QSet<QPair<int, int>> &getAttackRequirementsAtConfirm() const
    {
        return attackRequirementsAtConfirm_;
    }
    void setAttackRequirementsAtConfirm(const QSet<QPair<int, int>> &unmet)
    {
        attackRequirementsAtConfirm_ = unmet;
    }
    void setBlockersConfirmed(bool confirmed)
    {
        blockersConfirmed_ = confirmed;
    }
    /// The defending players who locked their own blockers. getBlockersConfirmed() is set once every
    /// defending player is in it.
    const QSet<int> &getBlockConfirmedBy() const
    {
        return blockConfirmedBy_;
    }
    void setBlockConfirmedBy(int playerId, bool confirmed)
    {
        if (confirmed) {
            blockConfirmedBy_.insert(playerId);
        } else {
            blockConfirmedBy_.remove(playerId);
        }
    }
    /// The players being attacked (directly or through a planeswalker or battle they control).
    QSet<int> defendingPlayers() const;
    const QList<CombatIssue> &getIssues() const
    {
        return issues_;
    }
    void setIssues(const QList<CombatIssue> &issues)
    {
        issues_ = issues;
    }
    /// Replaces the attacks wholesale (undo of a combat damage deal puts back the creatures that died).
    void setAttacks(const QList<CombatAttack> &attacks_)
    {
        attacks = attacks_;
    }
    /// The attack the blocker blocks, or nullptr.
    const CombatAttack *findBlockedAttack(int blockerPlayerId, int blockerCardId) const;
    /// How many blocks the creature uses: a band it blocks counts once (CR 702.22h).
    int blockedAttackCount(int blockerPlayerId, int blockerCardId) const;
    /// How many attacking creatures the creature blocks: every member of a band counts separately (combat damage).
    int blockedCreatureCount(int blockerPlayerId, int blockerCardId) const;
    /// Makes the creature a blocker of the attack, moving it from the attack it blocked before unless
    /// @p keepOthers (a creature that can block additional creatures). When a band is blocked the whole band
    /// gains the blocker; @p changes receives one entry for every attacker whose block changed.
    /// Returns false when the attack doesn't exist.
    bool setBlocker(int attackerPlayerId,
                    int attackerCardId,
                    int blockerPlayerId,
                    int blockerCardId,
                    bool keepOthers = false,
                    QList<BlockChange> *changes = nullptr);
    /// Takes back the block of one attacker only. Returns whether it was blocking it.
    bool removeBlock(int attackerPlayerId, int attackerCardId, int blockerPlayerId, int blockerCardId);
    /// Returns whether the creature was blocking.
    bool removeBlocker(int blockerPlayerId, int blockerCardId);
    void addTappedByDeclare(int playerId, int cardId)
    {
        tappedByDeclare_.insert({playerId, cardId});
    }
    void clearTappedByDeclare()
    {
        tappedByDeclare_.clear();
    }
    /// Each of these returns whether anything changed.
    bool removeAttack(int attackerPlayerId, int attackerCardId);
    /// Forgets a card that left the battlefield: as an attacker, an attacked permanent or a blocker.
    bool removeCard(int playerId, int cardId);
    /// Forgets everything that involves a player who left the game.
    bool removePlayer(int playerId);
    bool clear();
    void fillInfo(ServerInfo_Combat *info) const;
};

/// #3617: the combat as it was when a permanent that took part in it left the battlefield, so an undo can give that
/// permanent its place back.
struct CombatPlace
{
    /// Another creature of the combat: the card and its zone-change count, to find the same object again.
    struct Member
    {
        QPointer<QObject> card;
        int zoneChanges = 0;
    };
    CombatState combat;
    QMap<QPair<int, int>, Member> members; ///< by (player id, card id) in @ref combat
    int serial = 0;                        ///< which combat it was (Server_Game::getCombatSerial)
};

/// SKIP-PHASE: one pending step/phase skip, as COMBAT-UNDO snapshots it (Server_Game::phaseSkipsSnapshot). Kept
/// plain so a combat snapshot can hold it without the game's private rules state.
struct PhaseSkipState
{
    int id = 0;
    int playerId = -1;
    quint32 phaseMask = 0;
    int span = 0;
    bool live = true;
    bool used = false;
};

/// The lasting effects as they are before creatures die, to tell whether an undo that brings those back brings the
/// effects back too (Server_Game::effectsBeforeDeaths).
struct EffectsBeforeDeaths
{
    QList<EndOfTurnBuff> buffs;
    QList<EffectStatic> effects;
    int effectsNextMoment = 0; ///< Server_Game::effectsNextMoment then
    int recordId = -1;         ///< the combat damage they belong to (Server_Game::settleEffectsOfDeal)
};

/// COMBAT-UNDO: what the server's own step changes after a combat damage deal (damage -> end of combat -> second main
/// phase) did, kept with the deal's ResolveRecord so the deal can still be undone. Taken before the first hop; the
/// hops fill in the rest. When something besides the step change happened, `blockedBy` says what and undo refuses.
struct CombatAdvance
{
    struct Flag
    {
        int playerId = -1;
        int cardId = -1;
        int zoneChanges = 0;
    };
    struct KeptPt
    {
        Flag card;
        QString pt;
    };
    struct ExpiredStatic
    {
        int index = 0; ///< place in the list when it was removed (removals in order, so put back in reverse)
        EffectStatic entry;
    };
    int phaseBefore = -1;
    int phaseAfter = -1;
    int momentBefore = 0; ///< Server_Game::nextMomentId before and after the hops
    int momentAfter = 0;
    int activePlayer = -1;
    int turnEpoch = -1;
    int offeredPhases = 0;                  ///< Server_Game::offeredPhasesThisTurn before the hops
    int stopsNotified = 0;                  ///< and stopsNotifiedThisTurn
    QList<PhaseSkipState> phaseSkipsBefore; ///< and the pending phase skips
    CombatState combat;                     ///< the whole combat before the hops
    QList<Flag> attacking;                  ///< permanents that carried the attacking flag before the hops
    CombatState combatWithDied; ///< `combat` with the creatures that died as the combat ended (set by noteDeaths)
    QList<Flag> attackingDied;  ///< those of them that died as the combat ended: their flag comes back with the card
    QList<KeptPt> keptPt;       ///< P/T shown on cards the server could not work out before the hops
    QList<ExpiredStatic> statics;
    QList<EndOfTurnBuff> buffs;
    QString blockedBy; ///< non-empty: undo is refused with this reason
    bool finished = false;
    QString coreBefore, coreAfter;   ///< board, zones, stack and bookkeeping, without what a step change may change
    QString flagsAfter, combatAfter; ///< attacking flags and the combat after the hops
    QString ptAfter;                 ///< derived power/toughness (only compared when no effect expired)
    QMap<int, QString> effectFlagsBefore, effectFlagsAfter; ///< fired/armed state of every effect, by id
    std::shared_ptr<const rules::TurnHistory> historyBefore, historyAfter;
};

namespace combatadvance
{
/// Before the first automatic hop out of the combat damage step: starts the capture when the last resolve is the
/// combat damage deal that put the game here (null otherwise). Marks the deal's snapshot unusable when an earlier
/// capture of it already ended (a hop that was held and finished later).
std::shared_ptr<CombatAdvance> begin(Server_Game *game);
/// After the last hop of one autoPassSteps run: records what the hops left and whether they did only the step change.
void finish(Server_Game *game, CombatAdvance &advance);
/// Records the effects an expiry is about to remove (called by expireEndOfCombatEffects).
void noteExpired(Server_Game *game,
                 CombatAdvance &advance,
                 const QList<int> &staticIds,
                 const QList<EndOfTurnBuff> &buffs);
/// #3229: true when @p deaths, the state-based actions right after the hops, can become part of @p record, the damage
/// or the resolve the hops followed, so that one undo takes back both.
bool canJoin(const ResolveRecord &record, const ResolveRecord &deaths);
/// After @p deaths joined the record: the capture then describes the game after them.
void noteDeaths(Server_Game *game, CombatAdvance &advance, const ResolveRecord &deaths);
/// The reason the deal can't be undone after the hops (empty: it can). Changes nothing.
QString check(Server_Game *game, const CombatAdvance &advance);
/// Puts the game back as it was before the hops: phase, combat, attacking flags, expired effects.
void apply(Server_Game *game, const CombatAdvance &advance, GameEventStorage &ges);
/// After apply, once the undo put the creatures of noteDeaths back on the battlefield: puts them back into the combat.
/// @p restored maps (controller id, card id before) to the id a card has now.
void putDiedBack(Server_Game *game,
                 const CombatAdvance &advance,
                 const QMap<QPair<int, int>, int> &restored,
                 GameEventStorage &ges);
} // namespace combatadvance

/// Combat commands and the hooks that keep the combat state in step with the board. Every function
/// that changes the state sends an Event_CombatChanged snapshot through @p ges.
namespace combat
{
/// First and last phase (inclusive) in which a combat state lives: declare attackers .. end of combat.
constexpr int FIRST_PHASE = 5;
constexpr int LAST_PHASE = 8;
constexpr int DECLARE_ATTACKERS_PHASE = 5;
constexpr int DECLARE_BLOCKERS_PHASE = 6;

/// Both return the reason the command was refused, or an empty string when it ran. A refusal changes
/// nothing. @p cardName is set to the creature's name for the notice.
QString declareAttacker(Server_Game *game,
                        Server_Player *player,
                        const rules::CardScriptLibrary &library,
                        const Command_DeclareAttacker &cmd,
                        GameEventStorage &ges,
                        QString &cardName);
QString declareBlocker(Server_Game *game,
                       Server_Player *player,
                       const rules::CardScriptLibrary &library,
                       const Command_DeclareBlocker &cmd,
                       GameEventStorage &ges,
                       QString &cardName);
QString confirmCombat(Server_Game *game,
                      Server_Player *player,
                      const rules::CardScriptLibrary &library,
                      const Command_ConfirmCombat &cmd,
                      GameEventStorage &ges);

void sendChanged(Server_Game *game, GameEventStorage &ges);
/// How many creatures @p card can block: one, plus what `CanBlockAmount$` statics add; `CanBlockAny$` is unlimited.
int blockCapacity(Server_Game *game, const rules::CardScriptLibrary &library, const Server_Card *card);
/// Offers the Mode$ AttackerBlocked / AttackerBlockedByCreature / AttackerUnblocked / Blocks triggers: of the
/// whole combat when @p changes is empty (the blockers were confirmed), or of the @p changes an effect made.
void offerBlockTriggers(Server_Game *game,
                        const rules::CardScriptLibrary &library,
                        GameEventStorage &ges,
                        const QList<BlockChange> &changes = {},
                        QList<QPair<int, int>> *offered = nullptr);
/// A token (or other permanent) put onto the battlefield attacking (rule 508.4): joins the combat as attacking
/// the player (and their planeswalker or battle, or -1), flagged so it never counts as a declared attacker.
/// Returns the name of what it attacks, or an empty string when the defender is gone (nothing changes).
QString enterAttacking(Server_Game *game,
                       GameEventStorage &ges,
                       Server_Player *owner,
                       Server_Card *token,
                       int defenderPlayerId,
                       int defenderCardId);
/// A card left the battlefield, or a hand edit took it out of combat as an attacker (@p asAttackerOnly).
void cardLeft(Server_Game *game, GameEventStorage &ges, int playerId, int cardId, bool asAttackerOnly = false);
/// The combat @p card (on the battlefield of @p playerId) takes part in, as an attacker, a blocker or what is attacked;
/// null when it doesn't.
std::shared_ptr<const CombatPlace> placeOf(Server_Game *game, int playerId, const Server_Card *card);
/// An undo put @p card back on the battlefield of @p playerId, where it had the id @p oldCardId: it attacks, blocks or
/// is attacked again as in @p place. When that combat is over, it is no longer attacking.
void putBack(Server_Game *game,
             GameEventStorage &ges,
             const CombatPlace &place,
             int playerId,
             int oldCardId,
             const Server_Card *card);
void playerLeft(Server_Game *game, GameEventStorage &ges, int playerId);
/// An effect removes one creature from combat (rule 506.4): it stops attacking and stops blocking, and what it
/// was blocking stays blocked unless @p unblockSoleBlocked and it was the only blocker. Unlike cardLeft(), attacks
/// aimed at it as a planeswalker stay. Returns whether it was in combat; the caller snapshots the state for undo.
bool removeFromCombat(Server_Game *game, GameEventStorage &ges, int playerId, int cardId, bool unblockSoleBlocked);
/// Ends the combat: forgets it, clears every attacking flag (declared or set by hand) and tells the clients.
void reset(Server_Game *game, GameEventStorage &ges);
/// The declare attackers step began: what stands before anything is declared (a must-attack static) is reported.
void attackStepBegan(Server_Game *game, GameEventStorage &ges);
/// ATTACK-REQ (#4306): why a step change from @p fromPhase to @p toPhase (or a pass of the turn when @p leavingTurn)
/// would pass the declare attackers step with an able creature still required to attack (CR 508.1d), or empty when
/// it may go ahead. The requirements are read from the live board and the current combat state; the caller refuses
/// the change unless it is forced.
QString attackRequirementWarning(Server_Game *game,
                                 const rules::CardScriptLibrary &library,
                                 int fromPhase,
                                 int toPhase,
                                 bool leavingTurn);
/// Ends the combat after the game ended or restarted; nobody is told.
void discard(Server_Game *game);
} // namespace combat

/// Combat damage (Combat S3 players, S4 creatures): one plan builder used by both the preview and the deal,
/// the deal itself as one undo unit, and its undo. Blocked attackers divide their damage among their
/// blockers (by default lethal damage to each in declaration order, the rest to the last or, with trample, to
/// the player), blockers damage the attacker they block (one blocking several divides its damage), and creatures with
/// lethal damage die inside the same unit. Damage to planeswalkers and battles is still reported as a manual issue.
class CombatResolver
{
public:
    /// Bounds explicit Command_DealCombatDamage assignments so plan() cannot allocate unbounded refusal issues.
    static constexpr int kMaxCombatAssignments = 4096;

    CombatResolver(Server_Game *game, const rules::CardScriptLibrary &library) : game(game), library(library)
    {
    }

    /// Fills @p plan from the combat as it stands. With @p explicitAssignments non-empty those numbers are
    /// used once they pass CR 510.1 (power, pairing, trample), with keyword effects read by the server;
    /// otherwise the server works them out and any attacker it is unsure of becomes a REFUSED issue. Changes nothing.
    void plan(const Command_DealCombatDamage &cmd, Response_CombatDamagePlan &plan) const;

    /// Deals the combat damage as one undo unit and pushes it on the resolve history. Returns the reason
    /// nothing happened, or an empty string; @p summary then says who took what.
    ///
    /// F2-7: when a player has to choose what prevents damage to one of their creatures, nothing is dealt: the question
    /// is opened and the reason says who it waits for. The answer runs the same command again with @p answers.
    QString deal(Server_Player *dealer,
                 const Command_DealCombatDamage &cmd,
                 GameEventStorage &ges,
                 QString &summary,
                 const QList<QStringList> &answers = {});

    /// The answer to a question deal() asked (its paused state has `combatDeal`). One the board no longer fits closes
    /// the question with nothing dealt.
    static Response::ResponseCode
    answerDeal(Server_Game *game, const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges);

    /// I4: asks each blocked attacker's controller whether it assigns its combat damage as though unblocked (an
    /// `Optional$ True` AssignCombatDamageAsUnblocked static), recording the yes answers in `unblockedChosen` for
    /// plan(). Returns a refusal when a stored answer is stale; with cursor.needed.valid there is a question to ask
    /// first.
    QString askUnblocked(const Command_DealCombatDamage &cmd, PromptCursor &cursor);

    /// KW-COMBAT-DIVISION: asks the controller of an attacker with "You may assign CARDNAME's combat damage divided as
    /// you choose among defending player and/or any number of creatures they control." (any split) or "If CARDNAME is
    /// unblocked, you may have it assign its combat damage to a creature defending player controls." how its damage
    /// goes, recording the answer in `keywordDivision` for the plan.
    QString askKeywordDivision(const Command_DealCombatDamage &cmd, PromptCursor &cursor);

    /// Asks the attacking player how each multi-blocker attacker divides its combat damage (rule 510.1c),
    /// recording the answers in `divisionChosen` for the plan.
    QString askDivision(const Command_DealCombatDamage &cmd, PromptCursor &cursor);

    /// BANDING (CR 702.22j): asks the defending player how a banded attacker divides its damage among its blockers.
    QString askBandedDivision(const CombatAttack &attack, Server_Card *card, PromptCursor &cursor);
    /// Asks @p responderId to divide @p power damage among @p recipients (any split) with a Divide prompt; the
    /// answer lands in @p chosen.
    QString askFreeDivision(int responderId,
                            const Server_Card *source,
                            int power,
                            const QList<const Server_Card *> &recipients,
                            const QString &what,
                            QList<int> &chosen,
                            PromptCursor &cursor);

    /// Attackers (player id, card id) whose controller chose to assign as though unblocked (see askUnblocked).
    QSet<QPair<int, int>> unblockedChosen;
    /// Attackers (player id, card id) whose controller chose a division: the damage for each blocker, in order.
    QMap<QPair<int, int>, QList<int>> divisionChosen;
    /// KW-COMBAT-DIVISION: attackers (player id, card id) whose controller divided the damage among the defending
    /// player (first amount) and `keywordDivisionTargets` (the rest, same order), as (player id, card id).
    QMap<QPair<int, int>, QList<int>> keywordDivision;
    QMap<QPair<int, int>, QList<QPair<int, int>>> keywordDivisionTargets;
    /// Banding blockers (player id, card id) whose attacking player chose how its damage splits among the attackers
    /// it blocks, in attack order.
    QMap<QPair<int, int>, QList<int>> blockerDivisionChosen;

    /// Reverses a CombatDamage record; checks everything first, so a refusal changes nothing.
    static QString undo(Server_Game *game, const ResolveRecord &record, GameEventStorage &ges);

private:
    Server_Game *game;
    const rules::CardScriptLibrary &library;
};

#endif
