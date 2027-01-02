// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_VALID_SELECTOR_H
#define COCKATRICE_RULES_VALID_SELECTOR_H

#include <QHash>
#include <QList>
#include <QMap>
#include <QSet>
#include <QString>
#include <QStringList>
#include <atomic>
#include <cstdint>
#include <limits>
#include <memory>
#include <optional>
#include <vector>

namespace rules
{

/**
 * greatestPower / leastPower: the greatest and least power among the compared cards of one board read, per
 * controller. The compared set is the battlefield creatures (Forge's `greatestPower` pool); `allKnown` is false when
 * one of them might have a greater (or lesser) power the server can't read (an unknown type line or power), which
 * makes every comparison Unknown.
 */
struct PowerExtremes
{
    bool allKnown = false;
    int allMax = 0;
    int allMin = std::numeric_limits<int>::max(); ///< no creature read leaves it at the sentinel: leastPower is Unknown
    QHash<int, int> maxByController;              ///< controller id -> greatest power among their creatures
    QHash<int, int> minByController;              ///< controller id -> least power among their creatures
    QSet<int> unknownControllers;                 ///< controller id -> one of their creatures' power is unreadable
    /// leastToughness / greatestToughness: the same creature set, read for toughness. allKnown and
    /// unknownControllers are shared with the power extremes (a card's P/T is read together).
    int allMaxToughness = 0;
    int allMinToughness = std::numeric_limits<int>::max(); ///< sentinel like allMin: leastToughness is Unknown
    QHash<int, int> maxToughnessByController;
    QHash<int, int> minToughnessByController;
    /// lowestCMC / greatestCMC_Creature: the battlefield's mana values. cmcAllKnown is false when one
    /// permanent's mana value could not be read; allMinCMC is the least among every permanent and
    /// greatestCreatureCMC the greatest among creatures.
    bool cmcAllKnown = false;
    int allMinCMC = std::numeric_limits<int>::max();
    int greatestCreatureCMC = 0;
    /// yardGreatestPower: the greatest power among the cards of each graveyard group (yours and the
    /// opponents'). A card in a graveyard group compares against its own group; Known is false when a
    /// card's power in that group is unreadable.
    bool yourYardKnown = false;
    int yourYardMaxPower = 0;
    bool oppYardKnown = false;
    int oppYardMaxPower = 0;
    bool operator==(const PowerExtremes &) const = default;
};

/**
 * The most prominent colours among the battlefield permanents, from one board read (Forge's `MostProminentColor`).
 * Every colour tied for the most permanents is kept, in WUBRG order. `known` is false when an unreadable permanent's
 * colours could change the winner, so a property answers Unknown rather than guessing.
 */
struct BoardSummary
{
    bool known = false;
    QStringList mostProminentColors;
    /// MostProminentCreatureType: creatureTypesKnown is false when a battlefield creature's type line could not
    /// be read, which could change the most common subtype. The list holds every tied subtype.
    bool creatureTypesKnown = false;
    QStringList mostProminentCreatureTypes;
    bool operator==(const BoardSummary &) const = default;
};

/**
 * Board-wide extremes and summaries shared by every CardFacts built during one board read, so attaching them copies
 * one shared pointer instead of seven Qt containers and never allocates CardFactsCold.
 */
struct BoardReadFacts
{
    PowerExtremes powerExtremes;
    BoardSummary boardSummary;
    bool operator==(const BoardReadFacts &) const = default;
};

namespace detail
{

/// 8-byte copy-on-write intrusive-refcounted pointer for cold tails. Null means all fields are at their defaults and
/// incurs zero heap allocations on construct/copy/read.
template <class T> class ColdPtr
{
public:
    ColdPtr() noexcept = default;
    ColdPtr(const ColdPtr &other) noexcept : ptr_(other.ptr_)
    {
        if (ptr_) {
            ptr_->refs.fetch_add(1, std::memory_order_relaxed);
        }
    }
    ColdPtr(ColdPtr &&other) noexcept : ptr_(other.ptr_)
    {
        other.ptr_ = nullptr;
    }
    ColdPtr &operator=(const ColdPtr &other) noexcept
    {
        if (this != &other) {
            if (other.ptr_) {
                other.ptr_->refs.fetch_add(1, std::memory_order_relaxed);
            }
            release();
            ptr_ = other.ptr_;
        }
        return *this;
    }
    ColdPtr &operator=(ColdPtr &&other) noexcept
    {
        if (this != &other) {
            release();
            ptr_ = other.ptr_;
            other.ptr_ = nullptr;
        }
        return *this;
    }
    ~ColdPtr() noexcept
    {
        release();
    }

    [[nodiscard]] explicit operator bool() const noexcept
    {
        return ptr_ != nullptr;
    }
    [[nodiscard]] const T *get() const noexcept
    {
        return ptr_ ? &ptr_->value : nullptr;
    }
    [[nodiscard]] const T &orEmpty() const noexcept;
    [[nodiscard]] T &mut();
    void reset() noexcept
    {
        release();
        ptr_ = nullptr;
    }
    [[nodiscard]] bool operator==(const ColdPtr &other) const;

private:
    struct Node
    {
        std::atomic<uint32_t> refs{1};
        T value{};
        Node() = default;
        explicit Node(const T &v) : refs(1), value(v)
        {
        }
    };
    void release() noexcept;
    Node *ptr_ = nullptr;
};

} // namespace detail

struct CardFactsBoardContext;
struct CardFactsCold;

/**
 * What a selector needs to know about one card. The server fills it from Server_Card and the
 * card's script; typesKnown is false when the card has no script (most tokens).
 */
struct CardFacts
{
    /// the player ids an `OwnedBy <player spec>` property can name, filled by the caller that resolves
    /// the selector. -1 means that player is not known there, so the property answers Unknown, never No.
    struct OwnedByIds
    {
        int chosen = -1;             ///< the player an earlier ChoosePlayer picked
        int targeted = -1;           ///< the effect's targeted player
        int parentTarget = -1;       ///< the player an earlier link targeted
        int triggered = -1;          ///< the offered trigger's event player
        int triggeredTarget = -1;    ///< the player a DamageDone trigger's damage went to
        int triggeredDefender = -1;  ///< the player an attacker is attacking
        int targetedController = -1; ///< the controller of the effect's targeted card (`OwnedBy TargetedController`)
        /// `OwnedBy Spawner>TriggeredTarget` / `Spawner>TriggeredDefendingPlayer` / `Spawner>TriggeredPlayer`: the
        /// players of the trigger that spawned a reflexive trigger (-1 outside one).
        int spawnerTarget = -1;
        int spawnerDefender = -1;
        int spawnerPlayer = -1;
        bool operator==(const OwnedByIds &) const = default;
    };
    /// What a caller read of the card's place in the current combat, for the combat-reference forms
    /// (`attacking <player spec>`, `IsGoaded`, `enlisted`, `attackingAlone`, `blockingAlone`, `attackersBandedWith`,
    /// `hadToAttackThisCombat`, `TriggeredAttackers`, `attackedYouThisTurn`). Each form answers Unknown unless its
    /// Known flag is set: a caller that did not read the combat state never says "no".
    struct CombatRefs
    {
        bool attackingDefenderKnown : 1 = false;
        /// `attacking Player`: the attack's defender is a player itself, not a planeswalker or battle.
        bool attackingPlayerKnown : 1 = false;
        bool attackingPlayer : 1 = false;
        /// `attackingBattle`: the attack's defender is a battle (a permanent of the defending player's, typed Battle).
        bool attackingBattleKnown : 1 = false;
        bool attackingBattle : 1 = false;
        int attackingDefenderId = -1; ///< the player id the attacker is attacking (a planeswalker's controller)
        bool attackingAloneKnown : 1 = false;
        bool attackingAlone : 1 = false;
        bool blockingAloneKnown : 1 = false;
        bool blockingAlone : 1 = false;
        bool goadedKnown : 1 = false;
        bool goaded : 1 = false;
        bool enlistedKnown : 1 = false;
        bool enlistedThisCombat : 1 = false;
        bool bandedWithSourceKnown : 1 = false;
        bool bandedWithSource : 1 = false;
        bool hadToAttackKnown : 1 = false;
        bool hadToAttackThisCombat : 1 = false;
        bool triggeredAttackersKnown : 1 = false;
        bool isTriggeredAttacker : 1 = false;
        bool attackedYouThisTurnKnown : 1 = false;
        bool attackedYouThisTurn : 1 = false;
        /// How many creatures were declared as attackers in the combat now going on
        /// (`attackedThisCombat <op><n>`), from the turn history's per-combat count. -1 where the history is not read.
        int attackersThisCombat = -1;
        /// The card blocks an attacker controlled by the resolving player
        /// (`blockingCreatureYouCtrl`), or an attacker the source is attached to (`blockingEnchanted` /
        /// `blockingEquipped`; the facts carry one attachment relation, the call site's source).
        bool blockingYouCtrlKnown : 1 = false;
        bool blockingYouCtrl : 1 = false;
        bool blockingAttachedSourceKnown : 1 = false;
        bool blockingAttachedSource : 1 = false;
        /// `attackingSame`: it attacks the player, planeswalker or battle the source attacks. Unknown while the
        /// source has no attack to compare with.
        bool attackingSameKnown : 1 = false;
        bool attackingSame : 1 = false;
        /// `DefenderCtrlForRemembered`: controlled by the player a remembered attacker attacks (its attack's
        /// defender). Known only where a caller read both the remembered cards and the combat state.
        bool rememberedDefenderCtrlKnown : 1 = false;
        bool rememberedDefenderCtrl : 1 = false;
        bool operator==(const CombatRefs &) const = default;
    };
    /// A card object as (server serial, zone changes): which object each partner above is, including one that has
    /// since left, and which objects the resolving effect targets. `blockedByValidThisTurn ParentTarget|Targeted`
    /// compares them. The target lists are unset where the resolve's targets are not known.
    using ObjectRef = QPair<quint64, int>;
    /// Builds block-partner facts on demand so combat evaluations that never read `blockingValid` /
    /// `blockedValidThisTurn` / `blockedByValidThisTurn` avoid constructing facts for every partner.
    struct BlockPartnerSource
    {
        virtual ~BlockPartnerSource() = default;
        [[nodiscard]] virtual QList<std::shared_ptr<const CardFacts>> load(const QList<ObjectRef> &refs) const = 0;
    };
    /// `countersReceivedThisTurn_<cmp><n>_<kind>_You`: the counters put on this card this turn,
    /// from TurnHistory::countersAdded: who put them, the Forge counter name and the amount. Known only where the
    /// server read the history and it was not truncated; the selector sums them by putter and kind.
    struct CountersReceived
    {
        int putterId = -1;
        QString kind;
        int amount = 0;
        bool operator==(const CountersReceived &) const = default;
    };
    /// Reference card/zone name set for `sharesNameWith <ref>` / `doesNotShareNameWith <ref>`. `known` is true when
    /// every object in the reference set has a known name (or is nameless, CR 201.2, contributing nothing); false when
    /// the reference was not supplied or an entry's name could not be read.
    /// The reference objects' mana values, for `SharesCMCWith <ref>`: the card shares when its own mana value equals
    /// one of them. A partially known set can still answer Yes; `known` (every object's mana value was read) is what
    /// a No needs.
    struct ManaValueRef
    {
        bool known = false;
        QList<int> values;
        bool operator==(const ManaValueRef &) const = default;
    };
    struct NameRef
    {
        bool known = false;
        QStringList names;
        ManaValueRef manaValues;
        bool operator==(const NameRef &) const = default;
    };
    /// Reference card's types for `sharesCreatureTypeWith <ref>`.
    struct CreatureTypeRef
    {
        bool known = false;
        bool typesMutable = false;
        bool changeling = false;
        QStringList types;
        bool operator==(const CreatureTypeRef &) const = default;
    };
    /// Reference card's colours for `SharesColorWith <ref>` (full names, WUBRG order). `known` is true when every
    /// object of the reference set has known colours; an empty list is a colourless reference.
    struct ColorRef
    {
        bool known = false;
        QStringList colors;
        bool operator==(const ColorRef &) const = default;
    };
    /// One reference set for the shares-<Attr> properties (`sharesCardTypeWith Remembered`, ...): the names
    /// and types of the cards the reference holds. Both stay unknown when the resolve did not supply it, so the
    /// property answers Unknown rather than matching everything.
    struct CardSetRef
    {
        NameRef names;
        CreatureTypeRef types;
        /// `SharesColorWith Valid <selector>`: the colours of the cards the nested selector matched.
        ColorRef colors;
        bool operator==(const CardSetRef &) const = default;
    };
    /// `TriggeredCard` / `TriggeredAttacker` / `TriggeredNewCard` / `TriggeredTarget` as selector properties: the
    /// card is that object of the offered trigger being resolved. known is true only while that trigger's event
    /// supplied the object (a damage trigger that hit a player supplies no target card: it is known and matches no
    /// card); outside a trigger's resolve it is false, so the property is unanswerable rather than "every card".
    struct TriggerObjectRef
    {
        bool known : 1 = false;
        bool isObject : 1 = false;
        bool operator==(const TriggerObjectRef &) const = default;
    };

    // --- Hot inline non-bool fields ---
    quintptr identity = 0;
    QStringList types; ///< every word of the type line: "Legendary", "Creature", "Elf", ...
    int ownerId = -1;  ///< the owner's player id, -1 when not known
    int activePlayerId = -1;
    int enteredUnderId = -1;
    int power = 0;
    int toughness = 0;
    int basePower = 0;
    int baseToughness = 0;
    int baseLoyalty = 0;
    int cmc = 0;
    QStringList keywords; ///< keyword names as written after `K:`, e.g. "Flying", "Protection:Card.Red"
    QString zoneName;
    int graveyardDepth = -1;
    CombatRefs combat;
    QStringList colors;
    QMap<QString, int> counters;
    std::optional<int> xValue;
    std::optional<bool> chosenEvenOdd;
    int unlockedDoors = 0;
    QString name;
    QString manaCost;
    TriggerObjectRef triggeredCardObject;     ///< `TriggeredCard`: the event's card
    TriggerObjectRef triggeredAttackerObject; ///< `TriggeredAttacker`: the attack or block trigger's attacker
    TriggerObjectRef triggeredNewCardObject;  ///< `TriggeredNewCard`: the event's card in the zone it moved to
    TriggerObjectRef triggeredTargetObject;   ///< `TriggeredTarget`: the permanent the event was aimed at
    int controllerId = -1;
    int sourceControllerId = -1;
    int holderId = -1;
    /// Board-wide power extremes and colour/type summary shared across one board read.
    QStringList producedMana;
    std::shared_ptr<const BoardReadFacts> boardRead;
    /// Board/player-level name sets and permanent counts filled during scoped board reads.
    /// Kept separate from CardFactsCold so normal board reads never allocate or copy the 2.6 KB cold tail.
    detail::ColdPtr<CardFactsBoardContext> boardContext;
    /// Rare combat/history/reference/choice fields, allocated copy-on-write only when non-default.
    detail::ColdPtr<CardFactsCold> cold;

    // --- Packed 1-bit boolean flags ---
    bool typesKnown : 1 = false;
    bool tapped : 1 = false;
    bool youControl : 1 = false; ///< controlled by the player resolving the effect
    bool ownerKnown : 1 = false;
    bool youOwn : 1 = false; ///< owned by the player resolving the effect: the shortcut for `ownerId == you`
    bool controllerIsCorruptedKnown : 1 = false;
    bool controllerIsCorrupted : 1 = false;
    bool controllerDamagersKnown : 1 = false;
    bool controllerDamagedBySourceKnown : 1 = false;
    bool controllerDamagedBySource : 1 = false;
    bool controllerPermanentCountsKnown : 1 = false;
    bool notedPlayersKnown : 1 = false;
    bool sourceKnown : 1 = false;
    bool isSource : 1 = false; ///< the card whose effect is resolving
    bool offBattlefield : 1 = false;
    bool landPlayCause : 1 = false;
    bool onStackZone : 1 = false; ///< The object is on a stack (`inZoneStack`); a spell or an ability token alike
    bool abilityOnStack : 1 = false;
    bool activatedAbilityOnStack : 1 = false;
    bool targetPlayerKnown : 1 = false;  ///< controlledByTarget is meaningful (the effect has a player target)
    bool controlledByTarget : 1 = false; ///< controlled by the effect's targeted player (`TargetedPlayerCtrl`)
    bool targetedControllerKnown : 1 = false;
    bool controlledByTargetedController : 1 = false;
    bool chosenPlayerKnown : 1 = false;
    bool controlledByChosenPlayer : 1 = false;
    bool parentTargetKnown : 1 = false;
    bool controlledByParentTarget : 1 = false;
    bool targetedCardKnown : 1 = false;
    bool isTargetedCard : 1 = false;
    bool targetedOrControllerKnown : 1 = false;
    bool controlledByTargetedOrController : 1 = false;
    bool ownedByTargetKnown : 1 = false;
    bool ownedByTarget : 1 = false;
    bool triggeredTargetKnown : 1 =
        false; ///< controlledByTriggeredTarget is meaningful (a DamageDone trigger that damaged a player)
    bool controlledByTriggeredTarget : 1 =
        false; ///< controlled by the player the trigger's damage went to (`ControlledBy TriggeredTarget`)
    bool triggeredDefenderKnown : 1 = false;
    bool controlledByTriggeredDefender : 1 = false;
    bool triggeredPlayerKnown : 1 = false;
    bool controlledByTriggeredPlayer : 1 = false;
    bool spawnerTargetKnown : 1 = false;
    bool controlledBySpawnerTarget : 1 = false;
    bool spawnerDefenderKnown : 1 = false;
    bool controlledBySpawnerDefender : 1 = false;
    bool spawnerPlayerKnown : 1 = false;
    bool controlledBySpawnerPlayer : 1 = false;
    bool rememberedPlayerKnown : 1 = false;
    bool controlledByRememberedPlayer : 1 = false;
    bool rememberedControllerKnown : 1 = false;
    bool controlledByRememberedController : 1 = false;
    bool triggeredAttackerKnown : 1 = false;
    bool controlledByTriggeredAttacker : 1 = false;
    bool modifiedKnown : 1 = false;
    bool modified : 1 = false;
    bool sourceAttachedTo : 1 = false; ///< the source is attached to this card (EquippedBy, EnchantedBy)
    bool attachedToSource : 1 = false; ///< this card is attached to the source (`AttachedHere`; board facts only)
    bool changeling : 1 = false;       ///< K:Changeling: is every creature type
    bool typesMutable : 1 = false; ///< a static on the battlefield may change types, so type tests can't be answered
    bool powerKnown : 1 = false;   ///< power and toughness are meaningful (not `*`, and the card has a P/T)
    bool basePowerKnown : 1 = false;
    bool baseLoyaltyKnown : 1 = false;
    bool cmcKnown : 1 = false; ///< cmc is meaningful (the card's script is known, or it is a token or face-down: 0)
    bool keywordsKnown : 1 = false; ///< keywords lists the card's keywords (a battlefield permanent: its current ones)
    bool keywordsIncomplete : 1 = false;
    bool attacking : 1 = false;
    bool defenderKnown : 1 = false;
    bool defenderCtrl : 1 = false;
    bool blockingKnown : 1 = false; ///< blocking is meaningful; the server's combat state is not visible to factsOf
    bool blocking : 1 = false;
    bool unblockedKnown : 1 = false; ///< Unblocked is meaningful (set from the server's combat state)
    bool unblocked : 1 = false;      ///< an attacking creature no blockers were declared for
    bool blockedKnown : 1 = false;
    bool blocked : 1 = false;
    bool blockingSourceKnown : 1 = false;
    bool blockingSource : 1 = false;
    bool blockedBySourceKnown : 1 = false;
    bool blockedBySource : 1 = false;
    bool blockingTriggeredAttackerKnown : 1 = false;
    bool blockingTriggeredAttacker : 1 = false;
    bool blockedThisTurnKnown : 1 = false;
    bool turnedFaceUpKnown : 1 = false;
    bool turnedFaceUp : 1 = false;
    bool blockedThisTurn : 1 = false;
    bool blockedSinceUpkeepKnown : 1 = false;
    bool blockedOrBeenBlockedSinceUpkeep : 1 = false;
    bool blockingRememberedKnown : 1 = false;
    bool blockingRemembered : 1 = false;
    bool blockedRememberedKnown : 1 = false;
    bool blockedRemembered : 1 = false;
    bool blockedByRememberedKnown : 1 = false;
    bool blockedByRemembered : 1 = false;
    bool topOfZoneKnown : 1 = false;
    bool isTopOfZone : 1 = false;
    bool topCreatureKnown : 1 = false;
    bool isTopCreatureOfZone : 1 = false;
    bool equippedByTargetedKnown : 1 = false;
    bool equippedByTargeted : 1 = false;
    bool bottomOfZoneKnown : 1 = false;
    bool isBottomOfZone : 1 = false;
    bool aboveSourceKnown : 1 = false;
    bool aboveSource : 1 = false;
    bool directlyAboveSource : 1 = false;
    bool attackingYouKnown : 1 = false;
    bool attackingYou : 1 = false;
    bool attackingYourPermanent : 1 = false; ///< the attack is on your planeswalker or battle, not on you
    bool attackingYouIsDirect : 1 = false;   ///< `attackingYou` means the player alone (an attack declaration's gate)
    bool attackingYouLkiKnown : 1 = false;
    bool attackingYouLki : 1 = false;
    bool tokenKnown : 1 = false; ///< isToken is meaningful
    bool isToken : 1 = false;
    bool copiedSpellKnown : 1 = false;
    bool copiedSpell : 1 = false;
    bool isEmblem : 1 = false; ///< CR 114.5: an emblem rather than a card or permanent
    bool kickedKnown : 1 = false;
    bool kicked : 1 = false;
    bool extraCostRepeatedKnown : 1 = false;
    bool extraCostRepeated : 1 = false;
    bool teamworkKnown : 1 = false; ///< `Teamwork`: the teamwork additional cost was paid (CR 702.194b)
    bool teamwork : 1 = false;
    bool bargainedKnown : 1 = false; ///< `bargained`: the bargain additional cost was paid (CR 702.166b)
    bool bargained : 1 = false;
    bool escapedKnown : 1 = false; ///< `escaped`: cast from a graveyard with an escape ability (CR 702.138b)
    bool escaped : 1 = false;
    bool surgedKnown : 1 = false; ///< `surged`: cast for its surge cost (CR 702.117a)
    bool surged : 1 = false;
    bool solvedKnown : 1 = false; ///< `IsSolved`: a Case's solved designation
    bool solved : 1 = false;
    bool exertedKnown : 1 = false;
    bool exerted : 1 = false;
    bool evokedKnown : 1 = false;
    bool evoked : 1 = false;
    bool blitzedKnown : 1 = false;
    bool blitzed : 1 = false;
    bool dashedKnown : 1 = false;
    bool dashed : 1 = false;
    bool impendedKnown : 1 = false;
    bool impended : 1 = false;
    bool warpedKnown : 1 = false;
    bool warped : 1 = false;
    bool webSlingedKnown : 1 = false;
    bool webSlinged : 1 = false;
    bool castFromKnown : 1 = false;
    bool altCostKindKnown : 1 = false;
    bool madnessKnown : 1 = false;
    bool madness : 1 = false;
    bool promisedGiftKnown : 1 = false;
    bool promisedGift : 1 = false;
    bool unearthedKnown : 1 = false;
    bool unearthed : 1 = false;
    bool castThisTurnKnown : 1 = false;
    bool castThisTurn : 1 = false;
    bool castNumberThisTurnKnown : 1 = false;
    bool activatedKnown : 1 = false;
    bool activatedThisTurn : 1 = false;
    bool spentFromKnown : 1 = false;
    bool commanderKnown : 1 = false; ///< isCommander is meaningful (the server knows the card's commander flag)
    bool isCommander : 1 = false;
    bool ringbearerKnown : 1 = false; ///< isRingbearer is meaningful (the server tracks the Ring-bearer designation)
    bool isRingbearer : 1 = false;    ///< `IsRingbearer`: the permanent is its controller's Ring-bearer
    bool sourceChosenKnown : 1 = false;
    bool sourceChosenModeKnown : 1 = false;
    bool paired : 1 = false;
    bool pairedWithSource : 1 = false;
    bool chosenCardKnown : 1 = false;
    bool isChosenCard : 1 = false;
    bool colorsKnown : 1 = false;
    bool rememberedKnown : 1 = false;
    bool isRemembered : 1 = false;
    bool imprintedKnown : 1 = false;
    bool isImprinted : 1 = false;
    bool exiledWithSourceKnown : 1 = false;
    bool exiledWithSource : 1 = false;
    bool hauntedBySourceKnown : 1 = false;
    bool hauntedBySource : 1 = false;
    bool exiledByYouKnown : 1 = false;
    bool exiledByYou : 1 = false;
    bool surveilledKnown : 1 = false;
    bool surveilledThisTurn : 1 = false;
    bool countersKnown : 1 = false; ///< every counter on the card appears in counters (none unnamed)
    bool dealtDamageKnown : 1 = false;
    bool dealtDamage : 1 = false;
    bool wasDealtNonCombatDamageKnown : 1 = false;
    bool wasDealtNonCombatDamage : 1 = false;
    bool dealtDamageByKnown : 1 = false;
    bool dealtDamageByThisTurn : 1 = false;
    bool dealtDamageToYouKnown : 1 = false;
    bool dealtDamageToYou : 1 = false;
    bool dealtDamageToOppKnown : 1 = false;
    bool dealtDamageToOpp : 1 = false;
    bool dealtCombatDamageByKnown : 1 = false;
    bool dealtCombatDamageByThisTurn : 1 = false;
    bool dealtDamageEarlier : 1 = false;
    bool dealtCombatDamageEarlier : 1 = false;
    bool dealtDamageEarlierUnknown : 1 = false;
    bool dealtCombatDamageToCreatureKnown : 1 = false;
    bool dealtCombatDamageToCreatureThisTurn : 1 = false;
    bool dealtCombatDamageToPlayerKnown : 1 = false;
    bool dealtCombatDamageToPlayerThisTurn : 1 = false;
    bool dealtCombatDamageToYouKnown : 1 = false;
    bool dealtCombatDamageToYouThisTurn : 1 = false;
    bool damagedByKnown : 1 = false;
    bool blockPartnersKnown : 1 = false;
    bool attackedBattleKnown : 1 = false;
    bool attackedBattleThisTurn : 1 = false;
    bool equippedKnown : 1 = false;
    bool equipped : 1 = false;
    bool enchantedKnown : 1 = false;
    bool enchanted : 1 = false;
    bool attachedKnown : 1 = false;
    bool attached : 1 = false;
    bool attachedToTypesKnown : 1 = false;
    bool attachedToChangeling : 1 = false; ///< the host is every creature type
    bool attachedCardsKnown : 1 = false;
    bool stackTargetsKnown : 1 = false;
    bool attachedToPlayerKnown : 1 = false;
    bool attachedToPlayerIsYouKnown : 1 = true;
    bool attachedToPlayerIsYou : 1 = false;             ///< the host player is the resolving player
    bool attachedToPlayerEnchantedBySource : 1 = false; ///< the source enchants that player (`Player.EnchantedBy`)
    bool youControlKnown : 1 = true;
    bool monstrousKnown : 1 = false;
    bool monstrous : 1 = false;
    bool enteredKnown : 1 = false;
    bool controlledSinceTurnKnown : 1 = false;
    bool controlledSinceTurnStart : 1 = false;
    bool cameUnderControlKnown : 1 = false;
    bool cameUnderControlSinceUpkeep : 1 = false;
    bool castSaSourceKnown : 1 = false;
    bool castSaSource : 1 = false;
    bool castSaSourceManaCostKnown : 1 = false;
    bool castSaSourceManaCost : 1 = false;
    bool attackedKnown : 1 = false;
    bool attackedThisTurn : 1 = false;
    bool attackedLastTurnKnown : 1 = false;
    bool attackedLastTurn : 1 = false;
    bool countersReceivedThisTurnKnown : 1 = false;
    bool faceDownKnown : 1 = false;
    bool faceDown : 1 = false;
    bool drawnKnown : 1 = false;
    bool drawnThisTurn : 1 = false;
    bool discardedThisTurnKnown : 1 = false;
    bool discardedThisTurn : 1 = false;
    bool enteredThisTurn : 1 = false;
    bool suspendedKnown : 1 = false;
    bool suspended : 1 = false;
    bool adventureCardKnown : 1 = false;
    bool adventureCard : 1 = false;
    bool adventureSpellKnown : 1 = false;
    bool adventureSpell : 1 = false;
    bool doubleFacedKnown : 1 = false;
    bool doubleFaced : 1 = false;
    bool transformedKnown : 1 = false;
    bool transformed : 1 = false;
    bool noAbilitiesKnown : 1 = false;
    bool noAbilities : 1 = false;
    bool hasManaAbility : 1 = false;
    bool manaFactsKnown : 1 = false;
    bool producedManaKnown : 1 = false;
    bool sourceProducedManaKnown : 1 = false;
    bool hasActivatedAbility : 1 = false;
    bool hasOtherActivatedAbility : 1 = false;
    bool hasTapAbility : 1 = false;
    bool hasNonTapActivatedAbility : 1 = false;
    bool hasExhaustAbility : 1 = false;
    bool activatedAbilitiesKnown : 1 = false;
    bool renownedKnown : 1 = false;
    bool renowned : 1 = false;
    bool milledThisTurnKnown : 1 = false;
    bool milledThisTurn : 1 = false;
    bool enteredYourHandKnown : 1 = false;
    bool enteredYourHand : 1 = false;
    bool crewedThisTurnKnown : 1 = false;
    bool crewedThisTurn : 1 = false;
    bool saddledThisTurnKnown : 1 = false;
    bool saddledThisTurn : 1 = false;
    bool harnessedKnown : 1 = false;
    bool harnessed : 1 = false;
    bool tributeDeclinedKnown : 1 = false;
    bool tributeDeclined : 1 = false;
    bool hasDevouredKnown : 1 = false;
    bool hasDevoured : 1 = false;
    bool fullyUnlockedKnown : 1 = false;
    bool fullyUnlocked : 1 = false;
    bool unlockedDoorsKnown : 1 = false;
    bool suspectedKnown : 1 = false;
    bool isSuspected : 1 = false;
    bool foretoldKnown : 1 = false;
    bool foretold : 1 = false;
    bool preparedKnown : 1 = false;
    bool prepared : 1 = false;
    bool activePlayerKnown : 1 = false;
    bool controlledByActivePlayer : 1 = false;
    bool nameKnown : 1 = false;
    bool nameless : 1 = false;
    bool manaCostKnown : 1 = false;
    bool nameBothHalves : 1 = false;
    bool triggeredProducedManaKnown : 1 = false;
    bool triggeredCardsKnown : 1 = false;
    bool isTriggeredCardsMember : 1 = false;
    bool libraryCreatureTypesKnown : 1 = false;
    bool chosenCardsEmptyKnown : 1 = false;
    bool imprintedCardsEmptyKnown : 1 = false;
    bool lastCastColorKnown : 1 = false;
    /// WUBRG bitmask for `SharesColorWith LastCastThisTurn` (kept inline so casting a spell never allocates cold).
    uint8_t lastCastColorMask : 5 = 0;

    CardFacts();
    CardFacts(const CardFacts &);
    CardFacts(CardFacts &&) noexcept;
    CardFacts &operator=(const CardFacts &);
    CardFacts &operator=(CardFacts &&) noexcept;
    ~CardFacts();

    [[nodiscard]] const CardFactsBoardContext &boardContextData() const noexcept;
    [[nodiscard]] CardFactsBoardContext &mutableBoardContext();
    template <class T> void setBoardContext(T CardFactsBoardContext::*field, const T &value);
    [[nodiscard]] const CardFactsCold &coldData() const noexcept;
    [[nodiscard]] CardFactsCold &mutableCold();
    template <class T> void setCold(T CardFactsCold::*field, const T &value);
    [[nodiscard]] const BoardReadFacts &boardData() const noexcept;
    [[nodiscard]] BoardReadFacts &mutableBoardRead();
    void setLastCastColors(bool known, const QStringList &colorNames);
    [[nodiscard]] ColorRef lastCastColors() const;

    /// Compared by the undo snapshots: defaulted, so no field can be forgotten. The shared facts compare by
    /// address, which can only call equal facts different.
    bool operator==(const CardFacts &) const;
};

static_assert(sizeof(CardFacts) <= 512, "Keep rules::CardFacts compact; put rare fields in CardFactsCold");

/**
 * Board/player-level name sets and permanent counts populated on scoped board reads, kept separate from
 * CardFactsCold so normal cards never allocate or copy the rare cold tail.
 */
struct CardFactsBoardContext
{
    QHash<QString, int> controllerPermanentCounts;
    CardFacts::NameRef yourGraveyardNames;        ///< `YourGraveyard`
    CardFacts::NameRef graveyardNames;            ///< `Graveyard`
    CardFacts::NameRef battlefieldNames;          ///< `Battlefield`
    CardFacts::NameRef nonTokenNames;             ///< `NonToken` (nontoken permanents on the battlefield)
    CardFacts::NameRef otherYourBattlefieldNames; ///< `OtherYourBattlefield` (other permanents you control)
    CardFacts::NameRef roomYouCtrlNames;          ///< `Room.YouCtrl` (unlocked door names of Rooms you control)
    /// `TopOfLibrary`: the colours of the top card of the source controller's library, read by the server from the
    /// live library (Crown of Convergence). Unknown where no top card was read.
    CardFacts::ColorRef topOfLibraryColorRef;
    CardFacts::NameRef sourceNameRef;         ///< bare / `Self`
    CardFacts::CreatureTypeRef sourceTypeRef; ///< bare / `Self`
    CardFacts::ColorRef sourceColorRef;
    bool operator==(const CardFactsBoardContext &) const = default;
};

/**
 * Rare per-card facts stored behind CardFacts::cold so common cards stay compact with zero heap churn.
 */
struct CardFactsCold
{
    CardFacts::OwnedByIds ownedBy;
    /// `ControlledBy NextOpponentToYourLeft`: the seat after the caster's in turn order; -1 where not read.
    int nextOpponentLeftId = -1;
    /// `ControlledBy ChoosingPlayer`: the player who made the charm / choice being resolved; -1 where not read.
    int choosingPlayerId = -1;
    std::vector<CardFacts> controllerDamagers;
    /// The players a `ControlledBy <player spec>` / `OwnedBy <player spec>` /
    /// `EnteredUnder <player spec>` property names beyond OwnedByIds. Empty / -1 means the caller did not resolve
    /// that player, which answers Unknown, never No.
    QList<int> rememberedPlayerIds; ///< the players an Effect remembered (`RememberedPlayerCtrl` / `...Own`)
    QHash<QString, QList<int>> notedPlayers;
    int sourceEnchantedPlayerId = -1;
    int sourceHostControllerId = -1;
    /// The controller of the trigger's card, of the thing its effect was aimed at, and of the
    /// triggering spell or ability; -1 outside a trigger that supplies them.
    int triggeredCardControllerId = -1;
    /// The owner of the trigger's card (`sharesOwnerWith TriggeredCard`); -1 where not read.
    int triggeredCardOwnerId = -1;
    int triggeredTargetControllerId = -1;
    int triggeredSourceControllerId = -1;
    /// Identities (opaque, compared only) of the cards attached to this card when the facts were taken. A trigger
    /// watcher is attached to the card it judges when its identity is in this list (`Card.AttachedBy` and kin).
    QList<quintptr> attachedBy;
    /// How many kickers were paid, for Forge's indexed `kicked <n>` (read with kickedKnown).
    int timesKicked = 0;
    QString castFromZone;
    QString altCostKind;
    int castNumberThisTurn = 0;
    /// The mana spent to cast the card, per type in `WUBRGC` order (a ChangesZone `ManaSpent$ <colour>` reads it
    /// on the entering permanent); empty when the server did not record a payment, which leaves the question
    /// unanswered.
    QList<int> manaSpent;
    int spentFromLow[3] = {0, 0, 0};
    int spentFromHigh[3] = {0, 0, 0};
    QString sourceChosenType;
    QString sourceChosenColor;
    /// The card name the source stored (NameCard, `Server_Card::chosenName`), for `NamedCard`. Read with
    /// sourceChosenKnown; an empty name (nothing named yet) matches nothing.
    QString sourceChosenName;
    /// Double agenda: every name the source stored; `NamedCard` matches any of them. Empty: only sourceChosenName.
    QStringList sourceChosenNames;
    QString sourceChosenMode;
    QList<std::shared_ptr<const CardFacts>> damagedBySources;
    QList<std::shared_ptr<const CardFacts>> blockingNow;
    QList<std::shared_ptr<const CardFacts>> blockedThisTurnPartners;
    QList<std::shared_ptr<const CardFacts>> blockedByThisTurnPartners;
    QList<CardFacts::ObjectRef> blockingNowObjects;
    QList<CardFacts::ObjectRef> blockedThisTurnObjects;
    QList<CardFacts::ObjectRef> blockedByThisTurnObjects;
    std::shared_ptr<const CardFacts::BlockPartnerSource> blockPartnerSource;
    std::optional<QList<CardFacts::ObjectRef>> parentTargetObjects;
    std::optional<QList<CardFacts::ObjectRef>> targetedObjects;
    QStringList attachedToTypes;
    /// `AttachedTo <selector>`: the facts of the permanent this card is attached to, for the selector after the
    /// keyword (`AttachedTo Creature.YouCtrl`). Filled by the server from the live board; null when the caller did
    /// not read the host, which makes the nested selector Unknown rather than matching everything.
    std::shared_ptr<const CardFacts> attachedToFacts;
    /// `EnchantedBy <selector>` / `EquippedBy <selector>` / `FortifiedBy <selector>` / `AttachedBy <selector>`: the
    /// facts of the cards attached to this card. Empty when the caller did not read them (the plain, parameterless
    /// forms still read sourceAttachedTo and the equipped/enchanted flags).
    QList<std::shared_ptr<const CardFacts>> attachedCardFacts;
    QList<std::shared_ptr<const CardFacts>> targetCardFacts; ///< the card targets, as facts
    QList<int> targetPlayerIds;                              ///< the player targets, by player id
    int stackCasterId = -1; ///< who cast the stack object, for the `You` / `Opponent` target forms
    /// The resolving source's facts, for the source-relative attachment properties (`CanEnchantSource`,
    /// `CanBeEnchantedBy`, `CanEnchantEquippedBy`). Null where the caller did not read the source.
    std::shared_ptr<const CardFacts> sourceFacts;
    int attachedToPlayerId = -1;
    QList<CardFacts::CountersReceived> countersReceivedThisTurn;
    QString enteredFromZone;
    /// `canProduceSameManaTypeWith`: the source card's produced mana, read the same way.
    QStringList sourceProducedMana;
    /// `Mode$ Devotion | ValidPlayer$ You` statics this permanent carries: each adds one to its controller's devotion
    /// to every colour (Altar of the Pantheon), read by Count$Devotion.
    int devotionBonus = 0;
    CardFacts::NameRef attachedHostNameRef; ///< `Enchanted` / `Equipped`
    CardFacts::NameRef chosenCardNames;     ///< `ChosenCard` (names of the cards a ChooseCard link kept on the source)
    CardFacts::NameRef imprintedNames;      ///< `Imprinted` (names of the cards imprinted on the source)
    /// `ThisTurnCast`: the names of the spells cast this turn, for a Play pool that casts a card sharing one's name
    /// (Twinning Glass). The play handler supplies it; unknown where it did not.
    CardFacts::NameRef thisTurnCastNames;
    CardFacts::CreatureTypeRef attachedHostTypeRef; ///< `Enchanted` / `Equipped`
    /// `ChosenCard` / `Imprinted` for `sharesCreatureTypeWith`: the union over every such card (any shared subtype
    /// counts), so known is true only when every card's types are known.
    CardFacts::CreatureTypeRef chosenCardTypeRef;
    CardFacts::CreatureTypeRef imprintedTypeRef;
    /// `Targeted` / `TriggeredCard` for the shares-<Attr> tests: the card the effect targets, and the card that set the
    /// trigger off. Not known unless the caller that resolves the effect supplies it.
    CardFacts::NameRef targetedNames;
    CardFacts::NameRef triggeredCardNames;
    CardFacts::CreatureTypeRef targetedTypeRef;
    CardFacts::CreatureTypeRef triggeredCardTypeRef;
    /// `sharesCreatureTypeWith Commander` (CR 205.3m, 903.3): the creature types of the creature cards that are the
    /// judging player's commanders, any shared subtype counting. Unknown unless a SpellCast event supplies it.
    CardFacts::CreatureTypeRef commanderTypeRef;
    CardFacts::CardSetRef rememberedRef; ///< `Remembered` (cards an earlier link of this resolve remembered)
    CardFacts::CardSetRef sacrificedRef; ///< `Sacrificed` (cards the ability's own cost sacrificed)
    CardFacts::CreatureTypeRef
        attachedBySacrificedTypeRef;            ///< `AttachedBy Sacrificed` (the host a sacrificed Aura was on)
    CardFacts::CardSetRef exiledRef;            ///< `Exiled` (cards an earlier link of this resolve exiled)
    CardFacts::CardSetRef discardedRef;         ///< `Discarded` (cards the ability's own cost discarded)
    CardFacts::CardSetRef triggeredCardsRef;    ///< `TriggeredCards` (every object of the offered trigger)
    CardFacts::CardSetRef triggeredAttackerRef; ///< `TriggeredAttacker` / `TriggeredAttackerLKICopy`
    /// `shares<Attr>With Valid <selector>` (also `ValidExile <selector>`): the cards matching
    /// the nested selector, keyed by the reference as written ("Valid Creature.YouCtrl"). The server fills a key
    /// from the live board; a missing key leaves the reference unanswerable (Unknown), never "every card".
    QHash<QString, CardFacts::CardSetRef> selectorRefs;
    /// `SharesColorWith` references: bare / `Self`, `Enchanted` / `Equipped`, `ChosenCard`, `Imprinted`, `Targeted`
    /// and `TriggeredCard` / `TriggeredCardLKICopy`.
    CardFacts::ColorRef attachedHostColorRef;
    CardFacts::ColorRef chosenCardColorRef;
    CardFacts::ColorRef imprintedColorRef;
    CardFacts::ColorRef targetedColorRef;
    CardFacts::ColorRef triggeredCardColorRef;
    /// `TriggeredProduced`: the mana letters the triggering event's tap produced (TapsForMana), as the offer
    /// recorded them. Unknown outside such an event, so the test is unanswerable there rather than "no colour".
    QString triggeredProducedMana;
    QStringList libraryProminentCreatureTypes;
    bool operator==(const CardFactsCold &) const = default;
};

namespace detail
{

template <class T> inline void ColdPtr<T>::release() noexcept
{
    if (ptr_ && ptr_->refs.fetch_sub(1, std::memory_order_acq_rel) == 1) {
        delete ptr_;
    }
}

template <class T> inline const T &ColdPtr<T>::orEmpty() const noexcept
{
    static const T kEmpty{};
    return ptr_ ? ptr_->value : kEmpty;
}

template <class T> inline T &ColdPtr<T>::mut()
{
    if (!ptr_) {
        ptr_ = new Node();
    } else if (ptr_->refs.load(std::memory_order_acquire) != 1) {
        Node *copy = new Node(ptr_->value);
        release();
        ptr_ = copy;
    }
    return ptr_->value;
}

template <class T> inline bool ColdPtr<T>::operator==(const ColdPtr &other) const
{
    if (ptr_ == other.ptr_) {
        return true;
    }
    return orEmpty() == other.orEmpty();
}

} // namespace detail

inline CardFacts::CardFacts() = default;
inline CardFacts::CardFacts(const CardFacts &) = default;
inline CardFacts::CardFacts(CardFacts &&) noexcept = default;
inline CardFacts &CardFacts::operator=(const CardFacts &) = default;
inline CardFacts &CardFacts::operator=(CardFacts &&) noexcept = default;
inline CardFacts::~CardFacts() = default;
inline bool CardFacts::operator==(const CardFacts &) const = default;

inline const CardFactsBoardContext &CardFacts::boardContextData() const noexcept
{
    return boardContext.orEmpty();
}

inline CardFactsBoardContext &CardFacts::mutableBoardContext()
{
    return boardContext.mut();
}

template <class T> inline void CardFacts::setBoardContext(T CardFactsBoardContext::*field, const T &value)
{
    if (boardContextData().*field != value) {
        mutableBoardContext().*field = value;
    }
}

inline const CardFactsCold &CardFacts::coldData() const noexcept
{
    return cold.orEmpty();
}

inline CardFactsCold &CardFacts::mutableCold()
{
    return cold.mut();
}

template <class T> inline void CardFacts::setCold(T CardFactsCold::*field, const T &value)
{
    if (coldData().*field != value) {
        mutableCold().*field = value;
    }
}

inline const BoardReadFacts &CardFacts::boardData() const noexcept
{
    static const BoardReadFacts kEmpty{};
    return boardRead ? *boardRead : kEmpty;
}

inline BoardReadFacts &CardFacts::mutableBoardRead()
{
    if (!boardRead) {
        boardRead = std::make_shared<BoardReadFacts>();
    } else if (boardRead.use_count() != 1) {
        boardRead = std::make_shared<BoardReadFacts>(*boardRead);
    }
    return const_cast<BoardReadFacts &>(*boardRead);
}

inline void CardFacts::setLastCastColors(bool known, const QStringList &colorNames)
{
    lastCastColorKnown = known;
    lastCastColorMask = 0;
    if (!known) {
        return;
    }
    for (const QString &color : colorNames) {
        if (color.compare(QLatin1String("White"), Qt::CaseInsensitive) == 0) {
            lastCastColorMask |= 1u << 0;
        } else if (color.compare(QLatin1String("Blue"), Qt::CaseInsensitive) == 0) {
            lastCastColorMask |= 1u << 1;
        } else if (color.compare(QLatin1String("Black"), Qt::CaseInsensitive) == 0) {
            lastCastColorMask |= 1u << 2;
        } else if (color.compare(QLatin1String("Red"), Qt::CaseInsensitive) == 0) {
            lastCastColorMask |= 1u << 3;
        } else if (color.compare(QLatin1String("Green"), Qt::CaseInsensitive) == 0) {
            lastCastColorMask |= 1u << 4;
        }
    }
}

inline CardFacts::ColorRef CardFacts::lastCastColors() const
{
    ColorRef out;
    out.known = lastCastColorKnown;
    if (!lastCastColorKnown || lastCastColorMask == 0) {
        return out;
    }
    static constexpr const char *kNames[5] = {"White", "Blue", "Black", "Red", "Green"};
    for (int i = 0; i < 5; ++i) {
        if (lastCastColorMask & (1u << i)) {
            out.colors.append(QLatin1String(kNames[i]));
        }
    }
    return out;
}

/// A face's colours as full names in WUBRG order, from its `Colors:` line (`red`, `white,blue`) when it
/// has one, else from the coloured symbols of its mana cost (hybrid and Phyrexian symbols included). False when the
/// mana cost can't be read.
bool faceColors(const QString &colorsLine, const QString &manaCost, QStringList &out);

/// CR 702.114: true when one of the keyword lines is `Devoid`, a characteristic-defining ability that
/// makes the card colourless in every zone. Callers drop the colours faceColors derived.
bool keywordsHaveDevoid(const QStringList &keywords);

enum class Match
{
    No,
    Yes,
    Unknown, ///< the answer depends on types the server does not know
};

/// How many times, on this thread, a selector met a board comparison (greatestPower, leastToughness,
/// MostProminentColor, lowestCMC, ...) the facts carry no board read for, and answered Unknown. A caller that keeps
/// answers compares it before and after a read: a read that met one judged from facts with the board left out.
quint64 boardReadMissCount();

/// Three-valued AND.
inline Match both(Match a, Match b)
{
    if (a == Match::No || b == Match::No) {
        return Match::No;
    }
    return (a == Match::Unknown || b == Match::Unknown) ? Match::Unknown : Match::Yes;
}

namespace detail
{
/// Three-valued NOT.
inline Match negateMatch(Match m)
{
    return m == Match::Yes ? Match::No : m == Match::No ? Match::Yes : Match::Unknown;
}
} // namespace detail

/// Whether @p term appears as a positive property of @p valid (`Card.IsRemembered`, but not `Card.!IsRemembered`).
bool namesTerm(const QString &valid, const QString &term);

class ValidSelector;

namespace detail
{

struct CompiledPropExtra;

/// A single selector property compiled once by ValidSelector::parse() so matching dispatches on a compact enum
/// instead of re-parsing raw strings and regexes down a long else-if ladder.
struct CompiledProp
{
    enum class Kind : uint16_t
    {
        Unknown = 0,

        // Mana abilities
        HasManaAbility,
        CanProduceManaColor,
        HasAbility,
        CanProduceSameManaType,

        // Nested / player-spec / reference matchers
        IsTargeting,
        DamagedBy,
        AttachedToSelector,
        AttachedCards,
        ControlledByDamagers,
        ControlledByDamagedBySource,
        ControlledByPlayerSpec,
        OwnedByPlayerSpec,
        EnteredUnderPlayerSpec,
        AttackingPlayer,
        BlockPartners,
        Shares,

        // Board extremes / summaries
        PowerExtreme,
        ToughnessExtreme,
        LowestCMC,
        GreatestCreatureCMC,
        YardGreatestPower,
        GreatestRememberedCMC,
        MostProminentCreatureType,
        MostProminentColor,
        MostProminentCreatureTypeInLibrary,
        AllColors,

        // Exact boolean / state / combat / cast properties
        YouCtrl,
        OppCtrl,
        ActivePlayerCtrl,
        TriggeredDefenderCtrlOnly,
        Modified,
        YouOwn,
        OppOwn,
        OwnerDoesntControl,
        TargetedCard,
        IsSource,
        Other,
        Above,
        DirectlyAbove,
        InZoneStack,
        SourceAttachedTo,
        AttachedHere,
        Attached,
        FortifiedBy,
        CanEnchantSource,
        CanBeEnchantedBy,
        CanEnchantEquippedBy,
        EquippedByEnchanted,
        Tapped,
        DefenderCtrl,
        Attacking,
        BlockedThisCombat,
        Unblocked,
        Blocked,
        BlockingSource,
        BlockedBySource,
        BlockedThisTurn,
        TurnedFaceUpThisTurn,
        BlockedSinceUpkeep,
        BlockingRemembered,
        BlockedRemembered,
        BlockedByRemembered,
        DefenderCtrlForRemembered,
        BlockingTriggeredAttacker,
        AttackingYou,
        AttackingYouOrYourPW,
        AttackingYouOrYourPWLKI,
        BlockingYouCtrl,
        BlockingAttachedSource,
        IsGoaded,
        Enlisted,
        AttackersBandedWith,
        HadToAttackThisCombat,
        TriggeredAttackers,
        AttackedYouThisTurn,
        AttackingSame,
        AttackedBattleThisTurn,
        AttackingBattle,
        Blocking,
        AttackingAlone,
        BlockingAlone,
        IsCommander,
        ChosenType,
        IsNotChosenType,
        ChosenColor,
        NamedCard,
        ChosenCard,
        ChosenCtrl,
        DrawnThisTurn,
        Suspended,
        AdventureCard,
        ThisTurnEnteredYourHand,
        FirstTurnControlled,
        CameUnderControlSinceLastUpkeep,
        CastSaSource,
        CastSaSourceManaCost,
        AttackedThisTurn,
        AttackedLastTurn,
        FaceDown,
        IsRingbearer,
        DealtDamageMarked,
        DealtDamageToAny,
        WasDealtNonCombatDamage,
        DealtDamageByThisTurn,
        DealtDamageToYouThisTurn,
        DealtDamageToOppThisTurn,
        DealtCombatDamageByThisTurn,
        DealtCombatDamageToCreature,
        DealtCombatDamageToPlayer,
        DealtCombatDamageToYou,
        DealtCombatDamageToAny,
        Equipped,
        Enchanted,
        HasCounters,
        Paired,
        PairedWith,
        IsMonstrous,
        Teamwork,
        Bargained,
        Escaped,
        Surged,
        IsSolved,
        ExertedThisTurn,
        SecondSpellCastThisTurn,
        CrewedThisTurn,
        SaddledThisTurn,
        Harnessed,
        TributeDeclined,
        HasDevoured,
        FullyUnlocked,
        IsSuspected,
        Foretold,
        Prepared,
        TopLibrary,
        TopGraveyard,
        TopGraveyardCreature,
        BottomLibrary,
        BottomGraveyard,
        EquippedByTargeted,
        InZone,
        InZoneBattlefield,
        InRealZoneBattlefield,
        IsRemembered,
        TriggeredCards,
        TriggerObject,
        IsImprinted,
        ExiledWithSource,
        HauntedBy,
        ExiledByYou,
        SurveilledThisTurn,
        DoubleFaced,
        Transformed,
        NoAbilities,
        IsRenowned,
        MilledThisTurn,
        DiscardedThisTurn,
        Token,
        CopiedSpell,
        Kicked,
        KickedCount,
        Madness,
        PromisedGift,
        IsUnearthed,
        ThisTurnCast,
        Activated,
        Blitzed,
        Impended,
        Dashed,
        Warped,
        WebSlinged,
        ExtraCostRepeated,
        Evoked,
        WasCastFromZone,
        WasCast,
        WasCastByYou,
        HasXCost,
        ManaCostExactGeneric,
        Historic,
        Outlaw,
        Permanent,
        Party,
        HasABasicLandType,
        HasANonBasicLandType,
        CostsHybridMana,
        CostsPhyrexianMana,
        ManaCostPartialBlue,
        Adventure,

        // Parameterized matchers
        ControllerControls,
        EnteredThisTurn,
        CountersReceived,
        PowerVsToughness,
        ChosenMode,
        AttachedToType,
        AttackedThisCombatCount,
        ManaFrom,
        AltCostKind,
        TopGraveyardDepth,
        ZoneEdgeType,
        ManaSpent,
        Color,
        Numeric,
        Keyword,
        Counter,
        TypeWord,
        Named,
    };

    enum class CmpOp : uint8_t
    {
        EQ = 0,
        NE,
        GE,
        LE,
        LT,
        GT,
        Even,
        Odd,
        Modulo,
        ChosenEvenOdd,
    };

    enum class StatKind : uint8_t
    {
        None = 0,
        Cmc,
        Power,
        Toughness,
        BasePower,
        BaseToughness,
        BaseLoyalty,
        TotalPT,
        NumColors,
        NumTypes,
    };

    Kind kind = Kind::Unknown;
    CmpOp cmpOp = CmpOp::EQ;
    StatKind stat = StatKind::None;
    StatKind rhsStat = StatKind::None;
    uint8_t subKind = 0;
    uint8_t negated : 1 = 0;
    uint8_t hadLeadingBang : 1 = 0;
    uint8_t isX : 1 = 0;
    uint8_t isValidShareRef : 1 = 0;
    uint8_t isLibrary : 1 = 0;
    uint8_t isTop : 1 = 0;
    uint8_t isPlayerForm : 1 = 0;
    uint8_t greatest : 1 = 0;
    int value = 0;
    int value2 = 0;
    QString text;
    std::shared_ptr<const CompiledPropExtra> extra;
};

} // namespace detail

/// The words ValidSelector::parse() reads beyond the plain ones; each is off unless the caller can answer it.
struct ValidSelectorParseOptions
{
    bool allowX = false;
    bool allowY = false;
    bool allowCombatRefs = false;
    bool allowNamedVar = false;
    bool allowStackAbilityBase = false;
    bool allowAttackingRefs = false;
    /// `blocked[By]ValidThisTurn ParentTarget|Targeted`: only for a caller whose facts carry the resolve's targets.
    bool allowTargetRefs = false;
};

/**
 * Forge's `Valid...` card expressions, the subset the server understands: comma-separated
 * alternatives of `Base[.prop+prop...]`, e.g. `Creature`, `Artifact,Enchantment`,
 * `Permanent.nonLand+OppCtrl`. Numeric tests (powerGE3, toughnessLE2, cmcGE4), withFlying style keyword tests,
 * attacking, blocking, nonToken and IsCommander / IsNotCommander are understood, as is the board-relative
 * greatestPower (with the `ControlledBy` qualifiers). Anything else (colors, X) makes the selector unsupported, and
 * the ability stays manual.
 */
class ValidSelector
{
public:
    /// @p allowY also accepts `powerLTY`-style tests; other X readers compute SVar X only.
    /// @p allowCombatRefs accepts `blockingSource`, `blockedBySource`, `blockedBySourceLKI`,
    /// `blockingTriggeredAttacker`, `blockedThisTurn` and the `*Remembered` combat forms: only a caller whose facts
    /// come from a board that fills them (serverrules::fillCombatRelations) and that refuses an Unknown answer may pass
    /// it; everywhere else they stay unsupported, so the ability is reported manual.
    /// @p allowNamedVar also accepts a stat test against any SVar name (`cmcLEFoo`); xVar then names that SVar. Only a
    /// caller that evaluates xVar (not a hardcoded `X`) may pass it.
    /// @p allowStackAbilityBase accepts the `Ability`, `Activated` and `Triggered` bases (an ability token on a
    /// stack): only a caller that scans stack objects may pass it.
    /// @p allowAttackingRefs accepts only the attacking forms (`attackingYouOrYourPW`, `attacking <player spec>`)
    /// when @p allowCombatRefs is false: they read the attacker's recorded defender and the player it is judged
    /// for, which needs no combat entry of the source itself (a cost that sacrificed the source). The
    /// source-relative forms (`blockingSource`, `blockedBySource`, ...) still need @p allowCombatRefs.
    using ParseOptions = ValidSelectorParseOptions;
    static ValidSelector parse(const QString &text, const ParseOptions &options = {});

    /// parse() with X, Y and named SVar tests enabled, for a caller that evaluates xVar as an SVar of @p svars (X or
    /// any named SVar the count parser reads). A stat test against an SVar that is missing or unreadable lands in
    /// unsupported, so the caller gets a selector it may keep (to bind xVar later) only when the value is readable.
    /// @p allowCombatRefs and @p allowAttackingRefs as in parse().
    static ValidSelector parseWithSVars(const QString &text,
                                        const QMap<QString, QString> *svars,
                                        bool allowCombatRefs = false,
                                        bool allowAttackingRefs = false,
                                        bool allowTargetRefs = false);

    /// Unsupported parts of @p text for a caller that evaluates xVar as an SVar of @p svars (X or any named SVar the
    /// count parser reads). A stat test against an SVar that is missing or unreadable is reported as unsupported.
    /// @p allowCombatRefs and @p allowAttackingRefs as in parse().
    static QStringList unsupportedWithSVars(const QString &text,
                                            const QMap<QString, QString> *svars,
                                            bool allowCombatRefs = false,
                                            bool allowAttackingRefs = false,
                                            bool allowTargetRefs = false);

    /// A selector that names players rather than cards: a bare `You`, `Player` or `Opponent` (Forge's Affected$ of a
    /// static that changes what a player may do). Anything with properties, or any other word, is None.
    enum class PlayerWord
    {
        None,
        You,
        Player,
        Opponent,
    };
    static PlayerWord parsePlayerWord(const QString &text);

    /// A player word with the properties Forge writes after a dot or a plus: the base word (with `Player.Opponent` /
    /// `Player.Other` read as opponents) and `withMoreLandsThanYou`. A word with a property this does not know is
    /// unsupported, so a caller never silently ignores it.
    struct PlayerTerm
    {
        enum class Base
        {
            None,
            You,
            Player,
            Opponent,
        };
        Base base = Base::None;
        /// `withMoreLandsThanYou`: the player controls more lands than the source's controller.
        bool moreLandsThanYou = false;
        /// `withMostPermanentInPlay`: the player controls more permanents than each other player (a tie names
        /// nobody, like Forge's "more permanents than each other player").
        bool mostPermanents = false;

        [[nodiscard]] bool isSupported() const
        {
            return base != Base::None;
        }
        /// Whether the base word allows a player who is (@p isController) the source's controller.
        [[nodiscard]] bool allows(bool isController) const;
        /// The more-lands property against @p hasMoreLands (unset: the board can't be read). Yes without the property;
        /// Unknown never satisfies a restriction (a "can't" needs to be certain).
        [[nodiscard]] Match moreLands(std::optional<bool> hasMoreLands) const;
        /// The most-permanents property against @p hasMost (unset: the board can't be read). Yes without the
        /// property; Unknown never satisfies a restriction.
        [[nodiscard]] Match mostPermanentsMatch(std::optional<bool> hasMost) const;
    };
    static PlayerTerm parsePlayerTerm(const QString &text);

    [[nodiscard]] bool isSupported() const
    {
        return unsupported.isEmpty();
    }
    /// CONSERVATIVE REQUIREMENTS: the words every alternative requires (a positive base or property, never a
    /// negated or `non` one), so a card the selector matches has all of them. Empty when an alternative requires
    /// nothing this can name, or when the alternatives require different words. A caller asking "can this only
    /// match X?" compares these lists; a missing word answers no, never a wrong yes.
    [[nodiscard]] QStringList requiredWords() const;
    /// Every alternative asks for the source itself (`Card.Self`, `Card.ChosenModeTemur+Self`), so any other card is a
    /// firm No whatever its facts are. False for a selector without alternatives.
    [[nodiscard]] bool namesOnlySource() const;
    /// Every alternative asks for another `ChosenMode<Name>` than @p mode, the mode chosen for the source (empty:
    /// none), so with that source every card is a firm No whatever its facts are. False when any alternative has no
    /// such test.
    [[nodiscard]] bool ruledOutByChosenMode(const QString &mode) const;
    /// True when the selector uses an `X` numeric comparison (`cmcLEX`, `powerGEX`, ...).
    [[nodiscard]] bool usesX() const
    {
        return hasX;
    }
    /// Whether the `X` test reads the number an Effect stamped with `SetChosenNumber$` (`cmcEQChosen`, or `powerLEX`
    /// with `X:Count$ChosenNumber`): the caller binds it with bindX(). @p svars is the face holding the line.
    [[nodiscard]] bool readsChosenNumber(const QMap<QString, QString> &svars) const;
    /// The SVar a dynamic numeric test names ("X", "Y" or, with allowNamedVar, any SVar; empty without
    /// one).
    QString xVar;
    /// Parts the server can't evaluate, e.g. `cmcLE3`.
    QStringList unsupported;
    /// The selector text as parsed (names the selector when matches() answers Unknown).
    QString source;
    /// The selector reads the defending player (`DefenderCtrl`), so it can only be answered per attack.
    [[nodiscard]] bool usesDefender() const
    {
        return source.contains(QLatin1String("DefenderCtrl"));
    }
    /// The selector reads this turn's damage history (`DamagedBy`), so the caller has to fill
    /// CardFacts::damagedBySources (serverrules::fillDamagedByFacts) before matching.
    [[nodiscard]] bool readsDamagedBy() const
    {
        return source.contains(QLatin1String("DamagedBy"));
    }
    /// The selector reads the haunt link (`HauntedBy`), so the caller has to fill
    /// CardFacts::hauntedBySource (the trigger offer reads the game's haunt links) before matching.
    [[nodiscard]] bool readsHauntedBy() const
    {
        return source.contains(QLatin1String("HauntedBy"));
    }
    /// The nested `Valid <selector>` references the shares-with tests name (e.g.
    /// "Valid Creature.YouCtrl"), so a caller can fill CardFacts::selectorRefs for each of them.
    [[nodiscard]] QStringList shareValidRefs() const;

    [[nodiscard]] Match matches(const CardFacts &card) const;

    /// The keyword names the selector tests with `withX` / `withoutX` (each once).
    [[nodiscard]] QStringList keywordsRead() const;

    /// A property that holds for a player as it does for any card of the other kind (`!Dinosaur`, `nonCreature`,
    /// `!EnchantedBy`): the one `Any.<props>` of a `ValidTgts$` may keep the players for.
    [[nodiscard]] static bool isPlayerNeutralProp(const QString &prop);

    /// A copy whose own terms lose their precompiled nested selectors, so matching parses their text each time. Only
    /// this top level is stripped: a selector nested inside a property keeps its own precompiled form. Lets a test
    /// compare the precompiled path with the text-parsing one.
    [[nodiscard]] ValidSelector withoutPrecompiledNested() const;
    /// The texts of the nested selectors precompiled on this selector's terms, for a test to check that each is the
    /// exact text matching will look up.
    [[nodiscard]] QStringList precompiledNestedTexts() const;

    /// The value of `X` for `cmcLEX` style tests, worked out by the resolver from the ability's SVar. Used
    /// when the card's own facts carry no xValue; without either, an X test answers Unknown.
    void bindX(int value)
    {
        boundX = value;
    }

private:
    struct Term
    {
        QString base;
        QList<detail::CompiledProp> compiledProps;
        /// The base names a stack ability (`Ability`, `Activated`, `Triggered`), accepted only for a
        /// ValidStack-style caller.
        bool stackAbility = false;
    };
    QList<Term> alternatives;
    QStringList required; ///< precomputed by parse() for requiredWords()
    bool hasX = false;
    std::optional<int> boundX;

    static Match matchTerm(const Term &term, const CardFacts &card, const std::optional<int> &boundX);
};

/// The selector a keyword's quality word names (`Hexproof:Black`, `Hexproof:Instant`): a bare colour word (or its
/// `non`/`Colorless`/`MonoColor` kin) is the card's colour property (`Card.Black`), anything else is read as written.
ValidSelector keywordQualitySelector(const QString &quality);

/// The permanent card types (CR 110.4, 205.2a): the card types a permanent can have. Kindred is a card type but not
/// one of these; an instant or sorcery card is not a permanent.
const QStringList &permanentTypeWords();

/// CR 205.3d: true when @p word is one of the official creature subtypes (Elf, Human, ...), so a board read can
/// count the most prominent creature type.
bool isCreatureTypeWord(const QString &word);

} // namespace rules

#endif
