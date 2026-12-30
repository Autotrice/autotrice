#ifndef COCKATRICE_SERVER_COST_PARTS_H
#define COCKATRICE_SERVER_COST_PARTS_H

#include "server_card.h"
#include "server_cardzone.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <QList>
#include <QSet>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/zone_names.h>

/// A8: the one place a sacrifice cost's candidate list is built from a player's battlefield.
namespace costparts
{

/// How a caller's sacrifice differs from the common rule.
struct SacrificeFilter
{
    /// canSacrifice's forCost flag: a cost (true) or an effect or enter question (false).
    bool forCost = true;
    /// A selector that can't be told still counts when the card's types are known (enter questions).
    bool unknownCountsWhenTypesKnown = false;
    /// Cards that are not candidates: entering with the source (CR 614.13a).
    const QSet<const Server_Card *> *skip = nullptr;
    /// A card with an offered trigger on the stack is not a candidate (enter questions).
    bool skipOfferedTriggers = false;
    /// The ability's own source, so `.Other` excludes it; null for none.
    const Server_Card *source = nullptr;
};

/// Whether @p card, on @p payer's battlefield, is a candidate before its selector is read: not skipped, existing
/// (CR 702.26b: a phased-out permanent is treated as though it doesn't exist) and not covered by a CantSacrifice static
/// (CR 701.21, CR 117.12).
inline bool sacrificeable(const Server_Card *card, Server_Player *payer, const SacrificeFilter &filter)
{
    if ((filter.skip && filter.skip->contains(card)) || (filter.skipOfferedTriggers && card->isOfferedTrigger()) ||
        !serverrules::exists(card)) {
        return false;
    }
    return serverrules::canSacrifice(card, filter.forCost, payer);
}

/// Every permanent on @p payer's battlefield that @p payer may sacrifice, whatever it is (exists, can't-sacrifice), in
/// battlefield order: "sacrifice that many permanents".
inline QList<Server_Card *> sacrificeCandidates(Server_Player *payer, const SacrificeFilter &filter = {})
{
    QList<Server_Card *> result;
    const Server_CardZone *table = payer->getZones().value(ZoneNames::TABLE, nullptr);
    for (Server_Card *card : table ? table->getCards() : QList<Server_Card *>()) {
        if (sacrificeable(card, payer, filter)) {
            result.append(card);
        }
    }
    return result;
}

/// The permanents on @p payer's battlefield that match @p selector and that @p payer may sacrifice (exists, selector,
/// can't-sacrifice), in battlefield order.
inline QList<Server_Card *> sacrificeCandidates(const rules::CardScriptLibrary &library,
                                                const rules::ValidSelector &selector,
                                                Server_Player *payer,
                                                const SacrificeFilter &filter = {})
{
    QList<Server_Card *> result;
    for (Server_Card *card : sacrificeCandidates(payer, filter)) {
        rules::CardFacts facts = serverrules::factsOf(library, card, true, false);
        facts.isSource = filter.source && card == filter.source;
        const rules::Match m = selector.matches(facts);
        if (m == rules::Match::Yes ||
            (filter.unknownCountsWhenTypesKnown && m == rules::Match::Unknown && facts.typesKnown)) {
            result.append(card);
        }
    }
    return result;
}

} // namespace costparts

#endif
