/** @file train_t8_139_rest_of_mana_ability_predicates_on_a_test.cpp
 *  @brief t8-139: factsOf reads the mana-ability predicates (hasManaAbility, canProduceManaColor,
 *  hasAbility Activated.hasTapCost) from a card's script and the intrinsic ability of a basic land type.
 *  Uses made-up scripts only.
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
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/valid_selector.h>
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
    {"dork", "Name:Test Dork\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"
             "A:AB$ Mana | Cost$ T | Produced$ G | SpellDescription$ Add {G}.\n"},
    {"forest", "Name:Test Forest\nManaCost:no cost\nTypes:Basic Land Forest\n"},
    {"rock", "Name:Test Rock\nManaCost:3\nTypes:Artifact\n"
             "A:AB$ Mana | Cost$ T | Produced$ C | SpellDescription$ Add {C}.\n"},
    {"wall", "Name:Test Wall\nManaCost:2\nTypes:Artifact\n"},
    {"waste", "Name:Test Waste\nManaCost:no cost\nTypes:Land\n"
              "A:AB$ Mana | Cost$ T | Produced$ C | SpellDescription$ Add {C}.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"Test Dork", "Test Forest", "Test Rock", "Test Wall", "Test Waste"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T8139ManaAbilityPredicatesTest : public ::testing::Test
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
                          .startingLifeTotal = 20,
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

    rules::Match match(const rules::ValidSelector &selector, const Server_Card *card, bool youControl = true)
    {
        return selector.matches(serverrules::factsOf(server.library, card, youControl));
    }
};

TEST_F(T8139ManaAbilityPredicatesTest, ArtifactManaAbilityIsReadFromTheScript)
{
    startGame();
    Server_Card *rock = put(players[0], "Test Rock");
    Server_Card *wall = put(players[0], "Test Wall");
    ASSERT_NE(rock, nullptr);
    ASSERT_NE(wall, nullptr);
    const rules::ValidSelector has = rules::ValidSelector::parse(QStringLiteral("Artifact.hasManaAbility"));
    const rules::ValidSelector hasNot = rules::ValidSelector::parse(QStringLiteral("Artifact.!hasManaAbility"));
    EXPECT_EQ(match(has, rock), rules::Match::Yes);
    EXPECT_EQ(match(has, wall), rules::Match::No);
    EXPECT_EQ(match(hasNot, rock), rules::Match::No);
    EXPECT_EQ(match(hasNot, wall), rules::Match::Yes);
}

TEST_F(T8139ManaAbilityPredicatesTest, CanProduceManaColorReadsTheProducedTypes)
{
    startGame();
    Server_Card *waste = put(players[0], "Test Waste");
    Server_Card *forest = put(players[0], "Test Forest");
    ASSERT_NE(waste, nullptr);
    ASSERT_NE(forest, nullptr);
    const rules::ValidSelector colorless =
        rules::ValidSelector::parse(QStringLiteral("Land.canProduceManaColor Colorless"));
    const rules::ValidSelector green = rules::ValidSelector::parse(QStringLiteral("Land.canProduceManaColor Green"));
    EXPECT_EQ(match(colorless, waste), rules::Match::Yes);
    EXPECT_EQ(match(colorless, forest), rules::Match::No);
    EXPECT_EQ(match(green, forest), rules::Match::Yes); // the intrinsic ability of the Forest type
    EXPECT_EQ(match(green, waste), rules::Match::No);
}

TEST_F(T8139ManaAbilityPredicatesTest, HasAbilityActivatedTapCostReadsTheCost)
{
    startGame();
    Server_Card *dork = put(players[0], "Test Dork");
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_NE(dork, nullptr);
    ASSERT_NE(bear, nullptr);
    const rules::ValidSelector tap =
        rules::ValidSelector::parse(QStringLiteral("Creature.hasAbility Activated.hasTapCost"));
    const rules::ValidSelector any = rules::ValidSelector::parse(QStringLiteral("Creature.hasAbility Activated"));
    EXPECT_EQ(match(tap, dork), rules::Match::Yes);
    EXPECT_EQ(match(tap, bear), rules::Match::No);
    EXPECT_EQ(match(any, dork), rules::Match::Yes);
    EXPECT_EQ(match(any, bear), rules::Match::No);
}

TEST_F(T8139ManaAbilityPredicatesTest, ManaFactsAreReadOffTheBattlefieldToo)
{
    startGame();
    // A card in a library is read from its script, the way a search sees it.
    Server_Card *inLibrary = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::DECK)->getCards()) {
        if (card->getName() == "Test Rock") {
            inLibrary = card;
            break;
        }
    }
    ASSERT_NE(inLibrary, nullptr);
    EXPECT_EQ(match(rules::ValidSelector::parse(QStringLiteral("Artifact.hasManaAbility")), inLibrary),
              rules::Match::Yes);
}

} // namespace
