// PreventDamage: the support side. The resolve side is game/effects/prevent_damage_handler.cpp in the network
// library. A prevention shield ("prevent the next N damage that would be dealt to target creature this turn") on the
// ability's own permanent, one targeted permanent or one targeted player (keyed with card id -1). Divided shields, sub-abilities and computed amounts
// stay manual.

#include "../effect_registry.h"

namespace rules
{

namespace
{

QStringList checkPreventDamage(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"ValidTgts", "TargetMin", "TargetMax", "Amount"};
    ScriptAbility rest = ability;
    rest.params.removeIf([](const QPair<QString, QString> &pair) { return pair.first == QLatin1String("Defined") || pair.first == QLatin1String("Amount"); });
    QStringList reasons = checkLinkParams(rest, allowed, playerChosen);
    const QString amount = ability.param(QStringLiteral("Amount"), QStringLiteral("1")).trimmed();
    bool ok = false;
    const int value = amount.toInt(&ok);
    if (amount != QLatin1String("All") && (!ok || value < 1)) {
        reasons.append(QStringLiteral("amount:PreventDamage"));
    }
    if (ability.has(QStringLiteral("ValidTgts"))) {
        if (ability.has(QStringLiteral("Defined"))) {
            reasons.append(QStringLiteral("targets:PreventDamage.defined"));
        }
    } else if (const QString defined = ability.param(QStringLiteral("Defined")).trimmed();
               defined != QLatin1String("Self") && defined != QLatin1String("You") &&
               defined != QLatin1String("Enchanted") && defined != QLatin1String("Equipped")) {
        reasons.append(QStringLiteral("defined:PreventDamage"));
    }
    return reasons;
}

} // namespace

void registerPreventDamageChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = checkPreventDamage;
    check.changesBoard = true;
    registry.add(QStringLiteral("PreventDamage"), check);
}

} // namespace rules
