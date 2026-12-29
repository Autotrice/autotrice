// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_ANIMATE_SPEC_H
#define COCKATRICE_RULES_ANIMATE_SPEC_H

#include "card_script.h"
#include "count_expr.h"
#include "target_spec.h"
#include "token_effect.h"
#include "valid_selector.h"

#include <QMap>
#include <QString>
#include <QStringList>

namespace rules
{

/**
 * What one `AB$/SP$/DB$ Animate` or `AnimateAll` line does, as far as the server understands it: the
 * affected permanents become something else (usually a creature with a power and toughness) for a duration.
 * Parser only; applying it is the server half, a later slice.
 *
 * `Animate` names its permanent with `Defined$` (`Self` or `Targeted`) or `ValidTgts$`; `AnimateAll` names
 * them with `ValidCards$`. Power and Toughness are integers, or an SVar name that CountExpr can evaluate.
 * No `Duration$` means until end of turn. Anything this struct has no field for (`Abilities$`,
 * `staticAbilities$`, `RemoveAllAbilities$`, other durations, other `Defined$` values, chosen types and
 * colours) is listed in `unsupported` and the line must not be run.
 */
struct AnimateSpec
{
    enum Duration
    {
        EndOfTurn,                ///< no `Duration$`, or `UntilEndOfTurn`
        Permanent,                ///< `Permanent`
        UntilHostLeavesPlay,      ///< `UntilHostLeavesPlay`
        UntilYourNextTurn,        ///< `UntilYourNextTurn`: lapses when the controller's next turn begins
        UntilUntaps,              ///< `UntilUntaps`: while the source stays tapped (and on the battlefield)
        AsLongAsControl,          ///< `AsLongAsControl`: while the controller controls the source
        AsLongAsInPlay,           ///< `AsLongAsInPlay`: while the source stays on the battlefield
        UntilEndOfYourNextTurn,   ///< `UntilTheEndOfYourNextTurn`: through the end of the controller's next turn
        UntilYourNextUpkeep,      ///< `UntilYourNextUpkeep`: lapses as the controller's next upkeep begins
        UntilEndOfYourNextUpkeep, ///< `UntilTheEndOfYourNextUpkeep`: lapses as the controller's next upkeep is over
        UntilAnimatedFaceup,      ///< `UntilAnimatedFaceup`: lasts while the permanent stays face down
        UntilEndOfCombat          ///< `UntilEndOfCombat`: lapses as the combat phase ends
    };

    bool present = false; ///< the line is an Animate or AnimateAll
    bool all = false;     ///< AnimateAll

    /// Animate: the animated permanent. `Defined$ Self`.
    bool defineSelf = false;
    bool defineTargeted = false; ///< `Defined$ Targeted`: the target chosen earlier in the chain
    /// The exact target-naming form `defineTargeted` read (`Targeted`, or `ParentTarget` for the target of the
    /// targeted link just before this one). The handler resolves this form, so a multi-target parent link names
    /// every one of its permanents instead of the chain's whole target list.
    QString defineTargetedForm;
    bool defineRemembered = false; ///< `Defined$ Remembered`: the cards an earlier link of the chain remembered
    bool defineTriggered = false;  ///< `Defined$ TriggeredCard[LKICopy]`: the permanent whose event set the trigger off
    /// LKI-TRIGGERED: the `Triggered<...>LKICopy` spelling `defineTriggered` read (empty: `TriggeredCard`). The
    /// handler resolves this exact form, so an attacking or blocking creature is read from the offer's record.
    QString defineTriggeredForm;
    /// MEMORY-DEFINED: `Defined$ Enchanted|Equipped|ChosenCard|Imprinted`: the card the shared Defined reader names
    /// (the host of an attachment, or a card an earlier link kept). The handler resolves this exact form, so the
    /// per-effect allow list does not have to know each one.
    bool defineMemory = false;
    QString defineMemoryForm;
    /// `ImprintCards$ Remembered`: the animated permanents imprint the cards an earlier link remembered.
    bool imprintRemembered = false;
    bool noteRemembered = false; ///< `RememberObjects$ RememberedLKI`: note those cards on the animated permanents
    /// `RememberAnimated$ True` / `RememberTargets$ True`: the animated cards join the resolve's remembered set, so a
    /// later link reads them as `Defined$ Remembered` (Rise and Shine's counters, Flourishing Grapple's damage).
    bool remembersAffected = false;
    TargetSpec targets; ///< `ValidTgts$`
    bool hasTargets = false;
    ValidSelector validCards; ///< AnimateAll's `ValidCards$`

    bool hasPower = false;
    bool hasToughness = false;
    int power = 0;
    int toughness = 0;
    bool powerIsExpr = false; ///< power comes from powerExpr (an SVar) instead of `power`
    bool toughnessIsExpr = false;
    CountExpr powerExpr;
    CountExpr toughnessExpr;
    /// D2: a `staticAbilities$` line's plain `AddPower$` / `AddToughness$` on the permanent itself (a layer 7c bonus
    /// beside the set P/T). Needs both `Power$` and `Toughness$` to add to.
    int addPower = 0;
    int addToughness = 0;
    bool addsPtStatic = false;
    /// A `staticAbilities$` line's `AddPower$ X` / `AddToughness$ X` count (Iron Man Armor): a layer 7c bonus the
    /// server re-reads against the board on every recompute, like the live set count above.
    bool liveAddPower = false;
    bool liveAddToughness = false;
    CountExpr addPowerExpr;
    CountExpr addToughnessExpr;
    /// A6: the power / toughness came from a `staticAbilities$` line's `SetPower$ X` count, so the server keeps the
    /// expression and re-reads it on every recompute instead of storing the number (powerExpr / toughnessExpr).
    bool livePt = false;
    bool livePower = false;
    bool liveToughness = false;
    /// The live line is `CharacteristicDefining$ True`: layer 7a, so any base P/T another effect sets beats it.
    bool livePtCda = false;

    QStringList types;    ///< card types and supertypes added, e.g. "Artifact", "Creature"
    QStringList subTypes; ///< subtypes added, e.g. "Elemental"
    /// `Name$ X`: the permanent's name becomes X for the duration (NAME-IN-EFFECT). A plain name only: the card's
    /// script is still found by its own name, and a dynamic name (a chosen or imprinted one) is refused.
    QString newName;
    bool removeCardTypes = false;
    bool removeSubTypes = false;      ///< `RemoveSubTypes$ True`: every subtype goes
    bool removeCreatureTypes = false; ///< `RemoveCreatureTypes$ True`: the creature subtypes go
    bool removeLandTypes = false;     ///< `RemoveLandTypes$ True`: the land subtypes go
    /// `RemoveTypes$ A,B`: the named card types, supertypes or subtypes go (layer 4) before `types` are added. Applied
    /// by applyTypeChange, so the server reads it through the buff like the all-or-nothing removals above.
    QStringList removeTypes;
    bool addAllCreatureTypes = false; ///< `AddAllCreatureTypes$ True`: the permanent is every creature type
    /// `Types$ ChosenType`: the type the source permanent chose (ChooseType, Server_Card::chosenType) is added. The
    /// server reads it when the Animate resolves, after the Choose link has stored it.
    bool chosenType = false;
    /// `Colors$ ChosenColor`: the colour the source permanent chose (ChooseColor, Server_Card::chosenColor) is added to
    /// `colors`. The server reads it when the Animate resolves, after the Choose link has stored it.
    bool chosenColor = false;
    QStringList colors; ///< "White", "Blue", "Black", "Red", "Green" or "Colorless"
    bool overwriteColors = false;
    QStringList keywords; ///< plain keywords as written, via KeywordGrant
    /// A granted `AddKeyword$` static gated by `Condition$ PlayerTurn` ("during your turn, this has first strike"):
    /// the keyword counts only while its controller is the active player (EndOfTurnBuff::controllerTurnKeywords).
    QStringList controllerTurnKeywords;
    /// `RemoveKeywords$ A & B`: keywords the permanent loses for the duration (EndOfTurnBuff::removeKeywords, the list
    /// Debuff uses). Any keyword the keyword walk can carry is kept, including a bare `Protection` / `Ward` (the
    /// server matches those against every parameterised form). `Enchant:<selector>` is the Aura's enchant restriction,
    /// which lives apart from the keyword list: it is refused until the server can take one away.
    QStringList removeKeywords;
    /// `CantHaveKeyword$ A & B` (AnimateAll): the same keywords also can't be gained back while the buff stands
    /// (EndOfTurnBuff::cantHaveKeywords). Only read when every one is also in `removeKeywords`.
    QStringList cantHaveKeywords;
    /// `RemoveAllAbilities$ True`: the permanent loses all abilities for the duration
    /// (EndOfTurnBuff::removeAllAbilities, read by abilityLossOf like a `RemoveAllAbilities$` static). A keyword or
    /// activated-ability grant on the same line is applied after the removal (the buff is one effect), so it survives;
    /// a trigger or static grant stays manual.
    bool removeAllAbilities = false;
    /// M5c: `RemoveThisAbility$ True`: the activated ability that made this animation is removed while it stands (a
    /// Licid stops being a creature and cannot turn itself into a second Aura).
    bool removeThisAbility = false;
    /// M5c: `RevertCost$ <cost>`: what the controller may pay to end the animation early. Recorded on the buff; the
    /// payment itself is offered by hand.
    QString revertCost;
    /// M5c: `RemoveEnchantmentTypes$ True`: the enchantment subtypes go (layer 4); read as RemoveSubTypes, as the only
    /// cards using it animate a creature into an Aura whose added subtypes come back.
    bool removeEnchantmentTypes = false;
    /// M5c: `Keywords$ Enchant:<selector>`: the Aura's enchant restriction, kept beside `keywords` (the keyword walk
    /// does not read it; attach legality does).
    QStringList enchantKeywords;
    /// `RemoveKeywords$ Enchant:<selector>`: a printed enchant restriction the animated Aura loses (Animate Dead swaps
    /// the graveyard one for `Enchant:Creature.IsRemembered`). Kept apart from removeKeywords, which the keyword walk
    /// reads.
    QStringList removeEnchantKeywords;
    Duration duration = EndOfTurn;
    /// ANIMATE-HAND-PERPETUAL: `AnimateAll | Zone$ Hand | Duration$ Perpetual | staticAbilities$ <ReduceCost>`: every
    /// matching card in a hand perpetually gains a self cost reduction ("this spell costs {1} less to cast"). The
    /// buff follows the card object; the cost reader prices the spell from it. Only this one shape is read.
    bool zoneHand = false;
    bool perpetual = false;
    /// UntilUntaps / AsLongAsControl / AsLongAsInPlay / UntilHostLeavesPlay: the animation lapses when its source
    /// stops holding.
    [[nodiscard]] bool tiedToSource() const
    {
        return duration == UntilUntaps || duration == AsLongAsControl || duration == AsLongAsInPlay ||
               duration == UntilHostLeavesPlay;
    }
    /// `AtEOT$ Sacrifice|Exile|Destroy|Hand|...` with `Duration$ Permanent`: each animated permanent is dealt with at
    /// the beginning of the next end step (an EndStepDuty kept by Server_Game, one per permanent, AnimateAll too).
    /// Other values and other durations refuse.
    TokenEffect::EndStep atEot = TokenEffect::EndStep::None;
    /// `Optional$ True`: the animation is asked about as it resolves ("you may have it become...") and the answer is
    /// part of the plan, so undo and a replayed resolve see the same choice.
    bool optional = false;
    /// `Triggers$`: the SVars of the trigger lines the permanent gets for the duration (offered like printed ones).
    QStringList triggers;
    /// CONT-GRANTS-5, `Abilities$`: the SVars of the activated `AB$` lines the permanent gets for the duration (the
    /// server derives them like a static's AddAbility$: each must be one the activate path pays and runs).
    QStringList abilities;
    /// AG2, `staticAbilities$`: the SVars of the combat-mode (or CantRegenerate) lines the permanent has for the
    /// duration. The server keeps them on the buff (EndOfTurnBuff::addStatics) and the combat readers take them from
    /// the grantor's face; "Self" in the line is the permanent. The self keyword/P/T lines fold into the buff instead.
    QStringList statics;
    /// A `statics` line names an SVar of the face. Only read from that face, so it needs `Defined$ Self`.
    bool staticsNameSvars = false;
    /// A `Replacements$` line's Moved replacement: if the permanent would leave the battlefield, it is exiled instead.
    /// Set by ZoneMoveSpec::animateOfStaticEffect (a StaticEffect$'s `AddReplacementEffect$`) and by an Animate's own
    /// `Replacements$` when the event has no `Destination$`.
    bool exileIfLeaves = false;
    /// The same `Replacements$` replacement limited to `Destination$ Graveyard`: if the permanent would die, it is
    /// exiled instead (a bounce or a shuffle still moves it normally).
    bool exileIfDies = false;
    /// A `Replacements$` untap line (`Event$ Untap | ValidCard$ Card.Self+counters_GE1_<TYPE> |
    /// ValidStepTurnToController$ You | Layer$ CantHappen`): the permanent doesn't untap during its controller's untap
    /// step while it has a counter of this type. Empty when no such line is granted.
    QString untapHeldCounter;
    /// A `Replacements$` pair `Event$ GameLoss | ValidPlayer$ You | Layer$ CantHappen` plus `Event$ GameWin |
    /// ValidPlayer$ Opponent | Layer$ CantHappen` (The Book of Exalted Deeds): while the permanent stays on the
    /// battlefield its controller can't lose the game and their opponents can't win it.
    bool grantsCantLoseShield = false;
    /// A `Replacements$` `Event$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | IsCombat$ True |
    /// Prevent$ True | ReplaceWith$ <chain>` line (Sokrates): the SVar names, held by the buff (EndOfTurnBuff::
    /// addDamageLines) and offered as the permanent's own DamageDone body line until the buff ends.
    QStringList damageDrawReplacements;

    /// Stable reasons: `param:<key>`, `grants:<key>`, `defined:<value>`, `duration:<value>`,
    /// `types:<value>`, `colors:<value>`, `pt:<value>`, `keyword:<kw>`, `valid:<part>`, `target:<what>`,
    /// `targets:many`, `count:...` from CountExpr.
    QStringList unsupported;
    /// GRANTED-KW-MANUAL: support-only reasons (`granted-kw-manual:<family>`) for granted keywords that are shown on
    /// the animated permanent while their trigger, permission or cost stays with the players. They do not refuse the
    /// animation (the types, P/T and other keywords still apply).
    QStringList manualReasons;

    /// True when the line changes the permanent's card types or subtypes (layer 4).
    [[nodiscard]] bool changesTypes() const
    {
        return removeCardTypes || removeSubTypes || removeCreatureTypes || removeLandTypes || !removeTypes.isEmpty() ||
               chosenType || !types.isEmpty() || !subTypes.isEmpty();
    }

    /// True when `Power$`/`Toughness$` reads a target (`Targeted$CardManaCost`) the line can't be sure to have: it
    /// needs its own `ValidTgts$` target or `Defined$ Targeted`. `ParentTargeted$` needs the latter, as a link with
    /// its own targets may have no earlier one. Such a line stays manual. @p targetReadable says the resolver has an
    /// earlier link's target at hand (the chain check knows it, a bare support check of one link does not).
    [[nodiscard]] bool targetPtUnavailable(bool targetReadable = false) const
    {
        const auto unavailable = [this, targetReadable](bool isExpr, const CountExpr &expr) {
            return isExpr && expr.usesTarget() && !defineTargeted && !targetReadable &&
                   (!hasTargets || expr.usesParentTarget());
        };
        return unavailable(powerIsExpr, powerExpr) || unavailable(toughnessIsExpr, toughnessExpr);
    }

    [[nodiscard]] bool isSupported() const
    {
        return present && unsupported.isEmpty();
    }

    /// @p svars is the face's SVars, for `Power$ X`. A line that is not Animate/AnimateAll gives present=false.
    static AnimateSpec parse(const ScriptAbility &ability, const QMap<QString, QString> &svars);
};

/// An `Animate | Defined$ Imprinted` whose granted trigger reads `Remembered` in its chain: the imprinted token's own
/// remembered list. Judged only with an earlier Token link that wrote it (`TokenRemembered$` + `ImprintTokens$`).
bool grantsRememberedReader(const ScriptAbility &animate, const QMap<QString, QString> &svars);

/// Which card type a subtype belongs to (CR 205.3): "Land", "Artifact", "Enchantment", "Battle" or "Creature" (every
/// subtype this small table doesn't know is taken to be a creature type, as most are).
QString subtypeOwner(const QString &subtype);
/// True for a card type or supertype word (Creature, Land, Legendary, ...).
bool isCardTypeWord(const QString &word);

/// Applies one type-changing step (layer 4) to a flat list of types, supertypes and subtypes: @p remove named types go,
/// `removeCardTypes` drops every card type (supertypes stay), `removeSubTypes` every subtype, `removeCreatureTypes` the
/// creature subtypes; then @p add is added; then a subtype whose card type is no longer present goes (CR 205.1b)
/// unless @p add named it.
void applyTypeChange(QStringList &types,
                     bool removeCardTypes,
                     bool removeSubTypes,
                     bool removeCreatureTypes,
                     const QStringList &add,
                     bool removeLandTypes = false,
                     const QStringList &remove = {});

} // namespace rules

#endif
