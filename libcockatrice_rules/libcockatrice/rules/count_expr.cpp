// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "count_expr.h"

#include "animate_spec.h"
#include "cost.h"
#include "defined_spec.h"

#include <QRegularExpression>
#include <QSet>
#include <cmath>
#include <limits>

namespace rules
{

namespace
{
// Deep SVar chains are common in Forge scripts (one letter per colour, then a count); the limit only has to stop a
// cycle, so it is well above the longest real chain.
constexpr int kMaxSvarDepth = 8;

enum class OpKind
{
    Plus,
    Minus,
    Times,
    NMinus,
    LimitMax,
    LimitMin,
    Twice,
    Thrice,
    HalfUp,
    HalfDown,
    ThirdUp,
    ThirdDown,
    DivideDown,
    DivideUp,
    Mod,
    Pow,
    Abs,
};
} // namespace

struct CountExpr::Node
{
    enum Kind
    {
        Number,
        Cards,
        Hand,
        AllHands,
        LifeLost, ///< Count$AFLifeLost: the life the chain's earlier LoseLife link took
        Domain,
        Ref,
        TargetPower,
        ParentTargetPower,
        SourcePower,
        SourceToughness,
        YourLife,
        YourSpeed,
        MaxSameStoredRolls,    ///< Count$MaxSameStoredRolls: the most stored dice on the source showing one value
        DistinctUnlockedDoors, ///< Count$DistinctUnlockedDoors: different names among your Rooms' unlocked doors
        UnlockedDoors,         ///< Count$UnlockedDoors: the unlocked doors of the Rooms you control
        YourTurns,             ///< Count$YourTurns
        StartingPlayer,        ///< Count$StartingPlayer.A.B
        Night,                 ///< Count$Night.A.B
        InOwnMainPhase,        ///< Count$InOwnMainPhase.A.B
        StartingLife,
        XPaid,
        Convoked,
        XColorPaid, ///< Count$xColorPaid <C>: the mana of colour C (`number`, index in `WUBRGC`) that paid for X
        CostCountersRemoved, ///< SVar$CostCountersRemoved: counters the ability's `SubCounter<All/TYPE>` cost removed
        ChosenNumber,
        TimesKicked,
        TimesCostRepeated, ///< Count$TimesCostRepeated: times a RepeatedCost was paid (not a kick)
        AnnouncedNumber,   ///< Count$AnnouncedNumber.<i>: the i-th count announced while casting (`number`)
        TimesMutated,      ///< Count$TimesMutated: cards merged into the source permanent
        ManaSpentColors,
        ManaSpentTotal,
        ManaSpentFrom, ///< CS9: Count$CastTotalManaSpent <Snow|Treasure|...>: `number` is the ManaOrigin fact index
        TriggeredSpellManaSpent,  ///< TriggeredCard$CastTotalManaSpent: mana spent on the triggering spell
        TriggeredSpellManaColors, ///< TriggeredCard$Converge: colours of mana spent on the triggering spell
        UnrecordedCount,          ///< a count form the server records nothing for yet: always unknown (manual)
        TriggeredSpellKicked,     ///< TriggeredCard$TimesKicked: times the kicker was paid on the triggering spell
        TriggeredSpellBargained,  ///< TriggeredCard$Casualty: 1 when the casualty cost was paid on the triggering spell
        TriggeredSpellReplicated, ///< TriggeredCard$TimesReplicated: times Replicate was paid on the triggering spell
        PromisedGift,
        Kicked,
        OptionalCostPaid,
        Bargained,       ///< Count$Bargained.A.B: A when the bargain cost was paid, else B
        Foretold,        ///< Count$Foretold.A.B: A when the spell was cast foretold, else B
        MaxSpeed,        ///< Count$MaxSpeed.A.B: A when you are at max speed (4), else B
        IsPrime,         ///< Count$IsPrime N.A.B: A when N (a number or SVar, `ref`/`number`) is prime, else B
        AltCostPaid,     ///< Count$AltCost.A.B
        Madness,         ///< Count$Madness.A.B: A when the spell was cast for its madness cost, else B
        EachSpentToCast, ///< Count$EachSpentToCast.<colour>: `number` is the colour's index in `manaSpent`
        Adamant,         ///< Count$Adamant.<Color>.A.B: `number` is the colour's index in `manaSpent`
        TriggerRememberedCmc,
        TriggerLifeAmount,
        TriggerDamageAmount,
        TriggerStormCount,             ///< TriggerCount$CurrentStormCount
        TriggerRollResult,             ///< TriggerCount$Result (a RolledDie trigger)
        TriggerRollHighest,            ///< TriggerCountMax$Result (the highest result of the roll)
        TriggerScryNum,                ///< TriggerCount$ScryNum (a Scry trigger)
        TriggerScryBottom,             ///< TriggerCount$ScryBottom (a Scry trigger)
        TriggerAmount,                 ///< TriggerCount$Amount
        ResolvedThisTurn,              ///< Count$ResolvedThisTurn
        TriggerAttackerCount,          ///< TriggerObjectsAttackers$Amount
        TriggerOpponentsAttackedCount, ///< PlayerCountPropertyYou$OpponentsAttackedThisCombat
        TriggerVotedDiffCount,         ///< TriggeredPlayersOpponentVotedDiff$Amount (a Vote trigger)
        TriggerTargetPlayersCount,     ///< TriggeredPlayersTargets$Amount: the players a damage batch hit
        Compare,
        Random, ///< Count$Random.A.B: a number in [A,B] from the game's RNG (the two branch results are A and B)
        ListProp,
        SourceCounters,
        PlayerCount,
        PlayerCountersAll, ///< PlayerCountPlayers$Counters.ALL: every player counter (poison, energy, ...) of every
                           ///< player
        HighestGraveyard,  ///< PlayerCountPlayers$HighestValidGraveyard Card.YouOwn: the biggest graveyard
        HighestDiscarded, ///< PlayerCountPlayers$HighestValid<zones> Card.IsRemembered+YouOwn after a RememberDiscarded
                          ///< Discard
        OpponentCount,
        TargetHand,
        TargetedControllerZone, ///< TargetedController$CardsInHand / Library / Graveyard (`listProp`)
        TargetHistory,          ///< TargetedPlayer$LifeLostThisTurn / $CardsDrawn (listProp)
        TargetView,             ///< TargetedPlayer$Valid...: `ref` counted with the targeted player as "you" (listName)
        YouActive,              ///< PlayerCountPropertyYou$HasPropertyActive: 1 on your turn, else 0
        YourHand,
        HistoryLifeGained,   ///< Count$LifeYouGainedThisTurn
        HistoryOppLifeLost,  ///< Count$LifeOppsLostThisTurn
        HistoryDrew,         ///< Count$YouDrewThisTurn
        HistoryOppsDrew,     ///< PlayerCountOpponents$CardsDrawn: cards your opponents drew this turn
        HistoryAttackers,    ///< Count$AttackersDeclared
        HistoryAttackersAll, ///< PlayerCountPlayers$AttackersDeclared: creatures declared as attackers by every player
        HistoryAttackerList, ///< Count$CreaturesAttackedThisTurn <selector>: attacking creatures matching it
        HistorySurveilled,   ///< Count$YouSurveilThisTurn
        HistoryScried,       ///< Count$YouScryThisTurn
        AbilityYouCtrl, ///< Count$AbilityYouCtrl A,B,...: how many listed keywords your creatures have between them
        HistorySearchedLibrary,     ///< Count$SearchedLibrary[.Opponent]: libraries searched this turn
        PlayersAttackedYouLastTurn, ///< PlayerCount*$HasPropertyattackedYouTheirLastTurn
        SourceAttacksThisTurn,      ///< Count$CardNumAttacksThisTurn: attacks by the source card
        FinishedEndStepsThisTurn,   ///< Count$FinishedEndOfTurnsThisTurn: end steps finished this turn
        SourceRegeneratedThisTurn,  ///< Count$RegeneratedThisTurn: regenerations of the source card this turn
        TopOfLibraryCmc,            ///< Count$TopOfLibraryCMC: mana value of the top card of your library
        ManaPoolAmount,             ///< Count$ManaPool:All / Count$ManaPool:<color>: mana in your pool
        TeamworkPaid,               ///< Count$Teamwork.<if cast with teamwork>.<if not>
        Party, ///< Count$Party: how many of Cleric, Rogue, Warrior, Wizard your creatures can fill, one creature each
        CastFromHand,            ///< Count$wasCastFromYourHandByYou.A.B
        CastFromGraveyard,       ///< Count$wasCastFromGraveyard.A.B
        CastFromExile,           ///< Count$wasCastFromExile.A.B
        CastFromLibrary,         ///< Count$wasCastFromYourLibrary.A.B
        CastOwnMainPhase,        ///< Count$IfCastInOwnMainPhase.A.B
        CommanderCasts,          ///< Count$TotalCommanderCastFromCommandZone
        TriggeredCommanderCasts, ///< TriggeredCard$CommanderCastFromCommandZone: the cast commander's own count
        YouCastThisGame,         ///< Count$YouCastThisGame
        HistoryRevolt,           ///< Count$Revolt.A.B: a permanent you controlled left the battlefield this turn
        HistoryVoid,      ///< Count$Void.A.B: a nonland permanent left the battlefield or a spell was warped this turn
        HistoryLeftGrave, ///< Count$LeftGraveyardThisTurn <valid>: cards that left a graveyard this turn
        HistoryLifeLost,  ///< Count$LifeYouLostThisTurn
        HistoryExplored,  ///< PlayerCountPropertyYou$ExploredThisTurn: times your permanents explored this turn
        HistoryPlayerSum, ///< PlayerCount*$CardsDiscardedThisTurn / $LifeLostLastTurn, Count$YouDrewLastTurn: the
                          ///< `statName` tally summed over the `listName` players (PropertyYou, Opponents, Players)
        HistoryNonCombatDamage, ///< Count$NonCombatDamageThisTurn <source> Any
        HistoryCounters,        ///< Count$CountersAddedThisTurn <listProp> <listName> <selector>
        HistoryRemovedCounters, ///< Count$CountersRemovedThisTurn <kind> <player>: counters taken off players
        HistoryDamageTaken,     ///< damage to players; `listName` says whose, `listProp` Combat / NonCombat / empty
        HistorySourceDamage,    ///< Count$TotalDamage{DoneBy,Received}ThisTurn (listProp DoneBy / Received)
        HistoryDamageSum,       ///< Count$DamageThisTurn <source> <damaged>: the damage they dealt to them
        HistoryDamageSources,   ///< Count$Num{,Combat}DamageThisTurn <source> <damaged>: the different sources
        HistoryDamageMax,       ///< Count$SingleMaxDamageThisTurn: the largest amount one source dealt at once
        HistoryDamageToSelf,    ///< Count$TotalDamageThisTurn <source>: damage to this card (or the triggered one)
        HistoryMorbid,          ///< Count$Morbid.A.B: a creature died this turn
        HistoryCrime,           ///< Count$CommittedCrimeThisTurn.A.B: you committed a crime this turn
        HistoryEntered,         ///< Count$ThisTurnEntered_<To>[_from_<From>]_<Valid>
        HistoryCast,            ///< Count$ThisTurnCast_<Valid>, Count$CastSinceBeginningOfYourLastTurn_<Valid>
        HistoryActivated,       ///< Count$ThisTurnActivated_<Valid>: activated abilities this turn
        HistorySacrificed,      ///< PlayerCount*$SacrificedThisTurn <Valid>
        HistorySacrificedTypes, ///< PlayerCountPropertyYou$SacrificedPermanentTypesThisTurn
        HighestOppControlled,   ///< PlayerCountOpponents$HighestValid <Valid>: most matching permanents one opponent
                                ///< controls
        HighestOppLifeLost,     ///< PlayerCount*Opponents$HighestLifeLostThisTurn
        HighestAnyLifeLost,     ///< PlayerCountDefinedRegistered$HighestLifeLostThisTurn (any player, incl. eliminated)
        HighestSpeedOthers, ///< PlayerCountDefinedNonTargetedController$HighestSpeed: best speed of the other players
        HighestLifeTotal,   ///< PlayerCountPlayers$HighestLifeTotal: the biggest life total among players in the game
        TiedForHighestLife, ///< PlayerCountPlayers$TiedForHighestLife: how many players share that life total
        PlayersLostLife,    ///< PlayerCount*$HasPropertyLostLifeThisTurn: `listName` players who lost life
        Devotion,           ///< Count$Devotion.<Color>, Count$DevotionDual.<Color>.<Color>: coloured symbols in the
                            ///< mana costs of permanents you control
        HandCards,          ///< Count$ValidHand <sel>: the cards of your hand matching the selector
        LibraryCards,       ///< Count$ValidLibrary <sel>: the cards of your library matching the selector
        PlayersMoreLands,   ///< PlayerCountPropertywithAtLeastNMoreLandsThanYou$Amount: players with N+ more lands than
                            ///< you
        PlayerStat,         ///< the highest or lowest of one public number (`listProp`) among `listName` players
        PlayerProp,      ///< `PlayerCount<set>$<prop>`: one property (`playerMode`, `listProp`) read over a player set
                         ///< (`listName`)
        PlayersStatTest, ///< PlayerCount*$HasProperty<stat><op><n>: `listName` players whose `listProp` passes `cmpOp`
        PlayersControl,  ///< PlayerCountOpponents$HasPropertycontrols<sel>: opponents controlling a match
        OppPoison,       ///< Count$TotalOppPoisonCounters
        Monarch,         ///< Count$Monarch.A.B
        Initiative,      ///< Count$Initiative.A.B
        UrzaLands,       ///< Count$UrzaLands.A.B: you control Urza's Mine, Tower and Power Plant
        Blessing,        ///< Count$Blessing.A.B
        DefenderHand,    ///< TriggeredDefendingPlayer$CardsInHand
        TriggeredPlayerProp, ///< Triggered<Object>$LifeTotal / $CardsInHand / $Counters.<Kind>: a named player's number
        TriggeredPlayerView, ///< Triggered<Object>$Valid...: a selector judged with that player as "you"
        TriggeredTargetStat, ///< TriggeredTarget$LifeTotal / $CardsInHand: the player a DamageDone trigger hit
                             ///< (listProp)
        TriggeredPlayerStat, ///< TriggeredPlayer$CardsInHand / $LifeTotal: the player whose phase began (listProp)
        TriggeredPlayerDomain,        ///< TriggeredPlayer$DomainPlayer: basic land types among that player's lands
        TriggeredPlayerDamageToOpps,  ///< TriggeredPlayer$DamageToOppsThisTurn: damage taken by that player's opponents
        TriggeredPlayerUntappedLands, ///< TriggeredPlayer$NumPowerSurgeLands: untapped lands as the turn began
        TriggeredPlayerLifeStarted,   ///< TriggeredPlayer$LifeStartedThisTurnWith: that player's life as the turn began
        TriggeredPlayerAttackedYou,   ///< ...DefinedTriggeredPlayer$HasPropertyattackedYouTheirCurrentTurn: 1 or 0
        HighestNonTriggered, ///< PlayerCountDefinedNonTriggeredPlayer$HighestValid <Valid>: most matching permanents
                             ///< any other player controls
        HistoryLandsPlayed,  ///< PlayerCountPropertyYou$LandsPlayed
        HistoryOpponentsAttacked,         ///< PlayerCountPropertyYou$OpponentsAttackedThisTurn
        HistoryBeenAttacked,              ///< PlayerCountPropertyYou$HasPropertyBeenAttackedThisCombat
        HistoryCombatDamageSinceLastTurn, ///< PlayerCountPropertyYou$BeenDealtCombatDamageSinceLastTurn
        DungeonsCompleted,                ///< DungeonsCompleted$Amount / $DifferentCardNames / $Valid Card.named<Name>
        EnchantedControllerCreatures,     ///< Count$EnchantedControllerCreatures
        SecondMostProminentColor,         ///< Count$SecondMostProminentColor <selector>
        Presence,     ///< Count$Presence_<Type>.A.B: a <Type> permanent you control, or the optional cost was paid
        MostCardName, ///< Count$MostCardName <selector>: the largest number of matching permanents sharing one name
        MostProminentCreatureType, ///< Count$MostProminentCreatureType <selector>: the largest shared creature type
        ChromaInGrave, ///< Count$ChromaInGrave.<Color>: coloured symbols in the mana costs of your graveyard
    };
    struct Op
    {
        OpKind kind = OpKind::Plus;
        int n = 0;
        std::shared_ptr<const Node> operand; ///< set when the operand names an SVar
    };

    Kind kind = Number;
    int number = 0;
    int number2 = 0; ///< Kicked: the amount when not kicked
    ValidSelector selector;
    /// The SVar a stat test in `selector` names (`powerLEY` names Y), as the count that fills it: evaluated
    /// when this node is, and bound before the selector matches. Never bound at parse time.
    std::shared_ptr<const Node> selectorX;
    bool battlefield = false;
    bool exile = false; ///< `Count$ValidExile <selector>`: count the cards in exile
    bool stack = false; ///< `Count$ValidStack <selector>`: count the cards on the stack
    bool graveyard = false;
    bool hand = false;      ///< `Valid...,Hand <selector>`: count the caster's own hand cards
    bool library = false;   ///< `Valid...,Library <selector>`: count the caster's own library cards
    bool command = false;   ///< `ValidCommand`: count the cards in the command zones (a public zone)
    bool sideboard = false; ///< `ValidSideboard`: count the controller's own sideboard cards
    bool oppHands = false;
    /// `ValidHand ...TargetedPlayer...`: count the targeted player's hand, which the board lists only when an
    /// earlier link of the resolve revealed it.
    bool targetHand = false;
    /// The selector asks whether a card is remembered (`Permanent.IsRemembered`), so the count depends on the zone each
    /// remembered card is in.
    bool readsRemembered = false;
    /// The selector asks which zone a card is in (`Creature.inZoneGraveyard`).
    bool readsZone = false;
    bool colors = false; ///< `$Colors`: the number of distinct colours among the matching cards instead of their count
    QString namedCard;   ///< Cards: `Card.namedAncestral Anger`: only cards with exactly this name count
    QStringList abilityNames;  ///< AbilityYouCtrl: the keywords counted, each once
    QString keywordName;       ///< ListProp `KeywordValue`: the keyword whose values are summed (`TotalValue Bushido`)
    QString devotionColors;    ///< Devotion: colour letters in WUBRG whose symbols count
    bool devotionBonus = true; ///< false for `Count$Chroma`: Devotion-raising statics don't touch it
    bool devotionChosen = false;        ///< `Count$Devotion.Chosen`: the colour comes from BoardView::chosenColor
    bool castGreatestManaValue = false; ///< HistoryCast `$GreatestCardManaCost`: the largest mana value, not the number
    bool cardTypes = false; ///< `$CardTypes`: the number of distinct card types among the matching cards (delirium)
    /// `$CardTypesPermanent`: like `$CardTypes`, but only the permanent card types count (Matzalantli, Korvold).
    bool cardTypesPermanent = false;
    bool distinctCounterKinds = false; ///< `DifferentCounterKinds_<sel>`: the distinct counter kinds among the cards
    QString counterType;   ///< non-empty: add up this counter type (`ALL` for every type) instead of counting cards
    bool selfOnly = false; ///< `ValidSelf`: judge the selector against the source card only
    /// The selector matches only commanders the viewer owns (`Card.IsCommander+YouOwn`): a board that lists
    /// their commanders from every zone (BoardView::ownedCommanders) can answer it without listing a hand or
    /// library card by card.
    bool commandersOnly = false;
    std::shared_ptr<const Node> ref;
    QString cmpOp;                      ///< Compare: EQ NE GE GT LE LT
    int cmpN = 0;                       ///< Compare: what the referenced value is tested against
    std::shared_ptr<const Node> cmpRef; ///< Compare: the right-hand side when it names an SVar
    int thenValue = 0;
    int elseValue = 0;
    /// Compare, Kicked, PromisedGift, Adamant: set when that result names an SVar instead of being a number.
    std::shared_ptr<const Node> thenRef;
    std::shared_ptr<const Node> elseRef;
    QList<Op> ops;
    /// ListProp: which list (`Remembered` or `Targeted`) and what to read from it (`Amount`, `CardPower`,
    /// `CardToughness`, `CardManaCost`, or `Valid` with `selector`).
    QString listName;
    QString listProp;
    /// PlayerProp: which property of the set is read (`Amount`, `Sum`, `Highest`, `Lowest`, `HighestValid`,
    /// `LowestValid`, `Test`, `Condition`, `History`); listProp is the stat or test it applies.
    QString playerMode;
    /// ListProp over TriggeredCard written `TriggeredSpellAbility$`, or TriggeredSpellManaSpent: only a SpellCast
    /// trigger has it.
    bool triggeredSpell = false;
    /// ListProp written `TriggeredSpellAbility$CardManaCost[LKI]`: the mana value of the spell, or of the card the
    /// ability came from, which a final chapter trigger has as well.
    bool triggeredAbilityCost = false;
    /// Cards: `$GreatestCardPower`, `$GreatestCardToughness`, `$GreatestCardManaCost`: the largest value instead of the
    /// count.
    QString greatest;
    /// Cards: `$CardPower`, `$CardToughness`, `$CardManaCost`: the sum of that value over the matching cards.
    QString sumProp;
    /// Cards: `$DifferentCardPower`, ...: how many different values of that stat the matching cards have.
    QString distinctProp;
    /// ListProp: a filter from the list's Defined form (`Remembered.Creature$CardPower`): only matching cards count.
    ValidSelector listFilter;
    bool hasListFilter = false;
    /// ListProp `Valid`: `SharesColorWithOther Remembered` (Grindstone): a card counts only when another card of the
    /// same list shares a colour with it.
    bool sharesColorWithOther = false;
    /// ListProp `Valid`: `.sharesControllerWith Imprinted|Remembered` (Goblin Welder): the other list whose cards'
    /// holders a card must share. Empty when the selector has no such test.
    QString sharesControllerList;
    /// ListProp: `Count$RememberedSize` counts the remembered players too (Forge keeps them in the set; Mind Bomb's
    /// `Minus.1` takes the iteration player off). `Remembered$Amount` stays cards-only (Dark Deal's script says so).
    bool countsRememberedPlayers = false;
    /// ListProp: `CardMulticolor.<A>.<B>`'s two results (A for a multicoloured card, B for one with fewer colours).
    int multicolorTrue = 1;
    int multicolorFalse = 0;
    /// Cards: `$LeastCardPower`: the smallest power instead of a sum.
    QString least;
    QString toZone;                        ///< HistoryEntered: zone name entered
    QString fromZone;                      ///< HistoryEntered: zone name left, empty for any
    bool lastTurn = false;                 ///< HistoryEntered / HistoryDamageTaken: read the previous turn's record
    SpellFilter spellFilter;               ///< HistoryCast
    bool castByTriggeredPlayer = false;    ///< HistoryCast: only the triggered player's spells
    bool castByTriggeredActivator = false; ///< HistoryCast: only the triggered activator's spells
    bool sinceLastTurn = false; ///< HistoryCast: Count$CastSinceBeginningOfYourLastTurn_ (the viewer's window)
    bool selectorGiven = false; ///< the count's selector was written (an empty one matches everything)
    bool needsSource = false;   ///< HistoryCounters: the selector says Self or Other
    /// Cards: `greatestPower` / `greatestCMC_<Type>`: only cards whose `CardPower` / `CardManaCost` is the largest
    /// among the permanents matching `extremePool`.
    QString extremeProp;
    ValidSelector extremePool;
    TurnHistory::SacrificeScope sacScope = TurnHistory::SacrificeScope::AnyPlayer; ///< HistorySacrificed
    /// HistoryDamage*: the player words of the damaged-side selector (`You`, `Player`, ...), each alternative kept
    /// apart from the card selector in `listFilter`.
    QStringList recipientPlayers;
    /// HistoryDamage*: a card damaged by the count is required to have been dealt excess damage (the selector said
    /// `wasDealtExcessDamageThisTurn`); unknown when the record does not know.
    bool requiresExcess = false;
    /// HistoryDamage*: whether `selector` was given (an empty selector matches everything, so a count without one
    /// must not ask it).
    bool hasSourceSelector = false;
};

namespace
{

using Node = CountExpr::Node;
using NodePtr = std::shared_ptr<Node>;

std::optional<int> evaluateNode(const Node &node, const BoardView &board);
const QStringList &cardTypeWords();

/// One value of a card, summed over a list the way Forge adds up `Remembered$CardPower` and its kin.
int devotionSymbols(const QString &manaCost, const QString &colors);

std::optional<int>
listProp(const QList<CardFacts> &allCards, const Node &node, const QList<CardFacts> *otherList = nullptr)
{
    // A list's Defined form may filter it (`Remembered.Creature$CardPower`): only the matching cards count.
    QList<CardFacts> matching;
    if (node.hasListFilter) {
        for (const CardFacts &card : allCards) {
            const Match m = node.listFilter.matches(card);
            if (m == Match::Unknown) {
                return std::nullopt;
            }
            if (m == Match::Yes) {
                matching.append(card);
            }
        }
    }
    const QList<CardFacts> &cards = node.hasListFilter ? matching : allCards;
    if (node.listProp == QLatin1String("Amount")) {
        return static_cast<int>(cards.size());
    }
    if (node.listProp == QLatin1String("DifferentCardNames") ||
        node.listProp == QLatin1String("DifferentCardManaCost")) {
        // `Remembered$DifferentCardNames`: how many different names (or mana values) the list has.
        const bool names = node.listProp == QLatin1String("DifferentCardNames");
        QSet<QString> namesSeen;
        QSet<int> cmcsSeen;
        for (const CardFacts &card : cards) {
            if (names ? !card.nameKnown : !card.cmcKnown) {
                return std::nullopt;
            }
            if (names) {
                namesSeen.insert(card.name);
            } else {
                cmcsSeen.insert(card.cmc);
            }
        }
        return names ? static_cast<int>(namesSeen.size()) : static_cast<int>(cmcsSeen.size());
    }
    if (node.listProp == QLatin1String("Colors")) {
        // `ExiledWith$Colors`: how many colours the cards have between them.
        QSet<QString> colorsSeen;
        for (const CardFacts &card : cards) {
            if (!card.colorsKnown) {
                return std::nullopt;
            }
            for (const QString &color : card.colors) {
                colorsSeen.insert(color);
            }
        }
        return static_cast<int>(colorsSeen.size());
    }
    if (node.listProp == QLatin1String("AllTypes")) {
        // `Targeted$AllTypes`: every supertype, card type and subtype word of the cards.
        int words = 0;
        for (const CardFacts &card : cards) {
            if (!card.typesKnown || card.typesMutable) {
                return std::nullopt;
            }
            words += static_cast<int>(card.types.size());
        }
        return words;
    }
    if (node.listProp == QLatin1String("SharesCardTypes")) {
        // `Remembered$SharesCardTypes`: the largest number of cards that share one card type (CR 205.2a only:
        // a shared supertype or subtype is not a shared card type). Rowdy Crew compares it EQ2 after
        // discarding two cards; All Good Things compares it EQAmount when every exiled card must share a
        // type (an empty list is 0, which its EQ0 makes vacuously true).
        QMap<QString, int> byType;
        for (const CardFacts &card : cards) {
            if (!card.typesKnown || card.typesMutable) {
                return std::nullopt;
            }
            for (const QString &word : cardTypeWords()) {
                if (card.types.contains(word)) {
                    ++byType[word];
                }
            }
        }
        int best = 0;
        for (const int n : byType) {
            best = qMax(best, n);
        }
        return best;
    }
    if (node.listProp == QLatin1String("CastTotalManaSpent")) {
        // `Targeted$CastTotalManaSpent`: the mana the cast record says was spent on the spell.
        int spent = 0;
        for (const CardFacts &card : cards) {
            if (card.manaSpent.isEmpty()) {
                return std::nullopt;
            }
            for (const int n : card.manaSpent) {
                spent += n;
            }
        }
        return spent;
    }
    if (node.listProp == QLatin1String("LeastCardPower")) {
        std::optional<int> least;
        for (const CardFacts &card : cards) {
            if (!card.powerKnown) {
                return std::nullopt;
            }
            least = least ? qMin(*least, card.power) : card.power;
        }
        return least.value_or(0);
    }
    if (node.listProp == QLatin1String("CardTypes")) {
        // EXPR-AMOUNTS-4 `Remembered$CardTypes`: how many different card types the cards of the list have between them.
        QSet<QString> typesSeen;
        for (const CardFacts &card : cards) {
            if (!card.typesKnown || card.typesMutable) {
                return std::nullopt; // the type line can't be trusted, so the count would be a guess
            }
            for (const QString &word : cardTypeWords()) {
                if (card.types.contains(word)) {
                    typesSeen.insert(word);
                }
            }
        }
        return static_cast<int>(typesSeen.size());
    }
    if (node.listProp == QLatin1String("CardBasePower")) {
        // `Count$CardBasePower`: the printed power, whatever counters and pumps have done since.
        int sum = 0;
        for (const CardFacts &card : cards) {
            if (!card.basePowerKnown) {
                return std::nullopt;
            }
            sum += card.basePower;
        }
        return sum;
    }
    if (node.listProp == QLatin1String("KeywordValue")) {
        // `TotalValue <keyword>`: the numbers after each matching keyword (`Bushido:2` adds 2, a bare keyword 1).
        int sum = 0;
        for (const CardFacts &card : cards) {
            if (!card.keywordsKnown || card.keywordsIncomplete) {
                return std::nullopt; // a missing keyword would make the sum a guess
            }
            for (const QString &entry : card.keywords) {
                if (entry.section(QLatin1Char(':'), 0, 0).compare(node.keywordName, Qt::CaseInsensitive) != 0) {
                    continue;
                }
                const QString rest = entry.section(QLatin1Char(':'), 1).trimmed();
                if (rest.isEmpty()) {
                    sum += 1;
                    continue;
                }
                bool ok = false;
                const int n = rest.toInt(&ok);
                if (!ok) {
                    return std::nullopt; // a non-numeric keyword value has no total
                }
                sum += n;
            }
        }
        return sum;
    }
    int total = 0;
    for (const CardFacts &card : cards) {
        if (node.listProp.startsWith(QLatin1String("GreatestCard"))) {
            // `Remembered$GreatestCardManaCost`: the largest value in the list (0 for an empty list).
            const QString stat = node.listProp.mid(8);
            const bool cmc = stat == QLatin1String("CardManaCost");
            if (cmc ? !card.cmcKnown : !card.powerKnown) {
                return std::nullopt;
            }
            total = qMax(total, cmc ? card.cmc : stat == QLatin1String("CardPower") ? card.power : card.toughness);
            continue;
        }
        if (node.listProp == QLatin1String("CardSumPT")) {
            if (!card.powerKnown) {
                return std::nullopt;
            }
            total += card.power + card.toughness;
            continue;
        }
        if (node.listProp == QLatin1String("Valid")) {
            const Match m = node.selector.matches(card);
            if (m == Match::Unknown) {
                return std::nullopt;
            }
            if (m == Match::Yes && !node.sharesControllerList.isEmpty()) {
                // The card's holder must be the holder of some card of the other list; any holder not read is unknown.
                if (!otherList || card.holderId < 0) {
                    return std::nullopt;
                }
                bool shares = false;
                for (const CardFacts &other : *otherList) {
                    if (other.holderId < 0) {
                        return std::nullopt;
                    }
                    shares = shares || other.holderId == card.holderId;
                }
                total += shares ? 1 : 0;
                continue;
            }
            if (m == Match::Yes && node.sharesColorWithOther) {
                // another card of the list (not this one) must share a colour; every card's colours must be known
                if (!card.colorsKnown) {
                    return std::nullopt;
                }
                bool shares = false;
                for (const CardFacts &other : cards) {
                    if (&other == &card) {
                        continue;
                    }
                    if (!other.colorsKnown) {
                        return std::nullopt;
                    }
                    for (const QString &color : card.colors) {
                        shares = shares || other.colors.contains(color);
                    }
                }
                total += shares ? 1 : 0;
                continue;
            }
            total += m == Match::Yes ? 1 : 0;
            continue;
        }
        if (node.listProp.startsWith(QLatin1String("CardCounters."))) {
            // `TriggeredCard$CardCounters.P1P1`, `...ALL`: the counters of that type on the card, as last known.
            if (!card.countersKnown) {
                return std::nullopt;
            }
            const QString type = node.listProp.mid(13);
            if (type == QLatin1String("ALL")) {
                for (int n : card.counters) {
                    total += n;
                }
            } else {
                total += card.counters.value(type, 0);
            }
            continue;
        }
        if (node.listProp == QLatin1String("ChromaSource")) {
            // `Count$ChromaSource.White`: the symbols of that colour in the card's own mana cost.
            if (!card.manaCostKnown) {
                return std::nullopt;
            }
            const int symbols = devotionSymbols(card.manaCost, node.devotionColors);
            if (symbols < 0) {
                return std::nullopt;
            }
            total += symbols;
            continue;
        }
        if (node.listProp == QLatin1String("CardNumColors")) {
            if (!card.colorsKnown) {
                return std::nullopt;
            }
            total += static_cast<int>(card.colors.size());
            continue;
        }
        if (node.listProp == QLatin1String("CardMulticolor")) {
            // `Discarded$CardMulticolor.4.2`: A for a multicoloured card, B for one with fewer colours.
            if (!card.colorsKnown) {
                return std::nullopt;
            }
            total += card.colors.size() > 1 ? node.multicolorTrue : node.multicolorFalse;
            continue;
        }
        const bool cmc = node.listProp == QLatin1String("CardManaCost");
        // A non-creature card (the Sword of the Ages that was sacrificed with its creatures) has no power: Forge adds
        // 0.
        if (!cmc && node.listProp == QLatin1String("CardPower") && !card.powerKnown && card.typesKnown &&
            !card.types.contains(QStringLiteral("Creature"))) {
            continue;
        }
        if (cmc ? !card.cmcKnown : !card.powerKnown) {
            return std::nullopt;
        }
        total += cmc ? card.cmc : node.listProp == QLatin1String("CardPower") ? card.power : card.toughness;
    }
    return total;
}

/// EXPR-AMOUNTS-3: the card types `$CardTypes` counts (CR 205.2a); subtypes and supertypes don't count.
const QStringList &cardTypeWords()
{
    static const QStringList words = {"Artifact", "Battle", "Creature",     "Enchantment", "Instant",
                                      "Kindred",  "Land",   "Planeswalker", "Sorcery",     "Tribal"};
    return words;
}

/// The permanent card types (CR 205.2a): the card types a permanent can have. `$CardTypesPermanent` counts only
/// these, so an instant or sorcery card is not one (Matzalantli, Korvold).
const QStringList &permanentCardTypeWords()
{
    static const QStringList words = {"Artifact", "Battle", "Creature", "Enchantment", "Land", "Planeswalker"};
    return words;
}

/// The planeswalker types (CR 205.3j), which tell them apart from the creature types of a planeswalker that is also a
/// creature.
const QSet<QString> &planeswalkerTypes()
{
    static const QSet<QString> words = {
        "Ajani",   "Aminatou", "Angrath",   "Arlinn",  "Ashiok",  "Bahamut",    "Basri",   "Bolas",        "Calix",
        "Chandra", "Comet",    "Dack",      "Dakkon",  "Daretti", "Davriel",    "Dellian", "Dihada",       "Domri",
        "Dovin",   "Ellywick", "Elminster", "Elspeth", "Estrid",  "Freyalise",  "Garruk",  "Gideon",       "Grist",
        "Guff",    "Huatli",   "Jace",      "Jared",   "Jaya",    "Jeska",      "Kaito",   "Karn",         "Kasmina",
        "Kaya",    "Kiora",    "Koth",      "Liliana", "Lolth",   "Lukka",      "Minsc",   "Mordenkainen", "Nahiri",
        "Narset",  "Niko",     "Nissa",     "Nixilis", "Oko",     "Quintorius", "Ral",     "Rowan",        "Saheeli",
        "Samut",   "Sarkhan",  "Serra",     "Sivitri", "Sorin",   "Szat",       "Tamiyo",  "Tasha",        "Teferi",
        "Teyo",    "Tezzeret", "Tibalt",    "Tyvar",   "Ugin",    "Urza",       "Venser",  "Vivien",       "Vraska",
        "Vronos",  "Will",     "Windgrace", "Wrenn",   "Xenagos", "Yanggu",     "Yanling", "Zariel"};
    return words;
}

std::optional<int> countCards(const Node &node, const BoardView &board)
{
    QSet<QString> namesSeen;
    int total = 0;
    QSet<QString> colorsSeen;
    QSet<int> distinctSeen;
    QSet<QString> colorPairsSeen;
    QSet<QString> typesSeen;
    QSet<QString> counterKindsSeen;
    const auto statKnown = [&node](const CardFacts &card) {
        return node.extremeProp == QLatin1String("CardPower") ? card.powerKnown : card.cmcKnown;
    };
    const auto stat = [&node](const CardFacts &card) {
        return node.extremeProp == QLatin1String("CardPower") ? card.power : card.cmc;
    };
    std::optional<int> extreme;
    std::optional<int> leastPower;
    if (!node.extremeProp.isEmpty()) {
        for (const CardFacts &card : board.battlefield) {
            const Match m = node.extremePool.matches(card);
            if (m == Match::Unknown || (m == Match::Yes && !statKnown(card))) {
                return std::nullopt; // it might be the largest
            }
            if (m == Match::Yes) {
                extreme = extreme ? qMax(*extreme, stat(card)) : stat(card);
            }
        }
    }
    const bool controllersKnown =
        board.triggeredPlayerId && board.battlefieldControllers.size() == board.battlefield.size();
    const bool chosenKnown = board.chosenPlayerId && board.battlefieldControllers.size() == board.battlefield.size();
    const auto scan = [&](const QList<CardFacts> &cards, bool offField = false) {
        for (qsizetype i = 0; i < cards.size(); ++i) {
            const CardFacts &card = cards[i];
            CardFacts seen = card;
            seen.offBattlefield = seen.offBattlefield || offField;
            if (!offField && chosenKnown && !seen.chosenPlayerKnown) {
                seen.chosenPlayerKnown = true;
                seen.controlledByChosenPlayer = board.battlefieldControllers[i] == *board.chosenPlayerId;
            }
            if (!offField && controllersKnown) {
                seen.triggeredPlayerKnown = true;
                seen.controlledByTriggeredPlayer = board.battlefieldControllers[i] == *board.triggeredPlayerId;
            }
            if (!offField && board.triggeredAttackerControllerId &&
                board.battlefieldControllers.size() == board.battlefield.size()) {
                seen.triggeredAttackerKnown = true;
                // "Attacks you" at a declaration is the player, not their planeswalkers or battles (CR 508.5).
                seen.attackingYouIsDirect = true;
                seen.controlledByTriggeredAttacker =
                    board.battlefieldControllers[i] == *board.triggeredAttackerControllerId;
            }
            if (!offField && board.triggeredAttackers && seen.identity != 0 && !seen.combat.triggeredAttackersKnown) {
                // `TriggeredAttackers`: the declaration's attackers the trigger offer recorded, matched by card.
                seen.combat.triggeredAttackersKnown = true;
                seen.combat.isTriggeredAttacker = false;
                for (const CardFacts &attacker : *board.triggeredAttackers) {
                    seen.combat.isTriggeredAttacker =
                        seen.combat.isTriggeredAttacker || attacker.identity == seen.identity;
                }
            }
            if (node.selector.usesX() && node.selector.xVar == QLatin1String("ChosenNumber") && board.chosenNumber) {
                seen.xValue.reset(); // a battlefield card's own X is not the chosen number the selector is bound to
            }
            const Match m = node.selector.matches(seen);
            if (m == Match::Unknown) {
                return false;
            }
            if (m != Match::Yes) {
                continue;
            }
            if (!node.extremeProp.isEmpty() && (!extreme || stat(card) != *extreme)) {
                continue;
            }
            if (!node.namedCard.isEmpty()) {
                if (!card.nameKnown) {
                    return false; // a face-down card or one without a script: its name can't be told
                }
                if (card.name != node.namedCard) {
                    continue;
                }
            }
            if (node.cardTypes) {
                if (!card.typesKnown || card.typesMutable) {
                    return false; // the type line can't be trusted, so the count would be a guess
                }
                for (const QString &word : node.cardTypesPermanent ? permanentCardTypeWords() : cardTypeWords()) {
                    if (card.types.contains(word)) {
                        typesSeen.insert(word);
                    }
                }
                continue;
            }
            if (node.distinctCounterKinds) {
                if (!card.countersKnown) {
                    return false; // an unnamed counter could be a new kind
                }
                for (auto it = card.counters.cbegin(); it != card.counters.cend(); ++it) {
                    if (it.value() > 0) {
                        counterKindsSeen.insert(it.key());
                    }
                }
                continue;
            }
            if (node.colors) {
                if (!card.colorsKnown) {
                    return false; // the colours can't be told, so the count would be a guess
                }
                for (const QString &color : card.colors) {
                    colorsSeen.insert(color);
                }
                continue;
            }
            if (node.distinctProp == QLatin1String("CardNames")) {
                if (!card.nameKnown) {
                    return false;
                }
                namesSeen.insert(card.name);
                continue;
            }
            if (node.distinctProp == QLatin1String("CreatureType")) {
                // EXPR-AMOUNTS-4 `$CreatureType`: the different creature types the matching creatures have. A
                // changeling has every type, which the count can't list, and a mutable type line can't be trusted.
                if (!card.typesKnown || card.typesMutable || card.changeling) {
                    return false;
                }
                // Card types, supertypes and other types' subtypes (Dryad Arbor's Forest, an Equipment) don't count.
                static const QStringList otherSupertypes = {"Ongoing", "Elite", "Host"};
                if (!card.types.contains(QLatin1String("Creature"))) {
                    continue;
                }
                for (const QString &word : card.types) {
                    if (!isCardTypeWord(word) && !otherSupertypes.contains(word) &&
                        subtypeOwner(word) == QLatin1String("Creature")) {
                        typesSeen.insert(word);
                    }
                }
                continue;
            }
            if (node.distinctProp == QLatin1String("PlaneswalkerType")) {
                if (!card.typesKnown || card.typesMutable) {
                    return false;
                }
                if (!card.types.contains(QLatin1String("Planeswalker"))) {
                    continue;
                }
                // A subtype newer than the list still counts unless the card is a creature too.
                const bool creature = card.types.contains(QLatin1String("Creature"));
                for (const QString &word : card.types) {
                    if (planeswalkerTypes().contains(word) ||
                        (!creature && !isCardTypeWord(word) && subtypeOwner(word) == QLatin1String("Creature"))) {
                        typesSeen.insert(word);
                    }
                }
                continue;
            }
            if (node.distinctProp == QLatin1String("ColorPair")) {
                // `$DifferentColorPair`: the distinct colour pairs of the matching cards that are exactly two
                // colours (Niv-Mizzet, Guildpact: "permanents you control that are exactly two colors").
                if (!card.colorsKnown) {
                    return false; // the colours can't be told, so the count would be a guess
                }
                if (card.colors.size() == 2) {
                    QStringList pair = card.colors;
                    std::sort(pair.begin(), pair.end());
                    colorPairsSeen.insert(pair.join(QLatin1Char('/')));
                }
                continue;
            }
            if (!node.distinctProp.isEmpty()) {
                const bool cmc = node.distinctProp == QLatin1String("CardManaCost");
                if (cmc ? !card.cmcKnown : !card.powerKnown) {
                    return false;
                }
                distinctSeen.insert(cmc                                               ? card.cmc
                                    : node.distinctProp == QLatin1String("CardPower") ? card.power
                                                                                      : card.toughness);
            } else if (!node.sumProp.isEmpty()) {
                const bool cmc = node.sumProp == QLatin1String("CardManaCost");
                if (cmc ? !card.cmcKnown : !card.powerKnown) {
                    return false;
                }
                total += cmc ? card.cmc : node.sumProp == QLatin1String("CardPower") ? card.power : card.toughness;
            } else if (!node.least.isEmpty()) {
                // `$LeastCardPower`: the smallest power among the matching cards.
                if (!card.powerKnown) {
                    return false;
                }
                leastPower = leastPower ? qMin(*leastPower, card.power) : card.power;
            } else if (!node.greatest.isEmpty()) {
                const bool known = node.greatest == QLatin1String("CardManaCost") ? card.cmcKnown : card.powerKnown;
                if (!known) {
                    return false;
                }
                const int v = node.greatest == QLatin1String("CardPower")       ? card.power
                              : node.greatest == QLatin1String("CardToughness") ? card.toughness
                                                                                : card.cmc;
                total = qMax(total, v);
            } else if (node.counterType.isEmpty()) {
                total += 1;
            } else if (node.counterType == QLatin1String("ALL")) {
                for (int n : card.counters) {
                    total += n;
                }
            } else {
                total += card.counters.value(node.counterType, 0);
            }
        }
        return true;
    };
    if (node.selfOnly) {
        // `ValidSelf`: only the source card is judged (the affected card of a per-card static).
        if (!board.sourceCard || !scan(QList<CardFacts>{*board.sourceCard})) {
            return std::nullopt;
        }
    } else {
        if (node.exile && (!board.exileKnown || !scan(board.yourExile, true) || !scan(board.oppExiles, true))) {
            return std::nullopt; // the server didn't list exile, so a count would be a guess
        }
        if (node.stack && !scan(board.stackCards, true)) {
            return std::nullopt;
        }
        // COMMANDERS-ONLY: the commanders list stands in for an unlisted hand or library (the static board lists
        // every commander its owner has, wherever it is).
        const bool handOrCommanders = board.yourHand || (node.commandersOnly && board.ownedCommandersKnown);
        const bool libraryOrCommanders = board.yourLibrary || (node.commandersOnly && board.ownedCommandersKnown);
        if (node.hand && (!handOrCommanders || (board.yourHand && !scan(*board.yourHand, true)))) {
            return std::nullopt; // the server didn't list the caster's hand
        }
        if (node.library && (!libraryOrCommanders || (board.yourLibrary && !scan(*board.yourLibrary, true)))) {
            return std::nullopt; // the server didn't list the caster's library
        }
        if (node.commandersOnly && board.ownedCommandersKnown && (node.hand || node.library) &&
            !scan(board.ownedCommanders, true)) {
            return std::nullopt;
        }
        if (node.sideboard && (!board.yourSideboard || !scan(*board.yourSideboard, true))) {
            return std::nullopt; // the server didn't list the controller's sideboard
        }
        if (node.command && !board.commandKnown) {
            return std::nullopt; // the server didn't list the command zones, so a count would be a guess
        }
        if ((node.battlefield && !scan(board.battlefield)) || (node.graveyard && !scan(board.yourGraveyard, true)) ||
            (node.graveyard && !scan(board.oppGraveyards, true)) || (node.command && !scan(board.commandZone, true))) {
            return std::nullopt;
        }
    }
    if (node.distinctProp == QLatin1String("CardNames")) {
        return static_cast<int>(namesSeen.size());
    }
    if (node.distinctProp == QLatin1String("CreatureType") || node.distinctProp == QLatin1String("PlaneswalkerType")) {
        return static_cast<int>(typesSeen.size());
    }
    if (node.distinctProp == QLatin1String("ColorPair")) {
        return static_cast<int>(colorPairsSeen.size());
    }
    if (!node.distinctProp.isEmpty()) {
        return static_cast<int>(distinctSeen.size());
    }
    if (node.cardTypes) {
        return static_cast<int>(typesSeen.size());
    }
    if (node.distinctCounterKinds) {
        return static_cast<int>(counterKindsSeen.size());
    }
    if (!node.least.isEmpty()) {
        return leastPower.value_or(0);
    }
    return node.colors ? static_cast<int>(colorsSeen.size()) : total;
}

/// The coloured symbols of @p manaCost whose colour is among @p colors (WUBRG letters), each symbol counting once even
/// when it has several asked colours (CR 700.5a); -1 when the cost can't be read. Generic, X, snow and colourless
/// symbols never count.
int devotionSymbols(const QString &manaCost, const QString &colors)
{
    const QString trimmed = manaCost.trimmed();
    if (trimmed.isEmpty() || trimmed == QLatin1String("no cost")) {
        return 0;
    }
    const ManaCost cost = ManaCost::parse(trimmed);
    if (!cost.valid) {
        return -1;
    }
    int total = 0;
    for (const ManaShard &shard : cost.shards) {
        if (shard.kind == ManaShard::Generic || shard.kind == ManaShard::X || shard.kind == ManaShard::Snow ||
            shard.kind == ManaShard::Colorless) {
            continue;
        }
        for (const QChar letter : colors) {
            if (shard.colors.contains(letter)) {
                ++total;
                break;
            }
        }
    }
    return total;
}

/// `Count$Devotion.<Color>`: the symbols of the asked colours among the mana costs of the permanents you control. A
/// hybrid or Phyrexian symbol counts once if it has any asked colour (CR 700.5a); generic, X, snow and colourless
/// symbols never count. Unknown when a permanent's mana cost isn't known.
std::optional<int> countDevotion(const Node &node, const BoardView &board)
{
    QString colors = node.devotionColors;
    if (node.devotionChosen) {
        colors = board.chosenColor; // one colour letter; unknown until a ChooseColor link has stored it
        if (colors.size() != 1 || !QStringLiteral("WUBRG").contains(colors)) {
            return std::nullopt;
        }
    }
    int total = 0;
    for (const CardFacts &card : board.battlefield) {
        const Match m = node.selector.matches(card);
        if (m == Match::Unknown) {
            return std::nullopt;
        }
        if (m != Match::Yes) {
            continue;
        }
        if (!card.manaCostKnown) {
            return std::nullopt;
        }
        const int symbols = devotionSymbols(card.manaCost, colors);
        if (symbols < 0) {
            return std::nullopt;
        }
        total += symbols + (node.devotionBonus ? card.devotionBonus : 0);
    }
    return total;
}

/// `Count$Party`: the size of the caster's party, each creature filling at most one of the four roles. Unknown when
/// a creature's types can't be trusted.
std::optional<int> partySize(const BoardView &board)
{
    static const QStringList roles = {"Cleric", "Rogue", "Warrior", "Wizard"};
    QList<int> reachable = {0}; // role sets some assignment of the creatures seen so far can fill
    bool seen[16] = {};
    seen[0] = true;
    for (const CardFacts &card : board.battlefield) {
        if (!card.youControl) {
            continue;
        }
        if (!card.typesKnown || card.typesMutable) {
            return std::nullopt;
        }
        if (!card.types.contains(QStringLiteral("Creature"))) {
            continue;
        }
        const QList<int> before = reachable;
        for (int mask : before) {
            for (int r = 0; r < 4; ++r) {
                if ((mask & (1 << r)) || !(card.changeling || card.types.contains(roles[r]))) {
                    continue;
                }
                const int next = mask | (1 << r);
                if (!seen[next]) {
                    seen[next] = true;
                    reachable.append(next);
                }
            }
        }
    }
    int best = 0;
    for (int mask : reachable) {
        int bits = 0;
        for (int r = 0; r < 4; ++r) {
            bits += (mask >> r) & 1;
        }
        best = qMax(best, bits);
    }
    return best;
}

/// `Count$EnchantedControllerCreatures`: the creatures the controller of the enchanted permanent controls (the host
/// itself included). Unknown when the host isn't known or, with several opponents, when the host isn't yours.
std::optional<int> enchantedControllerCreatures(const BoardView &board)
{
    if (!board.attachedHostCard) {
        return std::nullopt;
    }
    const bool hostIsYours = board.attachedHostCard->youControl;
    if (!hostIsYours && board.opponentCount != 1) {
        return std::nullopt; // can't tell which opponent controls the host
    }
    int total = 0;
    for (const CardFacts &card : board.battlefield) {
        if (card.youControl != hostIsYours) {
            continue;
        }
        if (!card.typesKnown || card.typesMutable) {
            return std::nullopt;
        }
        if (card.types.contains(QStringLiteral("Creature"))) {
            ++total;
        }
    }
    return total;
}

/// `Count$SecondMostProminentColor <selector>`: the number of matching permanents of the second most common colour.
/// A multicolour permanent counts for each of its colours; a tie for most common makes the second value equal the
/// first. 0 when fewer than two colours appear.
std::optional<int> secondMostProminentColor(const Node &node, const BoardView &board)
{
    QMap<QString, int> byColor;
    for (const CardFacts &card : board.battlefield) {
        const Match m = node.selector.matches(card);
        if (m == Match::Unknown) {
            return std::nullopt;
        }
        if (m != Match::Yes) {
            continue;
        }
        if (!card.colorsKnown) {
            return std::nullopt;
        }
        for (const QString &color : card.colors) {
            ++byColor[color];
        }
    }
    int best = 0;
    int second = 0;
    for (int n : byColor) {
        if (n > best) {
            second = best;
            best = n;
        } else if (n > second) {
            second = n;
        }
    }
    return second;
}

/// `Count$MostCardName <selector>`: the largest number of matching permanents that share one name. Unknown when a
/// matching permanent's name can't be read.
std::optional<int> mostCardName(const Node &node, const BoardView &board)
{
    QHash<QString, int> byName;
    for (const CardFacts &card : board.battlefield) {
        const Match m = node.selector.matches(card);
        if (m == Match::Unknown) {
            return std::nullopt;
        }
        if (m != Match::Yes) {
            continue;
        }
        if (!card.nameKnown) {
            return std::nullopt; // a face-down card or one without a script: its name can't be told
        }
        ++byName[card.name];
    }
    int best = 0;
    for (int n : byName) {
        best = qMax(best, n);
    }
    return best;
}

/// `Count$MostProminentCreatureType <selector>`: the largest number of matching creatures that share one creature
/// subtype. Unknown when a matching permanent's type line can't be trusted (a changeling has every type).
std::optional<int> mostProminentCreatureType(const Node &node, const BoardView &board)
{
    QHash<QString, int> byType;
    for (const CardFacts &card : board.battlefield) {
        const Match m = node.selector.matches(card);
        if (m == Match::Unknown) {
            return std::nullopt;
        }
        if (m != Match::Yes) {
            continue;
        }
        if (!card.typesKnown || card.typesMutable) {
            return std::nullopt; // it might be a creature of any type
        }
        if (card.changeling) {
            return std::nullopt; // every type at once, which the tally can't list
        }
        if (!card.types.contains(QLatin1String("Creature"))) {
            continue;
        }
        for (const QString &word : card.types) {
            // Card types, supertypes and other types' subtypes (Dryad Arbor's Forest, an Equipment) don't count.
            if (!isCardTypeWord(word) && subtypeOwner(word) == QLatin1String("Creature")) {
                ++byType[word];
            }
        }
    }
    int best = 0;
    for (int n : byType) {
        best = qMax(best, n);
    }
    return best;
}

/// The highest or lowest of one public number among the players the node names; unknown when no player has it.
std::optional<int> playerStat(const Node &node, const BoardView &board)
{
    std::optional<int> best;
    int total = 0;
    bool any = false;
    for (const PlayerStats &player : board.playerStats) {
        if ((node.listName == QLatin1String("You") && !player.you) ||
            (node.listName.endsWith(QLatin1String("Opponents")) && player.you)) {
            continue;
        }
        std::optional<int> value;
        if (node.listProp == QLatin1String("LifeTotal")) {
            value = player.life;
        } else if (node.listProp == QLatin1String("CardsInHand")) {
            value = player.hand;
        } else if (node.listProp == QLatin1String("CardsInGraveyard")) {
            value = player.graveyard;
        } else if (node.listProp == QLatin1String("CardsInLibrary")) {
            value = player.library;
        } else {
            value = player.counters.value(playerCounterKey(node.listProp.section(QLatin1Char('.'), 1)), 0);
        }
        if (!value) {
            return std::nullopt; // one unknown number makes the comparison unknown
        }
        total += *value;
        any = true;
        const bool better = !best || (node.cmpOp == QLatin1String("Lowest") ? *value < *best : *value > *best);
        if (better) {
            best = value;
        }
    }
    if (node.cmpOp == QLatin1String("Sum")) {
        return any ? std::optional<int>(total) : std::nullopt; // `Sum`: the numbers of every listed player added up
    }
    return best;
}

/// Every player counter of every player added up. Life is not a counter; a kind the server does not name (a custom
/// counter) makes the total unknown rather than a guess.
std::optional<int> allPlayerCounters(const BoardView &board)
{
    if (board.playerStats.isEmpty()) {
        return std::nullopt;
    }
    int total = 0;
    for (const PlayerStats &player : board.playerStats) {
        for (auto it = player.counters.cbegin(); it != player.counters.cend(); ++it) {
            if (it.key() == QLatin1String("life")) {
                continue;
            }
            if (playerCounterName(it.key()).isEmpty()) {
                return std::nullopt;
            }
            total += it.value();
        }
    }
    return total;
}

/// The most permanents matching the selector that any one opponent controls, "you" being that opponent.
std::optional<int> highestControlled(const Node &node, const BoardView &board, const QList<int> &playerIds)
{
    if (playerIds.isEmpty() || board.battlefieldControllers.size() != board.battlefield.size()) {
        return std::nullopt;
    }
    int best = 0;
    for (int opp : playerIds) {
        int count = 0;
        for (int i = 0; i < board.battlefield.size(); ++i) {
            CardFacts card = board.battlefield[i];
            card.youControl = board.battlefieldControllers[i] == opp;
            const Match m = node.selector.matches(card);
            if (m == Match::Unknown) {
                return std::nullopt;
            }
            count += m == Match::Yes ? 1 : 0;
        }
        best = qMax(best, count);
    }
    return best;
}

/// CHANGEZONE-NUM: how many cards of the caster's hand match the selector; unknown when the server did not list the
/// hand. A `TargetedPlayer` count reads the targeted player's hand instead, which is listed only when it was shown.
std::optional<int> countHandCards(const Node &node, const BoardView &board)
{
    const std::optional<QList<CardFacts>> &hand = node.targetHand ? board.targetHand : board.yourHand;
    if (!hand) {
        return std::nullopt;
    }
    int total = 0;
    for (const CardFacts &card : *hand) {
        CardFacts inHand = card;
        inHand.offBattlefield = true;
        const Match m = node.selector.matches(inHand);
        if (m == Match::Unknown) {
            return std::nullopt;
        }
        if (m != Match::Yes) {
            continue;
        }
        if (node.greatest.isEmpty()) {
            total += 1;
            continue;
        }
        // GREATEST-HAND: the largest value among the matching cards instead of how many there are.
        const bool cmc = node.greatest == QLatin1String("CardManaCost");
        if (cmc ? !card.cmcKnown : !card.powerKnown) {
            return std::nullopt;
        }
        total = qMax(total, cmc ? card.cmc : node.greatest == QLatin1String("CardPower") ? card.power : card.toughness);
    }
    return total;
}

/// CHANGEZONE-NUM: how many cards of the caster's library match the selector; unknown when the server did not list
/// the library. Only the number leaves this function.
std::optional<int> countLibraryCards(const Node &node, const BoardView &board)
{
    if (!board.yourLibrary) {
        return std::nullopt;
    }
    int total = 0;
    for (const CardFacts &card : *board.yourLibrary) {
        CardFacts inLibrary = card;
        inLibrary.offBattlefield = true;
        const Match m = node.selector.matches(inLibrary);
        if (m == Match::Unknown) {
            return std::nullopt;
        }
        if (m != Match::Yes) {
            continue;
        }
        if (node.greatest.isEmpty()) {
            total += 1;
            continue;
        }
        // `ValidLibrary <sel>$GreatestCardManaCost`: the largest value among the matching cards, 0 for none.
        const bool cmc = node.greatest == QLatin1String("CardManaCost");
        if (cmc ? !card.cmcKnown : !card.powerKnown) {
            return std::nullopt;
        }
        total = qMax(total, cmc ? card.cmc : node.greatest == QLatin1String("CardPower") ? card.power : card.toughness);
    }
    return total;
}

/// CHANGEZONE-NUM: the number of opponents who control at least `number` more permanents matching the selector (lands,
/// creatures) than the caster does.
std::optional<int> playersWithMoreLands(const Node &node, const BoardView &board)
{
    if (board.allOpponentIds.isEmpty() || board.battlefieldControllers.size() != board.battlefield.size()) {
        return std::nullopt;
    }
    int mine = 0;
    for (const CardFacts &card : board.battlefield) {
        if (!card.youControl) {
            continue;
        }
        const Match m = node.selector.matches(card);
        if (m == Match::Unknown) {
            return std::nullopt;
        }
        mine += m == Match::Yes ? 1 : 0;
    }
    int players = 0;
    for (int opp : board.allOpponentIds) {
        int theirs = 0;
        for (int i = 0; i < board.battlefield.size(); ++i) {
            if (board.battlefieldControllers[i] != opp) {
                continue;
            }
            CardFacts card = board.battlefield[i];
            card.youControl = true;
            const Match m = node.selector.matches(card);
            if (m == Match::Unknown) {
                return std::nullopt;
            }
            theirs += m == Match::Yes ? 1 : 0;
        }
        players += theirs >= mine + node.number ? 1 : 0;
    }
    return players;
}

bool passes(const QString &op, int v, int n)
{
    return op == QLatin1String("EQ")   ? v == n
           : op == QLatin1String("NE") ? v != n
           : op == QLatin1String("GE") ? v >= n
           : op == QLatin1String("GT") ? v > n
           : op == QLatin1String("LE") ? v <= n
                                       : v < n;
}

/// How many of the `listName` players have a public number (`listProp`) that passes the node's test against @p n.
std::optional<int> playersPassing(const Node &node, const BoardView &board, int n)
{
    if (board.playerStats.isEmpty()) {
        return std::nullopt;
    }
    int players = 0;
    for (const PlayerStats &player : board.playerStats) {
        if (node.listName == QLatin1String("Opponents") && player.you) {
            continue;
        }
        std::optional<int> value;
        if (node.listProp == QLatin1String("life")) {
            value = player.life;
        } else if (node.listProp == QLatin1String("Hand")) {
            value = player.hand;
        } else if (node.listProp == QLatin1String("Graveyard")) {
            value = player.graveyard;
        } else {
            value = player.counters.value(node.listProp, 0);
        }
        if (!value) {
            return std::nullopt;
        }
        players += passes(node.cmpOp, *value, n) ? 1 : 0;
    }
    return players;
}

/// How many opponents control at least one permanent matching the selector, "you" being that opponent.
std::optional<int> opponentsControlling(const Node &node, const BoardView &board)
{
    if (board.allOpponentIds.isEmpty() || board.battlefieldControllers.size() != board.battlefield.size()) {
        return std::nullopt;
    }
    int players = 0;
    for (int opp : board.allOpponentIds) {
        bool found = false;
        bool unknown = false;
        for (int i = 0; i < board.battlefield.size() && !found; ++i) {
            if (board.battlefieldControllers[i] != opp) {
                continue;
            }
            CardFacts card = board.battlefield[i];
            card.youControl = true;
            const Match m = node.selector.matches(card);
            found = m == Match::Yes;
            unknown = unknown || m == Match::Unknown;
        }
        if (!found && unknown) {
            return std::nullopt;
        }
        players += found ? 1 : 0;
    }
    return players;
}

/// The players a `PlayerCount<set>$` operand names, as ids. False when the board cannot say who they are (the
/// amount stays manual); an empty set is a real zero.
bool playerCountSet(const QString &set, const BoardView &board, QList<int> &ids)
{
    if (set == QLatin1String("You") || set == QLatin1String("Opponents") || set == QLatin1String("Players")) {
        if (board.playerStats.isEmpty()) {
            return false;
        }
        for (const PlayerStats &player : board.playerStats) {
            if (player.id < 0) {
                return false;
            }
            if ((set == QLatin1String("You") && !player.you) || (set == QLatin1String("Opponents") && player.you)) {
                continue;
            }
            ids.append(player.id);
        }
        return true;
    }
    const auto named = [&ids](const std::optional<QList<int>> &list) {
        if (!list) {
            return false;
        }
        ids = *list;
        return true;
    };
    if (set == QLatin1String("Remembered")) {
        return named(board.rememberedPlayerIds);
    }
    if (set == QLatin1String("RememberedController")) {
        // The controllers of the remembered cards, as the server read them; the stored remembered players when it
        // read none (Tempt with Mayhem's copies).
        return named(board.rememberedControllerIds ? board.rememberedControllerIds : board.rememberedPlayerIds);
    }
    if (set == QLatin1String("RegisteredPlayers")) {
        return named(board.registeredPlayerIds);
    }
    if (set == QLatin1String("RegisteredOpponents")) {
        if (!board.registeredPlayerIds) {
            return false;
        }
        ids = *board.registeredPlayerIds;
        ids.removeAll(board.viewerId);
        return true;
    }
    if (set == QLatin1String("HasLost")) {
        return named(board.lostPlayerIds);
    }
    if (set == QLatin1String("DefinedNonTriggeredTarget")) {
        return named(board.nonTriggeredTargetIds);
    }
    const auto one = [&ids](const std::optional<int> &id) {
        if (!id) {
            return false;
        }
        ids.append(*id);
        return true;
    };
    if (set == QLatin1String("TriggeredAttackedTarget")) {
        return one(board.triggeredAttackedTargetId);
    }
    if (set == QLatin1String("TriggeredAttackedTargetAndYou")) {
        if (!board.attackedPlayerIds || board.viewerId < 0) {
            return false;
        }
        ids = *board.attackedPlayerIds;
        if (!ids.contains(board.viewerId)) {
            ids.append(board.viewerId);
        }
        return true;
    }
    if (set == QLatin1String("TriggeredCardOwner")) {
        return one(board.triggeredCardOwnerId);
    }
    if (set == QLatin1String("TriggeredSourceController")) {
        return one(board.triggeredSourceControllerId);
    }
    if (set == QLatin1String("RelativePlayer")) {
        return one(board.relativePlayerId >= 0 ? std::optional<int>(board.relativePlayerId) : std::nullopt);
    }
    return false;
}

/// The gathered numbers of one player, by id.
const PlayerStats *statsOf(int id, const BoardView &board)
{
    for (const PlayerStats &player : board.playerStats) {
        if (player.id == id) {
            return &player;
        }
    }
    return nullptr;
}

/// One public number of a player, as a `PlayerCount<set>$<prop>` property names it.
std::optional<int> playerNumber(const PlayerStats &player, const QString &prop, const BoardView &board)
{
    if (prop == QLatin1String("Life")) {
        return player.life;
    }
    if (prop == QLatin1String("Hand")) {
        return player.hand;
    }
    if (prop == QLatin1String("Graveyard")) {
        return player.graveyard;
    }
    if (prop == QLatin1String("Library")) {
        return player.library;
    }
    if (prop == QLatin1String("StartingLife")) {
        return board.startingLife;
    }
    if (prop == QLatin1String("RingTemptedYou")) {
        return player.you ? board.yourRingLevel : std::nullopt;
    }
    if (prop.startsWith(QLatin1String("Counters."))) {
        return player.counters.value(playerCounterKey(prop.mid(9)), 0);
    }
    return std::nullopt;
}

/// The most or fewest matching permanents one of @p playerIds controls, "you" being that player.
std::optional<int> extremeControlled(const Node &node, const BoardView &board, const QList<int> &playerIds, bool lowest)
{
    if (playerIds.isEmpty() || board.battlefieldControllers.size() != board.battlefield.size()) {
        return std::nullopt;
    }
    std::optional<int> best;
    for (int id : playerIds) {
        int count = 0;
        for (qsizetype i = 0; i < board.battlefield.size(); ++i) {
            CardFacts card = board.battlefield[i];
            card.youControl = board.battlefieldControllers[i] == id;
            const Match m = node.selector.matches(card);
            if (m == Match::Unknown) {
                return std::nullopt;
            }
            count += m == Match::Yes ? 1 : 0;
        }
        if (!best || (lowest ? count < *best : count > *best)) {
            best = count;
        }
    }
    return best;
}

/// One `HasProperty<test>` of a player: true / false, or unset when the facts cannot judge it.
std::optional<bool> playerTest(const Node &node, const BoardView &board, int id)
{
    const QString test = node.listProp;
    if (test == QLatin1String("LostLifeThisTurn")) {
        if (!board.turnHistory) {
            return std::nullopt;
        }
        return board.turnHistory->lifeLost.value(id, 0) > 0;
    }
    if (test == QLatin1String("life")) {
        const PlayerStats *player = statsOf(id, board);
        if (!player || !player->life) {
            return std::nullopt;
        }
        BoardView relative = board;
        relative.relativePlayerId = id;
        const std::optional<int> n = node.ref ? evaluateNode(*node.ref, relative) : std::optional<int>(node.cmpN);
        if (!n) {
            return std::nullopt;
        }
        return passes(node.cmpOp, *player->life, *n);
    }
    if (test == QLatin1String("hasFewerCreaturesInPlayThanYou")) {
        if (board.battlefieldControllers.size() != board.battlefield.size()) {
            return std::nullopt;
        }
        int mine = 0;
        int theirs = 0;
        for (qsizetype i = 0; i < board.battlefield.size(); ++i) {
            const CardFacts &card = board.battlefield[i];
            if (!card.typesKnown || card.typesMutable) {
                return std::nullopt;
            }
            if (!card.types.contains(QLatin1String("Creature"))) {
                continue;
            }
            mine += board.battlefieldControllers[i] == board.viewerId ? 1 : 0;
            theirs += board.battlefieldControllers[i] == id ? 1 : 0;
        }
        return theirs < mine;
    }
    if (test == QLatin1String("IsRememberedOrController")) {
        if (!board.rememberedPlayerIds) {
            return std::nullopt;
        }
        return board.rememberedPlayerIds->contains(id) || id == board.viewerId;
    }
    if (test == QLatin1String("Opponent")) {
        // An opponent of the one the count is read for (Faerie Slumber Party: each opponent who lost a creature).
        return board.viewerId >= 0 ? std::optional<bool>(id != board.viewerId) : std::nullopt;
    }
    if (test == QLatin1String("isMonarch")) {
        const PlayerStats *player = statsOf(id, board);
        return player ? std::optional<bool>(player->monarch) : std::nullopt;
    }
    if (test == QLatin1String("hasInitiative")) {
        const PlayerStats *player = statsOf(id, board);
        return player ? std::optional<bool>(player->initiative) : std::nullopt;
    }
    if (test == QLatin1String("Defending")) {
        if (!board.turnHistory) {
            return std::nullopt;
        }
        // "Being attacked": the attackers of the combat going on, not of an earlier one this turn.
        for (const TurnAttacker &attacker : board.turnHistory->attackers) {
            if (attacker.combat == board.turnHistory->combatsBegun && attacker.defenderId == id) {
                return true;
            }
        }
        return false;
    }
    if (test == QLatin1String("wasDealtCombatDamageThisTurnBy")) {
        if (!board.turnHistory || !board.sourceKey || board.turnHistory->damageTruncated) {
            return std::nullopt;
        }
        // Each source counts once, however often it hit.
        int hits = 0;
        QSet<QPair<quintptr, int>> seen;
        for (const TurnDamageEvent &damage : board.turnHistory->damageEvents) {
            if (!damage.combat || damage.amount <= 0 || damage.recipientPlayerId != id ||
                seen.contains(damage.source)) {
                continue;
            }
            seen.insert(damage.source);
            CardFacts facts = damage.sourceFacts;
            facts.isSource = damage.source == *board.sourceKey;
            const Match m = node.selector.matches(facts);
            if (m == Match::Unknown) {
                return std::nullopt;
            }
            hits += m == Match::Yes ? 1 : 0;
        }
        return passes(node.cmpOp, hits, node.cmpN);
    }
    return std::nullopt;
}

/// One player's turn-history tally for the `PlayerCount<set>$<prop>` stats that count this turn's events
/// (`LifeGainedThisTurn`, `CardsDrawn`, `SpellsCastThisTurn`); unset when the history does not answer it.
std::optional<int> playerHistoryStat(const QString &stat, int id, const BoardView &board)
{
    if (!board.turnHistory) {
        return std::nullopt;
    }
    if (stat == QLatin1String("LifeGainedThisTurn")) {
        return board.turnHistory->lifeGained.value(id, 0);
    }
    if (stat == QLatin1String("CardsDrawn")) {
        return board.turnHistory->drawn.value(id, 0);
    }
    if (stat == QLatin1String("SpellsCastThisTurn")) {
        if (board.turnHistory->castsTruncated) {
            return std::nullopt;
        }
        int cast = 0;
        for (const TurnCast &entry : board.turnHistory->casts) {
            cast += entry.casterId == id ? 1 : 0;
        }
        return cast;
    }
    return std::nullopt;
}

/// `PlayerCount<set>$<prop>`: the property of the set (its size, one number summed or compared over it, a
/// `HasProperty` test, a `Condition<op><n>` or a turn-history tally).
std::optional<int> playerProp(const Node &node, const BoardView &board)
{
    QList<int> ids;
    if (!playerCountSet(node.listName, board, ids)) {
        return std::nullopt;
    }
    if (node.playerMode == QLatin1String("Amount")) {
        return static_cast<int>(ids.size());
    }
    if (node.playerMode == QLatin1String("HighestValid") || node.playerMode == QLatin1String("LowestValid")) {
        return extremeControlled(node, board, ids, node.playerMode == QLatin1String("LowestValid"));
    }
    if (node.playerMode == QLatin1String("History")) {
        if (!board.turnHistory) {
            return std::nullopt;
        }
        const QHash<int, int> *tally = node.listProp == QLatin1String("LifeLostThisTurn") ? &board.turnHistory->lifeLost
                                       : node.listProp == QLatin1String("CardsDiscardedThisTurn")
                                           ? &board.turnHistory->discarded
                                           : nullptr;
        if (!tally) {
            return std::nullopt;
        }
        // The all-players sets add up every player the history recorded, including ones who already
        // left the game (their tally is still part of "all players this turn").
        if (node.listName == QLatin1String("Players") || node.listName == QLatin1String("Opponents")) {
            int total = 0;
            for (auto it = tally->cbegin(); it != tally->cend(); ++it) {
                if (node.listName == QLatin1String("Opponents") && it.key() == board.viewerId) {
                    continue;
                }
                total += it.value();
            }
            return total;
        }
        int total = 0;
        for (int id : ids) {
            total += tally->value(id, 0);
        }
        return total;
    }
    if (node.playerMode == QLatin1String("Test")) {
        int passing = 0;
        for (int id : ids) {
            const std::optional<bool> pass = playerTest(node, board, id);
            if (!pass) {
                return std::nullopt;
            }
            passing += *pass ? 1 : 0;
        }
        return passing;
    }
    if (node.playerMode == QLatin1String("Condition")) {
        int passing = 0;
        for (int id : ids) {
            BoardView relative = board;
            relative.relativePlayerId = id;
            // The condition is about that player: a nested count reads "you" as them (their spells, their lands).
            relative.viewerId = id;
            std::optional<int> n;
            std::optional<int> value;
            if (node.listProp == QLatin1String("Expr")) {
                // `Condition<op><n> <count expr>`: the expression is the number tested against n.
                n = node.cmpN;
                value = node.ref ? evaluateNode(*node.ref, relative) : std::nullopt;
            } else {
                n = node.ref ? evaluateNode(*node.ref, relative) : std::optional<int>(node.cmpN);
                if (node.listProp == QLatin1String("Life")) {
                    const PlayerStats *player = statsOf(id, board);
                    value = player ? player->life : std::nullopt;
                } else if (node.listProp == QLatin1String("CardsDiscardedThisTurn")) {
                    if (!board.turnHistory) {
                        return std::nullopt;
                    }
                    value = board.turnHistory->discarded.value(id, 0);
                } else {
                    value = playerHistoryStat(node.listProp, id, board);
                }
            }
            if (!n || !value) {
                return std::nullopt;
            }
            passing += passes(node.cmpOp, *value, *n) ? 1 : 0;
        }
        return passing;
    }
    // Sum / Highest / Lowest of one number over the set: a turn-history tally when it has one, else a public
    // number of the player.
    std::optional<int> best;
    int total = 0;
    for (int id : ids) {
        std::optional<int> value = playerHistoryStat(node.listProp, id, board);
        if (!value) {
            const PlayerStats *player = statsOf(id, board);
            if (!player) {
                return std::nullopt;
            }
            value = playerNumber(*player, node.listProp, board);
        }
        if (!value) {
            return std::nullopt;
        }
        total += *value;
        if (!best || (node.playerMode == QLatin1String("Lowest") ? *value < *best : *value > *best)) {
            best = value;
        }
    }
    if (node.playerMode == QLatin1String("Sum")) {
        return total;
    }
    return best;
}

std::optional<int> opponentPoison(const BoardView &board)
{
    if (board.playerStats.isEmpty()) {
        return std::nullopt;
    }
    int total = 0;
    for (const PlayerStats &player : board.playerStats) {
        total += player.you ? 0 : player.counters.value(QStringLiteral("poison"), 0);
    }
    return total;
}

std::optional<int> countDomain(const BoardView &board)
{
    static const QStringList basicTypes = {"Plains", "Island", "Swamp", "Mountain", "Forest"};
    QSet<QString> seen;
    for (const CardFacts &card : board.battlefield) {
        if (!card.youControl) {
            continue;
        }
        if (!card.typesKnown || card.typesMutable) {
            return std::nullopt; // it might be a land, or a static may have changed basic land types
        }
        if (!card.types.contains(QLatin1String("Land"))) {
            continue;
        }
        for (const QString &type : basicTypes) {
            if (card.types.contains(type)) {
                seen.insert(type);
            }
        }
    }
    return static_cast<int>(seen.size());
}

/// CR 205.3i: whether you control a Land with each of the subtypes Urza's Mine, Urza's Tower and Urza's Power-Plant.
/// Read from the battlefield facts, so a copy (CR 707.2) is judged by what it is now. A face-down permanent has no
/// types (CR 708.2) and so counts for nothing; a permanent whose types are not known, or that a static may change,
/// leaves the answer unknown unless the full set is already there.
std::optional<bool> controlsUrzaSet(const BoardView &board)
{
    bool mine = false, tower = false, plant = false, unknown = false;
    for (const CardFacts &card : board.battlefield) {
        if (!card.youControl || (card.faceDownKnown && card.faceDown)) {
            continue;
        }
        if (!card.typesKnown || card.typesMutable) {
            unknown = true;
            continue;
        }
        if (!card.types.contains(QLatin1String("Land")) || !card.types.contains(QLatin1String("Urza's"))) {
            continue;
        }
        mine = mine || card.types.contains(QLatin1String("Mine"));
        tower = tower || card.types.contains(QLatin1String("Tower"));
        plant = plant || card.types.contains(QLatin1String("Power-Plant"));
    }
    if (mine && tower && plant) {
        return true; // the full set among the known lands holds whatever the unknown permanents are
    }
    if (unknown) {
        return std::nullopt;
    }
    return false;
}

std::optional<int> applyOp(const Node::Op &op, int value, const BoardView &board)
{
    int n = op.n;
    if (op.operand) {
        const std::optional<int> operand = evaluateNode(*op.operand, board);
        if (!operand) {
            return std::nullopt;
        }
        n = *operand;
    }
    switch (op.kind) {
        case OpKind::Plus:
            return value + n;
        case OpKind::Minus:
            return value - n;
        case OpKind::Times:
            return value * n;
        case OpKind::NMinus:
            return n - value;
        case OpKind::LimitMax:
            return qMin(value, n);
        case OpKind::LimitMin:
            return qMax(value, n);
        case OpKind::Twice:
            return value * 2;
        case OpKind::Thrice:
            return value * 3;
        case OpKind::HalfUp:
            // Rounding of negative halves isn't pinned down, so only non-negative values are known.
            return value < 0 ? std::nullopt : std::optional<int>((value + 1) / 2);
        case OpKind::HalfDown:
            return value < 0 ? std::nullopt : std::optional<int>(value / 2);
        case OpKind::ThirdUp:
            // Pox-style "a third, rounded up": the same non-negative limit as the halves.
            return value < 0 ? std::nullopt : std::optional<int>((value + 2) / 3);
        case OpKind::ThirdDown:
            return value < 0 ? std::nullopt : std::optional<int>(value / 3);
        case OpKind::DivideDown:
            // `/DivideEvenlyDown.N`: whole division, rounding down; only non-negative values over a positive N.
            return (value < 0 || n <= 0) ? std::nullopt : std::optional<int>(value / n);
        case OpKind::DivideUp:
            return (value < 0 || n <= 0)
                       ? std::nullopt
                       : std::optional<int>(static_cast<int>((static_cast<qint64>(value) + n - 1) / n));
        case OpKind::Mod:
            return (value < 0 || n <= 0) ? std::nullopt : std::optional<int>(value % n);
        case OpKind::Pow: {
            // `Number$2/Pow.X`: the value raised to N; refuse anything that would overflow.
            if (n < 0 || n > 30) {
                return std::nullopt;
            }
            qint64 result = 1;
            for (int i = 0; i < n; ++i) {
                result *= value;
                if (result > 1000000000 || result < -1000000000) {
                    return std::nullopt;
                }
            }
            return static_cast<int>(result);
        }
        case OpKind::Abs:
            // -INT_MIN is not representable: stay manual rather than overflow.
            if (value == std::numeric_limits<int>::min()) {
                return std::nullopt;
            }
            return value < 0 ? -value : value;
    }
    return std::nullopt;
}

/// The result a two-way count picks: its SVar's value when it names one, else the number.
std::optional<int> branch(const Node &node, bool yes, const BoardView &board)
{
    const auto &ref = yes ? node.thenRef : node.elseRef;
    if (ref) {
        return evaluateNode(*ref, board);
    }
    return yes ? node.thenValue : node.elseValue;
}

/// `TriggerObjectsCurrentCastSpells$Valid <sel>`: the spells on the stack matching the selector. The stack list is
/// complete, so an empty one is a real zero; a card the selector can't judge leaves the count unknown.
std::optional<int> countStackCards(const Node &node, const BoardView &board)
{
    int total = 0;
    for (const CardFacts &card : board.stackCards) {
        const Match m = node.selector.matches(card);
        if (m == Match::Unknown) {
            return std::nullopt;
        }
        total += m == Match::Yes ? 1 : 0;
    }
    return total;
}

/// The numbers the server gathered for one player-valued `Triggered<Object>$` operand.
const BoardView::TriggeredPlayerView *triggeredPlayerView(const QString &object, const BoardView &board)
{
    const std::optional<BoardView::TriggeredPlayerView> *view = nullptr;
    if (object == QLatin1String("TriggeredDefendingPlayer")) {
        view = &board.triggeredDefender;
    } else if (object == QLatin1String("TriggeredTarget")) {
        view = &board.triggeredTargetPlayer;
    } else if (object == QLatin1String("TriggeredActivator")) {
        view = &board.triggeredActivator;
    } else if (object == QLatin1String("TriggeredCardController")) {
        view = &board.triggeredCardController;
    }
    return view && *view ? &**view : nullptr;
}

/// The player id a player-valued `Triggered<Object>$` operand names.
std::optional<int> triggeredPlayerObjectId(const QString &object, const BoardView &board)
{
    if (object == QLatin1String("TriggeredPlayer")) {
        return board.triggeredPlayerId;
    }
    if (const BoardView::TriggeredPlayerView *view = triggeredPlayerView(object, board)) {
        return view->id;
    }
    return std::nullopt;
}

/// `Triggered<Object>$LifeTotal` and kin: one public number of the named player.
std::optional<int> triggeredPlayerNumber(const QString &object, const QString &prop, const BoardView &board)
{
    if (object == QLatin1String("TriggeredPlayer")) {
        // The event player's numbers the board already carries.
        if (prop == QLatin1String("Life")) {
            return board.triggeredPlayerLife;
        }
        if (prop == QLatin1String("Hand")) {
            return board.triggeredPlayerHand;
        }
        return std::nullopt;
    }
    const BoardView::TriggeredPlayerView *view = triggeredPlayerView(object, board);
    if (!view) {
        return std::nullopt;
    }
    if (prop == QLatin1String("OpponentsAttackedThisTurn")) {
        // Distinct other players that player's creatures attacked this turn; no history, no answer.
        if (!board.turnHistory) {
            return std::nullopt;
        }
        int count = 0;
        // Only attacks aimed at the player itself count, not at a planeswalker or battle of theirs (CR 508.3a).
        const auto byDefender = board.turnHistory->attackedDirectlyByPlayer.value(view->id);
        for (auto it = byDefender.cbegin(); it != byDefender.cend(); ++it) {
            count += (it.key() != view->id && !it.value().isEmpty()) ? 1 : 0;
        }
        return count;
    }
    if (prop == QLatin1String("Life")) {
        return view->life;
    }
    if (prop == QLatin1String("Hand")) {
        return view->hand;
    }
    if (prop == QLatin1String("Library")) {
        return view->library;
    }
    if (prop == QLatin1String("Graveyard")) {
        return view->graveyard;
    }
    if (prop == QLatin1String("SpellsCastThisTurn")) {
        // The spells that player cast this turn, the one being cast included (Rug of Smothering).
        return playerHistoryStat(prop, view->id, board);
    }
    if (prop.startsWith(QLatin1String("Counters."))) {
        return view->counters.value(playerCounterKey(prop.mid(9)), 0);
    }
    return std::nullopt;
}

/// `Triggered<Object>$Valid[Zone] <selector>`: the selector is judged with the named player as "you".
std::optional<int> countForTriggeredPlayer(const Node &node, const BoardView &board)
{
    const std::optional<int> id = triggeredPlayerObjectId(node.listName, board);
    if (!id) {
        return std::nullopt;
    }
    QList<CardFacts> cards;
    if (node.listProp == QLatin1String("Battlefield")) {
        cards = board.battlefield;
        if (*id != board.viewerId) {
            if (board.battlefieldControllers.size() != cards.size()) {
                return std::nullopt; // who controls each permanent isn't known here
            }
            for (int i = 0; i < cards.size(); ++i) {
                cards[i].youControl = board.battlefieldControllers[i] == *id;
                cards[i].youOwn = cards[i].ownerKnown && cards[i].ownerId == *id;
            }
        }
    } else if (node.listProp == QLatin1String("Graveyard")) {
        cards = board.yourGraveyard + board.oppGraveyards;
        for (CardFacts &card : cards) {
            card.youOwn = card.ownerKnown && card.ownerId == *id;
            card.youControl = card.youOwn;
        }
    } else if (node.listProp == QLatin1String("Exile")) {
        if (!board.exileKnown) {
            return std::nullopt;
        }
        cards = board.yourExile + board.oppExiles;
        for (CardFacts &card : cards) {
            card.youOwn = card.ownerKnown && card.ownerId == *id;
            card.youControl = card.youOwn;
        }
    } else {
        return std::nullopt;
    }
    int total = 0;
    for (const CardFacts &card : cards) {
        const Match m = node.selector.matches(card);
        if (m == Match::Unknown) {
            return std::nullopt;
        }
        total += m == Match::Yes ? 1 : 0;
    }
    return total;
}

/// One side of a damage record entry as a selector sees it: the controller it had then, plus the board references
/// (`Self` / `Other`, the chosen player, the players a loop remembers) the selector may name.
CardFacts damageSideFacts(CardFacts facts, int controllerId, QPair<quintptr, int> key, const BoardView &board)
{
    facts.youControl = controllerId == board.viewerId;
    facts.youControlKnown = true;
    facts.controllerId = controllerId;
    facts.isSource = board.sourceKey && key == *board.sourceKey;
    if (board.chosenPlayerId) {
        facts.chosenPlayerKnown = true;
        facts.controlledByChosenPlayer = controllerId == *board.chosenPlayerId;
    }
    if (board.rememberedPlayerIds) {
        facts.rememberedPlayerIds = *board.rememberedPlayerIds;
        facts.rememberedPlayerKnown = true;
        facts.controlledByRememberedPlayer = board.rememberedPlayerIds->contains(controllerId);
    }
    return facts;
}

Match eitherMatch(Match a, Match b)
{
    if (a == Match::Yes || b == Match::Yes) {
        return Match::Yes;
    }
    return (a == Match::Unknown || b == Match::Unknown) ? Match::Unknown : Match::No;
}

/// The damaged side of an entry against the node's recipient selector: the player words first (a card is never a
/// player), then the card selector (a player is never a permanent).
Match matchDamageRecipient(const Node &node, const TurnDamageEvent &entry, const BoardView &board)
{
    Match result = Match::No;
    const bool player = entry.recipientPlayerId >= 0;
    for (const QString &word : node.recipientPlayers) {
        const Match m = word == QLatin1String("You")
                            ? (player && entry.recipientPlayerId == board.viewerId ? Match::Yes : Match::No)
                        : word == QLatin1String("Player") ? (player ? Match::Yes : Match::No)
                        : word == QLatin1String("Opponent")
                            ? (player && entry.recipientPlayerId != board.viewerId ? Match::Yes : Match::No)
                        : word == QLatin1String("Any") ? Match::Yes
                                                       : Match::Unknown;
        result = eitherMatch(result, m);
    }
    if (!player && node.hasListFilter) {
        Match m = node.listFilter.matches(
            damageSideFacts(entry.recipientFacts, entry.recipientControllerId, entry.recipient, board));
        if (node.requiresExcess) {
            // `...wasDealtExcessDamageThisTurn`: the record's excess is what the damage beyond lethal was, and an
            // entry whose excess the server could not tell makes the answer unknown, never no.
            m = m == Match::No ? Match::No : !entry.excessKnown ? Match::Unknown : entry.excess > 0 ? m : Match::No;
        }
        result = eitherMatch(result, m);
    }
    return result;
}

/// The counts over the turn's damage record: a total, the number of different sources, or the largest amount. The
/// source selector is in `node.selector`, the damaged side in `listFilter` / `recipientPlayers`; for the damage to
/// this card (`TotalDamageThisTurn`) the damaged side is the source (or the triggered card) itself.
std::optional<int> countDamageEvents(const Node &node, const BoardView &board)
{
    const TurnHistory &history = *board.turnHistory;
    if (history.damageTruncated) {
        return std::nullopt;
    }
    std::optional<quintptr> self;
    if (node.kind == Node::HistoryDamageToSelf) {
        self = node.listName == QLatin1String("TriggeredCard") ? board.triggeredCardIdentity : board.sourceIdentity;
        if (!self) {
            return std::nullopt;
        }
    }
    bool unknown = false;
    int total = 0;
    int largest = 0;
    QSet<QPair<quintptr, int>> sources;
    for (const TurnDamageEvent &entry : history.damageEvents) {
        if (node.listProp == QLatin1String("Combat") && !entry.combat) {
            continue;
        }
        if (entry.source.first == 0 || (entry.recipientPlayerId < 0 && entry.recipient.first == 0)) {
            unknown = true; // a side the record could not name
            continue;
        }
        const Match from = !node.hasSourceSelector
                               ? Match::Yes
                               : node.selector.matches(
                                     damageSideFacts(entry.sourceFacts, entry.sourceControllerId, entry.source, board));
        const Match to =
            node.kind == Node::HistoryDamageToSelf ? (entry.recipient.first == *self ? Match::Yes : Match::No)
            : (!node.hasListFilter && node.recipientPlayers.isEmpty()) ? Match::Yes
                                                                       : matchDamageRecipient(node, entry, board);
        if (from == Match::Unknown || to == Match::Unknown) {
            unknown = true;
            continue;
        }
        if (from != Match::Yes || to != Match::Yes) {
            continue;
        }
        switch (node.kind) {
            case Node::HistoryDamageSum:
            case Node::HistoryDamageToSelf:
                total += entry.amount;
                break;
            case Node::HistoryDamageSources:
                sources.insert(entry.source);
                break;
            case Node::HistoryDamageMax:
                largest = qMax(largest, entry.amount);
                break;
            default:
                break;
        }
    }
    if (unknown) {
        return std::nullopt;
    }
    return node.kind == Node::HistoryDamageSources ? sources.size()
           : node.kind == Node::HistoryDamageMax   ? largest
                                                   : total;
}

std::optional<int> evaluateNode(const Node &node, const BoardView &board)
{
    if (node.selectorX) {
        // The selector's stat test names an SVar: read it now, bind it on a copy (a parsed expression is
        // reused), and evaluate the bound copy. An unknown value stays unknown, never 0.
        const std::optional<int> x = evaluateNode(*node.selectorX, board);
        if (!x) {
            return std::nullopt;
        }
        Node bound = node;
        bound.selectorX.reset();
        bound.selector.bindX(*x);
        return evaluateNode(bound, board);
    }
    std::optional<int> value;
    switch (node.kind) {
        case Node::Number:
            value = node.number;
            break;
        case Node::Cards:
            if (node.selector.usesX() && node.selector.xVar == QLatin1String("ChosenNumber") && board.chosenNumber) {
                // `powerEQChosen` in a Count$Valid selector: the number the source kept as it entered.
                Node bound = node;
                bound.selector.bindX(*board.chosenNumber);
                value = countCards(bound, board);
            } else {
                value = countCards(node, board);
            }
            break;
        case Node::Devotion:
            value = countDevotion(node, board);
            break;
        case Node::Hand: {
            if (node.listName == QLatin1String("RememberedCards")) {
                if (!board.rememberedPlayerIds || !board.rememberedHandOwnerIds) {
                    break; // not named: the amount stays manual
                }
                int total = 0;
                for (int id : *board.rememberedHandOwnerIds) {
                    total += board.rememberedPlayerIds->contains(id) ? 1 : 0;
                }
                value = total;
                break;
            }
            if (node.listName == QLatin1String("Remembered")) {
                // `ValidHand Card.OwnedBy Player.IsRemembered`: the hand sizes of the players an earlier link
                // remembered, when the server named them and their numbers.
                if (!board.rememberedPlayerIds) {
                    break; // not named: the amount stays manual
                }
                std::optional<int> total = 0;
                for (int id : *board.rememberedPlayerIds) {
                    std::optional<int> hand;
                    for (const PlayerStats &stat : board.playerStats) {
                        if (stat.id == id) {
                            hand = stat.hand;
                            break;
                        }
                    }
                    if (!hand) {
                        total = std::nullopt;
                        break;
                    }
                    *total += *hand;
                }
                value = total;
                break;
            }
            if (!node.listName.isEmpty()) {
                // A hand the server names through a player form: only its size is known, so the whole hand is
                // counted (a selector that filters it is never parsed into this node).
                std::optional<int> id;
                if (node.listName == QLatin1String("ChosenPlayer")) {
                    id = board.chosenPlayerId;
                } else if (node.listName == QLatin1String("EnchantedController")) {
                    if (board.attachedHostCard && board.attachedHostCard->controllerId >= 0) {
                        id = board.attachedHostCard->controllerId;
                    }
                } else if (node.listName == QLatin1String("TriggeredAttacker")) {
                    if (board.triggeredAttacker && board.triggeredAttacker->controllerId >= 0) {
                        id = board.triggeredAttacker->controllerId;
                    }
                }
                if (!id) {
                    break; // the server did not name that player: the amount stays manual
                }
                if (const PlayerStats *stat = statsOf(*id, board)) {
                    value = stat->hand;
                } else if (node.listName == QLatin1String("ChosenPlayer") && board.chosenPlayerLeft) {
                    value = 0; // nothing to count (the ruling on Nyxathid)
                }
                break;
            }
            int size = board.yourHandSize;
            if (node.oppHands) {
                size = 0;
                for (int s : board.oppHandSizes) {
                    size += s;
                }
            }
            value = size;
            break;
        }
        case Node::AllHands: {
            int size = board.yourHandSize;
            for (int s : board.oppHandSizes) {
                size += s;
            }
            value = size;
            break;
        }
        case Node::LifeLost:
            value = board.lifeLost;
            break;
        case Node::Domain:
            value = countDomain(board);
            break;
        case Node::ListProp:
            if (node.listName == QLatin1String("Remembered")) {
                if (!node.hasListFilter &&
                    (node.listProp == QLatin1String("Amount") || node.listProp == QLatin1String("Number")) &&
                    board.rememberedAmount.has_value()) {
                    value = *board.rememberedAmount;
                } else if (node.listProp == QLatin1String("Number")) {
                    // nothing recorded: unknown
                } else if (board.remembered) {
                    value = listProp(*board.remembered, node, board.imprinted ? &*board.imprinted : nullptr);
                    // Forge keeps remembered players in the same set as the cards, and `Count$RememberedSize`
                    // counts both (Mind Bomb writes `Minus.1` for the iteration player). `Remembered$Amount` is
                    // cards-only, as Dark Deal's script notes.
                    if (value && node.countsRememberedPlayers && !node.hasListFilter &&
                        board.rememberedPlayerCount.has_value()) {
                        *value += *board.rememberedPlayerCount;
                    }
                }
            } else if (node.listName == QLatin1String("ChosenCard")) {
                // CHOSEN-STATE: the cards a ChooseCard link chose, resolved like Defined$ ChosenCard.
                if (board.chosenCards) {
                    value = listProp(*board.chosenCards, node);
                }
            } else if (node.listName == QLatin1String("Revealed")) {
                // The cards an earlier link revealed (RememberRevealed$); unset when nothing was revealed.
                if (board.revealedCards) {
                    value = listProp(*board.revealedCards, node);
                }
            } else if (node.listName == QLatin1String("Imprinted")) {
                // The cards imprinted on the source; an empty list is a real zero, an unset one stays manual.
                if (board.imprinted) {
                    if (node.hasListFilter && board.targetPlayerId.has_value()) {
                        // `Imprinted$Valid Card.OwnedBy Targeted$CardManaCost`: a pass's player stands in for the
                        // targeted one, so the filter's `OwnedBy Targeted` reads that player's id against each card's
                        // owner.
                        QList<CardFacts> read = *board.imprinted;
                        for (CardFacts &facts : read) {
                            facts.ownedBy.targeted = *board.targetPlayerId;
                            facts.ownerKnown = facts.ownerKnown || facts.ownerId >= 0;
                        }
                        value = listProp(read, node, board.remembered ? &*board.remembered : nullptr);
                    } else {
                        value = listProp(*board.imprinted, node, board.remembered ? &*board.remembered : nullptr);
                    }
                }
            } else if (node.listName == QLatin1String("ExiledWith")) {
                // The cards exiled with the source; unset when the server has no record, so the count stays manual.
                if (board.exiledWith) {
                    value = listProp(*board.exiledWith, node);
                }
            } else if (node.listName == QLatin1String("TriggerRemembered")) {
                // The cards a reflexive trigger carried (ImmediateTrigger RememberObjects$ Remembered); unset
                // elsewhere.
                if (board.triggerRememberedCards) {
                    value = listProp(*board.triggerRememberedCards, node);
                }
            } else if (node.listName == QLatin1String("TriggeredCard") ||
                       node.listName == QLatin1String("TriggeredObject")) {
                // TriggeredObject$ is Forge's generic event object; the server records it as the event card.
                if (board.triggeredCard) {
                    value = listProp(QList<CardFacts>{*board.triggeredCard}, node);
                }
            } else if (node.listName == QLatin1String("TriggeredAttacker")) {
                if (board.triggeredAttacker) {
                    value = listProp(QList<CardFacts>{*board.triggeredAttacker}, node);
                }
            } else if (node.listName == QLatin1String("Source")) {
                if (board.sourceCard) {
                    value = listProp(QList<CardFacts>{*board.sourceCard}, node);
                }
            } else if (node.listName == QLatin1String("Enchanted") || node.listName == QLatin1String("Equipped")) {
                if (board.attachedHostCard) {
                    value = listProp(QList<CardFacts>{*board.attachedHostCard}, node);
                }
            } else if (node.listName == QLatin1String("OriginalHost")) {
                // R6a: the card that granted the resolving ability; unset when it is gone, so the count stays manual.
                if (board.originalHostCard) {
                    value = listProp(QList<CardFacts>{*board.originalHostCard}, node);
                }
            } else if (node.listName == QLatin1String("Devoured")) {
                // The creatures the source devoured as it entered; unset when the server did not say.
                if (board.devoured) {
                    value = listProp(*board.devoured, node);
                }
            } else if (node.listName == QLatin1String("Sacrificed") || node.listName == QLatin1String("Discarded") ||
                       node.listName == QLatin1String("Exiled") || node.listName == QLatin1String("Tapped")) {
                // COST-PAID-LKI: the cards the ability's cost sacrificed, discarded or exiled, as they were when paid.
                const std::optional<QList<CardFacts>> &paid =
                    node.listName == QLatin1String("Sacrificed")  ? board.paidSacrificed
                    : node.listName == QLatin1String("Discarded") ? board.paidDiscarded
                    : node.listName == QLatin1String("Tapped")    ? board.paidTapped
                                                                  : board.paidExiled;
                if (paid) {
                    value = listProp(*paid, node);
                }
            } else if (node.listName == QLatin1String("TriggerObjectsAttackers")) {
                // CardPower and GreatestCardPower read only the attackers this trigger matched (Witch-king,
                // Sky Scourge; Aloy, Savior of Meridian). Valid and other properties read the declaration's
                // attackers (already filtered by AttackedTarget$).
                const bool matchedOnly =
                    node.listProp == QLatin1String("CardPower") || node.listProp == QLatin1String("GreatestCardPower");
                const std::optional<QList<CardFacts>> &attackers =
                    matchedOnly ? board.triggeredMatchedAttackers : board.triggeredAttackers;
                if (attackers) {
                    value = listProp(*attackers, node);
                }
            } else if (node.listName == QLatin1String("TriggeredBlocker")) {
                if (board.triggeredBlocker) {
                    value = listProp(QList<CardFacts>{*board.triggeredBlocker}, node);
                }
            } else if (node.listName == QLatin1String("TriggeredSource")) {
                if (board.triggeredSource) {
                    value = listProp(QList<CardFacts>{*board.triggeredSource}, node);
                }
            } else if (node.listName == QLatin1String("TriggerObjectsCards")) {
                // The ChangesZoneAll batch's cards; unset when the event carried none.
                if (board.triggeredObjectsCards) {
                    value = listProp(*board.triggeredObjectsCards, node);
                }
            } else if (node.listName == QLatin1String("TriggerObjectsCurrentCastSpells")) {
                value = countStackCards(node, board);
            } else if (node.listName == QLatin1String("TriggeredSpellAbilityTargets")) {
                // The triggering spell's targets, from its arrows on the stack; unset when the server could not read
                // them, so the count stays manual.
                if (board.triggeredSpellAbilityTargets) {
                    value = listProp(*board.triggeredSpellAbilityTargets, node);
                }
            } else if (node.listName == QLatin1String("ParentTargeted")) {
                if (board.parentTargetedCard) {
                    value = listProp(QList<CardFacts>{*board.parentTargetedCard}, node);
                }
            } else if (node.listName == QLatin1String("TargetedByTarget")) {
                // The chain's targeted spell's own targets, from its arrows on the stack; unset when the server could
                // not read them (the chain's target was no spell, or it left the stack), so the count stays manual.
                if (board.targetedByTargetCards) {
                    value = listProp(*board.targetedByTargetCards, node);
                }
            } else if (node.listName == QLatin1String("SpellTargeted")) {
                // A target that was a spell on the stack: empty (zero) when the chain's target was a permanent.
                if (board.chainTargetsKnown) {
                    value = listProp(board.spellTargetedCard ? QList<CardFacts>{*board.spellTargetedCard}
                                                             : QList<CardFacts>{},
                                     node);
                }
            } else if (node.listName == QLatin1String("Targeted")) {
                if (node.listProp == QLatin1String("TotalDamageReceivedThisTurn")) {
                    // The damage record of the targeted card, looked up by the server (it has the card's identity).
                    value = board.targetedDamageReceivedThisTurn;
                } else if (board.targetedCard) {
                    value = listProp(QList<CardFacts>{*board.targetedCard}, node);
                } else if (board.chainTargetsKnown) {
                    value = listProp(QList<CardFacts>{}, node); // the chain's target was a spell: no permanent
                } else if (board.targetPlayerId && node.listProp == QLatin1String("Valid")) {
                    value = listProp(QList<CardFacts>{}, node); // the target is a player: no card matches
                }
            }
            break;
        case Node::SourceCounters:
            if (board.sourceCounters) {
                if (node.counterType == QLatin1String("ALL")) {
                    int total = 0;
                    for (int n : *board.sourceCounters) {
                        total += n;
                    }
                    value = total;
                } else {
                    value = board.sourceCounters->value(node.counterType, 0);
                }
            }
            break;
        case Node::PlayerCount:
            value = board.playerCount;
            break;
        case Node::PlayerCountersAll:
            value = allPlayerCounters(board);
            break;
        case Node::PlayerStat:
            value = playerStat(node, board);
            break;
        case Node::PlayerProp:
            value = playerProp(node, board);
            break;
        case Node::Monarch:
            if (board.youAreMonarch) {
                value = *board.youAreMonarch ? node.number : node.number2;
            }
            break;
        case Node::Initiative:
            if (board.youHaveInitiative) {
                value = *board.youHaveInitiative ? node.number : node.number2;
            }
            break;
        case Node::UrzaLands:
            if (const std::optional<bool> set = controlsUrzaSet(board)) {
                value = *set ? node.number : node.number2;
            }
            break;
        case Node::Blessing:
            if (board.youHaveCitysBlessing) {
                value = *board.youHaveCitysBlessing ? node.number : node.number2;
            }
            break;
        case Node::DungeonsCompleted:
            if (board.completedDungeons) {
                if (node.listProp == QLatin1String("Amount")) {
                    value = int(board.completedDungeons->size());
                } else if (node.listProp == QLatin1String("DifferentCardNames")) {
                    QSet<QString> distinct;
                    for (const QString &name : *board.completedDungeons) {
                        distinct.insert(name.toLower());
                    }
                    value = int(distinct.size());
                } else if (!node.namedCard.isEmpty()) {
                    int n = 0;
                    for (const QString &name : *board.completedDungeons) {
                        if (name.compare(node.namedCard, Qt::CaseInsensitive) == 0) {
                            ++n;
                        }
                    }
                    value = n;
                }
            }
            break;
        case Node::HighestOppControlled:
            value = highestControlled(node, board, board.allOpponentIds);
            break;
        case Node::EnchantedControllerCreatures:
            value = enchantedControllerCreatures(board);
            break;
        case Node::SecondMostProminentColor:
            value = secondMostProminentColor(node, board);
            break;
        case Node::MostCardName:
            value = mostCardName(node, board);
            break;
        case Node::MostProminentCreatureType:
            value = mostProminentCreatureType(node, board);
            break;
        case Node::ChromaInGrave: {
            // The coloured symbols in the mana costs of your graveyard's cards (CR 700.5a counts each symbol once).
            int total = 0;
            bool known = true;
            for (const CardFacts &card : board.yourGraveyard) {
                if (!card.manaCostKnown) {
                    known = false;
                    break;
                }
                const int symbols = devotionSymbols(card.manaCost, node.devotionColors);
                if (symbols < 0) {
                    known = false;
                    break;
                }
                total += symbols;
            }
            if (known) {
                value = total;
            }
            break;
        }
        case Node::Presence: {
            // A permanent of the type on the battlefield, or the optional cost was paid (a Reveal cost of the type).
            bool present = false;
            bool known = true;
            for (const CardFacts &card : board.battlefield) {
                if (!card.youControl) {
                    continue;
                }
                const Match m = node.selector.matches(card);
                if (m == Match::Unknown) {
                    known = false;
                } else if (m == Match::Yes) {
                    present = true;
                }
            }
            if (present) {
                value = branch(node, true, board);
            } else if (known && board.optionalCostPaid) {
                value = branch(node, *board.optionalCostPaid, board);
            }
            break;
        }
        case Node::HighestNonTriggered:
            // You and your opponents, less the triggered player; viewerId says who "you" are.
            if (board.triggeredPlayerId && board.viewerId >= 0) {
                QList<int> others = board.allOpponentIds;
                others.append(board.viewerId);
                others.removeAll(*board.triggeredPlayerId);
                value = highestControlled(node, board, others);
            }
            break;
        case Node::TriggeredPlayerDomain:
            if (board.triggeredPlayerId && board.battlefieldControllers.size() == board.battlefield.size()) {
                BoardView theirs;
                theirs.battlefield = board.battlefield;
                for (qsizetype i = 0; i < theirs.battlefield.size(); ++i) {
                    theirs.battlefield[i].youControl = board.battlefieldControllers[i] == *board.triggeredPlayerId;
                }
                value = countDomain(theirs);
            }
            break;
        case Node::HistoryLandsPlayed:
            if (board.turnHistory) {
                // PlayerCountPropertyYou$ is viewer-scoped: only the viewer's own land plays count.
                value = node.selectorGiven ? board.turnHistory->countLandPlays(node.selector, board.viewerId,
                                                                               TurnHistory::SacrificeScope::You)
                                           : std::optional<int>(board.turnHistory->landPlays.value(board.viewerId, 0));
            }
            break;
        case Node::HistoryActivated:
            if (board.turnHistory) {
                value = board.turnHistory->countActivations(node.selector, board.viewerId);
            }
            break;
        case Node::HistoryOpponentsAttacked:
            if (board.turnHistory) {
                // Distinct other players the viewer's creatures attacked this turn (a planeswalker counts for its
                // owner).
                int count = 0;
                const auto byDefender = board.turnHistory->attackedOpponentsByPlayer.value(board.viewerId);
                for (auto it = byDefender.cbegin(); it != byDefender.cend(); ++it) {
                    count += (it.key() != board.viewerId && !it.value().isEmpty()) ? 1 : 0;
                }
                value = count;
            }
            break;
        case Node::HistoryCombatDamageSinceLastTurn:
            if (board.turnHistory) {
                // PlayerCountPropertyYou$BeenDealtCombatDamageSinceLastTurn: 1 when the viewer took combat damage
                // since the end of their own last turn (the mark is cleared as their turn ends).
                value = board.turnHistory->playersDealtCombatDamageSinceLastTurn.contains(board.viewerId) ? 1 : 0;
            }
            break;
        case Node::HistoryBeenAttacked:
            if (board.turnHistory && board.turnHistory->combatsBegun <= 1) {
                // Whether an opponent attacked the viewer (or their planeswalker/battle: the defender is its
                // controller) this combat. The history keeps this turn's attacks, so it equals this combat's only
                // while no second combat has begun; a gate reading it is measured in the combat step (the cards are
                // phase-restricted), and after the second combat begins it stays unknown rather than guess.
                int attacked = 0;
                for (auto it = board.turnHistory->attackedOpponentsByPlayer.cbegin();
                     it != board.turnHistory->attackedOpponentsByPlayer.cend(); ++it) {
                    attacked =
                        (it.key() != board.viewerId && !it.value().value(board.viewerId).isEmpty()) ? 1 : attacked;
                }
                value = attacked;
            }
            break;
        case Node::HighestOppLifeLost:
            if (board.turnHistory && !board.opponentIds.isEmpty()) {
                int best = 0;
                for (int id : board.opponentIds) {
                    best = qMax(best, board.turnHistory->lifeLost.value(id, 0));
                }
                value = best;
            }
            break;
        case Node::HighestSpeedOthers:
            value = board.nonTargetedControllerHighestSpeed;
            break;
        case Node::HighestLifeTotal:
            value = board.highestLife;
            break;
        case Node::TiedForHighestLife:
            value = board.tiedForHighestLife;
            break;
        case Node::HighestAnyLifeLost:
            if (board.turnHistory) {
                int best = 0;
                for (auto it = board.turnHistory->lifeLost.cbegin(); it != board.turnHistory->lifeLost.cend(); ++it) {
                    best = qMax(best, it.value());
                }
                value = best;
            }
            break;
        case Node::PlayersLostLife:
            if (board.turnHistory) {
                // Only players still in the game: opponentIds, plus you for `Players`.
                QList<int> ids = board.opponentIds;
                if (node.listName == QLatin1String("Players")) {
                    ids.append(board.viewerId);
                }
                int total = 0;
                for (int id : ids) {
                    total += board.turnHistory->lifeLost.value(id, 0) > 0 ? 1 : 0;
                }
                value = total;
            }
            break;
        case Node::HighestDiscarded:
            value = board.highestDiscarded;
            break;
        case Node::HighestGraveyard:
            value = board.highestGraveyard;
            break;
        case Node::OpponentCount:
            value = board.opponentCount;
            break;
        case Node::TargetHand:
            if (node.listProp.startsWith(QLatin1String("Counters."))) {
                value = board.targetPlayerCounters.value(playerCounterKey(node.listProp.mid(9)), 0);
            } else if (node.listProp == QLatin1String("CommanderCasts")) {
                value = board.targetPlayerCommanderCasts;
            } else {
                value = node.listProp == QLatin1String("Life")        ? board.targetPlayerLife
                        : node.listProp == QLatin1String("Library")   ? board.targetPlayerLibrary
                        : node.listProp == QLatin1String("Graveyard") ? board.targetPlayerGraveyard
                                                                      : board.targetPlayerHand;
            }
            break;
        case Node::TargetedControllerZone:
            if (node.listProp == QLatin1String("Library")) {
                value = board.targetedControllerLibrary;
            } else if (node.listProp == QLatin1String("Graveyard")) {
                value = board.targetedControllerGraveyard;
            } else if (node.listProp == QLatin1String("Hand")) {
                value = board.targetedControllerHand;
            } else if (node.listProp.startsWith(QLatin1String("Counters."))) {
                // `TargetedController$Counters.Poison`: a counter kind the player doesn't have is 0.
                value = board.targetedControllerCounters.value(playerCounterKey(node.listProp.mid(9)), 0);
            } else if (node.listProp == QLatin1String("Speed")) {
                value = board.targetedControllerSpeed;
            } else if (node.listProp == QLatin1String("LandsInGraveyard")) {
                // `TargetedController$LandsInGraveyard`: the land cards in that player's graveyard.
                if (board.targetedControllerGraveyardCards) {
                    int lands = 0;
                    bool known = true;
                    for (const CardFacts &card : *board.targetedControllerGraveyardCards) {
                        if (!card.typesKnown) {
                            known = false;
                            break;
                        }
                        if (card.types.contains(QLatin1String("Land"))) {
                            ++lands;
                        }
                    }
                    if (known) {
                        value = lands;
                    }
                }
            }
            break;
        case Node::TargetHistory:
            if (board.turnHistory && board.targetPlayerId) {
                const auto &seen = node.listProp == QLatin1String("CardsDrawn") ? board.turnHistory->drawn
                                   : node.listProp == QLatin1String("CardsDiscardedThisTurn")
                                       ? board.turnHistory->discarded
                                       : board.turnHistory->lifeLost;
                value = seen.value(*board.targetPlayerId, 0);
            }
            break;
        case Node::TargetView: {
            if (!board.targetPlayerId) {
                break;
            }
            BoardView theirs = board;
            if (node.listName == QLatin1String("Graveyard")) {
                if (!board.targetPlayerGraveyardCards) {
                    break;
                }
                theirs.yourGraveyard = *board.targetPlayerGraveyardCards;
                theirs.oppGraveyards.clear();
            } else {
                if (board.battlefieldControllers.size() != board.battlefield.size()) {
                    break;
                }
                for (qsizetype i = 0; i < theirs.battlefield.size(); ++i) {
                    theirs.battlefield[i].youControl = board.battlefieldControllers[i] == *board.targetPlayerId;
                    theirs.battlefield[i].ownerKnown = false; // ownership is only known relative to the caster
                }
            }
            value = evaluateNode(*node.ref, theirs);
            break;
        }
        case Node::YouActive:
            if (board.yourTurn) {
                value = *board.yourTurn ? 1 : 0;
            }
            break;
        case Node::DefenderHand:
            value = board.defendingPlayerHand;
            break;
        case Node::TriggeredPlayerProp:
            value = triggeredPlayerNumber(node.listName, node.listProp, board);
            break;
        case Node::TriggeredPlayerView:
            value = countForTriggeredPlayer(node, board);
            break;
        case Node::TriggeredTargetStat:
            value = node.listProp == QLatin1String("Life") ? board.triggeredTargetLife : board.triggeredTargetHand;
            break;
        case Node::TriggeredPlayerStat:
            value = node.listProp == QLatin1String("Life") ? board.triggeredPlayerLife : board.triggeredPlayerHand;
            break;
        case Node::TriggeredPlayerLifeStarted:
            if (board.triggeredPlayerId && board.turnHistory) {
                const auto life = board.turnHistory->lifeStarted.constFind(*board.triggeredPlayerId);
                if (life != board.turnHistory->lifeStarted.constEnd()) {
                    value = *life;
                }
            }
            break;
        case Node::TriggeredPlayerUntappedLands:
            if (board.triggeredPlayerId && board.turnHistory) {
                value = board.turnHistory->untappedLandsAtTurnStart.value(*board.triggeredPlayerId, 0);
            }
            break;
        case Node::TriggeredPlayerAttackedYou:
            // Whether the triggered player's creatures attacked the viewer itself (not a planeswalker or battle of
            // theirs) this turn (Faramir, Prince of Ithilien).
            if (board.triggeredPlayerId && board.turnHistory && board.viewerId >= 0) {
                const auto byDefender = board.turnHistory->attackedDirectlyByPlayer.value(*board.triggeredPlayerId);
                value = byDefender.value(board.viewerId).isEmpty() ? 0 : 1;
            }
            break;
        case Node::TriggeredPlayerDamageToOpps: {
            if (board.triggeredPlayerId && board.turnHistory) {
                // The triggered player's opponents: every other live player the board lists (the player stat set is
                // the one place the board names all players, from any seat).
                QList<int> opponents;
                for (const PlayerStats &stats : board.playerStats) {
                    if (stats.id >= 0 && stats.id != *board.triggeredPlayerId) {
                        opponents.append(stats.id);
                    }
                }
                if (opponents.isEmpty() && *board.triggeredPlayerId == board.viewerId) {
                    opponents = board.opponentIds;
                }
                if (!opponents.isEmpty()) {
                    int sum = 0;
                    for (int id : opponents) {
                        sum += board.turnHistory->damageTaken.value(id, 0);
                    }
                    value = sum;
                }
            }
            break;
        }
        case Node::YourHand:
            value = board.yourHandSize;
            break;
        case Node::HandCards:
            value = countHandCards(node, board);
            break;
        case Node::LibraryCards:
            value = countLibraryCards(node, board);
            break;
        case Node::PlayersMoreLands:
            value = playersWithMoreLands(node, board);
            break;
        case Node::HistoryLifeGained:
            if (board.turnHistory) {
                value = board.turnHistory->lifeGained.value(board.viewerId, 0);
            }
            break;
        case Node::HistoryOppLifeLost:
            if (board.turnHistory) {
                int total = 0;
                for (int id : board.opponentIds) {
                    total += board.turnHistory->lifeLost.value(id, 0);
                }
                value = total;
            }
            break;
        case Node::HistoryDrew:
            if (board.turnHistory) {
                value = board.turnHistory->drawn.value(board.viewerId, 0);
            }
            break;
        case Node::HistoryOppsDrew:
            if (board.turnHistory) {
                int total = 0;
                for (int id : board.opponentIds) {
                    total += board.turnHistory->drawn.value(id, 0);
                }
                value = total;
            }
            break;
        case Node::HistoryAttackers:
            if (board.turnHistory) {
                value = board.turnHistory->attackersDeclared.value(board.viewerId, 0);
            }
            break;
        case Node::HistoryAttackersAll:
            if (board.turnHistory) {
                int total = 0;
                for (int n : board.turnHistory->attackersDeclared) {
                    total += n;
                }
                value = total;
            }
            break;
        case Node::HistoryAttackerList:
            if (board.turnHistory) {
                value = board.turnHistory->countAttackers(node.selector, board.viewerId);
            }
            break;
        case Node::HistorySurveilled:
            if (board.turnHistory) {
                value = board.turnHistory->surveilled.value(board.viewerId, 0);
            }
            break;
        case Node::AbilityYouCtrl: {
            // Each listed keyword counts once when any creature you control has it (Odric, Blood-Cursed).
            QSet<QString> missing;
            for (const QString &name : node.abilityNames) {
                missing.insert(name.toLower());
            }
            bool incomplete = false;
            for (const CardFacts &card : board.battlefield) {
                if (!card.youControl) {
                    continue;
                }
                if (!card.typesKnown || card.typesMutable) {
                    incomplete = true;
                    continue;
                }
                if (!card.types.contains(QLatin1String("Creature"))) {
                    continue;
                }
                if (!card.keywordsKnown) {
                    incomplete = true;
                    continue;
                }
                incomplete = incomplete || card.keywordsIncomplete;
                for (const QString &entry : card.keywords) {
                    missing.remove(entry.section(QLatin1Char(':'), 0, 0).trimmed().toLower());
                }
            }
            if (!incomplete || missing.isEmpty()) {
                value = static_cast<int>(node.abilityNames.size() - missing.size());
            }
            break;
        }
        case Node::HistoryScried:
            if (board.turnHistory) {
                value = board.turnHistory->scried.value(board.viewerId, 0);
            }
            break;
        case Node::HistorySearchedLibrary:
            if (board.turnHistory) {
                int total = 0;
                if (node.listName == QLatin1String("Opponent")) {
                    for (int id : board.opponentIds) {
                        total += board.turnHistory->searchedLibrary.value(id, 0);
                    }
                } else if (node.listName.isEmpty() || node.listName == QLatin1String("Player")) {
                    for (int n : board.turnHistory->searchedLibrary) {
                        total += n;
                    }
                } else {
                    total = board.turnHistory->searchedLibrary.value(board.viewerId, 0);
                }
                value = total;
            }
            break;
        case Node::PlayersAttackedYouLastTurn:
            if (board.turnHistory) {
                QList<int> ids = board.opponentIds;
                if (node.listName == QLatin1String("Players")) {
                    ids.append(board.viewerId);
                }
                int total = 0;
                for (int id : ids) {
                    total += board.turnHistory->attackedYouLastTurn(id, board.viewerId) ? 1 : 0;
                }
                value = total;
            }
            break;
        case Node::SourceAttacksThisTurn:
            if (board.sourceKey && board.turnHistory) {
                int total = 0;
                for (const TurnAttacker &attacker : board.turnHistory->attackers) {
                    if (attacker.card == *board.sourceKey) {
                        ++total;
                    }
                }
                value = board.turnHistory->attackersTruncated ? std::nullopt : std::optional<int>(total);
            }
            break;
        case Node::FinishedEndStepsThisTurn:
            if (board.turnHistory) {
                value = board.turnHistory->endStepsFinished;
            }
            break;
        case Node::SourceRegeneratedThisTurn:
            if (board.sourceKey && board.turnHistory) {
                value = board.turnHistory->regeneratedThisTurn.value(*board.sourceKey, 0);
            }
            break;
        case Node::TopOfLibraryCmc:
            if (board.yourLibrary) {
                if (board.yourLibrary->isEmpty()) {
                    value = 0;
                } else if (board.yourLibrary->first().cmcKnown) {
                    value = board.yourLibrary->first().cmc;
                }
            }
            break;
        case Node::ManaPoolAmount:
            if (board.manaPool) {
                int total = 0;
                for (int i = 0; i < board.manaPool->size(); ++i) {
                    if (node.number < 0 || node.number == i) {
                        total += board.manaPool->at(i);
                    }
                }
                value = total;
            }
            break;
        case Node::TeamworkPaid:
            if (board.teamwork) {
                value = branch(node, *board.teamwork, board);
            }
            break;
        case Node::Party:
            value = partySize(board);
            break;
        case Node::CastFromHand:
            if (board.castFromHand) {
                value = *board.castFromHand ? node.number : node.number2;
            }
            break;
        case Node::CastFromGraveyard:
            if (board.castFromGraveyard) {
                value = branch(node, *board.castFromGraveyard, board);
            }
            break;
        case Node::CastFromExile:
            if (board.castFromExile) {
                value = branch(node, *board.castFromExile, board);
            }
            break;
        case Node::CastFromLibrary:
            if (board.castFromLibrary) {
                value = branch(node, *board.castFromLibrary, board);
            }
            break;
        case Node::CastOwnMainPhase:
            if (board.castInOwnMainPhase) {
                value = branch(node, *board.castInOwnMainPhase, board);
            }
            break;
        case Node::CommanderCasts:
            value = board.commanderCasts;
            break;
        case Node::TriggeredCommanderCasts:
            value = board.triggeredCommanderCasts;
            break;
        case Node::YouCastThisGame:
            value = board.spellsCastThisGame;
            break;
        case Node::HistoryRevolt:
            if (board.turnHistory) {
                const std::optional<bool> left =
                    board.turnHistory->anyMove(QString(), QStringLiteral("table"), node.selector, board.viewerId);
                if (left) {
                    value = *left ? node.number : node.number2;
                }
            }
            break;
        case Node::HistoryLifeLost:
            if (board.turnHistory) {
                value = board.turnHistory->lifeLost.value(board.viewerId, 0);
            }
            break;
        case Node::HistoryExplored:
            if (board.turnHistory) {
                value = board.turnHistory->explored.value(board.viewerId, 0);
            }
            break;
        case Node::HistoryPlayerSum:
            if (board.turnHistory) {
                const auto &tally =
                    node.listProp == QLatin1String("CardsDiscardedThisTurn") ? board.turnHistory->discarded
                    : node.listProp == QLatin1String("LifeLostLastTurn")     ? board.turnHistory->lifeLostLastTurn
                                                                             : board.turnHistory->drawnLastTurn;
                int total = 0;
                for (auto it = tally.cbegin(); it != tally.cend(); ++it) {
                    const bool counted =
                        node.listName == QLatin1String("Players") ||
                        (node.listName == QLatin1String("PropertyYou") && it.key() == board.viewerId) ||
                        (node.listName == QLatin1String("Opponents") && board.opponentIds.contains(it.key()));
                    total += counted ? it.value() : 0;
                }
                value = total;
            }
            break;
        case Node::HistoryCounters:
            if (board.turnHistory && (board.sourceKey || !node.needsSource)) {
                value = board.turnHistory->countCounters(node.listProp, node.listName == QLatin1String("You"),
                                                         node.selector, board.viewerId, board.sourceKey);
            }
            break;
        case Node::HistoryRemovedCounters:
            if (board.turnHistory) {
                value = node.listName == QLatin1String("You")
                            ? board.turnHistory->countersRemovedOf(board.viewerId, node.listProp)
                            : board.turnHistory->countersRemovedOfAll(node.listProp);
            }
            break;
        case Node::HistoryDamageTaken:
            if (board.turnHistory) {
                auto taken = [&](int id) {
                    const int all = node.lastTurn ? board.turnHistory->damageTakenLastTurn.value(id, 0)
                                                  : board.turnHistory->damageTaken.value(id, 0);
                    const int combat = node.lastTurn ? board.turnHistory->combatDamageTakenLastTurn.value(id, 0)
                                                     : board.turnHistory->combatDamageTaken.value(id, 0);
                    return node.listProp == QLatin1String("Combat")      ? combat
                           : node.listProp == QLatin1String("NonCombat") ? all - combat
                                                                         : all;
                };
                if (node.listName == QLatin1String("You")) {
                    value = taken(board.viewerId);
                } else if (node.listName == QLatin1String("Target")) {
                    if (board.targetPlayerId) {
                        value = taken(*board.targetPlayerId);
                    }
                } else if (node.listName == QLatin1String("OppTotal")) {
                    int sum = 0;
                    for (int id : board.opponentIds) {
                        sum += taken(id);
                    }
                    value = sum;
                } else if (node.listName == QLatin1String("RegisteredOppTotal")) {
                    // Registered opponents include those who lost or conceded earlier this turn: they have no seat
                    // in opponentIds, but the history still holds the damage they were dealt.
                    int sum = 0;
                    for (auto it = board.turnHistory->damageTaken.cbegin(); it != board.turnHistory->damageTaken.cend();
                         ++it) {
                        if (it.key() != board.viewerId) {
                            sum += taken(it.key());
                        }
                    }
                    value = sum;
                } else if (node.listName == QLatin1String("MaxOpp") || node.listName == QLatin1String("MaxAny")) {
                    int best = node.listName == QLatin1String("MaxAny") ? taken(board.viewerId) : 0;
                    for (int id : board.opponentIds) {
                        best = qMax(best, taken(id));
                    }
                    value = best;
                } else {
                    // The number of players dealt damage: opponents, plus you for `Players`.
                    QList<int> ids = board.opponentIds;
                    if (node.listName == QLatin1String("Players")) {
                        ids.append(board.viewerId);
                    }
                    int total = 0;
                    for (int id : ids) {
                        total += taken(id) > 0 ? 1 : 0;
                    }
                    value = total;
                }
            }
            break;
        case Node::HistorySourceDamage:
            if (board.turnHistory && board.sourceKey) {
                const auto &tally = node.listProp == QLatin1String("DoneBy") ? board.turnHistory->damageDoneBy
                                                                             : board.turnHistory->damageReceived;
                value = tally.value(*board.sourceKey, 0);
            }
            break;
        case Node::HistoryDamageSum:
        case Node::HistoryDamageSources:
        case Node::HistoryDamageMax:
        case Node::HistoryDamageToSelf:
            if (board.turnHistory) {
                value = countDamageEvents(node, board);
            }
            break;
        case Node::HistoryNonCombatDamage:
            if (board.turnHistory) {
                value = board.turnHistory->countNonCombatDamage(node.selector, board.viewerId);
            }
            break;
        case Node::HistoryLeftGrave:
            if (board.turnHistory) {
                value =
                    board.turnHistory->countMoves(QString(), QStringLiteral("grave"), node.selector, board.viewerId);
            }
            break;
        case Node::HistoryVoid:
            if (board.turnHistory) {
                // Any move out of the battlefield, whatever the destination, of a nonland permanent.
                const std::optional<bool> left =
                    board.turnHistory->anyMove(QString(), QStringLiteral("table"), node.selector, board.viewerId);
                if (left && *left) {
                    value = node.number;
                } else if (left && board.turnHistory->noWarpCast()) {
                    value = node.number2;
                }
            }
            break;
        case Node::HistoryMorbid:
            if (board.turnHistory) {
                const std::optional<bool> died = board.turnHistory->anyMove(
                    QStringLiteral("grave"), QStringLiteral("table"), node.selector, board.viewerId);
                if (died) {
                    value = *died ? node.number : node.number2;
                }
            }
            break;
        case Node::HistoryCrime:
            if (board.turnHistory) {
                value = board.turnHistory->crimes.value(board.viewerId, 0) > 0 ? node.number : node.number2;
            }
            break;
        case Node::HistoryEntered:
            if (board.turnHistory) {
                const int targeted = board.targetPlayerId.value_or(-1);
                value = node.lastTurn ? board.turnHistory->countMovesLastTurn(node.toZone, node.fromZone, node.selector,
                                                                              board.viewerId, targeted)
                                      : board.turnHistory->countMoves(node.toZone, node.fromZone, node.selector,
                                                                      board.viewerId, targeted);
            }
            break;
        case Node::HistoryCast:
            if (board.turnHistory) {
                if (node.sinceLastTurn) {
                    value = board.turnHistory->countCastsSinceLastTurn(node.spellFilter, board.viewerId);
                    break;
                }
                const QStringList types = node.cardTypes ? cardTypeWords() : QStringList{};
                std::optional<int> casterId;
                if (node.castByTriggeredPlayer) {
                    casterId = board.triggeredPlayerId;
                } else if (node.castByTriggeredActivator) {
                    if (board.triggeredActivator) {
                        casterId = board.triggeredActivator->id;
                    }
                } else {
                    value = board.turnHistory->countCasts(node.spellFilter, board.viewerId, board.sourceIdentity, types,
                                                          node.castGreatestManaValue);
                    break;
                }
                if (casterId) {
                    TurnHistory theirs;
                    theirs.castsTruncated = board.turnHistory->castsTruncated;
                    for (const TurnCast &cast : board.turnHistory->casts) {
                        if (cast.casterId == *casterId) {
                            theirs.casts.append(cast);
                        }
                    }
                    value = theirs.countCasts(node.spellFilter, board.viewerId, board.sourceIdentity, types,
                                              node.castGreatestManaValue);
                }
            }
            break;
        case Node::HistorySacrificed:
            if (board.turnHistory) {
                value =
                    board.turnHistory->countSacrifices(node.selector, board.viewerId, node.sacScope, board.sourceKey);
            }
            break;
        case Node::HistorySacrificedTypes:
            if (board.turnHistory) {
                value = board.turnHistory->countSacrificedTypes(board.viewerId);
            }
            break;
        case Node::Ref:
            value = evaluateNode(*node.ref, board);
            break;
        case Node::TargetPower:
            value = board.targetPower;
            break;
        case Node::ParentTargetPower:
            value = board.parentTargetPower;
            break;
        case Node::SourcePower:
            value = board.sourcePower;
            break;
        case Node::SourceToughness:
            value = board.sourceToughness;
            break;
        case Node::YourLife:
            value = board.yourLife;
            break;
        case Node::YourSpeed:
            value = board.yourSpeed;
            break;
        case Node::MaxSameStoredRolls:
            if (board.sourceStoredRolls) {
                QMap<int, int> tally;
                int best = 0;
                for (const int one : *board.sourceStoredRolls) {
                    best = qMax(best, ++tally[one]);
                }
                value = best;
            }
            break;
        case Node::DistinctUnlockedDoors:
            if (board.distinctUnlockedDoors) {
                value = *board.distinctUnlockedDoors;
            }
            break;
        case Node::UnlockedDoors: {
            // Unlocked doors among the Rooms you control; one card whose doors the server did not record makes
            // the count unknown.
            int doors = 0;
            bool known = true;
            for (const CardFacts &card : board.battlefield) {
                if (!card.youControl) {
                    continue;
                }
                if (!card.unlockedDoorsKnown) {
                    known = false;
                    continue;
                }
                doors += card.unlockedDoors;
            }
            if (known) {
                value = doors;
            }
            break;
        }
        case Node::StartingLife:
            value = board.startingLife;
            break;
        case Node::YourTurns:
            value = board.yourTurns;
            break;
        case Node::StartingPlayer:
            if (board.startingPlayer) {
                value = branch(node, *board.startingPlayer, board);
            }
            break;
        case Node::Night:
            if (board.isNight) {
                value = branch(node, *board.isNight, board);
            }
            break;
        case Node::InOwnMainPhase:
            if (board.inOwnMainPhase) {
                value = branch(node, *board.inOwnMainPhase, board);
            }
            break;
        case Node::XColorPaid:
            if (board.xColorPaid && node.number < board.xColorPaid->size()) {
                value = board.xColorPaid->at(node.number);
            }
            break;
        case Node::XPaid:
            value = board.xPaid;
            break;
        case Node::Convoked:
            value = board.convoked;
            break;
        case Node::CostCountersRemoved:
            value = board.costCountersRemoved;
            break;
        case Node::ChosenNumber:
            value = board.chosenNumber;
            break;
        case Node::TimesKicked:
            value = board.timesKicked;
            break;
        case Node::TimesCostRepeated:
            value = board.timesCostRepeated;
            break;
        case Node::AnnouncedNumber:
            if (node.number >= 0 && node.number < board.announcedCounts.size()) {
                value = board.announcedCounts.at(node.number);
            }
            break;
        case Node::TimesMutated:
            value = board.timesMutated;
            break;
        case Node::ManaSpentColors:
        case Node::ManaSpentTotal:
            if (board.manaSpent) {
                int n = 0;
                for (int i = 0; i < board.manaSpent->size(); ++i) {
                    const int spent = board.manaSpent->at(i);
                    // Converge counts the colours (W U B R G, the first five), the total counts every mana.
                    n += node.kind == Node::ManaSpentTotal ? spent : (i < 5 && spent > 0 ? 1 : 0);
                }
                value = n;
            }
            break;
        case Node::ManaSpentFrom:
            // A range that does not settle the count (floating mana of mixed origin) stays unknown.
            if (board.spentFrom && board.spentFrom->known && node.number >= 0 && node.number < ManaOrigin::FactCount &&
                board.spentFrom->low[node.number] == board.spentFrom->high[node.number]) {
                value = board.spentFrom->low[node.number];
            }
            break;
        case Node::TriggeredSpellManaSpent:
            if (board.triggeredSpellManaSpent) {
                value = *board.triggeredSpellManaSpent;
            }
            break;
        case Node::TriggeredSpellManaColors:
            if (board.triggeredSpellManaColors) {
                value = *board.triggeredSpellManaColors;
            }
            break;
        case Node::UnrecordedCount:
            break; // nothing records the number, so it is never guessed: the amount stays manual
        case Node::TriggeredSpellKicked:
            if (board.triggeredSpellKicked) {
                value = *board.triggeredSpellKicked;
            }
            break;
        case Node::TriggeredSpellBargained:
            if (board.triggeredSpellBargained) {
                value = *board.triggeredSpellBargained;
            }
            break;
        case Node::TriggeredSpellReplicated:
            if (board.triggeredSpellReplicated) {
                value = *board.triggeredSpellReplicated;
            }
            break;
        case Node::Kicked:
            if (board.timesKicked) {
                value = branch(node, *board.timesKicked > 0, board);
            }
            break;
        case Node::AltCostPaid:
            if (board.altCostPaid) {
                value = branch(node, *board.altCostPaid, board);
            }
            break;
        case Node::Madness:
            if (board.madnessCast) {
                value = branch(node, *board.madnessCast, board);
            }
            break;
        case Node::EachSpentToCast:
            if (board.manaSpent && node.number < board.manaSpent->size()) {
                value = board.manaSpent->at(node.number);
            }
            break;
        case Node::OptionalCostPaid:
            if (board.optionalCostPaid) {
                value = branch(node, *board.optionalCostPaid, board);
            }
            break;
        case Node::Bargained:
            if (board.bargained) {
                value = branch(node, *board.bargained, board);
            }
            break;
        case Node::Foretold:
            if (board.foretold) {
                value = branch(node, *board.foretold, board);
            }
            break;
        case Node::MaxSpeed:
            if (board.yourSpeed) {
                value = branch(node, *board.yourSpeed >= 4, board);
            }
            break;
        case Node::IsPrime: {
            std::optional<int> n = node.number;
            if (node.ref) {
                n = evaluateNode(*node.ref, board);
            }
            if (n) {
                bool prime = *n >= 2;
                for (int d = 2; prime && d * d <= *n; ++d) {
                    prime = *n % d != 0;
                }
                value = branch(node, prime, board);
            }
            break;
        }
        case Node::PromisedGift:
            if (board.giftPromised) {
                value = branch(node, *board.giftPromised, board);
            }
            break;
        case Node::Adamant:
            // At least `cmpN` (three, CR 207.2c, unless `Adamant_N` says otherwise) mana of the asked colour was spent;
            // `Any` asks that some one colour was. Colourless (index 5 of `WUBRGC`) is not a colour (CR 105.1), so only
            // the first five counts are read.
            if (board.manaSpent) {
                if (node.number < 0) {
                    bool any = false;
                    for (qsizetype i = 0; i < qMin<qsizetype>(5, board.manaSpent->size()); ++i) {
                        any = any || board.manaSpent->at(i) >= node.cmpN;
                    }
                    value = branch(node, any, board);
                } else if (node.number < board.manaSpent->size()) {
                    value = branch(node, board.manaSpent->at(node.number) >= node.cmpN, board);
                }
            }
            break;
        case Node::TriggerRememberedCmc:
            value = board.triggerRememberedCmc;
            break;
        case Node::TriggerLifeAmount:
            value = board.triggerLifeAmount;
            break;
        case Node::TriggerDamageAmount:
            value = board.triggerDamageAmount;
            break;
        case Node::TriggerAmount:
            value = board.triggerAmount;
            break;
        case Node::ResolvedThisTurn:
            value = board.resolvedThisTurn;
            break;
        case Node::TriggerStormCount:
            value = board.triggerStormCount;
            break;
        case Node::TriggerRollResult:
        case Node::TriggerScryNum:
            value = board.triggerAmount; // the event's own number; the trigger scope says which event carries it
            break;
        case Node::TriggerScryBottom:
            value = board.triggerScryBottom;
            break;
        case Node::TriggerRollHighest:
            value = board.triggerRollHighest;
            break;
        case Node::TriggerAttackerCount:
            value = board.triggerAttackerCount;
            break;
        case Node::TriggerOpponentsAttackedCount:
            value = board.triggerOpponentsAttackedCount;
            break;
        case Node::TriggerVotedDiffCount:
            value = board.triggerVotedDiffCount;
            break;
        case Node::TriggerTargetPlayersCount:
            value = board.triggerTargetPlayersCount;
            break;
        case Node::Compare: {
            const std::optional<int> tested = evaluateNode(*node.ref, board);
            const std::optional<int> against =
                node.cmpRef ? evaluateNode(*node.cmpRef, board) : std::optional<int>(node.cmpN);
            if (!tested || !against) {
                break;
            }
            value = branch(node, passes(node.cmpOp, *tested, *against), board);
            break;
        }
        case Node::Random: {
            // Count$Random.A.B: the range is rolled once when the amount is read; no RNG (or a backwards range)
            // stays manual.
            const std::optional<int> low = branch(node, true, board);
            const std::optional<int> high = branch(node, false, board);
            if (low && high && board.randomBetween && *low >= 0 && *low <= *high) {
                value = board.randomBetween(*low, *high);
            }
            break;
        }
        case Node::PlayersStatTest: {
            const std::optional<int> against = node.ref ? evaluateNode(*node.ref, board) : node.cmpN;
            if (against) {
                value = playersPassing(node, board, *against);
            }
            break;
        }
        case Node::PlayersControl:
            value = opponentsControlling(node, board);
            break;
        case Node::OppPoison:
            value = opponentPoison(board);
            break;
    }
    for (const Node::Op &op : node.ops) {
        if (!value) {
            return std::nullopt;
        }
        value = applyOp(op, *value, board);
    }
    return value;
}

NodePtr parseNode(const QString &text, const QMap<QString, QString> &svars, int depth, QStringList &reasons);

/// An integer, or the name of an SVar holding an expression.
bool parseOperand(const QString &arg,
                  const QMap<QString, QString> &svars,
                  int depth,
                  QStringList &reasons,
                  Node::Op &op)
{
    bool ok = false;
    const int n = arg.trimmed().toInt(&ok);
    if (ok) {
        op.n = n;
        return true;
    }
    const QString name = arg.trimmed();
    if (!svars.contains(name) && name.contains(QLatin1Char('$'))) {
        // Forge reads an operand that is no SVar name as an expression itself: `Minus.Remembered$Amount`.
        op.operand = parseNode(name, svars, depth + 1, reasons);
        return op.operand != nullptr;
    }
    if (!svars.contains(name)) {
        reasons.append(QStringLiteral("svar-missing:") + name);
        return false;
    }
    op.operand = parseNode(svars.value(name), svars, depth + 1, reasons);
    return op.operand != nullptr;
}

bool parseSuffix(const QString &suffix,
                 const QMap<QString, QString> &svars,
                 int depth,
                 QStringList &reasons,
                 Node::Op &op)
{
    const int dot = suffix.indexOf(QLatin1Char('.'));
    const QString name = (dot < 0 ? suffix : suffix.left(dot)).trimmed();
    const QString arg = dot < 0 ? QString() : suffix.mid(dot + 1);
    struct Entry
    {
        const char *name;
        OpKind kind;
        bool takesArg;
    };
    static const Entry table[] = {
        {"Plus", OpKind::Plus, true},
        {"Minus", OpKind::Minus, true},
        {"Times", OpKind::Times, true},
        {"NMinus", OpKind::NMinus, true},
        {"LimitMax", OpKind::LimitMax, true},
        {"LimitMin", OpKind::LimitMin, true},
        {"Twice", OpKind::Twice, false},
        {"Thrice", OpKind::Thrice, false},
        {"HalfUp", OpKind::HalfUp, false},
        {"HalfDown", OpKind::HalfDown, false},
        {"ThirdUp", OpKind::ThirdUp, false},
        {"ThirdDown", OpKind::ThirdDown, false},
        {"DivideEvenlyDown", OpKind::DivideDown, true},
        {"DivideEvenlyUp", OpKind::DivideUp, true},
        {"Mod", OpKind::Mod, true},
        {"Pow", OpKind::Pow, true},
        {"Abs", OpKind::Abs, false},
    };
    for (const Entry &entry : table) {
        if (name == QLatin1String(entry.name)) {
            op.kind = entry.kind;
            if (entry.takesArg != (dot >= 0)) {
                break; // `Plus` with no operand, `Twice.3`
            }
            return !entry.takesArg || parseOperand(arg, svars, depth, reasons, op);
        }
    }
    reasons.append(QStringLiteral("count-math:") + name);
    return false;
}

/// A selector over cards in zones, checked for what the server can count.
/// A hand or library selector the caster's own cards answer alone: every comma-separated alternative names YouOwn or
/// YouCtrl among its properties. The server lists only the caster's own hand and library, so a selector that could
/// match another player's cards (no owner, an opponent, a targeted or remembered player) would count 0 for them.
bool selectorLimitedToCaster(const QString &arg)
{
    const QString selector = arg.section(QLatin1Char('$'), 0, 0).section(QLatin1Char('/'), 0, 0);
    static const QRegularExpression props{QStringLiteral("[.+]")};
    for (const QString &alternative : selector.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QStringList parts = alternative.split(props, Qt::SkipEmptyParts);
        if (!parts.contains(QLatin1String("YouOwn")) && !parts.contains(QLatin1String("YouCtrl"))) {
            return false;
        }
    }
    return !selector.isEmpty();
}

/// A selector the controller's own sideboard answers: every alternative narrows its cards only by name (`named...`)
/// or `YouOwn`.
bool selectorNamesOwnSideboard(const QString &arg)
{
    const QString selector = arg.section(QLatin1Char('$'), 0, 0).section(QLatin1Char('/'), 0, 0);
    static const QRegularExpression props{QStringLiteral("[.+]")};
    for (const QString &alternative : selector.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QStringList parts = alternative.split(props, Qt::SkipEmptyParts).mid(1);
        if (parts.isEmpty()) {
            return false;
        }
        for (const QString &part : parts) {
            if (part != QLatin1String("YouOwn") && !part.startsWith(QLatin1String("named"))) {
                return false;
            }
        }
    }
    return !selector.isEmpty();
}

/// A selector that matches only commanders the viewer owns (`Card.IsCommander+YouOwn`), so a board listing those
/// commanders from every zone answers it without a card-by-card hand or library.
bool selectorOnlyOwnedCommanders(const QString &arg)
{
    const QString selector = arg.section(QLatin1Char('$'), 0, 0).section(QLatin1Char('/'), 0, 0);
    static const QRegularExpression props{QStringLiteral("[.+]")};
    for (const QString &alternative : selector.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
        const QStringList parts = alternative.split(props, Qt::SkipEmptyParts);
        if (!parts.contains(QLatin1String("IsCommander")) || !parts.contains(QLatin1String("YouOwn"))) {
            return false;
        }
    }
    return !selector.isEmpty();
}

/// Whether every alternative of @p arg needs combat facts (the combat-reference properties ValidSelector reads
/// from a board's combat relations). No card in a hand or a library is in combat, so a ValidAll count can leave
/// those zones out instead of refusing. An alternative that needs no combat fact - or that negates one, since
/// `!attacking` matches every non-attacking card, hand and library included - keeps the ordinary caster guard.
bool selectorNeedsCombatFacts(const QString &arg)
{
    static const QSet<QString> words = {QStringLiteral("attacking"),
                                        QStringLiteral("attackedThisCombat"),
                                        QStringLiteral("blockedThisCombat"),
                                        QStringLiteral("blocking"),
                                        QStringLiteral("unblocked"),
                                        QStringLiteral("blocked"),
                                        QStringLiteral("attackingYou"),
                                        QStringLiteral("attackingYouOrYourPW"),
                                        QStringLiteral("attackingYouOrYourPWLKI"),
                                        QStringLiteral("blockingSource"),
                                        QStringLiteral("blockedBySource"),
                                        QStringLiteral("blockedBySourceLKI"),
                                        QStringLiteral("blockingTriggeredAttacker"),
                                        QStringLiteral("blockingRemembered"),
                                        QStringLiteral("blockedRemembered"),
                                        QStringLiteral("blockedByRemembered"),
                                        QStringLiteral("isBlockedByRemembered"),
                                        QStringLiteral("blockingSelf"),
                                        QStringLiteral("blockingCreatureYouCtrl"),
                                        QStringLiteral("blockingEnchanted"),
                                        QStringLiteral("blockingEquipped"),
                                        QStringLiteral("IsGoaded"),
                                        QStringLiteral("enlisted"),
                                        QStringLiteral("enlistedThisCombat"),
                                        QStringLiteral("attackersBandedWith"),
                                        QStringLiteral("attackingAlone"),
                                        QStringLiteral("blockingAlone"),
                                        QStringLiteral("hadToAttackThisCombat"),
                                        QStringLiteral("TriggeredAttackers"),
                                        QStringLiteral("NotDefinedTriggeredAttackers"),
                                        QStringLiteral("attackingSame"),
                                        QStringLiteral("blockedBySourceThisTurn"),
                                        QStringLiteral("blockedByThisTurn"),
                                        QStringLiteral("gotBlockedThisTurn"),
                                        QStringLiteral("attackedYouThisTurn"),
                                        QStringLiteral("attackedBattleThisTurn"),
                                        QStringLiteral("attackingBattle")};
    const QString selector = arg.section(QLatin1Char('$'), 0, 0).section(QLatin1Char('/'), 0, 0);
    static const QRegularExpression separators(QStringLiteral("[,.+]"));
    const QStringList alternatives = selector.split(QLatin1Char(','), Qt::SkipEmptyParts);
    if (alternatives.isEmpty()) {
        return false;
    }
    for (const QString &alternative : alternatives) {
        // A negated property matches cards off the battlefield too (`!attacking`): never drop hand or library.
        if (alternative.contains(QLatin1Char('!'))) {
            return false;
        }
        bool needs = alternative.contains(QLatin1String("attacking ")); // the glued player spec
        for (const QString &word : alternative.split(separators, Qt::SkipEmptyParts)) {
            needs = needs || words.contains(word);
        }
        if (!needs) {
            return false;
        }
    }
    return true;
}

bool parseCountSelector(const QString &arg,
                        bool offBattlefield,
                        Node &node,
                        QStringList &reasons,
                        const QMap<QString, QString> *svars = nullptr,
                        int depth = 0)
{
    if (arg.contains(QLatin1Char('$'))) {
        reasons.append(QStringLiteral("valid:") + arg.mid(arg.indexOf(QLatin1Char('$'))));
        return false;
    }
    bool ok = true;
    for (const QString &alternative : arg.split(QLatin1Char(','))) {
        const QString part = alternative.trimmed();
        const int dot = part.indexOf(QLatin1Char('.'));
        QStringList words = {dot < 0 ? part : part.left(dot)};
        if (dot >= 0) {
            words.append(part.mid(dot + 1).split(QLatin1Char('+')));
        }
        for (const QString &word : words) {
            // A graveyard or hand card has no tapped state. (`Permanent` off the battlefield means a card with a
            // permanent type; see CardFacts::offBattlefield.)
            const bool offOnly = word == QLatin1String("tapped") || word == QLatin1String("untapped");
            if (offBattlefield && offOnly) {
                reasons.append(QStringLiteral("valid:") + word);
                ok = false;
            }
        }
    }
    // `Player.IsRemembered` names a player, not a card.
    node.readsRemembered =
        QString(arg).remove(QStringLiteral("Player.IsRemembered")).contains(QLatin1String("IsRemembered"));
    node.readsZone = arg.contains(QLatin1String("inZone"));
    // Count$Valid reads a board the server fills the combat references of and refuses an Unknown answer.
    node.selector =
        svars ? ValidSelector::parseWithSVars(arg, svars, true) : ValidSelector::parse(arg, false, false, true);
    if (svars && node.selector.usesX() && !node.selector.xVar.isEmpty() && svars->contains(node.selector.xVar)) {
        // The stat test names an SVar (`powerLEY` names Y): keep the count that fills it, and bind it when this
        // node is evaluated. Binding here would freeze a value the board decides. A built-in count value
        // (`ChosenNumber`, `CardPower`, ...) is no SVar entry: the caller binds it (CardFacts::xValue), as before.
        node.selectorX = parseNode(svars->value(node.selector.xVar), *svars, depth + 1, reasons);
        if (!node.selectorX) {
            ok = false;
        }
    }
    for (const QString &part : node.selector.unsupported) {
        reasons.append(QStringLiteral("valid:") + part);
        ok = false;
    }
    return ok;
}

/// The card list a `<Defined>$<prop>` head reads, as the name evaluateNode knows, or empty for a word that names no
/// card list. Defined forms are read by DefinedSpec; a few legacy spellings keep their old names.
QString countListName(const QString &word)
{
    static const QMap<QString, QString> legacy = {
        {QStringLiteral("Exiled"), QStringLiteral("Exiled")},
        {QStringLiteral("Discarded"), QStringLiteral("Discarded")},
        {QStringLiteral("Tapped"), QStringLiteral("Tapped")},
        {QStringLiteral("Revealed"), QStringLiteral("Revealed")},
        {QStringLiteral("RevealedCards"), QStringLiteral("Revealed")},
        {QStringLiteral("ParentTargeted"), QStringLiteral("ParentTargeted")},
        // The targeted spell (a target that was on the stack), apart from `Targeted` (a target that was a permanent).
        {QStringLiteral("SpellTargeted"), QStringLiteral("SpellTargeted")},
        // The targets of the spell the chain targeted (Bane's Contingency: does it target a commander you control).
        {QStringLiteral("TargetedByTarget"), QStringLiteral("TargetedByTarget")},
        {QStringLiteral("TriggerRemembered"), QStringLiteral("TriggerRemembered")},
        // The exploited creature is the event's subject card, read like `TriggeredCard$` (Henry Wu).
        {QStringLiteral("TriggeredExploited"), QStringLiteral("TriggeredCard")},
        // The devoured creature is the event's subject card too (Kresh the Bloodbraided: its power as it was).
        {QStringLiteral("TriggeredDevoured"), QStringLiteral("TriggeredCard")}};
    const QString base = word.section(QLatin1Char('.'), 0, 0);
    if (legacy.contains(base)) {
        return legacy.value(base);
    }
    if (base == QLatin1String("TriggerObjectsSpellAbilityTargets")) {
        // Forge's count spelling of the Defined form `TriggeredSpellAbilityTargets`: the triggering spell's targets.
        return QStringLiteral("TriggeredSpellAbilityTargets");
    }
    const DefinedSpec spec = DefinedSpec::parse(word);
    switch (spec.kind) {
        case DefinedSpec::Remembered:
            return QStringLiteral("Remembered");
        case DefinedSpec::Targeted:
            return spec.parent ? QStringLiteral("ParentTargeted") : QStringLiteral("Targeted");
        case DefinedSpec::Sacrificed:
            return QStringLiteral("Sacrificed");
        case DefinedSpec::ChosenCard:
            return QStringLiteral("ChosenCard");
        case DefinedSpec::Imprinted:
            return QStringLiteral("Imprinted");
        case DefinedSpec::ExiledWith:
            return QStringLiteral("ExiledWith");
        case DefinedSpec::DiscardedCards:
            return QStringLiteral("Discarded");
        case DefinedSpec::OriginalHost:
            // R6a: the card a granted ability was printed on (`OriginalHost$CardCounters.ALL`).
            return QStringLiteral("OriginalHost");
        default:
            return {};
    }
}

/// One card property of a Defined list (`Remembered$CardPower`, `Discarded$CardMulticolor.4.2`), shared by every
/// list head. Fills @p node, or appends the `count:<list>$<prop>` reason when it can't be read.
bool parseCardProp(const QString &prop,
                   Node &node,
                   QStringList &reasons,
                   const QMap<QString, QString> *svars = nullptr,
                   int depth = 0)
{
    static const QStringList known = {"Amount",
                                      "CardPower",
                                      "CardToughness",
                                      "CardManaCost",
                                      "CardManaCostLKI",
                                      "CardNumColors",
                                      "CardSumPT",
                                      "CardTypes",
                                      "GreatestCardPower",
                                      "GreatestCardToughness",
                                      "GreatestCardManaCost",
                                      "LeastCardPower",
                                      "DifferentCardNames",
                                      "DifferentCardManaCost",
                                      "AllTypes",
                                      "SharesCardTypes",
                                      "Colors",
                                      "CastTotalManaSpent",
                                      "TotalDamageReceivedThisTurn"};
    // Only the Targeted list reads a card's damage record (Server board.targetedDamageReceivedThisTurn); any other list
    // has no branch for it and would answer a toughness sum (#1909).
    if (prop == QLatin1String("TotalDamageReceivedThisTurn") && node.listName != QLatin1String("Targeted")) {
        reasons.append(QStringLiteral("count:%1$TotalDamageReceivedThisTurn").arg(node.listName));
        return false;
    }
    if (known.contains(prop)) {
        node.listProp = prop == QLatin1String("CardManaCostLKI") ? QStringLiteral("CardManaCost") : prop;
        return true;
    }
    if (prop.startsWith(QLatin1String("CardCounters.")) && prop.size() > 13) {
        node.listProp = prop.left(13) + prop.mid(13).toUpper(); // EXPR-AMOUNTS-4 `Targeted$CardCounters.ALL`
        return true;
    }
    if (prop.startsWith(QLatin1String("TotalValue ")) && prop.size() > 11) {
        // `ChosenCard$TotalValue Toxic`: the summed values of one keyword over the list's cards.
        node.listProp = QStringLiteral("KeywordValue");
        node.keywordName = prop.mid(11).trimmed();
        return true;
    }
    if (prop == QLatin1String("ChromaSource") || prop.startsWith(QLatin1String("ChromaSource."))) {
        // The coloured symbols of each card's mana cost, of the named colour or every colour.
        static const QMap<QString, QString> letters = {{QStringLiteral("White"), QStringLiteral("W")},
                                                       {QStringLiteral("Blue"), QStringLiteral("U")},
                                                       {QStringLiteral("Black"), QStringLiteral("B")},
                                                       {QStringLiteral("Red"), QStringLiteral("R")},
                                                       {QStringLiteral("Green"), QStringLiteral("G")}};
        const QString color = prop.section(QLatin1Char('.'), 1, 1).trimmed();
        if (color.isEmpty()) {
            node.devotionColors = QStringLiteral("WUBRG");
        } else if (letters.contains(color)) {
            node.devotionColors = letters.value(color);
        } else {
            reasons.append(QStringLiteral("count:%1$ChromaSource").arg(node.listName));
            return false;
        }
        node.listProp = QStringLiteral("ChromaSource");
        return true;
    }
    if (prop == QLatin1String("CardMulticolor") || prop.startsWith(QLatin1String("CardMulticolor."))) {
        // `Discarded$CardMulticolor.4.2`: A for a multicoloured card, B for one with fewer colours (default 1.0).
        const QStringList results = prop.section(QLatin1Char('.'), 1).split(QLatin1Char('.'));
        bool ok = true;
        if (!results.value(0).isEmpty()) {
            node.multicolorTrue = results.value(0).toInt(&ok);
        }
        if (ok && results.size() > 1 && !results.value(1).isEmpty()) {
            node.multicolorFalse = results.value(1).toInt(&ok);
        }
        if (!ok || results.size() > 2) {
            reasons.append(QStringLiteral("count:%1$CardMulticolor").arg(node.listName));
            return false;
        }
        node.listProp = QStringLiteral("CardMulticolor");
        return true;
    }
    if (prop.startsWith(QLatin1String("Valid "))) {
        // `Remembered$Valid <selector>$CardPower`: the selector narrows the list and the part after it is the
        // property summed over the matching cards (the same trailing property a Count$Valid form carries).
        QString selector = prop.mid(6).trimmed();
        QString trailing;
        if (const qsizetype dollar = selector.lastIndexOf(QLatin1Char('$')); dollar >= 0) {
            trailing = selector.mid(dollar + 1).trimmed();
            selector = selector.left(dollar).trimmed();
        }
        node.listProp = QStringLiteral("Valid");
        if (node.listName == QLatin1String("Remembered")) {
            // `SharesColorWithOther Remembered` compares the card with the rest of the list, which a selector can't
            // see: it is read here, after the rest of the selector.
            static const QRegularExpression otherColor(QStringLiteral("[.+]SharesColorWithOther Remembered"));
            if (selector.contains(otherColor)) {
                selector.remove(otherColor);
                node.sharesColorWithOther = true;
            }
        }
        if (node.listName == QLatin1String("Remembered") || node.listName == QLatin1String("Imprinted")) {
            // `sharesControllerWith <the other list>` compares the card's holder with the other list's cards, which a
            // selector can't see: it is read here, after the rest of the selector.
            static const QRegularExpression sharesController(
                QStringLiteral("\\.sharesControllerWith (Imprinted|Remembered)$"));
            const QRegularExpressionMatch m = sharesController.match(selector);
            if (m.hasMatch()) {
                const QString other = m.captured(1);
                if (other == node.listName) {
                    reasons.append(QStringLiteral("count:%1$Valid").arg(node.listName));
                    return false;
                }
                selector.truncate(m.capturedStart());
                node.sharesControllerList = other;
            }
        }
        QStringList sub;
        if (!parseCountSelector(selector, false, node, sub, svars, depth)) {
            reasons.append(sub);
            return false;
        }
        if (!trailing.isEmpty() && !node.sharesControllerList.isEmpty()) {
            reasons.append(QStringLiteral("count:%1$Valid").arg(node.listName));
            return false;
        }
        if (!trailing.isEmpty()) {
            // The trailing property replaces `Valid` as what is summed, so the selector narrows the list as a filter
            // (it would otherwise be ignored: `Valid Card.YouCtrl$CardToughness` counts only your cards).
            if (node.hasListFilter) {
                reasons.append(QStringLiteral("count:%1$Valid").arg(node.listName));
                return false;
            }
            node.listFilter = node.selector;
            node.hasListFilter = true;
            if (!parseCardProp(trailing, node, reasons, svars, depth)) {
                return false;
            }
        }
        return true;
    }
    reasons.append(QStringLiteral("count:%1$%2").arg(node.listName, prop.section(QLatin1Char('.'), 0, 0)));
    return false;
}

/// `Remembered$CardPower`, `ChosenCard$Amount`: a list head (resolved through DefinedSpec, filter included) and one
/// property of its cards. False when the property can't be read.
bool parseListPropHead(const QString &head,
                       Node &node,
                       QStringList &reasons,
                       const QMap<QString, QString> *svars = nullptr,
                       int depth = 0)
{
    const QString word = head.section(QLatin1Char('$'), 0, 0);
    const QString prop = head.section(QLatin1Char('$'), 1).trimmed();
    node.kind = Node::ListProp;
    node.listName = countListName(word);
    if (word.contains(QLatin1Char('.'))) {
        // The Defined form's filter (`Remembered.Creature`): only the matching cards count.
        const DefinedSpec spec = DefinedSpec::parse(word);
        const QString filterText = word.section(QLatin1Char('.'), 1).trimmed();
        node.listFilter = (spec.kind == DefinedSpec::Remembered || spec.kind == DefinedSpec::Targeted)
                              ? spec.selector
                              : ValidSelector::parse(filterText);
        for (const QString &part : node.listFilter.unsupported) {
            reasons.append(QStringLiteral("valid:") + part);
        }
        if (!node.listFilter.unsupported.isEmpty()) {
            return false;
        }
        node.hasListFilter = true;
    }
    if (prop.isEmpty()) {
        reasons.append(QStringLiteral("count:") + node.listName);
        return false;
    }
    return parseCardProp(prop, node, reasons, svars, depth);
}

/// One result of a two-way count: an integer, or the name of an SVar holding an expression. False (with a reason
/// added) when it is neither or the SVar can't be read.
bool parseResult(const QString &text,
                 const QMap<QString, QString> &svars,
                 int depth,
                 QStringList &reasons,
                 int &value,
                 std::shared_ptr<const Node> &ref)
{
    Node::Op op;
    if (!parseOperand(text, svars, depth, reasons, op)) {
        return false;
    }
    value = op.n;
    ref = op.operand;
    return true;
}

/// The `<if so>.<if not>` pair of a two-way count; @p keyword names it in the reason for a wrong arity.
bool parseResults(const QStringList &amounts,
                  const char *keyword,
                  const QMap<QString, QString> &svars,
                  int depth,
                  QStringList &reasons,
                  Node &node)
{
    if (amounts.size() != 2) {
        reasons.append(QStringLiteral("count:") + QLatin1String(keyword));
        return false;
    }
    return parseResult(amounts[0], svars, depth, reasons, node.thenValue, node.thenRef) &&
           parseResult(amounts[1], svars, depth, reasons, node.elseValue, node.elseRef);
}

/// EXPR-AMOUNTS-3: Forge's board-state conditionals `Count$Threshold.A.B`, `Metalcraft`, `Delirium`, `Hellbent` and
/// `Landfall`: A when the state holds, else B. Each is a Compare over a count the server already makes.
/// Returns false when @p keyword is none of them; true with @p node filled (or with reasons set and Compare unset).
bool parseStateCondition(const QString &keyword,
                         const QMap<QString, QString> &svars,
                         int depth,
                         QStringList &reasons,
                         Node &node)
{
    struct State
    {
        const char *name;
        const char *count; ///< the count that is tested
        const char *op;
        int n;
    };
    static const State states[] = {
        {"Threshold", "Count$ValidGraveyard Card.YouOwn", "GE", 7},
        {"Metalcraft", "Count$Valid Artifact.YouCtrl", "GE", 3},
        {"Delirium", "Count$ValidGraveyard Card.YouOwn$CardTypes", "GE", 4},
        {"Hellbent", "Count$ValidHand Card.YouOwn", "EQ", 0},
        {"Landfall", "Count$ThisTurnEntered_Battlefield_Land.YouCtrl", "GE", 1},
        // "You descended": a permanent card (never a token, an instant or a sorcery) went to your graveyard from
        // anywhere. The owner's graveyard, so the cards are the ones you own whoever controlled them.
        {"Descended",
         "Count$ThisTurnEntered_Graveyard_Artifact.nonToken+YouOwn,Creature.nonToken+YouOwn,"
         "Enchantment.nonToken+YouOwn,Land.nonToken+YouOwn,Planeswalker.nonToken+YouOwn,Battle.nonToken+YouOwn",
         "GE", 1},
        {"FatefulHour", "Count$YourLifeTotal", "LE", 5},
    };
    for (const State &state : states) {
        const QString prefix = QLatin1String(state.name) + QLatin1Char('.');
        if (!keyword.startsWith(prefix)) {
            continue;
        }
        const QStringList amounts = keyword.mid(prefix.size()).split(QLatin1Char('.'));
        bool okA = false;
        bool okB = false;
        const int a = amounts.size() == 2 ? amounts[0].toInt(&okA) : 0;
        const int b = amounts.size() == 2 ? amounts[1].toInt(&okB) : 0;
        if (!okA || !okB) {
            reasons.append(QStringLiteral("count:") + QLatin1String(state.name));
            return true;
        }
        node.ref = parseNode(QLatin1String(state.count), svars, depth + 1, reasons);
        if (!node.ref) {
            return true;
        }
        node.kind = Node::Compare;
        node.cmpOp = QLatin1String(state.op);
        node.cmpN = state.n;
        node.thenValue = a;
        node.elseValue = b;
        return true;
    }
    return false;
}

/// The players a `PlayerCount<set>$` set names, canonicalized; empty when this branch does not know the set.
QString playerCountSetName(const QString &setText)
{
    static const QMap<QString, QString> sets = {
        {QStringLiteral("Players"), QStringLiteral("Players")},
        {QStringLiteral("Opponents"), QStringLiteral("Opponents")},
        {QStringLiteral("Other"), QStringLiteral("Opponents")},
        {QStringLiteral("PropertyYou"), QStringLiteral("You")},
        {QStringLiteral("You"), QStringLiteral("You")},
        {QStringLiteral("Remembered"), QStringLiteral("Remembered")},
        {QStringLiteral("RememberedPlayer"), QStringLiteral("Remembered")},
        // The controllers of the cards an earlier link remembered: the same player set, read by the shared
        // Defined$ reader (Tempt with Mayhem's "each opponent who copied the spell").
        {QStringLiteral("RememberedController"), QStringLiteral("RememberedController")},
        {QStringLiteral("RegisteredPlayers"), QStringLiteral("RegisteredPlayers")},
        {QStringLiteral("RegisteredOpponents"), QStringLiteral("RegisteredOpponents")},
        {QStringLiteral("DefinedRegistered"), QStringLiteral("RegisteredPlayers")},
        {QStringLiteral("DefinedRegistered.Other"), QStringLiteral("RegisteredOpponents")},
        {QStringLiteral("HasLost"), QStringLiteral("HasLost")},
        {QStringLiteral("DefinedNonTriggeredTarget"), QStringLiteral("DefinedNonTriggeredTarget")},
        {QStringLiteral("DefinedTriggeredAttackedTarget"), QStringLiteral("TriggeredAttackedTarget")},
        {QStringLiteral("DefinedTriggeredAttackedTargetAndYou"), QStringLiteral("TriggeredAttackedTargetAndYou")},
        {QStringLiteral("DefinedTriggeredCardOwner"), QStringLiteral("TriggeredCardOwner")},
        {QStringLiteral("DefinedTriggeredSourceController"), QStringLiteral("TriggeredSourceController")},
        {QStringLiteral("DefinedPlayer.PlayerUID_RelativePlayerUID"), QStringLiteral("RelativePlayer")},
    };
    return sets.value(setText);
}

/// One public number a player has, as the property table names it; empty when it is no stat this branch reads.
QString playerCountStat(const QString &prop)
{
    static const QMap<QString, QString> stats = {
        {QStringLiteral("LifeTotal"), QStringLiteral("Life")},
        {QStringLiteral("CardsInHand"), QStringLiteral("Hand")},
        {QStringLiteral("CardsInGraveyard"), QStringLiteral("Graveyard")},
        {QStringLiteral("CardsInLibrary"), QStringLiteral("Library")},
        {QStringLiteral("StartingLife"), QStringLiteral("StartingLife")},
        {QStringLiteral("RingTemptedYou"), QStringLiteral("RingTemptedYou")},
        {QStringLiteral("LifeLostThisTurn"), QStringLiteral("LifeLostThisTurn")},
        {QStringLiteral("CardsDiscardedThisTurn"), QStringLiteral("CardsDiscardedThisTurn")},
        {QStringLiteral("CardsDrawn"), QStringLiteral("CardsDrawn")},
        {QStringLiteral("LifeGainedThisTurn"), QStringLiteral("LifeGainedThisTurn")},
        {QStringLiteral("SpellsCastThisTurn"), QStringLiteral("SpellsCastThisTurn")}};
    if (stats.contains(prop)) {
        return stats.value(prop);
    }
    if (prop.startsWith(QLatin1String("Counters.")) && prop.size() > 9) {
        return QStringLiteral("Counters.") + prop.mid(9).toLower();
    }
    return {};
}

/// A number a player property compares against: an integer, an SVar or an inline count.
bool playerCountOperand(const QString &text,
                        const QMap<QString, QString> &svars,
                        int depth,
                        Node &node,
                        QStringList &reasons)
{
    bool isNumber = false;
    node.cmpN = text.toInt(&isNumber);
    if (isNumber) {
        return true;
    }
    if (svars.contains(text)) {
        const QString value = svars.value(text).trimmed();
        bool isSvarNumber = false;
        node.cmpN = value.toInt(&isSvarNumber);
        if (isSvarNumber) {
            return true;
        }
        node.ref = parseNode(value, svars, depth + 1, reasons);
    } else if (text.startsWith(QLatin1String("Count$"))) {
        node.ref = parseNode(text, svars, depth + 1, reasons);
    } else {
        return false;
    }
    return node.ref != nullptr;
}

/// `HasProperty<test>`: a boolean player property, a life comparison, or combat damage by a selector.
bool parsePlayerCountTest(const QString &test,
                          const QMap<QString, QString> &svars,
                          int depth,
                          Node &node,
                          QStringList &reasons)
{
    static const QStringList plain = {"LostLifeThisTurn",
                                      "hasFewerCreaturesInPlayThanYou",
                                      "IsRememberedOrController",
                                      "Defending",
                                      "isMonarch",
                                      "Opponent",
                                      "hasInitiative"};
    if (plain.contains(test)) {
        node.listProp = test;
        return true;
    }
    if (const std::optional<LifeComparison> life = LifeComparison::parse(test)) {
        node.listProp = QStringLiteral("life");
        node.cmpOp = life->op;
        return playerCountOperand(life->operand, svars, depth, node, reasons);
    }
    static const QRegularExpression damagedForm{QStringLiteral("^wasDealtCombatDamageThisTurnBy (.+) GE(\\d+)$")};
    if (const auto damaged = damagedForm.match(test); damaged.hasMatch()) {
        node.listProp = QStringLiteral("wasDealtCombatDamageThisTurnBy");
        node.cmpOp = QStringLiteral("GE");
        node.cmpN = damaged.captured(2).toInt();
        return parseCountSelector(damaged.captured(1).trimmed(), false, node, reasons);
    }
    return false;
}

/// `PlayerCount<set>$<prop>`: one branch for every set, the set naming the players and the property table the number.
/// False (with no reason) when the property is not one the table reads, so the caller's generic refusal names it.
bool parsePlayerCountFamily(const QString &head,
                            const QMap<QString, QString> &svars,
                            int depth,
                            Node &node,
                            QStringList &reasons)
{
    if (!head.startsWith(QLatin1String("PlayerCount")) || !head.contains(QLatin1Char('$'))) {
        return false;
    }
    const int dollar = head.indexOf(QLatin1Char('$'));
    const QString set = playerCountSetName(head.left(dollar).mid(11).trimmed());
    if (set.isEmpty()) {
        return false;
    }
    const QString prop = head.mid(dollar + 1).trimmed();
    Node parsed;
    parsed.kind = Node::PlayerProp;
    parsed.listName = set;
    bool known = false;
    if (prop == QLatin1String("Amount")) {
        parsed.playerMode = QStringLiteral("Amount");
        known = true;
    } else if (prop.startsWith(QLatin1String("Highest")) || prop.startsWith(QLatin1String("Lowest"))) {
        const bool highest = prop.startsWith(QLatin1String("Highest"));
        const QString rest = prop.mid(highest ? 7 : 6).trimmed();
        if (rest.startsWith(QLatin1String("Valid "))) {
            parsed.playerMode = highest ? QStringLiteral("HighestValid") : QStringLiteral("LowestValid");
            known = parseCountSelector(rest.mid(6).trimmed(), false, parsed, reasons);
        } else if (rest == QLatin1String("ValidHand Card.YouOwn")) {
            // A hand's cards are its holder's, so the extreme over the matching hand cards is the extreme hand size
            // (the same reading the Library form above takes, and hands are hidden: only their sizes are known).
            parsed.playerMode = highest ? QStringLiteral("Highest") : QStringLiteral("Lowest");
            parsed.listProp = QStringLiteral("Hand");
            known = true;
        } else {
            const QString stat = playerCountStat(rest);
            if (!stat.isEmpty() && stat != QLatin1String("LifeLostThisTurn") &&
                stat != QLatin1String("CardsDiscardedThisTurn")) {
                parsed.playerMode = highest ? QStringLiteral("Highest") : QStringLiteral("Lowest");
                parsed.listProp = stat;
                known = true;
            }
        }
    } else if (prop.startsWith(QLatin1String("HasProperty"))) {
        parsed.playerMode = QStringLiteral("Test");
        known = parsePlayerCountTest(prop.mid(11), svars, depth, parsed, reasons);
    } else if (prop.startsWith(QLatin1String("Condition"))) {
        static const QRegularExpression condition{QStringLiteral("^Condition(LT|LE|GT|GE|EQ|NE)(\\S+)\\s+(.+)$")};
        if (const auto m = condition.match(prop); m.hasMatch()) {
            const QString stat = playerCountStat(m.captured(3).trimmed());
            if (!stat.isEmpty()) {
                parsed.playerMode = QStringLiteral("Condition");
                parsed.cmpOp = m.captured(1);
                parsed.listProp = stat;
                known = playerCountOperand(m.captured(2), svars, depth, parsed, reasons);
            } else {
                // `Condition<op><n> <count expr>` (Mindbreak Trap: ConditionGE3 SpellsCastThisTurn): the expression
                // written bare is the number tested against n.
                bool isNumber = false;
                const int against = m.captured(2).toInt(&isNumber);
                NodePtr ref =
                    isNumber ? parseNode(QStringLiteral("Count$") + m.captured(3).trimmed(), svars, depth + 1, reasons)
                             : nullptr;
                if (ref) {
                    parsed.playerMode = QStringLiteral("Condition");
                    parsed.cmpOp = m.captured(1);
                    parsed.listProp = QStringLiteral("Expr");
                    parsed.cmpN = against;
                    parsed.ref = ref;
                    known = true;
                }
            }
        }
    } else {
        const QString stat = playerCountStat(prop);
        if (!stat.isEmpty()) {
            parsed.playerMode =
                (stat == QLatin1String("LifeLostThisTurn") || stat == QLatin1String("CardsDiscardedThisTurn"))
                    ? QStringLiteral("History")
                    : QStringLiteral("Sum");
            parsed.listProp = stat;
            known = true;
        }
    }
    if (!known) {
        return false;
    }
    node = parsed;
    return true;
}

bool parseTriggeredCardProp(const QString &prop, const QString &listName, Node &node, QStringList &reasons);
bool isTriggeredPlayerObject(const QString &object);
bool parseTriggeredPlayerProp(const QString &object, const QString &prop, Node &node, QStringList &reasons);

/// Forge writes a space in a card name as `_` inside parameters (`namedBlazing_Effigy`): give the name its spaces
/// back before the selector is parsed (the same reading the list-prop parser does).
QString withNamedSpaces(QString text)
{
    int at = text.indexOf(QLatin1String("named"));
    while (at >= 0) {
        int end = at + 5;
        while (end < text.size() && text.at(end) != QLatin1Char('+') && text.at(end) != QLatin1Char(',')) {
            ++end;
        }
        const QString name = text.mid(at + 5, end - at - 5).replace(QLatin1Char('_'), QLatin1Char(' '));
        text = text.left(at + 5) + name + text.mid(end);
        at = text.indexOf(QLatin1String("named"), at + 5 + name.size());
    }
    return text;
}

/// Splits a damaged-side selector of a damage record count into the player words it names and the card selector
/// (kept in the node's listFilter). `Any` names both. A part that cannot be judged keeps the line manual.
bool parseDamageRecipient(const QString &text, Node &node, QStringList &reasons)
{
    QStringList cards;
    for (const QString &alternative : text.split(QLatin1Char(','))) {
        QString part = alternative.trimmed();
        if (part.isEmpty()) {
            continue;
        }
        const QString base = part.section(QLatin1Char('.'), 0, 0);
        if (base == QLatin1String("You") || base == QLatin1String("Player") || base == QLatin1String("Opponent") ||
            base == QLatin1String("Any")) {
            node.recipientPlayers.append(base);
            continue;
        }
        if (part.contains(QLatin1String("wasDealtExcessDamageThisTurn"))) {
            // The record knows the excess of each damage event; the selector word is read against it.
            node.requiresExcess = true;
            QStringList kept;
            for (const QString &word : part.split(QLatin1Char('+'))) {
                if (word != QLatin1String("wasDealtExcessDamageThisTurn")) {
                    kept.append(word);
                }
            }
            part = kept.join(QLatin1Char('+'));
        }
        cards.append(part);
    }
    if (!cards.isEmpty()) {
        node.listFilter = ValidSelector::parse(withNamedSpaces(cards.join(QLatin1Char(','))), false, false, true);
        node.hasListFilter = true;
        for (const QString &unsupported : node.listFilter.unsupported) {
            reasons.append(QStringLiteral("valid:") + unsupported);
            return false;
        }
    }
    return true;
}

NodePtr parseHead(const QString &head, const QMap<QString, QString> &svars, int depth, QStringList &reasons)
{
    auto node = std::make_shared<Node>();
    // An SVar may hold a plain number (`SVar:X:SVar$Y` with `SVar:Y:3`): follow it like a Number$.
    bool headIsNumber = false;
    const int headNumber = head.trimmed().toInt(&headIsNumber);
    if (headIsNumber) {
        node->kind = Node::Number;
        node->number = headNumber;
        return node;
    }
    if (head.startsWith(QLatin1String("Number$"))) {
        bool ok = false;
        node->number = head.mid(7).trimmed().toInt(&ok);
        if (!ok) {
            reasons.append(QStringLiteral("count:Number"));
            return nullptr;
        }
        node->kind = Node::Number;
        return node;
    }
    if (head == QLatin1String("Convoked$Amount")) {
        node->kind = Node::Convoked;
        return node;
    }
    if (head == QLatin1String("Targeted$CardPower")) {
        node->kind = Node::TargetPower;
        return node;
    }
    if (head == QLatin1String("ParentTargeted$CardPower")) {
        // TARGET-DAMAGE-SOURCE: the power of the card an earlier targeted link of the chain chose.
        node->kind = Node::ParentTargetPower;
        return node;
    }
    if (head == QLatin1String("TriggerRemembered$CardManaCost")) {
        node->kind = Node::TriggerRememberedCmc;
        return node;
    }
    if (head == QLatin1String("TriggerCount$LifeAmount")) {
        node->kind = Node::TriggerLifeAmount;
        return node;
    }
    if (head == QLatin1String("TriggerCount$DamageAmount")) {
        node->kind = Node::TriggerDamageAmount;
        return node;
    }
    if (head == QLatin1String("TriggerCount$Amount")) {
        node->kind = Node::TriggerAmount;
        return node;
    }
    if (head == QLatin1String("TriggerCount$Result")) {
        node->kind = Node::TriggerRollResult;
        return node;
    }
    if (head == QLatin1String("TriggerCountMax$Result")) {
        node->kind = Node::TriggerRollHighest;
        return node;
    }
    if (head == QLatin1String("TriggerCount$ScryNum")) {
        node->kind = Node::TriggerScryNum;
        return node;
    }
    if (head == QLatin1String("TriggerCount$ScryBottom")) {
        node->kind = Node::TriggerScryBottom;
        return node;
    }
    if (head == QLatin1String("TriggerCount$CurrentStormCount")) {
        node->kind = Node::TriggerStormCount;
        return node;
    }
    if (head.startsWith(QLatin1String("TriggerObjectsCurrentCastSpells$Valid "))) {
        // The spells currently on the stack, matching a selector (Sentinel Tower counts the instant/sorcery ones).
        node->kind = Node::ListProp;
        node->listName = QStringLiteral("TriggerObjectsCurrentCastSpells");
        node->listProp = QStringLiteral("Valid");
        if (!parseCountSelector(head.section(QLatin1Char(' '), 1).trimmed(), false, *node, reasons)) {
            return nullptr;
        }
        return node;
    }
    if (head.startsWith(QLatin1String("TriggeredManaCostDevotion."))) {
        // The coloured symbols of one colour in the triggering card's mana cost (Managorger Phoenix).
        static const QStringList colorNames = {"White", "Blue", "Black", "Red", "Green"};
        const int color = colorNames.indexOf(head.section(QLatin1Char('.'), 1));
        if (color < 0) {
            reasons.append(QStringLiteral("count:TriggeredManaCostDevotion"));
            return nullptr;
        }
        node->kind = Node::ListProp;
        node->listName = QStringLiteral("TriggeredCard");
        node->listProp = QStringLiteral("ChromaSource");
        node->devotionColors = QStringLiteral("WUBRG").mid(color, 1);
        return node;
    }
    if (head == QLatin1String("TriggerObjectsAttackers$Amount")) {
        node->kind = Node::TriggerAttackerCount;
        return node;
    }
    if (head.startsWith(QLatin1String("TriggerObjectsAttackers$Valid "))) {
        // P2b: `TriggerObjectsAttackers$Valid Creature.!token`: the declaration's attackers matching a selector.
        node->kind = Node::ListProp;
        node->listName = QStringLiteral("TriggerObjectsAttackers");
        node->listProp = QStringLiteral("Valid");
        QStringList sub;
        if (!parseCountSelector(head.section(QLatin1Char(' '), 1).trimmed(), false, *node, sub)) {
            reasons.append(sub);
            return nullptr;
        }
        return node;
    }
    if (head.startsWith(QLatin1String("TriggerObjectsAttackers$"))) {
        // The declaration's attackers as a card list, read like every other list head: `$CardPower` (Witch-king,
        // Sky Scourge sums the matched attackers) and `$GreatestCardPower` (Aloy, Savior of Meridian takes the
        // largest among the matched attackers). `$Valid` reads the full declaration list (filtered by
        // AttackedTarget$). The trigger scope check is the same (AttackersDeclared only).
        node->kind = Node::ListProp;
        node->listName = QStringLiteral("TriggerObjectsAttackers");
        if (!parseCardProp(head.section(QLatin1Char('$'), 1).trimmed(), *node, reasons)) {
            return nullptr;
        }
        return node;
    }
    if (head.startsWith(QLatin1String("TriggeredBlocker$")) || head.startsWith(QLatin1String("TriggeredSource$")) ||
        head.startsWith(QLatin1String("TriggerObjectsCards$")) || head.startsWith(QLatin1String("TriggeredCardLKI$")) ||
        head.startsWith(QLatin1String("TriggeredObject$"))) {
        // The other card objects a trigger carries: the blocking creature, the damage source, a ChangesZoneAll
        // batch, and the event card's last-known state. Each reads the same card properties.
        const QString object = head.section(QLatin1Char('$'), 0, 0);
        const QString listName = object == QLatin1String("TriggeredCardLKI") ? QStringLiteral("TriggeredCard") : object;
        const QString prop = head.section(QLatin1Char('$'), 1).trimmed();
        return parseTriggeredCardProp(prop, listName, *node, reasons) ? node : nullptr;
    }
    if (head.startsWith(QLatin1String("TriggeredCard$"))) {
        // TRIG-CTX-b: one value read from the permanent that set the trigger off (`TriggeredCard$CardPower`).
        // CardSumPT is the total power and toughness (Wild Pair's `totalPT_EQX`).
        const QString prop = head.mid(14).trimmed();
        static const QStringList known = {"CardPower", "CardToughness", "CardManaCost", "CardNumColors", "CardSumPT"};
        if (prop.startsWith(QLatin1String("CardCounters.")) && prop.size() > 13) {
            node->kind = Node::ListProp;
            node->listName = QStringLiteral("TriggeredCard");
            node->listProp = prop.left(13) + prop.mid(13).toUpper();
            return node;
        }
        if (prop.startsWith(QLatin1String("Valid "))) {
            // EXPR-AMOUNTS-4 `TriggeredCard$Valid Mountain`: 1 when the triggering permanent matches, else 0.
            node->kind = Node::ListProp;
            node->listName = QStringLiteral("TriggeredCard");
            node->listProp = QStringLiteral("Valid");
            QStringList sub;
            if (!parseCountSelector(prop.mid(6).trimmed(), false, *node, sub, &svars, depth)) {
                reasons.append(sub);
                return nullptr;
            }
            return node;
        }
        if (prop == QLatin1String("CommanderCastFromCommandZone")) {
            // How often the commander that set a SpellCast trigger off was cast from the command zone this game (CR
            // 903.8), read from that commander's own tax counter (this cast is already counted: the tax is raised as
            // the spell goes onto the stack). Unknown unless the trigger names the cast commander.
            node->kind = Node::TriggeredCommanderCasts;
            return node;
        }
        if (prop == QLatin1String("CastTotalManaSpent")) {
            // The total mana spent to cast the spell that set a SpellCast trigger off; unknown for a manual cast.
            node->kind = Node::TriggeredSpellManaSpent;
            node->triggeredSpell = true;
            return node;
        }
        if (prop == QLatin1String("TimesKicked")) {
            node->kind = Node::TriggeredSpellKicked;
            node->triggeredSpell = true;
            return node;
        }
        if (prop == QLatin1String("Casualty")) {
            // CASUALTY: 1 when the sacrifice was paid as the triggering spell was cast; unknown for a manual cast.
            node->kind = Node::TriggeredSpellBargained;
            node->triggeredSpell = true;
            return node;
        }
        if (prop == QLatin1String("TimesReplicated")) {
            // REPLICATE: how many times the replicate cost was paid on the spell that set the trigger off; unknown for
            // a manual cast.
            node->kind = Node::TriggeredSpellReplicated;
            node->triggeredSpell = true;
            return node;
        }
        if (prop == QLatin1String("Converge")) {
            // The colours of mana spent on that spell, counted as Converge counts them; unknown for a manual cast.
            node->kind = Node::TriggeredSpellManaColors;
            node->triggeredSpell = true;
            return node;
        }
        if (prop.startsWith(QLatin1String("TotalDamageThisTurn"))) {
            // `TriggeredCard$TotalDamageThisTurn <source>`: all damage this turn to the triggering card from
            // matching sources, read by the event's object identity (the card may already have left).
            node->kind = Node::HistoryDamageToSelf;
            node->listName = QStringLiteral("TriggeredCard");
            const QString rest = prop.mid(QStringLiteral("TotalDamageThisTurn").size()).trimmed();
            if (!rest.isEmpty()) {
                if (!parseCountSelector(withNamedSpaces(rest), false, *node, reasons)) {
                    return nullptr;
                }
                node->hasSourceSelector = true;
            }
            return node;
        }
        if (prop == QLatin1String("ChromaSource") || prop.startsWith(QLatin1String("ChromaSource."))) {
            // `TriggeredCard$ChromaSource.Blue`: the symbols of one colour in the triggering card's mana cost.
            node->kind = Node::ListProp;
            node->listName = QStringLiteral("TriggeredCard");
            return parseCardProp(prop, *node, reasons) ? node : nullptr;
        }
        if (prop == QLatin1String("NumTimesChoseMode")) {
            // The modes chosen for the triggering spell: the server records none, so the amount reads as unknown.
            node->kind = Node::UnrecordedCount;
            node->triggeredSpell = true;
            return node;
        }
        if (prop.startsWith(QLatin1String("AttachedTo Aura"))) {
            // The Auras that were on the dying creature (`AttachedTo Aura.YouCtrl`): attachments as it left are not
            // recorded, so the amount reads as unknown. The selector is still checked.
            const QString rest = prop.mid(15).section(QLatin1Char('.'), 0, -1);
            Node probe;
            QStringList sub;
            if (!rest.isEmpty() && !parseCountSelector(QStringLiteral("Aura") + rest, false, probe, sub)) {
                reasons.append(sub);
                return nullptr;
            }
            node->kind = Node::UnrecordedCount;
            return node;
        }
        if (!known.contains(prop)) {
            reasons.append(QStringLiteral("count:TriggeredCard$%1").arg(prop.section(QLatin1Char('.'), 0, 0)));
            return nullptr;
        }
        node->kind = Node::ListProp;
        node->listName = QStringLiteral("TriggeredCard");
        node->listProp = prop;
        return node;
    }
    if (head.startsWith(QLatin1String("TriggeredAttacker$"))) {
        // TRIG-CTX-c: one value read from the attacking creature of an attack or block trigger (Shape Stealer).
        const QString prop = head.mid(18).trimmed();
        if (parseTriggeredCardProp(prop, QStringLiteral("TriggeredAttacker"), *node, reasons)) {
            return node;
        }
        return nullptr;
    }
    if (head.startsWith(QLatin1String("Enchanted$")) || head.startsWith(QLatin1String("Equipped$"))) {
        // The permanent the source (an Aura or Equipment) is attached to (Hedron Matrix, Soul Tithe, Snowblind).
        const QString listName = head.section(QLatin1Char('$'), 0, 0);
        const QString prop = head.section(QLatin1Char('$'), 1).trimmed();
        node->kind = Node::ListProp;
        node->listName = listName;
        if (prop.isEmpty() || !parseCardProp(prop, *node, reasons)) {
            return nullptr;
        }
        return node;
    }
    if (head.startsWith(QLatin1String("TriggeredSpellAbility$"))) {
        const QString prop = head.section(QLatin1Char('$'), 1).trimmed();
        if (prop == QLatin1String("CardManaCostLKI") || prop == QLatin1String("CardManaCost")) {
            // The spell that set a SpellCast trigger off, read as its last-known mana value.
            node->kind = Node::ListProp;
            node->listName = QStringLiteral("TriggeredCard");
            node->listProp = QStringLiteral("CardManaCost");
            node->triggeredSpell = true;
            node->triggeredAbilityCost = true;
            return node;
        }
        if (prop == QLatin1String("NumTimesChoseMode")) {
            // The modes chosen for the triggering spell (Riku of Many Paths): the server records none, so the amount
            // reads as unknown.
            node->kind = Node::UnrecordedCount;
            node->triggeredSpell = true;
            return node;
        }
        // The rest of the triggering spell's card facts (`TriggeredSpellAbility$CardPower`).
        if (!parseTriggeredCardProp(prop, QStringLiteral("TriggeredCard"), *node, reasons)) {
            return nullptr;
        }
        node->triggeredSpell = true;
        return node;
    }
    if (head.startsWith(QLatin1String("Count$Sacrificed$")) || head.startsWith(QLatin1String("Count$Discarded$")) ||
        head.startsWith(QLatin1String("Count$Exiled$")) || head.startsWith(QLatin1String("Count$ExiledWith$"))) {
        return parseHead(head.mid(6), svars, depth, reasons); // written with the Count$ prefix: the same list read
    }
    if (head.startsWith(QLatin1String("RememberedLKI$"))) {
        // REANIMATE-LKI: the remembered list holds plan-time (last-known) values
        return parseHead(QStringLiteral("Remembered$") + head.mid(14), svars, depth, reasons);
    }
    // `Remembered$CardPower`, `Targeted$CardManaCost`, `ChosenCard$Amount`, `Revealed$CardPower`: the list a
    // Defined form names, read through DefinedSpec (filter included), then one property of its cards.
    if (head.contains(QLatin1Char('$')) && !countListName(head.section(QLatin1Char('$'), 0, 0)).isEmpty()) {
        return parseListPropHead(head, *node, reasons, &svars, depth) ? node : nullptr;
    }
    if (head.startsWith(QLatin1String("PlayerCountOpponents$HighestValid ")) ||
        head.startsWith(QLatin1String("PlayerCountRegisteredOpponents$HighestValid "))) {
        // The selector names permanents (no zone word): the battlefield is where Forge looks.
        const QString selText = head.section(QLatin1Char(' '), 1).trimmed();
        if (selText.isEmpty() || !parseCountSelector(selText, false, *node, reasons)) {
            if (reasons.isEmpty()) {
                reasons.append(QStringLiteral("count:PlayerCountOpponents$HighestValid"));
            }
            return nullptr;
        }
        node->kind = Node::HighestOppControlled;
        return node;
    }
    if (head == QLatin1String("PlayerCountPlayers$LowestValidLibrary Card.YouOwn")) {
        // Every card of a player's library is one they own, so the smallest valid library is the smallest library.
        node->kind = Node::PlayerStat;
        node->listName = QStringLiteral("Players");
        node->cmpOp = QStringLiteral("Lowest");
        node->listProp = QStringLiteral("CardsInLibrary");
        return node;
    }
    if (head.startsWith(QLatin1String("PlayerCountDefinedNonTriggeredPlayer$HighestValid "))) {
        const QString selText = head.section(QLatin1Char(' '), 1).trimmed();
        if (selText.isEmpty() || !parseCountSelector(selText, false, *node, reasons)) {
            if (reasons.isEmpty()) {
                reasons.append(QStringLiteral("count:PlayerCountDefinedNonTriggeredPlayer$HighestValid"));
            }
            return nullptr;
        }
        node->kind = Node::HighestNonTriggered;
        return node;
    }
    if (head == QLatin1String("TriggeredPlayer$DomainPlayer")) {
        node->kind = Node::TriggeredPlayerDomain;
        return node;
    }
    if (head == QLatin1String("PlayerCountPropertyYou$DamageThisTurn") ||
        head == QLatin1String("TargetedPlayer$DamageThisTurn")) {
        node->kind = Node::HistoryDamageTaken;
        node->listName = head.startsWith(QLatin1String("Targeted")) ? QStringLiteral("Target") : QStringLiteral("You");
        return node;
    }
    if (head == QLatin1String("PlayerCountRegisteredOpponents$NonCombatDamageDealtThisTurn")) {
        // Damage your opponents were dealt this turn by anything but combat (Chandra's Incinerator): the total.
        node->kind = Node::HistoryDamageTaken;
        node->listName = QStringLiteral("RegisteredOppTotal");
        node->listProp = QStringLiteral("NonCombat");
        return node;
    }
    if (head == QLatin1String("PlayerCountPropertyYou$DamageToOppsThisTurn")) {
        node->kind = Node::HistoryDamageTaken; // total damage dealt to your opponents this turn
        node->listName = QStringLiteral("OppTotal");
        return node;
    }
    static const QRegularExpression damagedForm{QStringLiteral(
        "^PlayerCount(Players|Opponents|RegisteredOpponents)\\$HasPropertywasDealt(Combat|NonCombat)?Damage"
        "(ThisTurn|LastTurn)$")};
    if (const auto damaged = damagedForm.match(head); damaged.hasMatch()) {
        node->kind = Node::HistoryDamageTaken;
        node->listName = damaged.captured(1);
        node->listProp = damaged.captured(2);
        node->lastTurn = damaged.captured(3) == QLatin1String("LastTurn");
        return node;
    }
    if (head == QLatin1String("Count$YouDescendedThisTurn")) {
        // How many permanent cards went to your graveyard this turn (the number behind "you descended").
        return parseNode(QLatin1String("Count$ThisTurnEntered_Graveyard_Artifact.nonToken+YouOwn,"
                                       "Creature.nonToken+YouOwn,Enchantment.nonToken+YouOwn,Land.nonToken+YouOwn,"
                                       "Planeswalker.nonToken+YouOwn,Battle.nonToken+YouOwn"),
                         svars, depth + 1, reasons);
    }
    if (head == QLatin1String("PlayerCountPropertyYou$LandsPlayed") ||
        head.startsWith(QLatin1String("PlayerCountPropertyYou$LandsPlayed "))) {
        node->kind = Node::HistoryLandsPlayed;
        const QString selText = head.mid(34).trimmed();
        if (!selText.isEmpty()) {
            if (!parseCountSelector(selText, false, *node, reasons)) {
                reasons.append(QStringLiteral("count:PlayerCountPropertyYou"));
                return nullptr;
            }
            node->selectorGiven = true;
        }
        return node;
    }
    if (head == QLatin1String("PlayerCountPropertyYou$OpponentsAttackedThisTurn")) {
        node->kind = Node::HistoryOpponentsAttacked;
        return node;
    }
    if (head == QLatin1String("PlayerCountPropertyYou$ExploredThisTurn")) {
        node->kind = Node::HistoryExplored;
        return node;
    }
    if (head == QLatin1String("PlayerCountPropertyYou$LifeLostThisTurn")) {
        node->kind = Node::HistoryLifeLost; // the same read as Count$LifeYouLostThisTurn
        return node;
    }
    if (head == QLatin1String("PlayerCountPropertyYou$HasPropertyActive")) {
        node->kind = Node::YouActive;
        return node;
    }
    if (head == QLatin1String("PlayerCountPropertyYou$OpponentsAttackedThisCombat") ||
        head == QLatin1String("TriggeredPlayersAttackedTarget$Amount") ||
        head == QLatin1String("TriggeredPlayersDefenders$Amount")) {
        // The distinct players the triggering declaration attacked: Forge's PlayerCount form, the
        // `TriggeredPlayersAttackedTarget$Amount` count Commander Liara Portyr reads, and the
        // `TriggeredPlayersDefenders$Amount` count Custodi Soulcaller reads (the players attacked themselves).
        node->kind = Node::TriggerOpponentsAttackedCount;
        return node;
    }
    if (head == QLatin1String("TriggeredPlayersOpponentVotedDiff$Amount")) {
        // The opponents who voted for no choice the trigger's controller voted for (Erestor of the Council's X).
        node->kind = Node::TriggerVotedDiffCount;
        return node;
    }
    if (head == QLatin1String("TriggeredPlayersTargets$Amount")) {
        // The distinct players a DamageAll / DamageDoneOnce trigger's damage went to (Hordewing Skaab's draw cost).
        node->kind = Node::TriggerTargetPlayersCount;
        return node;
    }
    if (head == QLatin1String("PlayerCountPropertyYou$BeenDealtCombatDamageSinceLastTurn")) {
        node->kind = Node::HistoryCombatDamageSinceLastTurn;
        return node;
    }
    if (head == QLatin1String("PlayerCountPropertyYou$HasPropertyBeenAttackedThisCombat")) {
        node->kind = Node::HistoryBeenAttacked;
        return node;
    }
    {
        // Other `PlayerCountPropertyYou$` forms are a `Count$` the server already reads.
        const QString mine = QStringLiteral("PlayerCountPropertyYou$");
        const QString prop = head.startsWith(mine) ? head.mid(mine.size()) : QString();
        const QString count = prop == QLatin1String("CardsInLibrary")    ? QStringLiteral("ValidLibrary Card.YouOwn")
                              : prop == QLatin1String("DomainPlayer")    ? QStringLiteral("Domain")
                              : prop.startsWith(QLatin1String("Valid ")) ? prop
                                                                         : QString();
        if (!count.isEmpty()) {
            node->ref = parseNode(QStringLiteral("Count$") + count, svars, depth + 1, reasons);
            if (!node->ref) {
                return nullptr;
            }
            node->kind = Node::Ref;
            return node;
        }
    }
    if (head == QLatin1String("PlayerCountOpponents$HighestLifeLostThisTurn") ||
        head == QLatin1String("PlayerCountRegisteredOpponents$HighestLifeLostThisTurn")) {
        node->kind = Node::HighestOppLifeLost;
        return node;
    }
    if (head == QLatin1String("PlayerCountDefinedRegistered$HighestLifeLostThisTurn") ||
        head == QLatin1String("PlayerCountPlayers$HighestLifeLostThisTurn") ||
        head == QLatin1String("PlayerCountRegisteredPlayers$HighestLifeLostThisTurn")) {
        node->kind = Node::HighestAnyLifeLost;
        return node;
    }
    if (head == QLatin1String("PlayerCountDefinedNonTargetedController$HighestSpeed")) {
        node->kind = Node::HighestSpeedOthers;
        return node;
    }
    if (head == QLatin1String("PlayerCountPlayers$HighestLifeTotal")) {
        node->kind = Node::HighestLifeTotal;
        return node;
    }
    if (head == QLatin1String("PlayerCountPlayers$TiedForHighestLife")) {
        node->kind = Node::TiedForHighestLife;
        return node;
    }
    static const QRegularExpression tallyForm{
        QStringLiteral("^PlayerCount(PropertyYou|Opponents|Players)\\$(CardsDiscardedThisTurn|LifeLostLastTurn)$")};
    if (const auto tally = tallyForm.match(head); tally.hasMatch()) {
        node->kind = Node::HistoryPlayerSum;
        node->listName = tally.captured(1);
        node->listProp = tally.captured(2);
        return node;
    }
    static const QRegularExpression lostLifeForm{
        QStringLiteral("^PlayerCount(Players|Opponents|RegisteredOpponents)\\$HasPropertyLostLifeThisTurn$")};
    if (const auto lost = lostLifeForm.match(head); lost.hasMatch()) {
        node->kind = Node::PlayersLostLife;
        node->listName = lost.captured(1);
        return node;
    }
    // `PlayerCountDefinedTriggeredPlayer$HasPropertyattackedYouTheirCurrentTurn`: 1 when the player the trigger is
    // about attacked the controller this turn, else 0.
    if (head == QLatin1String("PlayerCountDefinedTriggeredPlayer$HasPropertyattackedYouTheirCurrentTurn")) {
        node->kind = Node::TriggeredPlayerAttackedYou;
        return node;
    }
    static const QRegularExpression attackedYouForm{
        QStringLiteral("^PlayerCount(Players|Opponents|RegisteredOpponents)\\$HasPropertyattackedYouTheirLastTurn$")};
    if (const auto attacked = attackedYouForm.match(head); attacked.hasMatch()) {
        node->kind = Node::PlayersAttackedYouLastTurn;
        node->listName = attacked.captured(1);
        return node;
    }
    // `PlayerCountOpponents$HasPropertyIsCorrupted` (CR: three or more poison counters).
    static const QRegularExpression corruptedForm{
        QStringLiteral("^PlayerCount(Players|Opponents)?\\$HasPropertyIsCorrupted$")};
    if (const auto corrupted = corruptedForm.match(head); corrupted.hasMatch()) {
        node->kind = Node::PlayersStatTest;
        node->listName = corrupted.captured(1);
        node->listProp = QStringLiteral("poison");
        node->cmpOp = QStringLiteral("GE");
        node->cmpN = 3;
        return node;
    }
    // `...$HasPropertyHasCardsInHand_Card_GE4`, `...$HasPropertylifeLTCount$YourLifeTotal`: players whose public number
    // passes a test against an integer, an SVar or an inline count.
    static const QRegularExpression statTestForm{
        QStringLiteral("^PlayerCount(Players|Opponents)?\\$HasProperty(?:HasCardsIn(Hand|Graveyard)_Card_|(life))"
                       "(EQ|NE|GE|GT|LE|LT)(.+)$")};
    if (const auto test = statTestForm.match(head); test.hasMatch()) {
        node->kind = Node::PlayersStatTest;
        node->listName = test.captured(1);
        node->listProp = test.captured(2) + test.captured(3);
        node->cmpOp = test.captured(4);
        const QString against = test.captured(5).trimmed();
        bool isNumber = false;
        node->cmpN = against.toInt(&isNumber);
        if (!isNumber) {
            const bool isInline = against.startsWith(QLatin1String("Count$"));
            if (!isInline && !svars.contains(against)) {
                reasons.append(QStringLiteral("svar-missing:") + against);
                return nullptr;
            }
            node->ref = parseNode(isInline ? against : svars.value(against), svars, depth + 1, reasons);
            if (!node->ref) {
                return nullptr;
            }
        }
        return node;
    }
    // `PlayerCountOpponents$HasPropertycontrolsArtifact`: how many opponents control a matching permanent.
    static const QString controlsHead = QStringLiteral("PlayerCountOpponents$HasPropertycontrols");
    if (head.startsWith(controlsHead)) {
        const QString selector = head.mid(controlsHead.size()).trimmed();
        // `Permanent.IsRemembered` reads the remembered facts the board carries; without them the selector answers
        // Unknown and the count stays manual, so it is safe to parse.
        if (selector.isEmpty() || !parseCountSelector(selector, false, *node, reasons)) {
            if (reasons.isEmpty()) {
                reasons.append(QStringLiteral("count:HasPropertycontrols"));
            }
            return nullptr;
        }
        node->kind = Node::PlayersControl;
        return node;
    }
    static const QRegularExpression playerStatForm{QStringLiteral(
        "^PlayerCount(Players|Opponents|RegisteredOpponents)\\$(Highest|Lowest)"
        "(LifeTotal|CardsInHand|CardsInGraveyard|CardsInLibrary|Counters\\.(?:Poison|Energy|Experience|Ticket))$")};
    if (const auto stat = playerStatForm.match(head); stat.hasMatch()) {
        node->kind = Node::PlayerStat;
        node->listName = stat.captured(1);
        node->cmpOp = stat.captured(2);
        node->listProp = stat.captured(3);
        return node;
    }
    if (head == QLatin1String("PlayerCountPlayers$AttackersDeclared")) {
        node->kind = Node::HistoryAttackersAll;
        return node;
    }
    if (head == QLatin1String("PlayerCountOpponents$CardsDrawn")) {
        node->kind = Node::HistoryOppsDrew;
        return node;
    }
    if (head == QLatin1String("PlayerCountOpponents$Amount")) {
        node->kind = Node::OpponentCount;
        return node;
    }
    // The two `PlayerCountPlayers$HighestValid` forms that read a list the board keeps as one node. Every other
    // extreme over a `Valid <selector>` is one entry of the family table (parsePlayerCountFamily), so it is not
    // refused here.
    if (head == QLatin1String("PlayerCountPlayers$HighestValidGraveyard Card.YouOwn")) {
        // The most cards of the remembered (discarded) set any one player owns: Windfall. Only the remembered set is
        // understood; the zone list in front of it names where Forge looks for the cards and does not change the count.
        // Every card in a graveyard is its owner's, so the count is the size of the biggest graveyard.
        node->kind = Node::HighestGraveyard;
        return node;
    }
    if (head.startsWith(QLatin1String("PlayerCountPlayers$HighestValid")) &&
        head.endsWith(QLatin1String(" Card.IsRemembered+YouOwn"))) {
        node->kind = Node::HighestDiscarded;
        return node;
    }
    {
        static const QRegularExpression moreLands{
            QStringLiteral("^PlayerCountPropertywithAtLeast(\\d+)MoreLandsThanYou\\$Amount$")};
        const QRegularExpressionMatch m = moreLands.match(head);
        if (m.hasMatch()) {
            node->kind = Node::PlayersMoreLands;
            node->number = m.captured(1).toInt();
            node->selector = ValidSelector::parse(QStringLiteral("Land"));
            return node;
        }
        // `PlayerCountOpponents$HasPropertywithMoreLandsThanYou` / `...MoreCreaturesThanYou`.
        static const QRegularExpression moreThanYou{
            QStringLiteral("^PlayerCountOpponents\\$HasPropertywithMore(Land|Creature)sThanYou$")};
        const QRegularExpressionMatch more = moreThanYou.match(head);
        if (more.hasMatch()) {
            node->kind = Node::PlayersMoreLands;
            node->number = 1;
            node->selector = ValidSelector::parse(more.captured(1));
            return node;
        }
    }
    if (head == QLatin1String("PlayerCountPlayers$Amount")) {
        node->kind = Node::PlayerCount;
        return node;
    }
    if (head == QLatin1String("PlayerCountPlayers$Counters.ALL")) {
        node->kind = Node::PlayerCountersAll;
        return node;
    }
    if (head == QLatin1String("PlayerCountPropertyYou$SacrificedPermanentTypesThisTurn")) {
        node->kind = Node::HistorySacrificedTypes;
        return node;
    }
    if (head.startsWith(QLatin1String("PlayerCount$SacrificedThisTurn ")) ||
        head.startsWith(QLatin1String("PlayerCountPlayers$SacrificedThisTurn ")) ||
        head.startsWith(QLatin1String("PlayerCountPropertyYou$SacrificedThisTurn ")) ||
        head.startsWith(QLatin1String("PlayerCountOpponents$SacrificedThisTurn "))) {
        const QString prefix = head.section(QLatin1Char('$'), 0, 0);
        const QString selText = head.section(QLatin1Char(' '), 1).trimmed();
        if (selText.isEmpty() || !parseCountSelector(selText, false, *node, reasons)) {
            if (reasons.isEmpty()) {
                reasons.append(QStringLiteral("count:SacrificedThisTurn"));
            }
            return nullptr;
        }
        node->kind = Node::HistorySacrificed;
        node->sacScope = prefix == QLatin1String("PlayerCountPropertyYou") ? TurnHistory::SacrificeScope::You
                         : prefix == QLatin1String("PlayerCountOpponents") ? TurnHistory::SacrificeScope::Opponents
                                                                           : TurnHistory::SacrificeScope::AnyPlayer;
        return node;
    }
    if (head == QLatin1String("TargetedPlayer$CardsInHand") || head == QLatin1String("TargetedPlayer$CardsInLibrary") ||
        head == QLatin1String("TargetedPlayer$CardsInGraveyard")) {
        node->kind = Node::TargetHand;
        node->listProp = head.mid(head.indexOf(QLatin1String("CardsIn")) + 7);
        return node;
    }
    if (head == QLatin1String("TargetedController$CardsInHand") ||
        head == QLatin1String("TargetedController$CardsInLibrary") ||
        head == QLatin1String("TargetedController$CardsInGraveyard")) {
        node->kind = Node::TargetedControllerZone;
        node->listProp = head.mid(head.indexOf(QLatin1String("CardsIn")) + 7);
        return node;
    }
    if (head.startsWith(QLatin1String("TargetedController$Counters.")) ||
        head == QLatin1String("TargetedController$LandsInGraveyard") ||
        head == QLatin1String("TargetedController$Speed")) {
        // The other numbers of the targeted card's controller: its counters, its land cards in the graveyard, speed.
        node->kind = Node::TargetedControllerZone;
        node->listProp = head.section(QLatin1Char('$'), 1);
        return node;
    }
    if (head == QLatin1String("TargetedPlayer$Amount")) {
        // How many players the ability targets (Hollow Marauder's any-number target): not recorded, so unknown.
        node->kind = Node::UnrecordedCount;
        return node;
    }
    if (head == QLatin1String("TargetedPlayer$LifeTotal")) {
        node->kind = Node::TargetHand;
        node->listProp = QStringLiteral("Life");
        return node;
    }
    if (head == QLatin1String("TargetedPlayer$LifeLostThisTurn") ||
        head == QLatin1String("TargetedPlayer$CardsDrawn") ||
        head == QLatin1String("TargetedPlayer$CardsDiscardedThisTurn")) {
        node->kind = Node::TargetHistory;
        node->listProp = head.section(QLatin1Char('$'), 1);
        return node;
    }
    if (head.startsWith(QLatin1String("TargetedPlayer$Counters."))) {
        // The targeted player's counters of one kind (`TargetedPlayer$Counters.Poison`).
        node->kind = Node::TargetHand;
        node->listProp = QStringLiteral("Counters.") + head.mid(24);
        return node;
    }
    if (head == QLatin1String("TargetedPlayer$TotalCommanderCastFromCommandZone")) {
        node->kind = Node::TargetHand;
        node->listProp = QStringLiteral("CommanderCasts");
        return node;
    }
    {
        const QString theirs = QStringLiteral("TargetedPlayer$");
        const QString prop = head.startsWith(theirs) ? head.mid(theirs.size()) : QString();
        const bool grave = prop.startsWith(QLatin1String("ValidGraveyard "));
        // Only the targeted player's graveyard is listed, so every alternative has to be limited to it.
        bool ownedOnly = grave;
        for (const QString &alternative : prop.split(QLatin1Char(','))) {
            ownedOnly = ownedOnly && alternative.contains(QLatin1String("YouOwn"));
        }
        const QString count = prop == QLatin1String("CreaturesInPlay") ? QStringLiteral("Valid Creature.YouCtrl")
                              : prop == QLatin1String("DomainPlayer")  ? QStringLiteral("Domain")
                              : prop.startsWith(QLatin1String("Valid ")) || ownedOnly ? prop
                                                                                      : QString();
        if (!count.isEmpty()) {
            node->ref = parseNode(QStringLiteral("Count$") + count, svars, depth + 1, reasons);
            if (!node->ref) {
                return nullptr;
            }
            node->kind = Node::TargetView;
            node->listName = grave ? QStringLiteral("Graveyard") : QStringLiteral("Battlefield");
            return node;
        }
    }
    if (head.startsWith(QLatin1String("DungeonsCompleted$"))) {
        const QString prop = head.mid(18).trimmed();
        if (prop == QLatin1String("Amount") || prop == QLatin1String("DifferentCardNames")) {
            node->kind = Node::DungeonsCompleted;
            node->listProp = prop;
            return node;
        }
        if (prop.startsWith(QLatin1String("Valid Card.named")) && prop.size() > 16) {
            node->kind = Node::DungeonsCompleted;
            node->namedCard = prop.mid(16).trimmed();
            return node;
        }
        reasons.append(QStringLiteral("count:DungeonsCompleted$") + prop);
        return nullptr;
    }
    if (head.startsWith(QLatin1String("Triggered")) && head.contains(QLatin1Char('$')) &&
        isTriggeredPlayerObject(head.section(QLatin1Char('$'), 0, 0))) {
        // The player-valued objects: the numbers of the named player come from BoardView::playerStats, and a
        // `Valid <selector>` is judged with that player as "you".
        const QString object = head.section(QLatin1Char('$'), 0, 0);
        const QString prop = head.section(QLatin1Char('$'), 1).trimmed();
        if (object == QLatin1String("TriggeredDefendingPlayer") && prop == QLatin1String("CardsInHand")) {
            node->kind = Node::DefenderHand;
            return node;
        }
        if (object == QLatin1String("TriggeredTarget") &&
            (prop == QLatin1String("CardsInHand") || prop == QLatin1String("LifeTotal"))) {
            // H11: the player a DamageDone trigger's damage went to (script_support gates it on TriggerScope).
            node->kind = Node::TriggeredTargetStat;
            node->listProp = prop == QLatin1String("LifeTotal") ? QStringLiteral("Life") : QStringLiteral("Hand");
            return node;
        }
        if (object == QLatin1String("TriggeredPlayer") &&
            (prop == QLatin1String("CardsInHand") || prop == QLatin1String("LifeTotal"))) {
            node->kind = Node::TriggeredPlayerStat;
            node->listProp = prop == QLatin1String("LifeTotal") ? QStringLiteral("Life") : QStringLiteral("Hand");
            return node;
        }
        if (object == QLatin1String("TriggeredPlayer") && prop == QLatin1String("DamageToOppsThisTurn")) {
            // The damage this turn to the opponents of the player the trigger is about (Antagonism).
            node->kind = Node::TriggeredPlayerDamageToOpps;
            return node;
        }
        if (object == QLatin1String("TriggeredPlayer") && prop == QLatin1String("LifeStartedThisTurnWith")) {
            // That player's life total as the turn began (Sengir, the Dark Baron).
            node->kind = Node::TriggeredPlayerLifeStarted;
            return node;
        }
        if (object == QLatin1String("TriggeredPlayer") && prop == QLatin1String("NumPowerSurgeLands")) {
            // The untapped lands that player controlled as their turn began (Power Surge).
            node->kind = Node::TriggeredPlayerUntappedLands;
            return node;
        }
        if (parseTriggeredPlayerProp(object, prop, *node, reasons)) {
            return node;
        }
        reasons.append(QStringLiteral("count:%1$%2").arg(object, prop.section(QLatin1Char('.'), 0, 0)));
        return nullptr;
    }
    if (head.startsWith(QLatin1String("SVar$"))) {
        const QString name = head.mid(5).trimmed();
        if (name == QLatin1String("CostCountersRemoved") && !svars.contains(name)) {
            // The counters the activation's `SubCounter<All/TYPE>` cost took off the source; unknown unless the server
            // paid that cost, so the amount stays manual after a hand payment.
            node->kind = Node::CostCountersRemoved;
            return node;
        }
        if (!svars.contains(name)) {
            reasons.append(QStringLiteral("svar-missing:") + name);
            return nullptr;
        }
        node->ref = parseNode(svars.value(name), svars, depth + 1, reasons);
        if (!node->ref) {
            return nullptr;
        }
        node->kind = Node::Ref;
        return node;
    }
    // `CastSA>Count$...`: the count read off the spell that was cast (`...$Adamant_...`,
    // `...$OptionalGenericCostPaid.0.1`). The operand is the same count, evaluated with the cast spell's facts.
    if (head.startsWith(QLatin1String("CastSA>"))) {
        const QString inner = head.mid(7).trimmed();
        if (inner.startsWith(QLatin1String("Count$"))) {
            return parseHead(inner, svars, depth, reasons);
        }
        // A CastSA property that is not a count (`CastSA>Collected$Amount`) stays manual.
        reasons.append(QStringLiteral("count:CastSA"));
        return nullptr;
    }
    // `PlayerCount<set>$<prop>`: the one branch for the player-count family's remaining forms (a player set plus a
    // property table). Forms an earlier branch reads keep their own node.
    if (head.startsWith(QLatin1String("PlayerCount"))) {
        QStringList sub;
        if (parsePlayerCountFamily(head, svars, depth, *node, sub)) {
            return node;
        }
        if (!sub.isEmpty()) {
            reasons.append(sub);
            return nullptr;
        }
    }
    if (!head.startsWith(QLatin1String("Count$"))) {
        reasons.append(QStringLiteral("count:") + head.section(QLatin1Char('.'), 0, 0).section(QLatin1Char('$'), 0, 0));
        return nullptr;
    }
    const QString body = head.mid(6);
    const int space = body.indexOf(QLatin1Char(' '));
    const QString keyword = (space < 0 ? body : body.left(space)).trimmed();
    const QString arg = space < 0 ? QString() : body.mid(space + 1).trimmed();
    // A head whose branch above is written without the prefix: the SVar value keeps `Count$`, so
    // `Count$TriggeredManaCostDevotion.Red` reads the same as the bare name (Managorger Phoenix).
    if (keyword.startsWith(QLatin1String("TriggeredManaCostDevotion."))) {
        return parseHead(keyword, svars, depth, reasons);
    }
    // DifferentCounterKinds_<selector>: how many different counter kinds the matching cards have between them.
    if (keyword.startsWith(QLatin1String("DifferentCounterKinds_")) && arg.isEmpty()) {
        const QString selector = keyword.mid(22);
        if (!parseCountSelector(selector, false, *node, reasons)) {
            return nullptr;
        }
        node->kind = Node::Cards;
        node->battlefield = true;
        node->distinctCounterKinds = true;
        return node;
    }
    // The creatures controlled by the enchanted permanent's controller (an Aura's own host).
    if (keyword == QLatin1String("EnchantedControllerCreatures") && arg.isEmpty()) {
        node->kind = Node::EnchantedControllerCreatures;
        return node;
    }
    // The size of the second most common colour among the permanents matching the selector.
    if (keyword == QLatin1String("SecondMostProminentColor")) {
        if (!parseCountSelector(arg, false, *node, reasons)) {
            return nullptr;
        }
        node->kind = Node::SecondMostProminentColor;
        return node;
    }
    // The largest group of matching permanents that share a name, and the largest shared creature type.
    if ((keyword == QLatin1String("MostCardName") || keyword == QLatin1String("MostProminentCreatureType"))) {
        if (!parseCountSelector(arg, false, *node, reasons)) {
            return nullptr;
        }
        node->kind = keyword == QLatin1String("MostCardName") ? Node::MostCardName : Node::MostProminentCreatureType;
        return node;
    }
    // `Count$ChromaInGrave.<Color>`: the coloured symbols in the mana costs of your graveyard's cards.
    if (keyword.startsWith(QLatin1String("ChromaInGrave.")) && arg.isEmpty()) {
        static const QMap<QString, QChar> letters = {
            {"White", 'W'}, {"Blue", 'U'}, {"Black", 'B'}, {"Red", 'R'}, {"Green", 'G'}};
        const QString color = keyword.section(QLatin1Char('.'), 1);
        if (!letters.contains(color)) {
            reasons.append(QStringLiteral("count:ChromaInGrave"));
            return nullptr;
        }
        node->kind = Node::ChromaInGrave;
        node->devotionColors = QString(letters.value(color));
        return node;
    }
    // `Count$Presence_<Type>.A.B`: A when a matching permanent is on the battlefield or the optional cost was paid.
    if (keyword.startsWith(QLatin1String("Presence_")) && arg.isEmpty()) {
        const QStringList parts = keyword.split(QLatin1Char('.'));
        if (parts.size() != 3 || parts[0].size() <= 9) {
            reasons.append(QStringLiteral("count:Presence"));
            return nullptr;
        }
        if (!parseResults({parts[1], parts[2]}, "Presence", svars, depth, reasons, *node)) {
            return nullptr;
        }
        node->kind = Node::Presence;
        node->selector = ValidSelector::parse(parts[0].mid(9));
        return node;
    }
    if ((keyword.startsWith(QLatin1String("Devotion")) || keyword.startsWith(QLatin1String("Chroma."))) &&
        arg.isEmpty()) {
        // `Count$Devotion.Blue`, `Count$DevotionDual.White.Black`; `Count$Chroma.White` counts the same symbols.
        const QStringList words = keyword.split(QLatin1Char('.'));
        const bool dual = words[0] == QLatin1String("DevotionDual");
        if ((words[0] != QLatin1String("Devotion") && words[0] != QLatin1String("Chroma") && !dual) ||
            words.size() != (dual ? 3 : 2)) {
            reasons.append(QStringLiteral("count:") + keyword.section(QLatin1Char('.'), 0, 0));
            return nullptr;
        }
        if (!dual && words.size() == 2 && words[1] == QLatin1String("Chosen")) {
            // `Count$Devotion.Chosen`: the colour the source permanent chose (ChooseColor); read when evaluated.
            node->kind = Node::Devotion;
            node->devotionBonus = words[0] != QLatin1String("Chroma");
            node->devotionChosen = true;
            node->selector = ValidSelector::parse(QStringLiteral("Permanent.YouCtrl"));
            return node;
        }
        for (int i = 1; i < words.size(); ++i) {
            static const QMap<QString, QChar> letters = {
                {"White", 'W'}, {"Blue", 'U'}, {"Black", 'B'}, {"Red", 'R'}, {"Green", 'G'}};
            if (!letters.contains(words[i])) {
                reasons.append(QStringLiteral("count:") + keyword);
                return nullptr;
            }
            node->devotionColors.append(letters.value(words[i]));
        }
        node->kind = Node::Devotion;
        node->devotionBonus = words[0] != QLatin1String("Chroma");
        node->selector = ValidSelector::parse(QStringLiteral("Permanent.YouCtrl"));
        return node;
    }
    if (keyword == QLatin1String("TotalValue") && !arg.isEmpty()) {
        // `Count$TotalValue Bushido`: the summed values of one keyword on the card, read from its keyword list.
        node->kind = Node::ListProp;
        node->listName = QStringLiteral("Source");
        node->listProp = QStringLiteral("KeywordValue");
        node->keywordName = arg;
        return node;
    }
    if (keyword == QLatin1String("CardNumColors") && arg.isEmpty()) {
        node->kind = Node::ListProp;
        node->listName = QStringLiteral("Source");
        node->listProp = QStringLiteral("CardNumColors");
        return node;
    }
    if (keyword.startsWith(QLatin1String("ChromaSource.")) && arg.isEmpty()) {
        static const QMap<QString, QString> letters = {
            {"White", "W"}, {"Blue", "U"}, {"Black", "B"}, {"Red", "R"}, {"Green", "G"}};
        const QString letter = letters.value(keyword.mid(13));
        if (letter.isEmpty()) {
            reasons.append(QStringLiteral("count:") + keyword);
            return nullptr;
        }
        node->kind = Node::ListProp;
        node->listName = QStringLiteral("Source");
        node->listProp = QStringLiteral("ChromaSource");
        node->devotionColors = letter;
        return node;
    }
    if (keyword == QLatin1String("CardManaCost") && arg.isEmpty()) {
        // `Count$CardManaCost`: the mana value of the card the count is read from (the source, or the affected card
        // of a per-card static).
        node->kind = Node::ListProp;
        node->listName = QStringLiteral("Source");
        node->listProp = QStringLiteral("CardManaCost");
        return node;
    }
    if (keyword == QLatin1String("CardPower") && arg.isEmpty()) {
        node->kind = Node::SourcePower;
        return node;
    }
    if (keyword == QLatin1String("CardToughness") && arg.isEmpty()) {
        node->kind = Node::SourceToughness;
        return node;
    }
    if (keyword == QLatin1String("RememberedSize") && arg.isEmpty()) {
        node->kind = Node::ListProp;
        node->listName = QStringLiteral("Remembered");
        node->listProp = QStringLiteral("Amount");
        // Forge's RememberedSize is the whole remembered set, players included.
        node->countsRememberedPlayers = true;
        return node;
    }
    if (keyword == QLatin1String("ImprintedSize") && arg.isEmpty()) {
        node->kind = Node::ListProp;
        node->listName = QStringLiteral("Imprinted");
        node->listProp = QStringLiteral("Amount");
        return node;
    }
    // `Count$TriggerRememberAmount` is how a DelayedTrigger | RememberNumber$ True chain reads the number it carries.
    if ((keyword == QLatin1String("RememberedNumber") || keyword == QLatin1String("TriggerRememberAmount")) &&
        arg.isEmpty()) {
        // The number an earlier link remembered (a Counter's RememberCounteredCMC$, or a delayed trigger's
        // RememberNumber$): read only when one was recorded, never guessed from the remembered cards.
        node->kind = Node::ListProp;
        node->listName = QStringLiteral("Remembered");
        node->listProp = QStringLiteral("Number");
        return node;
    }
    if (keyword == QLatin1String("CardsInYourHand") && arg.isEmpty()) {
        node->kind = Node::YourHand;
        return node;
    }
    if (keyword.startsWith(QLatin1String("CardCounters.")) && arg.isEmpty()) {
        node->kind = Node::SourceCounters;
        node->counterType = keyword.mid(13).trimmed().toUpper();
        if (node->counterType.isEmpty()) {
            reasons.append(QStringLiteral("count:CardCounters"));
            return nullptr;
        }
        return node;
    }
    if (keyword == QLatin1String("TimesKicked") && arg.isEmpty()) {
        node->kind = Node::TimesKicked;
        return node;
    }
    if (keyword == QLatin1String("TimesCostRepeated") && arg.isEmpty()) {
        node->kind = Node::TimesCostRepeated;
        return node;
    }
    if (keyword.startsWith(QLatin1String("AnnouncedNumber.")) && arg.isEmpty()) {
        bool ok = false;
        node->kind = Node::AnnouncedNumber;
        node->number = keyword.mid(16).toInt(&ok);
        if (ok && node->number >= 0) {
            return node;
        }
        reasons.append(QStringLiteral("count:AnnouncedNumber"));
        return nullptr;
    }
    if (keyword == QLatin1String("TimesMutated") && arg.isEmpty()) {
        node->kind = Node::TimesMutated;
        return node;
    }
    if (keyword.startsWith(QLatin1String("AltCost.")) && arg.isEmpty()) {
        // CS3: Count$AltCost.<if an alternative cost was paid>.<if not>
        if (!parseResults(keyword.mid(8).split(QLatin1Char('.')), "AltCost", svars, depth, reasons, *node)) {
            return nullptr;
        }
        node->kind = Node::AltCostPaid;
        return node;
    }
    if (keyword.startsWith(QLatin1String("Madness.")) && arg.isEmpty()) {
        // Count$Madness.<if the madness cost was paid>.<if not>
        if (!parseResults(keyword.mid(8).split(QLatin1Char('.')), "Madness", svars, depth, reasons, *node)) {
            return nullptr;
        }
        node->kind = Node::Madness;
        return node;
    }
    if (keyword.startsWith(QLatin1String("EachSpentToCast.")) && arg.isEmpty()) {
        // CS3: Count$EachSpentToCast.<W|U|B|R|G|C>: how much mana of that type was spent to cast it
        const int color = QStringLiteral("WUBRGC").indexOf(keyword.mid(16));
        if (keyword.mid(16).size() != 1 || color < 0) {
            reasons.append(QStringLiteral("count:EachSpentToCast"));
            return nullptr;
        }
        node->kind = Node::EachSpentToCast;
        node->number = color;
        return node;
    }
    if (keyword == QLatin1String("ManaColorsPaid") && arg.isEmpty()) {
        node->kind = Node::ManaSpentColors; // CS3: how many colours of mana were spent, as Converge counts them
        return node;
    }
    if ((keyword == QLatin1String("CastTotalManaSpent") || keyword == QLatin1String("TotalManaSpent")) &&
        !arg.isEmpty()) {
        // CS9: the mana of one source kind spent to cast it, read from the provenance record (CS8).
        static const QStringList kinds = {"Treasure", "Artifact", "Creature", "Snow", "Cave", "Desert"};
        const int fact = kinds.indexOf(arg);
        if (fact < 0) {
            reasons.append(QStringLiteral("count:CastTotalManaSpent.") + arg);
            return nullptr;
        }
        node->kind = Node::ManaSpentFrom;
        node->number = fact;
        return node;
    }
    if ((keyword == QLatin1String("Converge") || keyword == QLatin1String("CastTotalManaSpent")) && arg.isEmpty()) {
        // K-TAIL: the colours of mana / the mana spent to cast it, as CostPayer recorded; unknown for a manual cast.
        node->kind = keyword == QLatin1String("Converge") ? Node::ManaSpentColors : Node::ManaSpentTotal;
        return node;
    }
    if (keyword.startsWith(QLatin1String("PromisedGift.")) && arg.isEmpty()) {
        // Count$PromisedGift.<if promised>.<if not>
        if (!parseResults(keyword.mid(13).split(QLatin1Char('.')), "PromisedGift", svars, depth, reasons, *node)) {
            return nullptr;
        }
        node->kind = Node::PromisedGift;
        return node;
    }
    if (keyword.startsWith(QLatin1String("OptionalGenericCostPaid.")) && arg.isEmpty()) {
        // STATIC-OPTIONAL-COST: Count$OptionalGenericCostPaid.<if paid>.<if not>
        if (!parseResults(keyword.mid(24).split(QLatin1Char('.')), "OptionalGenericCostPaid", svars, depth, reasons,
                          *node)) {
            return nullptr;
        }
        node->kind = Node::OptionalCostPaid;
        return node;
    }
    if ((keyword.startsWith(QLatin1String("Bargained.")) || keyword.startsWith(QLatin1String("Bargain."))) &&
        arg.isEmpty()) {
        // KW-BARGAIN: Count$Bargained.<if bargained>.<if not>, also spelled Count$Bargain.
        if (!parseResults(keyword.section(QLatin1Char('.'), 1).split(QLatin1Char('.')), "Bargained", svars, depth,
                          reasons, *node)) {
            return nullptr;
        }
        node->kind = Node::Bargained;
        return node;
    }
    if (keyword.startsWith(QLatin1String("Foretold.")) && arg.isEmpty()) {
        // KW-FORETELL: Count$Foretold.<if foretold>.<if not>
        if (!parseResults(keyword.mid(9).split(QLatin1Char('.')), "Foretold", svars, depth, reasons, *node)) {
            return nullptr;
        }
        node->kind = Node::Foretold;
        return node;
    }
    if (keyword.startsWith(QLatin1String("MaxSpeed.")) && arg.isEmpty()) {
        // Count$MaxSpeed.<at max speed>.<otherwise>
        if (!parseResults(keyword.mid(9).split(QLatin1Char('.')), "MaxSpeed", svars, depth, reasons, *node)) {
            return nullptr;
        }
        node->kind = Node::MaxSpeed;
        return node;
    }
    if (keyword == QLatin1String("IsPrime") && !arg.isEmpty()) {
        // Count$IsPrime <N>.<if prime>.<if not>: N is a number or an SVar name
        const QStringList words = arg.split(QLatin1Char('.'));
        int operand = 0;
        std::shared_ptr<const Node> ref;
        if (words.size() != 3 || !parseResult(words[0], svars, depth, reasons, operand, ref) ||
            !parseResults(words.mid(1), "IsPrime", svars, depth, reasons, *node)) {
            if (reasons.isEmpty()) {
                reasons.append(QStringLiteral("count:IsPrime"));
            }
            return nullptr;
        }
        node->kind = Node::IsPrime;
        node->number = operand;
        node->ref = ref;
        return node;
    }
    if (keyword.startsWith(QLatin1String("Kicked.")) && arg.isEmpty()) {
        // Count$Kicked.<if kicked>.<if not>
        if (!parseResults(keyword.mid(7).split(QLatin1Char('.')), "Kicked", svars, depth, reasons, *node)) {
            return nullptr;
        }
        node->kind = Node::Kicked;
        return node;
    }
    if (keyword.startsWith(QLatin1String("Adamant.")) && arg.isEmpty()) {
        // Count$Adamant.<Color|Any>.<if adamant>.<if not>
        static const QStringList colorOrder = {"White", "Blue", "Black", "Red", "Green", "Colorless"};
        const QStringList words = keyword.mid(8).split(QLatin1Char('.'));
        const bool anyColor = words[0] == QLatin1String("Any");
        const int color = anyColor ? -1 : static_cast<int>(colorOrder.indexOf(words[0]));
        if ((!anyColor && color < 0) || !parseResults(words.mid(1), "Adamant", svars, depth, reasons, *node)) {
            if (!anyColor && color < 0) {
                reasons.append(QStringLiteral("count:Adamant"));
            }
            return nullptr;
        }
        node->kind = Node::Adamant;
        node->number = color;
        node->cmpN = 3;
        return node;
    }
    if (keyword.startsWith(QLatin1String("Adamant_")) && arg.isEmpty()) {
        // Count$Adamant_<N>.<Color>.<if so>.<if not> (also under CastSA>): at least N mana of that colour was spent
        static const QStringList colorOrder = {"White", "Blue", "Black", "Red", "Green", "Colorless"};
        const QStringList words = keyword.mid(8).split(QLatin1Char('.'));
        bool okMin = false;
        const int minimum = words.value(0).toInt(&okMin);
        const int color = words.size() > 1 ? static_cast<int>(colorOrder.indexOf(words[1])) : -1;
        if (!okMin || minimum < 1 || color < 0 ||
            !parseResults(words.mid(2), "Adamant", svars, depth, reasons, *node)) {
            if (reasons.isEmpty()) {
                reasons.append(QStringLiteral("count:Adamant"));
            }
            return nullptr;
        }
        node->kind = Node::Adamant;
        node->number = color;
        node->cmpN = minimum;
        return node;
    }
    if (keyword == QLatin1String("xColorPaid")) {
        // Count$xColorPaid <C>: the share of X paid with one colour; unknown unless the server could settle it.
        const int color = QStringLiteral("WUBRGC").indexOf(arg.trimmed());
        if (arg.trimmed().size() != 1 || color < 0) {
            reasons.append(QStringLiteral("count:xColorPaid"));
            return nullptr;
        }
        node->kind = Node::XColorPaid;
        node->number = color;
        return node;
    }
    if (keyword == QLatin1String("xPaid") && arg.isEmpty()) {
        node->kind = Node::XPaid; // the X the server recorded when it charged the cost; unknown otherwise
        return node;
    }
    if (keyword == QLatin1String("ChosenNumber") && arg.isEmpty()) {
        node->kind = Node::ChosenNumber; // the number a ChooseNumber link of this resolve picked; unknown otherwise
        return node;
    }
    if (keyword == QLatin1String("LifeYouGainedThisTurn") && arg.isEmpty()) {
        node->kind = Node::HistoryLifeGained;
        return node;
    }
    if (keyword == QLatin1String("LifeYourTeamGainedThisTurn") && arg.isEmpty()) {
        node->kind = Node::HistoryLifeGained; // no team formats: your team is you
        return node;
    }
    if (keyword == QLatin1String("LifeOppsLostThisTurn") && arg.isEmpty()) {
        node->kind = Node::HistoryOppLifeLost;
        return node;
    }
    if (keyword == QLatin1String("LifeYouLostThisTurn") && arg.isEmpty()) {
        node->kind = Node::HistoryLifeLost;
        return node;
    }
    if (keyword == QLatin1String("NonCombatDamageThisTurn")) {
        // `Count$NonCombatDamageThisTurn Card.Red+YouCtrl Any`: the sources, then what was damaged. The history does
        // not keep the damaged side, so only `Any` is counted.
        const QStringList parts = arg.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (parts.size() != 2 || parts.at(1) != QLatin1String("Any")) {
            reasons.append(QStringLiteral("count:NonCombatDamageThisTurn"));
            return nullptr;
        }
        node->kind = Node::HistoryNonCombatDamage;
        if (!parseCountSelector(parts.at(0), false, *node, reasons)) {
            return nullptr;
        }
        return node;
    }
    if (keyword == QLatin1String("CountersAddedThisTurn")) {
        // `Count$CountersAddedThisTurn P1P1 You Creature.YouCtrl`: the kind, who put them, on what.
        const QStringList parts = arg.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (parts.size() != 3 || (parts.at(1) != QLatin1String("You") && parts.at(1) != QLatin1String("Player"))) {
            reasons.append(QStringLiteral("count:CountersAddedThisTurn"));
            return nullptr;
        }
        node->kind = Node::HistoryCounters;
        node->listProp = parts.at(0) == QLatin1String("Any") ? parts.at(0) : parts.at(0).toUpper();
        node->listName = parts.at(1);
        node->needsSource = parts.at(2).contains(QLatin1String("Self")) || parts.at(2).contains(QLatin1String("Other"));
        if (!parseCountSelector(parts.at(2), false, *node, reasons)) {
            return nullptr;
        }
        return node;
    }
    if (keyword == QLatin1String("CountersRemovedThisTurn")) {
        // `Count$CountersRemovedThisTurn ENERGY You`: the kind, then whose counters were taken off (PaidEnergy).
        const QStringList parts = arg.split(QLatin1Char(' '), Qt::SkipEmptyParts);
        if (parts.size() != 2 || (parts.at(1) != QLatin1String("You") && parts.at(1) != QLatin1String("Player"))) {
            reasons.append(QStringLiteral("count:CountersRemovedThisTurn"));
            return nullptr;
        }
        node->kind = Node::HistoryRemovedCounters;
        node->listProp = playerCounterKey(parts.at(0)).toUpper();
        node->listName = parts.at(1);
        return node;
    }
    if (keyword == QLatin1String("MaxCombatDamageThisTurn") && arg.isEmpty()) {
        // The most combat damage any one player was dealt this turn ("if a player was dealt 6 or more").
        node->kind = Node::HistoryDamageTaken;
        node->listName = QStringLiteral("MaxAny");
        node->listProp = QStringLiteral("Combat");
        return node;
    }
    if (keyword == QLatin1String("MaxOppDamageThisTurn") && arg.isEmpty()) {
        node->kind = Node::HistoryDamageTaken;
        node->listName = QStringLiteral("MaxOpp");
        return node;
    }
    if ((keyword == QLatin1String("TotalDamageDoneByThisTurn") ||
         keyword == QLatin1String("TotalDamageReceivedThisTurn")) &&
        arg.isEmpty()) {
        node->kind = Node::HistorySourceDamage;
        node->listProp =
            keyword.contains(QLatin1String("DoneBy")) ? QStringLiteral("DoneBy") : QStringLiteral("Received");
        return node;
    }
    if (keyword == QLatin1String("DamageThisTurn") || keyword == QLatin1String("NumDamageThisTurn") ||
        keyword == QLatin1String("NumCombatDamageThisTurn")) {
        // `Count$DamageThisTurn <source> <damaged>`: the damage one side dealt to the other this turn, and the same
        // for the number of different sources (`NumDamageThisTurn`, combat damage only for `NumCombatDamageThisTurn`).
        const QString all = arg.trimmed();
        const int space = all.indexOf(QLatin1Char(' '));
        if (space <= 0 || !parseCountSelector(withNamedSpaces(all.left(space)), false, *node, reasons) ||
            !parseDamageRecipient(all.mid(space + 1).trimmed(), *node, reasons)) {
            if (reasons.isEmpty()) {
                reasons.append(QStringLiteral("count:") + keyword);
            }
            return nullptr;
        }
        node->kind = keyword == QLatin1String("DamageThisTurn") ? Node::HistoryDamageSum : Node::HistoryDamageSources;
        node->hasSourceSelector = true;
        if (keyword == QLatin1String("NumCombatDamageThisTurn")) {
            node->listProp = QStringLiteral("Combat");
        }
        return node;
    }
    if (keyword == QLatin1String("TotalDamageThisTurn")) {
        // `Count$TotalDamageThisTurn <source>`: all damage to this card from matching sources this turn (it is read
        // after the card died, so only the object identity decides).
        node->kind = Node::HistoryDamageToSelf;
        node->listName = QStringLiteral("Source");
        if (!arg.isEmpty()) {
            if (!parseCountSelector(withNamedSpaces(arg), false, *node, reasons)) {
                reasons.append(QStringLiteral("count:TotalDamageThisTurn"));
                return nullptr;
            }
            node->hasSourceSelector = true;
        }
        return node;
    }
    if (keyword == QLatin1String("SingleMaxDamageThisTurn") && arg.isEmpty()) {
        // The greatest amount of damage one source dealt at once this turn.
        node->kind = Node::HistoryDamageMax;
        return node;
    }
    if (keyword == QLatin1String("LeftGraveyardThisTurn") && !arg.isEmpty()) {
        // `Count$LeftGraveyardThisTurn Card.YouOwn`: every card that moved out of a graveyard this turn.
        node->kind = Node::HistoryLeftGrave;
        if (!parseCountSelector(arg, true, *node, reasons)) {
            return nullptr;
        }
        return node;
    }
    static const QRegularExpression ownCounters{QStringLiteral("^YourCounters([A-Za-z]+)$")};
    if (const auto own = ownCounters.match(keyword);
        own.hasMatch() && arg.isEmpty() && own.captured(1) != QLatin1String("Life")) {
        // Any player counter kind (poison, energy, experience, ticket, rad, ...): the server lists the
        // counters it keeps for players, and a kind a player doesn't have is 0.
        node->kind = Node::PlayerStat;
        node->listName = QStringLiteral("You");
        node->cmpOp = QStringLiteral("Highest");
        node->listProp = QStringLiteral("Counters.") + own.captured(1);
        return node;
    }
    // Only the size of a library is known.
    if (keyword == QLatin1String("ValidLibrary") && arg == QLatin1String("Card.YouOwn")) {
        node->kind = Node::PlayerStat;
        node->listName = QStringLiteral("You");
        node->cmpOp = QStringLiteral("Highest");
        node->listProp = QStringLiteral("CardsInLibrary");
        return node;
    }
    // `Count$ValidLibrary Card`: Forge counts every player's library, so it is the sum of the library sizes.
    if (keyword == QLatin1String("ValidLibrary") && arg == QLatin1String("Card")) {
        node->kind = Node::PlayerStat;
        node->listName = QStringLiteral("Players");
        node->cmpOp = QStringLiteral("Sum");
        node->listProp = QStringLiteral("CardsInLibrary");
        return node;
    }
    // The targeted player's library: the server reads its size for `TargetedPlayer$CardsInLibrary`, so the same
    // owner-limited selector answers it for `ValidLibrary`.
    if (keyword == QLatin1String("ValidLibrary") && arg == QLatin1String("Card.TargetedPlayerOwn")) {
        node->kind = Node::TargetHand;
        node->listProp = QStringLiteral("Library");
        return node;
    }
    // CHANGEZONE-NUM: any other selector looks inside the caster's own library, which the server lists for the caster
    // only when an expression needs it.
    if (keyword == QLatin1String("ValidLibrary")) {
        // `<sel>$GreatestCardManaCost` (also CardPower, CardToughness): the largest value, not the number of cards.
        QString librarySelector = arg;
        const int greatestAt = arg.indexOf(QLatin1String("$Greatest"));
        if (greatestAt >= 0) {
            const QString stat = arg.mid(greatestAt + 9).trimmed();
            static const QStringList stats = {"CardPower", "CardToughness", "CardManaCost"};
            if (!stats.contains(stat)) {
                reasons.append(QStringLiteral("valid:") + arg.mid(greatestAt));
                return nullptr;
            }
            node->greatest = stat;
            librarySelector = arg.left(greatestAt).trimmed();
        }
        if (!librarySelector.isEmpty() && selectorLimitedToCaster(librarySelector) &&
            parseCountSelector(librarySelector, true, *node, reasons, &svars, depth)) {
            node->kind = Node::LibraryCards;
            return node;
        }
        if (reasons.isEmpty()) {
            reasons.append(QStringLiteral("count:ValidLibrary"));
        }
        return nullptr;
    }
    static const QRegularExpression monarchForm{QStringLiteral("^Monarch\\.(\\d+)\\.(\\d+)$")};
    if (const auto crown = monarchForm.match(keyword); crown.hasMatch() && arg.isEmpty()) {
        node->kind = Node::Monarch;
        node->number = crown.captured(1).toInt();
        node->number2 = crown.captured(2).toInt();
        return node;
    }
    static const QRegularExpression initiativeForm{QStringLiteral("^Initiative\\.(\\d+)\\.(\\d+)$")};
    if (const auto hold = initiativeForm.match(keyword); hold.hasMatch() && arg.isEmpty()) {
        node->kind = Node::Initiative;
        node->number = hold.captured(1).toInt();
        node->number2 = hold.captured(2).toInt();
        return node;
    }
    static const QRegularExpression urzaForm{QStringLiteral("^UrzaLands\\.(\\d+)\\.(\\d+)$")};
    if (const auto tron = urzaForm.match(keyword); tron.hasMatch() && arg.isEmpty()) {
        node->kind = Node::UrzaLands;
        node->number = tron.captured(1).toInt();
        node->number2 = tron.captured(2).toInt();
        return node;
    }
    static const QRegularExpression blessingForm{QStringLiteral("^Blessing\\.(\\d+)\\.(\\d+)$")};
    if (const auto city = blessingForm.match(keyword); city.hasMatch() && arg.isEmpty()) {
        node->kind = Node::Blessing;
        node->number = city.captured(1).toInt();
        node->number2 = city.captured(2).toInt();
        return node;
    }
    static const QRegularExpression crimeForm{QStringLiteral("^CommittedCrimeThisTurn\\.(\\d+)\\.(\\d+)$")};
    if (const auto crime = crimeForm.match(keyword); crime.hasMatch() && arg.isEmpty()) {
        node->kind = Node::HistoryCrime;
        node->number = crime.captured(1).toInt();
        node->number2 = crime.captured(2).toInt();
        return node;
    }
    if (keyword.startsWith(QLatin1String("Void.")) && arg.isEmpty()) {
        // Count$Void.<if void>.<if not>: void is a nonland permanent leaving the battlefield or a spell being warped.
        const QStringList amounts = keyword.mid(5).split(QLatin1Char('.'));
        bool okA = false;
        bool okB = false;
        const int a = amounts.size() == 2 ? amounts[0].toInt(&okA) : 0;
        const int b = amounts.size() == 2 ? amounts[1].toInt(&okB) : 0;
        if (!okA || !okB) {
            reasons.append(QStringLiteral("count:Void"));
            return nullptr;
        }
        node->kind = Node::HistoryVoid;
        node->number = a;
        node->number2 = b;
        node->selector = ValidSelector::parse(QStringLiteral("Permanent.nonLand"));
        return node;
    }
    if (keyword == QLatin1String("YouDrewLastTurn") && arg.isEmpty()) {
        node->kind = Node::HistoryPlayerSum;
        node->listName = QStringLiteral("PropertyYou");
        node->listProp = QStringLiteral("DrewLastTurn");
        return node;
    }
    if (keyword == QLatin1String("YouDrewThisTurn") && arg.isEmpty()) {
        node->kind = Node::HistoryDrew;
        return node;
    }
    if (keyword == QLatin1String("YouSurveilThisTurn") && arg.isEmpty()) {
        node->kind = Node::HistorySurveilled;
        return node;
    }
    if (keyword == QLatin1String("AbilityYouCtrl") && !arg.isEmpty()) {
        node->kind = Node::AbilityYouCtrl;
        for (const QString &name : arg.split(QLatin1Char(','), Qt::SkipEmptyParts)) {
            if (!node->abilityNames.contains(name.trimmed(), Qt::CaseInsensitive)) {
                node->abilityNames.append(name.trimmed());
            }
        }
        return node;
    }
    if (keyword == QLatin1String("BloodthirstAmount") && arg.isEmpty()) {
        node->kind = Node::HistoryDamageTaken; // damage dealt to your opponents this turn
        node->listName = QStringLiteral("OppTotal");
        return node;
    }
    if (keyword == QLatin1String("CardBasePower") && arg.isEmpty()) {
        node->kind = Node::ListProp;
        node->listName = QStringLiteral("Source");
        node->listProp = QStringLiteral("CardBasePower");
        return node;
    }
    if (keyword == QLatin1String("YouScryThisTurn") && arg.isEmpty()) {
        node->kind = Node::HistoryScried;
        return node;
    }
    if ((keyword == QLatin1String("SearchedLibrary") || keyword == QLatin1String("SearchedLibrary.Opponent") ||
         keyword == QLatin1String("SearchedLibrary.You") || keyword == QLatin1String("SearchedLibrary.Player")) &&
        arg.isEmpty()) {
        // `Count$SearchedLibrary[.Opponent]`: libraries searched this turn. Bare counts every player, `.You` the
        // viewer, `.Opponent` the other players, `.Player` everyone.
        node->kind = Node::HistorySearchedLibrary;
        node->listName = keyword.section(QLatin1Char('.'), 1);
        return node;
    }
    if (keyword == QLatin1String("AttackersDeclared") && arg.isEmpty()) {
        node->kind = Node::HistoryAttackers;
        return node;
    }
    if (keyword == QLatin1String("CreaturesAttackedThisTurn")) {
        // `Count$CreaturesAttackedThisTurn <selector>`: the creatures declared as attackers this turn matching it.
        if (arg.isEmpty() || !parseCountSelector(arg, false, *node, reasons)) {
            if (reasons.isEmpty()) {
                reasons.append(QStringLiteral("count:CreaturesAttackedThisTurn"));
            }
            return nullptr;
        }
        node->kind = Node::HistoryAttackerList;
        return node;
    }
    if (keyword == QLatin1String("CardNumAttacksThisTurn") && arg.isEmpty()) {
        // A per-affected-card amount (AffectedX): how often this card attacked this turn.
        node->kind = Node::SourceAttacksThisTurn;
        return node;
    }
    if (keyword == QLatin1String("FinishedEndOfTurnsThisTurn") && arg.isEmpty()) {
        // End steps already finished this turn (Y'shtola Rhul: "if it's the first end step of the turn").
        node->kind = Node::FinishedEndStepsThisTurn;
        return node;
    }
    if (keyword == QLatin1String("RegeneratedThisTurn") && arg.isEmpty()) {
        // How often the source permanent has regenerated this turn (Spiny Starfish).
        node->kind = Node::SourceRegeneratedThisTurn;
        return node;
    }
    if (keyword == QLatin1String("TopOfLibraryCMC") && arg.isEmpty()) {
        // The mana value of the top card of your library; the server lists the library only when an expression needs
        // it (usesLibraryCards).
        node->kind = Node::TopOfLibraryCmc;
        return node;
    }
    if (keyword.startsWith(QLatin1String("ManaPool:")) && arg.isEmpty()) {
        // Count$ManaPool:All / Count$ManaPool:green: the mana in the caster's pool, all types or one of them.
        const QString type = keyword.mid(9).trimmed();
        int index = -1;
        if (type.compare(QLatin1String("All"), Qt::CaseInsensitive) != 0) {
            static const QStringList names = {QStringLiteral("white"), QStringLiteral("blue"),
                                              QStringLiteral("black"), QStringLiteral("red"),
                                              QStringLiteral("green"), QStringLiteral("colorless")};
            index = names.indexOf(type.toLower());
            if (index < 0 && type.size() == 1) {
                index = QStringLiteral("WUBRGC").indexOf(type.toUpper());
            }
            if (index < 0) {
                reasons.append(QStringLiteral("count:ManaPool:") + type);
                return nullptr;
            }
        }
        node->kind = Node::ManaPoolAmount;
        node->number = index;
        return node;
    }
    if (keyword.startsWith(QLatin1String("Teamwork.")) && arg.isEmpty()) {
        // Count$Teamwork.<if the spell was cast using teamwork>.<if not>: either result may name an SVar.
        if (!parseResults(keyword.mid(9).split(QLatin1Char('.')), "Teamwork", svars, depth, reasons, *node)) {
            return nullptr;
        }
        node->kind = Node::TeamworkPaid;
        return node;
    }
    if (keyword == QLatin1String("ResolvedThisTurn") && arg.isEmpty()) {
        node->kind = Node::ResolvedThisTurn;
        return node;
    }
    if (keyword == QLatin1String("Party") && arg.isEmpty()) {
        node->kind = Node::Party;
        return node;
    }
    if (keyword.startsWith(QLatin1String("wasCastFromGraveyard.")) && arg.isEmpty()) {
        // Count$wasCastFromGraveyard.<if so>.<if not>; either result may name an SVar.
        const QStringList amounts = keyword.section(QLatin1Char('.'), 1).split(QLatin1Char('.'));
        if (!parseResults(amounts, "wasCastFromGraveyard", svars, depth, reasons, *node)) {
            return nullptr;
        }
        node->kind = Node::CastFromGraveyard;
        return node;
    }
    // CS4: the same two-way count for the other cast facts.
    for (const auto &[name, kind] : {std::pair{"wasCastFromExile", Node::CastFromExile},
                                     std::pair{"wasCastFromYourLibrary", Node::CastFromLibrary},
                                     std::pair{"IfCastInOwnMainPhase", Node::CastOwnMainPhase}}) {
        if (keyword.startsWith(QLatin1String(name) + QLatin1Char('.')) && arg.isEmpty()) {
            const QStringList amounts = keyword.section(QLatin1Char('.'), 1).split(QLatin1Char('.'));
            if (!parseResults(amounts, name, svars, depth, reasons, *node)) {
                return nullptr;
            }
            node->kind = kind;
            return node;
        }
    }
    if (keyword == QLatin1String("YouCastThisGame") && arg.isEmpty()) {
        node->kind = Node::YouCastThisGame;
        return node;
    }
    if ((keyword == QLatin1String("TotalCommanderCastFromCommandZone") ||
         keyword == QLatin1String("CommanderCastFromCommandZone")) &&
        arg.isEmpty()) {
        // How often the commander was cast from the command zone this game (the `AffectedX` form reads the same).
        node->kind = Node::CommanderCasts;
        return node;
    }
    for (const char *name : {"wasCastFromYourHandByYou.", "wasCastFromYourHand.", "Revolt."}) {
        const QString prefix = QLatin1String(name);
        if (keyword.startsWith(prefix) && arg.isEmpty()) {
            // Count$<name>.<if so>.<if not>
            const QStringList amounts = keyword.mid(prefix.size()).split(QLatin1Char('.'));
            bool okA = false;
            bool okB = false;
            const int a = amounts.size() == 2 ? amounts[0].toInt(&okA) : 0;
            const int b = amounts.size() == 2 ? amounts[1].toInt(&okB) : 0;
            if (!okA || !okB) {
                reasons.append(QStringLiteral("count:") + prefix.chopped(1));
                return nullptr;
            }
            const bool revolt = prefix == QLatin1String("Revolt.");
            node->kind = revolt ? Node::HistoryRevolt : Node::CastFromHand;
            node->number = a;
            node->number2 = b;
            if (revolt) {
                node->selector = ValidSelector::parse(QStringLiteral("Card.YouCtrl"));
            }
            return node;
        }
    }
    if (arg.isEmpty() && parseStateCondition(keyword, svars, depth, reasons, *node)) {
        return node->ref ? node : nullptr;
    }
    if (keyword.startsWith(QLatin1String("Morbid.")) && arg.isEmpty()) {
        // Count$Morbid.<if a creature died this turn>.<if not>
        const QStringList amounts = keyword.mid(7).split(QLatin1Char('.'));
        bool okA = false;
        bool okB = false;
        const int a = amounts.size() == 2 ? amounts[0].toInt(&okA) : 0;
        const int b = amounts.size() == 2 ? amounts[1].toInt(&okB) : 0;
        if (!okA || !okB) {
            reasons.append(QStringLiteral("count:Morbid"));
            return nullptr;
        }
        node->kind = Node::HistoryMorbid;
        node->number = a;
        node->number2 = b;
        node->selector = ValidSelector::parse(QStringLiteral("Creature"));
        return node;
    }
    if (keyword == QLatin1String("LeftBattlefieldThisTurn") && !arg.isEmpty()) {
        // Any move out of the battlefield, whatever the destination, matching the selector.
        node->kind = Node::HistoryEntered;
        node->fromZone = QStringLiteral("table");
        if (!parseCountSelector(arg, false, *node, reasons)) {
            return nullptr;
        }
        return node;
    }
    if (keyword.startsWith(QLatin1String("ThisTurnEntered_")) ||
        keyword.startsWith(QLatin1String("LastTurnEntered_"))) {
        // Count$ThisTurnEntered_<To>[_from_<From>]_<Valid>, and the same for the previous turn with LastTurnEntered_.
        const bool lastTurn = keyword.startsWith(QLatin1String("LastTurnEntered_"));
        static const QHash<QString, QString> zones = {
            {"Battlefield", "table"}, {"Graveyard", "grave"}, {"Hand", "hand"},      {"Library", "deck"},
            {"Exile", "rfg"},         {"Stack", "stack"},     {"Command", "command"}};
        const QStringList parts = keyword.mid(16).split(QLatin1Char('_'));
        const bool hasFrom = parts.size() >= 4 && parts[1] == QLatin1String("from");
        QString validText = parts.mid(hasFrom ? 3 : 1).join(QLatin1Char('_'));
        // The valid text is the rest of the parameter, spaces included (`Card.OwnedBy Targeted`).
        if (!arg.isEmpty()) {
            validText += QLatin1Char(' ') + arg;
        }
        if (parts[0] == QLatin1String("Battlefield") && !hasFrom) {
            // A token reaches the battlefield by being created, so `tokenCreated` is `token` among these entries.
            static const QRegularExpression created{QStringLiteral("(?<=[.+])tokenCreated\\b")};
            validText.replace(created, QStringLiteral("token"));
        }
        if (parts.size() < 2 || !zones.contains(parts[0]) || (hasFrom && !zones.contains(parts[2])) ||
            validText.isEmpty()) {
            reasons.append(lastTurn ? QStringLiteral("count:LastTurnEntered")
                                    : QStringLiteral("count:ThisTurnEntered"));
            return nullptr;
        }
        // A recorded move doesn't say whether the card is remembered now, so a count of the remembered ones (Werewolf
        // Ransacker) would always be 0.
        static const QRegularExpression rememberedOnly{QStringLiteral("(?<!!)\\bIsRemembered\\b")};
        if (validText.contains(rememberedOnly)) {
            reasons.append(QStringLiteral("count:ThisTurnEntered"));
            return nullptr;
        }
        node->kind = Node::HistoryEntered;
        node->lastTurn = lastTurn;
        node->toZone = zones.value(parts[0]);
        node->fromZone = hasFrom ? zones.value(parts[2]) : QString();
        if (!parseCountSelector(validText, false, *node, reasons)) {
            return nullptr;
        }
        return node;
    }
    // `ThisTurnCast_<Valid>` (the filter is the rest of the text, spaces included: `namedPeer Through Depths`) and its
    // `.ControlledBy TriggeredPlayer|TriggeredActivator` form: the caster is judged here, the rest by the spell filter.
    if (keyword.startsWith(QLatin1String("ThisTurnCast_"))) {
        QString filterText = keyword.mid(13);
        QString argText = arg;
        // `$CardTypes`: the distinct card types of the matching casts instead of their number (April O'Neil).
        for (QString *text : {&filterText, &argText}) {
            if (text->endsWith(QLatin1String("$CardTypes"))) {
                text->chop(10);
                node->cardTypes = true;
            }
            // `$GreatestCardManaCost`: the largest mana value among the matching casts (Rootha, Mastering the Moment).
            if (text->endsWith(QLatin1String("$GreatestCardManaCost")) ||
                *text == QLatin1String("GreatestCardManaCost")) {
                text->chop(21);
                node->castGreatestManaValue = true;
            }
        }
        bool theirCasts = false;
        bool activatorCasts = false;
        if ((filterText.endsWith(QLatin1String(".ControlledBy")) ||
             filterText.endsWith(QLatin1String("+ControlledBy"))) &&
            (argText == QLatin1String("TriggeredPlayer") || argText == QLatin1String("TriggeredActivator"))) {
            filterText.chop(13);
            theirCasts = argText == QLatin1String("TriggeredPlayer");
            activatorCasts = argText == QLatin1String("TriggeredActivator");
        } else if (!argText.isEmpty()) {
            filterText += QLatin1Char(' ') + argText;
        }
        node->kind = Node::HistoryCast;
        node->castByTriggeredPlayer = theirCasts;
        node->castByTriggeredActivator = activatorCasts;
        node->spellFilter = SpellFilter::parse(filterText);
        if (!node->spellFilter.isSupported()) {
            for (const QString &part : node->spellFilter.unsupported) {
                reasons.append(QStringLiteral("valid:") + part);
            }
            return nullptr;
        }
        return node;
    }
    // `CastSinceBeginningOfYourLastTurn_<Valid>`: the spells you cast since your own last turn began. Each player's
    // window is kept apart in the turn history, so it spans every turn since theirs.
    if (keyword.startsWith(QLatin1String("CastSinceBeginningOfYourLastTurn_"))) {
        QString filterText = keyword.mid(33);
        if (!arg.isEmpty()) {
            filterText += QLatin1Char(' ') + arg;
        }
        node->kind = Node::HistoryCast;
        node->sinceLastTurn = true;
        node->spellFilter = SpellFilter::parse(filterText);
        if (!node->spellFilter.isSupported()) {
            for (const QString &part : node->spellFilter.unsupported) {
                reasons.append(QStringLiteral("valid:") + part);
            }
            return nullptr;
        }
        return node;
    }
    // `ThisTurnActivated_Activated.<Valid>`: activated abilities this turn, matching the selector. The ability's own
    // words (`Loyalty`, `Cycling`) are read like ability words from the activation record.
    if (keyword.startsWith(QLatin1String("ThisTurnActivated_"))) {
        QString selText = keyword.mid(18).trimmed(); // "Activated.<selector>"
        if (selText == QLatin1String("Activated")) {
            selText.clear();
        } else if (selText.startsWith(QLatin1String("Activated."))) {
            selText = selText.mid(10);
        }
        if (!arg.isEmpty()) {
            selText += selText.isEmpty() ? arg : QLatin1Char(' ') + arg;
        }
        QStringList words = selText.split(QLatin1Char('+'));
        bool mapped = false;
        for (QString &word : words) {
            if (word == QLatin1String("Loyalty") || word == QLatin1String("Cycling") ||
                word == QLatin1String("Equip")) {
                // Equip is recorded by the activation (server_abilities noteActivation) like Loyalty and Cycling.
                word.prepend(QLatin1String("with"));
                mapped = true;
            } else if (word == QLatin1String("Exhaust") || word == QLatin1String("PowerUp") ||
                       word == QLatin1String("Unearth")) {
                // These activation kinds are not tracked by the activation record yet. Refuse them so they stay
                // manual instead of being silently misread as card types.
                reasons.append(QStringLiteral("count:ThisTurnActivated_Activated"));
                return nullptr;
            }
        }
        // A selector written with its properties first (`YouCtrl+inZoneGraveyard`) has no base of its own: the
        // first word would be read as a type. Card is the base of an activation's source.
        const QString &first = words.first();
        if (mapped || first.startsWith(QLatin1String("inZone")) || first.startsWith(QLatin1String("inRealZone")) ||
            first == QLatin1String("YouCtrl") || first == QLatin1String("OppCtrl")) {
            words.prepend(QStringLiteral("Card"));
        }
        selText = words.join(QLatin1Char('+'));
        if (selText.isEmpty()) {
            selText = QStringLiteral("Card");
        }
        if (!parseCountSelector(selText, false, *node, reasons)) {
            reasons.append(QStringLiteral("count:ThisTurnActivated_Activated"));
            return nullptr;
        }
        node->kind = Node::HistoryActivated;
        return node;
    }
    if (keyword == QLatin1String("YourLifeTotal") && arg.isEmpty()) {
        node->kind = Node::YourLife;
        return node;
    }
    if (keyword == QLatin1String("YourSpeed") && arg.isEmpty()) { // SPEED: 0 when the player has none
        node->kind = Node::YourSpeed;
        return node;
    }
    if (keyword == QLatin1String("MaxSameStoredRolls") && arg.isEmpty()) {
        node->kind = Node::MaxSameStoredRolls;
        return node;
    }
    if (keyword == QLatin1String("DistinctUnlockedDoors") && arg.isEmpty()) {
        node->kind = Node::DistinctUnlockedDoors;
        return node;
    }
    if (keyword == QLatin1String("Devoured")) {
        // The creatures the source devoured as it entered, optionally narrowed by a selector (`Count$Devoured
        // Card.Goblin`).
        node->kind = Node::ListProp;
        node->listName = QStringLiteral("Devoured");
        node->listProp = QStringLiteral("Amount");
        if (!arg.isEmpty()) {
            node->listFilter = ValidSelector::parse(arg);
            for (const QString &part : node->listFilter.unsupported) {
                reasons.append(QStringLiteral("valid:") + part);
            }
            if (!node->listFilter.unsupported.isEmpty()) {
                return nullptr;
            }
            node->hasListFilter = true;
        }
        return node;
    }
    if (keyword == QLatin1String("UnlockedDoors") && arg.isEmpty()) {
        node->kind = Node::UnlockedDoors;
        return node;
    }
    if (keyword == QLatin1String("YourTurns") && arg.isEmpty()) {
        node->kind = Node::YourTurns;
        return node;
    }
    if (keyword.startsWith(QLatin1String("Random.")) && arg.isEmpty()) {
        // Count$Random.<min>.<max>: a number in the range, rolled when the amount is read (`Count$Random.0.X`).
        if (!parseResults(keyword.mid(7).split(QLatin1Char('.')), "Random", svars, depth, reasons, *node)) {
            return nullptr;
        }
        node->kind = Node::Random;
        return node;
    }
    if ((keyword.startsWith(QLatin1String("StartingPlayer.")) || keyword.startsWith(QLatin1String("Night."))) &&
        arg.isEmpty()) {
        // Count$StartingPlayer.<if you took the first turn>.<if not> / Count$Night.<if night>.<if not>.
        const bool starting = keyword.startsWith(QLatin1String("StartingPlayer."));
        if (!parseResults(keyword.mid(starting ? 15 : 6).split(QLatin1Char('.')), starting ? "StartingPlayer" : "Night",
                          svars, depth, reasons, *node)) {
            return nullptr;
        }
        node->kind = starting ? Node::StartingPlayer : Node::Night;
        return node;
    }
    if (keyword.startsWith(QLatin1String("InOwnMainPhase.")) && arg.isEmpty()) {
        // Count$InOwnMainPhase.<if it is>.<if not>: the current phase is the caster's own main phase.
        if (!parseResults(keyword.mid(15).split(QLatin1Char('.')), "InOwnMainPhase", svars, depth, reasons, *node)) {
            return nullptr;
        }
        node->kind = Node::InOwnMainPhase;
        return node;
    }
    if (keyword == QLatin1String("YourStartingLife") && arg.isEmpty()) {
        node->kind = Node::StartingLife;
        return node;
    }
    if (keyword == QLatin1String("OppGreatestLifeTotal") && arg.isEmpty()) {
        // The greatest life total among the opponents (Forge's synonym of
        // `PlayerCountOpponents$HighestLifeTotal`).
        node->kind = Node::PlayerStat;
        node->listName = QStringLiteral("Opponents");
        node->listProp = QStringLiteral("LifeTotal");
        node->cmpOp = QStringLiteral("Highest");
        return node;
    }
    if (keyword == QLatin1String("Compare")) {
        // `Count$Compare Y GE1.5.3`: the SVar (or `X`) on the left, then the test and the two results. The right
        // side is a number or another SVar (`Count$Compare Opp GEMePlus.3.2`).
        static const QRegularExpression form{
            QStringLiteral("^(\\w+)\\s+(EQ|NE|GE|GT|LE|LT)(-?\\w+)\\.(-?\\w+)\\.(-?\\w+)$")};
        const QRegularExpressionMatch m = form.match(arg);
        if (!m.hasMatch()) {
            reasons.append(QStringLiteral("count:Compare"));
            return nullptr;
        }
        if (!svars.contains(m.captured(1))) {
            reasons.append(QStringLiteral("svar-missing:") + m.captured(1));
            return nullptr;
        }
        // `Z:Collected$Amount`: only "was evidence collected for this spell" is known (the answer to its own
        // OptionalCost prompt), so the one test read is `GE1`. The number of cards exiled stays unsupported.
        if (svars.value(m.captured(1)).trimmed() == QLatin1String("Collected$Amount") &&
            m.captured(2) == QLatin1String("GE") && m.captured(3) == QLatin1String("1")) {
            if (!parseResults({m.captured(4), m.captured(5)}, "Compare", svars, depth, reasons, *node)) {
                return nullptr;
            }
            node->kind = Node::OptionalCostPaid;
            return node;
        }
        node->ref = parseNode(svars.value(m.captured(1)), svars, depth + 1, reasons);
        if (!node->ref) {
            return nullptr;
        }
        node->kind = Node::Compare;
        node->cmpOp = m.captured(2);
        bool number = false;
        node->cmpN = m.captured(3).toInt(&number);
        if (!number) {
            if (!svars.contains(m.captured(3))) {
                reasons.append(QStringLiteral("svar-missing:") + m.captured(3));
                return nullptr;
            }
            node->cmpRef = parseNode(svars.value(m.captured(3)), svars, depth + 1, reasons);
            if (!node->cmpRef) {
                return nullptr;
            }
        }
        if (!parseResults({m.captured(4), m.captured(5)}, "Compare", svars, depth, reasons, *node)) {
            return nullptr;
        }
        return node;
    }
    if (keyword == QLatin1String("TotalOppPoisonCounters") && arg.isEmpty()) {
        node->kind = Node::OppPoison;
        return node;
    }
    if (keyword == QLatin1String("NumInAllHands")) {
        node->kind = Node::AllHands;
        return node;
    }
    if (keyword == QLatin1String("AFLifeLost") && arg.isEmpty()) {
        node->kind = Node::LifeLost;
        return node;
    }
    if (keyword == QLatin1String("Domain")) {
        node->kind = Node::Domain;
        return node;
    }
    if (keyword == QLatin1String("ValidHand")) {
        // GREATEST-HAND: `ValidHand <sel>$GreatestCardManaCost` is the largest mana value (power, toughness)
        // among the matching cards of the hand, not how many match. The hand is read card by card like any other
        // filtered hand count; the server lists it when the link itself reads it (a Discard picks from it).
        const int greatestAt = arg.indexOf(QLatin1String("$Greatest"));
        if (greatestAt >= 0) {
            const QString stat = arg.mid(greatestAt + 9).trimmed();
            const QString selectorText = arg.left(greatestAt).trimmed();
            static const QStringList stats = {"CardPower", "CardToughness", "CardManaCost"};
            if (!stats.contains(stat) || selectorText.isEmpty()) {
                reasons.append(QStringLiteral("valid:") + arg.mid(greatestAt));
                return nullptr;
            }
            if (selectorText.contains(QLatin1String("TargetedPlayerCtrl")) ||
                selectorText.contains(QLatin1String("TargetedPlayerOwn")) ||
                selectorText.contains(QLatin1String("ParentTarget"))) {
                node->targetHand = true;
            }
            if (!parseCountSelector(selectorText, true, *node, reasons)) {
                return nullptr;
            }
            node->kind = Node::HandCards;
            node->greatest = stat;
            return node;
        }
        // Only the size of a hand is known, so only selectors that don't look inside it.
        if (arg == QLatin1String("Card.YouOwn") || arg == QLatin1String("Card.YouCtrl")) {
            node->kind = Node::Hand;
            return node;
        }
        if (arg == QLatin1String("Card.OppOwn")) {
            node->kind = Node::Hand;
            node->oppHands = true;
            return node;
        }
        // A hand's size is public, so a selector that is just "every card in <named player>'s hand" answers from it.
        if (arg == QLatin1String("Card.TargetedPlayerOwn")) {
            node->kind = Node::TargetHand; // the targeted player's hand size
            return node;
        }
        // A filtered count of the targeted player's hand: the server lists that hand only when an earlier link of
        // the resolve revealed it, so an unrevealed hand stays Unknown and the effect is refused.
        if ((arg.contains(QLatin1String("TargetedPlayerCtrl")) || arg.contains(QLatin1String("TargetedPlayerOwn"))) &&
            parseCountSelector(arg, true, *node, reasons)) {
            node->kind = Node::HandCards;
            node->targetHand = true;
            return node;
        }
        if (arg == QLatin1String("Card.DefenderCtrl")) {
            node->kind = Node::DefenderHand; // the attacked player's hand size
            return node;
        }
        if (arg == QLatin1String("Card.OwnedBy Player.IsRemembered")) {
            node->kind = Node::Hand;
            node->listName = QStringLiteral("Remembered");
            return node;
        }
        // T8-610: the cards the remembered player(s) revealed from their hand (Kamahl's Summons): remembered cards
        // only, so nothing hidden is read.
        if (arg == QLatin1String("Card.IsRemembered+RememberedPlayerCtrl")) {
            node->kind = Node::Hand;
            node->listName = QStringLiteral("RememberedCards");
            node->readsRemembered = true;
            return node;
        }
        // A whole hand the server names by a player form: only its size is public, so no filter may look inside it.
        if (arg == QLatin1String("Card.RememberedPlayerCtrl")) {
            node->kind = Node::Hand;
            node->listName = QStringLiteral("Remembered");
            return node;
        }
        if (arg == QLatin1String("Card.ChosenCtrl")) {
            node->kind = Node::Hand;
            node->listName = QStringLiteral("ChosenPlayer");
            return node;
        }
        if (arg == QLatin1String("Card.OwnedBy EnchantedController")) {
            node->kind = Node::Hand;
            node->listName = QStringLiteral("EnchantedController");
            return node;
        }
        if (arg == QLatin1String("Card.OwnedBy TriggeredAttackingPlayer")) {
            node->kind = Node::Hand;
            node->listName = QStringLiteral("TriggeredAttacker");
            return node;
        }
        // CHANGEZONE-NUM: any other selector looks inside the caster's hand, which the server lists for the caster
        // only, so it must keep to the caster's own cards (#1909).
        if (!arg.isEmpty() && selectorLimitedToCaster(arg) && parseCountSelector(arg, true, *node, reasons)) {
            node->kind = Node::HandCards;
            return node;
        }
        if (reasons.isEmpty()) {
            reasons.append(QStringLiteral("count:ValidHand"));
        }
        return nullptr;
    }
    if (keyword == QLatin1String("ValidExile") && !arg.isEmpty()) {
        // P2a `Count$ValidExile Card.YouOwn$CardManaCost`: the total mana value (power, toughness) of the matching
        // cards in exile. Every other suffix (`$CardTypes`, `$GreatestCardPower`, `$DifferentCardManaCost`, a plain
        // count) is read by the zone handling below, which knows the exile zone too.
        for (const char *prop : {"CardPower", "CardToughness", "CardManaCost"}) {
            const QString suffix = QLatin1Char('$') + QLatin1String(prop);
            if (!arg.endsWith(suffix)) {
                continue;
            }
            node->kind = Node::Cards;
            node->exile = true;
            node->sumProp = QLatin1String(prop);
            const QString exileSelector = arg.left(arg.size() - suffix.size()).trimmed();
            if (exileSelector.isEmpty() || !parseCountSelector(exileSelector, true, *node, reasons)) {
                return nullptr;
            }
            return node;
        }
    }
    // `Count$LastStateBattlefieldWithFallback <valid>`: the battlefield as it was when the spell resolved; the
    // BoardView is that board (the source's own departure is not modelled), i.e. the fallback to the current count.
    // A Valid<Zone> head may name several zones (`ValidGraveyard,Library,Hand`): every named list is counted.
    bool battlefieldZone = false;
    bool graveyardZone = false;
    bool exileZone = false;
    bool stackZone = false;
    bool handZone = false;
    bool libraryZone = false;
    bool commandZone = false;
    bool sideboardZone = false;
    bool selfOnly = false;
    bool zonesKnown = true;
    bool allZones = false;
    for (const QString &part : keyword.split(QLatin1Char(','))) {
        // Only the first zone carries the `Valid` prefix (`ValidGraveyard,Exile`).
        QString zone = part.trimmed();
        if (zone == QLatin1String("ValidSelf")) {
            battlefieldZone = true;
            selfOnly = true;
            continue;
        }
        if (zone.startsWith(QLatin1String("Valid"))) {
            zone = zone.mid(5);
        }
        if (zone.isEmpty() || zone == QLatin1String("Battlefield") ||
            zone == QLatin1String("LastStateBattlefieldWithFallback")) {
            battlefieldZone = true;
        } else if (zone == QLatin1String("Graveyard") || zone == QLatin1String("LastStateGraveyardWithFallback")) {
            graveyardZone = true;
        } else if (zone == QLatin1String("Exile")) {
            exileZone = true;
        } else if (zone == QLatin1String("Stack")) {
            stackZone = true;
        } else if (zone == QLatin1String("Hand")) {
            handZone = true;
        } else if (zone == QLatin1String("Library")) {
            libraryZone = true;
        } else if (zone == QLatin1String("Command")) {
            commandZone = true;
        } else if (zone == QLatin1String("Sideboard")) {
            sideboardZone = true;
        } else if (zone == QLatin1String("All")) {
            // VALID-ALL: Forge's ValidAll names every matching card of the game, whichever zone it is in (a
            // commander may sit in the command zone, a graveyard or a library). The resolving board lists every
            // zone; hand and library are listed for the caster only, which the guard below keeps.
            allZones = true;
            battlefieldZone = graveyardZone = exileZone = stackZone = handZone = libraryZone = commandZone = true;
        } else {
            zonesKnown = false; // a zone the board does not carry (SchemeDeck, ...)
        }
    }
    // GREATEST: a `$Greatest<stat>` suffix is read below; the hand/library guard judges the selector alone.
    const int greatestAt = arg.indexOf(QLatin1String("$Greatest"));
    const QString guardSelector = greatestAt >= 0 ? arg.left(greatestAt).trimmed() : arg;
    // A ValidAll selector that reads combat facts matches no card in a hand or a library (nothing there is in
    // combat), so those two zones are left out instead of refusing the whole count.
    if (allZones && selectorNeedsCombatFacts(guardSelector)) {
        handZone = libraryZone = false;
    }
    // Only the caster's own hand and library are listed: a selector another player's cards could match there stays
    // manual (#1909).
    // Only the controller's own sideboard is listed (another player's is hidden and not "yours"), so it is counted
    // alone and only by name or ownership.
    const bool otherZones =
        battlefieldZone || graveyardZone || exileZone || stackZone || handZone || libraryZone || commandZone;
    if (!zonesKnown || arg.isEmpty() || ((handZone || libraryZone) && !selectorLimitedToCaster(guardSelector)) ||
        (sideboardZone && (otherZones || !selectorNamesOwnSideboard(guardSelector)))) {
        reasons.append(QStringLiteral("count:") + keyword.section(QLatin1Char('.'), 0, 0));
        return nullptr;
    }
    // The board lists the cards of the command zones. An Effect is kept as a stored entry instead, so counting them
    // there (`ValidCommand Effect.YouCtrl+named...`) would always give 0: it stays manual (#2720).
    if (commandZone) {
        for (const QString &alternative : arg.split(QLatin1Char(','))) {
            if (alternative.trimmed().section(QRegularExpression(QStringLiteral("[.+$ ]")), 0, 0) ==
                QLatin1String("Effect")) {
                reasons.append(QStringLiteral("count:") + keyword);
                return nullptr;
            }
        }
    }
    const bool plain = battlefieldZone && !graveyardZone && !exileZone && !stackZone && !handZone && !libraryZone &&
                       !commandZone && !sideboardZone;
    const bool grave = graveyardZone && !battlefieldZone;
    node->kind = Node::Cards;
    node->battlefield = battlefieldZone;
    node->graveyard = graveyardZone;
    node->stack = stackZone;
    node->exile = exileZone;
    node->hand = handZone;
    node->library = libraryZone;
    node->command = commandZone;
    node->sideboard = sideboardZone;
    node->selfOnly = selfOnly;
    // COMMANDERS-ONLY: a selector limited to commanders you own is answered by the commanders list the static board
    // carries from every zone, so an unlisted hand or library is not a reason to stay unknown.
    node->commandersOnly = selectorOnlyOwnedCommanders(guardSelector);
    // `Count$Valid Saga.YouCtrl$CardCounters.LORE`: the counters of one type on the matching permanents.
    QString selectorText = arg;
    if (greatestAt >= 0) {
        node->greatest = arg.mid(greatestAt + 9).trimmed();
        selectorText = arg.left(greatestAt).trimmed();
        static const QStringList stats = {"CardPower", "CardToughness", "CardManaCost"};
        // The greatest value is read over any zone the board lists (battlefield, graveyard, exile, command and
        // the stack together); the caster's hand and library only for a selector kept to the caster's own cards
        // (VALID-ALL lists them too), so another player's cards there can't be missed.
        const bool unlistedZone = (handZone || libraryZone) && !selectorLimitedToCaster(selectorText);
        if (!stats.contains(node->greatest) || selectorText.isEmpty() || unlistedZone) {
            reasons.append(QStringLiteral("valid:") + arg.mid(greatestAt));
            return nullptr;
        }
        if (!parseCountSelector(selectorText, !battlefieldZone, *node, reasons)) {
            return nullptr;
        }
        return node;
    }
    // `Count$Valid Creature.ChosenCard$LeastCardPower`: the smallest power among the matching cards.
    if (arg.endsWith(QLatin1String("$LeastCardPower"))) {
        selectorText = arg.left(arg.size() - 15).trimmed();
        node->least = QStringLiteral("CardPower");
        if (selectorText.isEmpty() || !parseCountSelector(selectorText, grave, *node, reasons)) {
            if (selectorText.isEmpty()) {
                reasons.append(QStringLiteral("valid:LeastCardPower"));
            }
            return nullptr;
        }
        return node;
    }
    // EXPR-AMOUNTS-3 `Count$ValidGraveyard Card.YouOwn$CardTypes`: how many different card types the matching cards
    // have. `$CardTypesPermanent` counts only the permanent card types (Matzalantli, Korvold).
    static const QString permanentTypesSuffix = QStringLiteral("$CardTypesPermanent");
    if (arg.endsWith(QLatin1String("$CardTypes")) || arg.endsWith(permanentTypesSuffix)) {
        const bool permanentTypes = arg.endsWith(permanentTypesSuffix);
        selectorText = arg.left(arg.size() - (permanentTypes ? permanentTypesSuffix.size() : 10)).trimmed();
        node->cardTypes = true;
        node->cardTypesPermanent = permanentTypes;
        if (selectorText.isEmpty() ||
            !parseCountSelector(selectorText,
                                !node->battlefield &&
                                    (node->graveyard || node->stack || node->exile || node->hand || node->library),
                                *node, reasons)) {
            if (selectorText.isEmpty()) {
                reasons.append(QStringLiteral("valid:") + arg);
            }
            return nullptr;
        }
        return node;
    }
    // `Count$Valid Permanent.YouCtrl$Colors`: how many colours the matching permanents have between them.
    if (arg.endsWith(QLatin1String("$Colors")) && plain) {
        selectorText = arg.left(arg.size() - 7).trimmed();
        node->colors = true;
        if (selectorText.isEmpty() || !parseCountSelector(selectorText, false, *node, reasons)) {
            if (selectorText.isEmpty()) {
                reasons.append(QStringLiteral("valid:") + arg);
            }
            return nullptr;
        }
        return node;
    }
    // `Count$Valid Land.YouCtrl$DifferentCardNames`: how many different card names the matching cards have.
    if (arg.endsWith(QLatin1String("$DifferentCardNames"))) {
        selectorText = arg.left(arg.size() - 19).trimmed();
        node->distinctProp = QStringLiteral("CardNames");
        if (selectorText.isEmpty() ||
            !parseCountSelector(selectorText, node->graveyard && !node->battlefield, *node, reasons)) {
            if (selectorText.isEmpty()) {
                reasons.append(QStringLiteral("valid:") + arg);
            }
            return nullptr;
        }
        return node;
    }
    // `Count$Valid Creature.YouCtrl$DifferentCardPower`: how many different powers (or toughnesses, mana values) there
    // are.
    for (const char *prop : {"CardPower", "CardToughness", "CardManaCost"}) {
        const QString suffix = QStringLiteral("$Different") + QLatin1String(prop);
        if (arg.endsWith(suffix)) {
            selectorText = arg.left(arg.size() - suffix.size()).trimmed();
            node->distinctProp = QLatin1String(prop);
            // EXPR-AMOUNTS-4: a graveyard count (`Count$ValidGraveyard Card.YouOwn$DifferentCardManaCost`) reads the
            // same way.
            if (selectorText.isEmpty() ||
                !parseCountSelector(selectorText, node->graveyard && !node->battlefield, *node, reasons)) {
                if (selectorText.isEmpty()) {
                    reasons.append(QStringLiteral("valid:") + arg);
                }
                return nullptr;
            }
            return node;
        }
    }
    // `Count$Valid Card.YouCtrl$DifferentColorPair`: how many different two-colour pairs the matching cards that are
    // exactly two colours have (Niv-Mizzet, Guildpact).
    static const QString colorPairSuffix = QStringLiteral("$DifferentColorPair");
    if (arg.endsWith(colorPairSuffix)) {
        selectorText = arg.left(arg.size() - colorPairSuffix.size()).trimmed();
        node->distinctProp = QStringLiteral("ColorPair");
        if (selectorText.isEmpty() ||
            !parseCountSelector(selectorText,
                                !node->battlefield &&
                                    (node->graveyard || node->stack || node->exile || node->hand || node->library),
                                *node, reasons)) {
            if (selectorText.isEmpty()) {
                reasons.append(QStringLiteral("valid:") + arg);
            }
            return nullptr;
        }
        return node;
    }
    // `Count$Valid Creature.nonBorg+YouCtrl$CreatureType`: how many different creature types the matching creatures
    // have.
    if (arg.endsWith(QLatin1String("$CreatureType")) && plain) {
        selectorText = arg.left(arg.size() - 13).trimmed();
        node->distinctProp = QStringLiteral("CreatureType");
        if (selectorText.isEmpty() || !parseCountSelector(selectorText, false, *node, reasons)) {
            if (selectorText.isEmpty()) {
                reasons.append(QStringLiteral("valid:") + arg);
            }
            return nullptr;
        }
        return node;
    }
    // `Count$Valid Planeswalker.YouCtrl$PlaneswalkerType`: how many different planeswalker types there are.
    if (arg.endsWith(QLatin1String("$PlaneswalkerType")) && plain) {
        selectorText = arg.left(arg.size() - 17).trimmed();
        node->distinctProp = QStringLiteral("PlaneswalkerType");
        if (selectorText.isEmpty() || !parseCountSelector(selectorText, false, *node, reasons)) {
            if (selectorText.isEmpty()) {
                reasons.append(QStringLiteral("valid:") + arg);
            }
            return nullptr;
        }
        return node;
    }
    // `Count$Valid Creature.YouCtrl$CardPower`: the total power, toughness or mana value of the matching permanents.
    for (const char *prop : {"CardPower", "CardToughness", "CardManaCost"}) {
        const QString suffix = QLatin1Char('$') + QLatin1String(prop);
        if (arg.endsWith(suffix) && plain) {
            selectorText = arg.left(arg.size() - suffix.size()).trimmed();
            node->sumProp = QLatin1String(prop);
            if (selectorText.isEmpty() || !parseCountSelector(selectorText, false, *node, reasons)) {
                if (selectorText.isEmpty()) {
                    reasons.append(QStringLiteral("valid:") + arg);
                }
                return nullptr;
            }
            return node;
        }
    }
    const int counterAt = arg.indexOf(QLatin1String("$CardCounters."));
    if (counterAt >= 0) {
        node->counterType = arg.mid(counterAt + 14).trimmed().toUpper();
        selectorText = arg.left(counterAt).trimmed();
        if (node->counterType.isEmpty() || selectorText.isEmpty() || !plain) {
            reasons.append(QStringLiteral("valid:") + arg.mid(counterAt));
            return nullptr;
        }
    }
    // W12-EXPR-PUMP-AND-TAP: `Card.namedMuscle Burst` ("for each card named ... in your graveyard"): the name test is
    // read here against CardFacts::name; the rest of the selector goes to ValidSelector.
    if (!arg.contains(QLatin1Char(','))) {
        const int dot = selectorText.indexOf(QLatin1Char('.'));
        if (dot > 0) {
            QStringList words = selectorText.mid(dot + 1).split(QLatin1Char('+'));
            for (int i = 0; i < words.size(); ++i) {
                if (words[i].startsWith(QLatin1String("named"))) {
                    // Forge writes a space in a card name as `_` inside parameters (`namedAether_Burst`).
                    const QString name = QString(words[i].mid(5)).replace(QLatin1Char('_'), QLatin1Char(' ')).trimmed();
                    if (!name.isEmpty()) {
                        node->namedCard = name;
                        words.removeAt(i);
                        selectorText = selectorText.left(dot) +
                                       (words.isEmpty() ? QString() : QLatin1Char('.') + words.join(QLatin1Char('+')));
                    }
                    break;
                }
            }
        }
    }
    // `Count$Valid Creature.greatestPower+YouDontCtrl`, `Artifact.greatestCMC_Artifact+YouCtrl`: of the permanents of
    // the selector's own type, only those with the largest value. Battlefield only, one alternative.
    static const QRegularExpression extremeForm{
        QStringLiteral("^(\\w+)\\.(?:(.*)\\+)?(greatestPower|greatestCMC_\\1)(?:\\+(.*))?$")};
    if (const auto m = extremeForm.match(selectorText);
        m.hasMatch() && node->battlefield && !node->graveyard && !selectorText.contains(QLatin1Char(','))) {
        node->extremeProp = m.captured(3) == QLatin1String("greatestPower") ? QStringLiteral("CardPower")
                                                                            : QStringLiteral("CardManaCost");
        node->extremePool = ValidSelector::parse(m.captured(1));
        QStringList rest;
        for (const QString &words : {m.captured(2), m.captured(4)}) {
            if (!words.isEmpty()) {
                rest.append(words);
            }
        }
        selectorText = m.captured(1) + (rest.isEmpty() ? QString() : QLatin1Char('.') + rest.join(QLatin1Char('+')));
    }
    if (!parseCountSelector(selectorText,
                            !node->battlefield &&
                                (node->graveyard || node->stack || node->exile || node->hand || node->library),
                            *node, reasons, &svars, depth)) {
        return nullptr;
    }
    return node;
}

/// The common card-valued properties of a `Triggered<Object>$` operand: power, toughness, mana value, colours, one
/// counter kind (or ALL) and a `Valid <selector>` test. Fills @p node as a ListProp over @p listName.
bool parseTriggeredCardProp(const QString &prop, const QString &listName, Node &node, QStringList &reasons)
{
    if (prop.startsWith(QLatin1String("CardCounters.")) && prop.size() > 13) {
        node.kind = Node::ListProp;
        node.listName = listName;
        node.listProp = prop.left(13) + prop.mid(13).toUpper();
        return true;
    }
    if (prop.startsWith(QLatin1String("Valid "))) {
        node.kind = Node::ListProp;
        node.listName = listName;
        node.listProp = QStringLiteral("Valid");
        QStringList sub;
        if (!parseCountSelector(prop.mid(6).trimmed(), false, node, sub)) {
            reasons.append(sub);
            return false;
        }
        return true;
    }
    static const QStringList known = {
        "CardPower", "CardToughness",     "CardManaCost",          "CardNumColors",       "CardTypes",
        "CardSumPT", "GreatestCardPower", "GreatestCardToughness", "GreatestCardManaCost"};
    if (!known.contains(prop)) {
        reasons.append(QStringLiteral("count:%1$%2").arg(listName, prop.section(QLatin1Char('.'), 0, 0)));
        return false;
    }
    node.kind = Node::ListProp;
    node.listName = listName;
    node.listProp = prop;
    return true;
}

/// True for the player-valued `Triggered<Object>$` operands (their numbers come from BoardView::playerStats).
bool isTriggeredPlayerObject(const QString &object)
{
    static const QSet<QString> objects = {"TriggeredPlayer", "TriggeredDefendingPlayer", "TriggeredTarget",
                                          "TriggeredActivator", "TriggeredCardController"};
    return objects.contains(object);
}

/// `Triggered<Object>$LifeTotal` and kin: a public number of the player the trigger names.
bool parseTriggeredPlayerProp(const QString &object, const QString &prop, Node &node, QStringList &reasons)
{
    static const QMap<QString, QString> stats = {{QStringLiteral("LifeTotal"), QStringLiteral("Life")},
                                                 {QStringLiteral("CardsInHand"), QStringLiteral("Hand")},
                                                 {QStringLiteral("CardsInLibrary"), QStringLiteral("Library")},
                                                 {QStringLiteral("CardsInGraveyard"), QStringLiteral("Graveyard")}};
    // The event player carries no per-player record beyond the hand and life total the board already has.
    const bool playerOnly = object == QLatin1String("TriggeredPlayer");
    if (!playerOnly && stats.contains(prop)) {
        node.kind = Node::TriggeredPlayerProp;
        node.listName = object;
        node.listProp = stats.value(prop);
        return true;
    }
    if (!playerOnly && prop == QLatin1String("SpellsCastThisTurn")) {
        node.kind = Node::TriggeredPlayerProp;
        node.listName = object;
        node.listProp = prop;
        return true;
    }
    if (!playerOnly && prop == QLatin1String("OpponentsAttackedThisTurn")) {
        node.kind = Node::TriggeredPlayerProp;
        node.listName = object;
        node.listProp = prop;
        return true;
    }
    if (!playerOnly && prop.startsWith(QLatin1String("Counters.")) && prop.size() > 9) {
        node.kind = Node::TriggeredPlayerProp;
        node.listName = object;
        node.listProp = QStringLiteral("Counters.") + prop.mid(9).toLower();
        return true;
    }
    static const QStringList zones = {"Valid", "ValidBattlefield", "ValidGraveyard", "ValidExile"};
    for (const QString &prefix : zones) {
        if (!prop.startsWith(prefix + QLatin1Char(' '))) {
            continue;
        }
        node.kind = Node::TriggeredPlayerView;
        node.listName = object;
        node.listProp = prefix == QLatin1String("Valid") ? QStringLiteral("Battlefield") : prefix.mid(5);
        QStringList sub;
        if (!parseCountSelector(prop.mid(prefix.size() + 1).trimmed(), false, node, sub)) {
            reasons.append(sub);
            return false;
        }
        return true;
    }
    return false;
}

/// SPAWNER-REF: a `Spawner>`-prefixed name reads the record of the trigger that spawned a reflex link; the reflex
/// offer carries that record, so the name reads like the bare one. THIS-TARGETED-PLAYER: the player this link targets,
/// which the `TargetedPlayer$` counts already name.
QString normalizedCountHead(const QString &text)
{
    QString head = text.trimmed();
    if (head.startsWith(QLatin1String("Spawner>"))) {
        head = head.mid(8).trimmed();
    }
    if (head.startsWith(QLatin1String("ThisTargetedPlayer$"))) {
        head = QStringLiteral("TargetedPlayer$") + head.mid(19);
    }
    // `ReplacedCardLKI$CastTotalManaSpent <kind>` (an enters-with-counters replacement): the mana of one kind spent to
    // cast the entering card, which the enter path reads from that card's own cast record like the `Count$` form.
    static const QString replacedSpent = QStringLiteral("ReplacedCardLKI$CastTotalManaSpent ");
    if (head.startsWith(replacedSpent)) {
        head = QStringLiteral("Count$CastTotalManaSpent ") + head.mid(replacedSpent.size());
    }
    return head;
}

NodePtr parseNode(const QString &text, const QMap<QString, QString> &svars, int depth, QStringList &reasons)
{
    if (depth > kMaxSvarDepth) {
        reasons.append(QStringLiteral("count:svar-depth"));
        return nullptr;
    }
    const QStringList parts = text.trimmed().split(QLatin1Char('/'));
    if (parts.size() > 2) {
        reasons.append(QStringLiteral("count-math:chained")); // the order of chained operations isn't modelled
        return nullptr;
    }
    NodePtr node = parseHead(normalizedCountHead(parts[0]), svars, depth, reasons);
    if (!node) {
        return nullptr;
    }
    for (int i = 1; i < parts.size(); ++i) {
        Node::Op op;
        if (!parseSuffix(parts[i], svars, depth, reasons, op)) {
            if (reasons.isEmpty()) {
                reasons.append(QStringLiteral("count-math:") + parts[i].trimmed());
            }
            return nullptr;
        }
        node->ops.append(op);
    }
    return node;
}

} // namespace

CountExpr CountExpr::parse(const QString &text, const QMap<QString, QString> &svars)
{
    CountExpr expr;
    expr.root = parseNode(text, svars, 0, expr.unsupported);
    if (!expr.root && expr.unsupported.isEmpty()) {
        expr.unsupported.append(QStringLiteral("count:?"));
    }
    return expr;
}

std::optional<QString> CountExpr::altCostResult(const QString &text, bool altCostPaid)
{
    const QString trimmed = text.trimmed();
    static const QString prefix = QStringLiteral("Count$AltCost.");
    if (!trimmed.startsWith(prefix)) {
        return std::nullopt;
    }
    const QStringList results = trimmed.mid(prefix.size()).split(QLatin1Char('.'));
    if (results.size() != 2 || results[0].isEmpty() || results[1].isEmpty()) {
        return std::nullopt;
    }
    return altCostPaid ? results[0] : results[1];
}

CountExpr CountExpr::parseAmount(const QString &text, const QMap<QString, QString> &svars)
{
    QString trimmed = text.trimmed();
    // `-X` negates, `+X` is `X`. An integer keeps its sign (the caller reads integers itself).
    bool negate = false;
    bool ok = false;
    trimmed.toInt(&ok);
    if (!ok && (trimmed.startsWith(QLatin1Char('-')) || trimmed.startsWith(QLatin1Char('+')))) {
        negate = trimmed.startsWith(QLatin1Char('-'));
        trimmed = trimmed.mid(1).trimmed();
    }
    trimmed = normalizedCountHead(trimmed);
    const bool inlineExpr =
        trimmed.startsWith(QLatin1String("Count$")) || trimmed.startsWith(QLatin1String("CastSA>Count$")) ||
        trimmed.startsWith(QLatin1String("Targeted$")) || trimmed.startsWith(QLatin1String("ParentTargeted$")) ||
        trimmed.startsWith(QLatin1String("TriggerRemembered$")) || trimmed.startsWith(QLatin1String("TriggerCount$")) ||
        trimmed.startsWith(QLatin1String("TriggerCountMax$")) ||
        trimmed.startsWith(QLatin1String("TriggerObjectsAttackers$")) ||
        trimmed.startsWith(QLatin1String("TriggeredPlayersOpponentVotedDiff$")) ||
        trimmed.startsWith(QLatin1String("TriggerObjectsSpellAbilityTargets$")) ||
        trimmed.startsWith(QLatin1String("TriggeredCard$")) ||
        trimmed.startsWith(QLatin1String("TriggeredExploited$")) ||
        trimmed.startsWith(QLatin1String("TriggeredDevoured$")) ||
        trimmed.startsWith(QLatin1String("TriggeredSpellAbility$")) || trimmed.startsWith(QLatin1String("Number$")) ||
        trimmed.startsWith(QLatin1String("SVar$")) || trimmed.startsWith(QLatin1String("Remembered$")) ||
        trimmed.startsWith(QLatin1String("PlayerCount")) || trimmed.startsWith(QLatin1String("Sacrificed$")) ||
        trimmed.startsWith(QLatin1String("Discarded$")) || trimmed.startsWith(QLatin1String("Exiled$")) ||
        trimmed.startsWith(QLatin1String("ExiledWith$")) || trimmed.startsWith(QLatin1String("Imprinted$")) ||
        trimmed.startsWith(QLatin1String("TargetedPlayer$")) ||
        trimmed.startsWith(QLatin1String("TriggeredDefendingPlayer$")) ||
        trimmed.startsWith(QLatin1String("TriggeredPlayer$")) ||
        trimmed.startsWith(QLatin1String("TriggeredPlayersAttackedTarget$")) ||
        trimmed.startsWith(QLatin1String("TriggeredPlayersDefenders$")) ||
        trimmed.startsWith(QLatin1String("TriggeredPlayersTargets$")) ||
        trimmed.startsWith(QLatin1String("TriggeredTarget$")) ||
        trimmed.startsWith(QLatin1String("TriggeredAttacker$")) ||
        trimmed.startsWith(QLatin1String("TriggeredBlocker$")) ||
        trimmed.startsWith(QLatin1String("TriggeredSource$")) ||
        trimmed.startsWith(QLatin1String("TriggerObjectsCards$")) ||
        trimmed.startsWith(QLatin1String("TriggeredCardLKI$")) ||
        trimmed.startsWith(QLatin1String("TriggeredObject$")) ||
        trimmed.startsWith(QLatin1String("TriggeredActivator$")) ||
        trimmed.startsWith(QLatin1String("TriggeredCardController$")) ||
        trimmed.startsWith(QLatin1String("TriggerObjectsCurrentCastSpells$")) ||
        trimmed.startsWith(QLatin1String("TriggeredManaCostDevotion.")) ||
        trimmed.startsWith(QLatin1String("Enchanted$")) || trimmed.startsWith(QLatin1String("Equipped$")) ||
        trimmed.startsWith(QLatin1String("TargetedController$")) ||
        // Any card list a Defined form names (`ChosenCard$CardPower`, `Revealed$CardPower`,
        // `Remembered.Creature$Amount`), read through the same DefinedSpec as the head parser.
        (trimmed.contains(QLatin1Char('$')) && !countListName(trimmed.section(QLatin1Char('$'), 0, 0)).isEmpty());
    CountExpr expr = parse(inlineExpr ? trimmed : QStringLiteral("SVar$") + trimmed, svars);
    if (negate && expr.root) {
        auto wrap = std::make_shared<Node>();
        wrap->kind = Node::Ref;
        wrap->ref = expr.root;
        Node::Op times;
        times.kind = OpKind::Times;
        times.n = -1;
        wrap->ops.append(times);
        expr.root = wrap;
    }
    return expr;
}

namespace
{
/// True when @p node or anything it reads (a referenced SVar, a two-way count's results, an operand) passes @p test.
template <typename Test> bool anyNode(const Node &node, const Test &test)
{
    if (test(node)) {
        return true;
    }
    for (const auto &child : {node.ref, node.thenRef, node.elseRef, node.cmpRef, node.selectorX}) {
        if (child && anyNode(*child, test)) {
            return true;
        }
    }
    for (const Node::Op &op : node.ops) {
        if (op.operand && anyNode(*op.operand, test)) {
            return true;
        }
    }
    return false;
}
bool nodeUsesTarget(const Node &root)
{
    return anyNode(root, [](const Node &node) {
        return node.kind == Node::TargetPower || node.kind == Node::ParentTargetPower ||
               (node.kind == Node::ListProp &&
                (node.listName == QLatin1String("Targeted") || node.listName == QLatin1String("ParentTargeted") ||
                 node.listName == QLatin1String("SpellTargeted") ||
                 node.listName == QLatin1String("TargetedByTarget"))) ||
               node.kind == Node::TargetHand || node.targetHand || node.kind == Node::TargetedControllerZone ||
               node.kind == Node::TargetHistory || node.kind == Node::TargetView;
    });
}
bool nodeUsesTargetBeyondController(const Node &root)
{
    return anyNode(root, [](const Node &node) {
        return node.kind == Node::TargetPower || node.kind == Node::ParentTargetPower ||
               (node.kind == Node::ListProp &&
                (node.listName == QLatin1String("Targeted") || node.listName == QLatin1String("ParentTargeted") ||
                 node.listName == QLatin1String("SpellTargeted") ||
                 node.listName == QLatin1String("TargetedByTarget"))) ||
               node.kind == Node::TargetHand || node.targetHand || node.kind == Node::TargetHistory ||
               node.kind == Node::TargetView;
    });
}
bool nodeUsesParentTarget(const Node &root)
{
    return anyNode(root, [](const Node &node) {
        return node.kind == Node::ParentTargetPower ||
               (node.kind == Node::ListProp && node.listName == QLatin1String("ParentTargeted"));
    });
}
bool nodeUsesTriggerRememberedCmc(const Node &root)
{
    return anyNode(root, [](const Node &node) {
        return node.kind == Node::TriggerRememberedCmc ||
               (node.kind == Node::ListProp && node.listName == QLatin1String("TriggerRemembered"));
    });
}
bool nodeUsesTriggerLifeAmount(const Node &root)
{
    return anyNode(root, [](const Node &node) { return node.kind == Node::TriggerLifeAmount; });
}
bool nodeUsesTriggerDamageAmount(const Node &root)
{
    return anyNode(root, [](const Node &node) { return node.kind == Node::TriggerDamageAmount; });
}
bool nodeUsesTriggerAmount(const Node &root)
{
    return anyNode(root, [](const Node &node) {
        return node.kind == Node::TriggerAmount || node.kind == Node::TriggerRollResult ||
               node.kind == Node::TriggerRollHighest || node.kind == Node::TriggerScryNum;
    });
}
bool nodeUsesKind(const Node &root, Node::Kind kind)
{
    return anyNode(root, [kind](const Node &node) { return node.kind == kind; });
}
bool nodeUsesTriggerStormCount(const Node &root)
{
    return anyNode(root, [](const Node &node) { return node.kind == Node::TriggerStormCount; });
}
bool nodeUsesTriggerAttackerCount(const Node &root)
{
    return anyNode(root, [](const Node &node) {
        return node.kind == Node::TriggerAttackerCount ||
               (node.kind == Node::ListProp && node.listName == QLatin1String("TriggerObjectsAttackers"));
    });
}
bool nodeUsesTriggerOpponentsAttackedCount(const Node &root)
{
    return anyNode(root, [](const Node &node) { return node.kind == Node::TriggerOpponentsAttackedCount; });
}
bool nodeUsesTriggerVotedDiffCount(const Node &root)
{
    return anyNode(root, [](const Node &node) { return node.kind == Node::TriggerVotedDiffCount; });
}
bool nodeUsesTriggerTargetPlayersCount(const Node &root)
{
    return anyNode(root, [](const Node &node) { return node.kind == Node::TriggerTargetPlayersCount; });
}
bool nodeUsesTriggeredCard(const Node &root)
{
    return anyNode(root, [](const Node &node) {
        return node.kind == Node::ListProp && node.listName == QLatin1String("TriggeredCard");
    });
}
bool nodeUsesChosenColor(const Node &root)
{
    return anyNode(root, [](const Node &node) { return node.devotionChosen; });
}
bool nodeUsesTriggeredAttacker(const Node &root)
{
    return anyNode(root, [](const Node &node) {
        return node.kind == Node::ListProp && node.listName == QLatin1String("TriggeredAttacker");
    });
}
bool nodeUsesTriggeredSpell(const Node &root)
{
    return anyNode(root, [](const Node &node) { return node.triggeredSpell; });
}
/// Whether some read of the triggering card or spell is not the mana value of the spell or ability's card.
bool nodeReadsMoreThanAbilityCost(const Node &root)
{
    return anyNode(root, [](const Node &node) {
        const bool reads =
            node.triggeredSpell || (node.kind == Node::ListProp && node.listName == QLatin1String("TriggeredCard"));
        return reads && !node.triggeredAbilityCost;
    });
}
bool nodeUsesSacrificedThisTurn(const Node &root)
{
    return anyNode(root, [](const Node &node) {
        return node.kind == Node::HistorySacrificed || node.kind == Node::HistorySacrificedTypes;
    });
}
} // namespace

bool CountExpr::usesCastTimeValue() const
{
    // XPaid: the X chosen while casting. Number$0: the placeholder an `Announce$` fills in while casting.
    return root && anyNode(*root, [](const Node &node) {
               return node.kind == Node::XPaid || node.kind == Node::CostCountersRemoved ||
                      (node.kind == Node::Number && node.number == 0);
           });
}

std::optional<QString> CountExpr::corruptedPlayerSet() const
{
    // An SVar name is read through a plain reference.
    const Node *node = root.get();
    while (node && node->kind == Node::Ref && node->ops.isEmpty() && node->ref) {
        node = node->ref.get();
    }
    if (!node || node->kind != Node::PlayersStatTest || !node->ops.isEmpty() || node->ref ||
        node->listProp != QLatin1String("poison") || node->cmpOp != QLatin1String("GE") || node->cmpN != 3) {
        return std::nullopt;
    }
    return node->listName;
}

bool CountExpr::usesTarget() const
{
    return root && nodeUsesTarget(*root);
}

bool CountExpr::usesTargetBeyondController() const
{
    return root && nodeUsesTargetBeyondController(*root);
}

bool CountExpr::usesParentTarget() const
{
    return root && nodeUsesParentTarget(*root);
}

bool CountExpr::usesLifeLost() const
{
    return root && anyNode(*root, [](const Node &node) { return node.kind == Node::LifeLost; });
}

bool CountExpr::usesTriggerRememberedCmc() const
{
    return root && nodeUsesTriggerRememberedCmc(*root);
}

bool CountExpr::usesTriggerLifeAmount() const
{
    return root && nodeUsesTriggerLifeAmount(*root);
}

bool CountExpr::usesTriggerDamageAmount() const
{
    return root && nodeUsesTriggerDamageAmount(*root);
}

bool CountExpr::usesTriggerAmount() const
{
    return root && nodeUsesTriggerAmount(*root);
}

bool CountExpr::usesPlainTriggerAmount() const
{
    return root && nodeUsesKind(*root, Node::TriggerAmount);
}

bool CountExpr::usesTriggerRollResult() const
{
    return root && nodeUsesKind(*root, Node::TriggerRollResult);
}

bool CountExpr::usesTriggerRollHighest() const
{
    return root && nodeUsesKind(*root, Node::TriggerRollHighest);
}

bool CountExpr::usesTriggerScryNum() const
{
    return root && nodeUsesKind(*root, Node::TriggerScryNum);
}

bool CountExpr::usesTriggerScryBottom() const
{
    return root && nodeUsesKind(*root, Node::TriggerScryBottom);
}

bool CountExpr::usesTriggerStormCount() const
{
    return root && nodeUsesTriggerStormCount(*root);
}

bool CountExpr::usesTriggerAttackerCount() const
{
    return root && nodeUsesTriggerAttackerCount(*root);
}

bool CountExpr::usesTriggerOpponentsAttackedCount() const
{
    return root && nodeUsesTriggerOpponentsAttackedCount(*root);
}

bool CountExpr::usesTriggerVotedDiffCount() const
{
    return root && nodeUsesTriggerVotedDiffCount(*root);
}
bool CountExpr::usesTriggerTargetPlayersCount() const
{
    return root && nodeUsesTriggerTargetPlayersCount(*root);
}

bool CountExpr::usesChosenColor() const
{
    return root && nodeUsesChosenColor(*root);
}

bool CountExpr::usesTriggeredCard() const
{
    return root && nodeUsesTriggeredCard(*root);
}

bool CountExpr::usesTriggeredAttacker() const
{
    return root && nodeUsesTriggeredAttacker(*root);
}

bool CountExpr::usesTriggeredDefendingPlayer() const
{
    return root && anyNode(*root, [](const Node &node) { return node.kind == Node::DefenderHand; });
}

bool CountExpr::usesTriggeredTargetPlayer() const
{
    return root && anyNode(*root, [](const Node &node) { return node.kind == Node::TriggeredTargetStat; });
}

QStringList CountExpr::usesTriggeredPlayerCounts() const
{
    QStringList values;
    if (!root) {
        return values;
    }
    anyNode(*root, [&values](const Node &node) {
        if (node.kind != Node::PlayerProp) {
            return false;
        }
        QString value;
        if (node.listName == QLatin1String("TriggeredAttackedTarget")) {
            value = QStringLiteral("TriggeredDefendingPlayer");
        } else if (node.listName == QLatin1String("TriggeredAttackedTargetAndYou")) {
            value = QStringLiteral("TriggeredAttackedTargetAndYou");
        } else if (node.listName == QLatin1String("TriggeredCardOwner")) {
            value = QStringLiteral("TriggeredCardOwner");
        } else if (node.listName == QLatin1String("TriggeredSourceController")) {
            value = QStringLiteral("TriggeredSourceController");
        } else if (node.listName == QLatin1String("DefinedNonTriggeredTarget")) {
            value = QStringLiteral("DefinedNonTriggeredTarget");
        }
        if (!value.isEmpty() && !values.contains(value)) {
            values.append(value);
        }
        return false;
    });
    return values;
}

QStringList CountExpr::usesTriggeredObjects() const
{
    // Only the objects the other uses* methods don't already report: the support check has a test for each.
    QStringList objects;
    if (!root) {
        return objects;
    }
    anyNode(*root, [&objects](const Node &node) {
        QString object;
        if (node.kind == Node::HistoryCast && node.castByTriggeredActivator) {
            object = QStringLiteral("TriggeredActivator");
        } else if (node.kind == Node::TriggeredPlayerProp || node.kind == Node::TriggeredPlayerView) {
            object = node.listName;
        } else if (node.kind == Node::ListProp) {
            object = node.listName;
        }
        static const QStringList reported = {"TriggeredBlocker",    "TriggeredSource",
                                             "TriggeredActivator",  "TriggeredCardController",
                                             "TriggerObjectsCards", "TriggerObjectsCurrentCastSpells",
                                             "TriggeredObject"};
        if (reported.contains(object) && !objects.contains(object)) {
            objects.append(object);
        }
        return false; // keep walking
    });
    return objects;
}

bool CountExpr::usesTriggeredPlayer() const
{
    return usesTriggeredTargetPlayer() || usesTriggeredPlayerNamed();
}

bool CountExpr::usesTriggeredPlayerNamed() const
{
    return root && anyNode(*root, [](const Node &node) {
               return node.kind == Node::TriggeredPlayerStat || node.kind == Node::TriggeredPlayerDomain ||
                      node.kind == Node::TriggeredPlayerDamageToOpps || node.kind == Node::TriggeredPlayerLifeStarted ||
                      node.kind == Node::TriggeredPlayerUntappedLands ||
                      node.kind == Node::TriggeredPlayerAttackedYou || node.kind == Node::HighestNonTriggered ||
                      (node.kind == Node::HistoryCast && node.castByTriggeredPlayer);
           });
}

bool CountExpr::usesTriggeredSpellAbilityTargets() const
{
    return root && anyNode(*root, [](const Node &node) {
               return node.kind == Node::ListProp && node.listName == QLatin1String("TriggeredSpellAbilityTargets");
           });
}

bool CountExpr::usesLibraryCards() const
{
    return root && anyNode(*root, [](const Node &node) {
               return node.kind == Node::LibraryCards || node.kind == Node::TopOfLibraryCmc ||
                      (node.kind == Node::Cards && node.library);
           });
}

bool CountExpr::libraryReadsOnlyCommanders() const
{
    bool any = false;
    bool onlyCommanders = true;
    if (root) {
        anyNode(*root, [&](const Node &node) {
            const bool libraryRead = node.kind == Node::LibraryCards || node.kind == Node::TopOfLibraryCmc ||
                                     (node.kind == Node::Cards && node.library);
            if (libraryRead) {
                any = true;
                onlyCommanders = onlyCommanders && node.kind == Node::Cards && node.commandersOnly;
            }
            return false; // walk everything
        });
    }
    return any && onlyCommanders;
}

bool CountExpr::countsRememberedInZone() const
{
    return root && anyNode(*root, [](const Node &node) {
               // `Remembered$Valid Creature.inZoneGraveyard` walks the list, but asks where each card is.
               return node.kind == Node::ListProp ? node.readsZone && node.listName == QLatin1String("Remembered")
                                                  : node.readsRemembered;
           });
}

bool CountExpr::usesEarlierMemory() const
{
    return root && anyNode(*root, [](const Node &node) {
               if (node.kind != Node::ListProp) {
                   return false;
               }
               return node.listName == QLatin1String("Remembered") || node.listName == QLatin1String("ChosenCard") ||
                      node.listName == QLatin1String("Revealed") || node.listName == QLatin1String("Imprinted");
           });
}

bool CountExpr::usesRevealedHand() const
{
    return root && anyNode(*root, [](const Node &node) { return node.targetHand; });
}

bool CountExpr::usesOwnHandCards() const
{
    return root && anyNode(*root, [](const Node &node) {
               return (node.kind == Node::HandCards && !node.targetHand) || (node.kind == Node::Cards && node.hand);
           });
}

bool CountExpr::usesExiledWith() const
{
    return root && anyNode(*root, [](const Node &node) {
               return node.kind == Node::ListProp && node.listName == QLatin1String("ExiledWith");
           });
}

bool CountExpr::usesTriggeredSpell() const
{
    return root && nodeUsesTriggeredSpell(*root);
}

bool CountExpr::readsOnlyTriggeredAbilityCost() const
{
    return usesTriggeredSpell() && !nodeReadsMoreThanAbilityCost(*root);
}

bool CountExpr::usesSacrificedThisTurn() const
{
    return root && nodeUsesSacrificedThisTurn(*root);
}

std::optional<int> CountExpr::evaluate(const BoardView &board) const
{
    if (!root) {
        return std::nullopt;
    }
    if (board.chainTargetsKnown && board.spellTargetedCard && !board.targetedCard &&
        !anyNode(*root, [](const Node &node) {
            return node.kind == Node::ListProp && node.listName == QLatin1String("SpellTargeted");
        })) {
        // The chain's target was a spell on the stack and the expression does not split spell from permanent
        // (`SpellTargeted$`), so `Targeted$` keeps meaning that spell (Illumination, Essence Backlash).
        BoardView withSpell = board;
        withSpell.targetedCard = board.spellTargetedCard;
        if (board.spellTargetedCard->powerKnown) {
            withSpell.targetPower = board.spellTargetedCard->power;
        }
        return evaluateNode(*root, withSpell);
    }
    return evaluateNode(*root, board);
}

std::optional<LifeComparison> LifeComparison::parse(const QString &prop)
{
    static const QRegularExpression form{QStringLiteral("^life(EQ|NE|GE|GT|LE|LT)(\\S+)$")};
    const QRegularExpressionMatch m = form.match(prop);
    if (!m.hasMatch()) {
        return std::nullopt;
    }
    return LifeComparison{m.captured(1), m.captured(2)};
}

bool LifeComparison::holds(int life, int against) const
{
    return passes(op, life, against);
}

} // namespace rules
