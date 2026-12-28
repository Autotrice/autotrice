/** @file alter_repeat_test.cpp
 *  @brief Tests for ALTER-REPEAT: a Repeat with a fixed MaxRepeat$ (a literal, X paid, or a server-computed count)
 *         runs its RepeatSubAbility$ chain that many times in a row, then the Repeat link's own SubAbility$. The
 *         conditional forms stay manual. Scripts are made-up cards in Forge syntax plus real cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The global `RNG_Abstract *rng` is defined once for every movecard test in movecard_rng.cpp.
namespace
{

class LowestRng : public RNG_Abstract
{
public:
    int calls = 0;
    unsigned int rand(int min, int) override
    {
        ++calls;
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
    {"thrice", "Name:Test Thrice\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | MaxRepeat$ 3 | RepeatSubAbility$ DBLose | "
               "SubAbility$ DBGain\nSVar:DBLose:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2 | SubAbility$ "
               "DBDraw\nSVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ 1\nSVar:DBGain:DB$ GainLife | Defined$ You | "
               "LifeAmount$ 1\n"},
    {"xtimes", "Name:Test X Times\nManaCost:X B\nTypes:Sorcery\nA:SP$ Repeat | MaxRepeat$ X | RepeatSubAbility$ "
               "DBLose\nSVar:DBLose:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 1\nSVar:X:Count$xPaid\n"},
    {"counted", "Name:Test Counted\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | MaxRepeat$ Y | RepeatSubAbility$ "
                "DBLose\nSVar:DBLose:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 1\nSVar:Y:Count$Valid "
                "Creature.YouCtrl\n"},
    {"check", "Name:Test Check\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatSubAbility$ DBLose | RepeatCheckSVar$ "
              "Z | RepeatSVarCompare$ GE1\nSVar:DBLose:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ "
              "1\nSVar:Z:Count$Valid Creature.YouCtrl\n"},
    {"optional", "Name:Test Optional\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | MaxRepeat$ 2 | RepeatOptional$ True | "
                 "RepeatSubAbility$ DBLose\nSVar:DBLose:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 1\n"},
    {"aimed", "Name:Test Aimed\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | MaxRepeat$ 3 | ValidTgts$ Creature | "
              "RepeatSubAbility$ DBGrow\nSVar:DBGrow:DB$ PutCounter | Defined$ Targeted | CounterType$ P1P1 | "
              "CounterNum$ 1\n"},
    {"inner", "Name:Test Inner\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | MaxRepeat$ 2 | RepeatSubAbility$ "
              "DBHit\nSVar:DBHit:DB$ LoseLife | ValidTgts$ Player | LifeAmount$ 1\n"},
    {"huge", "Name:Test Huge\nManaCost:X B\nTypes:Sorcery\nA:SP$ Repeat | MaxRepeat$ X | RepeatSubAbility$ "
             "DBLose\nSVar:DBLose:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 1\nSVar:X:Count$xPaid\n"},
};

/// The real script of @p file ("r/rakdos_charm.txt"), or an empty string (FORGE_CARDSFOLDER unset).
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"f/flock_of_rabid_sheep.txt", "flock"},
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
    for (const char *name : {"Test Thrice", "Test X Times", "Test Counted", "Test Check", "Test Optional", "Test Aimed",
                             "Test Inner", "Test Huge", "Flock of Rabid Sheep"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AlterRepeatTest : public ::testing::Test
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
        server.library.addTokenScript(
            "rabid_sheep", "Name:Rabid Sheep\nManaCost:no cost\nColors:green\nTypes:Creature Sheep\nPT:2/2\nOracle:\n");
        for (const auto &[file, name] : kRealScripts) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(name, text);
            }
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

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

int countOnTable(Server_Player *player, const QString &name)
{
    int n = 0;
    for (Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        n += card->getName().startsWith(name) ? 1 : 0;
    }
    return n;
}

TEST_F(AlterRepeatTest, FixedCountRunsTheChainThenTheTail)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Thrice", p);
    const int hand = handSize(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40 - 6) << "three passes of lose 2";
    EXPECT_EQ(handSize(p), hand + 3) << "each pass draws one";
    EXPECT_EQ(p->getLifeTotal(), 41) << "the Repeat's own SubAbility runs once, after the passes";
}

TEST_F(AlterRepeatTest, XPaidSetsTheCount)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test X Times", p);
    spell->setXPaid(4);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 36);
}

TEST_F(AlterRepeatTest, XZeroPlansNothingAndChangesNothing)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test X Times", p);
    spell->setXPaid(0);
    GameEventStorage ges;
    resolve(p, spell, ges); // zero passes plan no step: the resolver leaves the (empty) spell to the player
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(AlterRepeatTest, CountIsReadOnceWhenTheSpellResolves)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Bear"), nullptr);
    ASSERT_NE(put(p, "Test Bear"), nullptr);
    CAST(spell, "Test Counted", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
}

TEST_F(AlterRepeatTest, TooManyPassesStayManual)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Huge", p);
    spell->setXPaid(65);
    GameEventStorage ges;
    EXPECT_NE(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 40) << "a refusal changes nothing";
}

TEST_F(AlterRepeatTest, UndoPutsEverythingBack)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Thrice", p);
    const int hand = handSize(p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(handSize(p), hand);
}

TEST_F(AlterRepeatTest, ConditionalAndTargetedShapesStayManual)
{
    startGame();
    // RP1: with a creature out, Test Check's count never changes (LoseLife doesn't touch it), so the loop would run
    // for ever and the planner refuses it at the link cap; Test Inner stays manual outright.
    ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    for (const char *name : {"Test Check", "Test Inner"}) {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameEventStorage ges;
        EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk) << name;
        EXPECT_EQ(players[1]->getLifeTotal(), 40) << name;
    }
}

TEST_F(AlterRepeatTest, TheRepeatsOwnTargetIsPickedOnceAndEveryPassUsesIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    CAST(spell, "Test Aimed", p);
    Command_CreateArrow arrow;
    arrow.set_start_player_id(p->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(p->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(bear->getId());
    ResponseContainer rc(0);
    GameEventStorage arrowEvents;
    ASSERT_EQ(p->cmdCreateArrow(arrow, rc, arrowEvents), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const auto counters = [&] { return bear->getCounter(bear->counterIdForType(QStringLiteral("P1P1"))); };
    EXPECT_EQ(counters(), 3) << "three passes on the one target";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(counters(), 0);
}

TEST_F(AlterRepeatTest, OptionalRepeatAsksBetweenPasses)
{
    // T8-514: the first pass runs, then the caster is asked whether another runs; MaxRepeat$ 2 caps it.
    startGame();
    Server_Card *spell = put(players[0], "Test Optional", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::Confirm);
    EXPECT_EQ(players[1]->getLifeTotal(), 39) << "the first pass has run when the question comes";
    GameEventStorage answerGes;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, answerGes), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38) << "the first pass and the yes pass";
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "two passes is MaxRepeat$ 2";
}

TEST_F(AlterRepeatTest, ALiveCheckThatFailsAtOnceRunsTheFirstPassOnly)
{
    // RP1: the check counts creatures; with none out it fails after the first (always-run) pass.
    startGame();
    CAST(spell, "Test Check", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 39);
}

TEST_F(AlterRepeatTest, AutomationOffAutomatesNothing)
{
    startGame(false, false);
    Server_Card *spell = put(players[0], "Test Thrice", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(AlterRepeatTest, RealFlockFlipsXCoins)
{
    if (realScript("f/flock_of_rabid_sheep.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Flock of Rabid Sheep", p);
    spell->setXPaid(3);
    GameEventStorage ges;
    testRng.calls = 0;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(testRng.calls, 3) << "one coin flip per pass";
    const int sheep = countOnTable(p, "Rabid Sheep");
    EXPECT_TRUE(sheep == 0 || sheep == 3) << "a fixed coin wins every flip or none, got " << sheep;
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(countOnTable(p, "Rabid Sheep"), 0);
}

} // namespace
