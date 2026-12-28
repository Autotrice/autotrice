/** @file mana_effect_test.cpp
 *  @brief Tests for SP$ Mana / DB$ Mana (MANA-S9): the support check, adding the mana to the caster's pool on
 *         resolve and undoing it. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/gap_report.h>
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
    {"ritual", "Name:Test Ritual\nManaCost:R\nTypes:Instant\nA:SP$ Mana | Produced$ R | Amount$ 3\n"},
    {"mystery", "Name:Test Mixed\nManaCost:R\nTypes:Instant\nA:SP$ Mana | Produced$ W U\n"},
    {"anyc", "Name:Test Any\nManaCost:R\nTypes:Instant\nA:SP$ Mana | Produced$ Any | Amount$ 2\n"},
    {"gen", "Name:Test Gen\nManaCost:2\nTypes:Artifact\n"
            "A:AB$ PutCounter | Cost$ T | CounterType$ CHARGE | CounterNum$ 1 | SubAbility$ DBMana\n"
            "SVar:DBMana:DB$ Mana | Produced$ R | Amount$ X\nSVar:X:Count$CardCounters.CHARGE\n"},
    // Molten-Core Maestro's chain: a counter on itself, then mana equal to its power behind a gate.
    {"maestro", "Name:Test Maestro\nManaCost:1 R\nTypes:Creature Goblin Bard\nPT:2/2\n"
                "A:AB$ PutCounter | Cost$ T | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ DBMana\n"
                "SVar:DBMana:DB$ Mana | Produced$ R | Amount$ Y | ConditionCheckSVar$ X | ConditionSVarCompare$ GE1\n"
                "SVar:X:Count$Valid Creature.YouCtrl\nSVar:Y:Count$CardPower\n"},
    {"combo", "Name:Test Combo\nManaCost:R\nTypes:Sorcery\nA:SP$ Mana | Produced$ Combo Any | Amount$ 3\n"},
    {"combo1", "Name:Test Combo One\nManaCost:R\nTypes:Sorcery\nA:SP$ Mana | Produced$ Combo R G\n"},
    {"cull",
     "Name:Test Cull\nManaCost:2 B G\nTypes:Sorcery\n"
     "A:SP$ DestroyAll | ValidCards$ Permanent.nonLand+cmcLE2 | RememberDestroyed$ True | SubAbility$ DBAddMana\n"
     "SVar:DBAddMana:DB$ Mana | Produced$ Combo B G | Amount$ X | SubAbility$ DBCleanup\n"
     "SVar:X:Remembered$Amount\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"rimebound", "Name:Test Rimebound\nManaCost:R\nTypes:Sorcery\nA:SP$ Mana | Produced$ R | Amount$ 2 | "
                  "RestrictValid$ Spell.cmcGE4\n"},
    {"bauble", "Name:Test Bauble\nManaCost:1\nTypes:Artifact\n"},
    {"lasting", "Name:Test Lasting\nManaCost:R\nTypes:Instant\n"
                "A:SP$ Mana | Produced$ R | Amount$ 2 | PersistentMana$ True\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Ritual", "Test Mixed", "Test Any", "Test Gen", "Test Combo", "Test Combo One", "Test Maestro",
          "Test Cull", "Test Rimebound", "Test Lasting", "Test Bauble", "Test Bauble"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ManaEffectTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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

    static int pool(Server_Player *player, const QString &counterName)
    {
        for (const Server_Counter *c : player->getCounters()) {
            if (c->getName() == counterName) {
                return c->getCount();
            }
        }
        return 0;
    }
};

TEST_F(ManaEffectTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Mana | Produced$ R | Amount$ 3")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Mana | Produced$ W U")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Mana | Produced$ Any")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Mana | Produced$ Any | Amount$ 1")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Mana | Produced$ Combo Any | Amount$ 2")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Mana | Produced$ Combo B R")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Mana | Produced$ Combo B Bogus")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Mana | Produced$ W U | Amount$ 2")).isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Mana | Produced$ Any | PersistentMana$ True")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Mana | Produced$ R | PersistentMana$ Maybe")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ Mana | Produced$ R | Bogus$ 1")).isEmpty());
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ Mana | Produced$ Any | Amount$ 2 | RestrictValid$ Spell.cmcGE4")),
        QStringList{});
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Mana")), nullptr);
}

TEST_F(ManaEffectTest, PersistentManaStaysAsStepsAndPhasesEnd)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Lasting", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_EQ(pool(players[0], "r"), 2);
    for (int phase = game->getActivePhase() + 1; phase <= 10; ++phase) {
        game->setActivePhase(phase);
        EXPECT_EQ(pool(players[0], "r"), 2) << "phase " << phase;
    }
}

TEST_F(ManaEffectTest, ResolveAddsToThePoolAndUndoTakesItBack)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Ritual", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 0);
}

TEST_F(ManaEffectTest, SeveralColoursAndUndoRefusesWhenSpent)
{
    startGame();
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Mixed", ZoneNames::STACK)), Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_EQ(pool(players[0], "u"), 1);
    for (Server_Counter *c : players[0]->getCounters()) {
        if (c->getName() == QLatin1String("w")) {
            EXPECT_TRUE(c->setCount(0)); // spent
        }
    }
    EXPECT_EQ(undoResolve(players[0]), Response::RespContextError);
}

TEST_F(ManaEffectTest, AnyColourAsksOnceAndAddsAllOfIt)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Any", ZoneNames::STACK);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(pool(players[0], "r"), 0); // nothing changes until answered
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    cmd.add_option(3); // W U B R G: red
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 2);
    EXPECT_EQ(pool(players[0], "g"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 0);
}

TEST_F(ManaEffectTest, ComboAnySplitsTheAmountAndUndoTakesItBack)
{
    startGame();
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Combo", ZoneNames::STACK)), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(pool(players[0], "r"), 0);
    Command_PromptResponse bad;
    bad.set_prompt_id(game->getPendingResolve()->promptId);
    for (int a : {1, 1, 1, 1, 1}) { // five instead of three
        bad.add_amount(a);
    }
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(players[0]->cmdPromptResponse(bad, rc, ges), Response::RespContextError);
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    for (int a : {1, 0, 0, 2, 0}) { // W U B R G: one white, two red
        cmd.add_amount(a);
    }
    ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 1);
    EXPECT_EQ(pool(players[0], "r"), 2);
    EXPECT_EQ(pool(players[0], "g"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[0], "w"), 0);
    EXPECT_EQ(pool(players[0], "r"), 0);
}

TEST_F(ManaEffectTest, ComboOfTwoColoursOneManaPicksOne)
{
    startGame();
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Combo One", ZoneNames::STACK)), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    cmd.add_option(1); // R G: green
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_EQ(pool(players[0], "r"), 0);
}

TEST_F(ManaEffectTest, ComboAmountCountedByWhatTheSpellJustDestroyed)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bauble", ZoneNames::TABLE), nullptr);
    ASSERT_NE(put(players[1], "Test Bauble", ZoneNames::TABLE), nullptr);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Cull", ZoneNames::STACK)), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    for (int a : {1, 1}) { // B G: two permanents destroyed, so two mana
        cmd.add_amount(a);
    }
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(pool(players[0], "b"), 1);
    EXPECT_EQ(pool(players[0], "g"), 1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[0], "b"), 0);
    EXPECT_EQ(pool(players[0], "g"), 0);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(ManaEffectTest, CounterPlannedEarlierIsCountedByTheManaAmount)
{
    startGame();
    Server_Card *gen = put(players[0], "Test Gen", ZoneNames::TABLE);
    ASSERT_NE(gen, nullptr);
    Command_ActivateAbility act;
    act.set_card_id(gen->getId());
    act.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(act, rc, ges), Response::RespOk);
    Server_Card *token = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    ASSERT_EQ(resolve(players[0], token), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 1); // the counter put this resolve counts
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 0);
}
} // namespace

/// #2596: the amount is counted before the +1/+1 counter is on, so the server must not add that mana itself.
TEST_F(ManaEffectTest, ManaEqualToPowerAfterACounterFromTheSameAbilityIsLeftToThePlayer)
{
    startGame();
    Server_Card *maestro = put(players[0], "Test Maestro", ZoneNames::TABLE);
    ASSERT_NE(maestro, nullptr);
    maestro->setSummoningSick(false);
    Command_ActivateAbility act;
    act.set_card_id(maestro->getId());
    act.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    EXPECT_EQ(players[0]->cmdActivateAbility(act, rc, ges), Response::RespFunctionNotAllowed);
    EXPECT_TRUE(players[0]->getZones().value(ZoneNames::STACK)->getCards().isEmpty());
    EXPECT_FALSE(maestro->getTapped());
    EXPECT_EQ(pool(players[0], "r"), 0);
    EXPECT_TRUE(maestro->getCounters().isEmpty());
}

TEST_F(ManaEffectTest, RestrictedManaIsAddedAsALot)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Rimebound", ZoneNames::STACK);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 2);
    // F4-S5: the restriction is enforced by the ledger now, so no "spend it only" notice is posted.
    for (const GameEventStorageItem *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            EXPECT_NE(event.GetExtension(Event_GameLogNotice::ext).notice_type(),
                      Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
        }
    }
    EXPECT_EQ(players[0]->restrictedMana().total(rules::ManaPool::indexOf(QLatin1Char('R'))), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[0], "r"), 0);
}

namespace
{
void collectGap(void *context, const QString &code, const QString &detail)
{
    static_cast<QStringList *>(context)->append(code + QLatin1Char('|') + detail);
}
} // namespace

// A face-down spell has no readable script, so it stays manual; the refusal must not show its restriction either.
TEST_F(ManaEffectTest, FaceDownSpellIsRefusedAndShowsNoRestrictionText)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Rimebound", ZoneNames::STACK);
    spell->setFaceDown(true);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    QStringList gaps;
    {
        rules::GapHandlerScope scope(&collectGap, &gaps);
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespContextError);
    }
    EXPECT_EQ(pool(players[0], "r"), 0);
    for (const GameEventStorageItem *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
            EXPECT_EQ(notice.card_name().find("Rimebound"), std::string::npos) << notice.card_name();
            for (const char *secret : {"Rimebound", "mana value", "Spell.", "cmc"}) {
                EXPECT_EQ(notice.reason().find(secret), std::string::npos) << notice.reason();
            }
        }
    }
    for (const QString &gap : gaps) {
        EXPECT_FALSE(gap.contains(QStringLiteral("cmc"))) << gap.toStdString();
    }
}

TEST_F(ManaEffectTest, UnrestrictedManaPostsNoRestrictionNotice)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Ritual", ZoneNames::STACK);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    for (const GameEventStorageItem *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            EXPECT_NE(event.GetExtension(Event_GameLogNotice::ext).notice_type(),
                      Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
        }
    }
}

namespace
{

/// The reasons the one ability of a made-up face is refused for (empty when it is supported).
QStringList reasonsOf(const QString &script)
{
    rules::CardScriptLibrary library;
    library.addScript(QStringLiteral("h7"), QStringLiteral("Name:H7 Probe\nManaCost:1\nTypes:Instant\n") + script);
    const auto parsed = library.find(QStringLiteral("H7 Probe")).script;
    if (!parsed) {
        return {QStringLiteral("no-script")};
    }
    const rules::FaceSupport support = rules::checkSupport(parsed->faces.first());
    QStringList all;
    for (const rules::AbilitySupport &ability : support.abilities) {
        all += ability.reasons;
    }
    return all;
}

} // namespace

// H7: `Count$TriggerRememberAmount` is the number a DelayedTrigger | RememberNumber$ True chain carries (Mana Drain).
TEST(ManaAmountExprTest, TriggerRememberAmountIsTheDelayedTriggersNumber)
{
    EXPECT_EQ(reasonsOf(QStringLiteral(
                  "A:SP$ Counter | TargetType$ Spell | RememberCounteredCMC$ True | ValidTgts$ Card | "
                  "SubAbility$ DBDelTrig\n"
                  "SVar:DBDelTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ Main1,Main2 | ValidPlayer$ You | "
                  "Execute$ AddMana | RememberNumber$ True | SubAbility$ DBCleanup\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                  "SVar:AddMana:DB$ Mana | Produced$ C | Amount$ X\n"
                  "SVar:X:Count$TriggerRememberAmount\n")),
              QStringList{});
    // Read on a number that was never recorded: unknown, so the amount stays manual.
    rules::BoardView board;
    const rules::CountExpr expr = rules::CountExpr::parseAmount(QStringLiteral("Count$TriggerRememberAmount"), {});
    ASSERT_TRUE(expr.isSupported());
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
    board.rememberedAmount = 4;
    EXPECT_EQ(expr.evaluate(board), 4);
}

// H7: `Minus.Remembered$Amount`: an operand that is an expression rather than an SVar name (Cruel Grimnarch).
TEST(ManaAmountExprTest, MathOperandMayBeAnExpression)
{
    rules::BoardView board;
    board.opponentCount = 3;
    const rules::CountExpr expr =
        rules::CountExpr::parseAmount(QStringLiteral("PlayerCountOpponents$Amount/Minus.Remembered$Amount"), {});
    ASSERT_TRUE(expr.isSupported());
    EXPECT_EQ(expr.evaluate(board), std::nullopt) << "nothing remembered yet";
    board.remembered = QList<rules::CardFacts>{rules::CardFacts{}};
    EXPECT_EQ(expr.evaluate(board), 2) << "three opponents, one discarded";
    board.remembered = QList<rules::CardFacts>{};
    EXPECT_EQ(expr.evaluate(board), 3) << "nobody could discard";
    EXPECT_FALSE(
        rules::CountExpr::parseAmount(QStringLiteral("PlayerCountOpponents$Amount/Minus.Bogus"), {}).isSupported());
    EXPECT_FALSE(rules::CountExpr::parseAmount(QStringLiteral("PlayerCountOpponents$Amount/Minus.Bogus$Thing"), {})
                     .isSupported());
}

TEST(ManaAmountExprTest, GainLifeAndDrawReadTheRememberedDiscards)
{
    EXPECT_EQ(reasonsOf(QStringLiteral(
                  "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                  "Execute$ TrigDiscard | TriggerDescription$ x\n"
                  "SVar:TrigDiscard:DB$ Discard | Mode$ TgtChoose | Defined$ Opponent | NumCards$ 1 | "
                  "RememberDiscarded$ True | SubAbility$ DBDraw\n"
                  "SVar:DBDraw:DB$ Draw | NumCards$ X | SubAbility$ DBGain\n"
                  "SVar:DBGain:DB$ GainLife | LifeAmount$ Y | SubAbility$ DBCleanup\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
                  "SVar:X:PlayerCountOpponents$Amount/Minus.Remembered$Amount\n"
                  "SVar:Y:SVar$X/Times.4\n")),
              QStringList{});
}

// H7: "that much damage" off a DiscardedAll trigger reads the batch's size.
TEST(ManaAmountExprTest, DiscardedAllAmountFeedsDamage)
{
    const QString trigger =
        QStringLiteral("T:Mode$ DiscardedAll | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigDmg | "
                       "TriggerDescription$ x\n"
                       "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Any | NumDmg$ X\nSVar:X:TriggerCount$Amount\n");
    EXPECT_EQ(reasonsOf(trigger), QStringList{});
    // One card at a time carries no batch size.
    QString single = trigger;
    single.replace(QStringLiteral("DiscardedAll"), QStringLiteral("Discarded"));
    EXPECT_TRUE(reasonsOf(single).contains(QStringLiteral("expr:DealDamage.NumDmg")));
}

// The counters a cost removed and the mana spent to cast a spell (CS9) are both recorded by the payment, so both
// counts are read (at resolve they are unknown after a payment by hand, which the resolver refuses then).
TEST(ManaAmountExprTest, CostCountersRemovedAndSnowManaAreCounted)
{
    // The payment removes every counter and records how many.
    EXPECT_EQ(reasonsOf(QStringLiteral("A:AB$ DealDamage | Cost$ T SubCounter<All/P1P1> | ValidTgts$ Any | "
                                       "NumDmg$ X\nSVar:X:SVar$CostCountersRemoved\n")),
              QStringList{});
    // Another SVar nothing defines is still no amount.
    EXPECT_TRUE(reasonsOf(QStringLiteral("A:AB$ DealDamage | Cost$ T SubCounter<All/P1P1> | ValidTgts$ Any | "
                                         "NumDmg$ X\nSVar:X:SVar$CostCountersAdded\n"))
                    .contains(QStringLiteral("expr:DealDamage.NumDmg")));
    EXPECT_EQ(reasonsOf(QStringLiteral("A:SP$ Mana | Produced$ C | Amount$ X\n"
                                       "SVar:X:Count$CastTotalManaSpent Snow\n")),
              QStringList{});
}
