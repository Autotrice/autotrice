/** @file train_t8_783_bid_life_test.cpp
 *  @brief Tests for BidLife: the caster opens the bidding, each player in turn order tops it or passes through a
 *         PICK_AMOUNTS prompt, and the high bidder is the remembered player with the high bid as the chosen number
 *         (Illicit Auction, Pain's Reward). Scripts are made up.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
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
    {"reward", "Name:Test Reward\nManaCost:2 B\nTypes:Sorcery\nA:SP$ BidLife | StartBidding$ Any | AILogic$ Min | "
               "AIBidMax$ 10 | BidSubAbility$ DBLoseLife\nSVar:DBLoseLife:DB$ LoseLife | Defined$ Remembered | "
               "LifeAmount$ X | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | Defined$ Remembered | NumCards$ 4\n"
               "SVar:X:Count$ChosenNumber\n"},
    {"auction", "Name:Test Auction\nManaCost:3 R R\nTypes:Sorcery\nA:SP$ BidLife | ValidTgts$ Creature | AILogic$ "
                "Min | AIBidMax$ 8 | BidSubAbility$ DBLoseLife\nSVar:DBLoseLife:DB$ LoseLife | Defined$ Remembered | "
                "LifeAmount$ X | SubAbility$ DBControl\nSVar:DBControl:DB$ GainControl | Defined$ Targeted | "
                "NewController$ Remembered\nSVar:X:Count$ChosenNumber\n"},
    {"contest",
     "Name:Test Contest\nManaCost:1 R R\nTypes:Instant\nA:SP$ BidLife | TargetType$ Spell | ValidTgts$ "
     "Card | TgtZone$ Stack | OtherBidder$ TargetedController | StartBidding$ 1 | BidSubAbility$ DBLoseLife\n"
     "SVar:DBLoseLife:DB$ LoseLife | Defined$ Remembered | LifeAmount$ X\nSVar:X:Count$ChosenNumber\n"},
};

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Reward", "Test Auction", "Test Contest"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class BidLifeTest : public ::testing::Test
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

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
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

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode bidAnswer(Server_Player *player, unsigned promptId, int amount, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_amount(amount);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

static int onTable(Server_Player *p, const QString &name)
{
    int n = 0;
    for (Server_Card *c : p->getZones().value(ZoneNames::TABLE)->getCards()) {
        n += c->getName() == name;
    }
    return n;
}

static int inZone(Server_Player *p, const char *z, const QString &name)
{
    int n = 0;
    for (Server_Card *c : p->getZones().value(z)->getCards()) {
        n += c->getName() == name;
    }
    return n;
}

#define ANSWER(who, amount)                                                                                            \
    do {                                                                                                               \
        ASSERT_NE(game->getPendingResolve(), nullptr);                                                                 \
        EXPECT_EQ(game->getPendingResolve()->responderId, players[who]->getPlayerId());                                \
        GameEventStorage ev;                                                                                           \
        ASSERT_EQ(bidAnswer(players[who], game->getPendingResolve()->promptId, amount, ev), Response::RespOk);         \
    } while (false)

TEST_F(BidLifeTest, TheOpponentTopsAndWinsThenLosesLifeAndDrawsFour)
{
    startGame();
    CAST(spell, "Test Reward", players[0]);
    const int hand = handSize(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ANSWER(0, 2); // the caster opens at 2
    ANSWER(1, 5); // the opponent tops it
    ANSWER(0, 0); // the caster passes
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getLifeTotal(), 35) << "the high bidder loses the high bid";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(handSize(players[1]), hand + 4) << "and draws four cards";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(handSize(players[1]), hand);
}

TEST_F(BidLifeTest, AStandingOpeningBidIsWonByTheCaster)
{
    startGame();
    CAST(spell, "Test Reward", players[0]);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ANSWER(0, 3);
    ANSWER(1, 0); // the opponent passes: the bid stands
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 37);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(handSize(players[0]), hand + 4);
}

TEST_F(BidLifeTest, ABidThatDoesNotTopTheHighBidStopsTheResolve)
{
    startGame();
    CAST(spell, "Test Reward", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ANSWER(0, 4);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage ev;
    bidAnswer(players[1], game->getPendingResolve()->promptId, 3, ev);
    EXPECT_EQ(players[0]->getLifeTotal(), 40) << "nothing ran on a bad bid";
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(BidLifeTest, ABidderMayBidMoreLifeThanTheyHave)
{
    startGame();
    CAST(spell, "Test Reward", players[0]);
    setPool(players[1], "life", 3);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ANSWER(0, 3);
    ANSWER(1, 7); // more than the 3 life they have: life is lost on resolution, not paid
    ANSWER(0, 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getLifeTotal(), 3 - 7);
}

TEST_F(BidLifeTest, NobodyBidsWhenTheAuctionHasNoArrow)
{
    startGame();
    CAST(spell, "Test Auction", players[0]);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no bidding prompt for a spell with no target";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(BidLifeTest, NobodyBidsWhenTheAuctionTargetHasLeft)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Auction", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    move(players[1], bear, ZoneNames::TABLE, ZoneNames::GRAVE);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "the target is gone: the spell fizzles without bidding";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(BidLifeTest, TheWinningBidderGainsControlOfTheTargetCreature)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Auction", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ANSWER(1, 0);
    // no StartBidding$: the caster opens at 0, and the opponent passes, so the 0 bid stands
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 0);
}

TEST_F(BidLifeTest, ABidWonByTheOpponentTakesTheCreatureAndUndoGivesItBack)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Auction", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ANSWER(1, 4);
    ANSWER(0, 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getLifeTotal(), 36);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 0);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(BidLifeTest, AutomationOffAsksNothing)
{
    startGame(false, false);
    CAST(spell, "Test Reward", players[0]);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST(BidLifeSupport, OtherBiddersStayManual)
{
    const rules::FaceSupport s =
        rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kScripts[4][1])).faces[0]);
    ASSERT_FALSE(s.abilities.isEmpty());
    EXPECT_FALSE(s.abilities[0].supported);
    EXPECT_TRUE(s.abilities[0].reasons.contains(QStringLiteral("param:BidLife.OtherBidder")));
}

TEST(BidLifeSupport, TheBiddingCardsAreSupported)
{
    for (const int i : {2, 3}) {
        const rules::FaceSupport s =
            rules::checkSupport(rules::CardScript::parse(QString::fromLatin1(kScripts[i][1])).faces[0]);
        ASSERT_FALSE(s.abilities.isEmpty());
        EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(QLatin1String(", ")).toStdString();
    }
}

} // namespace
