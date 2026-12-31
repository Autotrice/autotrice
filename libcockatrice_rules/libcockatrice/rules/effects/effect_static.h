// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_EFFECTS_EFFECT_STATIC_H
#define COCKATRICE_RULES_EFFECTS_EFFECT_STATIC_H

#include "../card_script.h"
#include "../valid_selector.h"

#include <QMap>
#include <QString>
#include <QStringList>

namespace rules
{

/// The index an offered trigger token carries when it stands for a trigger of a resolved Effect (FX-S3) rather than
/// a `T:` line or a Saga chapter: `kEffectTriggerOfferBase + effectId * kEffectTriggerStride + ordinal`, where the
/// ordinal is the trigger's place in the effect's `Triggers$` list. Above every Saga chapter index.
constexpr int kEffectTriggerOfferBase = 100000;
constexpr int kEffectTriggerStride = 32; ///< also the cap on triggers one Effect may name

/// ANIM-TRIG: the index an offered token carries when it stands for a trigger an Animate granted to a permanent
/// (`Triggers$`). The token is named after the granting card and its `offeredTriggerSvar` names the trigger SVar of
/// that card's face; its source is the permanent that has the trigger.
constexpr int kGrantedTriggerOffer = 92001;

[[nodiscard]] inline bool isEffectTriggerOffer(int offeredIndex)
{
    return offeredIndex >= kEffectTriggerOfferBase;
}
[[nodiscard]] inline int effectTriggerOfferIndex(int effectId, int ordinal)
{
    return kEffectTriggerOfferBase + effectId * kEffectTriggerStride + ordinal;
}
[[nodiscard]] inline int effectIdOfOffer(int offeredIndex)
{
    return (offeredIndex - kEffectTriggerOfferBase) / kEffectTriggerStride;
}
[[nodiscard]] inline int effectOrdinalOfOffer(int offeredIndex)
{
    return (offeredIndex - kEffectTriggerOfferBase) % kEffectTriggerStride;
}

/// Parses the trigger line in an SVar an Effect's `Triggers$` names. An effect's triggers sit in the command zone
/// in Forge (`TriggerZones$ Command`); the server has no such zone, so that one parameter is dropped and the trigger
/// is judged like a watcher on a battlefield. Any other zone is kept and keeps the trigger manual.
/// @p oneOffOk drops `OneOff$ True` as well, for a caller that spends the trigger after one offer (a resolved Effect's
/// own trigger); a granted trigger keeps the key, and with it the mode's `trigger-param:<Mode>.OneOff` reason.
[[nodiscard]] ScriptAbility effectTriggerLine(const QString &svarValue, bool oneOffOk = false);

/// STATIC-ENDS: true when the trigger SVar @p name is a `Static$ True` line whose Execute chain is only
/// `DB$ ChangeZone | Origin$ Command | Destination$ Exile` (the Effect exiling itself). A match ends the Effect in the
/// same command, with nothing offered or put on the stack.
[[nodiscard]] bool effectTriggerEndsEffect(const QMap<QString, QString> &svars, const QString &name);
/// P3b: whether @p link is "the Effect exiles itself": a `ChangeZone` out of the command zone into exile that acts on
/// the Effect itself (no `Defined$`, or `Defined$ Self`). The server retires the Effect for it instead of moving a
/// card.
[[nodiscard]] bool effectExileLink(const ScriptAbility &link);
/// CE6: which sets an Effect's end trigger watches leaving the battlefield (`Mode$ ChangesZone | Origin$ Battlefield |
/// Destination$ Any | ValidCard$ <Type>.IsRemembered / <Type>.IsImprinted | Static$ True` whose chain is the Effect
/// exiling itself). Both false when @p name is not such a line. It is a lapse condition, like `ExileOnMoved$`: nothing
/// is offered, the Effect ends in the command that moved the card.
struct EffectLeaveEnd
{
    bool remembered = false;
    bool imprinted = false;
    [[nodiscard]] bool any() const
    {
        return remembered || imprinted;
    }
};
[[nodiscard]] EffectLeaveEnd effectTriggerEndsOnLeave(const QMap<QString, QString> &svars, const QString &name);
/// The trigger line of such a trigger without `Static$` and with its Execute replaced by a harmless no-op SVar, so the
/// mode's own checks read it as an ordinary watcher.
[[nodiscard]] ScriptAbility effectEndsTriggerLine(const QString &svarValue);
inline constexpr const char *kEndsEffectNoopSvar = "__kw_EndsEffectNoop";

/// DELAY-S1: the SVar a trigger offer reads may be a `DB$ DelayedTrigger` line instead of a `Mode$` trigger line.
/// effectTriggerLine() then returns the trigger the delayed ability creates (its Mode, Phase, ValidPlayer, Execute...),
/// without the delayed-only keys. True when @p svarValue is such a line.
[[nodiscard]] bool isDelayedTriggerLine(const QString &svarValue);
/// EXTRA-TURN-DELAYED: the trigger line an `AddTurn` link's `ExtraTurnDelayedTrigger$` SVar stands for (in Forge, a
/// `DB$ DelayedTrigger` parameter list without the leading `DB$ DelayedTrigger | `), with
/// `ExtraTurnDelayedTriggerExecute$` attached as `Execute$` when non-empty.
[[nodiscard]] ScriptAbility extraTurnDelayedTriggerLine(const QString &svarValue, const QString &executeSvar = {});
/// True when @p svarValue is a delayed trigger that carries cards (`RememberObjects$`): its Execute chain reads them
/// as `Remembered`, so the chain check must treat them as produced.
[[nodiscard]] bool effectTriggerRemembers(const QString &svarValue);

/// DELAYED-ABILITY-LINE: the trigger line (`DB$ DelayedTrigger | ...`) an `AB$` / `SP$` / `DB$ DelayedTrigger` line
/// stands for: the line without what belongs to the activated ability itself (its cost, targets, timing limits and
/// SubAbility chain). CardScript::parse stores it as a synthetic SVar so the trigger offer path can read the line back
/// from the face; DelayedTriggerSpec::parse looks it up by the same text. Empty when @p link is not a line of that API.
[[nodiscard]] QString delayedAbilityLineText(const ScriptAbility &link);

/// What a `DelayedTrigger` link registers, as far as the server can run it (DELAY-S1): a one-shot trigger of the
/// link's controller that fires through the trigger offer path at the named phase, carrying the remembered cards.
struct DelayedTriggerSpec
{
    QString svar; ///< the SVar of the face that holds this link (the trigger line is read from it)
    /// DELAYED-REFS: the trigger event's card a `RememberObjects$` part names: the card in its new zone
    /// (`TriggeredNewCardLKICopy`), the triggering card itself (`TriggeredCardLKICopy`), the attacker, the blocker or
    /// the damaged permanent. The line alone doesn't say which event set the outer trigger off, so the server refuses
    /// when that event supplied no such card.
    enum class TriggeredObject
    {
        None,
        NewCard,
        Card,
        Attacker,
        Blocker,
        Target
    };
    /// DELAYED-PARTS: one `&` part of a `RememberObjects$` value. The handler reads each part (the cards or the
    /// player it names) and joins them into the one remembered set the trigger carries.
    struct RememberPart
    {
        /// The part as written, trimmed: `Targeted.Creature` keeps its filter, `Valid <selector>` its text.
        QString form;
        bool card = false;                             ///< names cards (the handler gathers them)
        bool player = false;                           ///< names a player (PlayerSpec reads @ref form), not a card
        TriggeredObject event = TriggeredObject::None; ///< a card of the outer trigger's event
        /// SPAWNER-REF: the part was written `Spawner>...`: @ref event is a card of the spawning trigger's event.
        bool spawner = false;
    };
    /// `RememberObjects$`, split into its parts: e.g. `Targeted & SacrificedCards` is two card parts,
    /// `TargetedOwner & RememberedLKI` a player part and a card part. Empty when the line has none.
    QList<RememberPart> rememberParts;
    /// `RememberObjects$` as written (the whole value).
    QString rememberObjects;
    /// The first event card part (see RememberPart::event), kept for readers that only know one form.
    TriggeredObject triggeredObject = TriggeredObject::None;
    [[nodiscard]] bool remembersCards() const;
    [[nodiscard]] bool remembersPlayers() const;
    bool thisTurn = false; ///< `ThisTurn$ True`: lapses at the end of this turn if it has not fired
    bool nextTurn = false; ///< `NextTurn$ True`: does not fire before the next turn
    /// `Stackable$` (default True). False: resolving the link again while an identical delayed trigger from the same
    /// source and controller is still active registers no second one.
    bool stackable = true;
    /// `DelayedTriggerDefinedPlayer$ You` / `Targeted`: whose turn the delayed Phase trigger waits for (yours, or
    /// the player the link targeted). Empty when absent: any player's phase.
    QString definedPlayer;
    /// `RememberNumber$ True`: the number the chain remembered so far (`Count$RememberedNumber`) travels with the
    /// trigger. Only a Phase trigger carries it.
    bool rememberNumber = false;
    bool onlyIfRemembered =
        false; ///< `ConditionPresent$ Card` on the remembered cards: nothing is registered without them
    /// `ConditionPresent$ <selector>` on the carried cards: registered only when one of them matches it.
    QString conditionSelector;
    /// `ConditionZone$`: the zone the carried cards must be in when the link resolves (`Battlefield`, `Exile`...).
    /// Empty when the condition names none.
    QString conditionZone;
    /// `ConditionDefined$ Remembered` with no `RememberObjects$` of its own: the condition reads the cards the chain
    /// remembered so far ("if a land was put onto the battlefield this way"); the trigger itself carries none.
    bool conditionOnChain = false;
    /// A bare `ConditionPresent$` (no `ConditionDefined$`): the condition reads every card in `ConditionZone$`
    /// (Battlefield when it names none) when the link resolves, not the carried cards, as Forge does. `YouCtrl`
    /// means the caster.
    bool conditionOnZone = false;
    QStringList reasons; ///< why the link can't be run; empty when it can

    [[nodiscard]] bool supported() const
    {
        return reasons.isEmpty();
    }
    static DelayedTriggerSpec parse(const ScriptAbility &link, const QMap<QString, QString> &svars);
};

/// The static line an `Effect`'s SVar holds, as the computes read it: in a combat static `EffectSource` (the card
/// that made the effect) is rewritten to `Self`. Any other static is returned as written.
ScriptAbility effectStaticLine(const QString &svarValue);

/// A replacement line an `Effect`'s SVar holds, as the damage check reads it. `ValidSource$` / `ValidTarget$` that
/// name only remembered cards (`Card.IsRemembered`) in a `Prevent$ True` damage line lose that property here and set
/// the flag instead: the server then also requires the source / damaged card to be one the effect remembers.
struct EffectReplacementLine
{
    ScriptAbility line;
    bool sourceRemembered = false;
    bool targetRemembered = false;
    /// CE5: the same for `IsImprinted` (alone or beside `IsRemembered`): the cards the effect imprints.
    bool sourceImprinted = false;
    bool targetImprinted = false;
    /// t8-902: a redirect line whose `ValidSource$` was `Card.ChosenCardStrict,Emblem.ChosenCard`: the filter is
    /// dropped from @ref line and the source is read as the imprinted set (@ref sourceImprinted), which the handler
    /// fills with the card the link's ChooseSource picked.
    bool sourceChosen = false;
    bool cardRemembered = false; ///< `Event$ Moved`'s `ValidCard$` reads the remembered set as `IsRemembered`.
    /// RX1: a `PreventionEffect$ True` line whose `ReplaceWith$` is exactly the self-exile tail (`DB$ ChangeZone |
    /// Defined$ Self | Origin$ Command | Destination$ Exile`). @ref line is then the line without the tail: a plain
    /// `Prevent$ True` with `RetiresEffect$ True`, judged like any prevention (the Effect is used up once it
    /// prevented).
    bool retiresEffect = false;
    /// RX2: the body before the tail was `DB$ GainLife | Defined$ You | LifeAmount$ <ReplaceCount$DamageAmount>`: the
    /// line is the same plain prevention with `GainsLife$ True`, and its controller gains the prevented amount. The
    /// tail may be absent (t8-487): then @ref retiresEffect stays false and the shield lasts.
    bool gainsLife = false;
    /// A `GainLife` prevention line (`Prevent$ True`) whose `ValidPlayer$` was `Player.IsRemembered`: @ref line is
    /// the same prevention with the player filter dropped, and the server applies it only to the players the Effect
    /// remembered (Flames of the Blood Hand).
    bool playerRemembered = false;
    /// t8-459: a `Prevent$ True` DamageDone line whose `ValidSource$` was `<type>.!IsRemembered` (any source but the
    /// remembered cards) or `<type>.ControlledBy Player.IsRemembered` (a source a remembered player controls).
    bool sourceNotRemembered = false;
    bool sourceControllerRemembered = false;
    /// A DamageDone line whose `ValidTarget$` was `Player.IsRemembered,Permanent.ControlledBy Player.IsRemembered`
    /// (Lightning, Army of One): @ref line reads `Player,Permanent` and the server requires the damaged player, or
    /// the damaged permanent's controller, to be a player the Effect remembered.
    bool targetOrControllerRemembered = false;
};
/// @p svars lets the line's `ReplaceWith$` body be read (RX1); without it only the plain `Prevent$ True` form is.
EffectReplacementLine effectReplacementLine(const QString &svarValue, const QMap<QString, QString> &svars = {});

/// `Event$ Counter | ValidSA$ Spell[.<props>] | Layer$ CantHappen` held by an Effect: "spells you control can't be
/// countered this turn" (also with a `ValidCard$`, a `ValidCause$` or a condition). Returns the selector of the
/// shielded spells, judged with the Effect's controller as "you"; empty when the line is not that shape. The server
/// applies the shield when a Counter resolves (effectsupport::counterShieldMatch).
ValidSelector counterShieldSelector(const ScriptAbility &line);

struct ZoneKeywordGrant;

/// R5a: true when @p grant is an Effect-hosted `AffectedZone$ Stack` keyword grant the server carries. The stack
/// readers run the keywords they know (Cascade, Convoke, Affinity, Lifelink: a granted cost keyword only keeps the
/// cost manual); a keyword with no reader is applied by the player, like a GRANTED-INFO keyword on a printed static,
/// so it is not a refusal here. Any other reason (an unreadable selector, gate or parameter) refuses.
[[nodiscard]] bool effectStackKeywordGrantSupported(const ZoneKeywordGrant &grant);

/// Whether the effect trigger line @p svarValue carries `OneOff$ True` (the trigger is spent after it offers once).
/// effectTriggerLine drops the key, so the mode's own parse never sees it.
bool effectTriggerOneOff(const QString &svarValue);

/// What an `Effect` link adds, as far as the server can run it: static abilities and/or triggers, held until end of
/// combat, end of turn or (with triggers, `Duration$ Permanent`: an emblem) for the rest of the game.
struct EffectStaticSpec
{
    /// `Stackable$` (default True). False: resolving the effect again while an identical one from the same source and
    /// controller is still active makes no second copy.
    bool stackable = true;
    bool ownedByTarget = false; ///< `EffectOwner$ Targeted`: the targeted player controls the effect
    /// CE7: any other `EffectOwner$` word the server reads as a player reference (rules::PlayerSpec: `TargetedOwner`,
    /// `TargetedController`, `Opponent` / `Player.Opponent` (one entry per opponent), the `Triggered*` players); empty
    /// otherwise.
    QString ownerWord;
    /// `RememberObjects$ Targeted & Self`: @ref rememberObjects reads Targeted and the source joins the set.
    bool remembersSelfToo = false;
    QStringList
        statics; ///< the SVars `StaticAbilities$` names (one or several), empty for an effect with only triggers
    QList<ScriptAbility> abilities; ///< those SVars' static lines, parsed, in the same order
    QStringList replacements; ///< the SVars `ReplacementEffects$` names, each a replacement line the server applies
    QStringList triggers;     ///< the SVars `Triggers$` names, each a `Mode$` trigger line the server can offer
    /// EFFECT-ABILITIES: the SVars `Abilities$` names, each an `AB$` line the effect object itself carries as an
    /// activated ability (an emblem with "{T}: ..."). The object lives in its controller's command zone, so each line
    /// must be activatable there and its chain must run.
    QStringList effectAbilities;
    bool permanent = false;     ///< `Duration$ Permanent`: lasts for the rest of the game
    bool untilNextTurn = false; ///< `Duration$ UntilYourNextTurn`: lapses when its controller's next turn begins
    /// `Duration$ UntilEndOfCombat`: lapses as the game leaves the combat phase (never later than the turn's end).
    bool untilEndOfCombat = false;
    /// `Duration$ UntilEndOfCombatYourNextTurn`, read only for an Effect whose statics are all play permissions: the
    /// permission lapses at the end of combat in the permitted player's next turn (Brazen Cannonade).
    bool untilEndOfCombatNextTurn = false;
    /// `Duration$ UntilHostLeavesPlayOrEOT`: lapses at end of turn, or sooner when the source leaves the battlefield.
    bool whileControlled = false; ///< `Duration$ AsLongAsControl`: while its controller controls the source
    bool untilUntaps = false;     ///< `Duration$ UntilUntaps`: while the source stays tapped (and on the battlefield)
    bool asLongAsInPlay = false;  ///< `Duration$ AsLongAsInPlay`: while the source stays on the battlefield
    /// Any of the three above, for a link that keeps statics, triggers or replacements (not a play permission):
    /// the entry lapses when its source stops holding (@ref Duration::Kind::WhileSource on the server).
    [[nodiscard]] bool tiedToSource() const
    {
        return whileControlled || untilUntaps || asLongAsInPlay;
    }
    bool untilHostLeaves = false;
    /// IMPULSE: `Duration$ UntilTheEndOfYourNextTurn`, read only for an Effect whose statics are all play permissions:
    /// the permission lapses when its controller's next turn ends.
    bool untilEndOfNextTurn = false;
    /// `NextTurnForEachPlayer$` pass: the player whose next turn the effect lasts through (it does nothing before
    /// that turn begins and ends with it); -1 for none.
    int startsOnTurnOf = -1;
    /// R1: `Duration$ UntilYourNextUpkeep`: lapses as its owner's next upkeep begins (a stored permission lapses with
    /// the turn's start instead, which is the same moment: no player has priority in the untap step).
    bool untilNextUpkeep = false;
    /// t8-836: `Duration$ ThisTurnAndNextTurn`: lasts until the end of the turn after this one (any player's).
    bool thisTurnAndNextTurn = false;
    /// t8-836: `Duration$ UntilTargetedUntaps`: a remembered card is forgotten once it is untapped, and the effect ends
    /// with the last one.
    bool untilTargetedUntaps = false;
    /// C4: `Duration$ UntilTheEndOfYourNextUntap`, read only for an Effect whose replacements are all Untap holds:
    /// lasts through its controller's next untap step.
    bool untilEndOfNextUntap = false;
    /// IMPULSE: the `MayPlay$` statics among @ref statics. They are not run as statics: each becomes a stored play
    /// permission (advisory) on the remembered cards, in the server's PlayPermissionBook.
    QStringList mayPlay;
    /// STATIC-ENDS: a `SpellCast`/`LandPlayed` `Static$` trigger on the remembered cards that exiles the Effect (Play1,
    /// Play2 > ExileSelf) is read as a play limit of one on @ref mayPlay's permissions: the first play spends them all.
    bool playLimitOne = false;
    /// CAST-AFFINITY: the statics among @ref statics that give a keyword to a spell cast through @ref mayPlay's
    /// permission (CostModifier::castAffinityOf). Not run as statics: the server notes the keyword beside each
    /// permission.
    QStringList castKeywords;
    /// FX-S4: `RememberObjects$` (Targeted, Self, Remembered or RememberedCard), the cards the effect's statics read as
    /// `IsRemembered`. `TriggeredPlayer` instead remembers the triggering event's player, read as `ControlledBy
    /// Remembered` (@ref remembersPlayer). Empty when the link remembers nothing.
    QString rememberObjects;
    /// `RememberObjects$ Valid <selector>`: the selector text; the effect remembers the battlefield permanents that
    /// match it when it resolves. Empty for every other form.
    QString rememberValid;
    /// True when @ref rememberObjects is `TriggeredPlayer`: the link remembers a player, not a card.
    bool remembersPlayer = false;
    /// `RememberObjects$ Targeted & TargetedOwner` read by a `sharesNameWith RememberedLKI` static with `Caster$
    /// Player.IsRemembered` (Reflector Mage): the server keeps only the target's last-known name (taken before it
    /// moved) and its owner, not the card.
    bool remembersTargetedNames = false;
    /// True when @ref rememberObjects carries cards (a card part beside a player one, e.g. `ChosenPlayer & Targeted`).
    bool remembersCards = false;
    /// `RememberObjects$ TriggeredCard`: the link remembers the spell (or permanent) the trigger it is chained from was
    /// about. The server reads it from the offered trigger's event; the support check only lets it stand in the
    /// `Execute$` chain of a SpellCast trigger (where the event supplies that spell).
    bool remembersTriggered = false;
    /// True when @ref rememberObjects is `TriggeredAttackerLKICopy`: the attacker of the attack trigger that made this
    /// link.
    bool remembersTriggeredAttacker = false;
    /// `RememberObjects$ Targeted` with no ValidTgts: the effect keeps the parent link's targets, so it is supported
    /// only behind a targeted link (the chain check adds `targets:none` when there is none).
    bool remembersParentTarget = false;
    /// F3-9: `ImprintCards$` (Self, Targeted, Imprinted; `ThisTargetedCard` and a `ParentTarget` with no ValidTgts of
    /// its own read as Targeted): the cards the effect's statics and triggers read as `IsImprinted`. Empty when the
    /// link imprints nothing.
    QString imprintObjects;
    /// The `Triggers$` entries carrying `OneOff$ True`: each offers once, then is spent on its own (the Effect keeps
    /// its other triggers and statics).
    QStringList oneOffTriggers;
    /// `Boon$ True`: the single trigger this link adds is a boon. It offers once (BoonAmount$ times), and the effect
    /// is removed once the last offer resolves (undo puts it back).
    bool boon = false;
    /// `AtEOT$ Exile|Sacrifice|Destroy`: what the next end step does to the effect's source permanent (a
    /// TokenEffect::EndStep value, 0 for nothing). "Exile it at the beginning of the next end step."
    int atEot = 0;
    /// `BoonAmount$ N` on a boon's trigger: the boon offers N times before the effect is spent (1 when absent, and
    /// for every Effect that is not a boon). Each offer spends one use.
    int boonCount = 1;
    /// `ExileOnMoved$ Zone` with nothing remembered: the effect ends when the card its lines read as `EffectSource`
    /// leaves that zone. @ref exileOnMoved keeps the zone; this flag says the source card is watched, not a remembered
    /// set.
    bool watchesEffectSource = false;
    /// EFFECT-REMEMBERED: a trigger fires as a remembered card leaves the battlefield, so the set is not pruned by
    /// moves.
    bool watchesLeaving = false;
    /// CE6: an end trigger (see effectTriggerEndsOnLeave) names the remembered and/or imprinted cards leaving the
    /// battlefield: the effect ends when one does, as `ExileOnMoved$ Battlefield` does for the remembered set.
    bool endsWhenRememberedLeave = false;
    bool endsWhenImprintedLeave = false;
    /// `ExileOnMoved$ Zone`: the effect ends when a remembered card leaves that zone. `ForgetOnMoved$ Zone`: that card
    /// is dropped from the remembered set instead. Zone is Battlefield, Exile, Graveyard or (ExileOnMoved only) Stack,
    /// or a comma list of them; empty when absent.
    QString exileOnMoved;
    QString forgetOnMoved;
    /// `ImprintOnHost$ True` on a permission-only Effect: its stored permissions are the host's imprint, which a later
    /// `ChangeZone | Defined$ Imprinted | Origin$ Command | Destination$ Exile` of the same host ends.
    bool imprintOnHost = false;
    /// `ForgetOnPhasedIn$ True`: a remembered card is dropped from the set once it is phased in again (CR 702.26);
    /// the effect ends once none is left. Needs `RememberObjects$` cards.
    bool forgetOnPhasedIn = false;
    /// `ForgetOnPhasedIn$` with a hosted trigger that phases the cards in `Tapped$ True`: so does the phase-in made
    /// when the source is gone (a token copy that left, a conceded controller).
    bool phaseInTapped = false;
    /// `ForgetCounter$ Type`: a remembered card is dropped from the set once it has no counter of that type left
    /// (normalized name). Needs `RememberObjects$` cards; empty when absent.
    QString forgetCounter;
    /// `ForgetOnCast$ <selector>`: the effect binds to the next spell its controller casts that the selector matches,
    /// applies to that spell only, and ends when the spell leaves the stack (CS6). Empty when absent or `False`.
    QString forgetOnCast;
    /// `SetChosenNumber$ X`: the amount (an integer, an SVar name or a `Count$` expression) the server works out when
    /// the link resolves and keeps on the entry, where an effect-hosted cost modifier reads `Count$ChosenNumber`.
    QString chosenNumber;
    QStringList reasons; ///< why the link can't be run; empty when it can
    /// GRANTED-KW-MANUAL: support-only reasons for a granted keyword left to the players; they do not refuse the link.
    QStringList manualReasons;

    [[nodiscard]] bool supported() const
    {
        return reasons.isEmpty() &&
               (!statics.isEmpty() || !triggers.isEmpty() || !replacements.isEmpty() || !effectAbilities.isEmpty());
    }

    /// FX-REPL: `ReplacementEffects$` names are supported when each line is a replacement the server applies for an
    /// effect (a global "would go to the graveyard, goes elsewhere instead" redirect); any other event or shape
    /// keeps the link manual with `replacement:<label>`. `StaticAbilities$` may name several statics when each one
    /// is evaluable; cost-change modes are not (the cost path is not read from effects).
    /// Reads @p link (`DB$ Effect | StaticAbilities$ Name | Triggers$ A,B`) against the face's @p svars. Supported:
    /// no `Duration$`, an end-of-turn or end-of-combat one, or `Permanent`; named statics that each have a compute
    /// that evaluates them, triggers whose mode and Execute chain the server
    /// can run, and no replacements, and remembered cards only as `RememberObjects$` (cards) read by the static.
    /// Reasons are stable keys (`param:Effect.X`, `static:...`, `trigger:...`).
    static EffectStaticSpec parse(const ScriptAbility &link, const QMap<QString, QString> &svars);
};

} // namespace rules

#endif
