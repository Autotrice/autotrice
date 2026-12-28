// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_DEFINED_SPEC_H
#define COCKATRICE_RULES_DEFINED_SPEC_H

#include "player_spec.h"
#include "valid_selector.h"

#include <QList>
#include <QString>
#include <QStringList>

namespace rules
{

/**
 * The card-valued `Defined$` forms an untargeted effect names its subject with (DEFINED-S1). One parser the
 * card effects share (Pump, Destroy, ChangeZone); the server side reads the same spec in
 * game/defined_resolver.h.
 *
 *  - `Self`, `Card.Self`, `Self.<selector>`, `EffectSource`, `CorrectedSelf`, `Effect.Self`: the effect's own
 *    permanent (an activated ability's or trigger's source), the filtered form only when it matches the selector;
 *    `EffectSource` / `Effect.Self` also name it after it left the battlefield.
 *  - `Targeted`, `ThisTargetedCard`, `TargetedCard`: the targets the chain chose (the link's own included).
 *    `Targeted.<selector>` / `ThisTargetedCard.<selector>` keep only the ones matching the selector.
 *  - `ParentTarget`: the targets of the targeted link just before this one (`parent`); `ParentTarget.<selector>`
 *    filters them.
 *  - `Enchanted`, `Equipped`, `AttachedTo`: the permanent the source is attached to. `AttachedTo <selector>`
 *    keeps it only when the host matches the selector. `AttachedTo <defined>.<selector>` names the cards attached
 *    to the object `<defined>` names (`AttachedTo Targeted.Equipment`: the Equipment attached to the target),
 *    kept only when they match the selector.
 *  - `AttachedBy <card>`: the permanent that card was attached to (Forge's spelling). Only the trigger-subject
 *    forms are read: the offer's record keeps the host of the card that set the trigger off as it left.
 *  - `Remembered`, `RememberedCard`, `RememberedLKI`, `DelayTriggerRemembered` / `DelayTriggerRememberedLKI`,
 *    `Remembered.<selector>`: the cards an earlier link of the same resolve remembered (the selector filters them);
 *    the `LKI` spellings read the same set, a remembered object whose card has left the battlefield included.
 *  - `Sacrificed` / `SacrificedCards`: the cards an activated ability's cost sacrificed, or an earlier
 *    `RememberSacrificed$` link.
 *  - `Discarded` / `DiscardedCards`: the cards an activated ability's discard cost paid, as the objects they
 *    became (COST-PAID-LKI). Only ChangeZone reads them.
 *  - `Valid <selector>`: every battlefield permanent matching the selector (only where the caller allows it).
 *  - `ValidAll <selector>`: every card in the game matching the selector, in any zone (only where the caller allows
 *    it; the server scans each player's zones).
 *  - `ValidGraveyard <selector>`: every card in a graveyard matching the selector (ChangeZone from a graveyard only).
 *  - `ValidExile` / `ValidHand` / `ValidLibrary <selector>`: every card in that zone matching the selector;
 *    ChangeZone out of that zone reads them.
 *
 *  - `TriggeredCard`, `TriggeredCardLKICopy`, `TriggeredNewCard`, `TriggeredNewCardLKICopy` (TRIG-CTX-b: for an
 * entering permanent the card in its new zone is the card itself): the permanent whose entering set the trigger off,
 * while it is still on the battlefield (DEFINED-MORE). The `LKICopy` spelling names the same object: the live card
 * while it is still there, its last-known information otherwise (LKI-TRIGGERED). `Triggered<...>LKICopy.<selector>`
 * keeps only the named cards matching the selector.
 *  - The plural spellings (`TriggeredAttackers`, `TriggeredBlockers`, `TriggeredSources`, `TriggeredTargets`) name
 *    every such object of the event, not the one; the record keeps the list.
 *  - `TriggeredCards`: the batch of a `ChangesZoneAll` trigger.
 *  - `TriggeredSpellAbilityTargets`: the targets of the triggering spell ability, from its arrows on the stack.
 *  - `A & B`: every card the parts name, in order, without duplicates (DEFINED-MORE). A part may be a player
 *    (`You`, `Player`, `Opponent`) for Pump only: it names no cards, and the server tracks no keyword on a player.
 *
 *  - `ChosenCard`: the cards a `ChooseCard` link of the same resolve chose, else the ones the source permanent keeps
 *    from an earlier resolve (CHOSEN-STATE).
 *  - `Imprinted`: the cards imprinted on the source permanent (`Imprint$ True` moves, `ImprintChosen$`; CHOSEN-STATE).
 *  - `ExiledWith` / `ExiledWithSource`: the cards the source exiled that are still in exile (ChangeZone reads
 *    them).
 *
 *  - `TriggeredSpellAbility`, `TriggeredSourceSA`, `Parent`, `ValidStack <selector>`: a spell or ability on a
 *    stack, not a card in a zone (STACK-OBJECTS). Only Counter and CopySpellAbility read these; `Parent` is the
 *    ability that spawned the link, `TriggeredSourceSA` the source spell ability of the trigger's event.
 *
 *  - `Spawner>A`: the subject @p A names, read from the record of the trigger that spawned this link (a reflexive or
 *    delayed trigger's parent) instead of this link's own event. The offer carries both records.
 *
 * Anything else (`ImprintedController`, `You`...) is unsupported, and the reason names the form, so the ability
 * stays manual.
 */
struct DefinedSpec
{
    enum Kind
    {
        Unsupported,
        Self,
        Targeted,
        Enchanted,
        Equipped,
        /// `AttachedTo` / `AttachedTo <selector>`: the permanent the source is attached to, kept only when the
        /// selector (if any) matches it. `AttachedTo <defined>.<selector>`: the cards attached to the object the
        /// nested `<defined>` names (kept in `parts`), filtered by the selector.
        AttachedTo,
        /// ATTACHED-BY-LKI: `AttachedBy <card>`: the permanent that card was attached to. The parts hold the one
        /// card form; only the trigger-subject forms are read (an offer's record keeps the host of its card).
        AttachedBy,
        Remembered,
        ValidCards,
        /// `ValidAll <selector>`: every card in the game matching the selector, in any zone (the server scans each
        /// player's zones). A caller that reads a Valid selector reads this one too.
        AllCards,
        Triggered,  ///< TriggeredCard / TriggeredCardLKICopy: the permanent whose entering set the trigger off
        Combined,   ///< `A & B`: the union of the parts (DEFINED-MORE)
        ChosenCard, ///< the cards a ChooseCard chose (CHOSEN-STATE)
        Imprinted,  ///< the cards imprinted on the source permanent (CHOSEN-STATE)
        PlayerPart, ///< `You`, `Player`, `Opponent` as one part of a Combined value: names players, no cards
        /// LKI-TRIGGERED: TriggeredNewCard / TriggeredNewCardLKICopy: the event card as the object it became in the
        /// zone it moved to (a dies trigger's card in the graveyard); for an entering permanent, the permanent itself
        TriggeredNew,
        /// LKI-TRIGGERED: TriggeredAttacker / TriggeredAttackerLKICopy: the attacking creature of an attack or block
        /// trigger
        TriggeredAttacker,
        /// TRIGGERED-TARGET-2: TriggeredTarget / TriggeredTargetLKICopy: the permanent a DamageDone trigger's damage
        /// went to
        TriggeredTarget,
        /// EXILED-WITH: the cards the source's own abilities exiled that are still in exile (ChangeZone only)
        ExiledWith,
        /// TriggeredSource / TriggeredSourceLKICopy: the object that dealt the damage of a DamageDone trigger. Only
        /// PutCounter reads it, gated by the trigger's scope in script_support; isSupported() keeps it from the rest.
        TriggeredSource,
        /// TriggeredBlocker / TriggeredBlocker(SLKICopy): the creature(s) whose block set this
        /// AttackerBlocked(ByCreature) trigger off. Every API reads the offer's record.
        TriggeredBlocker,
        /// ZO1: the top card of the source controller's library when the line resolves (none if empty). Only
        /// `ChangeZone | Origin$ Library` reads it (checkChangeZone); reasons() refuses it for every other API.
        TopOfLibrary,
        /// ZO1: the bottom card of the caster's library when the line resolves (none if empty). Only
        /// `ChangeZone | Origin$ Library` reads it; reasons() refuses it for every other API.
        BottomOfLibrary,
        /// `ValidGraveyard <selector>`: every card in any player's graveyard matching the selector when the link
        /// resolves. Only `ChangeZone | Origin$ Graveyard` reads it (reasons() refuses it for every other API).
        ValidGraveyard,
        /// `ValidExile` / `ValidHand` / `ValidLibrary <selector>`: every card in that zone matching the selector
        /// when the link resolves; `zone` names which. ChangeZone out of that zone reads them, as do CopyPermanent
        /// and a Pump whose `PumpZone$` reaches it (reasons() refuses the rest).
        ValidZone,
        /// COST-PAID-LKI: `DiscardedCards`: the cards the activated ability's discard cost paid, as the objects they
        /// became. Only ChangeZone reads it (reasons() refuses it for every other API).
        DiscardedCards,
        /// R6a: `OriginalHost`: the card the ability was originally printed on. For a granted ability that is the
        /// grantor (the static's source); for a printed one it is the ability's own source.
        OriginalHost,
        /// COST-PAID-LKI: `Sacrificed`: the cards an activated ability's cost sacrificed, or the cards an earlier
        /// `RememberSacrificed$` link of this resolve remembered, as the objects they became.
        Sacrificed,
        /// PAID-TAPPED: `Tapped`: the permanents a `tapXType` cost tapped to pay for the spell or ability, as the
        /// objects they are (PutCounter on the creature tapped to cast Swallow Whole).
        PaidTapped,
        /// `TriggeredSpellAbility>TappedCards`: the permanents the triggering ability's `tapXType` cost tapped (an
        /// AbilityCast trigger's `RememberObjects$`, Vodalian War Machine). Only Bookkeeping reads it.
        TriggeredSpellTapped,
        /// `Convoked`: the creatures tapped to convoke the spell (Venerated Loxodon), as the objects they are. Only
        /// PutCounter reads it.
        Convoked,
        /// COPY-BATCH: `TriggeredCards`: the matching cards of a `ChangesZoneAll` trigger's batch.
        TriggeredCards,
        /// STACK-OBJECTS: a spell or ability on a stack, not a card in a zone: `TriggeredSpellAbility`,
        /// `TriggeredSourceSA`, `Parent` or `ValidStack <selector>`. Only Counter and CopySpellAbility read it
        /// (reasons() refuses it for every other API).
        StackObject,
        /// TRIGGERED-SA-TARGETS: `TriggeredSpellAbilityTargets`: the permanents or players the triggering spell
        /// ability targets, read from its arrows while it is still on the stack.
        TriggeredSpellAbilityTargets
    };

    /// STACK-OBJECTS: the stack object a StackObject form names.
    enum class StackRef
    {
        TriggeredSpellAbility, ///< the spell or ability that set the trigger off
        TriggeredSourceSA,     ///< the source spell ability of the trigger's event
        Parent,                ///< the ability that spawned this link (the root of its chain)
        ValidStack,            ///< every stack object matching the selector
    };

    Kind kind = Unsupported;
    QString form;               ///< the value as written
    ValidSelector selector;     ///< for ValidCards, ValidGraveyard, ValidZone and the filtered forms
    QStringList selectorErrors; ///< what ValidSelector could not read, for ValidCards and the filtered forms
    QString zone;               ///< for ValidZone: the zone the form names (Exile, Hand, Library)
    QList<DefinedSpec> parts;   ///< for Combined: the supported parts, in order; for AttachedTo with a named host: it
    PlayerSpec player;          ///< for PlayerPart
    /// `ParentTarget`: the target of the targeted link just before this one, not this link's own target.
    bool parent = false;
    /// STACK-OBJECTS: for StackObject, which stack object the form names.
    StackRef stackRef = StackRef::TriggeredSpellAbility;
    /// `EffectSource`: the effect's source object, even when it has left the battlefield.
    bool effectSource = false;
    /// LKI-TRIGGERED: the form was written `<base>LKICopy`. It names the same object as the base form: the live card
    /// while it is still there, its last-known information otherwise, so no API's own live-object reader is required.
    bool lkiCopy = false;
    /// LKI-TRIGGERED: the form was written in the plural (`TriggeredAttackers`, `TriggeredBlockers`,
    /// `TriggeredSources`, `TriggeredTargets`): it names every such object the event supplies, not the one.
    bool plural = false;
    /// TARGETED-SOURCE: the form was written `TargetedSource`: the source of what the chain targeted. A targeted card
    /// (a spell on the stack) is its own source, so it names the targeted cards; only Pump reads it.
    bool targetedSource = false;
    /// SPAWNER-REF: the form was written `Spawner>...`: it names a subject of the trigger that spawned this link (a
    /// reflexive trigger's or a delayed trigger's parent), whose record the offer carries beside its own. The rest of
    /// the spec is the inner form's, read from that record.
    bool spawner = false;

    /// A Combined value that names players as well as cards (`You & Valid Permanent.YouCtrl`).
    [[nodiscard]] bool hasPlayerPart() const
    {
        for (const DefinedSpec &part : parts) {
            if (part.kind == PlayerPart) {
                return true;
            }
        }
        return false;
    }

    static DefinedSpec parse(const QString &value);

    /// The attacked-defender union `TriggeredDefender.Opponent & Valid Planeswalker.TriggeredDefender` (Hellrider):
    /// the player an attacker attacks, or the planeswalker it attacks instead. Only DealDamage reads it, from an
    /// attack trigger's record; it is not a DefinedSpec kind.
    [[nodiscard]] static bool isAttackedDefenderForm(const QString &value);

    /// Whether the server can read the form (a ValidCards selector must be fully understood). A StackObject form is
    /// read only by the two stack APIs, each of which judges it in its own check, so it is not "supported" here.
    [[nodiscard]] bool isSupported() const
    {
        return kind != Unsupported && kind != StackObject && kind != TopOfLibrary && kind != BottomOfLibrary &&
               (!readsSelector() || selectorErrors.isEmpty());
    }
    /// Reads the chain's one target, so an earlier link must have drawn an arrow.
    [[nodiscard]] bool needsTarget() const
    {
        return kind == Targeted || anyPart(&DefinedSpec::needsTarget);
    }
    /// Reads the target of the link just before this one (`ParentTarget`).
    [[nodiscard]] bool usesParentTarget() const
    {
        return parent || anyPart(&DefinedSpec::usesParentTarget);
    }
    /// Reads cards an earlier link of the same resolve remembered.
    [[nodiscard]] bool needsRemembered() const
    {
        // A Valid selector naming remembered objects (`Card.IsRemembered`) reads the same set.
        const bool validRemembered = (kind == ValidCards || kind == AllCards || kind == ValidZone) &&
                                     form.contains(QLatin1String("IsRemembered"));
        // A ValidStack selector naming remembered objects (`Spell.IsRemembered`) reads the same set.
        const bool stackRemembered =
            kind == StackObject && stackRef == StackRef::ValidStack && form.contains(QLatin1String("IsRemembered"));
        return kind == Remembered || stackRemembered || validRemembered || anyPart(&DefinedSpec::needsRemembered);
    }
    /// Reads the card that set a trigger off, so the link must run from a trigger of an entering permanent.
    [[nodiscard]] bool usesTriggered() const
    {
        return kind == Triggered || anyPart(&DefinedSpec::usesTriggered);
    }
    /// Reads the event card in its new zone (TriggeredNewCard*), so the trigger's event must hand one over.
    [[nodiscard]] bool usesTriggeredNew() const
    {
        return kind == TriggeredNew || anyPart(&DefinedSpec::usesTriggeredNew);
    }
    /// Reads the attacking creature (TriggeredAttacker*), so the trigger must be an attack or block trigger.
    [[nodiscard]] bool usesTriggeredAttacker() const
    {
        return kind == TriggeredAttacker || anyPart(&DefinedSpec::usesTriggeredAttacker);
    }
    /// Reads the blocking creature (TriggeredBlocker*), so the trigger must be an AttackerBlockedByCreature trigger.
    [[nodiscard]] bool usesTriggeredBlocker() const
    {
        return kind == TriggeredBlocker || anyPart(&DefinedSpec::usesTriggeredBlocker);
    }
    /// Reads the permanent the damage went to (TriggeredTarget*), so the trigger must be a DamageDone trigger.
    [[nodiscard]] bool usesTriggeredTargetCard() const
    {
        return kind == TriggeredTarget || anyPart(&DefinedSpec::usesTriggeredTargetCard);
    }
    /// Reads the damage source (TriggeredSource*), so the trigger's event must hand one over.
    [[nodiscard]] bool usesTriggeredSource() const
    {
        return kind == TriggeredSource || anyPart(&DefinedSpec::usesTriggeredSource);
    }
    /// Reads the targets of the triggering spell ability (`TriggeredSpellAbilityTargets`), so the trigger must be a
    /// spell cast whose spell is still on the stack.
    [[nodiscard]] bool usesTriggeredSpellAbilityTargets() const
    {
        return kind == TriggeredSpellAbilityTargets || anyPart(&DefinedSpec::usesTriggeredSpellAbilityTargets);
    }
    /// Reads a ChangesZoneAll trigger's batch (`TriggeredCards`).
    [[nodiscard]] bool usesTriggeredCards() const
    {
        return kind == TriggeredCards || anyPart(&DefinedSpec::usesTriggeredCards);
    }
    /// TRIGGER-POOL: the form names objects of the event that set the trigger off (`TriggeredCard`,
    /// `TriggeredAttackers`, `TriggeredCards.<selector>`, ...), which the offer's record keeps. The shared resolver
    /// reads them; a caller that pools cards from a trigger reads these forms the same way.
    [[nodiscard]] bool isEventObject() const
    {
        switch (kind) {
            case Triggered:
            case TriggeredNew:
            case TriggeredAttacker:
            case TriggeredBlocker:
            case TriggeredTarget:
            case TriggeredSource:
            case TriggeredCards:
                return selectorErrors.isEmpty();
            default:
                return false;
        }
    }
    /// SPAWNER-REF: whether some part reads a Triggered* object of the link's own event (written without the
    /// `Spawner>` qualifier), so that event must supply it. A `Spawner>` part reads the spawning trigger's record,
    /// which the offer carries beside its own.
    [[nodiscard]] bool usesOwnTriggered() const
    {
        if (!spawner) {
            switch (kind) {
                case Triggered:
                case TriggeredNew:
                case TriggeredAttacker:
                case TriggeredBlocker:
                case TriggeredTarget:
                case TriggeredSource:
                case TriggeredCards:
                case TriggeredSpellAbilityTargets:
                    return true;
                default:
                    break;
            }
        }
        for (const DefinedSpec &part : parts) {
            if (part.usesOwnTriggered()) {
                return true;
            }
        }
        return false;
    }
    /// SPAWNER-REF: whether some part reads the record of the trigger that spawned the link, so one must have.
    [[nodiscard]] bool usesSpawner() const
    {
        for (const DefinedSpec &part : parts) {
            if (part.usesSpawner()) {
                return true;
            }
        }
        return spawner;
    }
    /// Reads the cards an activated ability's cost sacrificed or an earlier link remembered as sacrificed.
    [[nodiscard]] bool usesSacrificed() const
    {
        return kind == Sacrificed || anyPart(&DefinedSpec::usesSacrificed);
    }
    /// The refusal reasons for @p api: empty when supported, else `defined:<api>.<form>` or the selector's `valid:`
    /// parts.
    /// @p allowValid says whether `Valid <selector>` is a form this API reads.
    [[nodiscard]] QStringList reasons(const QString &api, bool allowValid) const;

private:
    /// The kinds whose selector filters the cards they name (a selector error keeps the form manual).
    [[nodiscard]] bool readsSelector() const
    {
        return kind == ValidCards || kind == AllCards || kind == ValidGraveyard || kind == ValidZone ||
               kind == Remembered || kind == Targeted || kind == Triggered || kind == TriggeredNew ||
               kind == TriggeredAttacker || kind == TriggeredBlocker || kind == TriggeredTarget ||
               kind == TriggeredSource || kind == TriggeredCards || kind == TriggeredSpellAbilityTargets ||
               kind == AttachedTo || kind == Self || kind == OriginalHost;
    }
    [[nodiscard]] bool anyPart(bool (DefinedSpec::*test)() const) const
    {
        for (const DefinedSpec &part : parts) {
            if ((part.*test)()) {
                return true;
            }
        }
        return false;
    }
};

/// PutCounter on a player: the name a player's counter of Forge kind @p forgeType has in the counter list, empty for a
/// kind the server doesn't put on players. Poison is the player's existing "poison" counter; the others are found by
/// name (case-insensitive) or created on first use.
inline QString playerCounterName(const QString &forgeType)
{
    const QString t = forgeType.trimmed().toLower();
    if (t == QLatin1String("poison") || t == QLatin1String("energy") || t == QLatin1String("experience") ||
        t == QLatin1String("ticket") || t == QLatin1String("radiation")) {
        return t;
    }
    if (t == QLatin1String("rad")) {
        return QStringLiteral("radiation"); // `CounterType$ RAD` is Forge's name for a rad counter
    }
    return {};
}

/// The one key a player counter called @p name is counted under, whether a script or the counter list names it:
/// playerCounterName for the kinds the server knows (`RAD` and "Radiation" are both "radiation"), the lower-case name
/// for any other counter. The boards the server fills and the counts that read them both use it.
inline QString playerCounterKey(const QString &name)
{
    const QString known = playerCounterName(name);
    return known.isEmpty() ? name.trimmed().toLower() : known;
}

/// `DefinedCards$ Top_N_OfLibrary`: the N (>= 1) top cards of the acting player's library, 0 for any other word.
inline int topNOfLibraryCount(const QString &word)
{
    const QString w = word.trimmed();
    const QString head = QStringLiteral("Top_");
    const QString tail = QStringLiteral("_OfLibrary");
    if (!w.startsWith(head) || !w.endsWith(tail) || w.size() <= head.size() + tail.size()) {
        return 0;
    }
    bool ok = false;
    const int n = w.mid(head.size(), w.size() - head.size() - tail.size()).toInt(&ok);
    return ok && n >= 1 && n <= 100 ? n : 0;
}

/// `ChooseFromDefined$ TopThirdOfLibrary`: a library search limited to the top third (rounded up) of the searched
/// library. Returns the divisor (3), 0 for any other word.
inline int topFractionOfLibraryDivisor(const QString &word)
{
    return word.trimmed() == QLatin1String("TopThirdOfLibrary") ? 3 : 0;
}

/// The size of the top slice a `TopThirdOfLibrary` search looks at: @p librarySize divided by the divisor, rounded up.
inline int topFractionOfLibraryCount(int divisor, int librarySize)
{
    return divisor > 0 ? (librarySize + divisor - 1) / divisor : librarySize;
}

} // namespace rules

#endif
