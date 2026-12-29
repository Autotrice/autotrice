/** @file t8_545_living_metal_creature_during_your_turn_test.cpp
 *  @brief Living metal (CR 702.148): a Vehicle with `K:Living metal` is a creature during its controller's turn.
 *         The keyword expands to `S:Mode$ Continuous | AffectedDefined$ Self | Condition$ PlayerTurn | AddType$
 *         Creature`, which the existing type-grant static reads: the Vehicle can attack without being crewed on
 *         your turn and is not a creature on the opponent's. Has its own scripts and deck; scripts are made-up
 *         cards in Forge syntax.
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
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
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

class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return &library;
    }
};

/// A Vehicle with the keyword, a plain Vehicle without it, and a creature.
const char *kCoupe = "Name:Test Coupe\nManaCost:2\nTypes:Artifact Vehicle\nPT:3/3\nK:Living metal\n";
const char *kWagon = "Name:Test Wagon\nManaCost:2\nTypes:Artifact Vehicle\nPT:4/4\nK:Crew:2\n";
const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Coupe", "Test Coupe", "Test Wagon", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LivingMetalTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        server.library.addScript("coupe", kCoupe);
        server.library.addScript("wagon", kWagon);
        server.library.addScript("bear", kBear);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        for (int i = 0; i < 2; ++i) {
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
                          .maxPlayers = 2,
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
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 2; ++i) {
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

    /// Moves the first card called @p name from the library to @p player's @p to zone.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int index = 0; index < deck.size(); ++index) {
            if (deck[index]->getName() != name) {
                continue;
            }
            const QList<Server_Card *> before = zone(player, to)->getCards();
            CardToMove move;
            move.set_card_id(index); // the library addresses cards by position
            GameEventStorage ges;
            EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, to), 0, 0),
                      Response::RespOk);
            for (Server_Card *card : zone(player, to)->getCards()) {
                if (!before.contains(card)) {
                    return card;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static constexpr int kDeclareAttackers = 5;

    Response::ResponseCode declare(Server_Player *player, const Server_Card *card, int defender)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(defender);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    bool isCreature(Server_Card *card)
    {
        const rules::CardFacts facts = serverrules::factsOf(server.library, card, false);
        return facts.types.contains(QStringLiteral("Creature"));
    }
};

} // namespace

// The keyword is expanded by CardScript::parse into the static the type-grant walk already reads.
TEST(LivingMetalExpansionTest, LivingMetalBecomesTheTurnScopedCreatureStatic)
{
    const rules::CardScript script =
        rules::CardScript::parse(QStringLiteral("Name:Test Coupe\nTypes:Artifact Vehicle\nPT:3/3\nK:Living metal\n"));
    ASSERT_EQ(script.faces.size(), 1);
    const rules::CardFace &face = script.faces[0];
    ASSERT_EQ(face.statics.size(), 1);
    const rules::ScriptAbility &line = face.statics[0];
    EXPECT_EQ(line.api, QStringLiteral("Continuous"));
    EXPECT_EQ(line.param(QStringLiteral("AffectedDefined")), QStringLiteral("Self"));
    EXPECT_EQ(line.param(QStringLiteral("Condition")), QStringLiteral("PlayerTurn"));
    EXPECT_EQ(line.param(QStringLiteral("AddType")), QStringLiteral("Creature"));
    EXPECT_EQ(line.param(QStringLiteral("Description")), QStringLiteral("Living metal"));
    // The server hosts the generated line: no static veto.
    EXPECT_TRUE(rules::checkSupport(face).vetoReasons.isEmpty())
        << rules::checkSupport(face).vetoReasons.join(',').toStdString();
}

// A double-faced card is expanded per face: only the face that prints the keyword animates.
TEST(LivingMetalExpansionTest, OnlyTheFaceThatPrintsTheKeywordGetsTheStatic)
{
    const rules::CardScript script = rules::CardScript::parse(
        QStringLiteral("Name:Test Front\nTypes:Artifact Vehicle\nPT:2/2\nALTERNATE\nName:Test Back\n"
                       "Types:Artifact Vehicle\nPT:3/3\nK:Living metal\n"));
    ASSERT_EQ(script.faces.size(), 2);
    EXPECT_TRUE(script.faces[0].statics.isEmpty());
    ASSERT_EQ(script.faces[1].statics.size(), 1);
    EXPECT_EQ(script.faces[1].statics[0].param(QStringLiteral("AddType")), QStringLiteral("Creature"));
    EXPECT_TRUE(rules::checkSupport(script.faces[1]).vetoReasons.isEmpty())
        << rules::checkSupport(script.faces[1]).vetoReasons.join(',').toStdString();
}

TEST_F(LivingMetalTest, TheVehicleIsACreatureOnlyOnItsControllersTurn)
{
    startGame();
    Server_Card *coupe = place(players[0], "Test Coupe", ZoneNames::TABLE);
    ASSERT_NE(coupe, nullptr);
    game->setActivePlayer(players[0]->getPlayerId());
    EXPECT_TRUE(serverrules::grantedTypesOf(server.library, coupe).contains(QStringLiteral("Creature")));
    EXPECT_TRUE(isCreature(coupe));
    // The printed P/T is the creature's: a 3/3 Vehicle fights as a 3/3 while it is a creature.
    const rules::CardFacts facts = serverrules::factsOf(server.library, coupe, false);
    EXPECT_TRUE(facts.powerKnown);
    EXPECT_EQ(facts.power, 3);
    EXPECT_EQ(facts.toughness, 3);
    game->setActivePlayer(players[1]->getPlayerId());
    EXPECT_FALSE(serverrules::grantedTypesOf(server.library, coupe).contains(QStringLiteral("Creature")));
    EXPECT_FALSE(isCreature(coupe));
}

TEST_F(LivingMetalTest, TheVehicleAttacksWithoutBeingCrewedOnItsControllersTurn)
{
    startGame();
    Server_Card *coupe = place(players[0], "Test Coupe", ZoneNames::TABLE);
    ASSERT_NE(coupe, nullptr);
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(kDeclareAttackers);
    EXPECT_EQ(declare(players[0], coupe, players[1]->getPlayerId()), Response::RespOk);
    EXPECT_TRUE(coupe->getAttacking());
}

TEST_F(LivingMetalTest, AnOrdinaryVehicleStillNeedsCrewing)
{
    startGame();
    Server_Card *wagon = place(players[0], "Test Wagon", ZoneNames::TABLE);
    ASSERT_NE(wagon, nullptr);
    game->setActivePlayer(players[0]->getPlayerId());
    game->setActivePhase(kDeclareAttackers);
    EXPECT_FALSE(isCreature(wagon));
    EXPECT_NE(declare(players[0], wagon, players[1]->getPlayerId()), Response::RespOk);
    EXPECT_FALSE(wagon->getAttacking());
}
