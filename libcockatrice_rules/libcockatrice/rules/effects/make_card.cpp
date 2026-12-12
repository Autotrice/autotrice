// MakeCard: the support side. The resolve side is game/effects/make_card_handler.cpp in the network library.
// The caster conjures Amount (default 1) copies of the card `Name$` names into their hand, graveyard, exile or battlefield. The name
// is a literal (the server needs its script to know the card exists). `DefinedName$` (a chosen or triggering card),
// `Spellbook$`, `Booster$` and `Zone$ Library` stay manual. `Zone$ Battlefield` puts the card onto the caster's battlefield.

#include "../effect_registry.h"
#include "seek_make_card.h"

namespace rules
{

QString makeCardZone(const QString &forgeZone)
{
    if (forgeZone == QLatin1String("Hand")) {
        return QStringLiteral("hand");
    }
    if (forgeZone == QLatin1String("Graveyard")) {
        return QStringLiteral("grave");
    }
    if (forgeZone == QLatin1String("Exile")) {
        return QStringLiteral("rfg");
    }
    if (forgeZone == QLatin1String("Battlefield")) {
        return QStringLiteral("table");
    }
    return {};
}

namespace
{

QStringList checkMakeCard(const ScriptAbility &ability, bool playerChosen)
{
    static const QSet<QString> allowed = {"Name", "Amount", "Zone", "Conjure", "RememberMade", "Defined"};
    QStringList reasons = checkLinkParams(ability, allowed, playerChosen);
    if (ability.has(QStringLiteral("ValidTgts"))) {
        reasons.append(QStringLiteral("targets:MakeCard"));
    }
    if (ability.param(QStringLiteral("Defined"), QStringLiteral("You")).trimmed() != QLatin1String("You")) {
        reasons.append(QStringLiteral("makecard:player"));
    }
    const QString name = ability.param(QStringLiteral("Name")).trimmed();
    if (name.isEmpty() || name == QLatin1String("ChosenName")) {
        reasons.append(QStringLiteral("makecard:name"));
    }
    if (ability.param(QStringLiteral("Conjure")).trimmed() != QLatin1String("True")) {
        reasons.append(QStringLiteral("makecard:not-conjure"));
    }
    if (makeCardZone(ability.param(QStringLiteral("Zone")).trimmed()).isEmpty()) {
        reasons.append(
            QStringLiteral("zone:MakeCard.%1").arg(ability.param(QStringLiteral("Zone"), QStringLiteral("none"))));
    }
    if (ability.has(QStringLiteral("Amount"))) {
        bool ok = false;
        const int n = ability.param(QStringLiteral("Amount")).trimmed().toInt(&ok);
        if (!ok || n < 1 || n > 20) {
            reasons.append(QStringLiteral("expr:MakeCard.Amount"));
        }
    }
    return reasons;
}

} // namespace

void registerMakeCardChecks(EffectRegistry &registry)
{
    EffectCheck makeCard;
    makeCard.check = checkMakeCard;
    makeCard.changesHand = true;
    makeCard.changesBoard = true;
    registry.add(QStringLiteral("MakeCard"), makeCard);
}

} // namespace rules
