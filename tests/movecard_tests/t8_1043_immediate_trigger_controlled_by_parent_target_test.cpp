/** @file t8_1043_immediate_trigger_controlled_by_parent_target_test.cpp
 *  @brief t8-1043: ImmediateTrigger gated on `Card.ControlledBy ParentTarget` after a GainControl link (Yes Man,
 *         Personal Securitron). Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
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
    {"robot", "Name:Test Robot\nManaCost:2 W\nTypes:Legendary Artifact Creature Robot\nPT:2/2\n"
              "A:AB$ GainControl | Cost$ T | Defined$ Self | ValidTgts$ Opponent | SubAbility$ DBImmediateTrigger | "
              "SpellDescription$ Target opponent gains control of CARDNAME. When they do, you draw two cards and put a "
              "quest counter on it.\n"
              "SVar:DBImmediateTrigger:DB$ ImmediateTrigger | ConditionDefined$ Self | "
              "ConditionPresent$ Card.ControlledBy ParentTarget | Execute$ DBDraw\n"
              "SVar:DBDraw:DB$ Draw | NumCards$ 2 | SubAbility$ DBCounter\n"
              "SVar:DBCounter:DB$ PutCounter | Defined$ Self | CounterType$ QUEST | CounterNum$ 1\n"},
    // Another control-reading gate (a compare beside it) is not the deferred shape and stays refused.
    {"robot2", "Name:Test Robot Two\nManaCost:2 W\nTypes:Legendary Artifact Creature Robot\nPT:2/2\n"
               "A:AB$ GainControl | Cost$ T | Defined$ Self | ValidTgts$ Opponent | SubAbility$ DBImmediateTrigger | "
               "SpellDescription$ Target opponent gains control of CARDNAME.\n"
               "SVar:DBImmediateTrigger:DB$ ImmediateTrigger | ConditionDefined$ Self | "
               "ConditionPresent$ Card.ControlledBy ParentTarget | ConditionCompare$ GE1 | Execute$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | NumCards$ 2\n"},
    // The parent link targets a card, not a player: the deferred controller would be a pre-link zone owner. Refused.
    {"robot3", "Name:Test Robot Three\nManaCost:2 W\nTypes:Legendary Artifact Creature Robot\nPT:2/2\n"
               "A:AB$ GainControl | Cost$ T | ValidTgts$ Creature.Other | SubAbility$ DBImmediateTrigger | "
               "SpellDescription$ Gain control.\n"
               "SVar:DBImmediateTrigger:DB$ ImmediateTrigger | ConditionDefined$ Self | "
               "ConditionPresent$ Card.ControlledBy ParentTarget | Execute$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | NumCards$ 2\n"},
    // The IsPresent spelling of the same control read is judged at plan time, so it stays refused too.
    {"robot4", "Name:Test Robot Four\nManaCost:2 W\nTypes:Legendary Artifact Creature Robot\nPT:2/2\n"
               "A:AB$ GainControl | Cost$ T | Defined$ Self | ValidTgts$ Opponent | SubAbility$ DBImmediateTrigger | "
               "SpellDescription$ Target opponent gains control of CARDNAME.\n"
               "SVar:DBImmediateTrigger:DB$ ImmediateTrigger | IsPresent$ Card.ControlledBy ParentTarget | "
               "PresentDefined$ Self | Execute$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | NumCards$ 2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Robot Two", "main");
    deck.addCard("Test Robot Three", "main");
    deck.addCard("Test Robot Four", "main");
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 5; ++i) {
        deck.addCard("Test Robot", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T81043ImmediateTriggerControlledByParentTargetTest : public ::testing::Test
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

    /// Activates the robot's ability, aims it at @p target player (or nobody when null), and resolves it.
    static Response::ResponseCode
    activate(Server_Player *player, Server_Card *source, Server_Player *target, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        if (code != Response::RespOk) {
            return code;
        }
        Server_Card *token = player->getZones().value(ZoneNames::STACK)->getCards().last();
        if (target) {
            Command_CreateArrow arrow;
            arrow.set_start_player_id(player->getPlayerId());
            arrow.set_start_zone(ZoneNames::STACK);
            arrow.set_start_card_id(token->getId());
            arrow.set_target_player_id(target->getPlayerId());
            EXPECT_EQ(player->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
        }
        return resolve(player, token, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(T81043ImmediateTriggerControlledByParentTargetTest, GainControlThenReflexiveDrawAndCounter)
{
    startGame();
    Server_Card *robot = put(players[0], "Test Robot");
    ASSERT_NE(robot, nullptr);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], robot, players[1], ges), Response::RespOk);
    // Control moved to the opponent and the "when they do" offer is on the activator's stack.
    EXPECT_TRUE(zone(players[1], ZoneNames::TABLE)->getCards().contains(robot));
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().contains(robot));
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);
    Server_Card *offer = zone(players[0], ZoneNames::STACK)->getCards().first();
    GameEventStorage offerGes;
    ASSERT_EQ(resolve(players[0], offer, offerGes), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 2);
    EXPECT_EQ(robot->getCounter(robot->counterIdForType(QStringLiteral("QUEST"))), 1);

    GameEventStorage undoOfferGes;
    ASSERT_EQ(undoResolve(players[0], undoOfferGes), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(robot->getCounter(robot->counterIdForType(QStringLiteral("QUEST"))), 0);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(robot));
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(robot->getCounter(robot->counterIdForType(QStringLiteral("QUEST"))), 0);
}

TEST_F(T81043ImmediateTriggerControlledByParentTargetTest, SourceGoneBeforeResolveOffersNothing)
{
    startGame();
    Server_Card *robot = put(players[0], "Test Robot");
    ASSERT_NE(robot, nullptr);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    Command_ActivateAbility cmd;
    cmd.set_card_id(robot->getId());
    cmd.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(token->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    // The robot leaves before the ability resolves: nobody gains control, so no "when they do" trigger.
    CardToMove move;
    move.set_card_id(robot->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(players[0]->moveCard(moveGes, zone(players[0], ZoneNames::TABLE), {&move},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    GameEventStorage resolveGes;
    (void)resolve(players[0], token, resolveGes);
    for (const auto *item : resolveGes.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            EXPECT_NE(event.GetExtension(Event_GameLogNotice::ext).notice_type(), Event_GameLogNotice::TRIGGER_OFFERED);
        }
    }
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

TEST_F(T81043ImmediateTriggerControlledByParentTargetTest, OtherControlReadingGateStaysRefused)
{
    startGame();
    Server_Card *robot = put(players[0], "Test Robot Two");
    ASSERT_NE(robot, nullptr);
    GameEventStorage ges;
    EXPECT_NE(activate(players[0], robot, players[1], ges), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(robot));
}

TEST_F(T81043ImmediateTriggerControlledByParentTargetTest, IsPresentControlReadStaysRefused)
{
    startGame();
    Server_Card *robot = put(players[0], "Test Robot Four");
    ASSERT_NE(robot, nullptr);
    GameEventStorage ges;
    EXPECT_NE(activate(players[0], robot, players[1], ges), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(robot));
    bool recorded = false;
    QStringList seen;
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        seen << gap.code + QStringLiteral(": ") + gap.detail;
        recorded = recorded || (gap.card == robot->getName() &&
                                (gap.code + gap.detail).contains(QStringLiteral("ImmediateTrigger.IsPresent")));
    }
    EXPECT_TRUE(recorded) << seen.join(QStringLiteral(" | ")).toStdString();
}

TEST_F(T81043ImmediateTriggerControlledByParentTargetTest, CardTargetedParentLinkStaysRefused)
{
    startGame();
    Server_Card *robot = put(players[0], "Test Robot Three");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(robot, nullptr);
    ASSERT_NE(bear, nullptr);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    Command_ActivateAbility cmd;
    cmd.set_card_id(robot->getId());
    cmd.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(token->getId());
    arrow.set_target_player_id(players[0]->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(bear->getId());
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
    GameEventStorage resolveGes;
    (void)resolve(players[0], token, resolveGes);
    for (const auto *item : resolveGes.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            EXPECT_NE(event.GetExtension(Event_GameLogNotice::ext).notice_type(), Event_GameLogNotice::TRIGGER_OFFERED);
        }
    }
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(robot));
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

} // namespace
