/** @file damage_counter_history_counts_test.cpp
 *  @brief The turn-history counts about damage dealt and counters added this turn.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mutators.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_trigger_offers.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_self_state.h>
#include <libcockatrice/rules/valid_selector.h>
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

const char *kGiant = "Name:Test Giant\nManaCost:3 G\nTypes:Creature Giant\nPT:3/3\n";
const char *kBear = "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n";

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Giant", "Test Giant", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DamageCounterHistoryTest : public ::testing::Test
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
        server.library.addScript("giant", kGiant);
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
    }

    static Server_CardZone *zone(Server_Player *p, const char *name)
    {
        return p->getZones().value(name);
    }

    /// Moves the first card called @p name from zone @p from to zone @p to and returns it (by position in a library).
    static Server_Card *move(Server_Player *player, const QString &name, const char *from, const char *to)
    {
        Server_CardZone *source = zone(player, from);
        Server_CardZone *dest = zone(player, to);
        const QList<Server_Card *> cards = source->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove cardToMove;
                cardToMove.set_card_id(QLatin1String(from) == ZoneNames::DECK ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, source, {&cardToMove}, dest, 0, 0), Response::RespOk);
                for (Server_Card *moved : dest->getCards()) {
                    if (!before.contains(moved)) {
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in " << from;
        return nullptr;
    }

    bool matches(const char *selector, Server_Card *card) const
    {
        const rules::ValidSelector parsed = rules::ValidSelector::parse(QString::fromLatin1(selector));
        EXPECT_TRUE(parsed.isSupported()) << selector;
        return parsed.matches(serverrules::factsOf(server.library, card, true)) == rules::Match::Yes;
    }
};

std::optional<int>
count(Server_Game *game, const char *text, int viewer, int opponent, const Server_Card *source = nullptr)
{
    const rules::CountExpr expr = rules::CountExpr::parse(QString::fromLatin1(text), {});
    EXPECT_TRUE(expr.isSupported()) << text;
    rules::BoardView board;
    board.turnHistory = game->getTurnHistory();
    board.viewerId = viewer;
    board.opponentIds = {opponent};
    board.targetPlayerId = opponent;
    if (source) {
        board.sourceKey = qMakePair(quintptr(source), source->getZoneChanges());
    }
    return expr.evaluate(board);
}

TEST_F(DamageCounterHistoryTest, DamageIsTalliedPerPlayerAndPerObject)
{
    startGame();
    const int a = players[0]->getPlayerId();
    const int b = players[1]->getPlayerId();
    Server_Card *giant = move(players[0], "Test Giant", ZoneNames::DECK, ZoneNames::TABLE);
    Server_Card *bear = move(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(giant, nullptr);
    ASSERT_NE(bear, nullptr);
    GameEventStorage ges;
    offerTriggers(game,
                  {effectsupport::damageEvent(server.library, giant, a, players[1], nullptr, true, true, 3),
                   effectsupport::damageEvent(server.library, giant, a, players[1], bear, false, false, 1)},
                  ges);
    EXPECT_EQ(count(game, "PlayerCountPropertyYou$DamageThisTurn", b, a), 3);
    EXPECT_EQ(count(game, "TargetedPlayer$DamageThisTurn", a, b), 3);
    EXPECT_EQ(count(game, "Count$MaxOppDamageThisTurn", a, b), 3);
    EXPECT_EQ(count(game, "PlayerCountOpponents$HasPropertywasDealtCombatDamageThisTurn", a, b), 1);
    EXPECT_EQ(count(game, "PlayerCountOpponents$HasPropertywasDealtNonCombatDamageThisTurn", a, b), 0);
    EXPECT_EQ(count(game, "PlayerCountPlayers$HasPropertywasDealtDamageThisTurn", a, b), 1);
    EXPECT_EQ(count(game, "Count$TotalDamageDoneByThisTurn", a, b, giant), 4);
    EXPECT_EQ(count(game, "Count$TotalDamageReceivedThisTurn", b, a, bear), 1);
    EXPECT_EQ(count(game, "Count$TotalDamageReceivedThisTurn", a, b, giant), 0);
    EXPECT_EQ(count(game, "Count$TotalDamageDoneByThisTurn", a, b), std::nullopt);
    game->setActivePlayer(1);
    EXPECT_EQ(count(game, "Count$MaxOppDamageThisTurn", a, b), 0);
}

TEST_F(DamageCounterHistoryTest, CountersAddedAreCountedByKindPutterAndPermanent)
{
    startGame();
    const int a = players[0]->getPlayerId();
    const int b = players[1]->getPlayerId();
    Server_Card *giant = move(players[0], "Test Giant", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(giant, nullptr);
    GameEventStorage ges;
    ASSERT_TRUE(
        mutators::setCardCounterByType(ges, a, zone(players[0], ZoneNames::TABLE), giant, QStringLiteral("+1/+1"), 2));
    game->offerZoneBatches(ges);
    EXPECT_EQ(count(game, "Count$CountersAddedThisTurn P1P1 You Creature.YouCtrl", a, b), 2);
    EXPECT_EQ(count(game, "Count$CountersAddedThisTurn Any You Creature", a, b), 2);
    EXPECT_EQ(count(game, "Count$CountersAddedThisTurn LORE You Creature", a, b), 0);
    EXPECT_EQ(count(game, "Count$CountersAddedThisTurn P1P1 You Creature", b, a), 0);
    EXPECT_EQ(count(game, "Count$CountersAddedThisTurn P1P1 Player Creature", b, a), 2);
    EXPECT_EQ(count(game, "Count$CountersAddedThisTurn Any You Card.Self", a, b, giant), 2);
    EXPECT_EQ(count(game, "Count$CountersAddedThisTurn Any You Card.Self", a, b), std::nullopt);
}

} // namespace
