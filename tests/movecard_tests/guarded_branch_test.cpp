#include "effect_handler_test_access.h"
#include "game/effect_handler.h"
#include "game/effects/guarded_effect.h"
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"measure",
     "Name:Test Measure\nManaCost:B\nTypes:Sorcery\nA:SP$ Token | TokenAmount$ 1 | TokenScript$ g_1_1_snake_test | "
     "TokenOwner$ You | SubAbility$ DBFork\nSVar:DBFork:DB$ Branch | BranchConditionSVar$ N | "
     "BranchConditionSVarCompare$ EQ1 | TrueSubAbility$ DBMore | FalseSubAbility$ DBGain\n"
     "SVar:N:Count$Valid Creature.YouCtrl\nSVar:DBMore:DB$ Token | TokenAmount$ 2 | TokenScript$ g_1_1_snake_test | "
     "TokenOwner$ You\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 5\n"},
    {"fall",
     "Name:Test Fall\nManaCost:B\nTypes:Sorcery\nA:SP$ Token | TokenAmount$ 1 | TokenScript$ g_1_1_snake_test | "
     "TokenOwner$ You | SubAbility$ DBFork\nSVar:DBFork:DB$ Branch | BranchConditionSVar$ N | "
     "BranchConditionSVarCompare$ GE3 | TrueSubAbility$ DBMore | FalseSubAbility$ DBGain\n"
     "SVar:N:Count$Valid Creature.YouCtrl\nSVar:DBMore:DB$ Token | TokenAmount$ 2 | TokenScript$ g_1_1_snake_test | "
     "TokenOwner$ You\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 5\n"},
    {"asks",
     "Name:Test Asks\nManaCost:B\nTypes:Sorcery\nA:SP$ Token | TokenAmount$ 1 | TokenScript$ g_1_1_snake_test | "
     "TokenOwner$ You | SubAbility$ DBFork\nSVar:DBFork:DB$ Branch | BranchConditionSVar$ N | "
     "BranchConditionSVarCompare$ GE1 | TrueSubAbility$ DBPick | FalseSubAbility$ DBGain\n"
     "SVar:N:Count$Valid Creature.YouCtrl\nSVar:DBPick:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose\n"
     "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 5\n"},
    {"rebound",
     "Name:Test Rebound\nManaCost:U\nTypes:Instant\nA:SP$ ChangeZone | ValidTgts$ Creature.YouCtrl | Origin$ "
     "Battlefield | Destination$ Hand | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | NumCards$ X | ConditionCheckSVar$ X "
     "| ConditionSVarCompare$ GE1\nSVar:X:Count$ValidHand Card.YouOwn\n"},
    {"gainer",
     "Name:Test Gainer\nManaCost:B\nTypes:Sorcery\nA:SP$ Token | TokenAmount$ 1 | TokenScript$ g_1_1_snake_test | "
     "TokenOwner$ You | SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3 | "
     "ConditionCheckSVar$ Y | ConditionSVarCompare$ GE1 | SubAbility$ DBTok\nSVar:DBTok:DB$ Token | TokenAmount$ 1 | "
     "TokenScript$ g_1_1_snake_test | TokenOwner$ You | ConditionCheckSVar$ Y | ConditionSVarCompare$ GE1\n"
     "SVar:Y:Count$Valid Creature.YouCtrl\n"},
    {"gainer2",
     "Name:Test Gainer Two\nManaCost:B\nTypes:Sorcery\nA:SP$ Token | TokenAmount$ 1 | TokenScript$ g_1_1_snake_test | "
     "TokenOwner$ You | SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3 | "
     "ConditionCheckSVar$ Y | ConditionSVarCompare$ GE2\nSVar:Y:Count$Valid Creature.YouCtrl\n"},
    {"tick",
     "Name:Test Tick\nManaCost:B\nTypes:Sorcery\nA:SP$ PutCounter | ValidTgts$ Creature.YouCtrl | CounterType$ P1P1 | "
     "CounterNum$ 1 | SubAbility$ DBFork\nSVar:DBFork:DB$ Branch | BranchConditionSVar$ N | "
     "BranchConditionSVarCompare$ "
     "GE1 | TrueSubAbility$ DBHit | FalseSubAbility$ DBGain\nSVar:N:Count$Valid Creature.YouCtrl+counters_GE1_P1P1\n"
     "SVar:DBHit:DB$ DealDamage | Defined$ You | NumDmg$ 3\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 5\n"},
    {"stepper",
     "Name:Test Stepper\nManaCost:B\nTypes:Sorcery\nA:SP$ Token | TokenAmount$ 1 | TokenScript$ g_1_1_snake_test | "
     "TokenOwner$ You | SubAbility$ DBStep\nSVar:DBStep:DB$ TestStep | LifeAmount$ 4 | ConditionCheckSVar$ Y | "
     "ConditionSVarCompare$ GE1\nSVar:Y:Count$Valid Creature.YouCtrl\n"},
    {"stepper2", "Name:Test Stepper Two\nManaCost:B\nTypes:Sorcery\nA:SP$ Token | TokenAmount$ 1 | TokenScript$ "
                 "g_1_1_snake_test | TokenOwner$ You | SubAbility$ DBStep\nSVar:DBStep:DB$ TestStep | LifeAmount$ 4 | "
                 "ConditionCheckSVar$ Y | ConditionSVarCompare$ GE2\nSVar:Y:Count$Valid Creature.YouCtrl\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Measure", "Test Fall", "Test Asks", "Test Rebound", "Test Gainer", "Test Gainer Two",
                             "Test Tick", "Test Stepper", "Test Stepper Two"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

int snakesOn(Server_Player *player)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        n += card->getTokenScript() == QLatin1String("g_1_1_snake_test") ? 1 : 0;
    }
    return n;
}

int partialNotices(const GameEventStorage &ges)
{
    int n = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                Event_GameLogNotice::CARD_PARTIALLY_RESOLVED) {
            ++n;
        }
    }
    return n;
}

/// An effect that only counts how often it ran.
class CountingEffect : public PlannedEffect
{
public:
    explicit CountingEffect(int *_runs) : runs(_runs)
    {
    }
    void execute(GameEventStorage &, QList<ResolveUndoStep> &undoSteps) override
    {
        ++*runs;
        undoSteps.append(ResolveUndoStep());
    }

private:
    int *runs;
};

/// B2: a handler that plans a shared Life step instead of an effect; the resolver gives it the link's guard.
class StepHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return QStringLiteral("TestStepFamily");
    }
    QStringList apis() const override
    {
        return {QStringLiteral("TestStep")};
    }
    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        resolvearms::Step step{resolvearms::Step::Life, {ctx.caster}, link.param(QStringLiteral("LifeAmount")).toInt()};
        out.steps.append(step);
        return {};
    }
    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return {};
    }
    void undo(Server_Game *, const ResolveUndoStep &, GameEventStorage &) const override
    {
    }
};

class GuardedBranchTest : public ::testing::Test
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
        rules::EffectCheck check;
        check.check = [](const rules::ScriptAbility &, bool) { return QStringList{}; };
        check.changesBoard = true;
        rules::EffectRegistry::instance().add(QStringLiteral("TestStep"), check);
        EffectHandlerTestAccess::add(std::make_shared<StepHandler>());
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addTokenScript("c_a_clue_draw", "Name:Clue Token\nManaCost:no cost\nTypes:Artifact Clue\n");
        server.library.addTokenScript(
            "g_1_1_snake_test", "Name:Snake Token\nManaCost:no cost\nTypes:Creature Snake\nPT:1/1\nColors:green\n");
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        rules::EffectRegistry::instance().remove(QStringLiteral("TestStep"));
        EffectHandlerTestAccess::remove(QStringLiteral("TestStepFamily"));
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
        keepAllOpeningHands(game);
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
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

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, target); // an arrow to a face-down card is refused: the resolve then has no target
        return resolve(caster, onStack);
    }

    /// Enters a card from hand onto the battlefield by a move, as a client would, and returns it.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }
};

/// Casts the untargeted spell @p name for player 0 and resolves it.
#define CAST_AND_RESOLVE(name, code)                                                                                   \
    Server_Card *spellCard = put(players[0], name, ZoneNames::STACK);                                                  \
    ASSERT_NE(spellCard, nullptr);                                                                                     \
    const Response::ResponseCode code = resolve(players[0], spellCard);

/// The true arm makes two more creatures, which would break the very count the false arm is told to wait for.
TEST_F(GuardedBranchTest, TrueArmDoesNotEnableFalseArm)
{
    startGame();
    CAST_AND_RESOLVE("Test Measure", code)
    ASSERT_EQ(code, Response::RespOk);
    EXPECT_EQ(snakesOn(players[0]), 3) << "one snake, then the true arm's two";
    EXPECT_EQ(players[0]->getLifeTotal(), 40) << "the false arm must not run after the true arm changed the count";
}

TEST_F(GuardedBranchTest, FalseArmRunsWhenConditionFails)
{
    startGame();
    CAST_AND_RESOLVE("Test Fall", code)
    ASSERT_EQ(code, Response::RespOk);
    EXPECT_EQ(snakesOn(players[0]), 1) << "the true arm did not run";
    EXPECT_EQ(players[0]->getLifeTotal(), 45);
}

TEST_F(GuardedBranchTest, UndoRevertsTakenArmOnly)
{
    startGame();
    CAST_AND_RESOLVE("Test Fall", code)
    ASSERT_EQ(code, Response::RespOk);
    ASSERT_EQ(players[0]->getLifeTotal(), 45);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(snakesOn(players[0]), 0);
}

/// P1c: the Branch counts what the PutCounter before it made, so the true arm (damage to its caster) runs.
TEST_F(GuardedBranchTest, BranchAfterPutCounterMeasuresTheNewCounter)
{
    startGame();
    Server_Card *bear = enter(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(castAt(players[0], "Test Tick", bear), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 37) << "the counter was counted: the true arm hit the caster";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType(QStringLiteral("P1P1"))), 0);
}

/// The Branch measures its condition once: the gate calls its reader on the first step reached, whichever arm that is,
/// and every later step of either arm hears the same answer.
TEST_F(GuardedBranchTest, BranchMeasuredOnce)
{
    using guardedeffect::Verdict;
    for (const Verdict answer : {Verdict::Run, Verdict::Skip}) {
        auto gate = std::make_shared<guardedeffect::BranchGate>();
        int reads = 0;
        gate->reader = [&reads, answer](GameEventStorage &) {
            ++reads;
            return answer;
        };
        GameEventStorage ges;
        const guardedeffect::Reader trueArm = guardedeffect::armReader(gate, true);
        const guardedeffect::Reader falseArm = guardedeffect::armReader(gate, false);
        const Verdict expectTrue = answer == Verdict::Run ? Verdict::Run : Verdict::Skip;
        const Verdict expectFalse = answer == Verdict::Run ? Verdict::Skip : Verdict::Run;
        EXPECT_EQ(falseArm(ges), expectFalse);
        EXPECT_EQ(trueArm(ges), expectTrue);
        EXPECT_EQ(trueArm(ges), expectTrue);
        EXPECT_EQ(falseArm(ges), expectFalse);
        EXPECT_EQ(reads, 1);
    }
}

TEST_F(GuardedBranchTest, UnreadableAtRunTimeReportsPartialOnce)
{
    auto gate = std::make_shared<guardedeffect::BranchGate>();
    int reads = 0;
    gate->reader = [&reads](GameEventStorage &) {
        ++reads;
        return guardedeffect::Verdict::Unreadable;
    };
    int runs = 0;
    GameEventStorage ges;
    QList<ResolveUndoStep> undoSteps;
    for (bool trueArm : {true, false, true}) {
        GuardedEffect step(guardedeffect::armReader(gate, trueArm), {std::make_shared<CountingEffect>(&runs)}, 0,
                           QStringLiteral("Test Card"), QStringLiteral("the Branch step"));
        step.execute(ges, undoSteps);
    }
    EXPECT_EQ(runs, 0) << "neither arm runs when the condition can't be read";
    EXPECT_TRUE(undoSteps.isEmpty());
    EXPECT_EQ(partialNotices(ges), 1) << "reported once for the whole Branch";
    EXPECT_EQ(reads, 1);
}

TEST_F(GuardedBranchTest, PromptedBranchArmStillStaysManual)
{
    startGame();
    CAST_AND_RESOLVE("Test Asks", code)
    EXPECT_NE(code, Response::RespOk);
    EXPECT_EQ(snakesOn(players[0]), 0) << "a refusal changes nothing";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

/// A draw that counts the hand: the bounce puts the creature there, so the draw takes one card, not the none the plan
/// saw. The step is guarded by the same count.
TEST_F(GuardedBranchTest, DrawAfterBounceCountsTheNewBoard)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    Server_CardZone *hand = players[0]->getZones().value(ZoneNames::HAND);
    ASSERT_EQ(hand->getCards().size(), 0);
    const int library = int(players[0]->getZones().value(ZoneNames::DECK)->getCards().size());
    ASSERT_EQ(castAt(players[0], "Test Rebound", bear), Response::RespOk);
    EXPECT_EQ(hand->getCards().size(), 2) << "the bounced bear, and the one card the new hand size asked for";
    EXPECT_EQ(int(players[0]->getZones().value(ZoneNames::DECK)->getCards().size()), library - 2 + 1 - 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(hand->getCards().size(), 0);
}

TEST_F(GuardedBranchTest, BuiltInGainLifeAndTokenGuarded)
{
    startGame();
    {
        CAST_AND_RESOLVE("Test Gainer", code)
        ASSERT_EQ(code, Response::RespOk);
        EXPECT_EQ(players[0]->getLifeTotal(), 43) << "the snake just made counts for the condition of the next step";
        EXPECT_EQ(snakesOn(players[0]), 2);
    }
    {
        CAST_AND_RESOLVE("Test Gainer Two", code)
        ASSERT_EQ(code, Response::RespOk);
        EXPECT_EQ(players[0]->getLifeTotal(), 46) << "three snakes now: the count reaches two";
    }
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 43);
    EXPECT_EQ(snakesOn(players[0]), 2);
}

TEST_F(GuardedBranchTest, HandlerStepRunsWhenItsGuardHolds)
{
    startGame();
    CAST_AND_RESOLVE("Test Stepper", code)
    ASSERT_EQ(code, Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 44) << "the snake just made counts for the guard of the handler's step";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(GuardedBranchTest, HandlerStepIsSkippedWhenItsGuardFails)
{
    startGame();
    CAST_AND_RESOLVE("Test Stepper Two", code)
    ASSERT_EQ(code, Response::RespOk);
    EXPECT_EQ(snakesOn(players[0]), 1);
    EXPECT_EQ(players[0]->getLifeTotal(), 40) << "only one creature: the guard fails, so the step does nothing";
}

} // namespace
