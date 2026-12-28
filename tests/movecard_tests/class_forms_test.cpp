/** @file class_forms_test.cpp
 *  @brief K:Class ClassLevelGained triggers run as LEVEL-counter triggers: fire on the matching level-up only,
 *         undo with the level. Uses made-up scripts only.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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
    {"class", "Name:Test Class\nManaCost:1 G\nTypes:Enchantment Class\n"
              "K:Class:2:1 G:AddTrigger$ Lv2\n"
              "SVar:Lv2:Mode$ ClassLevelGained | ClassLevel$ 2 | ValidCard$ Card.Self | TriggerZones$ Battlefield | "
              "Execute$ Gain | TriggerDescription$ When this Class becomes level 2, gain 3 life.\n"
              "SVar:Gain:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"},
    {"class3", "Name:Test Class Three\nManaCost:1 G\nTypes:Enchantment Class\n"
               "K:Class:2:1 G:AddTrigger$ Lv2\n"
               "K:Class:3:2 G:AddTrigger$ Lv3\n"
               "SVar:Lv2:Mode$ ClassLevelGained | ClassLevel$ 2 | ValidCard$ Card.Self | TriggerZones$ Battlefield | "
               "Execute$ Gain2\n"
               "SVar:Gain2:DB$ GainLife | Defined$ You | LifeAmount$ 2\n"
               "SVar:Lv3:Mode$ ClassLevelGained | ClassLevel$ 3 | ValidCard$ Card.Self | TriggerZones$ Battlefield | "
               "Execute$ Gain3\n"
               "SVar:Gain3:DB$ GainLife | Defined$ You | LifeAmount$ 3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Class", "main");
    deck.addCard("Test Class Three", "main");
    return deck.writeToString_Native().toStdString();
}

class ClassFormsTest : public ::testing::Test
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

    int offers() const
    {
        int n = 0;
        for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
            n += c->isOfferedTrigger() ? 1 : 0;
        }
        return n;
    }

    /// Activates level-up ability @p index on @p card and resolves it; returns the resolved ability card.
    Server_Card *levelUp(Server_Card *card, int index)
    {
        GameCommand activate;
        auto *act = activate.MutableExtension(Command_ActivateAbility::ext);
        act->set_card_id(card->getId());
        act->set_ability_index(index);
        {
            ResponseContainer rc(0);
            GameEventStorage ges;
            EXPECT_EQ(players[0]->processGameCommand(activate, rc, ges), Response::RespOk);
            ges.sendToGame(game);
        }
        Server_Card *ability = zone(players[0], ZoneNames::STACK)->getCards().last();
        GameCommand res;
        res.MutableExtension(Command_ResolveCard::ext)->set_card_id(ability->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->processGameCommand(res, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        return ability;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(ClassFormsTest, LevelGainedTriggerFiresOnLevelUp)
{
    startGame();
    Server_Card *card = put(players[0], "Test Class");
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(offers(), 0);
    levelUp(card, 0);
    EXPECT_EQ(offers(), 1) << "becoming level 2 offers the trigger";
}

TEST_F(ClassFormsTest, EachLevelTriggerFiresOnlyAtItsLevel)
{
    startGame();
    Server_Card *card = put(players[0], "Test Class Three");
    ASSERT_NE(card, nullptr);
    EXPECT_EQ(offers(), 0);
    levelUp(card, 0);
    EXPECT_EQ(offers(), 1) << "level 2 offers only the level 2 trigger";
    levelUp(card, 1);
    EXPECT_EQ(offers(), 2) << "level 3 adds the level 3 trigger and does not re-offer level 2";
}

TEST_F(ClassFormsTest, UndoingLevelUpTakesTheLevelBack)
{
    startGame();
    Server_Card *card = put(players[0], "Test Class Three");
    ASSERT_NE(card, nullptr);
    auto levelCounters = [&]() {
        int n = 0;
        for (int v : card->getCounters()) {
            n += v;
        }
        return n;
    };
    levelUp(card, 0);
    levelUp(card, 1);
    ASSERT_EQ(levelCounters(), 2);
    GameEventStorage ges;
    ASSERT_EQ(undoResolve(players[0], ges), Response::RespOk);
    EXPECT_EQ(levelCounters(), 1) << "undo takes back only the level 3 step";
}

} // namespace
