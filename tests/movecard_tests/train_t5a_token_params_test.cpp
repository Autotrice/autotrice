/** @file train_t5a_token_params_test.cpp
 *  @brief A Token link that hands the tokens it made to a reflexive trigger.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_buff_store.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    // The tokens exist only once the paused Token link ran; the reflexive trigger is planned after it and
    // carries them as RememberObjects$ Remembered.
    {"token_imm", "Name:Test Token Imm\nManaCost:1 G\nTypes:Sorcery\n"
                  "A:SP$ Token | TokenScript$ g_1_1_saproling | RememberOriginalTokens$ True | SubAbility$ DBImm\n"
                  "SVar:DBImm:DB$ ImmediateTrigger | RememberObjects$ Remembered | Execute$ TrigPump\n"
                  "SVar:TrigPump:DB$ Pump | Defined$ Remembered | NumAtt$ +2 | NumDef$ +2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Token Imm", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TrainT5aTokenParamsTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        server.library.addTokenScript("g_1_1_saproling",
                                      "Name:Saproling Token\nManaCost:no cost\nTypes:Creature Saproling\nPT:1/1\n");
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame()
    {
        startSeatedGame({.deck = makeDeck()});
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static int tokenCount(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            n += card->getTokenScript() == QLatin1String("g_1_1_saproling") ? 1 : 0;
        }
        return n;
    }

    static Server_Card *reflexiveOnStack(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && card->getOfferedTrigger() == rules::kImmediateTriggerOffer) {
                return card;
            }
        }
        return nullptr;
    }
};

} // namespace

TEST_F(TrainT5aTokenParamsTest, TheReflexiveTriggerReadsTheTokensTheTokenLinkMade)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Token Imm", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(tokenCount(players[0]), 1);
    Server_Card *reflex = reflexiveOnStack(players[0]);
    ASSERT_NE(reflex, nullptr);
    EXPECT_EQ(reflex->getOfferedTriggerSvar(), QLatin1String("TrigPump"));

    ASSERT_EQ(resolve(players[0], reflex), Response::RespOk);
    ASSERT_EQ(game->buffs().getEotBuffs().size(), 1);
    EXPECT_EQ(game->buffs().getEotBuffs().first().addPower, 2);
    EXPECT_EQ(game->buffs().getEotBuffs().first().addToughness, 2);
}
