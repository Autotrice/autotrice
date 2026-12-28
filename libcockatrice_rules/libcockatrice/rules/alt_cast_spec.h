// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_ALT_CAST_SPEC_H
#define COCKATRICE_RULES_ALT_CAST_SPEC_H

#include "card_script.h"
#include "cost.h"
#include "restricted_mana.h"
#include "spell_ability_selector.h"
#include "static_condition.h"
#include "turn_history.h"
#include "valid_selector.h"

#include <QSet>
#include <QString>
#include <QStringList>
#include <optional>

namespace rules
{

/// The index an offered token carries when it stands for the library search of a TypeCycling keyword (TRIG-CYCLE):
/// `kTypeCyclingOfferBase + n` for the n-th (0-based) `TypeCycling` line of the face. Above every Saga chapter and
/// below the offers of a resolved Effect (kEffectTriggerOfferBase), so the resolver tests it first.
constexpr int kTypeCyclingOfferBase = 90000;
constexpr int kTypeCyclingOfferLimit = 90032; ///< at most this many TypeCycling lines on one face
[[nodiscard]] inline bool isTypeCyclingOffer(int offeredIndex)
{
    return offeredIndex >= kTypeCyclingOfferBase && offeredIndex < kTypeCyclingOfferLimit;
}

/**
 * What one `K:` line for an alternative or additional cast says (docs/forge-rules.md, "Alternative casts"):
 * Cycling,
 * TypeCycling (Landcycling and friends), Flashback, Unearth, Escape, Kicker, Multikicker, Buyback, and the
 * additional cost of a Splice (CR 702.46).
 * Parser only: nothing here casts, cycles or pays.
 *
 * Lines of any other keyword come back as None. A recognised keyword whose shape the parser does not
 * understand (an unparseable or non-mana-only cost, an extra field such as `ReduceCost$`, an Escape
 * without an exile part) keeps its kind but is not supported: the reasons say why.
 */
struct AltCastSpec
{
    enum Kind
    {
        None,         ///< not one of these keywords
        Cycling,      ///< `Cycling:<cost>`: discard this and pay the cost to draw a card
        TypeCycling,  ///< `TypeCycling:<type>:<cost>`: search for a card of `cardType`
        Flashback,    ///< `Flashback:<cost>`: cast from the graveyard, then exile
        Unearth,      ///< `Unearth:<cost>`: return from the graveyard until end of turn
        Escape,       ///< `Escape:<cost with ExileFromGrave<N/..>>`: cast from the graveyard
        Kicker,       ///< `Kicker:<cost>[:<cost>]`: optional additional cost(s)
        Multikicker,  ///< `Multikicker:<cost>`: optional additional cost, any number of times
        RepeatedCost, ///< `RepeatedCost:<cost>` (written by CardScript::parse, not a printed keyword): optional
                      ///< additional cost, any number of times, that is not kicker
        /// `AnnouncedCost:<cost>` (written by CardScript::parse, one line per announced count): paid as many times as
        /// the caster announced for that line while casting (Server_Card announced counts).
        AnnouncedCost,
        Buyback,   ///< `Buyback:<cost>`: optional additional cost; returns to hand
        Replicate, ///< `Replicate:<cost>`: optional additional cost, any number of times; copy it that many times
        Madness,   ///< `Madness:<cost>`: discarded, it is exiled and may be cast from exile for the cost
        Morph,     ///< `Morph:<cost>`: cast face down for {3}; turned face up any time for the cost (KW-MORPH);
                   ///< `Megamorph:<cost>` is this kind with `megamorph` set
        Disguise,  ///< `Disguise:<cost>`: Morph, and the face-down permanent has ward {2} (KW-MORPH)
        Foretell,  ///< `Foretell:<cost>`: exiled face down from hand; cast from exile on a later turn for this cost
        Miracle,   ///< `Miracle:<cost>`: the first card drawn this turn may be revealed and cast for the cost
        Prowl,     ///< `Prowl:<cost>`: cast from hand for the cost if a creature sharing a type dealt a player combat
                   ///< damage
        Surge,     ///< `Surge:<cost>`: cast for the cost if you (or a teammate) cast a spell this turn
        Mayhem,    ///< `Mayhem:<cost>`: cast from the graveyard for the cost if the card was discarded this turn
        Harmonize, ///< `Harmonize:<cost>`: cast from the graveyard for the cost; tap a creature to reduce it by its
                   ///< power, and the spell is exiled instead of going to the graveyard
        Sneak,     ///< `Sneak:<cost>`: cast during the declare blockers step for the cost, returning an unblocked
                   ///< attacker you control to hand; a permanent enters tapped and attacking
        Retrace,   ///< `Retrace`: cast from the graveyard for its own cost plus discarding a land (CR 702.81)
        JumpStart, ///< `Jump-start`: cast from the graveyard for its own cost plus discarding a card, then exiled
                   ///< (CR 702.133)
        BeamMeUp,  ///< `Beam me up:<cost>`: cast from the graveyard for the cost, returning a creature you control to
                   ///< hand; the spell is exiled as it leaves the stack
        Aftermath, ///< `Aftermath`: this half of a split card is cast only from the graveyard, then exiled (CR 702.127)
        Fuse,      ///< `Fuse`: both halves of a split card may be cast together from hand (CR 702.102)
        Plot,      ///< `Plot:<cost>`: special action at sorcery speed: exile from hand for the cost; cast it free on a
                   ///< later turn (CR 702.170)
        Splice,    ///< `Splice:<types>:<cost>`: as you cast a spell of one of the types, reveal this card from your
                   ///< hand and pay the cost to add its effect to that spell (CR 702.46)
        Disturb,   ///< `Disturb:<cost>`: cast from the graveyard transformed (the back face) for the cost (CR 702.146)
        MoreThanMeetsTheEye, ///< `More Than Meets the Eye:<cost>`: cast from hand converted (the back face)
    };

    Kind kind = None;
    /// The activation or additional cost. Escape: without the exile part.
    Cost cost;
    /// Kicker with two costs (`Kicker:1 W:U`): the second one.
    Cost secondCost;
    bool hasSecondCost = false;
    /// TypeCycling: the card type or selector as written (`Basic`, `Plains`, `Wizard`, `Land.Artifact`).
    QString cardType;
    /// TypeCycling: free text after the cost (`artifact land`), if any.
    QString description;
    /// Escape: how many other cards to exile from the graveyard, their selector as written
    /// (`Card.Other`), and whether the amount is `X` (then exileCount is 0 and the line is unsupported).
    int exileCount = 0;
    QString exileSelector;
    /// Morph: written `Megamorph:<cost>` (CR 702.37b): turned face up for the cost, it gets a +1/+1 counter.
    bool megamorph = false;
    /// Why the server can't use it (`cost:unknown`, `field:extra`, `escape:noexile`), for the coverage report.
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return kind != None && reasons.isEmpty();
    }

    /// TypeCycling: the library search the keyword stands for, as the `ChangeZone` link a spell would carry (`Basic` is
    /// `Land.Basic`; a selector with a dot or comma is kept). Valid only for kind TypeCycling.
    [[nodiscard]] ScriptAbility typeCyclingLink() const;

    /// Parses one `K:` value (without the `K:` prefix), as stored in CardFace::keywords.
    static AltCastSpec parse(const QString &keyword);

    /// The first supported line of @p wanted among @p face's keywords; kind None when there is none.
    static AltCastSpec firstSupported(const CardFace &face, Kind wanted);

    /// SPLICE: whether a spell with @p spellTypes may be spliced onto by this line (kind Splice). The written types
    /// are a comma list ("Arcane", "Instant,Sorcery"): the spell must have one of them.
    [[nodiscard]] bool spliceMatches(const QStringList &spellTypes) const;

    /// SPLICE: the first supported Splice line of @p face a spell with @p spellTypes may be spliced onto; kind None
    /// when there is none.
    static AltCastSpec firstSpliceFor(const CardFace &face, const QStringList &spellTypes);
};

/**
 * 20: the extra cost per mode or target of `K:Entwine:<cost>`, `K:Escalate:<cost>` and `K:Strive:<cost>`
 * (CR 702.41, 702.119, 702.38). Entwine is paid once to choose all modes, Escalate once per mode beyond the first,
 * Strive once per target beyond the first. Parser only: the cast payment charges it.
 */
struct ModeOrTargetCost
{
    enum Kind
    {
        None,
        Entwine,
        Escalate,
        Strive,
    };
    Kind kind = None;
    Cost cost;
    QStringList reasons; ///< why the line can't be used (`field:cost`, `cost:unknown`, ...)

    [[nodiscard]] bool isSupported() const
    {
        return kind != None && reasons.isEmpty();
    }

    /// Parses one `K:` value (without the `K:` prefix).
    static ModeOrTargetCost parse(const QString &keyword);
    /// The first supported line of @p wanted among @p face's keywords; kind None when there is none.
    static ModeOrTargetCost firstSupported(const CardFace &face, Kind wanted);
};

/// 20: the mode-pick key that stands for "all modes, paying the entwine cost". The cast answer keeps it in the spell's
/// cast modes (the resolver reads only the real mode names), so the payment knows the entwine cost was chosen.
inline const QString kEntwineModeKey = QStringLiteral("$entwine$");

/**
 * 17b: the required additional cost choice of `K:AlternateAdditionalCost:<A>:<B>[:<C>]` ("as an additional cost to
 * cast this spell, sacrifice a creature or discard a card"). There is no "none" option: it is an additional cost, so
 * even a free cast pays it, and the printed cost alone is never the price. Parser only: the server asks the caster
 * which option at cast and charges it.
 */
struct ExtraCostChoice
{
    bool has = false;      ///< the face has the keyword
    bool optional = false; ///< `K:Bargain`: the last option is "Don't pay" (an empty cost); the sacrifice is option 0
    /// `K:Teamwork:N` (CR 702.194): optional too; option 0 taps any number of creatures (the cost holds a one-creature
    /// tap pick that the payment widens) whose total power is at least this. Zero for every other choice.
    int teamworkPower = 0;
    QList<Cost> options; ///< one per cost field, in script order (an unusable field is kept so indexes stay aligned)
    QStringList texts;   ///< each option as written, for the prompt
    QStringList reasons; ///< why an option can't be used (`cost:Blight`, `cost:two-picks`, `cost:X`); none when all can

    [[nodiscard]] bool isSupported() const
    {
        return has && reasons.isEmpty() && !options.isEmpty();
    }

    /// The choice of @p face's first `AlternateAdditionalCost` line; has is false when it has none.
    static ExtraCostChoice forFace(const CardFace &face);
};

/// KW-TEAMWORK: whether a spell was cast with the teamwork additional cost, from the answer the server recorded
/// (@p recorded: -1 not asked, 0 no, 1 yes) and the spell's keyword lines. A spell without `K:Teamwork` was not cast
/// that way; one with it and no record (a manual cast) stays unknown.
[[nodiscard]] std::optional<bool> teamworkPaid(const QStringList &keywords, int recorded);

/// ALT-S3: `Condition$ Kicked` on an ability link ("if this spell was kicked"). Other Condition$ values and
/// `Condition$ Kicked <n>` are not this.
[[nodiscard]] bool hasKickedCondition(const ScriptAbility &link);
/// KW-EVOKE: `Condition$ Evoked` on an ability link ("if this permanent was cast for its evoke cost"). The server reads
/// the gate from the card; withoutKickedCondition strips it too.
[[nodiscard]] bool hasEvokedCondition(const ScriptAbility &link);
/// KW-SURGE: `Condition$ Surge` on an ability link ("if this spell's surge cost was paid"). The server reads the gate
/// from the card, as for Evoked; withoutKickedCondition strips it too.
[[nodiscard]] bool hasSurgedCondition(const ScriptAbility &link);
/// KW-BLITZ: `Condition$ Blitzed` on an ability link ("if this creature was cast for its blitz cost"). The server reads
/// the gate from the card, as for Evoked; withoutKickedCondition strips it too.
[[nodiscard]] bool hasBlitzedCondition(const ScriptAbility &link);

/// STATIC-OPTIONAL-COST: how a link's `Condition$ OptionalCost | ConditionOptionalPaid$ True|False` gate reads ("if
/// this spell's additional cost was paid"). Unreadable: any other shape.
enum class OptionalPaidGate
{
    None,
    IfPaid,
    IfNotPaid,
    Unreadable
};
[[nodiscard]] OptionalPaidGate optionalPaidGateOf(const ScriptAbility &link);
/// @p link without its `Condition$ OptionalCost` and `ConditionOptionalPaid$` parameters.
[[nodiscard]] ScriptAbility withoutOptionalPaidGate(const ScriptAbility &link);
/// STATIC-OPTIONAL-COST: @p face has a `Mode$ OptionalCost` static on its own spell ("you may pay N as an additional
/// cost") and a spell link or SVar that reads whether it was paid, so the server asks the caster when it resolves.
[[nodiscard]] bool readsOptionalCostPaid(const CardFace &face);

/// Whether @p face has the Bargain keyword and reads its bargained state (`Condition$ Bargain`, `Count$Bargained`,
/// `Card.Self+bargained`): the server then asks the caster whether the additional cost was paid.
[[nodiscard]] bool readsBargainedState(const CardFace &face);

/// The face's own `OptionalCost` static collects evidence, so `Collected$Amount` answers from its paid prompt.
[[nodiscard]] bool hasOwnCollectEvidenceCost(const CardFace &face);

/// GIFT (CR 702.174): a face with `K:Gift` and a `GiftAbility` SVar lets the caster promise an opponent a gift.
[[nodiscard]] bool hasGiftKeyword(const CardFace &face);
/// How a link's `ConditionPresent$ Card[.Self]+PromisedGift` gate reads. Unreadable: any other shape.
enum class GiftGate
{
    None,
    IfPromised,    ///< ConditionCompare$ EQ1
    IfNotPromised, ///< ConditionCompare$ EQ0
    Unreadable
};
[[nodiscard]] GiftGate giftGateOf(const ScriptAbility &link);
/// @p link without its gift gate parameters (ConditionPresent, ConditionCompare, ConditionZone, ConditionDefined$
/// Self).
[[nodiscard]] ScriptAbility withoutGiftGate(const ScriptAbility &link);
/// @p link without its `Condition$ Kicked`; the server reads the gate itself and runs or skips the link.
[[nodiscard]] ScriptAbility withoutKickedCondition(const ScriptAbility &link);

/**
 * ALT-COST: a spell's `S:Mode$ AlternativeCost` static ("you may cast this spell without paying its mana cost if you
 * control a commander", "exile a blue card from your hand rather than pay", "have an opponent gain 3 life"). Parser
 * only.
 *
 * Supported: `ValidSA$ Spell` or `Spell.Self` on the card itself (`ValidCard$ Card.Self`, `ValidPlayer$ You`), a
 * `Cost$` that is `0` or a cost the server can pay from the pool (mana, `PayLife<n>`), an `EffectZone$`, and a
 * condition
 * (`IsPresent$` with `PresentCompare$`, `Condition$ PlayerTurn|NotPlayerTurn`, `CheckSVar$`) that StaticCondition
 * reads. ALT-COST-PICK: one `ExileFromHand<N/valid>`, `Sac<N/valid>`, `Return<N/valid>`, `Discard<N/valid>`,
 * `tapXType<N/valid>` or `GainLife<N/Player.Opponent>` part is read into `picks` (the payer is asked which cards or
 * which opponent). Anything else (two such parts, other cost parts such as `Blight`, `ManaRestriction$`, `Secondary$`,
 * an unreadable condition) keeps the kind but is not supported: the reasons say why and the card stays manual. A
 * `GainLife<N/Player.Other>` part makes every other player gain the life instead of one chosen opponent.
 */
/// ALT-COST-PICK: a part of an alternative cost that needs the payer's choice and moves cards or life when it is paid
/// (Reveal and Behold move nothing: they only show the chosen cards).
struct AltCostPick
{
    enum Kind
    {
        ExileFromHand,     ///< `ExileFromHand<N/valid>`: exile N matching cards from the payer's hand
        Sacrifice,         ///< `Sac<N/valid>`: sacrifice N matching permanents the payer controls
        ReturnToHand,      ///< `Return<N/valid>`: return N matching permanents the payer controls to its owner's hand
        OpponentGainsLife, ///< `GainLife<N/Player.Opponent>`: an opponent of the payer's choice gains N life;
                           ///< `GainLife<N/Player.Other>` (eachOther): every other player gains it
        Discard,           ///< `Discard<N/valid>`: discard N matching cards from the hand
        ExileFromGrave, ///< Escape: `ExileFromGrave<N/valid>`: exile N matching other cards from the payer's graveyard
        Tap, ///< alternative costs only: `tapXType<N/valid>`: tap N matching untapped permanents the payer controls
        Unattach, ///< ability costs only: `Unattach<OriginalHost/...>`: the grantor comes off the permanent
        Reveal,   ///< `Reveal<N/valid>`: show N matching cards from the payer's hand; they stay there
        Behold    ///< `Behold<N/valid>`: show N matching cards from the payer's hand or matching permanents they
                  ///< control; they stay where they are (CR 701.4)
    } kind = ExileFromHand;
    bool self = false; ///< COST-PAID-LKI, ability costs only: `Sac<N/CARDNAME>`, the ability's own permanent
    /// R6a: ability costs only: `Sac<N/OriginalHost/...>` names the grantor, not the receiving permanent.
    bool originalHost = false;
    /// `Exile<N/valid>` (kind ReturnToHand, the battlefield pick path): the permanent goes to exile, not to hand.
    bool exileDestination = false;
    /// `Unattach<Equipment.Attached+cmcEQX/...>`: the payer picks one matching permanent attached to the ability's own
    /// permanent, which comes off it. Set only for kind Unattach.
    bool attachedToSource = false;
    /// `GainLife<N/Player.Other>`: every other player gains the life (not just one opponent of the payer's choice).
    bool eachOther = false;
    int count = 1;
    /// Teamwork: any number of cards (at least one) may be picked, not exactly `count`; the picked cards' total power
    /// must reach minTotalPower. Set by the payment, never by the parser.
    bool anyCount = false;
    int minTotalPower = 0;
    /// A spell's `Sac<X/...>` whose X is `Count$xPaid`: any number, none included, and that number is X. Set by the
    /// payment, never by the parser.
    bool countsX = false;
    ValidSelector selector; ///< the cards that may be picked (card kinds), without the colour words
    /// Forge writes `;` for "or" (`Sac<1/Creature.Other;Artifact>`): the further card kinds that may be picked.
    QList<ValidSelector> alternates;
    QStringList colors; ///< colour words the card must have (`Blue`): all of them
    /// The selector's `cmcEQX` (Shoals): the picked card's mana value is the X the cost announces, so any card
    /// matching the rest of the selector may pay and the server sets X from it.
    bool cmcEqualsX = false;
    QString raw; ///< the part as written

    /// Whether @p facts is one of the card kinds this pick takes (the selector or an alternative; colour words are
    /// checked apart, as `colors`).
    [[nodiscard]] bool accepts(const CardFacts &facts) const
    {
        if (selector.matches(facts) == Match::Yes) {
            return true;
        }
        for (const ValidSelector &alternate : alternates) {
            if (alternate.matches(facts) == Match::Yes) {
                return true;
            }
        }
        return false;
    }

    /// COST-PAID-LKI: reads a `Sac<N/valid>`, `Sac<N/CARDNAME>` or `Discard<N/valid>` part of an activated ability's
    /// cost. False (the reasons say why) when it is another part or the server can't read it.
    static bool fromAbilityCostPart(const CostPart &part, AltCostPick &out, QStringList &reasons);
};

/// Escape: the card pick of a supported `Escape` line (exile its `exileCount` other cards from the graveyard) into
/// @p out. False when the line is not Escape or its selector can't be read.
bool escapeExilePick(const AltCastSpec &spec, AltCostPick &out);

/// Retrace / Jump-start: the extra discard pick of the line (`Discard<1/Land>`, `Discard<1/Card>`) into @p out.
/// Beam me up: the creature you control returned to hand (`Return<1/Creature.YouCtrl>`).
/// False when the line is not one of those or the selector can't be read.
bool graveyardKeywordPick(const AltCastSpec &spec, AltCostPick &out);

struct AlternativeCostStatic
{
    bool valid = false;
    QList<AltCostPick> picks; ///< the parts of the cost that need a pick; at most one, `cost` has no such part
    Cost cost;                ///< what is paid instead of the mana cost; empty for `Cost$ 0`
    bool free = false;        ///< `Cost$ 0`
    /// `Evoke$ True`: made by CardScript::parse from `K:Evoke:<cost>`; paying it marks the spell evoked
    bool evoke = false;
    /// `Blitz$ True`: made by CardScript::parse from `K:Blitz:<cost>` (CR 702.152); paying it marks the spell blitzed,
    /// which its haste, dies-draw and end-step sacrifice riders read
    bool blitz = false;
    /// `Dash$ True`: made by CardScript::parse from `K:Dash:<cost>` (CR 702.109); paying it marks the spell dashed,
    /// which its haste and return-to-hand riders read
    bool dash = false;
    /// `Impending$ True`: made by CardScript::parse from `K:Impending:<N>:<cost>` (CR 702.176); paying it marks the
    /// spell impended, which its time counters and loss of creature type read
    bool impending = false;
    /// `Bestow$ True`: made by CardScript::parse from `K:Bestow:<cost>` (CR 702.103); paying it marks the spell
    /// bestowed, which makes it an Aura spell with enchant creature
    bool bestow = false;
    /// `Warp$ True`: made by CardScript::parse from `K:Warp:<cost>` (CR 702.185); paying it marks the spell warped,
    /// which its end-step exile rider reads
    bool warp = false;
    /// `Prototype$ True`: made by CardScript::parse from `K:Prototype:<cost>:<P>:<T>` (CR 702.160); paying it marks the
    /// spell prototyped, which makes the server read its mana cost, colour and P/T from the keyword
    bool prototype = false;
    /// `Overload$ True`: made by CardScript::parse from `K:Overload:<cost>`; paying it marks the spell overloaded
    bool overload = false;
    /// `Emerge$ True`: made by CardScript::parse from `K:Emerge:<cost>[:<valid>]` (CR 702.119); the cost carries the
    /// one sacrifice pick, and the payment takes the sacrificed permanent's mana value off the generic mana of it
    bool emerge = false;
    /// `Mutate$ True`: made by CardScript::parse from `K:Mutate:<cost>` (CR 702.140); paying it marks the spell as a
    /// mutating cast, which merges it with its target as it resolves
    bool mutate = false;
    /// `Awaken$ True`: made by CardScript::parse from `K:Awaken:<N>:<cost>`; paying it counts as the awakened (kicked)
    /// cast
    bool awaken = false;
    /// `K:Prowl:<cost>` (CR 702.76): made by forSpell, not a script line. Usable only when a player was dealt combat
    /// damage this turn by a creature sharing a creature type with the spell (see prowlHolds).
    bool prowl = false;
    /// `K:Freerunning:<cost>` (CR 702.173): made by forSpell, not a script line. Usable only when you dealt combat
    /// damage to a player this turn with an Assassin or your commander (see freerunningHolds).
    bool freerunning = false;
    /// `K:Surge:<cost>` (CR 702.117): made by forSpell, not a script line. Usable only when you (or a teammate) cast a
    /// spell this turn (see surgeHolds).
    bool surge = false;
    /// `K:Mayhem:<cost>`: made by forSpell, not a script line. Usable only from a graveyard, for a card discarded this
    /// turn (see TurnHistory::wasDiscarded).
    bool mayhem = false;
    /// `K:Harmonize:<cost>`: made by forSpell, not a script line. Usable from a graveyard; the payer may tap a creature
    /// to reduce the cost by its power, and the spell is exiled when it leaves the stack.
    bool harmonize = false;
    /// `K:Sneak:<cost>`: made by forSpell, not a script line. Usable only during the declare blockers step, for this
    /// cost plus returning an unblocked attacker you control (the one pick): a permanent enters tapped and attacking
    /// the defender of that attacker.
    bool sneak = false;
    /// `CastFace$ Back` (Disturb, More Than Meets the Eye; also made by forSpell from those keywords): paying this cost
    /// casts the card as its back face. `castMode` is the `CastMode$` name recorded for the cast.
    bool castBack = false;
    /// `CastMode$` (Spectacle, Web-slinging): the mode the cast records on the spell when this cost is paid.
    QString castMode;
    QString effectZone = QStringLiteral("All"); ///< `EffectZone$`: where the card can be cast from this way
    /// `Announce$ X`: X is announced for the cost. Read when a pick's `cmcEQX` fills it (the Shoals) or when the mana
    /// cost itself has X; the server then records the value as the spell's X.
    bool announcesX = false;
    /// `ValidCard$` beyond `Card.Self`: the spell this cost may be paid for (Rooftop Storm's Zombies, Runeforge
    /// Champion's Runes). Empty when the line names no card filter.
    ValidSelector validCardSelector;
    /// `ValidSA$` spell-property forms beyond `Spell` / `Spell.Self` (the shared selector): the spell being cast
    /// must match it. Empty when the line names no property.
    SpellAbilitySelector saSelector;
    /// The line is not about its own card (neither `Spell.Self` nor `Card.Self`): a permanent that lets its controller
    /// cast other spells for this cost (Rooftop Storm, Fist of Suns). The payment only reads the costs of the spell
    /// being cast, so forSpell leaves these out and the support check keeps them manual (#2718).
    bool forOtherSpells = false;
    /// `ValidSA$ Activated.Equip | Cost$ 0 | CheckSVar$ X | SVarCompare$ LT1` (Forge Anew, Bruenor Battlehammer): the
    /// first equip ability its controller activates each turn (`Condition$ PlayerTurn`: on their own turn) is paid
    /// with {0} instead. Priced by server_mana (equipFirstFree); never a spell's alternative cost.
    bool firstEquipFree = false;
    bool firstEquipYourTurnOnly = false;
    /// `PayLife<ConvertedManaCost>` on a cost for other spells (Marshland Bloodcaster): life equal to the mana value of
    /// the spell being cast. `cost` has no such part; the payment adds it once it knows the spell.
    bool lifeEqualsManaValue = false;
    StaticCondition condition; ///< the gate; not conditional when the static has none
    /// `ManaRestriction$ Treasure` ("Spend only mana produced by Treasures to cast it this way"): which sources may pay
    /// for the spell cast with this cost; `present` is false when the static has none
    SpendSourceRule manaRestriction;
    QStringList
        reasons; ///< why the server can't use it (`cost:Sac`, `param:ManaRestriction`, `validSA:Activated.Unearth`)

    [[nodiscard]] bool isSupported() const
    {
        return valid && reasons.isEmpty();
    }

    /// Whether this alternative cost is the one a `ValidSA$ Spell.<mode>` permission names (`Blitz`, `Surge`).
    [[nodiscard]] bool isCastMode(const QString &mode) const;

    /// Parses @p line, a static of the card; valid is false when it is not an AlternativeCost static. @p svars resolves
    /// a CheckSVar$ gate.
    static AlternativeCostStatic parse(const ScriptAbility &line, const QMap<QString, QString> &svars);
    /// The AlternativeCost statics of @p face that are for casting that card (not an ability, and not the other spells
    /// of forOtherSpells), in script order.
    static QList<AlternativeCostStatic> forSpell(const CardFace &face);
};

/// The creature types of @p facts: its type-line words without card types and supertypes.
QSet<QString> creatureTypeWords(const CardFacts &facts);

/// Marker in TurnHistory::combatDamageTypesTaken for a source whose creature types are every type (Changeling).
inline const QString kProwlAnyType = QStringLiteral("*");
/// Marker for a source whose types could not be read (types not known, or a static may change them).
inline const QString kProwlUnknownType = QStringLiteral("?");

/// PROWL: whether @p history shows @p you dealt a player combat damage this turn with a creature sharing a type with
/// a spell whose facts are @p spell (CR 702.76a: "under your control"). Unknown when a damaging source's types could
/// not be read and none matched.
Match prowlHolds(const TurnHistory &history, const CardFacts &spell, int you);

/// FREERUNNING (CR 702.173a): whether @p history shows @p you dealt combat damage to a player this turn with an
/// Assassin or a commander they controlled. Unknown when a source's types were unreadable and no source qualified.
Match freerunningHolds(const TurnHistory &history, int you);

/// KW-SURGE: whether @p history shows a spell cast this turn by @p casterId before the one being cast. The spell
/// itself is in the history once it is on the stack, so it is skipped by identity (@p selfCard, its zone-change
/// count). A teammate's cast counts too in a two-player team, but the server keeps no teams, so only the caster is
/// read. Unknown when the history was truncated (a cast may have been dropped).
Match surgeHolds(const TurnHistory &history, int casterId, quintptr selfCard, int selfZoneChanges);

/// KW-FUSE (CR 702.102): the face a split card has when both halves are cast together from hand: both mana costs
/// added (a combined cost), the types of both, the left half's spell line then the right half's (the right half
/// resolves second, as a sub-ability of the left half's chain), and the SVars of both. Empty (with @p reason) when
/// @p script is not a split card with a Fuse half, a half has no `SP$` line, or the halves use one SVar name for
/// different values. The face is named after the whole card.
std::optional<CardFace> fusedFaceOf(const CardScript &script, QString *reason = nullptr);

} // namespace rules

#endif
