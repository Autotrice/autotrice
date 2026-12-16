// Repeat: the support side. The resolve side is effectsupport::repeatPasses (game/effects/repeat_expand.cpp in
// the network library), which the resolver's expand step calls.
//
// "Do this N times" (`DB$ Repeat | RepeatSubAbility$ DBX | MaxRepeat$ N`): the RepeatSubAbility$ chain runs N times
// in a row, N worked out once when the spell resolves (a literal, X paid, or a Count$ the server computes). The
// conditional forms (RepeatCheckSVar$, RepeatPresent$, RepeatOptional$, RepeatDefined$) re-measure the board after
// each pass and stay manual. A Repeat link's own ValidTgts$ is picked once, before the first pass, as a TargetOnly
// link; the passes read it as Targeted.

#include "../card_script.h"
#include "../count_expr.h"
#include "../effect_registry.h"

namespace rules
{

namespace
{

/// The most links one pass of the repeated chain may have.
constexpr int kMaxRepeatChain = 8;

QString lineOf(const ScriptAbility &link, const QString &next)
{
    QString line = link.kind + QStringLiteral("$ ") + link.api;
    for (const auto &pair : link.params) {
        if (pair.first != QLatin1String("SubAbility")) {
            line += QStringLiteral(" | ") + pair.first + QStringLiteral("$ ") + pair.second;
        }
    }
    if (!next.isEmpty()) {
        line += QStringLiteral(" | SubAbility$ ") + next;
    }
    return line;
}

/// The TargetOnly link that stands in for the Repeat's own targets, ahead of the first pass.
QString targetLineOf(const ScriptAbility &repeat, const QString &next)
{
    QString line = QStringLiteral("DB$ TargetOnly");
    for (const char *key : {"ValidTgts", "TargetMin", "TargetMax", "TgtPrompt"}) {
        if (repeat.has(QString::fromLatin1(key))) {
            line += QStringLiteral(" | ") + QString::fromLatin1(key) + QStringLiteral("$ ") +
                    repeat.param(QString::fromLatin1(key));
        }
    }
    return line + QStringLiteral(" | SubAbility$ ") + next;
}

QStringList checkRepeat(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static thread_local int nesting = 0;
    if (!svars) {
        return {QStringLiteral("param:Repeat.svars")};
    }
    static const QSet<QString> allowed = {"RepeatSubAbility", "MaxRepeat", "Mandatory", "ValidTgts",
                                          "TargetMin",        "TargetMax", "TgtPrompt"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    const QString max = ability.param(QStringLiteral("MaxRepeat")).trimmed();
    if (max.isEmpty()) {
        reasons << QStringLiteral("param:Repeat.MaxRepeat:missing");
    } else if (bool literal = false; max.toInt(&literal) < 0 || !literal) { // parseAmount leaves integers to callers
        const CountExpr count = CountExpr::parseAmount(max, *svars);
        if (!count.isSupported() || count.usesTarget() || count.usesParentTarget() || count.usesTriggeredCard() ||
            count.usesTriggeredSpell() || count.usesTriggerLifeAmount() || count.usesTriggerDamageAmount() ||
            count.usesTriggerAmount() || count.usesTriggerRememberedCmc() || count.usesTriggerStormCount()) {
            reasons << QStringLiteral("expr:Repeat.MaxRepeat");
        }
    }
    const QString head = ability.param(QStringLiteral("RepeatSubAbility")).trimmed();
    QList<ScriptAbility> pass;
    for (QString key = head; !key.isEmpty() && pass.size() <= kMaxRepeatChain;) {
        const ScriptAbility link = ScriptAbility::parse(svars->value(key));
        if (!link.isValid()) {
            reasons << QStringLiteral("param:Repeat.RepeatSubAbility:unparsed");
            break;
        }
        pass.append(link);
        key = link.param(QStringLiteral("SubAbility")).trimmed();
    }
    if (head.isEmpty()) {
        reasons << QStringLiteral("param:Repeat.RepeatSubAbility:missing");
    } else if (pass.size() > kMaxRepeatChain) {
        reasons << QStringLiteral("repeat:chain-too-long");
    }
    if (!reasons.isEmpty() || nesting > 2) {
        if (nesting > 2) {
            reasons << QStringLiteral("repeat:nested");
        }
        reasons.removeDuplicates();
        return reasons;
    }
    // Two passes back to back, checked as one chain: a later pass's picks are asked when the spell is planned, before
    // the earlier pass has run, so the ordinary "pick after an effect that changes it" rules apply across passes.
    CardFace twice;
    twice.svars = *svars;
    QStringList keys;
    if (ability.has(QStringLiteral("ValidTgts"))) {
        // the Repeat's own targets are picked once, before the first pass (effectsupport::repeatPasses)
        keys << QStringLiteral("__RepeatTargets");
    }
    for (int round = 0; round < 2; ++round) {
        for (int i = 0; i < pass.size(); ++i) {
            keys << QStringLiteral("__Repeat%1_%2").arg(round).arg(i);
        }
    }
    const int lead = ability.has(QStringLiteral("ValidTgts")) ? 1 : 0;
    if (lead) {
        twice.svars.insert(keys.first(), targetLineOf(ability, QStringLiteral("__Repeat0_0")));
    }
    for (int i = lead; i < keys.size(); ++i) {
        const ScriptAbility &link = pass[(i - lead) % pass.size()];
        if (link.has(QStringLiteral("ValidTgts"))) {
            reasons << QStringLiteral("repeat:%1.ValidTgts").arg(link.api); // one arrow set per link, not per pass
        }
        twice.svars.insert(keys[i], lineOf(link, i + 1 < keys.size() ? keys[i + 1] : QString()));
    }
    ++nesting;
    reasons.append(checkAbilityChain(twice, ScriptAbility::parse(twice.svars.value(keys.first()))));
    --nesting;
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

void registerRepeatChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        Q_UNUSED(ability)
        Q_UNUSED(playerChosen)
        return QStringList{QStringLiteral("param:Repeat.svars")};
    };
    check.checkWithSvars = checkRepeat;
    check.changesBoard = true;
    check.changesHand = true;
    registry.add(QStringLiteral("Repeat"), check);
}

} // namespace rules
