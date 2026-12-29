/** @file t8_311_continuous_static_keys_keys_part_2_of_p3_test.cpp
 *  @brief Continuous static keys (part 2 of 3, part 3 of 4): `GainsTriggerAbsOf$` copies a card's printed triggered
 *         abilities onto the affected permanent, and the offer runs the gained card's Execute$ chain as the host.
 *         Has its own scripts; scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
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
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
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

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Gain Host", "Gain Host", "Grave Gain Host", "Trigger Bear", "Combat Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class GainedTriggerTest : public ::testing::Test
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
        const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
        if (folder.isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        // The host gains the printed triggered abilities of every other creature (Koh, the Face Stealer's shape).
        server.library.addScript("gain_host", "Name:Gain Host\nManaCost:2\nTypes:Artifact\n"
                                              "S:Mode$ Continuous | AffectedDefined$ Self | "
                                              "GainsTriggerAbsOf$ Creature.Other\n");
        // The same grant, reading the gained card out of a graveyard: its printed trigger is never scanned there.
        server.library.addScript("grave_gain_host", "Name:Grave Gain Host\nManaCost:2\nTypes:Artifact\n"
                                                    "S:Mode$ Continuous | AffectedDefined$ Self | "
                                                    "GainsTriggerAbsOf$ Creature.Other | GainsAbilitiesOfZones$ "
                                                    "Graveyard\n");
        server.library.addScript("trigger_bear",
                                 "Name:Trigger Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                                 "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ TrigGain | "
                                 "TriggerDescription$ At the beginning of your upkeep, you gain 2 life.\n"
                                 "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 2\n");
        // A phase the turn pass reaches mid-turn, so a stop at it is the mask's doing, not the turn's start.
        server.library.addScript("combat_bear",
                                 "Name:Combat Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                                 "T:Mode$ Phase | Phase$ EndCombat | ValidPlayer$ You | Execute$ TrigGain | "
                                 "TriggerDescription$ At end of combat, you gain 2 life.\n"
                                 "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 2\n");
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p player's battlefield, outside any command.
    static Server_Card *put(Server_Player *player, const QString &name)
    {
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size(); ++i) {
            if (deck[i]->getName() == name) {
                const QList<Server_Card *> before = zone(player, ZoneNames::TABLE)->getCards();
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(
                    player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::TABLE), 0, 0),
                    Response::RespOk);
                for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    Response::ResponseCode phase(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }
};

static int lifeOf(Server_Player *player)
{
    for (const Server_Counter *c : player->getCounters()) {
        if (c->getName() == QLatin1String("life")) {
            return c->getCount();
        }
    }
    return -1;
}

TEST_F(GainedTriggerTest, GainedTriggerFiresResolvesAndUndoes)
{
    startGame();
    Server_Card *host = put(players[0], "Gain Host");
    Server_Card *bear = put(players[0], "Trigger Bear");
    ASSERT_NE(host, nullptr);
    ASSERT_NE(bear, nullptr);

    // The gained trigger is derived from the live board, named after the card it is printed on.
    const GrantedTriggerSet grants = grantedTriggersOf(game, server.library, host);
    ASSERT_EQ(grants.lines.size(), 1);
    EXPECT_TRUE(grants.lines[0].gained);
    EXPECT_EQ(grants.lines[0].face->name, QStringLiteral("Trigger Bear"));
    EXPECT_EQ(grants.lines[0].svars, QStringList({QStringLiteral("#T0")}));

    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 2) << "the Bear's printed trigger and the Host's gained copy";
    Server_Card *gained = nullptr;
    for (Server_Card *token : tokens) {
        if (token->getOfferedTriggerSource() == host) {
            gained = token;
        }
    }
    ASSERT_NE(gained, nullptr);
    EXPECT_EQ(gained->getName(), "Trigger Bear")
        << "the offer is named after the gained card, whose SVars hold the chain";

    const int life = lifeOf(players[0]);
    Command_ResolveCard cmd;
    cmd.set_card_id(gained->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 2) << "the gained chain runs from the gained face";

    Command_UndoResolve undo;
    GameEventStorage g2;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, g2), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(GainedTriggerTest, TheGainedTriggerIsGoneWhenTheStaticEnds)
{
    startGame();
    Server_Card *host = put(players[0], "Gain Host");
    put(players[0], "Trigger Bear");
    CardToMove move;
    move.set_card_id(host->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1) << "only the Bear's printed trigger";
    EXPECT_EQ(tokens[0]->getOfferedTriggerSource()->getName(), QStringLiteral("Trigger Bear"));
}

TEST_F(GainedTriggerTest, AGainedPhaseTriggerFromGraveyardStopsTheTurnPass)
{
    startGame();
    put(players[0], "Grave Gain Host");
    Server_Card *bear = put(players[0], "Combat Bear");
    ASSERT_NE(bear, nullptr);
    // Off the battlefield: the printed Phase trigger is never scanned there, so only the gained copy can name the
    // end of combat the turn pass must stop at.
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 8) << "the end of combat named by the gained trigger is not skipped";
    EXPECT_FALSE(offers(players[0]).isEmpty()) << "the gained trigger is offered";
}

TEST_F(GainedTriggerTest, AutomationOffChangesNothing)
{
    startGame(false);
    put(players[0], "Gain Host");
    put(players[0], "Trigger Bear");
    ASSERT_EQ(phase(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

} // namespace
