/** @file t8_1051_damagedone_chooseplayer_gaincontrol_test.cpp
 *  @brief t8-1051: DamageDone replacement body ChoosePlayer then GainControl NewController$ ChosenPlayer (Khârn the
 * Betrayer): t8-1051: DamageDone replacement body ChoosePlayer then GainControl NewController$ ChosenPlayer (Khârn the
 * Betrayer) Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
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
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"kharn", "Name:Test Betrayer\nManaCost:2 B\nTypes:Creature Human\nPT:3/3\n"
              "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Pick | "
              "PreventionEffect$ True | AlwaysReplace$ True | Description$ x\n"
              "SVar:Pick:DB$ ChoosePlayer | Choices$ Opponent | SubAbility$ Give\n"
              "SVar:Give:DB$ GainControl | NewController$ ChosenPlayer | SubAbility$ Clear\n"
              "SVar:Clear:DB$ Cleanup | ClearChosenPlayer$ True\n"
              "T:Mode$ ChangesController | ValidCard$ Card.Self | ValidOriginalController$ You | Execute$ TrigDraw | "
              "TriggerZones$ Battlefield\nSVar:TrigDraw:DB$ Draw | NumCards$ 2\n"},
    {"badgive", "Name:Test Giver\nManaCost:2 B\nTypes:Creature Human\nPT:3/3\n"
                "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Card.Self | ReplaceWith$ Give | "
                "PreventionEffect$ True | AlwaysReplace$ True | Description$ x\n"
                "SVar:Give:DB$ GainControl | NewController$ ChosenPlayer\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Betrayer", "main");
        deck.addCard("Test Giver", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T81051DamagedoneChooseplayerGaincontrolTest : public ::testing::Test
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

    /// Casts a Test Bolt from @p caster at @p target and resolves it.
    Response::ResponseCode bolt(Server_Player *caster, Server_Card *target, GameEventStorage &ges)
    {
        Server_Card *spell = put(caster, "Test Bolt", ZoneNames::STACK);
        EXPECT_EQ(arrow(caster, spell, target), Response::RespOk);
        return resolve(caster, spell, ges);
    }

    Response::ResponseCode answerPrompt(Server_Player *player, int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "no pending prompt";
            return Response::RespInvalidCommand;
        }
        EXPECT_EQ(pending->responderId, player->getPlayerId());
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        cmd->add_option(option);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    static int controllerOf(const Server_Card *card)
    {
        return card->getZone()->getPlayer()->getPlayerId();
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

// Khârn shape: damage is prevented, the controller picks an opponent, that opponent gains control.
TEST_F(T81051DamagedoneChooseplayerGaincontrolTest, DamageIsPreventedAndTheChosenOpponentGainsControl)
{
    startGame();
    Server_Card *kharn = put(players[0], "Test Betrayer");
    ASSERT_NE(kharn, nullptr);
    GameEventStorage ges;
    bolt(players[1], kharn, ges);
    ASSERT_NE(game->getPendingResolve(), nullptr) << noticeText(ges).toStdString();
    ASSERT_EQ(answerPrompt(players[0], 1), Response::RespOk); // option 1: the opponent in seat 2
    EXPECT_EQ(kharn->getDamage(), 0);
    EXPECT_EQ(controllerOf(kharn), players[2]->getPlayerId());
    EXPECT_TRUE(zone(players[2], ZoneNames::TABLE)->getCards().contains(kharn));
}

// The pick is the controller's: the other opponent can be chosen too.
TEST_F(T81051DamagedoneChooseplayerGaincontrolTest, TheFirstOpponentCanBeChosenInstead)
{
    startGame();
    Server_Card *kharn = put(players[0], "Test Betrayer");
    ASSERT_NE(kharn, nullptr);
    GameEventStorage ges;
    bolt(players[1], kharn, ges);
    ASSERT_EQ(answerPrompt(players[0], 0), Response::RespOk);
    EXPECT_EQ(kharn->getDamage(), 0);
    EXPECT_EQ(controllerOf(kharn), players[1]->getPlayerId());
}

// Every automated action undoes as one unit: control and the damage prevention are both reverted.
TEST_F(T81051DamagedoneChooseplayerGaincontrolTest, UndoReturnsControlToTheOriginalController)
{
    startGame();
    Server_Card *kharn = put(players[0], "Test Betrayer");
    ASSERT_NE(kharn, nullptr);
    GameEventStorage ges;
    bolt(players[1], kharn, ges);
    ASSERT_EQ(answerPrompt(players[0], 1), Response::RespOk);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[1], undoGes), Response::RespOk);
    EXPECT_EQ(controllerOf(kharn), players[0]->getPlayerId());
    EXPECT_EQ(kharn->getDamage(), 0);
}

// A GainControl naming the chosen player with no ChoosePlayer link before it stays manual: the damage is dealt.
TEST_F(T81051DamagedoneChooseplayerGaincontrolTest, GainControlWithoutAPickIsNotAutomated)
{
    startGame();
    Server_Card *giver = put(players[0], "Test Giver");
    ASSERT_NE(giver, nullptr);
    GameEventStorage ges;
    bolt(players[1], giver, ges);
    EXPECT_EQ(controllerOf(giver), players[0]->getPlayerId());
}

// Automation off: nothing is replaced and nothing is asked.
TEST_F(T81051DamagedoneChooseplayerGaincontrolTest, AutomationOffLeavesTheCardAlone)
{
    startGame(false, false);
    Server_Card *kharn = put(players[0], "Test Betrayer");
    ASSERT_NE(kharn, nullptr);
    GameEventStorage ges;
    bolt(players[1], kharn, ges);
    EXPECT_EQ(controllerOf(kharn), players[0]->getPlayerId());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

} // namespace
