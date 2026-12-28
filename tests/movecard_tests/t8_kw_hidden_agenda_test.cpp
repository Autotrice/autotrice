/** @file t8_kw_hidden_agenda_test.cpp
 *  @brief Hidden agenda / Double agenda: the conspiracy starts in the command zone with a secret name.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_move_card_struct.h"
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/keyword_automation.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The server code links against one shared RNG handle (the deck is shuffled when the game starts).
RNG_Abstract *rng = nullptr;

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    {"favor", "Name:Brago's Favor\nManaCost:no cost\nTypes:Conspiracy\nK:Hidden agenda\n"
              "S:Mode$ ReduceCost | ValidCard$ Card.NamedCard | EffectZone$ Command | Type$ Spell | Activator$ You | "
              "Amount$ 1\n"},
    {"double", "Name:Double Plot\nManaCost:no cost\nTypes:Conspiracy\nK:Double agenda\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Brago's Favor", "main");
    deck.addCard("Double Plot", "main");
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Elf", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AgendaTest : public ::testing::Test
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static Server_Card *find(Server_Player *player, const char *zoneName, const QString &name)
    {
        Server_CardZone *z = zone(player, zoneName);
        if (!z) {
            return nullptr;
        }
        for (Server_Card *card : z->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    }
};

} // namespace

TEST_F(AgendaTest, AgendaCardsStartInTheCommandZoneNotTheDeck)
{
    startGame();
    for (auto *p : players) {
        EXPECT_NE(find(p, ZoneNames::COMMAND, "Brago's Favor"), nullptr);
        EXPECT_NE(find(p, ZoneNames::COMMAND, "Double Plot"), nullptr);
        EXPECT_EQ(find(p, ZoneNames::DECK, "Brago's Favor"), nullptr);
        EXPECT_EQ(find(p, ZoneNames::HAND, "Brago's Favor"), nullptr);
    }
}

TEST_F(AgendaTest, HiddenAgendaStoresASecretNameAndDoubleAgendaTwo)
{
    startGame();
    Server_Card *favor = find(players[0], ZoneNames::COMMAND, "Brago's Favor");
    Server_Card *dbl = find(players[0], ZoneNames::COMMAND, "Double Plot");
    ASSERT_NE(favor, nullptr);
    ASSERT_NE(dbl, nullptr);
    EXPECT_EQ(favor->getChosenName(), QStringLiteral("Test Bear"));
    EXPECT_EQ(favor->getChosenNames().size(), 1);
    EXPECT_EQ(dbl->getChosenNames(), (QStringList{"Test Bear", "Test Elf"}));
    EXPECT_TRUE(favor->getChosenNameSecret());
}

TEST_F(AgendaTest, TheNameIsNotSentToThePlayers)
{
    startGame();
    Server_Card *favor = find(players[0], ZoneNames::COMMAND, "Brago's Favor");
    ASSERT_NE(favor, nullptr);
    ServerInfo_Card info;
    favor->getInfo(&info, true);
    EXPECT_TRUE(info.chosen().empty()) << info.chosen();
}

TEST_F(AgendaTest, TheConspiracyStartsFaceDownSoOpponentsNeverSeeItsName)
{
    startGame();
    for (const char *name : {"Brago's Favor", "Double Plot"}) {
        Server_Card *card = find(players[0], ZoneNames::COMMAND, name);
        ASSERT_NE(card, nullptr);
        EXPECT_TRUE(card->getFaceDown());
        ServerInfo_Card info;
        card->getInfo(&info, false);
        EXPECT_TRUE(info.face_down());
        EXPECT_TRUE(info.name().empty()) << info.name();
    }
}

TEST(AgendaKeyword, RowsAreNoLongerPlainManual)
{
    int seen = 0;
    for (const rules::KeywordAutomation &row : rules::keywordAutomationTable()) {
        if (row.family == QLatin1String("Hidden agenda") || row.family == QLatin1String("Double agenda")) {
            EXPECT_NE(row.kind, rules::KeywordKind::Manual) << row.family.toStdString();
            ++seen;
        }
    }
    EXPECT_EQ(seen, 2);
}
