#ifndef COCKATRICE_SERVER_ENTERING_AMOUNT_H
#define COCKATRICE_SERVER_ENTERING_AMOUNT_H

#include "../server_card.h"
#include "../server_cardzone.h"
#include "guarded_effect.h"

#include <libcockatrice/rules/link_specs/entering_amount_link_spec.h>
#include <libcockatrice/utility/zone_names.h>

namespace guardedeffect
{

/// A reader for an amount @p links[@p index] takes from the power or toughness of a remembered or targeted card that an
/// earlier link puts onto the battlefield: it counts as the permanent it became, with the counters it entered with.
/// Empty when the amount reads anything else, or when one of those cards is on the battlefield now (then it may be
/// leaving, and what it is now stands). The remembered cards are kept as they are now, since a later Cleanup empties
/// the list.
inline AmountReader afterEnteringReader(const QList<rules::ScriptAbility> &links,
                                        int index,
                                        const QString &key,
                                        int sign,
                                        const EffectPlanContext &planning)
{
    const QMap<QString, QString> svars = planning.svars ? *planning.svars : QMap<QString, QString>();
    const rules::ScriptAbility &link = links.at(index);
    const QString text = svars.value(rules::EnteringAmountLinkSpec(link).named(key).trimmed(),
                                     rules::EnteringAmountLinkSpec(link).named(key).trimmed());
    if (!readsPowerOrToughness(rules::EnteringAmountLinkSpec(link).named(key), svars)) {
        return {};
    }
    QList<const Server_Card *> read;
    if (text.startsWith(QLatin1String("Remembered")) && planning.remembered) {
        for (const Server_Card *card : planning.remembered->cards) {
            read.append(card);
        }
    } else if (text.startsWith(QLatin1String("Targeted")) || text.startsWith(QLatin1String("ParentTarget"))) {
        for (const Server_Card *card : {planning.targetCard, planning.parentTargetCard}) {
            if (card) {
                read.append(card);
            }
        }
    }
    for (const Server_Card *card : read) {
        if (!card->getZone() || card->getZone()->getName() == QLatin1String(ZoneNames::TABLE)) {
            return {};
        }
    }
    bool enters = false;
    for (int i = 0; i < index; ++i) {
        for (const char *where : {"Destination", "DestinationZone", "FoundDestination"}) {
            enters = enters || links.at(i).param(QString::fromLatin1(where)).trimmed() == QLatin1String("Battlefield");
        }
    }
    if (read.isEmpty() || !enters) {
        return {};
    }
    auto kept = std::make_shared<std::decay_t<decltype(*planning.remembered)>>();
    EffectPlanContext later = planning;
    if (planning.remembered) {
        *kept = *planning.remembered;
        later.remembered = kept.get();
    }
    const AmountReader reader = amountReader(link, key, QStringLiteral("1"), sign, later);
    return [reader, kept](GameEventStorage &ges, int &out) { return reader(ges, out); };
}

} // namespace guardedeffect

#endif
