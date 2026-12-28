/** @file commander_pairing_notice_test.cpp
 *  @brief Tests for the COMMANDER_PAIRING notice (CMD-S1b): designating a second commander reports whether the two
 *         may pair. Advisory: the designation stands either way, and games with automation off say nothing.
 *         Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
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
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"leader", "Name:Test Leader\nManaCost:1 W U\nTypes:Legendary Creature Human\nPT:2/2\nK:Partner\n"},
    {"mate", "Name:Test Mate\nManaCost:1 R\nTypes:Legendary Creature Human\nPT:2/2\nK:Partner\n"},
    {"loner", "Name:Test Loner\nManaCost:2 G\nTypes:Legendary Creature Elf\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.setBannerCard(CardRef{"Test Leader"});
    for (const char *name : {"Test Leader", "Test Mate", "Test Loner", "Unscripted"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::COMMANDER_PAIRING) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

class CommanderPairingNoticeTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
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

    void startGame(bool automate)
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
                          .commanderRules = true,
                          .automateCardEffects = automate};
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

    /// Moves the first card called @p name from hand or library into player 0's command zone.
    QList<Event_GameLogNotice> designate(const QString &name)
    {
        Server_Player *player = players[0];
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = player->getZones().value(from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, player->getZones().value(from), {&move},
                                               player->getZones().value(ZoneNames::COMMAND), 0, 0),
                              Response::RespOk);
                    return noticesOf(ges);
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return {};
    }
};

TEST_F(CommanderPairingNoticeTest, TwoPartnersPair)
{
    startGame(true);
    const auto notices = designate("Test Mate");
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 1);
    EXPECT_EQ(notices[0].card_name(), "Test Mate");
    EXPECT_EQ(notices[0].reason(), "Partner");
    EXPECT_EQ(players[0]->getCommanders().size(), 2);
}

TEST_F(CommanderPairingNoticeTest, MismatchIsAdvisoryOnly)
{
    startGame(true);
    const auto notices = designate("Test Loner");
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 0);
    EXPECT_FALSE(notices[0].reason().empty());
    EXPECT_EQ(players[0]->getCommanders().size(), 2); // designation still succeeded
}

TEST_F(CommanderPairingNoticeTest, ThirdCommanderSaysNothing)
{
    startGame(true);
    designate("Test Mate");
    EXPECT_TRUE(designate("Test Loner").isEmpty());
    EXPECT_EQ(players[0]->getCommanders().size(), 3);
}

TEST_F(CommanderPairingNoticeTest, UnknownCardSaysNothing)
{
    startGame(true);
    EXPECT_TRUE(designate("Unscripted").isEmpty());
    EXPECT_EQ(players[0]->getCommanders().size(), 2);
}

TEST_F(CommanderPairingNoticeTest, AutomationOffSaysNothing)
{
    startGame(false);
    EXPECT_TRUE(designate("Test Loner").isEmpty());
    EXPECT_EQ(players[0]->getCommanders().size(), 2);
}

} // namespace
