// Balance: the support side. The resolve side is game/effects/balance_handler.cpp in the network library.

#include "../check_context.h"
#include "../effect_registry.h"
#include "balance_spec.h"
#include "effect_spec_cache.h"

namespace rules
{

BalanceSpec BalanceSpec::parse(const ScriptAbility &ability, const QMap<QString, QString> *svars)
{
    BalanceSpec spec;
    spec.hasZone = ability.has(QStringLiteral("Zone"));
    if (spec.hasZone) {
        spec.zone =
            ability.param(QStringLiteral("Zone")).trimmed() == QLatin1String("Hand") ? Zone::Hand : Zone::Invalid;
    }
    spec.hasValid = ability.has(QStringLiteral("Valid"));
    if (spec.hasValid && spec.zone != Zone::Hand) {
        spec.validRaw = ability.param(QStringLiteral("Valid")).trimmed();
        spec.validSelector = ValidSelector::parseWithSVars(spec.validRaw, svars);
    }
    return spec;
}

std::shared_ptr<const BalanceSpec> BalanceSpec::cached(const ScriptAbility &link, const QMap<QString, QString> *svars)
{
    return detail::cachedLinkSpecWithSVars<BalanceSpec>(
        link, svars, false, [](const ScriptAbility &ability, const QMap<QString, QString> *map, bool) {
            return BalanceSpec::parse(ability, map);
        });
}

namespace
{

/// Balance takes `Valid$ <selector>` on the battlefield (no Zone$) or `Zone$ Hand` with no Valid$. A selector the
/// matcher can't read, another zone, or a combination of both stays manual, as does any other parameter.
QStringList checkBalance(const ScriptAbility &ability, bool playerChosen, const QMap<QString, QString> *svars)
{
    static const QSet<QString> allowed = {QStringLiteral("Valid"), QStringLiteral("Zone")};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen, svars);
    const std::shared_ptr<const BalanceSpec> spec = BalanceSpec::cached(ability, svars);
    if (spec->hasZone && (spec->zone != BalanceSpec::Zone::Hand || spec->hasValid)) {
        reasons.append(QStringLiteral("param:Balance.Zone"));
    }
    if (!spec->hasValid && !spec->hasZone) {
        reasons.append(QStringLiteral("param:Balance.Valid")); // no set named: nothing to balance
    }
    if (spec->hasValid) {
        const ValidSelector selector =
            spec->zone == BalanceSpec::Zone::Hand
                ? ValidSelector::parseWithSVars(ability.param(QStringLiteral("Valid")), svars)
                : spec->validSelector;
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
    check.check = listCheck(checkBalance);
    check.changesHand = true;
    check.changesBoard = true;
    registry.add(QStringLiteral("Balance"), check);
}

} // namespace rules
