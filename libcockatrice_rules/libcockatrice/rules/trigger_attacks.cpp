// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "trigger_attacks.h"

#include "script_support.h"
#include "triggers/event_params.h"

#include <QRegularExpression>
#include <QSet>

namespace rules
{

namespace
{

/// The comparison of a count property (`controlsLand_GE8`): EQ/NE/GE/GT/LE/LT.
bool countHolds(const QString &op, int count, int n)
{
    return op == QLatin1String("EQ")   ? count == n
           : op == QLatin1String("NE") ? count != n
           : op == QLatin1String("GE") ? count >= n
           : op == QLatin1String("GT") ? count > n
           : op == QLatin1String("LE") ? count <= n
                                      : count < n;
}

} // namespace

bool AttackTargets::accepts(const Facts &facts) const
{
    if (any) {
        return true;
    }
    for (const Alternative &alt : alternatives) {
        if (alt.kind != facts.kind) {
            continue;
        }
        if ((alt.who == Alternative::Who::You && !facts.controlledByYou) ||
            (alt.who == Alternative::Who::Opponent && facts.controlledByYou) ||
            (alt.who == Alternative::Who::EnchantedBy && !facts.enchantedByYou)) {
            continue;
        }
        bool propsHold = true;
        for (const QString &prop : alt.props) {
            propsHold = propsHold && (prop == QLatin1String("isMonarch")            ? facts.isMonarch
                                      : prop == QLatin1String("withMostLife")       ? facts.hasMostLife
                                      : prop == QLatin1String("hasMoreLifeThanYou") ? facts.hasMoreLifeThanYou
                                      : prop == QLatin1String("EnchantedBy")        ? facts.enchantedByYou
                                      : prop == QLatin1String("IsPoisoned")         ? facts.isPoisoned
                                      : prop == QLatin1String("lifeGTX")
                                          ? facts.hasMoreLifeThanAnotherOpponent
                                      : prop == QLatin1String("hasInitiative") ? facts.hasInitiative
                                                                              : false);
        }
        if (propsHold && alt.hasLandCount) {
            // An unreadable board leaves the count unknown (-1): a restriction never matches then.
            propsHold = facts.landsControlled >= 0 &&
                        countHolds(alt.landCountOp, facts.landsControlled, alt.landCountN);
        }
        if (propsHold) {
            return true;
        }
    }
    return false;
}

namespace
{

/// `controls<Type>[_<op><n>]`: how many permanents of a type the player controls (`Player.controlsLand_GE8`).
/// Only lands are counted by the server; another type keeps the alternative's reason.
bool parseControlsCount(const QString &word, AttackTargets::Alternative &out)
{
    static const QString prefix = QStringLiteral("controls");
    if (!word.startsWith(prefix) || word.size() == prefix.size()) {
        return false;
    }
    QString rest = word.mid(prefix.size());
    QString op = QStringLiteral("GE");
    int n = 1;
    const int underscore = rest.lastIndexOf(QLatin1Char('_'));
    if (underscore > 0) {
        static const QRegularExpression cmp(QStringLiteral("^(GE|LE|EQ|LT|GT|NE)([0-9]+)$"));
        const QRegularExpressionMatch m = cmp.match(rest.mid(underscore + 1));
        if (!m.hasMatch()) {
            return false;
        }
        op = m.captured(1);
        n = m.captured(2).toInt();
        rest = rest.left(underscore);
    }
    if (rest != QLatin1String("Land")) {
        return false;
    }
    out.hasLandCount = true;
    out.landCountOp = op;
    out.landCountN = n;
    return true;
}

/// One alternative of `Attacked$`: `You`, `Opponent`, a kind word (`Player`, `Planeswalker`, `Battle`,
/// `Card.EffectSource`) with `.`/`+` properties. False when a property is not one the server can answer.
bool parseAlternative(const QString &term, AttackTargets::Alternative &out)
{
    using Kind = AttackTargets::Kind;
    using Who = AttackTargets::Alternative::Who;
    static const QSet<QString> knownProps = {"isMonarch",   "withMostLife", "hasMoreLifeThanYou",
                                             "EnchantedBy", "IsPoisoned",   "hasInitiative",
                                             "lifeGTX"};
    QStringList words = term.split(QLatin1Char('+'));
    const QString base = words.takeFirst().trimmed();
    for (const QString &raw : words) {
        const QString prop = raw.trimmed();
        if (knownProps.contains(prop)) {
            out.props.append(prop);
        } else if (!parseControlsCount(prop, out)) {
            return false; // a property the server can't answer: stay manual
        }
    }
    // A word after the base's dot is the same property list: `Player.controlsLand_GE8`, `Opponent.lifeGTX`.
    const auto readWord = [&](const QString &raw) {
        const QString word = raw.trimmed();
        if (word == QLatin1String("You")) {
            out.who = Who::You;
        } else if (word == QLatin1String("Opponent") || word == QLatin1String("Other")) {
            out.who = Who::Opponent;
        } else if (word != QLatin1String("Active")) {
            if (knownProps.contains(word)) {
                out.props.append(word);
            } else {
                return parseControlsCount(word, out);
            }
        }
        return true;
    };
    const int dot = base.indexOf(QLatin1Char('.'));
    const QString head = dot < 0 ? base : base.left(dot);
    QStringList rest;
    if (dot >= 0) {
        rest = base.mid(dot + 1).split(QLatin1Char('.'));
    }
    if (base == QLatin1String("You")) {
        out.kind = Kind::Player;
        out.who = Who::You;
        return true;
    }
    if (head == QLatin1String("Player") || head == QLatin1String("Opponent")) {
        out.kind = Kind::Player;
        out.who = head == QLatin1String("Opponent") ? Who::Opponent : Who::Any;
        for (const QString &word : rest) {
            if (!readWord(word)) {
                return false;
            }
        }
        return true;
    }
    if (head == QLatin1String("Planeswalker")) {
        out.kind = Kind::Planeswalker;
        for (const QString &word : rest) {
            if (word == QLatin1String("YouCtrl")) {
                out.who = Who::You;
            } else if (word == QLatin1String("OppCtrl")) {
                out.who = Who::Opponent;
            } else if (word == QLatin1String("EnchantedPlayerCtrl")) {
                out.who = Who::EnchantedBy;
            } else {
                return false;
            }
        }
        return true;
    }
    if (head == QLatin1String("Battle")) {
        out.kind = Kind::Battle;
        for (const QString &word : rest) {
            if (word == QLatin1String("ProtectedBy You")) {
                out.who = Who::You;
            } else {
                return false;
            }
        }
        return true;
    }
    if (head == QLatin1String("Card") && rest == QStringList{QStringLiteral("EffectSource")}) {
        out.kind = Kind::EffectSource;
        return true;
    }
    return false;
}

/// False when an alternative is not one of the shapes AttackTargets can answer.
bool parseTargets(const QString &text, AttackTargets &out)
{
    out = AttackTargets();
    if (text.trimmed().isEmpty()) {
        return true;
    }
    out.any = false;
    for (const QString &raw : text.split(QLatin1Char(','))) {
        AttackTargets::Alternative alt;
        if (!parseAlternative(raw.trimmed(), alt)) {
            return false;
        }
        out.alternatives.append(alt);
    }
    return true;
}

} // namespace

bool AttackTargets::parse(const QString &text, AttackTargets &out)
{
    return parseTargets(text, out);
}

bool AttacksSpec::amountHolds(int count) const
{
    return !hasAmount || (amountOp == QLatin1String("EQ")   ? count == amountN
                          : amountOp == QLatin1String("NE") ? count != amountN
                          : amountOp == QLatin1String("GE") ? count >= amountN
                          : amountOp == QLatin1String("GT") ? count > amountN
                          : amountOp == QLatin1String("LE") ? count <= amountN
                                                            : count < amountN);
}

AttacksSpec AttacksSpec::parse(const ScriptAbility &trigger)
{
    AttacksSpec spec;
    spec.declaredBatch =
        trigger.api == QLatin1String("AttackersDeclared") || trigger.api == QLatin1String("AttackersDeclaredOneTarget");
    const QString mode = trigger.api;
    const QString prefix = QStringLiteral("trigger-param:") + mode + QLatin1Char('.');
    const QString validKey = spec.declaredBatch ? QStringLiteral("ValidAttackers") : QStringLiteral("ValidCard");
    const QString targetKey = spec.declaredBatch ? QStringLiteral("AttackedTarget") : QStringLiteral("Attacked");

    static const QSet<QString> common = {"Execute", "OptionalDecider", "TriggerZones", "Alone"};
    // Mode$ Attacks only: what the declaration looked like (the batch modes have no single attacker to judge).
    static const QSet<QString> attackOnly = {"FirstAttack", "AttackDifferentPlayers", "DefendingPlayerPoisoned"};
    for (const auto &param : trigger.params) {
        const QString &key = param.first;
        if (isIgnoredParam(key) || key == QLatin1String("Secondary") || key == QLatin1String("Mode") ||
            common.contains(key) || key == validKey || key == targetKey || key == QLatin1String("FirstCombat") ||
            (!spec.declaredBatch && attackOnly.contains(key)) ||
            (spec.declaredBatch &&
             (key == QLatin1String("AttackingPlayer") || key == QLatin1String("ValidAttackersAmount")))) {
            continue;
        }
        spec.unsupported.append(prefix + key);
    }

    QString valid = trigger.param(validKey).trimmed();
    if (valid.isEmpty() && spec.declaredBatch) {
        valid = QStringLiteral("Card"); // no ValidAttackers: any declared attacker
    }
    if (!spec.declaredBatch) {
        valid = TriggerSelfState::strip(valid, spec.selfState);
    }
    // Only the whole selector's last property, and not with a count: the declared facts don't carry Aura controllers.
    static const QRegularExpression yourAura(QStringLiteral("^([^,]+)[.+]EnchantedBy Aura\\.YouCtrl$"));
    const QRegularExpressionMatch aura = yourAura.match(valid);
    if (spec.declaredBatch && aura.hasMatch() && !trigger.has(QStringLiteral("ValidAttackersAmount"))) {
        spec.enchantedByYourAura = true;
        valid = aura.captured(1);
    }
    spec.selfOnly = valid == QLatin1String("Card.Self");
    // COMBAT-REFS: declared attackers are on the battlefield, so their combat-reference forms are read like any
    // other attacker property. appendSelectorReasons adds nothing for a readable selector, except a combat form no
    // server fact fills yet (IsGoaded, enlisted, hadToAttackThisCombat), which keeps its reason (#2426).
    spec.attackers = ValidSelector::parse(valid, false, false, true);
    eventparams::appendSelectorReasons(spec.attackers, spec.unsupported);

    if (!parseTargets(trigger.param(targetKey), spec.attacked)) {
        spec.unsupported.append(prefix + targetKey);
    }
    if (spec.declaredBatch) {
        const QString who = trigger.param(QStringLiteral("AttackingPlayer")).trimmed();
        if (who.isEmpty() || who == QLatin1String("Player")) {
            spec.attackingPlayer = Who::Any;
        } else if (who == QLatin1String("You")) {
            spec.attackingPlayer = Who::You;
        } else if (who == QLatin1String("Opponent") || who == QLatin1String("Player.Opponent") ||
                   who == QLatin1String("Player.Other")) {
            spec.attackingPlayer = Who::Opponent;
        } else if (who == QLatin1String("Player.EnchantedBy")) {
            spec.attackingPlayer = Who::EnchantedBy;
        } else {
            spec.unsupported.append(prefix + QStringLiteral("AttackingPlayer"));
        }
    }
    if (spec.declaredBatch && trigger.has(QStringLiteral("ValidAttackersAmount"))) {
        static const QRegularExpression amount(QStringLiteral("^(EQ|NE|GE|GT|LE|LT)([0-9]+)$"));
        const QRegularExpressionMatch m = amount.match(trigger.param(QStringLiteral("ValidAttackersAmount")).trimmed());
        if (m.hasMatch()) {
            spec.hasAmount = true;
            spec.amountOp = m.captured(1);
            spec.amountN = m.captured(2).toInt();
        } else {
            spec.unsupported.append(prefix + QStringLiteral("ValidAttackersAmount")); // an SVar amount stays manual
        }
    }
    if (trigger.has(QStringLiteral("Alone"))) {
        if (trigger.param(QStringLiteral("Alone")).trimmed() == QLatin1String("True")) {
            spec.alone = true;
        } else {
            spec.unsupported.append(prefix + QStringLiteral("Alone"));
        }
    }
    // FirstCombat$ True: only the turn's first combat phase (both modes; the offer knows the combat count).
    if (trigger.has(QStringLiteral("FirstCombat"))) {
        const QString value = trigger.param(QStringLiteral("FirstCombat")).trimmed();
        if (value == QLatin1String("True")) {
            spec.firstCombat = true;
        } else if (value != QLatin1String("False")) {
            spec.unsupported.append(prefix + QStringLiteral("FirstCombat"));
        }
    }
    if (!spec.declaredBatch) {
        // Only a literal True/False is answered; any other value (or none) stays manual.
        auto readFlag = [&](const QString &key, bool &out) {
            if (!trigger.has(key)) {
                return;
            }
            const QString value = trigger.param(key).trimmed();
            if (value == QLatin1String("True")) {
                out = true;
            } else if (value != QLatin1String("False")) {
                spec.unsupported.append(prefix + key);
            }
        };
        readFlag(QStringLiteral("FirstAttack"), spec.firstAttack);
        readFlag(QStringLiteral("AttackDifferentPlayers"), spec.attackDifferentPlayers);
        readFlag(QStringLiteral("DefendingPlayerPoisoned"), spec.defendingPlayerPoisoned);
    }
    if (trigger.has(QStringLiteral("OptionalDecider"))) {
        if (trigger.param(QStringLiteral("OptionalDecider")).trimmed() == QLatin1String("You")) {
            spec.optional = true;
        } else {
            spec.unsupported.append(prefix + QStringLiteral("OptionalDecider"));
        }
    }
    const QString zones = trigger.param(QStringLiteral("TriggerZones")).trimmed();
    if (!eventparams::watchZonesSupported(zones)) {
        spec.unsupported.append(QStringLiteral("trigger-zone:TriggerZones.") + zones);
    }
    spec.execute = trigger.param(QStringLiteral("Execute")).trimmed();
    return spec;
}

} // namespace rules
