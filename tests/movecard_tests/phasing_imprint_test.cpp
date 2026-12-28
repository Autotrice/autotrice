/** @file phasing_imprint_test.cpp
 *  @brief Phasing: Imprinted cleanup when a card phases out
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_phasing.h"
#include "game/server_player.h"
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
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

namespace
{

class QuietRng : public RNG_Abstract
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

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class PhasingImprintTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 3; ++i) {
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

    void startGame(bool commander = false, bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 3,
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 3; ++i) {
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
};

TEST_F(PhasingImprintTest, PhasingOutKeepsTheImprint)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_TRUE(bear && kept);
    bear->setImprintedCards({kept});
    ASSERT_EQ(bear->getImprintedCards().size(), 1);

    GameEventStorage ges;
    phasing::phaseOut(ges, bear);
    EXPECT_TRUE(bear->getPhasedOut());
    EXPECT_EQ(bear->getImprintedCards().size(), 1); // CR 702.26d: phasing is not a zone change

    phasing::phaseIn(ges, bear);
    ASSERT_EQ(bear->getImprintedCards().size(), 1); // same object comes back with its imprint
    EXPECT_EQ(bear->getImprintedCards().first(), kept);
}

TEST_F(PhasingImprintTest, PhasingOutKeepsChosenCards)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *picked = put(players[0], "Test Bear");
    ASSERT_TRUE(bear && picked);
    bear->setChosenCards({picked});
    GameEventStorage ges;
    phasing::phaseOut(ges, bear);
    phasing::phaseIn(ges, bear);
    ASSERT_EQ(bear->getChosenCards().size(), 1);
    EXPECT_EQ(bear->getChosenCards().first(), picked);
}

TEST_F(PhasingImprintTest, AttachedCardPhasedOutWithItKeepsItsImprint)
{
    startGame();
    Server_Card *host = put(players[0], "Test Bear");
    Server_Card *aura = put(players[0], "Test Bear");
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_TRUE(host && aura && kept);
    aura->setImprintedCards({kept});
    aura->setParentCard(host);

    GameEventStorage ges;
    phasing::phaseOut(ges, host);
    EXPECT_TRUE(aura->getPhasedOutIndirectly());
    EXPECT_EQ(aura->getImprintedCards().size(), 1);
    phasing::phaseIn(ges, host);
    EXPECT_FALSE(aura->getPhasedOut());
    EXPECT_EQ(aura->getImprintedCards().size(), 1);
}

TEST_F(PhasingImprintTest, PhasedInCardKeepsAnImprintMadeAfterwards)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_TRUE(bear && kept);
    GameEventStorage ges;
    phasing::phaseOut(ges, bear);
    phasing::phaseIn(ges, bear);
    bear->setImprintedCards({kept});
    EXPECT_EQ(bear->getImprintedCards().size(), 1);
}

TEST_F(PhasingImprintTest, OtherCardsImprintIsUntouched)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_TRUE(bear && other && kept);
    other->setImprintedCards({kept});
    GameEventStorage ges;
    phasing::phaseOut(ges, bear);
    EXPECT_EQ(other->getImprintedCards().size(), 1);
}

} // namespace

TEST_F(PhasingImprintTest, PhasingOutKeepsRememberedCardsAndPlayers)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_TRUE(bear && kept);
    bear->setRemembered({kept}, {1}, true);

    GameEventStorage ges;
    phasing::phaseOut(ges, bear);
    EXPECT_EQ(bear->getRememberedCards(), QList<Server_Card *>({kept})); // phasing is not a zone change
    phasing::phaseIn(ges, bear);
    EXPECT_EQ(bear->getRememberedCards(), QList<Server_Card *>({kept}));
    EXPECT_EQ(bear->getRememberedPlayers(), QList<int>({1}));
    EXPECT_TRUE(bear->isRememberedKnown());
}

TEST_F(PhasingImprintTest, AttachedCardPhasedOutWithItKeepsItsRememberedCards)
{
    startGame();
    Server_Card *host = put(players[0], "Test Bear");
    Server_Card *aura = put(players[0], "Test Bear");
    Server_Card *kept = put(players[0], "Test Bear", ZoneNames::EXILE);
    ASSERT_TRUE(host && aura && kept);
    aura->setRemembered({kept}, {}, true);
    aura->setParentCard(host);

    GameEventStorage ges;
    phasing::phaseOut(ges, host);
    ASSERT_TRUE(aura->getPhasedOutIndirectly());
    phasing::phaseIn(ges, host);
    EXPECT_EQ(aura->getRememberedCards(), QList<Server_Card *>({kept}));
    EXPECT_TRUE(aura->isRememberedKnown());
}
