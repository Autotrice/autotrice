/** @file effect_handler_test.cpp
 *  @brief Tests for the effect handler seam (docs/forge-rules.md, "Effect handlers"): a family registered
 *         from its own files is used by the support check, the resolver and undo. Scripts are made-up
 *         cards in Forge syntax; `TestFizz` is not a Forge API.
 *  @ingroup Tests
 */

#include "effect_handler_test_access.h"
#include "game/effect_handler.h"
#include "game/effect_support_board_eval.h"
#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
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
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <type_traits>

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

const char *kFizz = "Name:Test Fizz\nManaCost:W\nTypes:Sorcery\nA:SP$ TestFizz | Amount$ 5\n";
const char *kFizzSac = "Name:Test Fizz Sac\nManaCost:W\nTypes:Sorcery\nA:SP$ TestFizz | Amount$ 1 | SubAbility$ DBSac\n"
                       "SVar:DBSac:DB$ Sacrifice | SacValid$ Creature | Defined$ You\n";

/// What the fake family saw, so the tests can tell its code ran.
struct FizzLog
{
    int checks = 0;
    int plans = 0;
    int executes = 0;
    int undos = 0;
    QString refuseUndo; ///< when set, checkUndo refuses with this
} fizzLog;

/// Gains the caster Amount$ life.
class FizzEffect : public PlannedEffect
{
public:
    FizzEffect(Server_Player *_player, int _amount) : player(_player), amount(_amount)
    {
    }
    void execute(GameEventStorage &ges, QList<ResolveUndoStep> &undoSteps) override
    {
        ++fizzLog.executes;
        player->changeLife(amount, ges);
        ResolveUndoStep step;
        step.kind = ResolveUndoStep::Handler;
        step.handler = QStringLiteral("TestFizzFamily");
        step.playerId = player->getPlayerId();
        step.data.insert(QStringLiteral("amount"), amount);
        undoSteps.append(step);
    }

private:
    Server_Player *player;
    int amount;
};

class FizzHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return QStringLiteral("TestFizzFamily");
    }
    QStringList apis() const override
    {
        return {QStringLiteral("TestFizz")};
    }
    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        ++fizzLog.plans;
        out.effects.append(std::make_shared<FizzEffect>(ctx.caster, link.param(QStringLiteral("Amount")).toInt()));
        return {};
    }
    QString checkUndo(Server_Game *, const ResolveUndoStep &) const override
    {
        return fizzLog.refuseUndo;
    }
    void undo(Server_Game *game, const ResolveUndoStep &step, GameEventStorage &ges) const override
    {
        ++fizzLog.undos;
        effecthandlers::findLivePlayer(game, step.playerId)
            ->changeLife(-step.data.value(QStringLiteral("amount")).toInt(), ges);
    }
};

const char *kProbe = "Name:Test Probe\nManaCost:W\nTypes:Sorcery\n"
                     "A:SP$ TestProbe | ValidTgts$ Card | Amount$ 3 | Ask$ True\n";
const char *kProbeAnswer = "Name:Test Probe Answer\nManaCost:W\nTypes:Sorcery\n"
                           "A:SP$ TestProbe | ValidTgts$ Player | Answer$ True\n";

/// What the probe family saw in its context.
struct ProbeLog
{
    int plans = 0;
    int targets = -1;
    QString targetZone;
    bool targetCardMatches = false;
    int arrows = -1;
    int amount = -1;
    bool amountOk = false;
    bool badAmountOk = true;
    bool leavingBefore = true;
    bool leavingAfter = false;
    bool damagedBefore = true;
    bool damagedAfter = false;
    QString answer;
} probeLog;

class ProbeHandler : public EffectHandler
{
public:
    QString family() const override
    {
        return QStringLiteral("TestProbeFamily");
    }
    QStringList apis() const override
    {
        return {QStringLiteral("TestProbe")};
    }
    QStringList targetZones() const override
    {
        return {QString::fromLatin1(ZoneNames::TABLE), QString::fromLatin1(ZoneNames::GRAVE)};
    }
    bool legalTargets(const rules::ScriptAbility &link,
                      const EffectPlanContext &ctx,
                      const Server_Card *,
                      Response_ValidTargets &out) const override
    {
        if (!link.has(QStringLiteral("Answer"))) {
            return false;
        }
        out.set_status(Response_ValidTargets::OK);
        out.add_legal_player_ids(ctx.caster->getPlayerId());
        return true;
    }
    QString plan(const rules::ScriptAbility &link, const EffectPlanContext &ctx, EffectPlan &out) const override
    {
        if (link.has(QStringLiteral("Ask"))) {
            PromptSpec spec;
            spec.kind = PromptSpec::PickMode;
            spec.text = QStringLiteral("Pick");
            spec.options = {{QStringLiteral("a"), QStringLiteral("A")}, {QStringLiteral("b"), QStringLiteral("B")}};
            QStringList keys;
            if (!ctx.ask(spec, keys)) {
                return {};
            }
            probeLog.answer = keys.first();
        }
        ++probeLog.plans;
        probeLog.targets = ctx.targets.size();
        probeLog.targetZone = ctx.targetZone;
        probeLog.targetCardMatches =
            ctx.targetCard && !ctx.targets.isEmpty() && ctx.targets.first().card == ctx.targetCard;
        probeLog.arrows = ctx.arrows.size();
        probeLog.amountOk = effectsupport::amountOf(link, QStringLiteral("Amount"), ctx, &probeLog.amount);
        int ignored = 0;
        probeLog.badAmountOk = effectsupport::amountOf(link, QStringLiteral("Ask"), ctx, &ignored);
        if (ctx.targetCard) {
            probeLog.leavingBefore = ctx.isLeaving(ctx.targetCard);
            ctx.markLeaving(ctx.targetCard, ZoneNames::EXILE);
            probeLog.leavingAfter = ctx.isLeaving(ctx.targetCard);
            probeLog.damagedBefore = ctx.isDamaged(ctx.targetCard);
            ctx.markDamaged(ctx.targetCard, 2);
            probeLog.damagedAfter = ctx.isDamaged(ctx.targetCard);
        }
        out.effects.append(std::make_shared<FizzEffect>(ctx.caster, probeLog.amount));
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

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Fizz", "Test Fizz Sac", "Test Probe", "Test Probe Answer"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class EffectHandlerTest : public ::testing::Test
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
        fizzLog = {};
        probeLog = {};
        server.library.addScript("fizz", kFizz);
        server.library.addScript("fizzsac", kFizzSac);
        server.library.addScript("probe", kProbe);
        server.library.addScript("probeanswer", kProbeAnswer);
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
    }

    void TearDown() override
    {
        unregister();
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    static void registerFizz(bool changesBoard = false)
    {
        rules::EffectCheck check;
        check.check = [](const rules::ScriptAbility &ability, bool) {
            ++fizzLog.checks;
            return ability.has(QStringLiteral("Bad")) ? QStringList{QStringLiteral("test:bad")} : QStringList{};
        };
        check.changesBoard = changesBoard;
        rules::EffectRegistry::instance().add(QStringLiteral("TestFizz"), check);
        EffectHandlerTestAccess::add(std::make_shared<FizzHandler>());
    }

    static void unregister()
    {
        rules::EffectRegistry::instance().remove(QStringLiteral("TestFizz"));
        EffectHandlerTestAccess::remove(QStringLiteral("TestFizzFamily"));
        rules::EffectRegistry::instance().remove(QStringLiteral("TestProbe"));
        EffectHandlerTestAccess::remove(QStringLiteral("TestProbeFamily"));
    }

    static void registerProbe()
    {
        rules::EffectCheck check;
        check.check = [](const rules::ScriptAbility &, bool) { return QStringList{}; };
        rules::EffectRegistry::instance().add(QStringLiteral("TestProbe"), check);
        EffectHandlerTestAccess::add(std::make_shared<ProbeHandler>());
    }

    /// Moves the first card called @p name from @p player's library to their @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const QString &zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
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

    const rules::CardFace &face(const QString &name) const
    {
        const auto lookup = server.library.find(name);
        EXPECT_TRUE(lookup);
        return lookup.script->faces[lookup.face];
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

    /// Moves the first card called @p name from the library to @p player's stack.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().isEmpty() ? nullptr : stack->getCards().first();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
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
};

// #4677: these three used to be added by the first game that resolved one, while other games read the registry. They
// are there before any game now. instance() is const, so the server can't add one later.
TEST(EffectHandlerRegistryTest, EveryHandlerIsRegisteredBeforeAGameStarts)
{
    static_assert(std::is_const_v<std::remove_reference_t<decltype(EffectHandlerRegistry::instance())>>);
    for (const char *api : {"BidLife", "Clash", "TwoPiles"}) {
        const EffectHandler *handler = EffectHandlerRegistry::instance().find(QString::fromLatin1(api));
        ASSERT_NE(handler, nullptr) << api;
        EXPECT_EQ(EffectHandlerRegistry::instance().findFamily(handler->family()), handler) << api;
    }
}

TEST_F(EffectHandlerTest, UnregisteredApiIsUnsupported)
{
    const QStringList reasons = rules::checkAbilityLink(rules::ScriptAbility::parse("SP$ TestFizz | Amount$ 5"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("api:TestFizz"))) << reasons.join(", ").toStdString();
    EXPECT_FALSE(rules::checkSupport(face("Test Fizz")).abilities.first().supported);
}

TEST_F(EffectHandlerTest, SupportCheckUsesTheRegisteredCheck)
{
    registerFizz();
    EXPECT_TRUE(rules::checkAbilityLink(rules::ScriptAbility::parse("SP$ TestFizz | Amount$ 5")).isEmpty());
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse("SP$ TestFizz | Bad$ True")),
              QStringList{QStringLiteral("test:bad")});
    EXPECT_TRUE(rules::checkSupport(face("Test Fizz")).abilities.first().supported);
    EXPECT_GE(fizzLog.checks, 3);
}

TEST_F(EffectHandlerTest, ChangesBoardFlagFeedsThePickOrderCheck)
{
    registerFizz(false);
    EXPECT_TRUE(rules::checkSupport(face("Test Fizz Sac")).abilities.first().supported);
    registerFizz(true);
    const rules::AbilitySupport a = rules::checkSupport(face("Test Fizz Sac")).abilities.first();
    EXPECT_FALSE(a.supported);
    EXPECT_TRUE(a.reasons.contains(QStringLiteral("prompt:after-testfizz"))) << a.reasons.join(", ").toStdString();
}

TEST_F(EffectHandlerTest, ResolveAndUndoUseTheRegisteredHandler)
{
    registerFizz();
    startGame();
    Server_Card *fizz = cast(players[0], "Test Fizz");
    ASSERT_NE(fizz, nullptr);
    ASSERT_EQ(resolve(players[0], fizz), Response::RespOk);
    EXPECT_EQ(fizzLog.plans, 1);
    EXPECT_EQ(fizzLog.executes, 1);
    EXPECT_EQ(life(players[0]), 45);

    // The handler's checkUndo can refuse, and then nothing changes.
    fizzLog.refuseUndo = QStringLiteral("the fizz went flat");
    EXPECT_EQ(undoResolve(players[0]), Response::RespContextError);
    EXPECT_EQ(fizzLog.undos, 0);
    EXPECT_EQ(life(players[0]), 45);

    fizzLog.refuseUndo.clear();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(fizzLog.undos, 1);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(EffectHandlerTest, TapAndUntapAreRegisteredBuiltIns)
{
    EXPECT_NE(rules::EffectRegistry::instance().find(QStringLiteral("Tap")), nullptr);
    EXPECT_NE(rules::EffectRegistry::instance().find(QStringLiteral("Untap")), nullptr);
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Tap")), nullptr);
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Untap")), nullptr);
    // Same reasons as before the move into effects/tap_untap.cpp.
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse("SP$ Tap | ValidTgts$ Creature")), QStringList{});
    // TAP-DEFINED: Defined$ Self is read now; a form the resolver does not read keeps a reason naming it.
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse("SP$ Tap | Defined$ Self")), QStringList{});
    // CHOSEN-STATE (#232) made ChosenCard a read form; ChosenPlayer is still not read.
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse("SP$ Tap | Defined$ ChosenCard")), QStringList{});
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse("SP$ Tap | Defined$ ChosenPlayer")),
              QStringList{QStringLiteral("defined:Tap.ChosenPlayer")});
    EXPECT_EQ(rules::checkAbilityLink(rules::ScriptAbility::parse("SP$ Untap | ValidTgts$ Player")),
              QStringList{QStringLiteral("valid:Player")});
}

TEST_F(EffectHandlerTest, ContextCarriesTargetsZoneArrowsAmountsAndCrossLinkSets)
{
    registerProbe();
    startGame();
    Server_Card *dead = put(players[1], "Forest", ZoneNames::GRAVE);
    Server_Card *probe = cast(players[0], "Test Probe");
    ASSERT_NE(dead, nullptr);
    ASSERT_NE(probe, nullptr);
    ASSERT_EQ(arrow(players[0], probe, dead), Response::RespOk);
    // Resolving through the resolver with a stored answer reaches the handler with the full context.
    GameEventStorage ges;
    ResolveRecord record;
    QString warning;
    PromptCursor cursor({{QStringLiteral("b")}});
    Server_CardZone *stack = players[0]->getZones().value(ZoneNames::STACK);
    CardEffectResolver resolver(game, players[0], server.library);
    EXPECT_EQ(resolver.resolve(probe, stack, ges, &record, &warning, &cursor), QString());
    EXPECT_FALSE(cursor.needed.valid);
    EXPECT_EQ(probeLog.answer, QStringLiteral("b"));
    EXPECT_EQ(probeLog.plans, 1);
    EXPECT_EQ(probeLog.targets, 1);
    EXPECT_EQ(probeLog.targetZone,
              QString::fromLatin1(ZoneNames::GRAVE)); // a handler-allowed zone, not the battlefield
    EXPECT_TRUE(probeLog.targetCardMatches);
    EXPECT_EQ(probeLog.arrows, 1);
    EXPECT_TRUE(probeLog.amountOk);
    EXPECT_EQ(probeLog.amount, 3);
    EXPECT_FALSE(probeLog.badAmountOk); // "True" is not an integer
    EXPECT_FALSE(probeLog.leavingBefore);
    EXPECT_TRUE(probeLog.leavingAfter);
    EXPECT_FALSE(probeLog.damagedBefore);
    EXPECT_TRUE(probeLog.damagedAfter);
    EXPECT_EQ(life(players[0]), 43);
}

TEST_F(EffectHandlerTest, AQuestionTheHandlerAsksStopsThePlanBeforeAnyChange)
{
    registerProbe();
    startGame();
    Server_Card *dead = put(players[1], "Forest", ZoneNames::GRAVE);
    Server_Card *probe = cast(players[0], "Test Probe");
    ASSERT_EQ(arrow(players[0], probe, dead), Response::RespOk);
    GameEventStorage ges;
    PromptCursor cursor;
    CardEffectResolver resolver(game, players[0], server.library);
    EXPECT_EQ(resolver.resolve(probe, players[0]->getZones().value(ZoneNames::STACK), ges, nullptr, nullptr, &cursor),
              QString());
    EXPECT_TRUE(cursor.needed.valid);
    EXPECT_EQ(cursor.needed.options.size(), 2);
    EXPECT_EQ(fizzLog.executes, 0);
    EXPECT_EQ(life(players[0]), 40);
    // A stale answer is a refusal.
    PromptCursor stale({{QStringLiteral("zzz")}});
    EXPECT_NE(resolver.resolve(probe, players[0]->getZones().value(ZoneNames::STACK), ges, nullptr, nullptr, &stale),
              QString());
}

TEST_F(EffectHandlerTest, TargetsOutsideTheHandlersZonesAreStillRefused)
{
    registerProbe();
    startGame();
    Server_Card *inHand = put(players[1], "Forest", ZoneNames::EXILE);
    Server_Card *probe = cast(players[0], "Test Probe");
    ASSERT_EQ(arrow(players[0], probe, inHand), Response::RespOk);
    GameEventStorage ges;
    PromptCursor cursor({{QStringLiteral("a")}});
    CardEffectResolver resolver(game, players[0], server.library);
    EXPECT_NE(resolver.resolve(probe, players[0]->getZones().value(ZoneNames::STACK), ges, nullptr, nullptr, &cursor),
              QString());
    EXPECT_EQ(probeLog.plans, 0);
}

TEST_F(EffectHandlerTest, ValidTargetQueryListsTheHandlersZonesAndCanBeAnsweredByTheHandler)
{
    registerProbe();
    startGame();
    Server_Card *dead = put(players[1], "Forest", ZoneNames::GRAVE);
    Server_Card *probe = cast(players[0], "Test Probe");
    CardEffectResolver resolver(game, players[0], server.library);
    Response_ValidTargets out;
    resolver.validTargets(probe, out);
    EXPECT_EQ(out.status(), Response_ValidTargets::OK);
    bool found = false;
    for (const auto &ref : out.legal_cards()) {
        found = found || (ref.player_id() == players[1]->getPlayerId() && ref.card_id() == dead->getId() &&
                          ref.zone() == ZoneNames::GRAVE);
    }
    EXPECT_TRUE(found);

    Server_Card *answered = cast(players[0], "Test Probe Answer");
    Response_ValidTargets answer;
    resolver.validTargets(answered, answer);
    EXPECT_EQ(answer.status(), Response_ValidTargets::OK);
    ASSERT_EQ(answer.legal_player_ids_size(), 1);
    EXPECT_EQ(answer.legal_player_ids(0), players[0]->getPlayerId());
    EXPECT_EQ(answer.legal_cards_size(), 0);
}

} // namespace
