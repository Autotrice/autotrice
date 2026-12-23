// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#ifndef PAUSED_PICK_H
#define PAUSED_PICK_H

#include "card_script.h"
#include "count_expr.h"
#include "link_condition.h"
#include "player_spec.h"
#include "target_spec.h"

#include <QMap>
#include <QSet>
#include <QString>

namespace rules
{

/// F1-6 / F1-7: links that may appear around a Level 3 pause: each runs straight through without branching, voting,
/// dice, repeat or splicing. The parser and the resolver both read this list.
inline bool plainBeforePause(const QString &api)
{
    static const QSet<QString> apis = {
        "ChangeZone",
        "ChangeZoneAll",
        "Destroy",
        "DestroyAll",
        "Token",
        "DealDamage",
        "DamageAll",
        "Draw",
        "GainLife",
        "Tap",
        "LoseLife",
        "Untap",
        "Pump",
        "PumpAll",
        "Cleanup",
        "PutCounter",
        "PutCounterAll",
        "RemoveCounter",
        "Mill",
        "Discard",
        "Sacrifice",
        "Scry",
        "Surveil",
        "DamageResolve",
        "Nothing",
        "TargetOnly",
        "BecomeMonarch",
        "TakeInitiative",
        "MakeCard",
        "Seek",
        "CopySpellAbility",
        "CopyPermanent",
        "ChooseCard",
        "ImmediateTrigger",
        // T8-512: a DigUntil after a shuffle reveals from the library the pause was made for.
        "DigUntil",
        // A Play that copies and casts a card makes a token the later links read (RememberPlayed): the resolver
        // pauses before them once it exists, like a Token link's.
        "Play",
    };
    return apis.contains(api);
}

/// F1-6 / F1-7: a chosen Discard or Sacrifice pick that may pause after an earlier link ran (CR 608.2c): optional /
/// any-number / remembered-discard / self-sacrifice / other non-TgtChoose discards stay manual behind earlier
/// hand/board changes; single- and multi-player Mode$ TgtChoose, RevealYouChoose, RevealTgtChoose or Random Discard
/// and non-Self Sacrifice (with literal integer or supported CountExpr amounts, including SubAbility$,
/// LinkGate/ConditionCheckSVar and an UnlessCost$) pause cleanly.
inline bool pausedPick(const ScriptAbility &ability, const QMap<QString, QString> *svars = nullptr)
{
    const ScriptAbility clean = LinkGate::without(ability);
    const bool discard = clean.api == QLatin1String("Discard");
    if (!discard && clean.api != QLatin1String("Sacrifice")) {
        return false;
    }
    const QString validKey = discard ? QStringLiteral("DiscardValid") : QStringLiteral("SacValid");
    const QString amountKey = discard ? QStringLiteral("NumCards") : QStringLiteral("Amount");
    // TgtPrompt$ and SacMessage$ only word the question the client shows; ConditionDescription$ words the gate, which
    // LinkGate$ reads itself; an UnlessCost$ is asked when the step runs, in the resumed segment too.
    static const QSet<QString> ignored = {"StackDescription",
                                          "SpellDescription",
                                          "AILogic",
                                          "SubAbility",
                                          "ConditionCheckSVar",
                                          "ConditionSVarCompare",
                                          "TgtPrompt",
                                          "SacMessage",
                                          "OrOtherConditionSVarCompare",
                                          "ConditionDescription",
                                          "UnlessCost",
                                          "UnlessPayer",
                                          "UnlessSwitched"};
    for (const auto &pair : clean.params) {
        const QString value = pair.second.trimmed();
        if (ignored.contains(pair.first)) {
            continue;
        }
        if (pair.first == validKey) {
            if (value.isEmpty() ||
                (!discard && (value == QLatin1String("Self") || value == QLatin1String("Card.Self")))) {
                return false;
            }
            continue;
        }
        if (pair.first == amountKey) {
            bool literal = false;
            const int n = value.toInt(&literal);
            if (literal) {
                if (n < 1) {
                    return false;
                }
                continue;
            }
            if (!svars || !CountExpr::parseAmount(value, *svars).isSupported()) {
                return false;
            }
            continue;
        }
        if (pair.first == QLatin1String("Defined")) {
            if (PlayerSpec::parse(value).kind == PlayerSpec::Kind::Unsupported) {
                return false;
            }
            continue;
        }
        if (pair.first == QLatin1String("ValidTgts")) {
            const TargetSpec ts = TargetSpec::parse(value);
            if (ts.players == TargetSpec::None || ts.hasCards || !ts.isSupported()) {
                return false;
            }
            continue;
        }
        if (pair.first == QLatin1String("TargetMin") || pair.first == QLatin1String("TargetMax")) {
            bool ok = false;
            if (value.toInt(&ok) < (pair.first == QLatin1String("TargetMax") ? 1 : 0) || !ok) {
                return false;
            }
            continue;
        }
        // P1b: the caster picks from the player's revealed hand (the resolver asks the caster, with the hand shown).
        // RevealTgtChoose asks the link's target instead, still one prompt. A random discard asks nobody: the resolver
        // takes it when the step runs, against the live hand.
        if (discard && pair.first == QLatin1String("Mode") &&
            (value == QLatin1String("TgtChoose") || value == QLatin1String("RevealYouChoose") ||
             value == QLatin1String("RevealTgtChoose") || value == QLatin1String("Random"))) {
            continue;
        }
        return false;
    }
    return discard ? (clean.has(QStringLiteral("Defined")) || clean.has(QStringLiteral("ValidTgts"))) &&
                         clean.has(QStringLiteral("Mode"))
                   // P6b: a Sacrifice with no SacValid$ takes the source (Forge's default Self), so it asks nobody
                   // either; the arm reads the same default.
                   : (clean.has(validKey) || !clean.has(QStringLiteral("SacValid")));
}

} // namespace rules

#endif
