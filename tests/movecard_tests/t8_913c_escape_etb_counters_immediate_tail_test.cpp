/** @file t8_913c_escape_etb_counters_immediate_tail_test.cpp
 *  @brief t8-913c: Pharika's Spawn escapes with counters and its ImmediateTrigger sacrifice tail runs: t8-913c:
 * Pharika's Spawn escapes with counters and its ImmediateTrigger sacrifice tail runs Uses made-up scripts only.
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
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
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
    {"spawn", "Name:Test Spawn\nManaCost:2 B\nTypes:Creature Gorgon\nPT:0/0\nK:Escape:B\n"
              "R:Event$ Moved | ValidCard$ Card.Self+escaped | Destination$ Battlefield | ReplaceWith$ ETBCounters\n"
              "SVar:ETBCounters:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ETB$ True | CounterNum$ 2 | "
              "SubAbility$ DBTrigger\n"
              "SVar:DBTrigger:DB$ ImmediateTrigger | Execute$ DBSac\n"
              "SVar:DBSac:DB$ Sacrifice | Defined$ Player.Opponent | SacValid$ Creature.nonGorgon\n"},
    {"badspawn", "Name:Test Bad Spawn\nManaCost:2 B\nTypes:Creature Gorgon\nPT:0/0\nK:Escape:B\n"
                 "R:Event$ Moved | ValidCard$ Card.Self+escaped | Destination$ Battlefield | ReplaceWith$ ETBCounters\n"
                 "SVar:ETBCounters:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ETB$ True | CounterNum$ 2 | "
                 "SubAbility$ DBTrigger\n"
                 "SVar:DBTrigger:DB$ ImmediateTrigger | Execute$ Missing\n"},
    // The reflexive chain reads Defined$ Remembered: the entering card (the enter batch seeds it).
    {"marker", "Name:Test Marker Spawn\nManaCost:2 B\nTypes:Creature Gorgon\nPT:0/0\nK:Escape:B\n"
               "R:Event$ Moved | ValidCard$ Card.Self+escaped | Destination$ Battlefield | ReplaceWith$ ETBCounters\n"
               "SVar:ETBCounters:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ETB$ True | CounterNum$ 2 | "
               "SubAbility$ DBTrigger\n"
               "SVar:DBTrigger:DB$ ImmediateTrigger | Execute$ DBMark | RememberObjects$ Remembered\n"
               "SVar:DBMark:DB$ PutCounter | Defined$ Remembered | CounterType$ CHARGE | CounterNum$ 1\n"},
    // The reflexive chain reads the trigger's event amount, and the trigger carries none (no TriggerAmount$).
    {"countspawn",
     "Name:Test Count Spawn\nManaCost:2 B\nTypes:Creature Gorgon\nPT:0/0\nK:Escape:B\n"
     "R:Event$ Moved | ValidCard$ Card.Self+escaped | Destination$ Battlefield | ReplaceWith$ ETBCounters\n"
     "SVar:ETBCounters:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ETB$ True | CounterNum$ 2 | "
     "SubAbility$ DBTrigger\n"
     "SVar:DBTrigger:DB$ ImmediateTrigger | Execute$ DBDrain\n"
     "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ X\n"
     "SVar:X:TriggerCount$Amount\n"},
    {"gorgon", "Name:Test Gorgon\nManaCost:1 B\nTypes:Creature Gorgon\nPT:1/1\n"},
    // The reflexive chain sacrifices, then (a second link of the Execute$ chain) drains each opponent.
    {"deepspawn",
     "Name:Test Deep Spawn\nManaCost:2 B\nTypes:Creature Gorgon\nPT:0/0\nK:Escape:B\n"
     "R:Event$ Moved | ValidCard$ Card.Self+escaped | Destination$ Battlefield | ReplaceWith$ ETBCounters\n"
     "SVar:ETBCounters:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ETB$ True | CounterNum$ 2 | "
     "SubAbility$ DBTrigger\n"
     "SVar:DBTrigger:DB$ ImmediateTrigger | Execute$ DBSac\n"
     "SVar:DBSac:DB$ Sacrifice | Defined$ Player.Opponent | SacValid$ Creature.nonGorgon | SubAbility$ DBDrain\n"
     "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 1\n"},
    // The same chain, with a key the chain check does not read on its second link.
    {"deepbadspawn",
     "Name:Test Deep Bad Spawn\nManaCost:2 B\nTypes:Creature Gorgon\nPT:0/0\nK:Escape:B\n"
     "R:Event$ Moved | ValidCard$ Card.Self+escaped | Destination$ Battlefield | ReplaceWith$ ETBCounters\n"
     "SVar:ETBCounters:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ETB$ True | CounterNum$ 2 | "
     "SubAbility$ DBTrigger\n"
     "SVar:DBTrigger:DB$ ImmediateTrigger | Execute$ DBSac\n"
     "SVar:DBSac:DB$ Sacrifice | Defined$ Player.Opponent | SacValid$ Creature.nonGorgon | SubAbility$ DBDrain\n"
     "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 1 | NotARealKey$ True\n"},
    // The reflexive trigger carries the entering card: its chain drains by the carried card's power, then the carried
    // card's controller draws (Viviens Invocation's `TriggerRemembered$CardPower`, `Defined$ RememberedController`).
    // The reflexive trigger carries the entering card, gated on it as Forge's own reflexive chains are (Caldera
    // Breaker, Cemetery Desecrator: `ConditionDefined$ Remembered | ConditionPresent$ Card`). Its chain drains by the
    // carried card's mana value, then by how many cards it carries.
    {"valuespawn",
     "Name:Test Value Spawn\nManaCost:2 B\nTypes:Creature Gorgon\nPT:0/0\nK:Escape:B\n"
     "R:Event$ Moved | ValidCard$ Card.Self+escaped | Destination$ Battlefield | ReplaceWith$ ETBCounters\n"
     "SVar:ETBCounters:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ETB$ True | CounterNum$ 2 | "
     "SubAbility$ DBTrigger\n"
     "SVar:DBTrigger:DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | "
     "Execute$ DBDrain | RememberObjects$ Remembered\n"
     "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ X | SubAbility$ DBDrainCount\n"
     "SVar:DBDrainCount:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ Y\n"
     "SVar:X:TriggerRemembered$CardManaCost\n"
     "SVar:Y:TriggerRemembered$Amount\n"},
    {"carryspawn",
     "Name:Test Carry Spawn\nManaCost:2 B\nTypes:Creature Gorgon\nPT:0/0\nK:Escape:B\n"
     "R:Event$ Moved | ValidCard$ Card.Self+escaped | Destination$ Battlefield | ReplaceWith$ ETBCounters\n"
     "SVar:ETBCounters:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | ETB$ True | CounterNum$ 2 | "
     "SubAbility$ DBTrigger\n"
     "SVar:DBTrigger:DB$ ImmediateTrigger | Execute$ DBDrain | RememberObjects$ Remembered\n"
     "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ X | SubAbility$ DBDraw\n"
     "SVar:DBDraw:DB$ Draw | Defined$ RememberedController | NumCards$ 1\n"
     "SVar:X:TriggerRemembered$CardPower\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    deck.addCard("Test Spawn", "main");
    deck.addCard("Test Bad Spawn", "main");
    deck.addCard("Test Gorgon", "main");
    deck.addCard("Test Marker Spawn", "main");
    deck.addCard("Test Count Spawn", "main");
    deck.addCard("Test Deep Spawn", "main");
    deck.addCard("Test Deep Bad Spawn", "main");
    deck.addCard("Test Carry Spawn", "main");
    deck.addCard("Test Value Spawn", "main");
    return deck.writeToString_Native().toStdString();
}

class T8913cEscapeEtbCountersImmediateTailTest : public ::testing::Test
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

    static QString noticeText(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }
};

static int countersOf(Server_Card *card)
{
    int total = 0;
    for (int n : card->getCounters()) {
        total += n;
    }
    return total;
}

int bodies(Server_Player *player, const char *name)
{
    int n = 0;
    for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        n += card->getName() == QLatin1String(name) ? 1 : 0;
    }
    return n;
}

TEST_F(T8913cEscapeEtbCountersImmediateTailTest, EscapedEntersWithCountersAndOpponentsSacrificeNonGorgons)
{
    startGame();
    for (int i = 1; i <= 2; ++i) {
        put(players[i], "Test Bear");
    }
    put(players[1], "Test Gorgon");
    Server_Card *spawn = put(players[0], "Test Spawn", ZoneNames::GRAVE);
    ASSERT_NE(spawn, nullptr);
    CardToMove move;
    move.set_card_id(spawn->getId());
    GameEventStorage cast;
    ASSERT_EQ(players[0]->moveCard(cast, zone(players[0], ZoneNames::GRAVE), {&move},
                                   zone(players[0], ZoneNames::STACK), 0, 0),
              Response::RespOk);
    Server_Card *onStack = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], onStack, ges), Response::RespOk);
    Server_Card *entered = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == "Test Spawn") {
            entered = card;
        }
    }
    ASSERT_NE(entered, nullptr) << noticeText(ges).toStdString();
    EXPECT_EQ(countersOf(entered), 2);
    // the reflexive trigger waits on the stack
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1) << noticeText(ges).toStdString();
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], stack.last(), ges2), Response::RespOk) << noticeText(ges2).toStdString();
    EXPECT_EQ(bodies(players[1], "Test Bear"), 0);
    EXPECT_EQ(bodies(players[2], "Test Bear"), 0);
    EXPECT_EQ(bodies(players[1], "Test Gorgon"), 1);
}

TEST_F(T8913cEscapeEtbCountersImmediateTailTest, HardCastGetsNoCountersAndNoSacrifice)
{
    startGame();
    put(players[1], "Test Bear");
    Server_Card *spawn = put(players[0], "Test Spawn", ZoneNames::STACK);
    ASSERT_NE(spawn, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spawn, ges), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(bodies(players[1], "Test Bear"), 1);
}

TEST_F(T8913cEscapeEtbCountersImmediateTailTest, UnreadableExecuteStillRefuses)
{
    startGame();
    Server_Card *spawn = put(players[0], "Test Bad Spawn", ZoneNames::GRAVE);
    ASSERT_NE(spawn, nullptr);
    CardToMove move;
    move.set_card_id(spawn->getId());
    GameEventStorage cast;
    ASSERT_EQ(players[0]->moveCard(cast, zone(players[0], ZoneNames::GRAVE), {&move},
                                   zone(players[0], ZoneNames::STACK), 0, 0),
              Response::RespOk);
    Server_Card *onStack = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage ges;
    resolve(players[0], onStack, ges);
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == "Test Bad Spawn") {
            EXPECT_EQ(countersOf(card), 0);
        }
    }
}

// An Execute$ chain that reads TriggerCount$Amount with no TriggerAmount$ on the trigger: the line is refused before
// anything enters, so the card gets no counters, no reflexive trigger is offered and no life is lost.
TEST_F(T8913cEscapeEtbCountersImmediateTailTest, TriggerCountAmountWithoutTriggerAmountRefusesBeforeEntering)
{
    startGame();
    Server_Card *spawn = put(players[0], "Test Count Spawn", ZoneNames::GRAVE);
    ASSERT_NE(spawn, nullptr);
    CardToMove move;
    move.set_card_id(spawn->getId());
    GameEventStorage cast;
    ASSERT_EQ(players[0]->moveCard(cast, zone(players[0], ZoneNames::GRAVE), {&move},
                                   zone(players[0], ZoneNames::STACK), 0, 0),
              Response::RespOk);
    Server_Card *onStack = zone(players[0], ZoneNames::STACK)->getCards().last();
    const int lifeBefore = players[1]->getLifeTotal();
    GameEventStorage ges;
    resolve(players[0], onStack, ges);
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == "Test Count Spawn") {
            EXPECT_EQ(countersOf(card), 0) << noticeText(ges).toStdString();
        }
    }
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        EXPECT_EQ(card->getName(), QString("Test Count Spawn")) << "no reflexive trigger is offered";
    }
    EXPECT_EQ(players[1]->getLifeTotal(), lifeBefore);
}

// seededRemembered={card}: the enter batch's Remembered is the entering card, so the reflexive chain's `Defined$
// Remembered` binds to it (not to the bear on the table or to nothing).
TEST_F(T8913cEscapeEtbCountersImmediateTailTest, RememberedInTheReflexiveChainIsTheEnteringCard)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *spawn = put(players[0], "Test Marker Spawn", ZoneNames::GRAVE);
    ASSERT_NE(spawn, nullptr);
    CardToMove move;
    move.set_card_id(spawn->getId());
    GameEventStorage cast;
    ASSERT_EQ(players[0]->moveCard(cast, zone(players[0], ZoneNames::GRAVE), {&move},
                                   zone(players[0], ZoneNames::STACK), 0, 0),
              Response::RespOk);
    Server_Card *onStack = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], onStack, ges), Response::RespOk);
    Server_Card *entered = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == "Test Marker Spawn") {
            entered = card;
        }
    }
    ASSERT_NE(entered, nullptr) << noticeText(ges).toStdString();
    EXPECT_EQ(countersOf(entered), 2);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1) << noticeText(ges).toStdString();
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], stack.last(), ges2), Response::RespOk) << noticeText(ges2).toStdString();
    EXPECT_EQ(countersOf(entered), 3) << noticeText(ges2).toStdString();
    EXPECT_EQ(countersOf(bear), 0);
}

// Undo is symmetric: undoing the enter puts the card back on the stack as the escaped spell it was (no counters, its
// graveyard cast still recorded, so escaping is again what resolves) and drops the reflexive trigger's offer; undoing
// the trigger's resolve takes its effect back and leaves the entered card as it was. The other permanents are
// untouched.
TEST_F(T8913cEscapeEtbCountersImmediateTailTest, EnterThenUndoRestoresTheState)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *otherBear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(otherBear, nullptr);
    const int tableBefore = zone(players[0], ZoneNames::TABLE)->getCards().size();
    const int otherTableBefore = zone(players[1], ZoneNames::TABLE)->getCards().size();
    Server_Card *spawn = put(players[0], "Test Marker Spawn", ZoneNames::GRAVE);
    ASSERT_NE(spawn, nullptr);
    CardToMove move;
    move.set_card_id(spawn->getId());
    GameEventStorage cast;
    ASSERT_EQ(players[0]->moveCard(cast, zone(players[0], ZoneNames::GRAVE), {&move},
                                   zone(players[0], ZoneNames::STACK), 0, 0),
              Response::RespOk);
    Server_Card *onStack = zone(players[0], ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(onStack->getCastFromZone(), QString(ZoneNames::GRAVE)) << "the spell was cast with escape";
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], onStack, ges), Response::RespOk);
    ASSERT_EQ(bodies(players[0], "Test Marker Spawn"), 1);
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1);

    // Resolve the reflexive trigger, then undo that resolve.
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], zone(players[0], ZoneNames::STACK)->getCards().last(), ges2), Response::RespOk);
    Server_Card *entered = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == "Test Marker Spawn") {
            entered = card;
        }
    }
    ASSERT_NE(entered, nullptr);
    EXPECT_EQ(countersOf(entered), 3);
    GameEventStorage undo1;
    ASSERT_EQ(undoResolve(players[0], undo1), Response::RespOk);
    entered = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == "Test Marker Spawn") {
            entered = card;
        }
    }
    ASSERT_NE(entered, nullptr);
    EXPECT_EQ(countersOf(entered), 2) << "the trigger's counter is taken back";
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1) << "the trigger is back on the stack";

    // Undo the enter itself.
    GameEventStorage undo2;
    ASSERT_EQ(undoResolve(players[0], undo2), Response::RespOk);
    EXPECT_EQ(bodies(players[0], "Test Marker Spawn"), 0);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1) << "only the escaped spell is back on the stack";
    EXPECT_EQ(stack.last()->getName(), QString("Test Marker Spawn")) << "the reflexive trigger's offer is gone";
    EXPECT_EQ(countersOf(stack.last()), 0);
    EXPECT_EQ(stack.last()->getCastFromZone(), QString(ZoneNames::GRAVE))
        << "the spell is still the graveyard (escape) cast, so escape applies again";
    // The other permanents are as they were.
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), tableBefore);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), otherTableBefore);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(bear));
    EXPECT_TRUE(zone(players[1], ZoneNames::TABLE)->getCards().contains(otherBear));
    EXPECT_EQ(countersOf(bear), 0);
    EXPECT_EQ(countersOf(otherBear), 0);

    // And the restored spell resolves again the same way: it escapes with its counters and offers the trigger.
    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], stack.last(), again), Response::RespOk) << noticeText(again).toStdString();
    EXPECT_EQ(bodies(players[0], "Test Marker Spawn"), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1) << noticeText(again).toStdString();
}

// A refused link deep in the reflexive trigger's Execute$ chain refuses the enter before anything changes: the card
// gets no counters, no reflexive trigger is offered and no opponent sacrifices or loses life. (The veto reason it is
// refused with is pinned in g9_enter_followups_test.)
TEST_F(T8913cEscapeEtbCountersImmediateTailTest, RefusedLinkDeepInExecuteChainRefusesBeforeEntering)
{
    startGame();
    put(players[1], "Test Bear");
    Server_Card *spawn = put(players[0], "Test Deep Bad Spawn", ZoneNames::GRAVE);
    ASSERT_NE(spawn, nullptr);
    CardToMove move;
    move.set_card_id(spawn->getId());
    GameEventStorage cast;
    ASSERT_EQ(players[0]->moveCard(cast, zone(players[0], ZoneNames::GRAVE), {&move},
                                   zone(players[0], ZoneNames::STACK), 0, 0),
              Response::RespOk);
    Server_Card *onStack = zone(players[0], ZoneNames::STACK)->getCards().last();
    const int lifeBefore = players[1]->getLifeTotal();
    GameEventStorage ges;
    resolve(players[0], onStack, ges);
    const QString notice = noticeText(ges);
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == "Test Deep Bad Spawn") {
            EXPECT_EQ(countersOf(card), 0) << notice.toStdString();
        }
    }
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        EXPECT_EQ(card->getName(), QString("Test Deep Bad Spawn")) << "no reflexive trigger is offered";
    }
    EXPECT_EQ(bodies(players[1], "Test Bear"), 1);
    EXPECT_EQ(players[1]->getLifeTotal(), lifeBefore);
}

// An accepted Execute$ chain of two links resolves both, and undo takes back exactly what each step did: undoing the
// trigger's resolve returns the sacrificed bears and the lost life, undoing the enter returns the spell to the stack.
TEST_F(T8913cEscapeEtbCountersImmediateTailTest, DeepExecuteChainResolvesAndUndoesSymmetrically)
{
    startGame();
    Server_Card *bear1 = put(players[1], "Test Bear");
    Server_Card *bear2 = put(players[2], "Test Bear");
    ASSERT_NE(bear1, nullptr);
    ASSERT_NE(bear2, nullptr);
    const int life1 = players[1]->getLifeTotal();
    const int life2 = players[2]->getLifeTotal();
    const int life0 = players[0]->getLifeTotal();
    Server_Card *spawn = put(players[0], "Test Deep Spawn", ZoneNames::GRAVE);
    ASSERT_NE(spawn, nullptr);
    CardToMove move;
    move.set_card_id(spawn->getId());
    GameEventStorage cast;
    ASSERT_EQ(players[0]->moveCard(cast, zone(players[0], ZoneNames::GRAVE), {&move},
                                   zone(players[0], ZoneNames::STACK), 0, 0),
              Response::RespOk);
    Server_Card *onStack = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], onStack, ges), Response::RespOk);
    ASSERT_EQ(bodies(players[0], "Test Deep Spawn"), 1) << noticeText(ges).toStdString();
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1) << noticeText(ges).toStdString();

    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], zone(players[0], ZoneNames::STACK)->getCards().last(), ges2), Response::RespOk)
        << noticeText(ges2).toStdString();
    EXPECT_EQ(bodies(players[1], "Test Bear"), 0);
    EXPECT_EQ(bodies(players[2], "Test Bear"), 0);
    EXPECT_EQ(players[1]->getLifeTotal(), life1 - 1);
    EXPECT_EQ(players[2]->getLifeTotal(), life2 - 1);
    EXPECT_EQ(players[0]->getLifeTotal(), life0);

    GameEventStorage undo1;
    ASSERT_EQ(undoResolve(players[0], undo1), Response::RespOk);
    EXPECT_TRUE(zone(players[1], ZoneNames::TABLE)->getCards().contains(bear1));
    EXPECT_TRUE(zone(players[2], ZoneNames::TABLE)->getCards().contains(bear2));
    EXPECT_EQ(players[1]->getLifeTotal(), life1);
    EXPECT_EQ(players[2]->getLifeTotal(), life2);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1) << "the trigger is back on the stack";
    Server_Card *entered = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == "Test Deep Spawn") {
            entered = card;
        }
    }
    ASSERT_NE(entered, nullptr);
    EXPECT_EQ(countersOf(entered), 2);

    GameEventStorage undo2;
    ASSERT_EQ(undoResolve(players[0], undo2), Response::RespOk);
    EXPECT_EQ(bodies(players[0], "Test Deep Spawn"), 0);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    EXPECT_EQ(stack.last()->getName(), QString("Test Deep Spawn")) << "the reflexive trigger's offer is gone";
    EXPECT_EQ(countersOf(stack.last()), 0);
    EXPECT_TRUE(zone(players[1], ZoneNames::TABLE)->getCards().contains(bear1));
    EXPECT_TRUE(zone(players[2], ZoneNames::TABLE)->getCards().contains(bear2));
    EXPECT_EQ(players[1]->getLifeTotal(), life1);
    EXPECT_EQ(players[2]->getLifeTotal(), life2);
}

// The chain reads the card the trigger carries (its power, its controller); it resolves and undoes as one unit each.
TEST_F(T8913cEscapeEtbCountersImmediateTailTest, CarriedCardChainResolvesAndUndoesSymmetrically)
{
    startGame();
    const int life1 = players[1]->getLifeTotal();
    const int life2 = players[2]->getLifeTotal();
    const int life0 = players[0]->getLifeTotal();
    Server_Card *spawn = put(players[0], "Test Carry Spawn", ZoneNames::GRAVE);
    ASSERT_NE(spawn, nullptr);
    CardToMove move;
    move.set_card_id(spawn->getId());
    GameEventStorage cast;
    ASSERT_EQ(players[0]->moveCard(cast, zone(players[0], ZoneNames::GRAVE), {&move},
                                   zone(players[0], ZoneNames::STACK), 0, 0),
              Response::RespOk);
    Server_Card *onStack = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], onStack, ges), Response::RespOk);
    ASSERT_EQ(bodies(players[0], "Test Carry Spawn"), 1) << noticeText(ges).toStdString();
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1) << noticeText(ges).toStdString();
    const int hand0 = zone(players[0], ZoneNames::HAND)->getCards().size();

    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], zone(players[0], ZoneNames::STACK)->getCards().last(), ges2), Response::RespOk)
        << noticeText(ges2).toStdString();
    EXPECT_EQ(players[1]->getLifeTotal(), life1 - 2) << "the carried card's power, with its two counters";
    EXPECT_EQ(players[2]->getLifeTotal(), life2 - 2);
    EXPECT_EQ(players[0]->getLifeTotal(), life0);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand0 + 1) << "the carried card's controller draws";

    GameEventStorage undo1;
    ASSERT_EQ(undoResolve(players[0], undo1), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), life1);
    EXPECT_EQ(players[2]->getLifeTotal(), life2);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand0);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1) << "the trigger is back on the stack";
    Server_Card *entered = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == "Test Carry Spawn") {
            entered = card;
        }
    }
    ASSERT_NE(entered, nullptr);
    EXPECT_EQ(countersOf(entered), 2);

    GameEventStorage undo2;
    ASSERT_EQ(undoResolve(players[0], undo2), Response::RespOk);
    EXPECT_EQ(bodies(players[0], "Test Carry Spawn"), 0);
    const QList<Server_Card *> stack = zone(players[0], ZoneNames::STACK)->getCards();
    ASSERT_EQ(stack.size(), 1);
    EXPECT_EQ(stack.last()->getName(), QString("Test Carry Spawn")) << "the reflexive trigger's offer is gone";
    EXPECT_EQ(countersOf(stack.last()), 0);
    EXPECT_EQ(players[1]->getLifeTotal(), life1);
    EXPECT_EQ(players[2]->getLifeTotal(), life2);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand0);
}

// The chain reads the carried card's mana value (3) and how many cards it carries (1); it resolves and undoes as one
// unit.
TEST_F(T8913cEscapeEtbCountersImmediateTailTest, CarriedManaValueAndAmountResolveAndUndo)
{
    startGame();
    const int life1 = players[1]->getLifeTotal();
    const int life2 = players[2]->getLifeTotal();
    Server_Card *spawn = put(players[0], "Test Value Spawn", ZoneNames::GRAVE);
    ASSERT_NE(spawn, nullptr);
    CardToMove move;
    move.set_card_id(spawn->getId());
    GameEventStorage cast;
    ASSERT_EQ(players[0]->moveCard(cast, zone(players[0], ZoneNames::GRAVE), {&move},
                                   zone(players[0], ZoneNames::STACK), 0, 0),
              Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], zone(players[0], ZoneNames::STACK)->getCards().last(), ges), Response::RespOk);
    ASSERT_EQ(bodies(players[0], "Test Value Spawn"), 1) << noticeText(ges).toStdString();
    ASSERT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1) << noticeText(ges).toStdString();

    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], zone(players[0], ZoneNames::STACK)->getCards().last(), ges2), Response::RespOk)
        << noticeText(ges2).toStdString();
    EXPECT_EQ(players[1]->getLifeTotal(), life1 - 3 - 1) << noticeText(ges2).toStdString();
    EXPECT_EQ(players[2]->getLifeTotal(), life2 - 3 - 1);

    GameEventStorage undo1;
    ASSERT_EQ(undoResolve(players[0], undo1), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), life1);
    EXPECT_EQ(players[2]->getLifeTotal(), life2);
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 1) << "the trigger is back on the stack";
}

} // namespace
