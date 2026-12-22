/** @file t5_flow_condition_after_test.cpp
 *  @brief T5b: a link condition after an earlier board change is read when its step runs, from the planned
 *         remembered cards. Uses made-up scripts only.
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
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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

// The gate on the second link reads the cards the first link remembered. Destroy plans the cards it really sends to
// the graveyard, so the guard sees them when its step runs; Token remembers groups that do not exist yet.
const char *kScripts[][2] = {
    {"vandal", "Name:Test Vandal\nManaCost:1 R\nTypes:Sorcery\n"
               "A:SP$ Destroy | ValidTgts$ Permanent | RememberDestroyed$ True | SubAbility$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionDefined$ Remembered | "
               "ConditionPresent$ Card.inZoneGraveyard | ConditionCompare$ GE1\n"},
    {"hunter", "Name:Test Hunter\nManaCost:1 R\nTypes:Sorcery\n"
               "A:SP$ Destroy | ValidTgts$ Permanent | RememberDestroyed$ True | SubAbility$ DBDraw\n"
               "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionDefined$ Remembered | ConditionPresent$ Creature | "
               "ConditionCompare$ GE1\n"},
    {"loom", "Name:Test Loom\nManaCost:1 R\nTypes:Sorcery\n"
             "A:SP$ Destroy | ValidTgts$ Permanent | RememberDestroyed$ True | SubAbility$ DBDraw\n"
             "SVar:DBDraw:DB$ Draw | NumCards$ 1 | Optional$ True | ConditionDefined$ Remembered | "
             "ConditionPresent$ Creature.YouCtrl\n"},
    {"namer", "Name:Test Namer\nManaCost:1 R\nTypes:Sorcery\n"
              "A:SP$ Destroy | ValidTgts$ Permanent | RememberDestroyed$ True | SubAbility$ DBDraw\n"
              "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionDefined$ Remembered | "
              "ConditionPresent$ Card.IsRemembered+YouCtrl\n"},
    {"spawner", "Name:Test Spawner\nManaCost:1 R\nTypes:Sorcery\n"
                "A:SP$ Token | TokenScript$ w_1_1_soldier | RememberTokens$ True | SubAbility$ DBDraw\n"
                "SVar:DBDraw:DB$ Draw | NumCards$ 1 | ConditionDefined$ Remembered | "
                "ConditionPresent$ Permanent+YouCtrl\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"colossus", "Name:Test Colossus\nManaCost:4\nTypes:Artifact Creature Golem\nPT:4/4\nK:Indestructible\n"},
    {"den", "Name:Test Den\nTypes:Land\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Vandal", "Test Hunter", "Test Loom", "Test Namer", "Test Spawner", "Test Colossus", "Test Den"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class FlowConditionAfterTest : public ::testing::Test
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
        server.library.addTokenScript("w_1_1_soldier",
                                      "Name:Soldier Token\nManaCost:no cost\nTypes:Creature Soldier\nPT:1/1\n");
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

    void startGame()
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
                          .automateCardEffects = true};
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

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                const QList<Server_Card *> before = to->getCards();
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *moved : to->getCards()) {
                    if (!before.contains(moved)) {
                        return moved; // the stack puts a new spell first, so it isn't simply the last card
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdResolveCard(cmd, rc, ges);
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                std::cerr << "refused: " << event.GetExtension(Event_GameLogNotice::ext).reason() << std::endl;
            }
        }
        return code;
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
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

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, target);
        return resolve(caster, onStack);
    }

    static int handSize(Server_Player *player)
    {
        return int(player->getZones().value(ZoneNames::HAND)->getCards().size());
    }

    /// The support reasons of the face named @p name.
    QStringList reasonsOf(const QString &name)
    {
        const auto found = server.library.find(name);
        QStringList reasons;
        if (!found.script) {
            ADD_FAILURE() << name.toStdString();
            return reasons;
        }
        for (const rules::CardFace &face : found.script->faces) {
            for (const auto &ability : rules::checkSupport(face).abilities) {
                reasons += ability.reasons;
            }
        }
        return reasons;
    }
};

TEST_F(FlowConditionAfterTest, ADestroyedCardIsReadByTheNextGate)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Bear", ZoneNames::TABLE);
    const int before = handSize(players[0]);
    ASSERT_EQ(castAt(players[0], "Test Hunter", victim), Response::RespOk);
    EXPECT_EQ(victim->getZone()->getName(), ZoneNames::GRAVE);
    EXPECT_EQ(handSize(players[0]), before + 1) << "the destroyed creature is still a creature in the graveyard";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(victim->getZone()->getName(), ZoneNames::TABLE);
    EXPECT_EQ(handSize(players[0]), before);
}

TEST_F(FlowConditionAfterTest, TheGateIsReadWhenTheStepRunsNotWhenTheChainIsPlanned)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Bear", ZoneNames::TABLE);
    const int before = handSize(players[0]);
    // Still on the battlefield when the gate is planned (so it reads "not in the graveyard"), but in the graveyard
    // when the gated step runs: only the guard's fresh read lets the draw happen.
    ASSERT_EQ(castAt(players[0], "Test Vandal", victim), Response::RespOk);
    EXPECT_EQ(victim->getZone()->getName(), ZoneNames::GRAVE);
    EXPECT_EQ(handSize(players[0]), before + 1) << "the guard reads the card in the graveyard, after the destroy";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(victim->getZone()->getName(), ZoneNames::TABLE);
    EXPECT_EQ(handSize(players[0]), before);
}

TEST_F(FlowConditionAfterTest, ACardThatNeverLeftIsNotRemembered)
{
    startGame();
    Server_Card *colossus = put(players[1], "Test Colossus", ZoneNames::TABLE);
    const int before = handSize(players[0]);
    ASSERT_EQ(castAt(players[0], "Test Hunter", colossus), Response::RespOk);
    EXPECT_EQ(colossus->getZone()->getName(), ZoneNames::TABLE) << "indestructible: the destroy leaves it";
    EXPECT_EQ(handSize(players[0]), before) << "nothing was remembered, so the gate fails";
}

TEST_F(FlowConditionAfterTest, ADestroyedLandDoesNotMatchACreatureGate)
{
    startGame();
    Server_Card *land = put(players[1], "Test Den", ZoneNames::TABLE);
    const int before = handSize(players[0]);
    ASSERT_EQ(castAt(players[0], "Test Hunter", land), Response::RespOk);
    EXPECT_EQ(land->getZone()->getName(), ZoneNames::GRAVE);
    EXPECT_EQ(handSize(players[0]), before) << "a land in the graveyard does not match a creature gate";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(land->getZone()->getName(), ZoneNames::TABLE);
}

TEST_F(FlowConditionAfterTest, TokenRememberedGroupsStayManual)
{
    EXPECT_TRUE(reasonsOf("Test Spawner").contains(QStringLiteral("condition:after-token")))
        << reasonsOf("Test Spawner").join(' ').toStdString();
    startGame();
    Server_Card *spell = put(players[0], "Test Spawner", ZoneNames::STACK);
    EXPECT_NE(resolve(players[0], spell), Response::RespOk);
}

TEST_F(FlowConditionAfterTest, AGateThatAsksStaysManual)
{
    EXPECT_TRUE(reasonsOf("Test Loom").contains(QStringLiteral("condition:after-destroy")))
        << reasonsOf("Test Loom").join(' ').toStdString();
}

TEST_F(FlowConditionAfterTest, AGateOnTheRememberedSelectorReadsWhatTheDestroyRemembered)
{
    // #2554: the destroy before the gate plans the remembered set, so `IsRemembered` is read when the draw runs.
    EXPECT_EQ(reasonsOf("Test Namer"), QStringList{});
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *colossus = put(players[0], "Test Colossus", ZoneNames::TABLE);
    const int before = handSize(players[0]);
    ASSERT_EQ(castAt(players[0], "Test Namer", mine), Response::RespOk);
    EXPECT_EQ(mine->getZone()->getName(), ZoneNames::GRAVE);
    EXPECT_EQ(handSize(players[0]), before + 1) << "a card of mine was remembered";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), before);
    ASSERT_EQ(castAt(players[0], "Test Namer", theirs), Response::RespOk);
    EXPECT_EQ(theirs->getZone()->getName(), ZoneNames::GRAVE);
    EXPECT_EQ(handSize(players[0]), before) << "YouCtrl: an opponent's card does not count";
    ASSERT_EQ(castAt(players[0], "Test Namer", colossus), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), before) << "nothing was destroyed, so nothing was remembered";
}

TEST_F(FlowConditionAfterTest, APlainRememberedGateIsSupported)
{
    EXPECT_TRUE(reasonsOf("Test Vandal").isEmpty()) << reasonsOf("Test Vandal").join(' ').toStdString();
    EXPECT_TRUE(reasonsOf("Test Hunter").isEmpty()) << reasonsOf("Test Hunter").join(' ').toStdString();
}

} // namespace
