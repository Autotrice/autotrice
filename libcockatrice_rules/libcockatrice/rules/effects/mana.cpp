// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
// Mana (SP$ Mana / DB$ Mana): the support side. The resolve side is game/effects/mana_handler.cpp in the network
// library. The spell's or trigger's controller adds fixed mana to their pool, or mana of one chosen colour
// (`Produced$ Any`, picked through a prompt, amount computed as for any other effect). `RestrictValid$` mana is added
// like any other, as for mana abilities: the pool does not track what it may be spent on, and the resolve says so.
// `PersistentMana$ True` ("until end of turn, you don't lose this mana as steps and phases end") and
// `CombatMana$ True` ("until end of combat, you don't lose this mana as steps and phases end") are the server's: it
// keeps that mana across step/phase transitions (the end-of-turn or end-of-combat bound) instead of emptying it.
// `Defined$` names who gets the mana (You when absent): any player form checkLinkParams() supports (`Opponent`,
// `Player`, `EnchantedController`, ...). The trigger-scoped forms (`Triggered*`) are refused here: the Mana check
// carries no trigger scope. checkAbilityLink lifts `TriggeredPlayer` alone, only where the trigger scope has
// hasTriggeredPlayer. `Produced$ Chosen` (MANA-CHOSEN): one colour, the one the source permanent has chosen by the time
// the link runs (a ChooseColor link before it in the chain stores it); read as the mana is added, so a colour chosen
// earlier in the same chain counts. Nothing chosen adds nothing, with a notice. Other forms and conditions stay manual.

#include "../count_expr.h"
#include "../effect_registry.h"
#include "../target_spec.h"
#include "../valid_selector.h"

namespace rules
{

namespace
{

QStringList checkMana(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Produced",     "RestrictValid",     "PersistentMana",   "CombatMana",
                                          "Defined",      "ValidTgts",         "TargetMin",        "TargetMax",
                                          "AddsKeywords", "AddsKeywordsValid", "AddsKeywordsUntil"};
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("Amount"); });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen);
    if (!ability.has(QStringLiteral("AddsKeywords")) &&
        (ability.has(QStringLiteral("AddsKeywordsValid")) || ability.has(QStringLiteral("AddsKeywordsUntil")))) {
        reasons.append(QStringLiteral("param:Mana.AddsKeywords"));
    }
    if (ability.has(QStringLiteral("AddsKeywords"))) {
        // MANA-ADDKEYWORDS: the keyword rider travels with the mana (ProvenanceLot) and is granted to matching spells
        // paid with it (mana_handler.cpp records it for stack-resolved Mana links, matching mana_ability.cpp).
        const QString until = ability.param(QStringLiteral("AddsKeywordsUntil")).trimmed();
        if (!until.isEmpty() && until != QLatin1String("UntilEOT")) {
            reasons.append(QStringLiteral("param:Mana.AddsKeywordsUntil"));
        } else {
            bool anyKeyword = false;
            for (const QString &word :
                 ability.param(QStringLiteral("AddsKeywords")).split(QLatin1Char(','), Qt::SkipEmptyParts)) {
                if (!word.trimmed().isEmpty()) {
                    anyKeyword = true;
                    break;
                }
            }
            if (!anyKeyword) {
                reasons.append(QStringLiteral("param:Mana.AddsKeywords"));
            }
            const QString valid = ability.param(QStringLiteral("AddsKeywordsValid")).trimmed();
            if (!valid.isEmpty()) {
                // Judged against a spell on the stack, so the `Spell` base is read.
                const ValidSelector selector = ValidSelector::parse(valid, false, false, false, false, true);
                for (const QString &part : selector.unsupported) {
                    reasons.append(QStringLiteral("valid:") + part);
                }
            }
        }
    }
    if (ability.param(QStringLiteral("Defined")).trimmed().startsWith(QLatin1String("Triggered"))) {
        reasons.append(QStringLiteral("defined:Mana.%1").arg(ability.param(QStringLiteral("Defined")).trimmed()));
    }
    for (const char *key : {"PersistentMana", "CombatMana"}) {
        if (ability.has(QString::fromLatin1(key)) &&
            ability.param(QString::fromLatin1(key)).trimmed() != QLatin1String("True")) {
            reasons.append(QStringLiteral("param:Mana.%1").arg(QString::fromLatin1(key)));
        }
    }
    // W23-3 Mana.ValidTgts: "target player adds ...": the one target player gets the mana. Only a player target
    // (no card terms). Defined$ may only be `You` beside it: the target then only feeds the amount
    // (TargetedPlayer$CardsInHand) and the caster gets the mana; any other Defined$ names a second receiver.
    if (ability.has(QStringLiteral("ValidTgts"))) {
        const TargetSpec spec = TargetSpec::parse(ability.param(QStringLiteral("ValidTgts")));
        if (spec.players == TargetSpec::None || !spec.cardTerms.isEmpty() ||
            (ability.has(QStringLiteral("Defined")) &&
             ability.param(QStringLiteral("Defined")).trimmed() != QLatin1String("You") &&
             ability.param(QStringLiteral("Defined")).trimmed() != QLatin1String("Targeted"))) {
            reasons.append(QStringLiteral("valid:Mana.%1").arg(ability.param(QStringLiteral("ValidTgts"))));
        }
        for (const char *key : {"TargetMin", "TargetMax"}) {
            const QString n = ability.param(QString::fromLatin1(key)).trimmed();
            if (!n.isEmpty() && n != QLatin1String("1")) {
                reasons.append(QStringLiteral("targets:many"));
                break;
            }
        }
    }
    const QStringList tokens =
        ability.param(QStringLiteral("Produced")).trimmed().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    // `Produced$ Any`: the player picks one colour and all of the mana is that colour.
    // `Produced$ Combo Any` / `Combo B G`: the player splits the amount among those colours (W10-STAPLES-MANA-AMOUNT).
    const bool combo = tokens.size() >= 2 && tokens.first() == QLatin1String("Combo");
    bool fixed = !tokens.isEmpty();
    if (combo) {
        const QStringList colours = tokens.mid(1);
        if (colours != QStringList{QStringLiteral("Any")}) {
            for (const QString &t : colours) {
                fixed = fixed && t.size() == 1 && QStringLiteral("WUBRGC").contains(t);
            }
        }
    } else if (tokens != QStringList{QStringLiteral("Any")} && tokens != QStringList{QStringLiteral("Chosen")}) {
        for (const QString &t : tokens) {
            fixed = fixed && t.size() == 1 && QStringLiteral("WUBRGC").contains(t);
        }
    }
    if (!fixed) {
        reasons.append(QStringLiteral("mana-produced:%1").arg(ability.param(QStringLiteral("Produced")).trimmed()));
    }
    const bool several = tokens.size() > 1 && !combo; // `W U`: one of each, so the amount must be 1
    const QString amount = ability.param(QStringLiteral("Amount"), QStringLiteral("1")).trimmed();
    bool isInt = false;
    const int n = amount.toInt(&isInt);
    if (isInt) {
        if (n < 0 || (several && n != 1)) {
            reasons.append(QStringLiteral("mana-amount:%1").arg(amount));
        }
    } else if (several || !svars || !CountExpr::parseAmount(amount, *svars).isSupported()) {
        reasons.append(QStringLiteral("expr:Mana.Amount"));
    }
    return reasons;
}

/// t8-1060 `ManaReflected | Produced$ Combo | ReflectProperty$ Is | ColorOrType$ Color | Valid$ Defined.Imprinted`: the
/// mana is in any combination of the colours of the imprinted cards (CR 106.1b). Other reflected forms stay manual.
QStringList checkManaReflected(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Produced", "ReflectProperty", "ColorOrType",  "Valid",
                                          "Amount",   "Defined",         "RestrictValid"};
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("Amount"); });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen);
    if (ability.param(QStringLiteral("Produced")).trimmed() != QLatin1String("Combo") ||
        ability.param(QStringLiteral("ReflectProperty")).trimmed() != QLatin1String("Is") ||
        ability.param(QStringLiteral("ColorOrType")).trimmed() != QLatin1String("Color") ||
        ability.param(QStringLiteral("Valid")).trimmed() != QLatin1String("Defined.Imprinted") ||
        ability.param(QStringLiteral("Defined")).trimmed().startsWith(QLatin1String("Triggered"))) {
        reasons.append(QStringLiteral("api:ManaReflected"));
    }
    const QString amount = ability.param(QStringLiteral("Amount"), QStringLiteral("1")).trimmed();
    bool isInt = false;
    const int n = amount.toInt(&isInt);
    if (isInt ? n < 0 : (!svars || !CountExpr::parseAmount(amount, *svars).isSupported())) {
        reasons.append(QStringLiteral("expr:ManaReflected.Amount"));
    }
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

void registerManaChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkMana(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkMana;
    registry.add(QStringLiteral("Mana"), check);
    EffectCheck reflected;
    reflected.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkManaReflected(ability, playerChosen, nullptr);
    };
    reflected.checkWithSvars = checkManaReflected;
    registry.add(QStringLiteral("ManaReflected"), reflected);
}

} // namespace rules
