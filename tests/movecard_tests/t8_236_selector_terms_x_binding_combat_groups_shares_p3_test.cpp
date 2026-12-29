/** @file t8_236_selector_terms_x_binding_combat_groups_shares_p3_test.cpp
 *  @brief t8-236 part 3: `SharesColorWith TopOfLibrary` reads the colours of the live top card for a
 *  continuous static. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class LowestRng : public RNG_Abstract
{
public:
    unsigned int rand(int min, int) override
    {
        return static_cast<unsigned int>(min);
    }
};

class QuietUserInterface : public Server_AbstractUserInterface
{
public:
    QuietUserInterface(Server *_server, const ServerInfo_User &_userInfo) : Server_AbstractUserInterface(_server)
    {
        setUserInfo(_userInfo);
    }
    int getLastCommandTime() const override
    {
        return 0;
    }
    bool addSaidMessageSize(int) override
    {
        return true;
    }
    void sendProtocolItem(const Response &) override
    {
    }
    void sendProtocolItem(const SessionEvent &) override
    {
    }
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

// The real Crown of Convergence shape: creatures you control that share a colour with your library's top card.
const char *kCrown = "Name:Test Crown\nManaCost:2\nTypes:Artifact\n"
                     "S:Mode$ Continuous | Affected$ Creature.YouCtrl+SharesColorWith TopOfLibrary | AddPower$ 1 | "
                     "AddToughness$ 1\n";
const char *kWhiteBear = "Name:Test Bear\nManaCost:W\nTypes:Creature Bear\nPT:2/2\n";
const char *kBlackShade = "Name:Test Shade\nManaCost:1 B\nTypes:Creature Shade\nPT:2/2\n";
const char *kWhiteAngel = "Name:Test Angel\nManaCost:3 W\nTypes:Creature Angel\nPT:3/3\n";
const char *kGreenElf = "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n";
const char *kFiller = "Name:Test Filler\nManaCost:1\nTypes:Artifact\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Crown", "Test Bear", "Test Shade", "Test Angel", "Test Elf"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Filler", "main");
    }
    return deck.writeToString_Native().toStdString();
}

} // namespace

class T8_236SelectorSharesP3Test : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("crown", kCrown);
        server.library.addScript("bear", kWhiteBear);
        server.library.addScript("shade", kBlackShade);
        server.library.addScript("angel", kWhiteAngel);
        server.library.addScript("elf", kGreenElf);
        server.library.addScript("filler", kFiller);
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
                          .gameTypes = QList<int>(),
                          .onlyBuddies = false,
                          .onlyRegistered = false,
                          .spectatorsAllowed = false,
                          .spectatorsNeedPassword = false,
                          .spectatorsCanTalk = false,
                          .spectatorsSeeEverything = false,
                          .startingLifeTotal = 40,
                          .shareDecklistsOnLoad = false,
                          .shufflePlayers = false,
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(makeDeck());
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    /// Moves the first card called @p name from the library to @p to and returns it.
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

    /// Moves every library card whose name is not in @p keep to the graveyard, so @p keep is what the top reads.
    static void emptyLibraryExcept(Server_Player *player, const QStringList &keep)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *grave = player->getZones().value(ZoneNames::GRAVE);
        const QList<Server_Card *> cards = deck->getCards();
        int index = 0;
        for (Server_Card *card : cards) {
            if (keep.contains(card->getName())) {
                ++index;
                continue;
            }
            CardToMove move;
            move.set_card_id(index);
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, deck, {&move}, grave, 0, 0), Response::RespOk);
        }
    }

    void recompute()
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }
};

// The white top card gives the white creature +1/+1; the black one shares no colour with it.
TEST_F(T8_236SelectorSharesP3Test, TopOfLibrarySharesAColour)
{
    startGame();
    put(players[0], QStringLiteral("Test Crown"), ZoneNames::TABLE);
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *shade = put(players[0], QStringLiteral("Test Shade"), ZoneNames::TABLE);
    ASSERT_TRUE(bear && shade);
    emptyLibraryExcept(players[0], {QStringLiteral("Test Angel")});
    recompute();
    EXPECT_EQ(bear->getPT(), QStringLiteral("3/3"));
    EXPECT_EQ(shade->getPT(), QStringLiteral("2/2"));
}

// A green top card shares no colour with either creature.
TEST_F(T8_236SelectorSharesP3Test, TopOfLibraryWithoutASharedColour)
{
    startGame();
    put(players[0], QStringLiteral("Test Crown"), ZoneNames::TABLE);
    Server_Card *bear = put(players[0], QStringLiteral("Test Bear"), ZoneNames::TABLE);
    Server_Card *shade = put(players[0], QStringLiteral("Test Shade"), ZoneNames::TABLE);
    ASSERT_TRUE(bear && shade);
    emptyLibraryExcept(players[0], {QStringLiteral("Test Elf")});
    recompute();
    EXPECT_EQ(bear->getPT(), QStringLiteral("2/2"));
    EXPECT_EQ(shade->getPT(), QStringLiteral("2/2"));
}

int main(int argc, char **argv)
{
    ::testing::InitGoogleTest(&argc, argv);
    return RUN_ALL_TESTS();
}
