// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_TRIGGER_SPELLCAST_H
#define COCKATRICE_RULES_TRIGGER_SPELLCAST_H

#include "card_script.h"
#include "mana_provenance.h"
#include "valid_selector.h"

#include <QList>
#include <QMap>
#include <QString>
#include <QStringList>

namespace rules
{

struct TriggerSpec;

/// What a spell cast looks like to a `Mode$ SpellCast` trigger: the spell as a card, plus its colours (which
/// ValidSelector deliberately does not judge, so battlefield-card selectors stay as they were).
struct SpellFacts
{
    CardFacts card;
    bool colorsKnown = false;
    QStringList colors;          ///< "White", "Blue", "Black", "Red", "Green"; empty means colorless
    bool xKnown = false;         ///< the mana cost was read, so @c hasXInCost is an answer
    bool hasXInCost = false;     ///< the mana cost has {X} (`HasXManaCost$ True`)
    bool singleKnown = false;    ///< the script was read, so @c takesOneTarget is an answer
    bool takesOneTarget = false; ///< the spell takes at most one target (the `singleTarget` prop)
    /// The cost was paid (CostPayer ran for it), so @c manaSpent and @c timesKicked are answers. Only the paid event
    /// carries them; the cast event itself fires before any mana is spent.
    bool paidKnown = false;
    int manaSpent = 0;   ///< total mana spent to cast it (the `ManaSpent <op><N>` prop)
    int timesKicked = 0; ///< times the kicker was paid (the `Kicked` prop)
    /// The per-colour spent mana was recorded (only the paid event has it), so @c coloredManaSpent is an answer.
    bool manaTypesKnown = false;
    int coloredManaSpent = 0; ///< mana of the five colours spent on it (`NoColoredMana$`)
    /// M1-4: whether the permission of the watcher being judged is one the spell was cast through
    /// (`Card.CastSa Spell.MayPlaySource`, `ValidSA$ Spell.MayPlaySource`). Set per watcher by the server.
    bool sourceKnown = false;
    bool throughSource = false;
    /// CS8: where the mana spent came from (`ManaFromTreasure`, `ManaFromCreature_3`); only the paid event has it.
    rules::SpentProvenance spentFrom;
    /// CS8: the watcher's own permanent (id, zoneChanges), for `ManaFromCard.StrictlySelf`. Set per watcher.
    bool hostKnown = false;
    int hostId = -1;
    int hostZoneChanges = 0;
    bool operator==(const SpellFacts &) const = default;
};

/// A SpellCast `ValidCard$`: comma-separated alternatives, each a ValidSelector plus colour props
/// (`Card.Red+YouCtrl`, `Card.nonBlack`, `Card.Colorless`, `Card.MultiColor`) that are split out and judged here.
class SpellFilter
{
public:
    /// @p allowX accepts stat tests against an SVar (`Card.cmcEQX`, `Card.cmcEQY`); only a caller that binds the
    /// named value when the spell is judged may pass it (ValidCard$, not ValidSA$).
    static SpellFilter parse(const QString &text, bool allowX = false);

    /// Parts neither ValidSelector nor the colour props understand, e.g. `wasCastFromExile`.
    QStringList unsupported;
    [[nodiscard]] bool isSupported() const
    {
        return unsupported.isEmpty();
    }
    [[nodiscard]] Match matches(const SpellFacts &spell) const;
    /// Each comma alternative judged on its own, in order (`ActivatorThisTurnCastEach$` counts them separately).
    [[nodiscard]] QList<Match> matchesEach(const SpellFacts &spell) const;
    /// Some alternative asks what the spell targets (`IsTargeting ...`): judged on the target event, like
    /// `TargetsValid$`, while a plain alternative beside it is judged at the cast.
    [[nodiscard]] bool usesTargeting() const;
    /// Only the alternatives that do not ask for targets (the cast-event alternatives).
    [[nodiscard]] Match matchesNonTargeting(const SpellFacts &spell) const;
    /// Only the alternatives that ask for targets (`Spell.IsTargeting <selector>`).
    [[nodiscard]] Match matchesTargeting(const SpellFacts &spell) const;
    /// Some alternative asks for a spell cast through the watcher's own permission (`MayPlaySource`).
    [[nodiscard]] bool usesSource() const;
    /// Some alternative tests a stat against an SVar (`Card.cmcEQX`): the caller must bind the value before
    /// matching, or the test answers Unknown.
    [[nodiscard]] bool usesX() const;
    /// The one SVar every X test names ("X", "Y", ...); empty when none does or alternatives name different ones
    /// (only one value can be bound).
    [[nodiscard]] QString xVar() const;
    /// The selector of each comma alternative, for a caller that fills their nested `Valid <selector>` references.
    [[nodiscard]] QList<ValidSelector> selectors() const;
    /// SVar tests the watcher's @p svars cannot count (`x:X`): the coverage reason for keeping the trigger manual.
    [[nodiscard]] QStringList unreadableX(const QMap<QString, QString> &svars) const;

private:
    struct Alternative
    {
        ValidSelector selector;
        QStringList colorProps;
        /// `Spell.IsTargeting <selector>`: this alternative asks what the spell targets.
        bool targeting = false;
        bool throughSource =
            false; ///< `CastSa Spell.MayPlaySource` / `MayPlaySource`: judged by SpellFacts::throughSource
    };
    static Match matchAlternative(const Alternative &alt, const SpellFacts &spell);
    QList<Alternative> alternatives;
};

/// One thing a spell on a stack targets, as a watcher sees it: a permanent (`card`, youControl and isSource set for the
/// watcher) or a player.
struct SpellTargetFacts
{
    CardFacts card;
    bool isPlayer = false;
    bool playerIsYou = false; ///< a player target is the watcher's controller
};

/// A SpellCast `TargetsValid$`: comma-separated alternatives, each a ValidSelector over permanents or a bare
/// `You` / `Opponent` / `Player` word for player targets. `inZoneBattlefield` is dropped: the server only notes
/// targets on a battlefield or players, so it holds for every target it judges.
class TargetsFilter
{
public:
    static TargetsFilter parse(const QString &text);

    QStringList unsupported;
    [[nodiscard]] bool isSupported() const
    {
        return unsupported.isEmpty();
    }
    [[nodiscard]] Match matches(const SpellTargetFacts &target) const;

private:
    ValidSelector cards; ///< the permanent alternatives
    bool hasCards = false;
    bool anyPlayer = false; ///< `Player`
    bool you = false;       ///< `You`
    bool opponent = false;  ///< `Opponent`
};

/// Fills the SpellCast half of @p spec from @p trigger (Mode$ SpellCast): ValidCard$, ValidActivatingPlayer$,
/// TriggerZones$, OptionalDecider$ and the name in Execute$. Called by TriggerSpec::parse. Anything the server cannot
/// judge is a reason in `unsupported`; with none, the trigger is offered when a matching spell is cast.
void parseSpellCast(const ScriptAbility &trigger, TriggerSpec &spec);

/// `SnowSpentForCardsColor$ True`: snow mana of one of the spell's colours was spent on it. The provenance ledger
/// knows snow per mana type (a colour), so each of the spell's colours is asked; an unsure one keeps the answer
/// Unknown, which never offers the trigger.
[[nodiscard]] Match snowOfSpellColors(const SpellFacts &spell);

/// Whether mana provenance prop @p prop (`ManaFromTreasure`, `ManaFromCreature_2`, `ManaFromCard.StrictlySelf`)
/// holds for @p spent. @p hostKnown/@p hostId/@p hostZoneChanges name the watcher's own permanent for `StrictlySelf`.
[[nodiscard]] Match manaFromPropMatches(const QString &prop,
                                        const SpentProvenance &spent,
                                        bool hostKnown = false,
                                        int hostId = -1,
                                        int hostZoneChanges = 0);

/// One `ValidSA$` alternative of the activated-ability kind (`Activated[.<props>]` / `SpellAbility[.<props>]`): the
/// activation kind, whether mana abilities count, the tap cost, the extra cost kinds and who controls the ability.
/// AbilityCast and SpellAbilityCast read them the same way. @p controller is narrowed by `YouCtrl` / `OppCtrl`
/// (1 you, -1 opponent, 0 unnamed). Returns false when a prop is one the server can't judge; @p spec then keeps what
/// was read.
bool parseActivatedAbilityTerm(const QString &term, TriggerSpec &spec, int &controller);

/// `Mode$ SpellAbilityCast` as the Magus Lucea Kane effect writes it (`ValidSA$ Activated,Spell | HasXManaCost$ True`):
/// a SpellCast trigger that also listens for activated abilities, with {X} in the spell's mana cost or the ability's
/// cost. Any other shape is a reason in `unsupported`.
void parseSpellAbilityCast(const ScriptAbility &trigger, TriggerSpec &spec);

/// parseSpellCast plus the Execute$ lookup in @p face's SVars: sets executeAbility, or adds `svar-missing:<name>`.
TriggerSpec parseSpellCastTrigger(const CardFace &face, const ScriptAbility &trigger);

} // namespace rules

#endif
