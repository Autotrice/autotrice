// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Attach: the support side. The resolve side is game/effects/attach_handler.cpp in the network library.
// The Aura spell (`SP$ Attach` with one battlefield target) and the activated `AB$ Attach` (Equip included, read
// as one by AttachSpec::equipAsAbility) are automated here. CURSE-ATTACH: a plain single-target Attach whose
// ValidTgts is a player (a Curse's synthetic `K:Enchant:Player`/`Enchant:Opponent`) is automated too, attaching to
// the player directly; anything shaped beyond a plain single target stays manual. ATTACH-MOVE: the activated
// `AB$ Attach` that moves the targeted Aura (`Object$ Targeted | Choices$ Creature | Move$ True`, Crown of the Ages)
// is automated; a `Choices$` the server can't judge ("same controller", "shares a type") or an object an earlier link
// moves stays manual.
// ATTACH-NONSPELL: a `DB$ Attach` step (a trigger's or an ability's sub-step) attaches what `Object$` names (default:
// the source permanent) to its one target or to the one card `Defined$` names. ATTACH-PARAMS: `TargetMin$ 0` /
// `TargetMax$ 1` ("up to one target": none chosen does nothing) and `Object$ Targeted` with a `Defined$` host ("attach
// up to one target Equipment to CARDNAME") are read too. ATTACH-CHOICES: `Choices$` (with ChoiceTitle$, Optional$,
// Move$) lets the caster pick the host, or the Aura / Equipment, from a battlefield selector. ATTACH-CHOOSER: a
// `Chooser$` naming one player (Kudzu's TriggeredCardController) has that player answer the pick instead. Several
// targets and a player host for `DB$ Attach`/`Choices$` stay manual. ATTACH-REMEMBER: a step's
// `RememberAttached$ True` remembers the attached permanent (not the host) for the later links. SorcerySpeed$
// and ActivationLimit$ are advisory and never enforced.

#include "../attach_spec.h"
#include "../check_context.h"
#include "../defined_spec.h"
#include "../effect_registry.h"
#include "../player_spec.h"
#include "../script_support.h"
#include "../target_spec.h"
#include "../valid_selector.h"

namespace rules
{

namespace
{

/// ATTACH-PLAYER: a `Defined$` form that names players as the host (a Curse attached to a player), which the
/// server's attach handler reads directly instead of the card resolver.
bool isPlayerHostForm(const QString &defined)
{
    const DefinedSpec spec = DefinedSpec::parse(defined);
    if (spec.isSupported() && spec.kind != DefinedSpec::Targeted) {
        return false; // a card form
    }
    switch (PlayerSpec::parse(defined).kind) {
        case PlayerSpec::Kind::You:
        case PlayerSpec::Kind::Each:
        case PlayerSpec::Kind::Opponents:
        case PlayerSpec::Kind::ChosenPlayer:
            return true;
        default:
            return false;
    }
}

/// ATTACH-UNTARGETED: `Object$` names untargeted cards (anything but the target forms).
bool objectIsUntargeted(const ScriptAbility &ability)
{
    if (!ability.has(QStringLiteral("Object"))) {
        return false;
    }
    const QString object = ability.param(QStringLiteral("Object")).trimmed();
    return DefinedSpec::parse(object).kind != DefinedSpec::Targeted && object != QLatin1String("ThisTargetedCard");
}

/// ATTACH-NONSPELL: a `DB$ Attach` step. The host is the link's one target, or the card `Defined$` names (with a
/// target, only `Defined$ Targeted`, the same card); `Object$` names what is attached and may be `Valid <selector>`.
QStringList checkAttachStep(const ScriptAbility &ability, bool playerChosen)
{
    ScriptAbility rest = ability; // Defined$ and Object$ are read here, with Attach's own rules
    rest.params.removeIf([](const QPair<QString, QString> &p) {
        return p.first == QLatin1String("Defined") || p.first == QLatin1String("Object");
    });
    const bool choosing = ability.has(QStringLiteral("Choices")) || ability.has(QStringLiteral("PlayerChoices"));
    QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "RememberAttached"};
    // ATTACH-REMEMBER: `RememberAttached$ True` remembers the attached permanent for the later links of the resolve.
    if (ability.has(QStringLiteral("RememberAttached")) &&
        ability.param(QStringLiteral("RememberAttached")).trimmed() != QLatin1String("True") &&
        ability.param(QStringLiteral("RememberAttached")).trimmed() != QLatin1String("False")) {
        allowed.remove(QStringLiteral("RememberAttached"));
    }
    if (choosing) {
        allowed.unite({"Choices", "ChoiceTitle", "Chooser", "Move", "PlayerChoices"});
    }
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen);
    // ATTACH-CHOICES: `Choices$` is picked by the caster from a battlefield selector: the host when `Object$` (default
    // Self) is attached, the Aura or Equipment when only `Defined$` names the host.
    if (choosing) {
        // ATTACH-CHOOSER: the picking player, resolved by the server's chooser reader. A form that names one
        // player is asked (the shared reader, which reads Opponent as the one opponent or the one picked); a set of
        // players (or an unreadable form) can't answer as one.
        const QString chooser = ability.param(QStringLiteral("Chooser")).trimmed();
        if (!chooser.isEmpty() && !chooserNamesOnePlayer(chooser)) {
            reasons.append(QStringLiteral("attach:chooser"));
        }
        if (ability.has(QStringLiteral("Choices"))) {
            QString choices = ability.param(QStringLiteral("Choices")).trimmed();
            // ATTACH-CHOICES: `<selector>.sharesControllerWith AttachedBy Targeted` (Simic Guildmage) is the plain
            // selector plus a reference to the card the Aura is attached to. The Attach handler judges the
            // reference (it has the Aura and its host); only the selector part is checked here.
            static const QString sharesControllerWithHost = QStringLiteral(".sharesControllerWith AttachedBy Targeted");
            const bool sameControllerAsHost = choices.endsWith(sharesControllerWithHost);
            if (sameControllerAsHost) {
                choices.chop(sharesControllerWithHost.size());
            }
            // ATTACH-CHOICES: `<sel>.sharesCardTypeWith AttachedBy Targeted.<Type>` alternatives (Enchantment
            // Alteration): the Attach handler judges the host-type reference; each selector part is checked here.
            // ATTACH-CHOICES: `<sel>.sharesControllerWith Targeted` moves everything `Object$ Valid ... Targeted`
            // names off the target onto a permanent with the target's controller (Glamer Spinners).
            static const QString sharesControllerWithTarget = QStringLiteral(".sharesControllerWith Targeted");
            if (choices.endsWith(sharesControllerWithTarget)) {
                choices.chop(sharesControllerWithTarget.size());
                if (!ability.has(QStringLiteral("ValidTgts")) || ability.has(QStringLiteral("Defined")) ||
                    ability.param(QStringLiteral("Object")).trimmed() !=
                        QLatin1String("Valid Aura.AttachedTo Targeted")) {
                    reasons.append(QStringLiteral("attach:choices"));
                }
            }
            const QList<SharesTypeWithHostChoice> sameTypeAsHost = parseSharesTypeWithHostChoices(choices);
            if (!sameTypeAsHost.isEmpty()) {
                for (const SharesTypeWithHostChoice &alt : sameTypeAsHost) {
                    if (!rules::ValidSelector::parse(alt.selector).unsupported.isEmpty()) {
                        reasons.append(QStringLiteral("attach:choices"));
                    }
                }
                if (ability.has(QStringLiteral("Defined")) || ability.has(QStringLiteral("Optional"))) {
                    reasons.append(QStringLiteral("attach:choices"));
                }
            } else if (!rules::ValidSelector::parse(choices).unsupported.isEmpty()) {
                reasons.append(QStringLiteral("attach:choices"));
            }
            if (TargetSpec::parse(choices).players != TargetSpec::None) {
                reasons.append(QStringLiteral("attach:player"));
            }
            if (ability.has(QStringLiteral("Object")) && ability.has(QStringLiteral("Defined"))) {
                reasons.append(QStringLiteral("attach:choices-defined"));
            }
        }
        // ATTACH-PLAYER: `PlayerChoices$` picks the host player instead of `Choices$` picking a card.
        if (ability.has(QStringLiteral("PlayerChoices"))) {
            if (ability.has(QStringLiteral("Choices"))) {
                reasons.append(QStringLiteral("attach:choices"));
            }
            if (PlayerSpec::parse(ability.param(QStringLiteral("PlayerChoices"))).kind ==
                PlayerSpec::Kind::Unsupported) {
                reasons.append(QStringLiteral("attach:player-choices"));
            }
        }
    }
    const QString valid = ability.param(QStringLiteral("ValidTgts")).trimmed();
    const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
    // ATTACH-PARAMS: one target at most, and zero only when TargetMin$ says so.
    const QString targetMin = ability.param(QStringLiteral("TargetMin")).trimmed();
    const QString targetMax = ability.param(QStringLiteral("TargetMax")).trimmed();
    if ((ability.has(QStringLiteral("TargetMin")) && targetMin != QLatin1String("0") &&
         targetMin != QLatin1String("1")) ||
        (ability.has(QStringLiteral("TargetMax")) && targetMax != QLatin1String("1")) ||
        ((ability.has(QStringLiteral("TargetMin")) || ability.has(QStringLiteral("TargetMax"))) && valid.isEmpty())) {
        reasons.append(QStringLiteral("attach:targets"));
    }
    // `Object$ Targeted`: the target is what is attached and `Defined$` names the host.
    const QString objectForm = ability.param(QStringLiteral("Object")).trimmed();
    const bool targetIsObject = !valid.isEmpty() && (objectForm == QLatin1String("Targeted") ||
                                                     objectForm == QLatin1String("ThisTargetedCard"));
    // ATTACH-PLAYER: a player target is the host (a Curse) when `Defined$` reads it as one; otherwise a player target
    // is not something Attach can put a card onto.
    if (!valid.isEmpty() && TargetSpec::parse(valid).players != TargetSpec::None &&
        defined != QLatin1String("Targeted") && !isPlayerHostForm(defined)) {
        reasons.append(QStringLiteral("attach:player"));
    }
    if (ability.has(QStringLiteral("Defined")) && isPlayerHostForm(defined)) {
        // ATTACH-PLAYER: the host is a player, so a card target can only be the object.
        if (!valid.isEmpty() && !targetIsObject) {
            reasons.append(QStringLiteral("defined:Attach.with-ValidTgts"));
        }
    } else if (ability.has(QStringLiteral("Defined"))) {
        const DefinedSpec host = DefinedSpec::parse(defined);
        // A `Valid <selector>` host is read like any other card set: the one card it names is attached to, and the
        // handler refuses when it names more than one.
        reasons.append(host.reasons(QStringLiteral("Attach"), true));
        // ATTACH-SELF (#2285): the host is Self and `Object$` is absent (the handler defaults it to Self) or also
        // Self: the step would attach the permanent to itself, which the handler can only refuse. A `Choices$` host
        // is the chosen card (Defined$ Self is then the object), so it is not this shape.
        if (host.kind == DefinedSpec::Self && !choosing &&
            (!ability.has(QStringLiteral("Object")) || DefinedSpec::parse(objectForm).kind == DefinedSpec::Self)) {
            reasons.append(QStringLiteral("defined:Attach.") + defined);
        }
        if (host.kind == DefinedSpec::Combined) {
            reasons.append(QStringLiteral("defined:Attach.") + defined); // one host only
        }
        if (targetIsObject) {
            if (host.kind == DefinedSpec::Targeted) {
                reasons.append(QStringLiteral("defined:Attach.with-ValidTgts")); // the target can't be both
            }
        } else if (!valid.isEmpty() && host.kind != DefinedSpec::Targeted) {
            reasons.append(QStringLiteral("defined:Attach.with-ValidTgts"));
        }
    } else if (valid.isEmpty() && !choosing) {
        // ATTACH-UNTARGETED: with no host named, the step attaches `Object$` to the source permanent (Forge's default
        // host). Only a named, untargeted object is read; a bare step or `Object$ Targeted` has nothing to attach.
        if (!objectIsUntargeted(ability)) {
            reasons.append(QStringLiteral("targets:none"));
        }
    }
    if (targetIsObject && !ability.has(QStringLiteral("Defined")) && !choosing) {
        reasons.append(QStringLiteral("defined:Attach.with-ValidTgts")); // no host named
    }
    if (ability.has(QStringLiteral("Object")) && !targetIsObject) {
        const DefinedSpec object = DefinedSpec::parse(ability.param(QStringLiteral("Object")));
        reasons.append(object.reasons(QStringLiteral("Attach"), true));
    }
    reasons.removeDuplicates();
    return reasons;
}

QStringList checkAttach(const ScriptAbility &ability, bool playerChosen)
{
    // ATTACH-UNTARGETED: an activated `AB$ Attach` with only `Defined$` (no ValidTgts) attaches the source to that
    // card.
    const bool untargetedAbility = ability.kind == QLatin1String("AB") && !ability.has(QStringLiteral("ValidTgts")) &&
                                   ability.has(QStringLiteral("Defined"));
    if (ability.kind == QLatin1String("DB") || ability.has(QStringLiteral("Choices")) || untargetedAbility) {
        return checkAttachStep(ability, playerChosen);
    }
    // ATTACH-PARAMS: `TargetMin$ 0` / `TargetMax$ 1` is "up to one target", which the handler reads.
    static const QSet<QString> allowed = {"ValidTgts", "SorcerySpeed", "ActivationLimit",
                                          "TargetMin", "TargetMax",    "TgtZone"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    if (ability.kind != QLatin1String("SP") && ability.kind != QLatin1String("AB")) {
        reasons.append(QStringLiteral("attach:not-a-spell"));
        return reasons;
    }
    AttachSpec::Ability parsed;
    if (!AttachSpec::parseAbility(nullptr, ability, parsed)) {
        reasons.append(QStringLiteral("attach:unparsed"));
        return reasons;
    }
    const QString valid = ability.param(QStringLiteral("ValidTgts")).trimmed();
    if (valid.isEmpty()) {
        reasons.append(QStringLiteral("targets:none"));
        return reasons;
    }
    if (TargetSpec::parse(valid).players != TargetSpec::None && !parsed.isSimple()) {
        // CURSE-ATTACH: a plain single-target Attach with a player ValidTgts (a Curse's synthetic `K:Enchant:Player`/
        // `Enchant:Opponent` ability, built by effecthandlers::auraSpellLink) attaches to the player directly
        // (game/effects/attach_handler.cpp AttachToPlayerEffect). Anything shaped differently stays manual.
        reasons.append(QStringLiteral("attach:player"));
    }
    if (parsed.isCurse && TargetSpec::parse(valid).players != TargetSpec::None) {
        // A curse that targets a player without naming its host: which player (and whether the Aura
        // enchants one) is not known here. IsCurse$ alone is only an AI hint, so a card host clears it.
        reasons.append(QStringLiteral("attach:curse"));
    }
    // GRAVE-HOST: the Aura's synthetic `TgtZone$ Graveyard` link (effecthandlers::auraSpellLink) attaches to a card in
    // a graveyard (AttachToGraveCardEffect); any other zone, or a TgtZone without that selector, stays manual.
    const bool graveHost = ability.param(QStringLiteral("TgtZone")).trimmed() == QLatin1String("Graveyard") &&
                           valid.contains(QLatin1String("inZoneGraveyard")) &&
                           valid.count(QLatin1String("inZone")) == 1;
    if (valid.contains(QLatin1String("inZone")) && !graveHost) {
        reasons.append(QStringLiteral("attach:zone")); // enchant a card in a graveyard or another zone
    } else if (ability.has(QStringLiteral("TgtZone")) && !graveHost) {
        reasons.append(QStringLiteral("attach:zone"));
    }
    if (reasons.isEmpty() && !parsed.isSimple()) {
        reasons.append(QStringLiteral("attach:shape"));
    }
    return reasons;
}

/// KW-RECONFIGURE / UNATTACH-DEFINED: `AB$ Unattach | Defined$ Self` detaches the source permanent; a `DB$` step
/// also detaches the card `Defined$` names (an Aura's host, a card an earlier link chose). Only the forms the
/// handler resolves are read: Enchanted and ChosenCard. A `Valid` selector is left manual (it also reads the
/// link's target, which the handler does not supply here), and an activated ability only detaches itself.
QStringList checkUnattach(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"SorcerySpeed", "ActivationLimit", "ValidTgts"};
    ScriptAbility rest = ability; // Defined$ is read here
    rest.params.removeIf([](const QPair<QString, QString> &p) { return p.first == QLatin1String("Defined"); });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen);
    const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
    if (ability.kind == QLatin1String("AB")) {
        if (defined != QLatin1String("Self")) {
            reasons.append(QStringLiteral("unattach:defined"));
        }
        return reasons;
    }
    if (ability.kind != QLatin1String("DB") && ability.kind != QLatin1String("SP")) {
        reasons.append(QStringLiteral("unattach:not-an-ability"));
        return reasons;
    }
    // UNATTACH-DEFINED: every card form the shared resolver reads is detached by the handler (an Aura's host, a
    // card an earlier link chose or remembered, a delayed trigger's last known information, a Valid selector over
    // this link's target). A player form or a form no resolver reads stays manual.
    const DefinedSpec spec = DefinedSpec::parse(defined);
    if (!spec.reasons(QStringLiteral("Unattach"), true).isEmpty()) {
        reasons.append(QStringLiteral("unattach:defined"));
    }
    return reasons;
}

} // namespace

void registerAttachChecks(EffectRegistry &registry)
{
    EffectCheck unattach;
    unattach.check = listCheck(checkUnattach);
    unattach.changesBoard = true;
    registry.add(QStringLiteral("Unattach"), unattach);

    EffectCheck check;
    check.check = listCheck(checkAttach);
    check.changesBoard = true;
    registry.add(QStringLiteral("Attach"), check);
}

} // namespace rules
