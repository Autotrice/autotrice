#ifndef SERVER_TRIGGER_OFFERS_H
#define SERVER_TRIGGER_OFFERS_H

#include "copy_origin_ptr.h"

#include <QList>
#include <QPair>
#include <QPointer>
#include <QString>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/valid_selector.h>

namespace rules
{
class CardScriptLibrary;
struct CardFace;
}

class GameEventStorage;
class QObject;
class Server_Game;

/// One card of a ChangesZoneAll batch, as it was before the move. Control and ownership are ids, so each watcher
/// judges them for itself.
struct ZoneBatchCard
{
    QPointer<QObject> card; ///< a Server_Card; null once a token is destroyed
    quintptr cardKey = 0;   ///< stable per-card identity within one command even after a token is destroyed
    QString name;
    QString activeFace;
    QString providerId;
    bool faceDown = false;
    bool nameless = false;
    bool leftBattlefield = false; ///< face-up and moved off a battlefield: a watcher of its own, like a dies leaver
    bool abilitiesLost = false;
    bool abilitiesLossUnknown = false;
    rules::CardFacts facts; ///< blank when the move hid the card (see Server_AbstractPlayer::noteZoneBatch)
    int zoneChanges = -1;   ///< its zone-change count before the move (a swap's LKI key); -1 unknown
    int controllerId = -1;  ///< the battlefield it was on or went to; else its owner; -1 unknown
    int ownerId = -1;       ///< whose zone it went to or came from when that is not a battlefield; -1 unknown
};

/// One target of a spell on a stack, captured when its arrow was drawn (SpellCast target events).
struct SpellTargetRecord
{
    rules::CardFacts facts; ///< a permanent: its facts when targeted
    QPointer<QObject> card; ///< the permanent (a Server_Card), to tell a watcher it is its own target
    int controllerId = -1;  ///< the permanent's controller
    bool isPlayer = false;  ///< a player is targeted (playerId)
    int playerId = -1;
};

/// An `AddTrigger$` line a static was giving a card as it left the battlefield (CONT-ADDTRIGGER), read before the move
/// so a leaves-the-battlefield / dies trigger it granted is still judged once the card has gone.
struct DepartedGrant
{
    QPointer<QObject> grantor; ///< the card whose static grants (a Server_Card)
    const rules::CardFace *face = nullptr;
    QStringList svars;
    QList<int> hostPlayers;
    bool hostPlayersKnown = false;
    bool operator==(const DepartedGrant &o) const
    {
        return grantor == o.grantor && face == o.face && svars == o.svars && hostPlayers == o.hostPlayers &&
               hostPlayersKnown == o.hostPlayersKnown;
    }
};

/// Something that happened during one gated command and may trigger cards. The subject is held weakly (a token
/// is destroyed on the way to the graveyard); everything a trigger needs about it is captured at event time.
struct TriggerEvent
{
    QList<DepartedGrant> departedGrants; ///< Dies / ZoneChanged events: triggers statics granted the card as it left
    rules::TriggerSpec::Event kind = rules::TriggerSpec::Event::None;
    QPointer<QObject> subject; ///< a Server_Card
    int subjectZoneChanges =
        -1; ///< the subject's zone-change count at event time (TriggerEventRecord::cardZoneChanges)
    /// The subject's zone-change count as the object it becomes where it goes (TriggerEventRecord::newCardZoneChanges),
    /// for a Discarded / Sacrificed event that does not carry subjectZoneChanges. -1: derive it from
    /// subjectZoneChanges.
    int newCardZoneChanges = -1;
    QString name;
    QString activeFace; ///< the face the card was showing, empty for the default
    QString providerId;
    bool faceDown = false;
    bool abilitiesLost = false;
    bool abilitiesLossUnknown = false;
    bool token = false;         ///< destroyed instead of moved (a created token)
    bool destroyed = false;     ///< Dies events: the permanent was destroyed, not sacrificed or put there (#2269)
    int causerId = -1;          ///< Dies events: the player whose spell or ability destroyed it; -1 unknown
    bool enterReplaced = false; ///< Entered events: the card's enters replacements have been applied
    bool enterHeld =
        false; ///< Entered events: waited for an answer (EnterPromptQueue), so the card may have left since
    /// Entered and created-token batch events: `facts` (or the batch's) were read when the resolve paused, so the card
    /// is judged as it entered even if a later segment of the same resolve changed it (CR 603.6a, 603.10). The
    /// TokenCreated events made from an Entered one keep it.
    bool factsFrozen = false;
    int controllerId = -1;  ///< the battlefield the card entered or left; for Drawn, LifeGained, LifeLost, the player
    int ownerId = -1;       ///< the owner of the card when known (ChangesZone, Dies, Discarded, Cycled); -1 unknown
    int priorThisTurn = -1; ///< LifeGained: life the player had gained earlier this turn (FirstTime$); -1 unknown
    int rollSides = 0;      ///< RolledDie events: sides of the die
    /// Vote events: who voted (player ids, in voting order) and what each voted for (a key, parallel to voteVoters).
    QList<int> voteVoters;
    QStringList voteChoices;
    int rollHighest = -1; ///< die events: the highest result of the whole roll (TriggerCountMax$Result); -1 unknown
    int rollNumber = -1;  ///< RolledDie events: the Nth die this player rolled this turn (Number$); -1 unknown
    int eventAmount = -1; ///< LifeGained / LifeLost: positive amount of life changed; Drawn: which card this turn it
                          ///< was (1 = first); -1 when not applicable
    int scryBottom = -1; ///< Scry events: cards put on the bottom of the library (`ToBottom$`, TriggerCount$ScryBottom)
    int firstCardInDrawStep =
        -1; ///< Drawn events: 1 for the first card drawn in the draw step, 0 for another, -1 unknown
    ///< SpellCast: the spells every player cast this turn before this one (TriggerCount$CurrentStormCount); -1 unknown
    QPointer<QObject> abilityToken; ///< AbilityActivated: the ability on the stack (TriggeredSpellAbility)
    /// AbilityActivated: the second note, made when the cards the cost tapped (`tapXType`) are known. Only a static
    /// line that remembers them (`TriggeredSpellAbility>TappedCards`) is told of it.
    bool tappedCostPaid = false;
    rules::CardFacts facts;  ///< last-known facts (for watchers, later slices)
    CopyOriginPtr copyOrigin; ///< Dies / Sacrificed / ZoneChanged from a battlefield: what the card could be copied as
                              ///< (CR 608.2h)
    rules::SpellFacts spell; ///< SpellCast events: the spell as cast; controllerId is the caster
    /// SpellCast or AbilityActivated events: a target was chosen for the spell or ability (`target`); not a cast.
    bool spellTargetEvent = false;
    bool spellPaidEvent = false; ///< SpellCast events: the cost was paid (`spell` has it); not a cast
    /// With spellPaidEvent: the cost paid was an activated ability's, `subject` is its stack token. Read only by the
    /// spent-mana triggers (a `Mode$ SpellAbilityCast` line); no other trigger sees it.
    bool abilityPaidEvent = false;
    SpellTargetRecord target;              ///< Target events: the target just chosen
    bool spellOnlyTarget = false;          ///< Target events: the spell or ability can have no target but `target`
    QList<SpellTargetRecord> priorTargets; ///< Target events: the spell's or ability's earlier targets
    int eventCmc = -1; ///< SpellCast events: the cast spell's mana value (TriggerRemembered$CardManaCost)
    QList<rules::SpellFacts>
        castHistory;             ///< SpellCast events: caster's spells cast this turn up to and including this one
    QString counterType;         ///< CounterAddedOnce events: the kind of counter put on, as the server names it
    QStringList activationKinds; ///< AbilityActivated events: what the ability is ("Loyalty", "Boast", "PowerUp")
    int phase = -1;              ///< Phase events: the Cockatrice phase number that began
    QList<ZoneBatchCard> batch;  ///< ChangesZoneAll events: every card moved together
    QString originZone;          ///< ChangesZone (ZoneChanged) / ChangesZoneAll events: the zone name left
    QString destinationZone;     ///< ChangesZone (ZoneChanged) / ChangesZoneAll events: the zone name arrived in
    bool spellResolved = false;  ///< ChangesZone (ZoneChanged): the spell resolved off the stack (SpellResolved$)
    int sourceControllerId = -1; ///< BecomesTarget events: who controls the spell or ability that targets; -1 unknown
    bool playerSubject = false;  ///< BecomesTarget events: the target is a player (controllerId), not a permanent
    QPointer<QObject>
        sourceCard;        ///< BecomesTarget events: the spell on a stack that targets (a Server_Card), when known
    int turnPlayerId = -1; ///< Phase and SpellCast events: whose turn it is ("your upkeep")
    // Attacks events: the subject is the attacker; controllerId is its controller.
    int defenderPlayerId = -1; ///< the attacked player, or the controller of the attacked planeswalker
    int defenderCardId =
        -1; ///< the attacked planeswalker's (or battle's) id on that player's battlefield; -1 for a player
    bool defenderIsPlaneswalker = false; ///< a planeswalker was attacked (a player is the default)
    bool defenderIsBattle = false;       ///< something else was attacked (a battle, or a permanent of unknown type)
    bool attackAlone = false;            ///< the only creature declared as an attacker
    /// AttackersDeclared / OneTarget events: one entry per declared attacker (ValidAttackersAmount$).
    struct DeclaredAttacker
    {
        QPointer<QObject> card; ///< the attacking Server_Card
        int controllerId = -1;
        int defenderPlayerId = -1; ///< what it attacks, as the event's own fields name it
        int defenderCardId = -1;
        rules::CardFacts facts;
        bool defenderIsPlaneswalker = false; ///< as the event's own fields of the same name
        bool defenderIsBattle = false;
    };
    QList<DeclaredAttacker> declared;
    // AttackerBlocked / AttackerBlockedByCreature events: the subject is the attacker; this is one of its blockers.
    QPointer<QObject> blockerCard; ///< the blocking Server_Card
    int blockerControllerId = -1;
    /// AttackerBlocked events: one record per blocker of the attacker, for `ValidBlockerAmount$` (the event itself is
    /// offered once per pair).
    struct BlockerRecord
    {
        QPointer<QObject> card; ///< the blocking Server_Card
        rules::CardFacts facts; ///< its facts when the blocks were confirmed
        int controllerId = -1;
    };
    QList<BlockerRecord> blockers;
    // Blocks events: the subject is the blocker; blockerCard / blockerControllerId / blockerFacts describe the attacker
    // it blocks.
    QString produced;              ///< TapsForMana events: the mana letters the tap added
    bool tappedAsAttacker = false; ///< Taps events: the tap came from declaring the permanent an attacker
    bool tappedForTeamwork =
        false;                     ///< Taps events: the tap paid a teamwork additional cost (always false: not offered)
    rules::CardFacts blockerFacts; ///< the blocker's facts (blocking set)
    // Attached events: the subject is the card that became attached, `facts` its facts then and controllerId its
    // controller. attachedTo is the permanent (or player) it attached to.
    QPointer<QObject> attachedTo;     ///< the permanent it attached to (a Server_Card)
    int attachedToZoneChanges = 0;    ///< that permanent's zone-change count at event time
    int attachedToControllerId = -1;  ///< who controlled it then
    rules::CardFacts attachedToFacts; ///< its facts, captured at event time
    // DamageDone events: the subject is the source of the damage, `facts` its facts when it dealt it and
    // controllerId its controller. One event per source and damaged thing.
    bool damageToPlayer = false;   ///< a player was damaged (damagedPlayerId); otherwise a card (damagedCard)
    int damagedPlayerId = -1;      ///< the damaged player, or the controller of the damaged card
    QPointer<QObject> damagedCard; ///< the damaged Server_Card
    rules::CardFacts damagedFacts; ///< the damaged card's facts
    bool combatDamage = false;
    bool excessDamage = false;       ///< the excess part (CR 120.4a) of a damage hit: only ExcessDamage watchers see it
    int damageSourceZoneChanges = 0; ///< DamageDone: the source's and damaged card's zone-change counts then
    int damagedZoneChanges = 0;
    int damagedMarkedAtEvent = 0; ///< the damaged card's marked damage when the event was made (a death resets it)
    int counterPutter = -1;       ///< CounterAddedOnce / CounterAdded: who put the counters (turn history)
    quintptr subjectKey = 0;      ///< DAMAGED-BY: the subject's identity, kept after a token is gone (only compared)
    QList<QPair<quintptr, int>> damagedBy; ///< DAMAGED-BY: who damaged the subject this turn, captured at event time
    int damageBatch = 0; ///< events of one simultaneous damage deal share it (DamageDoneOnce offers once per batch)
    int tokenBatch = 0;  ///< tokens created together share it (TokenCreatedOnce offers once per batch)
    bool firstTokenBatch = false; ///< TokenCreatedOnce (OnlyFirst$): creator's first token batch this turn
    int expendBefore = 0;         ///< ManaExpend: mana spent casting spells this turn before paying this cost
    bool firstCombat = false;     ///< Phase events: this is the turn's first combat phase (FirstCombat$)
    /// PayCumulativeUpkeep events: the expanded cumulative upkeep was paid (true) or declined (false).
    bool upkeepPaid = false;
    int originalControllerId = -1; ///< ChangesController: who controlled the card before the change; -1 unknown
    // Crewed events: the subject is the Vehicle; this is the creature that crewed it (one event per crewer).
    QPointer<QObject> crewCard;    ///< the crewing Server_Card
    int crewControllerId = -1;     ///< who controlled it then
    rules::CardFacts crewFacts;    ///< its facts, captured when the crew cost was paid
    int crewCount = 0;             ///< Crewed / BecomesCrewed: how many creatures crewed the Vehicle
    bool firstTimeCrewed = false;  ///< BecomesCrewed: the first crew of the turn
    bool firstTimeSaddled = false; ///< BecomesSaddled: the first saddle of the turn
    // Explores events: the card the exploring creature revealed, captured before it left the library.
    QPointer<QObject> exploredCard; ///< the revealed Server_Card
    rules::CardFacts exploredFacts; ///< its facts at event time
    bool exploredKnown = false;     ///< a card was revealed (false: an empty library)
};

/// Turns the events of one command into offered-trigger tokens on the controllers' stacks, in creation order APNAP
/// by seat from the active player, then event order, then trigger index. Honours the flood caps. Nothing runs
/// until the controller resolves a token.
/// When @p created is given, the (player id, card id) of every token put on a stack is appended to it.
void offerTriggers(Server_Game *game,
                   const QList<TriggerEvent> &events,
                   GameEventStorage &ges,
                   QList<QPair<int, int>> *created = nullptr);

/// OPT-ATTACK-COST: for each Attacks event whose attacker has a supported `Mode$ OptionalAttackCost` static, puts an
/// offer on its controller's stack. Resolving it exerts the attacker and runs the static's Trigger$ chain; moving it
/// away declines. The (player id, card id) of every offer is appended to @p created when given.
void offerAttackCosts(Server_Game *game,
                      const QList<TriggerEvent> &attackEvents,
                      GameEventStorage &ges,
                      QList<QPair<int, int>> *created = nullptr);

/// Reads the facts of the created tokens a ChangesZoneAll event lists: they were noted before their enters replacements
/// ran and before the statics covered them. One that is gone already stays as it was when it entered. Does nothing for
/// another event, or when they were read already (factsFrozen). Returns whether @p event is such a batch.
bool readCreatedTokenFacts(const rules::CardScriptLibrary &library, TriggerEvent &event);

/// The events an automated command (resolve, ability, combat damage, cost payment) offers triggers for, without
/// disturbing the manual-only enters/dies/taps/lifegained path.
bool offeredByAutomation(const TriggerEvent &event);

struct ResolveRecord;

namespace serverrules
{

/// ChangesZone `NotThisAbility$ True`: whether @p record is the resolve of a trigger of @p sourceCardId and it moved
/// or made the card @p cardId (a handler step names the card after its move, a token batch lists what it made).
bool resolveCausedEvent(const ResolveRecord &record, int sourceCardId, int cardId);

} // namespace serverrules

#endif
