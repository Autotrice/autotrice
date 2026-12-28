/** @file t8_1042_targeted_mana_mill_cost_test.cpp
 *  @brief t8-1042: Mana ability with a Mill<N> cost and ValidTgts (stack path) pays the mill (The Warring Triad):
 * t8-1042: Mana ability with a Mill<N> cost and ValidTgts (stack path) pays the mill (The Warring Triad) Uses made-up
 * scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_mill_cost.h"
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/cost.h>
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
    {"triad", "Name:Test Triad\nManaCost:2\nTypes:Artifact\n"
              "A:AB$ Mana | Cost$ T Mill<1> | Defined$ Targeted | ValidTgts$ Player | Produced$ G\n"},
    {"triad2", "Name:Test Deep Triad\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ Mana | Cost$ T Mill<2> | Defined$ Targeted | ValidTgts$ Player | Produced$ G\n"},
    {"triadx", "Name:Test Wide Triad\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ Mana | Cost$ T Mill<X> | Defined$ Targeted | ValidTgts$ Player | Produced$ G | "
               "SVar$ X:Count$xPaid\n"},
    {"voidstone", "Name:Test Voidstone\nManaCost:2\nTypes:Enchantment\n"
                  "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card | Destination$ Graveyard | "
                  "ReplaceWith$ Exiled\nSVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | "
                  "Defined$ ReplacedCard\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Triad", "main");
    deck.addCard("Test Deep Triad", "main");
    deck.addCard("Test Wide Triad", "main");
    deck.addCard("Test Voidstone", "main");
    return deck.writeToString_Native().toStdString();
}

class T81042TargetedManaMillCostTest : public ::testing::Test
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

    void startGame(bool commander = false, bool automate = true)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static QList<int> topIds(Server_Player *player, int n)
    {
        QList<int> ids;
        const QList<Server_Card *> cards = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < n && i < cards.size(); ++i) {
            ids.append(cards[i]->getId());
        }
        return ids;
    }

    static bool abilityOnStack(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedAbility()) {
                return true;
            }
        }
        return false;
    }

    /// The reason of a RESOLVE_REFUSED notice in @p ges, empty when the activation was not refused.
    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
            }
        }
        return {};
    }
};

Response::ResponseCode activate(Server_Player *player, Server_Card *source, GameEventStorage &ges)
{
    Command_ActivateAbility cmd;
    cmd.set_card_id(source->getId());
    cmd.set_ability_index(0);
    cmd.set_pay_cost(true);
    ResponseContainer rc(0);
    return player->cmdActivateAbility(cmd, rc, ges);
}

int poolTotal(Server_Player *player)
{
    int total = 0;
    for (const Server_Counter *c : player->getCounters()) {
        if (c->getName().size() == 1 && QString("wubrgxc").contains(c->getName())) {
            total += c->getCount();
        }
    }
    return total;
}

TEST_F(T81042TargetedManaMillCostTest, ActivationMillsTheTopCardAndUndoPutsItBack)
{
    startGame();
    Server_Card *triad = put(players[0], "Test Triad");
    ASSERT_NE(triad, nullptr);
    const int library = zone(players[0], ZoneNames::DECK)->getCards().size();
    const int grave = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], triad, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library - 1);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), grave + 1);
    Server_Card *ability = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedAbility()) {
            ability = card;
        }
    }
    ASSERT_NE(ability, nullptr);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(players[0]->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(ability->getId());
    arrow.set_target_player_id(players[1]->getPlayerId());
    arrow.set_target_card_id(-1);
    ResponseContainer rc(0);
    GameEventStorage arrowGes;
    ASSERT_EQ(players[0]->cmdCreateArrow(arrow, rc, arrowGes), Response::RespOk);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], ability, resolveGes), Response::RespOk);
    EXPECT_EQ(poolTotal(players[1]), 1) << "the opponent gets one mana";
    EXPECT_EQ(poolTotal(players[0]), 0);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(poolTotal(players[1]), 0);
}

TEST_F(T81042TargetedManaMillCostTest, EmptyLibraryRefusesTheActivation)
{
    startGame();
    Server_Card *triad = put(players[0], "Test Triad");
    ASSERT_NE(triad, nullptr);
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    const int grave = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    while (!deck->getCards().isEmpty()) {
        CardToMove move;
        move.set_card_id(0);
        GameEventStorage g;
        ASSERT_EQ(players[0]->moveCard(g, deck, {&move}, zone(players[0], ZoneNames::EXILE), 0, 0), Response::RespOk);
    }
    GameEventStorage ges;
    EXPECT_EQ(activate(players[0], triad, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains(QStringLiteral("fewer than 1 cards to mill"))) << refusalOf(ges).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), grave);
}

// Pin (review-G5): the stack path pays Mill<2> with the top two cards, in order, and undoing the payment puts both
// back on top in the same order.
TEST_F(T81042TargetedManaMillCostTest, MillTwoTakesTheTopTwoAndUndoingThePaymentPutsThemBack)
{
    startGame();
    Server_Card *triad = put(players[0], "Test Deep Triad");
    ASSERT_NE(triad, nullptr);
    const int library = zone(players[0], ZoneNames::DECK)->getCards().size();
    const QList<int> top = topIds(players[0], 2);
    ASSERT_EQ(top.size(), 2);
    GameEventStorage ges;
    ASSERT_EQ(activate(players[0], triad, ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library - 2);
    Server_CardZone *grave = zone(players[0], ZoneNames::GRAVE);
    EXPECT_NE(grave->getCard(top[0]), nullptr);
    EXPECT_NE(grave->getCard(top[1]), nullptr);

    GameEventStorage undo;
    ASSERT_EQ(undoMana(players[0], undo), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library);
    EXPECT_EQ(topIds(players[0], 2), top) << "the milled cards are back on top, in order";
}

// Pin (review-G5): a short library refuses a Mill<2> activation and nothing changes.
TEST_F(T81042TargetedManaMillCostTest, ALibraryShortOfTheMillRefusesAndNothingChanges)
{
    startGame();
    Server_Card *triad = put(players[0], "Test Deep Triad");
    ASSERT_NE(triad, nullptr);
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    while (deck->getCards().size() > 1) {
        CardToMove move;
        move.set_card_id(0);
        GameEventStorage g;
        ASSERT_EQ(players[0]->moveCard(g, deck, {&move}, zone(players[0], ZoneNames::EXILE), 0, 0), Response::RespOk);
    }
    const int grave = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    GameEventStorage ges;
    EXPECT_EQ(activate(players[0], triad, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains(QStringLiteral("fewer than 2 cards to mill"))) << refusalOf(ges).toStdString();
    EXPECT_EQ(deck->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), grave);
    EXPECT_FALSE(triad->getTapped());
    EXPECT_FALSE(abilityOnStack(players[0]));
}

// Pin (review-G5): a replacement that sends the milled cards elsewhere (a graveyard-to-exile line) leaves the
// stack-path cost to the player: the ability goes on the stack unpaid and nothing is milled, exiled or tapped.
TEST_F(T81042TargetedManaMillCostTest, AReplacementOnTheMilledCardsLeavesTheCostUnpaid)
{
    startGame();
    ASSERT_NE(put(players[1], "Test Voidstone"), nullptr);
    Server_Card *triad = put(players[0], "Test Triad");
    ASSERT_NE(triad, nullptr);
    const int library = zone(players[0], ZoneNames::DECK)->getCards().size();
    const int grave = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    const int exile = zone(players[0], ZoneNames::EXILE)->getCards().size();
    GameEventStorage ges;
    EXPECT_EQ(activate(players[0], triad, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), grave);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), exile);
    EXPECT_FALSE(triad->getTapped());
    EXPECT_TRUE(abilityOnStack(players[0])) << "the ability waits for the player to pay by hand";
}

// Pin (review-G5): a `Mill<X>` cost is never a fixed mill cost: the shared reader skips it, so no path pays it.
TEST(MillCostReaderTest, MillXIsNotAFixedMillCost)
{
    const rules::Cost cost = rules::Cost::parse(QStringLiteral("T Mill<X>"));
    EXPECT_EQ(serverrules::millCostOf(cost), 0);
    for (const rules::CostPart &part : cost.parts) {
        EXPECT_FALSE(serverrules::isMillCostPart(part)) << part.kind.toStdString();
    }
    EXPECT_EQ(serverrules::millCostOf(rules::Cost::parse(QStringLiteral("T Mill<2>"))), 2);
}

// Pin (review-G5): an ability whose cost is `Mill<X>` is refused as not automated yet (the mana-cost reader has no
// fixed mill to pay), so nothing is milled, tapped or put on the stack; the player plays it by hand.
TEST_F(T81042TargetedManaMillCostTest, AMillXCostIsRefusedAndNothingIsMilled)
{
    startGame();
    Server_Card *triad = put(players[0], "Test Wide Triad");
    ASSERT_NE(triad, nullptr);
    const int library = zone(players[0], ZoneNames::DECK)->getCards().size();
    const int grave = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    GameEventStorage ges;
    EXPECT_EQ(activate(players[0], triad, ges), Response::RespFunctionNotAllowed) << "an unsupported shape";
    EXPECT_TRUE(refusalOf(ges).contains(QStringLiteral("mana-cost:Mill<X>"))) << refusalOf(ges).toStdString();
    EXPECT_FALSE(abilityOnStack(players[0]));
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), grave);
    EXPECT_FALSE(triad->getTapped()) << "a refusal changes nothing";
}

} // namespace
