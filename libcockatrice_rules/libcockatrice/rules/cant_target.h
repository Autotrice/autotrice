// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef COCKATRICE_RULES_CANT_TARGET_H
#define COCKATRICE_RULES_CANT_TARGET_H

#include "card_script.h"
#include "static_condition.h"
#include "valid_selector.h"

#include <QStringList>

namespace rules
{

/**
 * CANT-TARGET: `S:Mode$ CantTarget | ValidTarget$ <sel>[,Player] | ValidSource$ <sel> | ValidSA$
 * Spell,Activated,Triggered | Activator$ <who> | AffectedZone$ <zones>`. Whatever it names can't be the target of what
 * it names. Pure parse; the server reads the board on every targeting check, so nothing is stored and the restriction
 * ends when the static's source leaves. A param or selector it can't read is a reason and the static restricts nothing.
 */
struct CantTargetStatic
{
    bool present = false;
    ValidSelector card;     ///< the card part of ValidTarget$
    bool hasCard = false;   ///< ValidTarget$ names cards (or is absent with an AffectedZone$)
    bool anyCard = false;   ///< no ValidTarget$: every card in the affected zones
    bool hasPlayer = false; ///< ValidTarget$ lists a player word
    ValidSelector::PlayerWord players =
        ValidSelector::PlayerWord::Player; ///< which players, relative to the static's controller
    ValidSelector source;                  ///< ValidSource$ (the spell, or the source of the ability)
    bool hasSource = false;
    bool spell = true;     ///< ValidSA$ includes Spell (all three when absent)
    bool activated = true; ///< ValidSA$ includes Activated
    bool triggered = true; ///< ValidSA$ includes Triggered
    bool hasActivator = false;
    ValidSelector::PlayerWord activator =
        ValidSelector::PlayerWord::Player; ///< Activator$, relative to the static's controller
    bool fromStack = false;                ///< EffectZone$ Stack: the static works while its own spell is on the stack
    bool sourceIsSpell = false;            ///< ValidSource$ named Spell: a spell source, never an ability's
    /// SourceCanOnlyTarget$: the targeting spell or ability may target only what this selector names ("can't be
    /// the target of spells that can target only Walls"). The server reads the targeting object's own target line.
    bool hasSourceCanOnlyTarget = false;
    ValidSelector sourceCanOnlyTarget;
    QStringList zones; ///< AffectedZone$ words, lower case; battlefield when absent
    StaticCondition condition;
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }
    /// Whether @p player (the caster) is one the Activator$ names, given whether they control the static.
    [[nodiscard]] bool activatorMatches(bool playerIsController) const
    {
        using W = ValidSelector::PlayerWord;
        return !hasActivator || activator == W::Player || (activator == W::You && playerIsController) ||
               (activator == W::Opponent && !playerIsController);
    }
    /// Whether a targeted player is one ValidTarget$ names, given whether they control the static.
    [[nodiscard]] bool playerMatches(bool playerIsController) const
    {
        using W = ValidSelector::PlayerWord;
        return hasPlayer && (players == W::Player || (players == W::You && playerIsController) ||
                             (players == W::Opponent && !playerIsController));
    }

    static CantTargetStatic parse(const ScriptAbility &ability);
};

/**
 * MUST-TARGET: `S:Mode$ MustTarget | ValidSA$ Spell.OppCtrl,Activated.OppCtrl | ValidTarget$ <sel> | ValidZone$
 * Battlefield` ("while an opponent is choosing targets for a spell or ability they control, they must choose at least
 * one <sel> on the battlefield if able", Coalition Flag). Pure parse; the server reads the board whenever the targets
 * of a spell or activated ability are read, so nothing is stored. A param, selector or zone it can't read is a reason.
 */
struct MustTargetStatic
{
    bool present = false;
    ValidSelector card; ///< ValidTarget$: what at least one target must be
    bool spell = false;
    bool activated = false;
    bool fromYou = false; ///< some ValidSA$ part says YouCtrl: the static's controller's own spells and abilities
    bool fromOpp = false; ///< some part says OppCtrl
    bool fromAny = false; ///< some part names no controller
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }
    /// Whether a spell or ability controlled by the caster binds them, given whether the caster controls the static.
    [[nodiscard]] bool bindsCaster(bool casterControls) const
    {
        return fromAny || (fromYou && casterControls) || (fromOpp && !casterControls);
    }
    static MustTargetStatic parse(const ScriptAbility &ability);
};

/**
 * IGNORE-PROTECTION: `Mode$ IgnoreHexproof | IgnoreShroud | Activator$ <who> | ValidEntity$ <sel>[,<player word>]`
 * hosted by an Effect ("until end of turn, your opponents and creatures they control with hexproof can be the targets
 * of spells and abilities you control as though they didn't have hexproof"). The targeting check skips the named
 * keyword on what ValidEntity$ names when the caster is one Activator$ names. Only the Effect-hosted form is read by
 * the server, so a printed line stays manual. `Card.EffectSource` is the card that made the Effect.
 */
struct IgnoreProtectionStatic
{
    bool present = false;
    bool hexproof = false; ///< Mode$ IgnoreHexproof (else IgnoreShroud)
    ValidSelector card;    ///< the card part of ValidEntity$ (with EffectSource taken out)
    bool hasCard = false;
    bool effectSource = false; ///< the card part named `EffectSource`: the card that made the Effect
    bool hasPlayer = false;    ///< ValidEntity$ lists a player word
    ValidSelector::PlayerWord players = ValidSelector::PlayerWord::Player;
    bool hasActivator = false;
    ValidSelector::PlayerWord activator = ValidSelector::PlayerWord::Player;
    bool rememberedActivator = false; ///< `Activator$ Player.IsRemembered`: the players the Effect remembered
    QStringList reasons;

    [[nodiscard]] bool isSupported() const
    {
        return present && reasons.isEmpty();
    }
    [[nodiscard]] bool activatorMatches(bool casterControls) const
    {
        using W = ValidSelector::PlayerWord;
        return !hasActivator || activator == W::Player || (activator == W::You && casterControls) ||
               (activator == W::Opponent && !casterControls);
    }
    [[nodiscard]] bool playerMatches(bool playerIsController) const
    {
        using W = ValidSelector::PlayerWord;
        return hasPlayer && (players == W::Player || (players == W::You && playerIsController) ||
                             (players == W::Opponent && !playerIsController));
    }
    static IgnoreProtectionStatic parse(const ScriptAbility &ability);
};

/**
 * PLAYER-HEXPROOF: what a `S:Mode$ Continuous | Affected$ You[,...] | AddKeyword$ Hexproof|Shroud|Protection:...` line
 * gives the static's controller. Only the `You` part of `Affected$` is read; the other parts name permanents. A
 * keyword, param or condition it can't read gives nothing (the line is not `supported`).
 */
struct PlayerKeywordStatic
{
    bool present = false;
    bool hexproof = false;
    bool shroud = false;
    /// Protection from everything (CR 702.16j).
    bool everything = false;
    /// `Protection:<selector>:<text>` qualities the server can judge, as selectors a source is matched against.
    QList<ValidSelector> protections;
    /// `Protection:ChosenType`: protection from the type the static's host chose (Serra's Emissary).
    bool chosenTypeProtection = false;
    StaticCondition condition;
    QStringList reasons;

    [[nodiscard]] bool supported() const
    {
        return present && reasons.isEmpty() &&
               (hexproof || shroud || everything || chosenTypeProtection || !protections.isEmpty());
    }
    static PlayerKeywordStatic parse(const ScriptAbility &ability);
    /// `Affected$` without its bare `You` parts: the permanent selectors a mixed `You,Creature.YouCtrl` line also
    /// names.
    static QString permanentPartsOf(const QString &affected);
};

/**
 * SEARCH-RESTRICT: `S:Mode$ Continuous | Affected$ Player|Opponent|Player.Opponent|You | AddKeyword$ <keyword>` that
 * changes how the affected players may search libraries: `CantSearchLibrary`, `LimitSearchLibrary` (only the top four
 * cards), or "Spells and abilities you control can't cause you to search your library." The server reads it when it
 * plans a library search. Any other param or affected player is a reason.
 */
struct LibrarySearchStatic
{
    enum class Kind
    {
        CantSearch,
        TopFourOnly,
        OwnCauseCantSearch,
    };
    static constexpr int topLimit = 4;

    bool present = false;
    Kind kind = Kind::CantSearch;
    ValidSelector::PlayerWord who = ValidSelector::PlayerWord::Player; ///< relative to the static's controller
    /// `IgnoreEffectCost$ N`: the generic mana any player may pay, as a special action, to ignore this effect until
    /// end of turn; 0 when the line says no such thing. Other cost forms are a reason.
    int ignoreCost = 0;
    QStringList reasons;

    [[nodiscard]] bool supported() const
    {
        return present && reasons.isEmpty();
    }
    [[nodiscard]] bool affects(bool playerIsController) const
    {
        using W = ValidSelector::PlayerWord;
        return who == W::Player || (who == W::You && playerIsController) || (who == W::Opponent && !playerIsController);
    }
    static LibrarySearchStatic parse(const ScriptAbility &ability);
};

/**
 * PLAYER-UNTAP-ADJUST: `S:Mode$ Continuous | Affected$ You|Player|Player.Opponent | AddKeyword$ UntapAdjust:<sel>:<n>`
 * ("players can't untap more than <n> <sel> during their untap steps"). The server holds the tapped matching
 * permanents of an affected active player through the untap step when more than <n> are tapped, so that player
 * untaps the <n> they choose by hand. A selector, number, param or condition it can't read is a reason.
 */
struct PlayerUntapAdjust
{
    bool present = false;
    ValidSelector::PlayerWord who = ValidSelector::PlayerWord::Player; ///< whose untap step, relative to the controller
    ValidSelector valid;                                               ///< which permanents the limit counts
    int limit = 0;
    StaticCondition condition;
    QStringList reasons;

    [[nodiscard]] bool supported() const
    {
        return present && reasons.isEmpty();
    }
    /// Whether @p activeIsController (the untapping player controls the static) is a player the line names.
    [[nodiscard]] bool appliesTo(bool activeIsController) const
    {
        using W = ValidSelector::PlayerWord;
        return who == W::Player || (who == W::You && activeIsController) || (who == W::Opponent && !activeIsController);
    }
    static PlayerUntapAdjust parse(const ScriptAbility &ability);
};

} // namespace rules

#endif
