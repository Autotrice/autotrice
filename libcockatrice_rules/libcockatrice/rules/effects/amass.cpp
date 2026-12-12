// Amass: the support side. The resolve side is game/effects/amass_handler.cpp in the network library.

#include "../count_expr.h"
#include "../effect_registry.h"

namespace rules
{

namespace
{

/// True when @p key is not a plain number but an amount the server works out when it resolves (`X`, `Count$...`)
/// that reads nothing the effect context lacks (a target or a trigger's amounts).
bool isComputedAmount(const ScriptAbility &ability, const QString &key, const QMap<QString, QString> *svars)
{
    bool isInteger = false;
    ability.param(key).trimmed().toInt(&isInteger);
    if (isInteger || !svars) {
        return false;
    }
    const CountExpr num = CountExpr::parseAmount(ability.param(key), *svars);
    return num.isSupported() && !num.usesTarget() && !num.usesTriggerLifeAmount() && !num.usesTriggerDamageAmount() &&
           !num.usesTriggerAmount() && !num.usesTriggeredCard();
}

/// `Amass` with a creature type (`Type$`) and a count (`Num$`, a number or an amount worked out at resolve time), for
/// the caster. Anything else keeps it manual.
QStringList checkAmass(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {"Type", "Num"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    if (ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:%1").arg(ability.api));
    }
    if (ability.param(QStringLiteral("Type")).trimmed().isEmpty()) {
        reasons.append(QStringLiteral("param:Amass.Type"));
    }
    if (ability.has(QStringLiteral("Num")) && !isComputedAmount(ability, QStringLiteral("Num"), svars)) {
        bool ok = false;
        const int amount = ability.param(QStringLiteral("Num")).trimmed().toInt(&ok);
        if (!ok || amount < 1) {
            const QString reason = QStringLiteral("expr:%1.Num").arg(ability.api);
            if (!reasons.contains(reason)) {
                reasons.append(reason);
            }
        }
    }
    return reasons;
}

} // namespace

void registerAmassChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkAmass(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkAmass;
    check.changesBoard = true;
    registry.add(QStringLiteral("Amass"), check);
}

} // namespace rules
