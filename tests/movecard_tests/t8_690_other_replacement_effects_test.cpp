/** @file t8_690_other_replacement_effects_test.cpp
 *  @brief A `ProduceMana` replacement body `ReplaceType$ Any` (Mirri, Pulse of Llanowar, Harvest Mage) asks the
 *         activator for a colour and every mana the tap makes becomes it.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mana.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
};

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"plains", "Name:Plains\nTypes:Basic Land Plains\n"},
    {"twin", "Name:Test Twin\nTypes:Artifact Land\nA:AB$ Mana | Cost$ T | Produced$ C | Amount$ 2\n"},
    {"pulse",
     "Name:Test Pulse\nTypes:Enchantment\n"
     "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Land.Basic+YouCtrl | ReplaceWith$ ProduceAny\n"
     "SVar:ProduceAny:DB$ ReplaceMana | ReplaceType$ Any\n"},
    // Harvest Mage: an activated Effect holds the line, active in the Command zone.
    {"mage", "Name:Test Mage\nTypes:Creature Elf\n"
             "A:AB$ Effect | Cost$ T | ReplacementEffects$ HarvestReplacement | AILogic$ Never | Stackable$ False\n"
             "SVar:HarvestReplacement:Event$ ProduceMana | ActiveZones$ Command | ValidActivator$ You | ValidCard$ Land | "
             "ReplaceWith$ ProduceOne\n"
             "SVar:ProduceOne:DB$ ReplaceMana | ReplaceMana$ Any\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Pulse", "Test Mage", "Test Twin"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Forest", "main");
        deck.addCard("Plains", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ReplManaTest : public ::testing::Test
{
protected:
    LowestRng testRng;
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield and returns it.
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return -1;
    }

    static int totalPool(Server_Player *player)
    {
        int n = 0;
        for (const char *name : {"w", "u", "b", "r", "g", "x"}) {
            n += qMax(0, pool(player, QString::fromLatin1(name)));
        }
        return n;
    }

    /// Activates the card's first ability and resolves it, as a player would (Test Mage's AB$ Effect).
    void activateAndResolve(Server_Player *player, Server_Card *card)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        const QList<Server_Card *> stack = zone(player, ZoneNames::STACK)->getCards();
        ASSERT_FALSE(stack.isEmpty());
        Command_ResolveCard resolve;
        resolve.set_card_id(stack.last()->getId());
        ResponseContainer rc2(0);
        GameEventStorage ges2;
        ASSERT_EQ(player->cmdResolveCard(resolve, rc2, ges2), Response::RespOk);
    }

    static Response::ResponseCode tap(Server_Player *player,
                                      const Server_Card *card,
                                      const char *color = nullptr,
                                      Response_TapForMana *out = nullptr)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        if (color) {
            cmd.add_choice(color);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdTapForMana(cmd, rc, ges);
        if (out) {
            if (auto *re = dynamic_cast<Response_TapForMana *>(rc.getResponseExtension())) {
                *out = *re;
            }
        }
        return code;
    }
};

TEST_F(ReplManaTest, ColourChoiceAsksThenProducesTheChosenColour)
{
    startGame();
    put(players[0], "Test Pulse");
    Server_Card *forest = put(players[0], "Forest");
    ASSERT_NE(forest, nullptr);
    Response_TapForMana asked;
    tap(players[0], forest, nullptr, &asked); // no colour yet: the server asks and changes nothing
    EXPECT_TRUE(asked.needs_choice());
    EXPECT_EQ(asked.options_size(), 5);
    EXPECT_FALSE(forest->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);
    EXPECT_EQ(tap(players[0], forest, "U"), Response::RespOk);
    EXPECT_TRUE(forest->getTapped());
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_EQ(pool(players[0], "g"), 0);
}

TEST_F(ReplManaTest, OnlyBasicLandsYouControlAreChanged)
{
    startGame();
    put(players[0], "Test Pulse");
    Server_Card *twin = put(players[0], "Test Twin"); // not a basic land: untouched
    ASSERT_NE(twin, nullptr);
    EXPECT_EQ(tap(players[0], twin), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 2);
    Server_Card *theirs = put(players[1], "Plains"); // an opponent's land is not covered
    ASSERT_NE(theirs, nullptr);
    EXPECT_EQ(tap(players[1], theirs), Response::RespOk);
    EXPECT_EQ(pool(players[1], "w"), 1);
}

TEST_F(ReplManaTest, ReplaceManaAnyMakesOneManaWhateverTheAmount)
{
    startGame();
    Server_Card *mage = put(players[0], "Test Mage");
    ASSERT_NE(mage, nullptr);
    activateAndResolve(players[0], mage); // the AB$ Effect puts the replacement in the Command zone
    Server_Card *twin = put(players[0], "Test Twin"); // makes two colourless
    ASSERT_NE(twin, nullptr);
    Response_TapForMana asked;
    tap(players[0], twin, nullptr, &asked); // no colour yet: asks
    EXPECT_TRUE(asked.needs_choice());
    EXPECT_EQ(asked.amount(), 1);
    EXPECT_FALSE(twin->getTapped());
    EXPECT_EQ(tap(players[0], twin, "R"), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1);
    EXPECT_EQ(pool(players[0], "x"), 0);
    EXPECT_EQ(totalPool(players[0]), 1);
    // ValidActivator$ You: an opponent's land is not changed.
    Server_Card *theirs = put(players[1], "Test Twin");
    ASSERT_NE(theirs, nullptr);
    EXPECT_EQ(tap(players[1], theirs), Response::RespOk);
    EXPECT_EQ(pool(players[1], "x"), 2);
}

TEST_F(ReplManaTest, ReplaceTypeAnyKeepsTheAmount)
{
    startGame();
    put(players[0], "Test Pulse");
    Server_Card *plains = put(players[0], "Plains");
    ASSERT_NE(plains, nullptr);
    EXPECT_EQ(tap(players[0], plains, "R"), Response::RespOk);
    EXPECT_EQ(totalPool(players[0]), 1);
}

TEST_F(ReplManaTest, AnInvalidColourAnswerChangesNothing)
{
    startGame();
    put(players[0], "Test Pulse");
    Server_Card *plains = put(players[0], "Plains");
    ASSERT_NE(plains, nullptr);
    EXPECT_NE(tap(players[0], plains, "C"), Response::RespOk); // only a colour of the five may be chosen
    EXPECT_FALSE(plains->getTapped());
    EXPECT_EQ(totalPool(players[0]), 0);
}

} // namespace
