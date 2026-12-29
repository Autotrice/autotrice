/** @file t8_143_selector_relations_to_the_triggered_player_opp_test.cpp
 *  @brief t8-143 selectors compare with the triggered player: Player.OpponentOf
 * TriggeredPlayer+withMore...ThanTriggeredPlayer is picked against the trigger's player. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/rules/player_spec.h>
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
    {"field", "Name:Test Field\nManaCost:no cost\nTypes:Land\n"},
    {"moon", "Name:Test Moon\nManaCost:no cost\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Land | AddType$ Creature\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Field", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Moon", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8143SelectorRelationsToTheTriggeredPlayerOppTest : public ::testing::Test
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

TEST_F(T8143SelectorRelationsToTheTriggeredPlayerOppTest, ComparedCreatureCountsReadTheBoard)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Bear"), nullptr);
    ASSERT_NE(put(players[1], "Test Bear"), nullptr);
    ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    using C = rules::PlayerSpec::CompareCount;
    const auto more = serverrules::playerCompareHolds(server.library, C::Creatures, false, players[1], players[0]);
    ASSERT_TRUE(more.has_value());
    EXPECT_TRUE(*more);
    const auto fewer = serverrules::playerCompareHolds(server.library, C::Creatures, true, players[0], players[1]);
    ASSERT_TRUE(fewer.has_value());
    EXPECT_TRUE(*fewer);
    const auto notMore = serverrules::playerCompareHolds(server.library, C::Creatures, false, players[0], players[1]);
    ASSERT_TRUE(notMore.has_value());
    EXPECT_FALSE(*notMore);
    // Equal counts are neither more nor fewer.
    const auto self = serverrules::playerCompareHolds(server.library, C::Creatures, false, players[0], players[0]);
    ASSERT_TRUE(self.has_value());
    EXPECT_FALSE(*self);
}

TEST_F(T8143SelectorRelationsToTheTriggeredPlayerOppTest, ComparedLandLifeAndHandCounts)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Field"), nullptr);
    ASSERT_NE(put(players[1], "Test Field"), nullptr);
    ASSERT_NE(put(players[0], "Test Field"), nullptr);
    using C = rules::PlayerSpec::CompareCount;
    const auto lands = serverrules::playerCompareHolds(server.library, C::Lands, false, players[1], players[0]);
    ASSERT_TRUE(lands.has_value());
    EXPECT_TRUE(*lands);

    ASSERT_TRUE(players[1]->getCounters().value(Server_Player::LIFE_COUNTER_ID)->setCount(45));
    const auto life = serverrules::playerCompareHolds(server.library, C::Life, false, players[1], players[0]);
    ASSERT_TRUE(life.has_value());
    EXPECT_TRUE(*life);
    const auto fewerLife = serverrules::playerCompareHolds(server.library, C::Life, true, players[0], players[1]);
    ASSERT_TRUE(fewerLife.has_value());
    EXPECT_TRUE(*fewerLife);

    // Player 0 holds two cards, player 1 one.
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::HAND), nullptr);
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::HAND), nullptr);
    ASSERT_NE(put(players[1], "Test Bear", ZoneNames::HAND), nullptr);
    const auto hand = serverrules::playerCompareHolds(server.library, C::CardsInHand, false, players[0], players[1]);
    ASSERT_TRUE(hand.has_value());
    EXPECT_TRUE(*hand);
}

TEST_F(T8143SelectorRelationsToTheTriggeredPlayerOppTest, ComparedCreatureCardsInYardCountsOnlyCreatures)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Bear", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(put(players[1], "Test Bear", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(put(players[0], "Test Field", ZoneNames::GRAVE), nullptr); // a land is not a creature card
    using C = rules::PlayerSpec::CompareCount;
    const auto more =
        serverrules::playerCompareHolds(server.library, C::CreatureCardsInYard, false, players[1], players[0]);
    ASSERT_TRUE(more.has_value());
    EXPECT_TRUE(*more);
    const auto fewer =
        serverrules::playerCompareHolds(server.library, C::CreatureCardsInYard, true, players[0], players[1]);
    ASSERT_TRUE(fewer.has_value());
    EXPECT_TRUE(*fewer);
}

TEST_F(T8143SelectorRelationsToTheTriggeredPlayerOppTest, TypeChangingStaticKeepsCountsUnknown)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Moon"), nullptr);
    // A static may turn lands into creatures: no type count is trustworthy, so the restriction is Unknown, never a
    // silent No.
    EXPECT_FALSE(serverrules::playerCompareHolds(server.library, rules::PlayerSpec::CompareCount::Lands, false,
                                                 players[1], players[0])
                     .has_value());
}

} // namespace
