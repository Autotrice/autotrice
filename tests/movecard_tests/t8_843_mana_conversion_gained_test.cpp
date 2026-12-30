/** @file t8_843_mana_conversion_gained_test.cpp
 *  @brief `ManaConversion$` on a `GainsAbilitiesOf$` static (Drana and Linvala, Scheming Fence): a gained mana ability
 *         with a coloured mana cost is paid with it (CR 605, CR 609.4b), and only through the static that gave it.
 *         Scripts are made-up cards.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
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
    for (const char *name : {"Mana Source", "Plain Thief", "Convert Thief", "Receiver", "Plain Lord", "Convert Lord"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

const QString kGain = QStringLiteral("GainsAbilitiesOf$ Creature.namedMana Source | GainsValidAbilities$ Activated");
const QString kConvert = QStringLiteral(" | ManaConversion$ AnyType->AnyColor\n");

class GainedManaConversionTest : public ::testing::Test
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
        // The gained ability costs coloured mana: G, then taps.
        server.library.addScript("manaSource", "Name:Mana Source\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
                                               "A:AB$ Mana | Cost$ G T | Produced$ R\n");
        server.library.addScript("plainThief", "Name:Plain Thief\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
                                               "S:Mode$ Continuous | AffectedDefined$ Self | " +
                                                   kGain + "\n");
        server.library.addScript("convertThief", "Name:Convert Thief\nManaCost:1\nTypes:Creature Test\nPT:1/1\n"
                                                 "S:Mode$ Continuous | AffectedDefined$ Self | " +
                                                     kGain + kConvert);
        server.library.addScript("receiver", "Name:Receiver\nManaCost:1\nTypes:Creature Test\nPT:1/1\n");
        server.library.addScript("plainLord",
                                 "Name:Plain Lord\nManaCost:1\nTypes:Enchantment\n"
                                 "S:Mode$ Continuous | Affected$ Creature.namedReceiver | EffectZone$ Battlefield | " +
                                     kGain + "\n");
        server.library.addScript("convertLord",
                                 "Name:Convert Lord\nManaCost:1\nTypes:Enchantment\n"
                                 "S:Mode$ Continuous | Affected$ Creature.namedReceiver | EffectZone$ Battlefield | " +
                                     kGain + kConvert);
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

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    /// The key of the gained ability @p receiver has from @p grantor ("" when none).
    std::string keyFrom(const Server_Card *receiver, const Server_Card *grantor) const
    {
        for (const GainedAbility &gained : gainedAbilitiesOf(game, server.library, receiver)) {
            if (gained.grantor == grantor) {
                return gained.key.toStdString();
            }
        }
        return {};
    }

    Response::ResponseCode tap(const Server_Card *card, const std::string &key)
    {
        Command_TapForMana cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(0);
        cmd.set_ability_key(key);
        ResponseContainer response(0);
        GameEventStorage ges;
        return players[0]->cmdTapForMana(cmd, response, ges);
    }
};

TEST_F(GainedManaConversionTest, AGainedManaCostIsPaidWithTheStaticsConversion)
{
    startGame();
    put(players[0], "Mana Source");
    Server_Card *thief = put(players[0], "Convert Thief");
    ASSERT_NE(thief, nullptr);
    thief->setSummoningSick(false);
    const std::string key = keyFrom(thief, thief);
    ASSERT_FALSE(key.empty());
    setPool(players[0], "u", 1);
    EXPECT_EQ(tap(thief, key), Response::RespOk);
    EXPECT_EQ(pool(players[0], "u"), 0);
    EXPECT_EQ(pool(players[0], "r"), 1);
}

TEST_F(GainedManaConversionTest, WithoutManaConversionTheColouredCostStillNeedsItsColour)
{
    startGame();
    put(players[0], "Mana Source");
    Server_Card *thief = put(players[0], "Plain Thief");
    ASSERT_NE(thief, nullptr);
    thief->setSummoningSick(false);
    const std::string key = keyFrom(thief, thief);
    ASSERT_FALSE(key.empty());
    setPool(players[0], "u", 1);
    EXPECT_NE(tap(thief, key), Response::RespOk);
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_FALSE(thief->getTapped());
}

TEST_F(GainedManaConversionTest, OnlyTheStaticThatGaveTheAbilityConverts)
{
    startGame();
    put(players[0], "Mana Source");
    Server_Card *receiver = put(players[0], "Receiver");
    Server_Card *plain = put(players[0], "Plain Lord");
    ASSERT_NE(receiver, nullptr);
    receiver->setSummoningSick(false);
    const std::string plainKey = keyFrom(receiver, plain);
    ASSERT_FALSE(plainKey.empty());
    Server_Card *converting = put(players[0], "Convert Lord");
    const std::string convertKey = keyFrom(receiver, converting);
    ASSERT_FALSE(convertKey.empty());
    ASSERT_NE(plainKey, convertKey);
    setPool(players[0], "u", 1);
    EXPECT_NE(tap(receiver, plainKey), Response::RespOk) << "the plain static's grant has no conversion";
    EXPECT_EQ(pool(players[0], "u"), 1);
    EXPECT_EQ(tap(receiver, convertKey), Response::RespOk);
    EXPECT_EQ(pool(players[0], "u"), 0);
}

} // namespace
