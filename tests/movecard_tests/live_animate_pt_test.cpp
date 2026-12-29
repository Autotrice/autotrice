/** @file live_animate_pt_test.cpp
 *  @brief A6: Live power and toughness on animated permanents: A6: Live power and toughness on animated permanents
 *         Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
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
    {"tomb", "Name:Test Tomb\nTypes:Land\n"
             "A:AB$ Animate | Cost$ 0 | Defined$ Self | Types$ Creature | staticAbilities$ StTomb\n"
             "SVar:StTomb:Mode$ Continuous | AffectedDefined$ Self | EffectZone$ Battlefield | SetPower$ X | "
             "SetToughness$ X\n"
             "SVar:X:Count$ValidGraveyard Creature.YouOwn\n"},
    {"dream", "Name:Test Dream\nManaCost:1 G\nTypes:Instant\n"
              "A:SP$ Animate | ValidTgts$ Land | Types$ Creature | Duration$ Permanent | staticAbilities$ StDream\n"
              "SVar:StDream:Mode$ Continuous | EffectZone$ All | CharacteristicDefining$ True | SetPower$ X | "
              "SetToughness$ X\n"
              "SVar:X:Count$Valid Land.YouCtrl\n"},
    {"bless", "Name:Test Bless\nManaCost:1 G\nTypes:Instant\n"
              "A:SP$ Animate | ValidTgts$ Creature | Power$ 5 | Toughness$ 5\n"},
    {"meadow", "Name:Test Meadow\nTypes:Land\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Tomb", "Test Dream", "Test Bless"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 27; ++i) {
        deck.addCard(i % 3 == 0 ? "Test Meadow" : "Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LiveAnimatePtTest : public ::testing::Test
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Activates ability @p index of @p card and resolves the token it puts on the stack.
    Response::ResponseCode
    activateAndResolve(Server_Player *player, Server_Card *card, int index, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        if (code != Response::RespOk) {
            return code;
        }
        return resolve(player, player->getZones().value(ZoneNames::STACK)->getCards().last(), ges);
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

TEST_F(LiveAnimatePtTest, TombFollowsTheGraveyardAndEndsWithTheTurn)
{
    startGame();
    Server_Card *tomb = put(players[0], "Test Tomb");
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(players[0], tomb, 0, ges), Response::RespOk) << noticeText(ges).toStdString();
    ASSERT_EQ(game->getEotBuffs().size(), 1);
    game->recomputeStatics(ges);
    EXPECT_EQ(tomb->getPT(), QString("1/1"));
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    game->recomputeStatics(ges);
    EXPECT_EQ(tomb->getPT(), QString("3/3")); // follows the board, not the number worked out at resolve
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    game->recomputeStatics(ges);
    EXPECT_EQ(tomb->getPT(), QString("4/4"));
    game->setActivePlayer(1); // the animation lapses at end of turn
    game->recomputeStatics(ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(tomb->getPT().isEmpty());
}

TEST_F(LiveAnimatePtTest, UndoResolveRemovesTheLiveAnimation)
{
    startGame();
    Server_Card *tomb = put(players[0], "Test Tomb");
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(activateAndResolve(players[0], tomb, 0, ges), Response::RespOk);
    game->recomputeStatics(ges);
    EXPECT_EQ(tomb->getPT(), QString("1/1"));
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    game->recomputeStatics(undoGes);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(tomb->getPT().isEmpty());
}

TEST_F(LiveAnimatePtTest, CharacteristicDefiningCountFollowsLandsAndYieldsToABaseSetter)
{
    startGame();
    Server_Card *land = put(players[0], "Test Meadow");
    Server_Card *dream = put(players[0], "Test Dream", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], dream, land), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], dream, ges), Response::RespOk) << noticeText(ges).toStdString();
    game->recomputeStatics(ges);
    EXPECT_EQ(land->getPT(), QString("1/1"));
    put(players[0], "Test Meadow");
    game->recomputeStatics(ges);
    EXPECT_EQ(land->getPT(), QString("2/2"));
    // a base P/T set by another effect (layer 7b) beats the characteristic-defining count (layer 7a)
    Server_Card *bless = put(players[0], "Test Bless", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bless, land), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], bless, ges2), Response::RespOk) << noticeText(ges2).toStdString();
    game->recomputeStatics(ges2);
    EXPECT_EQ(land->getPT(), QString("5/5"));
    // the permanent animation outlasts the turn
    game->setActivePlayer(1);
    game->recomputeStatics(ges2);
    EXPECT_EQ(land->getPT(), QString("2/2"));
    // and leaves with the permanent
    EXPECT_EQ(undoResolve(players[0], ges2), Response::RespOk);
}

TEST_F(LiveAnimatePtTest, AutomationOffLeavesTheLandAlone)
{
    startGame(false, false);
    Server_Card *tomb = put(players[0], "Test Tomb");
    put(players[0], "Test Bear", ZoneNames::GRAVE);
    GameEventStorage ges;
    activateAndResolve(players[0], tomb, 0, ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    EXPECT_TRUE(tomb->getPT().isEmpty());
}

} // namespace
