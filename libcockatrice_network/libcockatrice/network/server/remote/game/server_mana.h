#ifndef SERVER_MANA_H
#define SERVER_MANA_H

#include "mana_summary.h"
#include "server_card_effects.h"

#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <libcockatrice/rules/autotap.h>
#include <libcockatrice/rules/cost_payment.h>
#include <libcockatrice/rules/restricted_mana.h>
#include <libcockatrice/rules/turn_history.h>
#include <memory>
#include <optional>

class GameEventStorage;
class Server_Card;
class Server_Game;
class Server_Player;

namespace damageplanner
{
struct DamageForecastUse;
}

namespace rules
{
class CardScriptLibrary;
struct Cost;
struct ManaAbility;
} // namespace rules

namespace manareplace
{
/// MANA-PRODUCE-GATE: the name of a face-up permanent (or active Effect) holding an `Event$ ProduceMana` line that
/// could apply to @p source making mana for @p activator (@p amount: how much, nullopt when unknown); empty when no
/// line could. A line the filters certainly rule out (ValidCard$, ValidActivator$, ManaAmount$, ValidSA$ spell-only,
/// ActiveZones$) does not count; one the server can't read does. Callers that can't apply a replacement refuse the
/// automated mana and leave it to the player.
QString producingReplacer(Server_Game *game,
                          const rules::CardScriptLibrary &library,
                          const Server_Card *source,
                          Server_Player *activator,
                          std::optional<int> amount);

/// What makes the mana a ProduceMana line is judged for.
enum class MadeBy
{
    Tap,     ///< the ability of the permanent tapped for mana
    Trigger, ///< a triggered mana ability that adds a bonus to it (Wild Growth)
};

/// MANA-PRODUCE-REPLACE: what the readable ProduceMana lines do to the mana @p source makes for @p activator.
struct ManaReplacement
{
    QString mana;            ///< the ability's mana after the replacement
    QString refuse;          ///< non-empty: a line applies that the server can't judge or apply; the tap is refused
    bool needsColor = false; ///< a "colour of your choice" line applies and no colour was given: ask for one
};
/// Applies every ProduceMana replacement that covers @p mana, made by one ability of @p source for @p activator.
/// @p amount: how much the ability makes, nullopt when unknown. Of the orders the player may choose (CR 616.1), the
/// one that makes the most is used; when the type depends on the order, it is refused rather than guessed. The bonus
/// of a triggered mana ability is not made by the tapped permanent (CR 605.1b), so it takes its own call:
/// MadeBy::Trigger, with the trigger's source (null when it is gone) and controller. Only a line about the abilities a
/// player controls (`ValidSA$`, False Dawn) covers it.
ManaReplacement replaceProduced(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                const Server_Card *source,
                                Server_Player *activator,
                                const QString &mana,
                                std::optional<int> amount,
                                MadeBy madeBy,
                                int chosenColor = -1);
} // namespace manareplace

/// One reversible mana action by a player, kept in that player's own history (docs/forge-rules.md, "Mana and
/// costs").
struct ManaRecord
{
    enum Kind
    {
        TapForMana,
        PayCost,
        PoolEmptied,
        /// UNEARTH-UNDO: one unearth activation, which moved a card from the graveyard to the battlefield and added
        /// its Haste buff and its end-step exile duty. Undoing it reverses all of that and refunds its cost.
        Unearth,
    } kind = TapForMana;
    int cardId = -1;          ///< TapForMana: the permanent tapped. PayCost: the spell on the player's stack
    int cardZoneChanges = -1; ///< PayCost: spell->getZoneChanges() when paid, so recasting from GY doesn't false-match
    QString cardName;         ///< empty for a face-down spell, so notices don't name it
    /// One player who paid mana in this action, with that player's pool counter changes and persistent mana spent.
    /// A TapForMana or PoolEmptied record has one (the acting player); a PayCost record has one for the caster and
    /// one for an Assist helper when they paid part of the cost.
    struct Payer
    {
        int playerId = -1;
        QMap<int, int> counterDeltas;    ///< pool counter id -> net mana added (negative: spent)
        rules::ManaPool persistentSpent; ///< PersistentMana$ True mana spent, restored by undo in the same turn
        rules::ManaPool combatSpent;     ///< CombatMana$ True part of persistentSpent, restored by undo too
        int persistentEpoch = -1;        ///< the turn epoch the mana was spent in
        bool operator==(const Payer &) const = default;
    };
    QList<Payer> payers;
    /// F4-S3: restricted mana this action made float (a tap, or the taps of a payment), and the restricted mana it
    /// spent. Undo puts `lotsSpent` back, then removes `lotsAdded`, with the counters, as one unit.
    QList<rules::ManaLot> lotsAdded;
    QList<rules::ManaLot> lotsSpent;
    /// CS8: the origin of that mana (which permanent it was tapped from) made floating by this action, and spent by it.
    QList<rules::ProvenanceLot> provAdded;
    QList<rules::ProvenanceLot> provSpent;
    /// MANA-ADDKEYWORDS: keyword grants this payment made to the spell from the mana it spent (a `Mana.AddsKeywords`
    /// rider). Undo removes exactly these buffs again.
    QList<EndOfTurnBuff> keywordBuffs;
    /// TapForMana (EXHAUST-MANA): the exhaust ability this used, and the permanent's zoneChanges then.
    QString exhaustKey;
    int exhaustZoneChanges = 0;
    /// TapForMana (MANA-EXERT): this activation exerted the permanent (it was not exerted before); undo clears the mark
    /// while the permanent is still the same object.
    bool exertSet = false;
    int exertZoneChanges = 0;
    /// TapForMana (`returnsAtUntap`): this activation marked the permanent to return to hand at the next untap step.
    bool returnMarkSet = false;
    int returnMarkZoneChanges = 0;
    /// TapForMana (MANA-ACTIVATION-LIMIT): the permanent's `ActivationLimit$` count this used (the `A:` index; -1:
    /// none), the turn epoch it was counted in, and the permanent's zoneChanges then. Undo gives the use back.
    int limitIndex = -1;
    int limitEpoch = -1;
    int limitZoneChanges = 0;
    /// PayCost: the permanents tapped for mana as part of the payment, and the life paid. TapForMana (MANA-TAPX): the
    /// permanent a `tapXType<1/Valid>` cost tapped (`cardId` itself is listed only when its cost has no `T`).
    QList<int> tappedIds;
    QStringList tappedNames;
    /// PayCost: the ability's own source, tapped for the {T} in its cost (-1: none). It is no mana source, so unlike
    /// `tappedIds` it never stands in the way of an undo: a source that has left or was untapped since is left alone.
    int ownTapId = -1;
    QString ownTapName;
    /// TapForMana (MANA-UNTAP-PICK): the permanents an `untapYType<N/Valid>` cost untapped, which may be another
    /// player's; undo taps them again.
    struct UntappedPick
    {
        int playerId = -1;
        int cardId = -1;
        QString name;
        bool operator==(const UntappedPick &) const = default;
    };
    QList<UntappedPick> untappedPicks;
    /// TapForMana: the life the cost asks for (a `PayLife<N>` cost, or the mana cost's life). What was really lost (a
    /// replacement may change it) is a Life step in costSteps(), and only that is undone.
    int lifePaid = 0;
    /// TapForMana (#1985): the painland rider's `DealDamage | Defined$ You` amount. It is damage dealt by the
    /// permanent, not life paid, so it is applied separately from `lifePaid` (damage replacements see it).
    int selfDamage = 0;
    /// PayCost (ALT-COST-PICK): the alternative cost exiled these cards from the hand of `player` (the payer), moved
    /// these permanents (a sacrifice or return, undone with the resolver's own LeaveBattlefield step) and made the
    /// players in `altLifeGains` gain their life.
    struct AltExiled
    {
        int cardId = -1;
        int slot = 0;
        QString name;
        bool discarded = false;  ///< COST-PAID-LKI: discarded to the graveyard (undone from there), not exiled
        bool redirected = false; ///< a discard that an exile-instead effect sent to exile (undone from there)
        bool fromGrave = false;  ///< Escape: exiled from the graveyard (undone back to it), not from the hand
        bool operator==(const AltExiled &) const = default;
    };
    QList<AltExiled> altExiled;
    /// TapForMana: the card pick was `CollectEvidence<N>`: the picks were exiled as collecting evidence, which the
    /// `Mode$ CollectEvidence` trigger hears (the amount is their summed mana value).
    bool collectEvidence = false;
    QList<ResolveUndoStep> altLeft;
    struct AltLifeGain
    {
        int playerId = -1;
        int amount = 0; ///< what they really gained (a replacement may change it)
        bool operator==(const AltLifeGain &) const = default;
    };
    QList<AltLifeGain> altLifeGains;
    /// PayCost (UNATTACH-COST): a card taken off its host to pay a granted ability's `Unattach<OriginalHost/...>`
    /// cost, put back on that host by undo.
    struct UnattachedForCost
    {
        int attachedPlayerId = -1;
        int attachedCardId = -1;
        int hostPlayerId = -1;
        int hostCardId = -1;
        quint64 timestamp = 0;
        bool operator==(const UnattachedForCost &) const = default;
    };
    QList<UnattachedForCost> unattachedForCost;
    QList<int>
        exiledWithIds; ///< PayCost: ids of the exiled-with records the cost's exiled cards got; undo removes them
    bool optionalCostRecorded = false; ///< PayCost: the payment made the bargain or casualty sacrifice or the teamwork
                                       ///< or conspire tap; undoing it clears that
    bool giftRecorded =
        false; ///< PayCost (GIFT): the payment recorded who the gift was promised to; undoing it forgets that
    bool mutateRecorded =
        false; ///< PayCost: the payment marked the spell as a mutating cast; undoing it clears the mark
    bool overloadRecorded = false;  ///< PayCost: the payment marked the spell overloaded; undoing it clears the mark
    bool evokeRecorded = false;     ///< PayCost: the payment marked the spell evoked; undoing it clears the mark
    bool surgeRecorded = false;     ///< PayCost: the payment marked the spell surged; undoing it clears the mark
    bool impendRecorded = false;    ///< PayCost: the payment marked the spell impended; undoing it clears the mark
    bool bestowRecorded = false;    ///< PayCost: the payment marked the spell bestowed; undoing it clears the mark
    bool webSlingRecorded = false;  ///< PayCost: the payment marked the spell web-slinged; undoing it clears the mark
    bool warpRecorded = false;      ///< PayCost: the payment marked the spell warped; undoing it clears the mark
    bool prototypeRecorded = false; ///< PayCost: the payment marked the spell prototyped; undoing it clears the mark
    bool dashRecorded = false;      ///< PayCost: the payment marked the spell dashed; undoing it clears the mark
    bool blitzRecorded = false;     ///< PayCost: the payment marked the spell blitzed; undoing it clears the mark
    /// PayCost (Disturb, More Than Meets the Eye): the payment made the spell its back face; undoing it puts
    /// `faceBefore` (the face it was cast as) back.
    bool faceRecorded = false;
    QString faceBefore;
    bool escapeRecorded = false; ///< PayCost: the payment marked the spell cast with Escape; undoing it clears the mark
    bool exileRecorded =
        false; ///< PayCost (Disturb): the payment marked the spell exile-instead-of-graveyard (CR 702.146b)
    /// CAST-OPTION: the payment stored the chosen cast option on the spell; undoing puts the previous one back.
    bool castOptionRecorded = false;
    QString castOptionBefore;
    bool castExilesBefore = false;
    QString castLeaveReasonBefore;
    /// PayCost (KW-MORPH): the payment turned permanent `cardId` on the payer's battlefield face up (Command_FlipCard
    /// pay_cost); undoing it turns the permanent face down again, while it is still face up there.
    bool turnedUpRecorded = false;
    FaceDownBy faceDownByBefore = FaceDownBy::Other; ///< how it had come to be face down, for that undo
    /// PayCost (ROOM-UNLOCK): the payment unlocked `unlockedDoor` of Room `cardId`; undoing it locks only that door
    /// again (keeping doors unlocked later) and restores the resulting face, while the door is still open.
    bool unlockedRecorded = false;
    QString unlockedDoor;
    QStringList doorsBefore;
    QString doorFaceBefore;
    /// PayCost (`IgnoreEffectCost$`): the payment let the payer ignore the statics of permanent `cardId` of player
    /// `ignoredControllerId`; undoing it restores them, while that is unused.
    int ignoredControllerId = -1;
    /// PayCost (T8-412): the counters `cardId` got as it turned up (a `Event$ TurnFaceUp` replacement, Megamorph);
    /// undoing the payment takes them off again (one unit with the turn-down).
    QList<std::pair<QString, int>> turnUpCounters;
    bool manaSpentRecorded =
        false; ///< PayCost (K-TAIL): the payment recorded the mana spent on the spell; undoing it forgets it
    /// CS3: the payment recorded whether the alternative cost was the one paid (`Count$AltCost`); undoing it forgets
    /// it.
    bool altCostRecorded = false;
    bool cleaveLine = false; ///< PayCost: the card has a cleave line, so paying either cost rejudges its arrows
    /// PayCost (FORETELL-PAY): the payment was the {2} for foretelling card `cardId` (face down in the payer's exile);
    /// undoing it returns the card to hand, while it is still there foretold.
    bool foretoldRecorded = false;
    /// PayCost (KW-PLOT): the payment was the plot cost of card `cardId` (face up in the payer's exile); undoing it
    /// returns the card to hand, while it is still there plotted.
    bool plotRecorded = false;
    /// PLOT-ZONE: the plotted card came off the top of the library; undoing puts it back there instead of to hand.
    bool plotFromLibrary = false;
    /// PayCost (COMPANION): the payment was the {3} for putting companion `cardId` into the payer's hand from the
    /// sideboard; undoing it returns the card to the sideboard and gives the once-per-game action back.
    bool companionRecorded = false;
    bool kickRecorded = false; ///< PayCost: the payment set the spell's kick count or Buyback; undoing it clears them
    /// A tap cost's cards were noted for a static AbilityCast line: the newest resolve record then (-1: none). A
    /// record after it may be that line's run, which has to be undone before this payment. Cleared again when the
    /// trigger offers find no line that reads the note (Server_Player::clearTappedNote).
    bool tappedNoted = false;
    int tappedNoteResolveId = -1;
    bool paidRecorded =
        false; ///< PayCost (COST-PAID-LKI): the payment set the ability token's paid-card facts; undoing clears them
    /// PayCost (KW-SADDLE): what each creature tapped to saddle remembered before the payment (card id, epoch, Mount
    /// ids); undoing the payment puts it back.
    struct SaddlerBefore
    {
        int cardId = -1;
        int epoch = -1;
        QList<int> mountIds;
        bool operator==(const SaddlerBefore &) const = default;
    };
    QList<SaddlerBefore> saddlersBefore;
    bool crewRecorded = false; ///< PayCost (KW-CREW-COST): the payment tapped a Crew ability's crew; undoing it untaps
                               ///< them and drops the ability token
    /// PayCost (KW-NINJUTSU): the payment returned attacker `ninjaCardId` of `player` to hand; undoing it puts the
    /// attack
    /// (`ninjaDefenderPlayer`/`ninjaDefenderCard`, blocked flag) back into the combat and forgets the pending defender.
    bool ninjaRecorded = false;
    int ninjaCardId = -1;
    int ninjaDefenderPlayer = -1;
    int ninjaDefenderCard = -1;
    bool ninjaEnteredAttacking = false;
    bool xRecorded = false; ///< PayCost: the payment set the spell's xPaid; undoing it clears it
    /// PayCost (PW-LOYALTY): the payment moved the loyalty counters of permanent `loyaltySourceId` by `loyaltyDelta`
    /// (from `loyaltyBefore`) and used its turn's loyalty activation (`loyaltyPrevEpoch` is what it held before).
    bool loyaltyRecorded = false;
    int loyaltySourceId = -1;
    QString loyaltySourceName;
    int loyaltyDelta = 0;
    int loyaltyBefore = 0;
    int loyaltyPrevEpoch = -1;
    /// PayCost (COST-COUNTERS-REMOVED): the payment took `counterAllRemoved` counters of type `counterAllType` off
    /// permanent `counterAllSourceId`; undoing it gives them back and clears the spell's count.
    bool counterAllRecorded = false;
    int counterAllSourceId = -1;
    QString counterAllType;
    int counterAllRemoved = 0;
    /// PayCost (COST-ROLL-X): the payment rolled a die for a `RollDice<1/SIDES/NAME>` cost. The roll can't be taken
    /// back, so the payment can't be undone.
    bool rollRecorded = false;
    /// PayCost (GRANTED-COST): what a granted ability's cost did to its source `selfCostSourceId`: untapped it (`Q`),
    /// and/or took `selfCounterRemoved` of its `selfCounterBefore` counters of type `selfCounterType`.
    int selfCostSourceId = -1;
    bool selfUntapped = false;
    QString selfCounterType;
    int selfCounterRemoved = 0;
    int selfCounterBefore = 0;
    /// TapForMana (STORAGE-MANA): the cost removed `xRemoved` counters of type `xCounter` from the permanent, which
    /// held `xBefore`.
    QString xCounter;
    int xRemoved = 0;
    int xBefore = 0;
    /// TapForMana (MANA-SUB): the SVar of the `SubAbility$` rider the mana ability ran with the mana (empty: none) and
    /// the resolver's record of it, so undoing the mana undoes the rider (life, cards drawn, counters) first.
    QString riderSvar;
    std::shared_ptr<ResolveRecord> riderRecord;
    /// The undo steps of riderRecord for what the costs and the permanent's own damage did, made when there is none:
    /// every life change of every player (paid, lost to damage, gained by a prevention shield or lifelink), a used up
    /// shield, milled cards. Undoing the mana undoes them newest first. @p player is the one whose mana it is.
    QList<ResolveUndoStep> &costSteps(const Server_Player *player);
    /// TapForMana (T8-445): one entry per `T:Mode$ TapsForMana` bonus whose `SubAbility$` rider fired (Barbflare
    /// Gremlin's damage). @c svar is the rider to run, @c sourceId the enchantment holding the trigger, and @c record
    /// the resolver's record, so undoing the mana undoes the rider too. Kept apart from @c riderSvar: a bonus's source
    /// is the enchantment, not the tapped permanent.
    struct BonusRider
    {
        QString svar;
        int sourcePlayerId = -1; ///< who controls that enchantment (not always the player who tapped)
        int sourceId = -1;
        std::shared_ptr<ResolveRecord> record;
        bool operator==(const BonusRider &) const = default;
    };
    QList<BonusRider> bonusRiders;
    /// The face holding `riderSvar` for a granted ability (empty: the permanent's own), and whether the rider asks
    /// something: it is then left on the stack as `riderTokenId` for its controller to resolve.
    QString riderFace;
    bool riderAsks = false;
    int riderTokenId = -1;
    /// The waiting rider's question has been put to its controller (a scry shows the top card) and the rider has not
    /// finished resolving since, so the mana can't be undone: cancelling the question doesn't unsee the cards.
    bool riderAsked = false;
    /// TapForMana (MANA-S9): the ability's cost had no `T`, so nothing was tapped (and undo untaps nothing).
    bool notTapped = false;
    /// TapForMana (MANA-Q): the ability's cost had `Q` instead of `T`: the permanent was untapped, and undo taps it.
    bool untappedSource = false;
    /// TapForMana (MANA-S9): the cost sacrificed the permanent. The step is the resolver's own LeaveBattlefield undo
    /// (state, attachments, place), filled when the move is made; undo puts the permanent back with it.
    bool sacrificed = false;
    /// The sacrificed permanent went to its owner's `Exile` or `Hand` instead (an `Exile<1/CARDNAME>` or
    /// `Return<1/CARDNAME>` cost, not a sacrifice); empty: the graveyard.
    QString leftTo;
    /// MANA-SAC: the cost sacrificed this other permanent (a `Sac<1/Valid>` cost), not the one tapped; -1: none or
    /// self.
    int sacrificedCardId = -1;
    /// MANA-X-SAC: every permanent a `Sac<X/Valid>` cost sacrificed (sacrificedCardId is the first); empty otherwise.
    QList<int> sacrificedCardIds;
    /// X-PAID: X for the rider's `Count$xPaid` (the permanents a `Sac<X>`/`tapXType<X>` cost took, or the counters a
    /// `SubCounter<X/TYPE>` cost removed); -1 when the cost has no X.
    int xPaid = -1;
    /// COST-PAID-LKI: the last-known facts of the cards a mana ability's cost moved, tapped or exiled, set on the
    /// rider's token like CostPayer's paid cards.
    QList<rules::CardFacts> paidSacrificed;
    QList<rules::CardFacts> paidDiscarded;
    QList<rules::CardFacts> paidExiled;
    QList<rules::CardFacts> paidReturned;
    QList<rules::CardFacts> paidTapped;
    ResolveUndoStep leftStep;
    /// TurnHistory snapshot before a sacrificed mana tap so Command_UndoMana restores it.
    std::shared_ptr<const rules::TurnHistory> turnHistoryBefore;
    int turnHistoryEpoch = -1;
    /// Trigger offer tokens (player id, stack card id) created by tapping for mana (e.g. City of Brass Taps trigger);
    /// withdrawn atomically if the mana action is undone.
    QList<QPair<int, int>> offeredTokens;
    /// Unearth: the turn epoch and zone-change count of the unearthed permanent when it was put onto the battlefield,
    /// and the exact Haste buff added. Its undo is refused once the permanent left the battlefield (a new object) or
    /// the turn changed, and removes the buff, the exile duty and the unearthed flag as it moves it back.
    int unearthTurnEpoch = -1;
    int unearthZoneChanges = -1;
    EndOfTurnBuff unearthHaste;
    int serial = 0; ///< set by recordManaAction: a later action of this player has a higher one
};

/// GRANTED-COST: why @p source, on @p player's battlefield, can't pay the `Q` and `SubCounter<N/TYPE>` parts of a
/// granted ability's cost right now; empty when it can, or the cost has neither.
QString grantedSelfCostRefusal(Server_Game *game,
                               const rules::CardScriptLibrary &library,
                               const Server_Player *player,
                               const Server_Card *source,
                               const rules::Cost &cost);

/// One selectable option in a NeedsChoice response, carrying which ability it activates and any secondary effects.
struct ManaChoiceOption
{
    int abilityIndex = 0;
    QString abilityKey; ///< `G:<controllerId>:<grantorId>:<SVar>` for a granted ability (it wins over abilityIndex),
                        ///< else empty
    QString mana;
    int amount = 1;
    int selfDamage = 0;
    int lifeCost = 0;
    bool sacrificesSelf = false;
    int triggerDamage = 0;
    /// MANA-SAC: the cost also sacrifices another permanent matching this (empty: no). MANA-TAPX: or taps one; the text
    /// then starts with "untapped".
    QString sacrificeCost;
    QString manaCost;    ///< the mana the ability itself costs (`1`, `U B`), empty when it costs none
    QString restriction; ///< what the mana may be spent on, empty when anything
    /// What else using the ability costs or does (counters, a rider, no untap...), only compared: never sent.
    QString others;

    /// Whether the player loses nothing when only one of the two is offered: they differ at most in which ability it
    /// is.
    [[nodiscard]] bool sameForPlayer(const ManaChoiceOption &other) const;
};

/// What a tap for mana did or why it did not.
struct ManaTapResult
{
    enum Status
    {
        Done,        ///< tapped and the mana added; `record` is set (from check(): it can be done)
        NeedsChoice, ///< nothing changed; `options` and `amount` say what to send
        Refused,     ///< nothing changed; `reason` says why
    } status = Refused;
    bool unsupported = false; ///< Refused because the server does not model it (the client may fall back)
    ManaRefusal refusalKind = ManaRefusal::Other; ///< Refused: the kind of reason (web#854)
    QString reason;
    QStringList options;                     ///< letters to choose each mana from
    QList<ManaChoiceOption> detailedOptions; ///< per-option ability index and secondary effects (NeedsChoice)
    /// MANA-SAC (NeedsChoice): the permanents the ability's `Sac<1/Valid>` cost may sacrifice (MANA-TAPX: that
    /// its `tapXType<1/Valid>` cost may tap); send one back.
    QList<int> sacrificeCandidates;
    /// cockatrice-commander#1164 (NeedsChoice): the different ways the pool can pay the ability's own mana cost; send
    /// one back as the spend.
    QList<rules::ManaPool> spendOptions;
    int amount = 0;
    int abilityIndex = 0;
    QString abilityKey;                 ///< set when the ability is a granted one
    bool restricted = false;            ///< the ability's mana is restricted; it was added as plain mana
    rules::ManaRestriction restriction; ///< F4-S2: that restriction, read by CostPayer to warn about a mismatch
    bool restrictionMixed = false;      ///< several abilities with different restrictions were combined
    bool convoke = false; ///< KW-CONVOKE: a creature tapped to help cast a spell; its "mana" is not mana (no
                          ///< tapped-for-mana event)
    /// The ability's cost has more than `T` and life (mana from the pool, or a sacrifice): Command_PayCost's taps
    /// refuse it, because its payment is not part of paying a spell.
    bool extraCost = false;
    QString produced; ///< letters added, in order (Done; from check() also when only `spendOptions` is asked)
    ManaRecord record;
};

/// An untapped permanent the server can tap for mana, one entry per mana ability.
struct ManaSource
{
    int cardId = -1;
    QString cardName;
    int abilityIndex = 0;
    QString abilityKey; ///< set for a granted ability (AddAbility$); it wins over abilityIndex
    QString produces;   ///< every letter it adds when !choose, else the letters to choose from
    bool choose = false;
    int amount = 0;
};

/**
 * Taps a permanent for mana by its Forge mana ability and adds the mana to the six stock pool counters.
 * Knows nothing about commands, so a later priority engine can call it directly.
 */
class ManaTapper
{
public:
    ManaTapper(Server_Game *game, Server_Player *player, const rules::CardScriptLibrary &library);

    /// @p card must be on the player's battlefield. @p abilityIndex < 0 inspects all currently activatable
    /// tap-mana abilities on @p card (prompting across them when 2+ options exist, or running the sole option).
    /// @p choice is one letter per mana, or a single letter for all of them. Checks everything before changing
    /// anything.
    /// @p abilityKey, when set, names a granted ability and wins over @p abilityIndex.
    ManaTapResult tap(Server_Card *card,
                      int abilityIndex,
                      const QStringList &choice,
                      GameEventStorage &ges,
                      const QString &abilityKey = QString()) const;

    /// What tap() would do, changing nothing. Done means apply() can make it happen.
    /// @p gatesOnly (summary()): only answer whether the ability may be activated. It stops before what it adds is
    /// worked out, and doesn't refuse because @p card is (un)tapped or the pool can't pay the ability's mana cost now.
    ManaTapResult check(Server_Card *card,
                        int abilityIndex,
                        const QStringList &choice,
                        const QString &abilityKey = QString(),
                        bool gatesOnly = false) const;
    /// Evaluates all activatable mana abilities on @p card when no specific abilityIndex was chosen.
    ManaTapResult checkAny(Server_Card *card, const QStringList &choice) const;
    /// web#854: every mana ability of @p card as clients are told it, the free ones first, whether or not it is
    /// tapped. Empty unless card effects are automated and @p card is a face-up permanent on the battlefield.
    ManaSummary summary(Server_Card *card) const;
    /// KW-CONVOKE (CR 702.51): an untapped creature the player controls, tapped to pay {1} or one mana of its colour.
    /// @p letter is the pool type the payment gets (`WUBRG`, or `C` for a colourless creature); null: the server picks,
    /// taking the first of @p preferred the creature can pay. Done means it can be tapped.
    ManaTapResult checkConvoke(Server_Card *card, QChar letter, const QString &preferred = QString()) const;
    /// Taps the card and adds the mana of a Done result from check(), applying its self-damage as damage and
    /// recording the trigger offers it made in @p checked.
    void apply(ManaTapResult &checked, GameEventStorage &ges) const;
    /// Like apply(), and records what a sacrifice cost moved and what a `SubAbility$` rider did in @p record (for
    /// undo).
    void applyRecording(ManaTapResult &checked, GameEventStorage &ges) const;

    /// The player's untapped, face-up permanents with a mana ability the server can use. Empty while a
    /// permanent that may change what lands tap for is out (tap() refuses then too).
    /// @p purpose: what is being paid for. A restricted source is listed only when its restriction answers Yes for it;
    /// without a purpose no restricted source is listed.
    QList<ManaSource> sources(const rules::SpendPurpose *purpose = nullptr) const;

    /// AUTO-TAP: an option of autoTapSources() whose tap deals damage to the player, and what that damage comes from.
    struct AutoTapPain
    {
        const Server_Card *card = nullptr;
        int abilityIndex = 0;
        QString abilityKey;
        int lifeCost = 0;
        int selfDamage = 0;  ///< the mana ability's own damage (a painland)
        int tapDamage = 0;   ///< the damage of its "whenever this becomes tapped" trigger (City of Brass)
        bool usesUp = false; ///< a shield or a once-only line changes the damage: the next tap may not have it
    };

    /// AUTO-TAP: permanent candidates and their cost-free/life-costed mana options for the auto-tap solver. Each
    /// option's life loss and warning are those of a first tap now; @p pains gets the ones that deal damage.
    QList<rules::AutoTapPermanent> autoTapSources(const rules::SpendPurpose *purpose,
                                                  const QSet<int> &excludedIds = {},
                                                  bool *hasManualOnly = nullptr,
                                                  QList<AutoTapPain> *pains = nullptr) const;

    /// AUTO-TAP: the plan for @p cost from autoTapSources(). The life it costs and its warnings are judged for its taps
    /// one after the other, so a prevention shield is counted only for as many of them as it covers.
    rules::AutoTapPlan autoTap(const rules::Cost &cost,
                               const rules::AutoTapFloating &floating,
                               const rules::SpendPurpose *purpose,
                               const QSet<int> &excludedIds,
                               const rules::ManaConversion &conversion,
                               int maxPayableLife,
                               bool *hasManualOnly) const;

    /// MANA-SAC: the permanent a `Sac<1/Valid>` cost sacrifices, or a `tapXType<1/Valid>` cost taps
    /// (Command_TapForMana::sacrifice_card_id); -1: not chosen, so check() answers NeedsChoice with the candidates.
    void setSacrificeChoice(int cardId)
    {
        sacrificeChoice = cardId;
    }

    /// cockatrice-commander#1164: the mana to spend on the ability's own mana cost (Command_TapForMana::spend), used
    /// when the pool can pay it more than one way; unset, check() answers NeedsChoice with the spend options.
    void setSpendChoice(const std::optional<rules::ManaPool> &spend)
    {
        spendChoice = spend;
    }

    /// Pool counter id for a mana letter (W U B R G C), or -1.
    static int counterIdFor(const Server_Player *player, QChar letter);

    /// Reverses @p record (either kind). Empty string on success, else the reason nothing changed.
    static QString undo(Server_Game *game,
                        Server_Player *player,
                        const ManaRecord &record,
                        GameEventStorage &ges,
                        bool checkOnly = false);

private:
    /// AUTO-TAP: what one tap of @p pain costs, after the events in @p use.
    struct AutoTapPrice
    {
        int lifeLoss = 0;
        QString warning;
        bool usesUp = false;
        bool refused = false; ///< the tap would be left to the player (immediateDamageRefusal)
    };
    AutoTapPrice autoTapPrice(const AutoTapPain &pain, damageplanner::DamageForecastUse &use) const;

    /// MANA-SUB: resolves the rider through the generic resolver on a throwaway trigger token, filling
    /// record.riderRecord.
    void runRider(ManaTapResult &checked, GameEventStorage &ges) const;

    /// T8-445: resolves a TapsForMana bonus's `SubAbility$` rider through the generic resolver on a throwaway trigger
    /// token whose source is the enchantment and whose `TriggeredCard` is the tapped permanent, filling
    /// record.bonusRiderRecord.
    void runBonusRider(ManaTapResult &checked, GameEventStorage &ges) const;

    /// MANA-SAC: the permanents on the player's battlefield @p ability's sacrifice cost may take (never @p source).
    QList<Server_Card *> sacrificeCandidates(const rules::ManaAbility &ability, const Server_Card *source) const;

    /// MANA-TAPX: the untapped permanents on the player's battlefield @p ability's `tapXType<N/Valid>` cost may tap
    /// (never @p source when the cost also has `T`). Summoning sickness does not matter (CR 302.6).
    QList<Server_Card *> tapCandidates(const rules::ManaAbility &ability, const Server_Card *source) const;

    Server_Game *game;
    Server_Player *player;
    const rules::CardScriptLibrary &library;
    int sacrificeChoice = -1;
    std::optional<rules::ManaPool> spendChoice;
};

/// A cost-changing static the planner applied to a spell's cost (CM-S2).
struct CostAdjustment
{
    int cardId = -1;
    QString cardName;
    bool raise = false;
};

/// What Command_PayCost asks for, independent of the protocol.
struct CostPayRequest
{
    /// A Tap whose abilityIndex is this taps the creature to convoke instead of tapping it for mana; `choice` is then
    /// the one colour letter it pays (absent: the server picks, preferring a coloured pip the cost still needs).
    static constexpr int kConvokeAbilityIndex = -2;

    struct Tap
    {
        int cardId = -1;
        int abilityIndex = 0;
        QString abilityKey; ///< a granted mana ability's key; wins over abilityIndex
        QStringList choice;
    };

    bool preview = false;
    bool hasPayment = false; ///< the caster picked `payment` (paid as given; refused only by F4-S4, below)
    /// F4-S4: the client can show a restriction refusal. Without it a chosen payment is never refused for its
    /// restriction (it is paid with a warning). With it, a chosen spend (or requested tap) of restricted mana its
    /// restriction forbids changes nothing and is answered with the reasons, unless `force` is set. `force` counts only
    /// together with `hasPayment`. Both are kept in the stored request, so the re-run after a prompt behaves the same.
    bool understandsRefusal = false;
    bool force = false;
    rules::ManaPool payment;
    bool hasLife = false; ///< `life` overrides the cost's own PayLife amount
    int life = 0;
    QList<Tap> taps;             ///< permanents to tap for mana before paying
    QSet<int> excludedSourceIds; ///< AUTO-TAP: permanent card IDs excluded from auto-tap suggestions
    bool hasX = false;           ///< the payer chose X: each X in the cost is paid as @c x generic mana
    int x = 0;
    bool hasKicks = false; ///< the payer chose how many times to kick (ALT-S3)
    int kicks = 0;
    bool buyback = false; ///< pay the Buyback cost too
    bool altCost = false; ///< pay the spell's AlternativeCost static instead of its mana cost (ALT-COST)
    /// An older client set alt_cost explicitly to false: that names the normal cost when it is possible.
    bool hasAltCostFlag = false;
    /// CAST-OPTION: the cast option key the payer chose (Response_CardSupport.alt_costs[].option). When absent, the
    /// normal cost is used when possible (in hand/command or through a plain permission); outside hand/command a free
    /// or alternative-mana permission wins over it, and a sole permission or graveyard keyword is used otherwise.
    /// Alternative costs are never guessed: an unresolved choice among several options is refused.
    bool hasCastOption = false;
    QString castOption;
    /// ALT-COST-PICK: what the payer picked for the alternative cost's card or opponent part: card ids (hand cards or
    /// permanents) or one player id. Not a protocol field: the server asks with a prompt and fills this from the
    /// answer.
    bool hasAltPicks = false;
    QList<int> altPicks;
    /// KW-CONVOKE: the creatures the payer chose in the convoke prompt (none is a valid answer). Not a protocol field.
    bool convokeAnswered = false;
    QList<int> convokePicks;
    /// KW-HARMONIZE: the creature the payer taps to reduce the cost by its power (-1: none, a valid answer). It is not
    /// one of convokePicks: a spell may have Harmonize and Convoke at once. Not protocol fields.
    bool harmonizeAnswered = false;
    int harmonizePick = -1;
    bool harmonizePrompt = false; ///< the pending prompt asks for the harmonize creature
    bool convokePrompt = false;   ///< the pending prompt asks for convoke creatures, not an alternative-cost pick
    /// KW-ASSIST (CR 702.132): the caster named a player (stage 1), who said how much generic mana they pay from their
    /// own pool (stage 2). Not protocol fields: the server asks with prompts and fills these from the answers.
    bool assistAnswered = false; ///< both questions are done (a payer of 0 is a valid answer)
    int assistPayerId = -1;      ///< the player the caster named, -1 for none
    int assistAmount = 0;        ///< generic mana that player pays
    int assistStage = 0;  ///< the pending prompt: 1 asks the caster for the player, 2 asks that player for the amount
    bool hasCost = false; ///< pay @c cost instead of the card's own (a keyword cost such as Cycling)
    /// F4-S7: what a @c hasCost payment is for, so restricted mana is judged against it: Ability (cycling, unearth: the
    /// card is the source), Foretell or TurnFaceUp (special actions, CR 116). Other leaves every restriction Unknown.
    rules::SpendPurpose::Kind purposeKind = rules::SpendPurpose::Other;
    QString turnUpKeyword; ///< TurnFaceUp: "Morph" or "Disguise" (never anything from the card's hidden face)
    rules::Cost cost;
};

/// The plan CostPayer made, and what it did.
struct CostPayResult
{
    enum Outcome
    {
        Paid,    ///< the sources were tapped and the payment spent; `record` is set
        NotPaid, ///< nothing changed: a preview, a choice is needed, or the pool is short
        Refused, ///< nothing changed: the request can't be carried out (`reason`)
    } outcome = NotPaid;
    QString reason;
    rules::PaymentPlan plan; ///< planned from the board (and the requested taps) on this call
    int commanderTax = 0;
    /// the spend is the printed mana cost as written (no conversion, modifier, tax, convoke, kicker or alternative
    /// cost), so Count$xColorPaid may split X by colour
    bool spendMatchesPrintedCost = false;
    bool costMayChange = false; ///< a cost change the server can't compute is about (cost keyword, SetCost, conditional
                                ///< or unreadable Reduce/RaiseCost); auto-pay is off
    QList<CostAdjustment> adjustments; ///< Reduce/RaiseCost statics applied; `plan.effectiveCost` includes them
    rules::Cost baseCost; ///< the cost without them (commander tax included), meaningful when adjustments is not empty
    rules::ManaPool pool; ///< the pool after the requested taps
    rules::PaymentChoice spend; ///< what is (or was, or would be) spent
    QStringList issues;         ///< advisory, in words
    /// F4-S4: set only for a client that understands them. A refusal is outcome NotPaid with these filled (and also in
    /// `issues`); an unpaid auto-pay lists the restricted mana left out. Never names a face-down spell.
    QStringList restrictionRefusals;
    rules::ManaPool restrictedPool; ///< floating mana whose restriction forbids this payment
    bool xCharged = false;          ///< the cost had X and the request's x is in the plan
    int xValue = 0;
    bool optionalCostCharged =
        false;                     ///< the bargain or casualty sacrifice or the teamwork or conspire tap is in the plan
    bool optionalCostGone = false; ///< Refused: nothing is left to pay that optional cost with
    bool giftCharged = false;      ///< the payer answered the gift question: `giftValue` is the opponent (or -1, none)
    int giftValue = -1;
    bool kickCharged = false; ///< the request's kicks (or Buyback) are in the plan
    int kicksValue = 0;
    bool replicateCharged =
        false; ///< the request's count is a Replicate count (REPLICATE): `replicatesValue` is in the plan
    int replicatesValue = 0;
    bool repeatedCostCharged =
        false; ///< the request's count is a RepeatedCost count (PSEUDO-KICKER): `repeatedCostValue` is in the plan
    int repeatedCostValue = 0;
    bool buybackCharged = false;
    bool mutateCharged = false;    ///< altCharged, and the alternative cost is a Mutate cost
    bool overloadCharged = false;  ///< altCharged, and the alternative cost is an Overload cost
    bool evokeCharged = false;     ///< altCharged, and the alternative cost is an Evoke cost
    bool surgeCharged = false;     ///< altCharged, and the alternative cost is a Surge cost
    bool impendCharged = false;    ///< altCharged, and the alternative cost is an Impending cost
    bool bestowCharged = false;    ///< altCharged, and the alternative cost is a Bestow cost
    bool webSlingCharged = false;  ///< altCharged, and the alternative cost is a Web-slinging cost
    bool warpCharged = false;      ///< altCharged, and the alternative cost is a Warp cost
    bool prototypeCharged = false; ///< altCharged, and the alternative cost is a Prototype cost
    bool dashCharged = false;      ///< altCharged, and the alternative cost is a Dash cost
    bool blitzCharged = false;     ///< altCharged, and the alternative cost is a Blitz cost
    QString backFaceCharged; ///< altCharged, and the alternative cost casts the card as this back face (CastFace$ Back)
    bool faceDownCharged = false; ///< KW-MORPH: the spell is face down and was priced {3} (Morph or Disguise)
    bool altCharged = false;      ///< the plan's cost is the spell's alternative cost
    bool cleaveCharged = false;   ///< altCharged, and the alternative cost is the spell's Cleave line
    QString altCostText; ///< altCharged: the alternative cost as written (`0`, `PayLife<1> ExileFromHand<1/..>`)
    QString altCostKind; ///< altCharged: the alternative-cost kind (`Prowl`, `Sneak`, `Spectacle`, `Mayhem`, ...)
    /// ALT-COST-PICK: the payment is ready but the alternative cost needs the payer's pick first (nothing was paid).
    struct AltPickOption
    {
        int id = -1; ///< a card id, or a player id for an opponent pick
        QString label;
        int playerId = -1; ///< whose zone the card is in
        QString zone;      ///< ZoneNames of the card
    };
    struct AltPickNeeded
    {
        bool needed = false;
        bool players = false;   ///< pick an opponent, not cards
        bool convoke = false;   ///< KW-CONVOKE: choose any number (0..count) of creatures to tap
        bool harmonize = false; ///< KW-HARMONIZE: choose a creature to tap for the reduction, or none
        bool anyCount = false;  ///< KW-TEAMWORK: choose one to count of them (the total power is checked)
        bool anyNumber = false; ///< `Sac<X/...>`: choose 0..count of them; the number chosen is X
        int assistStage = 0;    ///< KW-ASSIST: 1 asks the caster which player helps, 2 asks that player how much
        int responderId = -1;   ///< who answers the question; -1 is the payer
        int count = 1;
        QString text;
        QList<AltPickOption> options;
    } altPick;
    QList<ManaSource> sources; ///< untapped sources left to tap
    bool hasAutoTap = false;
    rules::AutoTapPlan autoTap;
    bool autoTapHasManualOnly = false;
    QString cardName;   ///< empty for a face-down spell
    QString castOption; ///< CAST-OPTION: the option key priced (empty when none applied)
    ManaRecord record;
};

/**
 * Pays the cost of a spell on the player's own stack from their pool (docs/forge-rules.md, "Mana and costs"),
 * using rules::planPayment. Advisory: a payment the caster picked is made even when it doesn't
 * match the cost, and the mismatch becomes an issue; the one exception is F4-S4 (CostPayRequest::understandsRefusal):
 * restricted mana its restriction forbids is refused unless the request is forced. Recomputes everything from the
 * board on each call; the only remembered state is the undo record, kept in the player's mana history. Knows nothing
 * about commands.
 */
class CostPayer
{
public:
    /// @p library may be null (no scripts configured): the cost is then unknown, but a chosen payment still works.
    CostPayer(Server_Game *game, Server_Player *player, const rules::CardScriptLibrary *library);

    /// @p spell must be on the player's stack. @p history is the player's mana history (an earlier payment
    /// for the same spell is an issue). With a null @p ges, or a preview, nothing changes.
    CostPayResult pay(Server_Card *spell,
                      const CostPayRequest &request,
                      const QList<ManaRecord> &history,
                      GameEventStorage *ges) const;

    /// Whether the cost of @p ability, an activated ability on the player's stack, is its source's {T} and nothing else
    /// after every cost change the board makes.
    [[nodiscard]] bool costsOnlyOwnTap(Server_Card *ability, const QList<ManaRecord> &history) const;

    /// The ways @p payer may spend mana "as though it were" another kind on a cost that is no spell or ability (an
    /// UnlessCost$, ward): the board's and the Effects' ManaConvert statics that cover every cost.
    static rules::ManaConversion
    unlessConversion(Server_Game *game, const rules::CardScriptLibrary *library, Server_Player *payer);
    /// Tells the players when @p spell, cast by an effect without paying its mana cost, still costs mana because of a
    /// minimum (Trinisphere) or an increase (Thalia): the effect charged nothing, so they pay it by hand.
    void noticeFreeCast(const Server_Card *spell, GameEventStorage &ges) const;
    /// The player's FREE mana: the six pool counters less the restricted mana the ledger holds (F4-S3).
    static rules::ManaPool poolOf(Server_Player *player);
    /// All six pool counters as a ManaPool, restricted mana included.
    static rules::ManaPool countersOf(Server_Player *player);

private:
    Server_Game *game;
    Server_Player *player;
    const rules::CardScriptLibrary *library;
};

/// Canonical tap-for-mana color signature for intelligent land grid grouping: evaluates the card's own printed/copied
/// mana abilities (plus self-matching AddType$ statics such as Urborg/Yavimaya shapes) so removable board statics like
/// Blood Moon do not scramble land organization. Returns WUBRG-ordered colored letters (projecting WUBRG/"Any" lands
/// onto the controller's non-empty commander color identity), "C" for colorless-only lands, or empty when the land
/// produces no mana, has an unchosen dynamic color, or its tap mana is unreadable.
QString landTapManaSignature(Server_Game *game,
                             Server_Player *player,
                             const rules::CardScriptLibrary &library,
                             const Server_Card *card);

namespace serverrules
{

/// Whether @p player can pay the {T} in the cost of an activated ability of @p source now: an untapped permanent on
/// their own battlefield that summoning sickness doesn't stop (CR 302.6; one that can't be read counts as stopped).
bool canPayOwnTap(Server_Player *player, const rules::CardScriptLibrary &library, const Server_Card *source);

} // namespace serverrules

#endif
