// Balance: the support side. The resolve side is game/effects/balance_handler.cpp in the network library.

#include "../effect_registry.h"
#include "../valid_selector.h"

namespace rules
{

namespace
{

/// Balance takes `Valid$ <selector>` on the battlefield (no Zone$) or `Zone$ Hand` with no Valid$. A selector the
/// matcher can't read, another zone, or a combination of both stays manual, as does any other parameter.
QStringList checkBalance(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {QStringLiteral("Valid"), QStringLiteral("Zone")};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    const bool hasValid = ability.has(QStringLiteral("Valid"));
    const bool hasZone = ability.has(QStringLiteral("Zone"));
    if (hasZone && (ability.param(QStringLiteral("Zone")).trimmed() != QLatin1String("Hand") || hasValid)) {
        reasons.append(QStringLiteral("param:Balance.Zone"));
    }
    if (!hasValid && !hasZone) {
        reasons.append(QStringLiteral("param:Balance.Valid")); // no set named: nothing to balance
    }
    if (hasValid) {
        const ValidSelector selector = ValidSelector::parseWithSVars(ability.param(QStringLiteral("Valid")), svars);
        for (const QString &part : selector.unsupported) {
            reasons.append(QStringLiteral("valid:") + part);
        }
    }
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

void registerBalanceChecks(EffectRegistry &registry)
{
    EffectCheck check;
    check.check = [](const ScriptAbility &ability, bool playerChosen) {
        return checkBalance(ability, playerChosen, nullptr);
    };
    check.checkWithSvars = checkBalance;
    check.changesHand = true;
    check.changesBoard = true;
    registry.add(QStringLiteral("Balance"), check);
}

} // namespace rules
