// SPDX-License-Identifier: GPL-2.0-or-later
// Copyright (C) 2026 Autotrice contributors
#include "trigger_attacks.h"

#include "count_expr.h"
#include "script_support.h"
#include "triggers/event_params.h"

#include <QRegularExpression>
#include <QSet>

namespace rules
{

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
                                      : prop == QLatin1String("hasInitiative")      ? facts.hasInitiative
                                      : isLifeProp(prop)                            ? facts.lifeHolds.contains(prop)
                                                                                    : false);
        }
        if (propsHold) {
            return true;
        }
    }
    return false;
}

bool AttackTargets::isLifeProp(const QString &prop)
{
    // The shared reader, narrowed to the forms the server's attacked-player answer is proven on: an ordering against an
    // SVar name. EQ / NE and a numeric or inline operand stay manual.
    static const QRegularExpression svarName(QStringLiteral("^[A-Za-z_][A-Za-z0-9_]*$"));
    const std::optional<LifeComparison> life = LifeComparison::parse(prop);
    return life && life->op != QLatin1String("EQ") && life->op != QLatin1String("NE") &&
           svarName.match(life->operand).hasMatch();
}

QStringList AttackTargets::lifeProps() const
{
    QStringList out;
    for (const Alternative &alt : alternatives) {
        for (const QString &prop : alt.props) {
            if (isLifeProp(prop) && !out.contains(prop)) {
                out.append(prop);
            }
        }
    }
    return out;
}

namespace
{

/// One alternative of `Attacked$`: `You`, `Opponent`, a kind word (`Player`, `Planeswalker`, `Battle`,
/// `Card.EffectSource`) with `.`/`+` properties. False when a property is not one the server can answer.
bool parseAlternative(const QString &term, AttackTargets::Alternative &out)
{
    using Kind = AttackTargets::Kind;
    using Who = AttackTargets::Alternative::Who;
    static const QSet<QString> knownProps = {"isMonarch",   "withMostLife", "hasMoreLifeThanYou",
                                             "EnchantedBy", "IsPoisoned",   "hasInitiative"};
    QStringList words = term.split(QLatin1Char('+'));
    const QString base = words.takeFirst().trimmed();
    out.props = words;
    for (const QString &prop : out.props) {
        if (!knownProps.contains(prop) && !AttackTargets::isLifeProp(prop)) {
            return false; // a property the server can't answer: stay manual
        }
    }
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
    if (base == QLatin1String("Opponent")) {
        out.kind = Kind::Player;
        out.who = Who::Opponent;
        return true;
    }
    // `Opponent.lifeGTX` / `You.lifeLE3`: the player's life against a number or an SVar (the server reads it).
    if ((head == QLatin1String("Opponent") || head == QLatin1String("You")) && !rest.isEmpty()) {
        out.kind = Kind::Player;
        out.who = head == QLatin1String("You") ? Who::You : Who::Opponent;
        for (const QString &word : rest) {
            if (!AttackTargets::isLifeProp(word)) {
                return false;
            }
            out.props.append(word);
        }
        return true;
    }
    if (head == QLatin1String("Player")) {
        out.kind = Kind::Player;
        for (const QString &word : rest) {
            if (word == QLatin1String("You")) {
                out.who = Who::You;
            } else if (word == QLatin1String("Opponent") || word == QLatin1String("Other")) {
                out.who = Who::Opponent;
            } else if (word != QLatin1String("Active")) {
                if (!knownProps.contains(word) && !AttackTargets::isLifeProp(word)) {
                    return false;
                }
                out.props.append(word);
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
            key == QLatin1String("CheckDefinedPlayer") || common.contains(key) || key == QLatin1String("TargetMin") ||
            key == QLatin1String("TargetMax") || key == QLatin1String("ValidSource") || key == validKey ||
            key == targetKey || key == QLatin1String("FirstCombat") ||
            (!spec.declaredBatch && attackOnly.contains(key)) ||
            (spec.declaredBatch &&
             (key == QLatin1String("AttackingPlayer") || key == QLatin1String("ValidAttackersAmount")))) {
            continue;
        }
        spec.unsupported.append(prefix + key);
    }
    if (trigger.has(QStringLiteral("CheckDefinedPlayer"))) {
        TriggerSpec::DesignationCondition designation = TriggerSpec::DesignationCondition::None;
        if (!eventparams::designationCondition(trigger.param(QStringLiteral("CheckDefinedPlayer")), designation,
                                               nullptr, mode)) {
            spec.unsupported.append(prefix + QStringLiteral("CheckDefinedPlayer"));
        }
    }

    // TargetMin$/TargetMax$ 1/1 (or 0/1): the chain's own ValidTgts does the targeting, so the key restates it.
    // ValidSource$ is not read by Forge's Attacks mode (Tectonic Giant's attack line carries the text of its
    // BecomesTarget twin), so it never filters.
    for (const QString &key : {QStringLiteral("TargetMin"), QStringLiteral("TargetMax")}) {
        if (!trigger.has(key)) {
            continue;
        }
        const QString value = trigger.param(key).trimmed();
        if (value != QLatin1String("1") && !(key == QLatin1String("TargetMin") && value == QLatin1String("0"))) {
            spec.unsupported.append(prefix + key);
        }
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
    // Declared attackers are on the battlefield, so their combat-reference forms are read like any
    // other attacker property. appendSelectorReasons adds nothing for a readable selector, except a combat form no
    // server fact fills yet (IsGoaded, enlisted, hadToAttackThisCombat), which keeps its reason.
    spec.attackers = ValidSelector::parse(valid, {.allowCombatRefs = true});
    // IsGoaded is filled for Attacks and AttackersDeclared alike: the declared facts come from the same
    // factsOf fill (server_combat.cpp), after the goad buff or static is in place.
    eventparams::appendSelectorReasons(spec.attackers, spec.unsupported, true);

    if (!parseTargets(trigger.param(targetKey), spec.attacked) ||
        (!spec.declaredBatch && !spec.attacked.lifeProps().isEmpty())) {
        // a life comparison is read only for the AttackersDeclared batch events, never for Mode$ Attacks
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
        TriggerSpec::TriggerPlayer decider = TriggerSpec::TriggerPlayer::Watcher;
        if (trigger.param(QStringLiteral("OptionalDecider")).trimmed() == QLatin1String("You")) {
            spec.optional = true;
        } else if (!eventparams::resolveOptionalDecider(trigger, mode, decider)) {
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
