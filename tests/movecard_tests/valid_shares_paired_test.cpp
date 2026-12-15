/** @file valid_shares_paired_test.cpp
 *  @brief E3: shares<Attr>, ChosenMode and Paired: E3: shares<Attr>, ChosenMode and Paired
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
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
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"wolf", "Name:Test Wolf\nManaCost:1 G\nTypes:Creature Wolf\nPT:2/2\n"},
    {"cub", "Name:Test Cub\nManaCost:1 G\nTypes:Creature Bear\nPT:1/1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Wolf", "main");
        deck.addCard("Test Cub", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ValidSharesPairedTest : public ::testing::Test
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

TEST_F(ValidSharesPairedTest, SharesNameWithChosenCard)
{
    startGame();
    Server_Card *source = put(players[0], "Test Wolf");
    Server_Card *kept = put(players[0], "Test Bear");
    Server_Card *twin = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Cub");
    ASSERT_TRUE(source && kept && twin && other);
    source->setChosenCards({kept});
    const rules::CardScriptLibrary &lib = server.library;
    const rules::ValidSelector in = rules::ValidSelector::parse("Creature.sharesNameWith ChosenCard");
    const rules::ValidSelector out = rules::ValidSelector::parse("Creature.doesNotShareNameWith ChosenCard");
    ASSERT_TRUE(in.isSupported());
    EXPECT_EQ(in.matches(serverrules::factsOf(lib, twin, true, false, false, source)), rules::Match::Yes);
    EXPECT_EQ(in.matches(serverrules::factsOf(lib, other, true, false, false, source)), rules::Match::No);
    EXPECT_EQ(out.matches(serverrules::factsOf(lib, other, true, false, false, source)), rules::Match::Yes);
    // no source: the reference is not supplied, so the answer is Unknown (the ability stays manual)
    EXPECT_EQ(in.matches(serverrules::factsOf(lib, twin, true, false, false, nullptr)), rules::Match::Unknown);
    // clearing the chosen cards: nothing shares a name with nothing
    source->setChosenCards({});
    EXPECT_EQ(in.matches(serverrules::factsOf(lib, twin, true, false, false, source)), rules::Match::No);
}

TEST_F(ValidSharesPairedTest, SharesCreatureTypeWithChosenCardAndImprinted)
{
    startGame();
    Server_Card *source = put(players[0], "Test Wolf");
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *cub = put(players[0], "Test Cub");
    Server_Card *wolf = put(players[0], "Test Wolf");
    ASSERT_TRUE(source && bear && cub && wolf);
    source->setChosenCards({bear});
    const rules::CardScriptLibrary &lib = server.library;
    const rules::ValidSelector chosen = rules::ValidSelector::parse("Creature.sharesCreatureTypeWith ChosenCard");
    ASSERT_TRUE(chosen.isSupported());
    EXPECT_EQ(chosen.matches(serverrules::factsOf(lib, cub, true, false, false, source)), rules::Match::Yes);
    EXPECT_EQ(chosen.matches(serverrules::factsOf(lib, wolf, true, false, false, source)), rules::Match::No);

    const rules::ValidSelector imprinted = rules::ValidSelector::parse("Creature.sharesNameWith Imprinted");
    const rules::ValidSelector imprintedType = rules::ValidSelector::parse("Creature.sharesCreatureTypeWith Imprinted");
    ASSERT_TRUE(imprinted.isSupported());
    ASSERT_TRUE(imprintedType.isSupported());
    source->setImprintedCards({wolf});
    EXPECT_EQ(imprinted.matches(serverrules::factsOf(lib, wolf, true, false, false, source)), rules::Match::Yes);
    EXPECT_EQ(imprinted.matches(serverrules::factsOf(lib, cub, true, false, false, source)), rules::Match::No);
    EXPECT_EQ(imprintedType.matches(serverrules::factsOf(lib, cub, true, false, false, source)), rules::Match::No);
}

TEST_F(ValidSharesPairedTest, SharesWithTargetedAndTriggeredCardReadTheScope)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *cub = put(players[0], "Test Cub");
    Server_Card *wolf = put(players[0], "Test Wolf");
    ASSERT_TRUE(bear && cub && wolf);
    const rules::CardScriptLibrary &lib = server.library;
    const rules::ValidSelector name = rules::ValidSelector::parse("Creature.sharesNameWith Targeted");
    const rules::ValidSelector type = rules::ValidSelector::parse("Creature.sharesCreatureTypeWith TriggeredCard");
    const rules::ValidSelector cardType = rules::ValidSelector::parse("Card.sharesCardTypeWith Targeted");
    ASSERT_TRUE(name.isSupported());
    ASSERT_TRUE(type.isSupported());
    ASSERT_TRUE(cardType.isSupported());
    // no scope: unknown, so the ability stays manual
    EXPECT_EQ(name.matches(serverrules::factsOf(lib, bear, true)), rules::Match::Unknown);
    EXPECT_EQ(type.matches(serverrules::factsOf(lib, bear, true)), rules::Match::Unknown);
    {
        serverrules::RefCardsScope scope(bear, true, cub, true);
        EXPECT_EQ(name.matches(serverrules::factsOf(lib, bear, true)), rules::Match::Yes);
        EXPECT_EQ(name.matches(serverrules::factsOf(lib, wolf, true)), rules::Match::No);
        EXPECT_EQ(type.matches(serverrules::factsOf(lib, bear, true)), rules::Match::Yes);
        EXPECT_EQ(type.matches(serverrules::factsOf(lib, wolf, true)), rules::Match::No);
        EXPECT_EQ(cardType.matches(serverrules::factsOf(lib, wolf, true)), rules::Match::Yes);
    }
    EXPECT_EQ(name.matches(serverrules::factsOf(lib, bear, true)), rules::Match::Unknown);
}

TEST_F(ValidSharesPairedTest, PairedAndChosenModeStayRefused)
{
    // No pair state or recorded mode choice exists on the server, so these stay manual.
    EXPECT_FALSE(rules::ValidSelector::parse("Creature.Paired").isSupported());
    EXPECT_FALSE(rules::ValidSelector::parse("Creature.PairedWith").isSupported());
    EXPECT_FALSE(rules::ValidSelector::parse("Card.ChosenMode").isSupported());
}

} // namespace
