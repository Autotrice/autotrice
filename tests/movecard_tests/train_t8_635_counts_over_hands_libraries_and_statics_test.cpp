/** @file train_t8_635_counts_over_hands_libraries_and_statics_test.cpp
 *  @brief t8-635: a static P/T amount counted over the controller's own library (`Count$ValidLibrary Creature.YouOwn`)
 *         is read by the server, which lists that library for the static.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_pt_statics.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kStairwurm = "Name:Avoided Stairwurm\nManaCost:B\nTypes:Artifact Creature Wurm\nPT:5/5\nK:Menace\n"
                         "S:Mode$ Continuous | AffectedDefined$ Self | AddPower$ -X | AddToughness$ -X\n"
                         "SVar:X:Count$ValidLibrary Creature.YouOwn\n";
const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Avoided Stairwurm", "main");
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LibraryCountStaticTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        server.library.addScript("avoided_stairwurm", kStairwurm);
        server.library.addScript("test_bear", kBear);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        MoveCardTestBase::SetUp();
    }

    void startGame()
    {
        startSeatedGame({.deck = makeDeck()});
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *dest = player->getZones().value(to);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }
};

TEST(LibraryCountStaticSupport, ValidLibraryAmountInAStaticIsSupported)
{
    const rules::FaceSupport s =
        rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kStairwurm)).faces[0]);
    for (const rules::AbilitySupport &a : s.abilities) {
        for (const QString &reason : a.reasons) {
            EXPECT_NE(reason, QLatin1String("count:ValidLibrary"));
            EXPECT_FALSE(reason.startsWith(QLatin1String("static:count")));
        }
    }
}

TEST_F(LibraryCountStaticTest, PowerFallsByTheCreatureCardsLeftInTheLibrary)
{
    startGame();
    Server_Card *wurm = put(players[0], "Avoided Stairwurm", ZoneNames::TABLE);
    ASSERT_NE(wurm, nullptr);
    recompute();
    EXPECT_EQ(wurm->getPT(), "2/2"); // 5/5 with three creature cards in the library

    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::HAND), nullptr);
    recompute();
    EXPECT_EQ(wurm->getPT(), "3/3"); // one fewer creature card in the library
}

} // namespace
