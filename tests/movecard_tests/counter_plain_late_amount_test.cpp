/** @file counter_plain_late_amount_test.cpp
 *  @brief A guarded RemoveCounter whose amount counts what an earlier link of the same resolve changes is read when
 *         the step is reached (the counter handlers plan it like the put), not refused as "amount:after-removecounter".
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

using movecard_test::LowestRng;
using movecard_test::QuietUserInterface;
using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    // Puts two +1/+1 counters, then (gated on having a creature) takes off as many as it now has: X is read after the put.
    {"late", "Name:Test Late\nManaCost:B\nTypes:Creature Shaman\nPT:1/1\n"
             "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2 | SubAbility$ DBRem\n"
             "SVar:DBRem:DB$ RemoveCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X | ConditionCheckSVar$ Y | "
             "ConditionSVarCompare$ GE1\n"
             "SVar:X:Count$CardCounters.P1P1\n"
             "SVar:Y:Count$Valid Creature.YouCtrl\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Late", "main");
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CounterPlainLateAmountTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        MoveCardTestBase::SetUp();
        startSeatedGame({.deck = makeDeck()});
    }

    Server_Card *toBattlefield(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *table = player->getZones().value(ZoneNames::TABLE);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, table, 0, 0), Response::RespOk);
                return table->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }
};

TEST_F(CounterPlainLateAmountTest, AGuardedRemovalReadsItsAmountAfterTheEarlierPut)
{
    Server_Player *player = players[0];
    Server_Card *late = toBattlefield(player, "Test Late");
    ASSERT_NE(late, nullptr);
    Command_ActivateAbility activate;
    activate.set_card_id(late->getId());
    activate.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage activated;
    ASSERT_EQ(player->cmdActivateAbility(activate, rc, activated), Response::RespOk);
    Server_Card *ability = player->getZones().value(ZoneNames::STACK)->getCards().last();

    Command_ResolveCard resolve;
    resolve.set_card_id(ability->getId());
    ResponseContainer rc2(0);
    GameEventStorage ges;
    ASSERT_EQ(player->cmdResolveCard(resolve, rc2, ges), Response::RespOk);
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
            ADD_FAILURE() << "refused: " << event.GetExtension(Event_GameLogNotice::ext).reason();
        }
    }
    // The put gave 2; the removal read X = 2 when it was reached and took both off.
    EXPECT_EQ(late->getCounter(late->counterIdForType(QStringLiteral("P1P1"))), 0);
    EXPECT_EQ(player->getZones().value(ZoneNames::STACK)->getCards().size(), 0) << "the ability resolved";
}

} // namespace
