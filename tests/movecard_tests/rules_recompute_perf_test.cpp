/** @file rules_recompute_perf_test.cpp
 *  @brief Regression test and latency benchmark for large 4-player Commander boards.
 *         Ensures per-command rules recomputation stays fast (~sub-millisecond) as battlefield and graveyard counts
 *         grow, and read-only query commands skip full-board recomputation.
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
#include <chrono>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_query_card_support.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>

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

const char *kScripts[][2] = {
    {"test_forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"test_bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"test_flyer", "Name:Test Flyer\nManaCost:2 U\nTypes:Creature Bird\nPT:2/1\nK:Flying\n"},
    {"test_anthem", "Name:Test Anthem\nManaCost:1 W W\nTypes:Enchantment\n"
                    "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"test_haste_aura", "Name:Test Haste Banner\nManaCost:2 R\nTypes:Enchantment\n"
                        "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Haste\n"},
    {"test_watcher",
     "Name:Test Watcher\nManaCost:2 B\nTypes:Enchantment\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | Execute$ TrigGain\n"
     "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"test_bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"
                  "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 3\n"},
    {"test_suppressor",
     "Name:Test Suppressor\nManaCost:1 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
     "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | RemoveAllAbilities$ True\n"},
    {"test_vanilla_zero", "Name:Test Vanilla Zero\nManaCost:0\nTypes:Creature Spirit\nPT:0/0\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 15; ++i) {
        deck.addCard("Test Forest", "main");
    }
    for (int i = 0; i < 12; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Flyer", "main");
    }
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Anthem", "main");
        deck.addCard("Test Haste Banner", "main");
        deck.addCard("Test Watcher", "main");
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Suppressor", "main");
    }
    deck.addCard("Test Vanilla Zero", "main");
    return deck.writeToString_Native().toStdString();
}

class RulesRecomputePerfTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[4];
    QuietUserInterface *uis[4] = {};
    Server_Game *game = nullptr;
    Server_Player *players[4] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 4; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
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
                          .maxPlayers = 4,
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
                          .commanderRules = true,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 4; ++i) {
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

    Server_Card *putQuiet(Server_Player *player, const QString &name, const char *toZone = ZoneNames::TABLE)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *dest = zone(player, toZone);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            if (deck->getCards()[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&cardMove}, dest, 0, 0), Response::RespOk);
                for (Server_Card *card : dest->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in library";
        return nullptr;
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    void
    populateLargeBoard(QList<Server_Card *> &landsOut, QList<Server_Card *> &flyersOut, Server_Card *&boltOnStackOut)
    {
        // 4 players x 20 permanents = 80 permanents on the battlefield, plus 4 x 10 = 40 cards in graveyards.
        for (int p = 0; p < 4; ++p) {
            for (int i = 0; i < 8; ++i) {
                Server_Card *land = putQuiet(players[p], QStringLiteral("Test Forest"));
                ASSERT_NE(land, nullptr);
                if (p == 0) {
                    landsOut.append(land);
                }
            }
            for (int i = 0; i < 5; ++i) {
                ASSERT_NE(putQuiet(players[p], QStringLiteral("Test Bear")), nullptr);
            }
            for (int i = 0; i < 4; ++i) {
                Server_Card *flyer = putQuiet(players[p], QStringLiteral("Test Flyer"));
                ASSERT_NE(flyer, nullptr);
                flyersOut.append(flyer);
            }
            ASSERT_NE(putQuiet(players[p], QStringLiteral("Test Anthem")), nullptr);
            ASSERT_NE(putQuiet(players[p], QStringLiteral("Test Haste Banner")), nullptr);
            ASSERT_NE(putQuiet(players[p], QStringLiteral("Test Watcher")), nullptr);

            for (int i = 0; i < 5; ++i) {
                ASSERT_NE(putQuiet(players[p], QStringLiteral("Test Bear"), ZoneNames::GRAVE), nullptr);
                ASSERT_NE(putQuiet(players[p], QStringLiteral("Test Forest"), ZoneNames::GRAVE), nullptr);
            }
        }
        boltOnStackOut = putQuiet(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
        ASSERT_NE(boltOnStackOut, nullptr);

        // Prime initial statics once.
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }
};

TEST_F(RulesRecomputePerfTest, LargeBoardCommandLatency)
{
    QList<Server_Card *> lands;
    QList<Server_Card *> flyers;
    Server_Card *bolt = nullptr;
    populateLargeBoard(lands, flyers, bolt);
    ASSERT_FALSE(lands.isEmpty());
    ASSERT_FALSE(flyers.isEmpty());

    double tapMs = 0.0;
    double supportMs = 0.0;
    double targetMs = 0.0;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 20; ++i) {
        {
            const auto t0 = std::chrono::steady_clock::now();
            GameCommand tapCmd;
            auto *attr = tapCmd.MutableExtension(Command_SetCardAttr::ext);
            attr->set_zone(ZoneNames::TABLE);
            attr->set_card_id(lands[i % lands.size()]->getId());
            attr->set_attribute(AttrTapped);
            attr->set_attr_value((i % 2 == 0) ? "1" : "0");
            ASSERT_EQ(send(players[0], tapCmd), Response::RespOk);
            tapMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        }
        {
            const auto t0 = std::chrono::steady_clock::now();
            GameCommand supportCmd;
            auto *q = supportCmd.MutableExtension(Command_QueryCardSupport::ext);
            q->set_card_name("Test Flyer");
            ASSERT_EQ(send(players[0], supportCmd), Response::RespOk);
            supportMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        }
        {
            const auto t0 = std::chrono::steady_clock::now();
            GameCommand targetCmd;
            auto *q = targetCmd.MutableExtension(Command_QueryValidTargets::ext);
            q->set_card_id(bolt->getId());
            q->set_zone(ZoneNames::STACK);
            ASSERT_EQ(send(players[0], targetCmd), Response::RespOk);
            const auto *re = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension());
            ASSERT_NE(re, nullptr);
            EXPECT_EQ(re->legal_cards_size(), 36); // 4 players x (5 Bears + 4 Flyers)
            targetMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        }
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    const double totalMs = std::chrono::duration<double, std::milli>(elapsed).count();
    std::cout << "[PERF] LargeBoardCommandLatency (60 commands on 80 permanents + 40 GY): " << totalMs << " ms total ("
              << (totalMs / 60.0) << " ms/cmd; tap=" << tapMs << " ms, support=" << supportMs
              << " ms, validTargets=" << targetMs << " ms)" << std::endl;

    EXPECT_EQ(flyers.first()->getPT(), QStringLiteral("3/2"));
    EXPECT_TRUE(flyers.first()->getHasteReported());
    EXPECT_LT(totalMs, 5000.0); // Debug build margin vs ~103s pre-fix baseline
}

TEST_F(RulesRecomputePerfTest, LargeBoardWithAbilityRemoval)
{
    QList<Server_Card *> lands;
    QList<Server_Card *> flyers;
    Server_Card *bolt = nullptr;
    populateLargeBoard(lands, flyers, bolt);

    Server_Card *suppressor = putQuiet(players[1], QStringLiteral("Test Suppressor"));
    ASSERT_NE(suppressor, nullptr);
    {
        GameCommand attachCmd;
        auto *att = attachCmd.MutableExtension(Command_AttachCard::ext);
        att->set_start_zone(ZoneNames::TABLE);
        att->set_card_id(suppressor->getId());
        att->set_target_player_id(players[0]->getPlayerId());
        att->set_target_zone(ZoneNames::TABLE);
        att->set_target_card_id(flyers[0]->getId());
        ASSERT_EQ(send(players[1], attachCmd), Response::RespOk);
    }

    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 10; ++i) {
        GameCommand tapCmd;
        auto *attr = tapCmd.MutableExtension(Command_SetCardAttr::ext);
        attr->set_zone(ZoneNames::TABLE);
        attr->set_card_id(lands[i % lands.size()]->getId());
        attr->set_attribute(AttrTapped);
        attr->set_attr_value((i % 2 == 0) ? "1" : "0");
        ASSERT_EQ(send(players[0], tapCmd), Response::RespOk);
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    const double totalMs = std::chrono::duration<double, std::milli>(elapsed).count();
    std::cout << "[PERF] LargeBoardWithAbilityRemoval (10 commands on 81 permanents w/ RemoveAllAbilities): " << totalMs
              << " ms total (" << (totalMs / 10.0) << " ms/cmd)" << std::endl;

    // Enchanted flyer lost its haste grant (stamped before suppressor) while other player 0 flyers kept haste.
    EXPECT_FALSE(flyers[0]->getHasteReported());
    EXPECT_TRUE(flyers[1]->getHasteReported());
    EXPECT_EQ(flyers[0]->getPT(), QStringLiteral("3/2"));
    EXPECT_LT(totalMs, 3000.0); // Debug build margin vs >180s pre-fix baseline
}

TEST_F(RulesRecomputePerfTest, ReadOnlyCommandsSkipRecompute)
{
    Server_Card *bear = putQuiet(players[0], QStringLiteral("Test Bear"));
    Server_Card *bolt = putQuiet(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(bolt, nullptr);

    // Put a 0/0 creature quietly so an SBA pass would move it to the graveyard if run.
    Server_Card *zero = putQuiet(players[0], QStringLiteral("Test Vanilla Zero"));
    ASSERT_NE(zero, nullptr);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().contains(zero), true);

    {
        GameCommand cmd;
        cmd.MutableExtension(Command_QueryCardSupport::ext)->set_card_name("Test Bolt");
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
        const auto *re = dynamic_cast<const Response_CardSupport *>(rc.getResponseExtension());
        ASSERT_NE(re, nullptr);
        EXPECT_EQ(re->status(), Response_CardSupport::AUTOMATED);
    }
    {
        GameCommand cmd;
        auto *q = cmd.MutableExtension(Command_QueryValidTargets::ext);
        q->set_card_id(bolt->getId());
        q->set_zone(ZoneNames::STACK);
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
        const auto *re = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension());
        ASSERT_NE(re, nullptr);
        EXPECT_EQ(re->legal_cards_size(), 2); // Test Bear and Test Vanilla Zero
    }
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_SetPhaseStops::ext)->set_phase_mask(1u << 3);
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }

    // Read-only / cosmetic commands did not trigger SBAs.
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(zero));

    // A state-mutating command still runs SBAs as expected.
    {
        GameCommand cmd;
        auto *attr = cmd.MutableExtension(Command_SetCardAttr::ext);
        attr->set_zone(ZoneNames::TABLE);
        attr->set_card_id(bear->getId());
        attr->set_attribute(AttrTapped);
        attr->set_attr_value("1");
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().contains(zero));
}

} // namespace
