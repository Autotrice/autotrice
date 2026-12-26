// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "../attack_restrict.h"
#include "../block_restrict.h"
#include "../cast_restriction.h"
#include "../choose_spec.h"
#include "../combat_restriction.h"
#include "../pt_static.h"
#include "static_checks.h"

namespace rules
{
namespace statics
{

/// TAP-POWER-VALUE: `Mode$ TapPowerValue | ValidSA$ Activated.Crew+Vehicle[,Activated.Saddle+Mount] | ValidCard$
/// Card.Self | Value$ <integer>|Toughness`. A creature pays Crew and/or Saddle as though its power were Value greater,
/// or as though its toughness were its power. The one reader both the support check (here) and the server's crew
/// payment use (server_abilities.cpp declares it); @p kinds gets bit 1 for Crew, bit 2 for Saddle, bit 4 for Station
/// and bit 8 for Station when the stationed permanent is a Spacecraft (`Activated.Station+Spacecraft`; the caller
/// knows that type). Returns false, with @p reasons filled, for any form that is not read (`Value$ X`, another
/// ValidCard, ...).
bool readTapPowerValue(const ScriptAbility &ability,
                       int &kinds,
                       bool &toughness,
                       int &bonus,
                       QStringList &reasons,
                       const QMap<QString, QString> *svars,
                       QString *validCard,
                       int *powerMultiple)
{
    kinds = 0;
    toughness = false;
    bonus = 0;
    if (validCard) {
        validCard->clear();
    }
    if (powerMultiple) {
        *powerMultiple = 0;
    }
    const size_t before = size_t(reasons.size());
    for (const auto &[key, value] : ability.params) {
        if (key == QLatin1String("Mode") || key == QLatin1String("Secondary") || isIgnoredParam(key) ||
            key == QLatin1String("ValidSA") || key == QLatin1String("ValidCard") || key == QLatin1String("Value")) {
            continue;
        }
        if (key == QLatin1String("EffectZone")) {
            if (value.trimmed() != QLatin1String("Battlefield")) {
                reasons.append(QStringLiteral("static:TapPowerValue:zone:") + value.trimmed());
            }
        } else {
            reasons.append(QStringLiteral("static:TapPowerValue:param:") + key);
        }
    }
    for (const QString &part : ability.param(QStringLiteral("ValidSA")).split(QLatin1Char(','))) {
        const QString sa = part.trimmed();
        if (sa == QLatin1String("Activated.Crew+Vehicle")) {
            kinds |= 1;
        } else if (sa == QLatin1String("Activated.Saddle+Mount")) {
            kinds |= 2;
        } else if (sa == QLatin1String("Activated.Station")) {
            kinds |= 4;
        } else if (sa == QLatin1String("Activated.Station+Spacecraft")) {
            kinds |= 8;
        } else {
            reasons.append(QStringLiteral("static:TapPowerValue:ValidSA$ ") + sa);
        }
    }
    if (kinds == 0 && size_t(reasons.size()) == before) {
        reasons.append(QStringLiteral("static:TapPowerValue:ValidSA"));
    }
    // Which creatures the static speaks for: itself, or the creatures its controller controls (every one, or those
    // whose toughness is above their power). The server judges the selector per paying creature.
    const QString validWord = ability.param(QStringLiteral("ValidCard")).trimmed();
    if (validWord == QLatin1String("Card.Self") || validWord == QLatin1String("Creature.YouCtrl") ||
        validWord == QLatin1String("Creature.powerLTtoughness+YouCtrl")) {
        if (validCard) {
            *validCard = validWord;
        }
    } else {
        reasons.append(QStringLiteral("static:TapPowerValue:ValidCard$ ") + ability.param(QStringLiteral("ValidCard")));
    }
    const QString value = ability.param(QStringLiteral("Value")).trimmed();
    bool numeric = false;
    const int amount = value.toInt(&numeric);
    if (value == QLatin1String("Toughness")) {
        toughness = true;
    } else if (numeric && amount >= 0 && amount <= 1000) {
        bonus = amount;
    } else if (svars && powerMultiple && svars->contains(value) &&
               svars->value(value).trimmed() == QLatin1String("Count$CardPower/Twice")) {
        *powerMultiple = 2; // "as though its power were tripled": twice its power more
    } else {
        reasons.append(QStringLiteral("static:TapPowerValue:Value$ ") + value);
    }
    return size_t(reasons.size()) == before;
}

/// ACTIVATIONS: `Mode$ Activations | ValidSA$ Activated.Boast|Exhaust|PowerUp | MinLimit$ N [| ValidCard$ <sel>]
/// [| ValidPlayer$ You] [| PlayerTurn$ You] [| CheckSVar$ X | SVarCompare$ LT1]`. How often each boast / exhaust /
/// power-up ability may be activated: N a turn (boast) or in all (exhaust, power-up), or, with MinLimit -1, again as
/// though never activated (Elvish Refueler: while no exhaust ability was activated this turn, `noneYet`). The one
/// reader the support check (here) and the server's activation limit use. @p kind gets 1 Boast, 2 Exhaust, 3 PowerUp.
bool readActivations(const ScriptAbility &ability,
                     int &kind,
                     int &minLimit,
                     QString &validCard,
                     bool &yourTurn,
                     bool &noneYet,
                     QStringList &reasons,
                     const QMap<QString, QString> *svars)
{
    kind = 0;
    minLimit = 0;
    validCard.clear();
    yourTurn = false;
    noneYet = false;
    const size_t before = size_t(reasons.size());
    const auto bad = [&reasons](const QString &what) { reasons.append(QStringLiteral("static:Activations:") + what); };
    for (const auto &[key, value] : ability.params) {
        if (key == QLatin1String("Mode") || key == QLatin1String("Secondary") || isIgnoredParam(key) ||
            key == QLatin1String("ValidSA") || key == QLatin1String("ValidCard") || key == QLatin1String("MinLimit") ||
            key == QLatin1String("CheckSVar") || key == QLatin1String("SVarCompare")) {
            continue;
        }
        if (key == QLatin1String("ValidPlayer") || key == QLatin1String("PlayerTurn")) {
            if (value.trimmed() != QLatin1String("You")) {
                bad(key + QStringLiteral("$ ") + value.trimmed());
            }
            yourTurn = yourTurn || key == QLatin1String("PlayerTurn");
        } else if (key == QLatin1String("EffectZone")) {
            if (value.trimmed() != QLatin1String("Battlefield")) {
                bad(QStringLiteral("zone:") + value.trimmed());
            }
        } else {
            bad(QStringLiteral("param:") + key);
        }
    }
    const QString sa = ability.param(QStringLiteral("ValidSA")).trimmed();
    if (sa == QLatin1String("Activated.Boast")) {
        kind = 1;
    } else if (sa == QLatin1String("Activated.Exhaust")) {
        kind = 2;
    } else if (sa == QLatin1String("Activated.PowerUp")) {
        kind = 3;
    } else {
        bad(QStringLiteral("ValidSA$ ") + sa);
    }
    bool ok = false;
    minLimit = ability.param(QStringLiteral("MinLimit")).trimmed().toInt(&ok);
    if (!ok || minLimit == 0 || minLimit < -1 || minLimit > 100) {
        bad(QStringLiteral("MinLimit$ ") + ability.param(QStringLiteral("MinLimit")));
    }
    validCard = ability.param(QStringLiteral("ValidCard")).trimmed();
    if (ability.has(QStringLiteral("CheckSVar")) || ability.has(QStringLiteral("SVarCompare"))) {
        const QString name = ability.param(QStringLiteral("CheckSVar")).trimmed();
        if (kind == 2 && ability.param(QStringLiteral("SVarCompare")).trimmed() == QLatin1String("LT1") && svars &&
            svars->value(name).trimmed() == QLatin1String("Count$ThisTurnActivated_Activated.Exhaust+YouCtrl")) {
            noneYet = true;
        } else {
            bad(QStringLiteral("CheckSVar$ ") + name);
        }
    }
    return size_t(reasons.size()) == before;
}

/// Whether a trigger of @p face ends in a lone `DB$ ChooseDirection` (Mystic Barrier's "when it enters or at the
/// beginning of your upkeep, choose left or right"): the permanent keeps the latest choice for its own statics.
/// The trigger Mode is not checked: any trigger that ends in the lone choice qualifies, and checkSupport judges
/// whether that trigger is one the server can run.
static bool chosenByTrigger(const CardFace &face)
{
    for (const ScriptAbility &trigger : face.triggers) {
        const ScriptAbility execute = ScriptAbility::parse(face.svars.value(trigger.param(QStringLiteral("Execute"))));
        if (execute.isValid() && execute.kind == QLatin1String("DB") &&
            execute.api == QLatin1String("ChooseDirection") &&
            execute.param(QStringLiteral("SubAbility")).trimmed().isEmpty()) {
            return true;
        }
    }
    return false;
}

/// CombatRestriction (CR-S2, COMBAT-RESTRICT-2).
bool checkCombatRestriction(const CardFace &face, const ScriptAbility &ability, QStringList &reasons)
{
    if (ability.api == QLatin1String("AttackRestrict")) {
        // ATTACK-RESTRICT: "no more than N creatures can attack [you] each combat"; the server reports the excess.
        for (const QString &reason : AttackRestrict::parse(ability).reasons) {
            reasons.append(QStringLiteral("static:AttackRestrict:") + reason);
        }
        return true;
    }
    if (ability.api == QLatin1String("BlockRestrict")) {
        // "No more than N creatures can block each combat"; the server reports a combat with more blockers.
        for (const QString &reason : BlockRestrict::parse(ability).reasons) {
            reasons.append(QStringLiteral("static:BlockRestrict:") + reason);
        }
        return true;
    }
    if (ability.api == QLatin1String("Activations")) {
        int kind = 0;
        int minLimit = 0;
        bool yourTurn = false;
        bool noneYet = false;
        QString validCard;
        readActivations(ability, kind, minLimit, validCard, yourTurn, noneYet, reasons, &face.svars);
        return true;
    }
    if (ability.api == QLatin1String("TapPowerValue")) {
        int kinds = 0;
        int bonus = 0;
        bool toughness = false;
        int multiple = 0;
        QString validCard;
        readTapPowerValue(ability, kinds, toughness, bonus, reasons, &face.svars, &validCard, &multiple);
        return true;
    }
    if (ability.api == QLatin1String("IgnoreLandWalk")) {
        // IGNORE-LANDWALK: "creatures with <landwalk> can be blocked as though they didn't have it": the server stops
        // reporting that landwalk as an evasion (and as unblockable for must-block). `ValidKeyword$ Landwalk:X` names
        // one landwalk, `Landwalk` every landwalk, and no ValidKeyword at all every landwalk too (Staff of the Ages).
        // `ValidBlocker$` narrows which blocking creature benefits (Street Savvy); the server judges it per block.
        for (const auto &[key, value] : ability.params) {
            if (key == QLatin1String("Mode") || key == QLatin1String("Secondary") || isIgnoredParam(key)) {
                continue;
            }
            if (key == QLatin1String("ValidKeyword")) {
                const QString text = value.trimmed();
                if (text != QLatin1String("Landwalk") && !text.startsWith(QLatin1String("Landwalk:"))) {
                    reasons.append(QStringLiteral("static:IgnoreLandWalk:ValidKeyword$ ") + value);
                }
            } else if (key == QLatin1String("ValidBlocker")) {
                // Only a selector the server can judge keeps the reason it had before.
                if (!ValidSelector::parse(value.trimmed()).isSupported()) {
                    reasons.append(QStringLiteral("static:IgnoreLandWalk:param:ValidBlocker"));
                }
            } else if (key == QLatin1String("EffectZone")) {
                if (value.trimmed() != QLatin1String("Battlefield")) {
                    reasons.append(QStringLiteral("static:IgnoreLandWalk:zone:") + value.trimmed());
                }
            } else {
                reasons.append(QStringLiteral("static:IgnoreLandWalk:param:") + key);
            }
        }
        return true;
    }
    if (ability.api == QLatin1String("NoCleanupDamage")) {
        // NO-CLEANUP-DAMAGE: "damage isn't removed from <ValidCard> during cleanup steps" (Ancient Adamantoise,
        // Patient Zero, Uthgardt Fury). Marked damage lives on Server_Card and is only cleared when the card
        // changes zone (resetState), so nothing removes it during cleanup already: the mode holds as written.
        // Only the shapes the server can read are vouched for (a ValidCard$ selector and a battlefield or
        // command-zone source); anything else stays manual.
        for (const auto &[key, value] : ability.params) {
            if (key == QLatin1String("Mode") || key == QLatin1String("Secondary") || isIgnoredParam(key)) {
                continue;
            }
            if (key == QLatin1String("ValidCard")) {
                for (const QString &part : ValidSelector::parse(value.trimmed()).unsupported) {
                    reasons.append(QStringLiteral("static:NoCleanupDamage:selector:") + part);
                }
            } else if (key == QLatin1String("EffectZone")) {
                const QString zone = value.trimmed();
                if (zone != QLatin1String("Battlefield") && zone != QLatin1String("Command")) {
                    reasons.append(QStringLiteral("static:NoCleanupDamage:zone:") + zone);
                }
            } else {
                reasons.append(QStringLiteral("static:NoCleanupDamage:param:") + key);
            }
        }
        if (!ability.has(QStringLiteral("ValidCard"))) {
            reasons.append(QStringLiteral("static:NoCleanupDamage:ValidCard"));
        }
        return true;
    }
    if (ability.api == QLatin1String("AttackRequirement")) {
        // ATTACK-REQUIREMENT: "if a <ValidCard> creature attacks, each <ValidAttacker> creature attacks if able";
        // the server reports the missing attacker when attackers are declared.
        reasons.append(AttackRequirement::parse(ability).reasons);
        return true;
    }
    if (ability.api == QLatin1String("CanBlockIfShadow")) {
        // CAN-BLOCK-SHADOW: "this creature can block creatures with shadow as though they didn't have shadow"
        // (Aetherflame Wall, Heartwood Dryad, Wall of Diffusion, Aether Web). The server reads the mode when it
        // judges shadow evasion (server_combat_restrictions.cpp); ValidAttacker$ and ValidBlocker$ name which
        // pairs it covers, so only selectors it can judge are read.
        for (const auto &[key, value] : ability.params) {
            if (key == QLatin1String("Mode") || key == QLatin1String("Secondary") || isIgnoredParam(key) ||
                key == QLatin1String("ValidAttacker") || key == QLatin1String("ValidBlocker")) {
                continue;
            }
            if (key == QLatin1String("EffectZone")) {
                const QString zone = value.trimmed();
                if (zone != QLatin1String("Battlefield") && zone != QLatin1String("Command")) {
                    reasons.append(QStringLiteral("static:CanBlockIfShadow:zone:") + zone);
                }
            } else {
                reasons.append(QStringLiteral("static:CanBlockIfShadow:param:") + key);
            }
        }
        for (const QString &key : {QStringLiteral("ValidAttacker"), QStringLiteral("ValidBlocker")}) {
            if (!ability.has(key)) {
                reasons.append(QStringLiteral("static:CanBlockIfShadow:param:") + key);
                continue;
            }
            const ValidSelector selector = ValidSelector::parse(ability.param(key).trimmed());
            for (const QString &part : selector.unsupported) {
                reasons.append(QStringLiteral("static:CanBlockIfShadow:selector:") + part);
            }
        }
        return true;
    }
    // A combat restriction the server reports as advisory issues (CR-S2): supported ones don't veto the card.
    // Conditional and unknown Target$ ones are unsupported and fall through to the veto below.
    const CombatRestriction combat = CombatRestriction::parse(ability, face.svars);
    if (combat.isSupported() && combat.defenderNotNearestChosen && !EtbChooseSpec::parse(face).directionChoice &&
        !chosenByTrigger(face)) {
        // The direction is only kept by a permanent that chose it as it entered (`ETBReplacement ChooseDirection`), or
        // by a trigger of its own that ends in a lone `DB$ ChooseDirection` (Mystic Barrier).
        reasons.append(QStringLiteral("static:CantAttack.chosenDirection"));
        return true;
    }
    if (combat.isSupported() && combat.condition.unmeasurable(face.svars).isEmpty() &&
        combat.unreadableX(face.svars).isEmpty()) {
        // COMBAT-RESTRICT-2: the combat part is applied; the other modes of a combined Mode$ stay manual.
        // CAST-RESTRICT: a CantBeActivated part the server enforces is no longer manual.
        const bool activationRead = CastRestrictionStatic::parse(ability).isSupported();
        // HIDDEN-KW-PT: `AddPower$` / `AddToughness$` beside a hidden keyword is read by PtStatic; the line stands
        // only when that reader takes it as additive P/T.
        if (ability.has(QStringLiteral("AddPower")) || ability.has(QStringLiteral("AddToughness"))) {
            const PtStatic pt = PtStatic::parse(ability, face.svars);
            if (pt.kind != PtStatic::Additive || pt.defining || !pt.reasons.isEmpty()) {
                reasons.append(pt.reasons);
                reasons.append(QStringLiteral("static-param:Continuous.AddPower"));
                return true;
            }
        }
        for (const QString &mode : combat.manualModes) {
            if (activationRead && mode == QLatin1String("CantBeActivated")) {
                continue;
            }
            reasons.append(QStringLiteral("static:mode.") + mode);
        }
        return true;
    }
    // A combat restriction whose gate or selector the combat check cannot judge: name why, so the blocker is the
    // specific piece rather than the bare mode. Anything that names no reason stays with the caller's veto.
    if (combat.kind != CombatRestriction::None) {
        const size_t before = size_t(reasons.size());
        const QString prefix = QStringLiteral("static:") + ability.api + QLatin1Char(':');
        for (const QString &reason : combat.reasons) {
            reasons.append(prefix + reason);
        }
        for (const QString &reason : combat.condition.unmeasurable(face.svars)) {
            reasons.append(prefix + reason);
        }
        for (const QString &reason : combat.unreadableX(face.svars)) {
            reasons.append(prefix + reason);
        }
        return size_t(reasons.size()) != before;
    }
    return false;
}

} // namespace statics
} // namespace rules
