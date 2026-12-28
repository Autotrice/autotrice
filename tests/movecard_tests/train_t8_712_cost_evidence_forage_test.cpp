/** @file train_t8_712_cost_evidence_forage_test.cpp
 *  @brief Tests for the payability check of a `CollectEvidence<N>` unless cost (CR 701.59b): the graveyard's mana
 *         values must total N, not merely be non-empty, and a dying card the cost exiles first does not count.
 *         Scripts are made up.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_unless_cost.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
// Grouped test: `RNG_Abstract *rng` is defined once for the group (movecard_rng.cpp); flash-gate looks for this
// mention.
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EvidenceTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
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

    Server_Card *toGrave(const QString &name)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(players[0], from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(players[0], ZoneNames::GRAVE)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(players[0]->moveCard(ges, zone(players[0], from), {&move},
                                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(players[0], ZoneNames::GRAVE)->getCards()) {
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

    bool payable(const char *cost, const Server_Card *alsoExiled = nullptr)
    {
        const QMap<QString, QString> svars;
        const rules::UnlessSpec spec =
            rules::UnlessSpec::parse(rules::UnlessSpec::fromTriggerCost(rules::ScriptAbility::parse(
                                         QStringLiteral("AB$ Draw | Cost$ %1").arg(QString::fromLatin1(cost)))),
                                     &svars);
        EXPECT_TRUE(spec.isSupported());
        for (const rules::CostPart &part : spec.allParts()) {
            if (part.kind == QLatin1String("CollectEvidence")) {
                return unlessOnePartPayable(part, server.library, players[0], players[0], nullptr, nullptr, alsoExiled);
            }
        }
        ADD_FAILURE() << "no CollectEvidence part";
        return false;
    }
};

TEST_F(EvidenceTest, EmptyGraveyardIsNotPayable)
{
    startGame();
    EXPECT_FALSE(payable("CollectEvidence<2>"));
}

TEST_F(EvidenceTest, LandsAloneDoNotReachTheTotal)
{
    startGame();
    toGrave("Forest");
    toGrave("Forest");
    EXPECT_FALSE(payable("CollectEvidence<2>"));
}

TEST_F(EvidenceTest, TotalBelowNIsNotPayableAndAtNIsPayable)
{
    startGame();
    toGrave("Test Bear");
    EXPECT_FALSE(payable("CollectEvidence<4>"));
    EXPECT_TRUE(payable("CollectEvidence<2>"));
    toGrave("Test Bear");
    EXPECT_TRUE(payable("CollectEvidence<4>"));
}

TEST_F(EvidenceTest, ACardTheCostExilesFirstDoesNotCount)
{
    startGame();
    Server_Card *dying = toGrave("Test Bear");
    EXPECT_TRUE(payable("CollectEvidence<2>"));
    EXPECT_FALSE(payable("CollectEvidence<2>", dying));
    toGrave("Test Bear");
    EXPECT_TRUE(payable("CollectEvidence<2>", dying));
}

// The whole-cost entry point: the event's new card (the dying card in the graveyard) is what ExileAnyGrave exiles
// first, and cardPtr() is null for it once it has moved, so it must be newCardPtr() that is left out of the total.
TEST_F(EvidenceTest, UnlessPartPayableLeavesOutTheTriggerEventsNewCard)
{
    startGame();
    Server_Card *dying = toGrave("Test Bear");
    TriggerEventRecord event;
    event.newCard = dying;
    event.newCardZoneChanges = dying->getZoneChanges();
    ASSERT_EQ(event.newCardPtr(), dying);
    EXPECT_EQ(event.cardPtr(), nullptr);

    const QMap<QString, QString> svars;
    const rules::UnlessSpec spec =
        rules::UnlessSpec::parse(rules::UnlessSpec::fromTriggerCost(rules::ScriptAbility::parse(QStringLiteral(
                                     "AB$ Draw | Cost$ ExileAnyGrave<1/Card.TriggeredNewCard> CollectEvidence<2>"))),
                                 &svars);
    ASSERT_TRUE(spec.isSupported());
    // The dying bear alone: exiling it leaves nothing to collect evidence with.
    EXPECT_FALSE(unlessPartPayable(spec, server.library, players[0], players[0], nullptr, &event));
    toGrave("Test Bear");
    EXPECT_TRUE(unlessPartPayable(spec, server.library, players[0], players[0], nullptr, &event));
}

} // namespace
