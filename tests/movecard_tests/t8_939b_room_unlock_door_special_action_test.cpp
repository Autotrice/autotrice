/** @file t8_939b_room_unlock_door_special_action_test.cpp
 *  @brief The client's paid "unlock a door" menu entry: the command it builds opens the Room's locked door on the
 *         server and pays for it, and undo gives the mana back and locks the door again.
 *  @ingroup Tests
 */

#include "../../libcockatrice_game/libcockatrice/game/player/unlock_door_command.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"lobby", "Name:Test Lobby\nManaCost:1 W\nTypes:Enchantment Room\n"
              "T:Mode$ UnlockDoor | ValidPlayer$ You | ValidCard$ Card.Self | ThisDoor$ True | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"
              "AlternateMode:Split\n\nALTERNATE\n\nName:Test Cellar\nManaCost:2 B\nTypes:Enchantment Room\n"
              "T:Mode$ UnlockDoor | ValidPlayer$ You | ValidCard$ Card.Self | ThisDoor$ True | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 2\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ FullyUnlock | ValidCard$ Card.Room | ValidPlayer$ You | Secondary$ True | "
                "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 5\n"},
    {"graveyard", "Name:Test Graveyard\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ FullyUnlock | ValidCard$ Card.Room | ValidPlayer$ You | Secondary$ True | "
                  "TriggerZones$ Graveyard | OptionalDecider$ You | Execute$ TrigLife\n"
                  "SVar:TrigLife:DB$ GainLife | LifeAmount$ 7\n"},
    {"rival", "Name:Test Rival\nManaCost:2\nTypes:Artifact\n"
              "T:Mode$ FullyUnlock | ValidCard$ Card.Room | ValidPlayer$ Opponent | TriggerZones$ Battlefield | "
              "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"key", "Name:Test Key\nManaCost:0\nTypes:Artifact\n"
            "A:AB$ UnlockDoor | Cost$ 0 | Mode$ Unlock | ValidTgts$ Room.YouCtrl | TargetMin$ 1 | TargetMax$ 1\n"},
    {"skeleton_key", "Name:Test Skeleton Key\nManaCost:0\nTypes:Artifact\n"
                     "A:AB$ UnlockDoor | Cost$ 0 | Mode$ Lock | ValidTgts$ Room.YouCtrl | TargetMin$ 1 | "
                     "TargetMax$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Lobby", "Test Watcher", "Test Graveyard", "Test Rival", "Test Key", "Test Skeleton Key"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class UnlockMenuTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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

    void startGame(bool automate = true)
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
                          .commanderRules = false,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    Response::ResponseCode sendUnlock(Server_Card *room, const QString &door)
    {
        GameCommand command;
        *command.MutableExtension(Command_ActivateAbility::ext) = unlock_door::makeCommand(room->getId(), door);
        GameEventStorage ges;
        const Response::ResponseCode code = players[0]->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return code;
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }
};

Server_Counter *poolCounter(Server_Player *player, const QString &name)
{
    for (Server_Counter *c : player->getCounters()) {
        if (c->getName() == name) {
            return c;
        }
    }
    return nullptr;
}
} // namespace

TEST(UnlockDoorCommandTest, TheCommandCarriesTheTableCardTheDoorAndThePayFlag)
{
    const Command_ActivateAbility cmd = unlock_door::makeCommand(7, QStringLiteral("Test Cellar"));
    EXPECT_EQ(cmd.zone(), std::string(ZoneNames::TABLE));
    EXPECT_EQ(cmd.card_id(), 7);
    EXPECT_TRUE(cmd.has_unlock_door());
    EXPECT_EQ(cmd.unlock_door(), "Test Cellar");
    EXPECT_TRUE(cmd.pay_cost());
}

TEST(UnlockDoorCommandTest, TheLockedDoorIsTheHalfThatIsNotUnlocked)
{
    const QString name = QStringLiteral("Test Lobby // Test Cellar");
    EXPECT_EQ(unlock_door::lockedDoor(name, {QStringLiteral("Test Lobby")}), QStringLiteral("Test Cellar"));
    EXPECT_EQ(unlock_door::lockedDoor(name, {QStringLiteral("Test Cellar")}), QStringLiteral("Test Lobby"));
    EXPECT_EQ(unlock_door::lockedDoor(name, {QStringLiteral("Test Lobby"), QStringLiteral("Test Cellar")}), QString())
        << "a fully unlocked Room has no door to pay for";
    EXPECT_EQ(unlock_door::lockedDoor(QStringLiteral("Test Bear"), {}), QString()) << "not a two-door card";
}

TEST(UnlockDoorCommandTest, AFaceEventTracksTheDoorAndAnUndoneUnlockForgetsIt)
{
    const QStringList lobby{QStringLiteral("Test Lobby")};
    const QStringList both{QStringLiteral("Test Lobby"), QStringLiteral("Test Cellar")};
    EXPECT_EQ(unlock_door::afterFaceEvent({}, QStringLiteral("Test Lobby")), lobby);
    EXPECT_EQ(unlock_door::afterFaceEvent(lobby, QStringLiteral("Test Cellar")), both);
    // The server's undo of a paid unlock sends the face the Room showed before, which both doors already list: the
    // later door is locked again, so the entry that pays for it must come back.
    EXPECT_EQ(unlock_door::afterFaceEvent(both, QStringLiteral("Test Lobby")), lobby);
    EXPECT_EQ(unlock_door::afterFaceEvent(both, QString()), QStringList());
    EXPECT_EQ(unlock_door::afterFaceEvent(lobby, QStringLiteral("Test Lobby")), lobby);
}

TEST(UnlockDoorCommandTest, TheEntryIsOfferedOnlyForAFaceUpRoomYouControlWithALockedDoor)
{
    const QString name = QStringLiteral("Test Lobby // Test Cellar");
    const QString room = QStringLiteral("Enchantment Room");
    EXPECT_TRUE(unlock_door::canOffer(room, name, {}, false, true));
    EXPECT_FALSE(unlock_door::canOffer(room, name, {}, true, true)) << "face down";
    EXPECT_FALSE(unlock_door::canOffer(room, name, {}, false, false)) << "not yours";
    EXPECT_FALSE(unlock_door::canOffer(QStringLiteral("Creature"), name, {}, false, true)) << "not a Room";
    EXPECT_FALSE(
        unlock_door::canOffer(room, name, {QStringLiteral("Test Lobby"), QStringLiteral("Test Cellar")}, false, true))
        << "fully unlocked";
}

TEST_F(UnlockMenuTest, TheMenuCommandUnlocksTheFirstDoorAndUndoLocksItAgain)
{
    startGame();
    Server_Card *lobby = place(players[0], "Test Lobby", ZoneNames::TABLE);
    ASSERT_NE(lobby, nullptr);
    game->setActivePhase(3);
    poolCounter(players[0], "w")->setCount(1);
    poolCounter(players[0], "x")->setCount(1);
    ASSERT_EQ(sendUnlock(lobby, QStringLiteral("Test Lobby")), Response::RespOk);
    EXPECT_EQ(lobby->getUnlockedDoors(), QStringList{"Test Lobby"});
    EXPECT_EQ(poolCounter(players[0], "w")->getCount(), 0);
    EXPECT_EQ(poolCounter(players[0], "x")->getCount(), 0);

    // The door's trigger now waits on the stack, so a second paid unlock is out of timing until it resolves.
    poolCounter(players[0], "b")->setCount(1);
    poolCounter(players[0], "x")->setCount(2);
    EXPECT_FALSE(game->getStackOrder().isEmpty());
    EXPECT_NE(sendUnlock(lobby, QStringLiteral("Test Cellar")), Response::RespOk);
    EXPECT_EQ(lobby->getUnlockedDoors(), QStringList{"Test Lobby"});
    EXPECT_EQ(poolCounter(players[0], "b")->getCount(), 1) << "a refused unlock costs nothing";

    poolCounter(players[0], "b")->setCount(0);
    poolCounter(players[0], "x")->setCount(0);
    GameCommand undo;
    undo.MutableExtension(Command_UndoMana::ext);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->processGameCommand(undo, rc, undoGes), Response::RespOk);
    undoGes.sendToGame(game);
    EXPECT_TRUE(lobby->getUnlockedDoors().isEmpty());
    EXPECT_EQ(poolCounter(players[0], "w")->getCount(), 1);
    EXPECT_EQ(poolCounter(players[0], "x")->getCount(), 1);
}

TEST_F(UnlockMenuTest, TheMenuCommandUnlocksTheSecondDoorAndUndoLocksItAgain)
{
    startGame();
    Server_Card *lobby = place(players[0], "Test Lobby", ZoneNames::TABLE);
    ASSERT_NE(lobby, nullptr);
    lobby->setUnlockedDoors({"Test Lobby"});
    lobby->setActiveFace("Test Lobby");
    game->setActivePhase(3);
    poolCounter(players[0], "b")->setCount(1);
    poolCounter(players[0], "x")->setCount(2);
    const QString door =
        unlock_door::lockedDoor(QStringLiteral("Test Lobby // Test Cellar"), lobby->getUnlockedDoors());
    ASSERT_EQ(door, QStringLiteral("Test Cellar"));
    ASSERT_EQ(sendUnlock(lobby, door), Response::RespOk);
    EXPECT_EQ(lobby->getUnlockedDoors(), (QStringList{"Test Lobby", "Test Cellar"}));
    EXPECT_EQ(poolCounter(players[0], "b")->getCount(), 0);
    EXPECT_EQ(poolCounter(players[0], "x")->getCount(), 0);

    GameCommand undo;
    undo.MutableExtension(Command_UndoMana::ext);
    GameEventStorage undoGes;
    ASSERT_EQ(players[0]->processGameCommand(undo, rc, undoGes), Response::RespOk);
    undoGes.sendToGame(game);
    EXPECT_EQ(lobby->getUnlockedDoors(), QStringList{"Test Lobby"});
    EXPECT_EQ(poolCounter(players[0], "b")->getCount(), 1);
    EXPECT_EQ(poolCounter(players[0], "x")->getCount(), 2);
}

TEST_F(UnlockMenuTest, ThePaidUnlockIsASorceryTimingSpecialAction)
{
    startGame();
    Server_Card *lobby = place(players[0], "Test Lobby", ZoneNames::TABLE);
    ASSERT_NE(lobby, nullptr);
    game->setActivePhase(4); // combat: not a main phase
    poolCounter(players[0], "w")->setCount(1);
    poolCounter(players[0], "x")->setCount(1);
    EXPECT_NE(sendUnlock(lobby, QStringLiteral("Test Lobby")), Response::RespOk);
    game->setActivePhase(3);
    game->setActivePlayer(players[1]->getPlayerId()); // an opponent's turn
    poolCounter(players[0], "w")->setCount(1);
    poolCounter(players[0], "x")->setCount(1);
    EXPECT_NE(sendUnlock(lobby, QStringLiteral("Test Lobby")), Response::RespOk);
    EXPECT_TRUE(lobby->getUnlockedDoors().isEmpty());
    EXPECT_EQ(poolCounter(players[0], "w")->getCount(), 1) << "a refused unlock costs nothing";
    EXPECT_EQ(poolCounter(players[0], "x")->getCount(), 1);
}
