#include "server_mill_cost.h"

#include "effect_support.h"
#include "effects/library_ledger.h"
#include "server_card.h"
#include "server_cardzone.h"
#include "server_game.h"
#include "server_mutators.h"
#include "server_player.h"
#include "server_rules_support.h"

#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost.h>
#include <libcockatrice/utility/zone_names.h>

namespace serverrules
{

bool isMillCostPart(const rules::CostPart &part)
{
    return part.kind == QLatin1String("Mill") && !part.amountIsX && part.amount > 0;
}

int millCostOf(const rules::Cost &cost)
{
    int amount = 0;
    for (const rules::CostPart &part : cost.parts) {
        if (isMillCostPart(part)) {
            amount += part.amount;
        }
    }
    return amount;
}

int millableCards(const Server_Player *player)
{
    const Server_CardZone *deck = player ? player->getZones().value(ZoneNames::DECK, nullptr) : nullptr;
    return deck ? int(deck->getCards().size()) : 0;
}

const Server_Card *
millCostChanger(Server_Game *game, const rules::CardScriptLibrary &library, Server_Player *player, int amount)
{
    if (!player) {
        return nullptr;
    }
    // the same per-card read the resolver's Mill step plans with (LibraryLedger), from an empty ledger
    LibraryLedger ledger;
    return ledger.millBlocker(library, livePlayers(game), player, amount);
}

QList<int> millForCost(Server_Player *player, GameEventStorage &ges, int amount)
{
    QList<int> milled;
    Server_CardZone *deck = player ? player->getZones().value(ZoneNames::DECK, nullptr) : nullptr;
    Server_CardZone *grave = player ? player->getZones().value(ZoneNames::GRAVE, nullptr) : nullptr;
    for (int i = 0; deck && grave && i < amount && !deck->getCards().isEmpty(); ++i) {
        const int id = deck->getCards().at(0)->getId();
        CardToMove top;
        top.set_card_id(0); // the library is addressed by position, not card id
        if (mutators::moveCard(player, ges, deck, {&top}, grave, 0, 0) != Response::RespOk) {
            break;
        }
        milled.append(id);
    }
    return milled;
}

} // namespace serverrules
