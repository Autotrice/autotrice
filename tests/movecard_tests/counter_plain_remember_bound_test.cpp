/** @file counter_plain_remember_bound_test.cpp
 *  @brief A guarded plain PutCounter that also carries a Remember*$ True binds a following reflexive trigger to its
 *         verdict like any guarded remembering step; the counter handlers plan only steps, so the binding is set for
 *         them too. Whatever the chain does, it must not put the trigger's effect on the stack when nothing was
 *         remembered.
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
    {"bound",
     "Name:Test Bound\nManaCost:B\nTypes:Creature Shaman\nPT:1/1\n"
     "A:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ P1P1 | CounterNum$ 2 | SubAbility$ DBPut\n"
     "SVar:DBPut:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | RememberPut$ True | "
     "ConditionCheckSVar$ Y | ConditionSVarCompare$ GE1 | SubAbility$ DBImm\n"
     "SVar:DBImm:DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | Execute$ TrigDraw | "
     "SubAbility$ DBClean\n"
     "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"
     "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:Y:Count$CardCounters.P1P1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Bound", "main");
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CounterPlainRememberBoundTest
    : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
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

TEST_F(CounterPlainRememberBoundTest, AGuardedRememberingPutKeepsItsBinding)
{
    Server_Player *player = players[0];
    Server_Card *bound = toBattlefield(player, "Test Bound");
    ASSERT_NE(bound, nullptr);
    const auto handBefore = player->getZones().value(ZoneNames::HAND)->getCards().size();
    Command_ActivateAbility activate;
    activate.set_card_id(bound->getId());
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
    // The guarded put ran (2 counters are there when it is reached): 3 in all. Nothing was remembered, so the
    // reflexive trigger's draw is not put on the stack.
    EXPECT_EQ(bound->getCounter(bound->counterIdForType(QStringLiteral("P1P1"))), 3);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), handBefore);
}

} // namespace
