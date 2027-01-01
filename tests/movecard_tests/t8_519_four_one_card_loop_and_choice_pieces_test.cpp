/** @file t8_519_four_one_card_loop_and_choice_pieces_test.cpp
 *  @brief t8-519: Four one-card loop and choice pieces: Damping Engine's most-permanents lock.
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
#include "game/server_game.h"
#include "game/server_play_permissions.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::QuietRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

// Damping Engine's own line, under a made-up name: a combined land/cast lock on the player with the most
// permanents, without its sacrifice-to-ignore option (which keeps the real card manual).
const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"damping", "Name:Test Damping\nManaCost:4\nTypes:Artifact\n"
                "S:Mode$ Continuous,CantPlayLand,CantBeCast | Affected$ Player.withMostPermanentInPlay | "
                "ValidCard$ Artifact,Creature,Enchantment,Land | Caster$ Player.withMostPermanentInPlay | "
                "Player$ Player.withMostPermanentInPlay | Description$ x\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Damping", "Test Damping", "Test Forest", "Test Forest"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8519FourOneCardLoopAndChoicePiecesTest
    : public movecard_test::MoveCardTestBase<3, QuietRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame(bool automate = true)
    {
        startSeatedGame({.deck = makeDeck(), .automate = automate});
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    QString refusal(Server_Player *caster, Server_Card *spell)
    {
        return serverrules::castRestriction(game, server.library, caster->getPlayerId(), spell, ZoneNames::HAND, false);
    }
};

TEST_F(T8519FourOneCardLoopAndChoicePiecesTest, MostPermanentsIsLockedOutOfLandPlays)
{
    startGame();
    const int a = players[0]->getPlayerId();
    const int b = players[1]->getPlayerId();
    const int c = players[2]->getPlayerId();
    ASSERT_NE(put(players[0], "Test Damping"), nullptr);
    EXPECT_EQ(serverrules::maxLandPlays(game, a), 0); // the only player with a permanent
    EXPECT_EQ(serverrules::maxLandPlays(game, b), 1);
    EXPECT_EQ(serverrules::maxLandPlays(game, c), 1);

    // A tie is not "more permanents than each other player": nobody is locked.
    ASSERT_NE(put(players[1], "Test Bear"), nullptr);
    EXPECT_EQ(serverrules::maxLandPlays(game, a), 1);
    EXPECT_EQ(serverrules::maxLandPlays(game, b), 1);

    // One more permanent and only player B is the leader.
    ASSERT_NE(put(players[1], "Test Bear"), nullptr);
    EXPECT_EQ(serverrules::maxLandPlays(game, a), 1);
    EXPECT_EQ(serverrules::maxLandPlays(game, b), 0);
    EXPECT_EQ(serverrules::maxLandPlays(game, c), 1);
}

TEST_F(T8519FourOneCardLoopAndChoicePiecesTest, MostPermanentsCannotCastTheNamedTypes)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Damping"), nullptr);
    Server_Card *leaderSpell = put(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *otherSpell = put(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(leaderSpell, nullptr);
    ASSERT_NE(otherSpell, nullptr);
    EXPECT_FALSE(refusal(players[0], leaderSpell).isEmpty());
    EXPECT_TRUE(refusal(players[1], otherSpell).isEmpty());
}

TEST_F(T8519FourOneCardLoopAndChoicePiecesTest, ATieLeavesTheCastFree)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Damping"), nullptr);
    ASSERT_NE(put(players[1], "Test Bear"), nullptr); // 1-1: a tie
    Server_Card *spell = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    EXPECT_TRUE(refusal(players[0], spell).isEmpty());
}

TEST_F(T8519FourOneCardLoopAndChoicePiecesTest, AutomationOffNeverRestricts)
{
    startGame(false);
    ASSERT_NE(put(players[0], "Test Damping"), nullptr);
    Server_Card *spell = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(serverrules::maxLandPlays(game, players[0]->getPlayerId()), 1);
    EXPECT_TRUE(refusal(players[0], spell).isEmpty());
}

} // namespace
