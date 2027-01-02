#ifndef PLAYER_H
#define PLAYER_H

#include "libcockatrice/protocol/pb/response.pb.h"
#include "server_abstract_player.h"
#include "server_mana.h"

#include <QList>
#include <QMap>
#include <QPair>
#include <memory>
#include <qtmetamacros.h>

struct PendingResolve;
struct CrewCandidate;
struct ResolveUndoStep;

namespace rules
{
class CardScriptLibrary;
}

class GameEventStorage;
class ServerInfo_User;
class Server_AbstractUserInterface;
class Server_Card;
class Server_CardZone;
class Server_Counter;
class color;
class Server_Game;

namespace gamestate
{
struct Access;
struct GameStateSnapshot;
} // namespace gamestate

class Server_Player : public Server_AbstractPlayer
{
    Q_OBJECT
    friend struct gamestate::Access; // game_state_snapshot.cpp: whole-state capture and restore
private:
    int resolvePressedBy = -1; ///< see setResolvePressedBy
    QMap<int, Server_Counter *> counters;
    QList<int> lastDrawList;
    /// Offers the draw of each card in lastDrawList made, by card id: an undo draw withdraws exactly its card's.
    QMap<int, QList<QPair<int, int>>> drawOffers;
    /// Mana actions this player can undo, oldest first. Per player, not per game (docs/forge-rules.md, "Mana and
    /// costs").
    QList<ManaRecord> manaHistory;
    /// The game when Undo mana was last refused. Only compared, so whatever changes the game makes it count no more.
    std::shared_ptr<const gamestate::GameStateSnapshot> refusedManaUndo;
    int manaActionsRecorded = 0;
    /// COMPANION (CR 702.139): the once-per-game special action has been taken; Undo mana gives it back.
    bool companionActionUsed = false;
    /// The floating mana that may be spent only as a restriction allows (a subset of the pool counters).
    rules::RestrictedMana restrictedLots;
    /// PersistentMana$ True: floating mana that stays across step/phase transitions until end of turn.
    rules::ManaPool persistentMana;
    /// The part of persistentMana made by CombatMana$ True: it stays only until the end of combat.
    rules::ManaPool combatMana;
    static constexpr int MAX_MANA_HISTORY = 20;
    /// The only way to add to manaHistory: records a mana action for undo and counts it, so that the trigger offers of
    /// the command that made it are kept with it and withdrawn when it is undone.
    void recordManaAction(const ManaRecord &record);
    /// Exiled madness cards (state Pending) not yet asked, in discard order; ids are re-checked when
    /// asked.
    QList<int> madnessQueue;
    /// Set while an undone discard takes its madness cards back, so no new question opens meanwhile.
    bool madnessHold = false;
    /// Spells cast through a miracle question, with their zone-change count on the stack and the keyword
    /// (`Miracle:<cost>`) read when the question opened (a granted keyword is gone once the card leaves the hand).
    struct MiracleCast
    {
        /// The spell's stable serial (Server_Card::getSerial), not its address, which another card can take once the
        /// spell is deleted.
        quintptr spellSerial = 0;
        int zoneChanges = -1;
        QString keyword;
        bool operator==(const MiracleCast &) const = default;
    };
    QList<MiracleCast> miracleCasts;
    /// Offers waiting for the current resolve or question to finish (a draw during a resolve).
    struct DeferredMiracle
    {
        int cardId;
        QString keyword; ///< empty: only the notice that the server can't tell (tellUnsureMiracle)
    };
    QList<DeferredMiracle> deferredMiracles;
    /// The `Miracle:<cost>` keyword @p card has in hand (printed first, then granted), or empty; @p unsure
    /// is set when it has one whose cost the server can't read, or a grant it can't decide might give it one.
    QString miracleKeywordInHand(const Server_Card *card, bool &unsure) const;

    // Commander rules bookkeeping. Server_Card objects persist across zone changes, so card pointers
    // stay valid until their owner's clearZones() (concede, game end) deletes the cards. Before that,
    // the owner detaches them from every opponent's damage map (see detachCommanderDamage).
    // Owned commanders are tracked separately from commanderTaxCounters so deleting a tax counter
    // never drops ownership or leaves dangling pointers in opponents' damage maps.
    // All three name the commander by Server_Card::getSerial() (a serial survives zone changes, CR 903.3, and is
    // never reused), so a deleted card's address taken by a new one is not mistaken for a commander.
    QList<quintptr> commanders;
    QMap<quintptr, int> commanderTaxCounters;    // own commander's serial -> tax counter id
    QMap<quintptr, int> commanderDamageCounters; // opposing commander's serial -> damage counter id
    // Damage counters for commanders whose owner conceded, keyed by (owner player id, card name), so an
    // unconcede picks the same counter back up instead of creating a second one.
    QMap<QPair<int, QString>, int> detachedCommanderDamage;
    int poisonCounterId = -1;
    QStringList completedDungeons;
    /// SPEED: the id of this player's "speed" counter (CR 702.179), -1 until speed first becomes 1; the counter is
    /// the state, so clients, edits and undo see it. The turn number it last rose on caps it at once per turn.
    /// The marker itself is plain state that undo does not revert, so it also records the speed that rise reached:
    /// it only caps while the counter is still at least that high, so an undone rise lets the turn raise it again.
    int speedCounterId = -1;
    int speedRaisedTurn = -1;
    int speedRaisedTo = 0;

    Server_Counter *createCounter(const QString &name, const color &counterColor, int value, GameEventStorage *ges);
    void setCounterValue(Server_Counter *counter, int value, GameEventStorage &ges);
    bool isCommanderDamageCounter(int counterId) const;
    void onCounterChanged(int counterId, int oldValue, int newValue, GameEventStorage &ges, bool mirrorLife = true);
    void checkLossThresholds(int counterId, int oldValue, int newValue, GameEventStorage &ges);
    void notifyCommanderZoneChange(const Server_Card *card, Server_CardZone *targetzone, GameEventStorage &ges) const;
    /// Hidden agenda / Double agenda: moves such conspiracies from the deck to the command zone with a secret name.
    void seedHiddenAgendas(Server_CardZone *deckZone, Server_CardZone *sbZone, Server_CardZone *commandZone);
    void seedCommanderFromDeck(Server_CardZone *deckZone,
                               Server_CardZone *sbZone,
                               Server_CardZone *commandZone,
                               const QStringList &flaggedCommanders);
    QStringList sideboardCommanderNames(const Server_CardZone *sbZone) const;
    void detachCommanderDamage(const Server_Player *owner);

protected:
    void getPlayerProperties(ServerInfo_PlayerProperties &result) override;

public:
    /// The most counters one player holds; creating more is refused.
    static constexpr int MaxCounters = 100;
    bool isCompanionActionUsed() const
    {
        return companionActionUsed;
    }
    void setCompanionActionUsed(bool used)
    {
        companionActionUsed = used;
    }
    static constexpr int LIFE_COUNTER_ID = 0;
    static constexpr int COMMANDER_TAX_PER_CAST = 2;
    static constexpr int COMMANDER_DAMAGE_LETHAL = 21;
    static constexpr int POISON_LETHAL = 10;

    Server_Player(Server_Game *_game,
                  int _playerId,
                  const ServerInfo_User &_userInfo,
                  bool _judge,
                  Server_AbstractUserInterface *_handler);
    ~Server_Player() override;
    /// This player's floating restricted mana. Kept in step with the pool counters by the counter hooks.
    rules::RestrictedMana &restrictedMana()
    {
        return restrictedLots;
    }
    const rules::RestrictedMana &restrictedMana() const
    {
        return restrictedLots;
    }
    /// Drops lots the counters no longer hold (the ledger never holds more than the counters do).
    void syncRestrictedMana();
    /// Returns the ManaPool index (0..5, WUBRGC) for @p counterId, or -1 if it is not a mana pool counter.
    int manaTypeForCounter(int counterId) const;
    /// Adds (or subtracts when negative, clamped to >= 0) @p delta of PersistentMana$ True mana for @p type.
    void addPersistentMana(int type, int delta);
    /// Deducts up to @p spent from persistentMana (spending non-persistent mana first from @p counterBefore).
    /// @p combatSpent, when given, receives the part that was CombatMana$ True.
    int takePersistentMana(int type, int spent, int counterBefore, int *combatSpent = nullptr);
    void syncPersistentMana();
    void clearPersistentMana();
    const rules::ManaPool &getPersistentMana() const
    {
        return persistentMana;
    }
    /// Adds (or subtracts) the CombatMana$ True part of the kept mana for @p type; never more than persistentMana.
    void addCombatMana(int type, int delta);
    /// The combat-bound part of the kept mana is over: it leaves persistentMana (the pool empties after).
    void endCombatMana();
    const rules::ManaPool &getCombatMana() const
    {
        return combatMana;
    }
    /// True if any mana pool counter exceeds what @p retainedMask and persistentMana retain.
    bool hasManaToEmpty(int retainedMask) const;
    /// Empties unspent mana not covered by @p retainedMask or persistentMana and records a PoolEmptied undo entry.
    /// With @p manaBurn, the player also loses that much life, recorded in the same undo entry. @p convertTo (a
    /// ManaPool index, -1: none) is the type a LoseMana replacement makes that mana instead: it moves to that pool
    /// counter, restricted lots keep their restriction, and nothing is lost or burned.
    void emptyManaPool(int retainedMask, GameEventStorage &ges, bool manaBurn = false, int convertTo = -1);
    const QMap<int, Server_Counter *> &getCounters() const
    {
        return counters;
    }
    /// True when @p counterId is a counter a rules effect can remove: not the bookkeeping entries kept in
    /// the same map (life, the mana pool, the storm tally, speed, commander tax and commander damage).
    bool isGameCounter(int counterId) const;
    int newCounterId() const;
    void addCounter(Server_Counter *counter);

    void setupZones() override;
    void clearZones() override;

    /**
     * Commander rules: marks the card as this player's commander and creates its tax counter.
     * With linkOpponents, also gives every other player a commander damage counter for it
     * (used mid-game; at game start Server_Game links all players once every zone is set up).
     * Passing a null ges creates counters silently (only valid before the game state is sent).
     */
    void registerCommander(Server_Card *card, GameEventStorage *ges, bool linkOpponents);
    /// Takes back registerCommander (the undo of an AlterAttribute that made @p card a commander): clears the
    /// designation, deletes its tax counter and every opponent's damage counter for it.
    void unregisterCommander(Server_Card *card, GameEventStorage *ges);
    /// Deletes the counter @p counterId and forgets every commander link to it (what cmdDelCounter does).
    void removeCounterById(int counterId, GameEventStorage *ges);
    void noticeCommanderPairing(const Server_Card *first, const Server_Card *second, GameEventStorage &ges);
    void addCommanderDamageCounter(const Server_Card *commander, const Server_Player *owner, GameEventStorage *ges);
    /// The commander cards found in the game now (a serial whose card is gone is skipped).
    QList<const Server_Card *> getCommanders() const;
    bool ownsCommander(const Server_Card *commander) const
    {
        return commander && commanders.contains(commander->getSerial());
    }
    int getCommanderTaxCounterId(const Server_Card *commander) const
    {
        return commander ? commanderTaxCounters.value(commander->getSerial(), -1) : -1;
    }
    int getCommanderDamageCounterId(const Server_Card *commander) const
    {
        return commander ? getCommanderDamageCounterIdBySerial(commander->getSerial()) : -1;
    }
    /// Same lookup by serial, for a commander card that may already be deleted.
    int getCommanderDamageCounterIdBySerial(quintptr serial) const
    {
        return commanderDamageCounters.value(serial, -1);
    }
    int getPoisonCounterId() const
    {
        return poisonCounterId;
    }
    /// web#856: whether some opposing commander has dealt this player lethal damage (CR 903.10a).
    bool hasLethalCommanderDamage() const;
    const QStringList &getCompletedDungeons() const
    {
        return completedDungeons;
    }
    void addCompletedDungeon(const QString &name);
    /// SPEED: 0 (none) to 4; max speed is 4 (CR 702.179).
    static constexpr int MAX_SPEED = 4;
    int getSpeed() const;
    bool hasMaxSpeed() const
    {
        return getSpeed() >= MAX_SPEED;
    }
    void setSpeed(int value, GameEventStorage &ges);
    /// "Start your engines!" entering: a player with no speed gets speed 1.
    void startYourEngines(GameEventStorage &ges);
    /// A life loss for this player: notes the trigger event and raises the turn player's speed (once per turn).
    void noteLifeLost(int amount, GameEventStorage &ges);
    void popCompletedDungeon(const QString &name);
    QString getPlayerName() const;

    /// Draws @p number cards, fewer when the library is short; that shortfall goes through the loss point unless
    /// @p announceEmptyLibrary is false (the mulligan) or a replacement may change the draw.
    Response::ResponseCode drawCards(GameEventStorage &ges, int number, bool announceEmptyLibrary = true);
    /// The one game draw path: draws @p number cards through drawCards(), notes their Drawn trigger events, and makes
    /// the ResolveUndoStep::Draw step for the cards actually drawn. The step is appended to @p undoSteps when given
    /// and returned either way (its drawnCardIds are empty when nothing was drawn). @p miracleGes is for a hand-made
    /// draw (the turn draw, Command_DrawCards); an effect draw leaves it null so a miracle waits for manual play.
    /// The mulligan deliberately does not use this.
    ResolveUndoStep drawCardsWithUndo(GameEventStorage &ges,
                                      int number,
                                      QList<ResolveUndoStep> *undoSteps = nullptr,
                                      GameEventStorage *miracleGes = nullptr);
    /// Notes the trigger events of @p drawn cards this player just drew (one Drawn per card, numbered by the turn's
    /// draw count, and the library-to-hand batch): called by drawCardsWithUndo for every game draw.
    /// With @p miracleGes (a hand-made draw only) the first card drawn this turn asks its owner to cast it
    /// for its miracle cost; a Draw effect passes none and leaves that to manual play (it would open mid-resolve).
    void noteDrawEvents(int drawn, GameEventStorage *miracleGes = nullptr);
    /// Command_ActivateAbility with `cycle`: pay a plain Cycling cost, discard the card from hand, draw.
    Response::ResponseCode cycleFromHand(const Command_ActivateAbility &cmd, GameEventStorage &ges);
    /// `Command_ActivateAbility.ignore_effect`: pays a static's `IgnoreEffectCost$` (server_ignore_effect.cpp).
    Response::ResponseCode payToIgnoreEffect(const Command_ActivateAbility &cmd, GameEventStorage &ges);
    /// CR 709.5, 116.2: Command_ActivateAbility.unlock_door.
    Response::ResponseCode unlockRoomDoor(const Command_ActivateAbility &cmd, GameEventStorage &ges);
    /// Command_ActivateAbility with `unearth`: pay the Unearth cost, return the card from the graveyard to the
    /// battlefield with haste; it is exiled at the end step or if it would leave (Server_Game::exileUnearthed).
    Response::ResponseCode unearthFromGrave(const Command_ActivateAbility &cmd, GameEventStorage &ges);
    /// Command_ActivateAbility with `cast_prepared` (CR 723.3c): cast a copy of the prepare spell of the
    /// prepared permanent @p cmd names on the sender's battlefield. The permanent loses `prepared` as the spell is
    /// cast.
    Response::ResponseCode castPreparedFromTable(const Command_ActivateAbility &cmd, GameEventStorage &ges);
    /// Undo: whether the newest payment record paid for the spell with id @p spellId.
    bool lastPaymentIsFor(int spellId) const;
    /// Undo: takes back the newest payment record when it paid for @p spellId; false (nothing changed) if
    /// not.
    bool undoLastPaymentFor(int spellId, GameEventStorage &ges);
    void forgetDrawnCard(int cardId);
    /// The cards drawn and still undoable, oldest first (undo draw takes the newest).
    const QList<int> &getLastDrawList() const;
    /// Keeps the offers the draw of @p cardId made, so its undo can withdraw them (CR 603.2: no event, no trigger).
    void rememberDrawOffers(int cardId, const QList<QPair<int, int>> &offers);
    /// The offers of @p cardId's draw, dropped: its undo withdraws them, a move out of hand forgets them.
    QList<QPair<int, int>> takeDrawOffers(int cardId);
    /// Drops every kept draw offer: another command made them stale.
    void clearDrawOffers();
    /// Tag authorizing a direct Server_Player::changeLife revert that bypasses mutators::changeLife (no life locks,
    /// no replacements, no LifeLost/LifeGained events or turn history; the resolve record restores turn history).
    struct UndoBypass
    {
        explicit constexpr UndoBypass() = default;
    };
    /// Adds @p delta to the life counter, with the same events and loss checks as a manual change.
    /// `recordGainHistory` false: the caller notes the gain itself (a LifeGained event records the turn history).
    /// Forward effect changes must call mutators::changeLife so life locks, replacements, triggers, and undo apply.
    /// Undo reverts must call the UndoBypass overload instead of this one.
    void changeLife(int delta, GameEventStorage &ges, bool recordGainHistory = true, int *applied = nullptr);
    /// Reverts an earlier life change under @p UndoBypass: never locked and records no LifeLost/LifeGained event or
    /// turn history (the resolve record restores turn history).
    void changeLife(UndoBypass, int delta, GameEventStorage &ges);
    /// Adds @p delta to the counter with the same events and checks as a manual change (commander damage
    /// counters mirror onto life unless @p mirrorLife is false: infect damage from a commander changes the counter
    /// but not the life total). Returns false when the counter doesn't exist.
    bool changeCounter(int counterId, int delta, GameEventStorage &ges, bool mirrorLife = true);
    bool hasLifeCounter() const;
    int getLifeTotal() const;
    void onCardBeingMoved(GameEventStorage &ges,
                          const MoveCardStruct &cardStruct,
                          Server_CardZone *startzone,
                          Server_CardZone *targetzone,
                          bool undoingDraw) override;
    /// Applies an explicit move intent (cast, plot, foretell, companion) to the cards a Command_MoveCard moved. Called
    /// after the move succeeded; a plain move only leaves a notice when it has a special-action shape.
    void applyMoveCardIntent(GameEventStorage &ges,
                             const Command_MoveCard &cmd,
                             Server_CardZone *startzone,
                             Server_CardZone *targetzone,
                             const QList<QPair<Server_Card *, int>> &cards);
    /// Why a special-action move intent (plot, foretell, companion) cannot be applied, or empty when it can. Checked
    /// before the move so a refused action leaves the card where it is.
    QString moveCardIntentRefusal(const Command_MoveCard &cmd, Server_CardZone *startzone, Server_CardZone *targetzone);
    /// A cast of @p card starts in @p fromZone: a commander cast from the command zone raises its owner's tax counter
    /// by COMMANDER_TAX_PER_CAST. Only explicit cast paths call this (a cast Command_MoveCard, or a Play effect's
    /// cast); a plain move never does.
    void noteCommanderCast(const Server_Card *card, const Server_CardZone *fromZone, GameEventStorage &ges);
    Response::ResponseCode
    cmdMoveCard(const Command_MoveCard &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    void onCardsMoved(GameEventStorage &ges,
                      const QList<Server_Card *> &movedCards,
                      Server_CardZone *startzone,
                      Server_CardZone *targetzone) override;

    Response::ResponseCode
    cmdDeckSelect(const Command_DeckSelect &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    /// The game's deck rules for @p newDeck (not taken over). RespOk, or the refusal with its reason in @p rc.
    Response::ResponseCode validateDeck(DeckList *newDeck, ResponseContainer &rc);
    /// Takes over a validated @p newDeck as this player's deck and tells the game (cmdDeckSelect's events).
    void installDeck(DeckList *newDeck, GameEventStorage &ges);
    /// The user whose saved decks Command_DeckSelect.deck_id names: the controlling admin's for a test player.
    int deckOwnerUserId() const;
    Response::ResponseCode
    cmdSetSideboardPlan(const Command_SetSideboardPlan &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdSetSideboardLock(const Command_SetSideboardLock &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdShuffle(const Command_Shuffle &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdMulligan(const Command_Mulligan &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdKeepHand(const Command_KeepHand &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdDrawCards(const Command_DrawCards &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdUndoDraw(const Command_UndoDraw &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdIncCounter(const Command_IncCounter &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdCreateCounter(const Command_CreateCounter &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdSetCounter(const Command_SetCounter &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdDelCounter(const Command_DelCounter &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdNextTurn(const Command_NextTurn &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdSetActivePhase(const Command_SetActivePhase &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdReverseTurn(const Command_ReverseTurn & /*cmd*/, ResponseContainer & /*rc*/, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdSetPlaymat(const Command_SetPlaymat &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdSetDesignation(const Command_SetDesignation &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdCommanderParty(const Command_CommanderParty &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdResolveCard(const Command_ResolveCard &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdQueryValidTargets(const Command_QueryValidTargets &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdUndoResolve(const Command_UndoResolve &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdPromptResponse(const Command_PromptResponse &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdActivateAbility(const Command_ActivateAbility &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    /// `pay_cost` pays the permanent's Morph or Disguise cost first (server_morph.cpp); otherwise the base
    /// flip.
    Response::ResponseCode
    cmdFlipCard(const Command_FlipCard &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdTapForMana(const Command_TapForMana &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdUndoMana(const Command_UndoMana &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    /// Whether the newest mana action came after number @p serial and Undo mana would take it back now. What a mana
    /// ability did besides the mana isn't checked, but a refusal counts while the game is as it was then.
    [[nodiscard]] bool canUndoManaSince(int serial);
    /// Whether a payment for the spell or ability @p spellId is in the mana history.
    [[nodiscard]] bool hasPaymentFor(int spellId) const;
    /// Whether a payment for @p spell itself, as it is on the stack now, is in the mana history.
    [[nodiscard]] bool isPaidFor(const Server_Card *spell) const;
    /// Why the payment for @p spells can't be taken back yet: another mana action is newer. Empty when none is.
    [[nodiscard]] QString newerManaThanPaymentsFor(const QList<Server_Card *> &spells) const;
    /// Takes back every payment for @p spells, which are on this player's stack. Only the newest mana action can be
    /// taken back: one that is newer than such a payment goes too with @p newerToo, else it is refused. Empty on
    /// success, else why not: some mana may be taken back already, so the caller has to restore the game then.
    QString takeBackPaymentsFor(const QList<Server_Card *> &spells, bool newerToo, GameEventStorage &ges);
    [[nodiscard]] bool hasManaHistory() const
    {
        return !manaHistory.isEmpty();
    }
    /// Takes the newest mana action back. Empty on success, else why not.
    QString undoNewestMana(GameEventStorage &ges);
    int getManaActionsRecorded() const override
    {
        return manaActionsRecorded;
    }
    void addOffersToLastMana(const QList<QPair<int, int>> &offers) override
    {
        if (!manaHistory.isEmpty()) {
            manaHistory.last().offeredTokens.append(offers);
        }
    }
    Response::ResponseCode
    cmdPayCost(const Command_PayCost &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    /// Records a made payment in the mana history and logs it.
    void recordPayment(Server_Card *spell, const CostPayResult &result, GameEventStorage &ges);
    /// Asks an optional additional cost again when the payment was refused because nothing is left to pay it with.
    void reaskOptionalCost(Server_Card *spell, const CostPayResult &result, GameEventStorage &ges);
    /// Opens the prompt a PayCost result asks for (an alternative-cost pick, or the convoke creatures); false when
    /// another question is open.
    bool openCostPrompt(Server_Card *spell, const CostPayResult &result, CostPayRequest request, GameEventStorage &ges);
    /// The answer to the pick prompt of a spell's alternative cost: pays the cost with it.
    Response::ResponseCode
    answerAltCostPay(const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges);
    /// A card just discarded to exile for its madness (state Pending) asks its owner to cast it for the
    /// madness cost; when the question can't be asked the card goes to the graveyard as the rule says.
    void openMadnessPrompt(Server_Card *card, GameEventStorage &ges);
    Response::ResponseCode answerMadness(const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges);
    /// CR 702.94: the first card this player drew this turn, still in hand, asks them to reveal it and
    /// cast it for @p keyword (`Miracle:<cost>`, printed or granted in hand). False when the question can't be asked.
    bool openMiraclePrompt(Server_Card *card, const QString &keyword, GameEventStorage &ges);
    /// Tells this player, and nobody else, that the card they drew may have miracle, to cast by hand.
    void tellUnsureMiracle(const Server_Card *card, GameEventStorage &ges) const;
    /// Keeps an offer (or, without a @p keyword, the notice above) for the drawn card until the current
    /// resolve or question is done.
    void deferMiracle(Server_Card *card, const QString &keyword);
    /// Opens the oldest deferred offer when nothing else is pending.
    void openDeferredMiraclePrompt(GameEventStorage &ges);
    Response::ResponseCode answerMiracle(const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges);
    /// The `Miracle:<cost>` keyword @p spell was cast for from hand by its miracle question, or empty. Only
    /// while the spell is still the object that went onto the stack (its zone-change count is unchanged).
    QString miracleKeywordOf(const Server_Card *spell) const;
    /// The card in exile (state Pending) goes to its owner's graveyard instead.
    void madnessToGraveyard(int cardId, GameEventStorage &ges);
    /// A card just exiled for madness (state Pending) joins this player's waiting list, in discard order.
    void queueMadness(int cardId)
    {
        madnessQueue.append(cardId);
    }
    /// Asks the next waiting madness card (discarding player's in discard order, then the other players
    /// in turn order from the active player) unless another question is open. A card that can't be asked goes to the
    /// graveyard and the one after it is tried.
    void askNextMadness(GameEventStorage &ges);
    /// An undone discard takes the card back out of exile: closes its question if it is the open one and
    /// puts it in the graveyard without asking the next waiting card.
    void withdrawMadness(int cardId, GameEventStorage &ges);
    /// Opens the question that pays a Crew ability's cost, on the ability @p token of @p vehicle.
    bool openCrewPrompt(Server_Card *vehicle,
                        Server_Card *token,
                        int needed,
                        const QList<CrewCandidate> &options,
                        GameEventStorage &ges);
    /// The answer to that question: taps the chosen creatures as the cost (one undo unit,
    /// Command_UndoMana).
    Response::ResponseCode
    answerCrewCost(const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges);
    Response::ResponseCode
    cmdDeclareAttacker(const Command_DeclareAttacker &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdConfirmCombat(const Command_ConfirmCombat &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdDeclareBlocker(const Command_DeclareBlocker &cmd, ResponseContainer &rc, GameEventStorage &ges) override;
    Response::ResponseCode
    cmdDealCombatDamage(const Command_DealCombatDamage &cmd, ResponseContainer &rc, GameEventStorage &ges) override;

    /// Records on the mana action whose waiting rider is @p tokenId whether that rider's question has been asked.
    void markRiderAsked(int tokenId, bool asked);
    /// No static line read the cards tapped to pay for the ability @p tokenId, so none has to be undone before that
    /// payment, the newest one for it.
    void clearTappedNote(int tokenId);
    /// Plans (and, once every choice is answered, executes) the resolve of @p card with the
    /// @p answers given so far. Asks the next question when one is missing. No prompt may be open.
    /// @p resolvedById: the opponent who pressed Resolve, -1 when this player did.
    Response::ResponseCode advanceResolve(Server_Card *card,
                                          Server_CardZone *stack,
                                          const QList<QStringList> &answers,
                                          GameEventStorage &ges,
                                          const QString &faceName = {},
                                          int resolvedById = -1);
    /// Merges the other offers of @p card's trigger on this player's stack into its group.
    Response::ResponseCode
    mergeOfferGroup(Server_Card *card, const rules::CardScriptLibrary &library, GameEventStorage &ges);
    /// @p pending (already closed unanswered) listed cards an earlier Draw link would draw. Performs the
    /// links up to and including that draw as one undoable resolve and leaves the spell on the stack for the rest.
    /// Asks the caster of @p spell (just put on the stack) for the modes a Charm spell takes, as part of
    /// casting it (CR 601.2b). Opens nothing unless the spell is a Charm that needs the choice and no other prompt is
    /// open.
    void openCastChoice(Server_Card *spell, GameEventStorage &ges);
    /// True while @p spell still has a number its caster must announce.
    bool castNumberUnanswered(const Server_Card *spell) const;
    /// @p spell is a creature spell with a Chorus permanent on the battlefield (or was already announced
    /// that way): its caster may pay {1} any number of times, announced after the spell's own announced costs.
    bool chorusApplies(const Server_Card *spell) const;
    /// Asks the next of those numbers (CR 601.2b); false when there is none to ask.
    bool openCastNumber(Server_Card *spell, GameEventStorage &ges);
    Response::ResponseCode
    answerCastChoice(const PendingResolve &pending, const QStringList &keys, GameEventStorage &ges);
    /// SPLICE: records the chosen cards on the spell and reveals them, and only them, to the table.
    Response::ResponseCode
    answerSpliceOffer(const PendingResolve &offer, const QStringList &keys, GameEventStorage &ges);
    void drawThenManual(const PendingResolve &pending, const QString &why, GameEventStorage &ges);
    /// The opponent whose click the next cmdResolveCard of this player carries out (-1: their own).
    void setResolvePressedBy(int id)
    {
        resolvePressedBy = id;
    }
    Response::ResponseCode cmdChangeZoneProperties(const Command_ChangeZoneProperties &cmd,
                                                   ResponseContainer &rc,
                                                   GameEventStorage &ges) override;

    void getInfo(ServerInfo_Player *info,
                 Server_AbstractParticipant *playerWhosAsking,
                 bool omniscient,
                 bool withUserInfo) override;

private:
    void changeLifeImpl(int delta, GameEventStorage &ges, bool recordGainHistory, bool undo, int *applied);
};

#endif
