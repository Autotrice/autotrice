/** @file t8_carry_cda_exclude_zone_grist_runtime_test.cpp
 *  @brief Grist, the Hunger Tide: `Mode$ Continuous | Affected$ Card.Self | ExcludeZone$ Battlefield | SetPower$ 1 |
 *         SetToughness$ 1 | AddType$ Creature & Insect | CharacteristicDefining$ True` makes the card a 1/1 Creature
 *         Insect in hand, library, graveyard, exile and on the stack, and nothing on the battlefield. Made-up card
 *         in Forge syntax.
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

const char *kGrist = "Name:Test Grist\nManaCost:1 B G\nTypes:Legendary Planeswalker Grist\nLoyalty:3\n"
                     "S:Mode$ Continuous | Affected$ Card.Self | ExcludeZone$ Battlefield | SetPower$ 1 | "
                     "SetToughness$ 1 | AddType$ Creature & Insect | CharacteristicDefining$ True\n";

const char *kAshes = "Name:Test Ashes\nManaCost:2\nTypes:Artifact\n"
                     "S:Mode$ Continuous | Affected$ Creature.YouOwn | AffectedZone$ Graveyard | AddType$ Zombie\n";

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Grist", "main");
    }
    deck.addCard("Test Ashes", "main");
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class GristTest : public ::testing::Test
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
        server.library.addScript("grist", kGrist);
        server.library.addScript("ashes", kAshes);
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

    rules::CardFacts factsOf(Server_Card *card)
    {
        return serverrules::factsOf(server.library, card, false);
    }
};

} // namespace

TEST_F(GristTest, ACreatureInsectOneOneInEveryZoneButTheBattlefield)
{
    startGame();
    for (const char *zoneName : {ZoneNames::HAND, ZoneNames::GRAVE, ZoneNames::EXILE}) {
        Server_Card *card = place(players[0], "Test Grist", zoneName);
        ASSERT_NE(card, nullptr) << zoneName;
        const rules::CardFacts facts = factsOf(card);
        EXPECT_TRUE(facts.types.contains(QStringLiteral("Creature"))) << zoneName;
        EXPECT_TRUE(facts.types.contains(QStringLiteral("Insect"))) << zoneName;
        EXPECT_TRUE(facts.powerKnown) << zoneName;
        EXPECT_EQ(facts.power, 1) << zoneName;
        EXPECT_EQ(facts.toughness, 1) << zoneName;
    }
}

TEST_F(GristTest, ALibraryCardIsACreatureInsectToo)
{
    startGame();
    Server_Card *card = zone(players[0], ZoneNames::DECK)->getCards().first();
    for (Server_Card *candidate : zone(players[0], ZoneNames::DECK)->getCards()) {
        if (candidate->getName() == QLatin1String("Test Grist")) {
            card = candidate;
            break;
        }
    }
    ASSERT_EQ(card->getName(), QStringLiteral("Test Grist"));
    EXPECT_TRUE(factsOf(card).types.contains(QStringLiteral("Creature")));
}

TEST_F(GristTest, OnTheBattlefieldItIsOnlyAPlaneswalkerAndLeavingUndoesIt)
{
    startGame();
    Server_Card *card = place(players[0], "Test Grist", ZoneNames::TABLE);
    ASSERT_NE(card, nullptr);
    rules::CardFacts facts = factsOf(card);
    EXPECT_FALSE(facts.types.contains(QStringLiteral("Creature")));
    EXPECT_FALSE(facts.types.contains(QStringLiteral("Insect")));
    EXPECT_FALSE(facts.powerKnown && facts.power == 1 && facts.toughness == 1);
    // back to the graveyard (undo of the battlefield read): it is a creature again
    CardToMove move;
    move.set_card_id(card->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&move}, zone(players[0], ZoneNames::GRAVE),
                                   0, 0),
              Response::RespOk);
    Server_Card *dead = zone(players[0], ZoneNames::GRAVE)->getCards().last();
    EXPECT_TRUE(factsOf(dead).types.contains(QStringLiteral("Creature")));
}

TEST_F(GristTest, GraveyardTypeGrantSeesTheCdaCreatureType)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Ashes", ZoneNames::TABLE), nullptr);
    Server_Card *card = place(players[0], "Test Grist", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    const rules::CardFacts facts = factsOf(card);
    EXPECT_TRUE(facts.types.contains(QStringLiteral("Creature")));
    EXPECT_TRUE(facts.types.contains(QStringLiteral("Zombie")));
}
