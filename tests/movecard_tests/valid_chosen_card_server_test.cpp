/** @file valid_chosen_card_server_test.cpp
 *  @brief Valid selector property ChosenCard: Valid selector property ChosenCard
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
#include <libcockatrice/protocol/pb/command_undo_draw.pb.h>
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

class ValidChosenCardServerTest : public ::testing::Test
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

TEST_F(ValidChosenCardServerTest, FactsOfReadsTheSourcesChosenCards)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *kept = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    ASSERT_NE(source, nullptr);
    ASSERT_NE(kept, nullptr);
    ASSERT_NE(other, nullptr);
    source->setChosenCards({kept});

    const rules::CardScriptLibrary &lib = server.library;
    const rules::ValidSelector in = rules::ValidSelector::parse("Creature.ChosenCard");
    const rules::ValidSelector out = rules::ValidSelector::parse("Creature.!ChosenCard");
    EXPECT_EQ(in.matches(serverrules::factsOf(lib, kept, true, false, false, source)), rules::Match::Yes);
    EXPECT_EQ(in.matches(serverrules::factsOf(lib, other, true, false, false, source)), rules::Match::No);
    EXPECT_EQ(out.matches(serverrules::factsOf(lib, kept, true, false, false, source)), rules::Match::No);
    EXPECT_EQ(out.matches(serverrules::factsOf(lib, other, true, false, false, source)), rules::Match::Yes);
    EXPECT_EQ(in.matches(serverrules::factsOf(lib, kept, true, false, false, nullptr)), rules::Match::Unknown);
}

TEST_F(ValidChosenCardServerTest, ClearingChosenCardsStopsMatching)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *kept = put(players[0], "Test Bear");
    source->setChosenCards({kept});
    source->setChosenCards({});
    const rules::ValidSelector in = rules::ValidSelector::parse("Creature.ChosenCard");
    EXPECT_EQ(in.matches(serverrules::factsOf(server.library, kept, true, false, false, source)), rules::Match::No);
}

TEST_F(ValidChosenCardServerTest, NonChosenCardReadsTheSourcesChosenCards)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear");
    Server_Card *kept = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    source->setChosenCards({kept});
    const rules::ValidSelector sel = rules::ValidSelector::parse("Creature.nonChosenCard");
    EXPECT_EQ(sel.matches(serverrules::factsOf(server.library, kept, true, false, false, source)), rules::Match::No);
    EXPECT_EQ(sel.matches(serverrules::factsOf(server.library, other, true, false, false, source)), rules::Match::Yes);
    EXPECT_EQ(sel.matches(serverrules::factsOf(server.library, other, true, false, false, nullptr)),
              rules::Match::Unknown);
}

TEST_F(ValidChosenCardServerTest, DrawnThisTurnFollowsTheDrawAndItsUndo)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    const rules::ValidSelector sel = rules::ValidSelector::parse("Card.YouOwn+DrawnThisTurn");
    auto drawn = [&](Server_Card *card) {
        rules::CardFacts facts = serverrules::factsOf(server.library, card, true);
        facts.ownerKnown = true;
        facts.youOwn = true;
        return sel.matches(facts);
    };
    EXPECT_EQ(drawn(bear), rules::Match::No); // put there by a move, not drawn

    GameEventStorage ges;
    const int before = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(players[0]->drawCards(ges, 1), Response::RespOk);
    const QList<Server_Card *> hand = zone(players[0], ZoneNames::HAND)->getCards();
    ASSERT_EQ(hand.size(), before + 1);
    Server_Card *fresh = hand.last();
    EXPECT_EQ(drawn(fresh), rules::Match::Yes);
    EXPECT_EQ(drawn(bear), rules::Match::No);

    // Moving it to the battlefield ends "drawn this turn"; the new object does not match if it comes back.
    CardToMove move;
    move.set_card_id(fresh->getId());
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->moveCard(ges2, zone(players[0], ZoneNames::HAND), {&move}, zone(players[0], ZoneNames::TABLE),
                                   0, 0),
              Response::RespOk);
    EXPECT_EQ(drawn(fresh), rules::Match::No);
}

TEST_F(ValidChosenCardServerTest, UndoDrawClearsTheDrawnMark)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(players[0]->drawCards(ges, 1), Response::RespOk);
    Server_Card *fresh = zone(players[0], ZoneNames::HAND)->getCards().last();
    const quintptr key = reinterpret_cast<quintptr>(fresh);
    ASSERT_TRUE(game->getTurnHistory()->drawnCards.contains(key));
    Command_UndoDraw cmd;
    ResponseContainer rc(0);
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->cmdUndoDraw(cmd, rc, ges2), Response::RespOk);
    EXPECT_FALSE(game->getTurnHistory()->drawnCards.contains(key));
}

} // namespace
