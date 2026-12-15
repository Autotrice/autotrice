/** @file clone_target_test.cpp
 *  @brief Clone CloneTarget$ and its Duration forms: Clone CloneTarget$ and its Duration forms
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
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
    {"giant", "Name:Test Giant\nManaCost:4 R\nTypes:Creature Giant\nPT:5/5\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Giant"}) {
        for (int i = 0; i < 15; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class CloneTargetTest : public ::testing::Test
{
public:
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
};

/// Plans @p line for @p caster with the context a Clone link sees: this link's target, the earlier link's targets.
QString planLine(CloneTargetTest &t,
                 const QString &line,
                 Server_Card *own,
                 Server_Card *target,
                 const QList<Server_Card *> &parents,
                 EffectPlan &plan,
                 QString *pickedLabel = nullptr)
{
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    EXPECT_NE(handler, nullptr);
    EffectPlanContext ctx;
    ctx.game = t.game;
    ctx.caster = t.players[0];
    ctx.library = &t.server.library;
    ctx.sourcePermanent = own;
    ctx.players = {t.players[0], t.players[1], t.players[2]};
    if (target) {
        ctx.targeted = true;
        ctx.targetCard = target;
        ctx.targetZone = ZoneNames::TABLE;
        ctx.targetController = qobject_cast<Server_Player *>(target->getZone()->getPlayer());
        ctx.targets = {{nullptr, target, ctx.targetController}};
    }
    for (Server_Card *parent : parents) {
        ctx.parentTargets.append({nullptr, parent, qobject_cast<Server_Player *>(parent->getZone()->getPlayer())});
    }
    ctx.ask = [pickedLabel](const PromptSpec &spec, QStringList &keys) {
        if (pickedLabel) {
            // the last option offered is the one the test wants
            *pickedLabel = spec.options.last().label;
        }
        keys = {spec.options.last().key};
        return true;
    };
    return handler->plan(rules::ScriptAbility::parse(line), ctx, plan);
}

const QString kParent = QStringLiteral("DB$ Clone | CloneTarget$ ParentTarget | ValidTgts$ Creature | TargetMin$ 0 | "
                                       "TargetMax$ 1 | Duration$ UntilEndOfTurn");

TEST_F(CloneTargetTest, ParentTargetBecomesACopyOfThisLinksTargetUntilEndOfTurn)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(giant, nullptr);

    EffectPlan plan;
    ASSERT_EQ(planLine(*this, kParent, nullptr, giant, {bear}, plan).toStdString(), std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    plan.effects.first()->execute(ges, steps);
    ASSERT_EQ(steps.size(), 1);

    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant"));
    EXPECT_TRUE(bear->isTempCopy()); // Duration$ UntilEndOfTurn: reverts at cleanup
    EXPECT_EQ(serverrules::faceOf(server.library, bear)->pt, QString("5/5"));
    EXPECT_TRUE(giant->getCopyOf().isEmpty()); // the copied card is untouched

    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    EXPECT_TRUE(handler->checkUndo(game, steps.first()).isEmpty());
    handler->undo(game, steps.first(), ges);
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
    EXPECT_FALSE(bear->isTempCopy());
    EXPECT_EQ(serverrules::faceOf(server.library, bear)->pt, QString("2/2"));
}

TEST_F(CloneTargetTest, ParentTargetWithoutADurationIsPermanent)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    EffectPlan plan;
    ASSERT_EQ(
        planLine(*this, "DB$ Clone | CloneTarget$ ParentTarget | ValidTgts$ Creature", nullptr, giant, {bear}, plan)
            .toStdString(),
        std::string());
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    plan.effects.first()->execute(ges, steps);
    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant"));
    EXPECT_FALSE(bear->isTempCopy());
}

TEST_F(CloneTargetTest, ParentTargetCopiesEveryParentTarget)
{
    startGame();
    Server_Card *bearA = put(players[0], "Test Bear");
    Server_Card *bearB = put(players[2], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    EffectPlan plan;
    ASSERT_EQ(planLine(*this, kParent, nullptr, giant, {bearA, bearB}, plan).toStdString(), std::string());
    ASSERT_EQ(plan.effects.size(), 2);
    GameEventStorage ges;
    for (const auto &effect : plan.effects) {
        QList<ResolveUndoStep> steps;
        effect->execute(ges, steps);
    }
    EXPECT_EQ(bearA->getCopyOf(), QString("Test Giant"));
    EXPECT_EQ(bearB->getCopyOf(), QString("Test Giant"));
}

TEST_F(CloneTargetTest, ParentTargetRefusalsChangeNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *otherBear = put(players[2], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    // The permanent can't copy itself.
    {
        EffectPlan plan;
        EXPECT_FALSE(planLine(*this, kParent, nullptr, bear, {bear}, plan).isEmpty());
        EXPECT_TRUE(plan.effects.isEmpty());
    }
    // One parent target that can't become a copy (face down) refuses the whole link, even though the first could.
    otherBear->setFaceDown(true);
    {
        EffectPlan plan;
        EXPECT_FALSE(planLine(*this, kParent, nullptr, giant, {bear, otherBear}, plan).isEmpty());
        EXPECT_TRUE(plan.effects.isEmpty());
    }
    otherBear->setFaceDown(false);
    // No earlier target to change, or no target of its own.
    {
        EffectPlan plan;
        EXPECT_FALSE(planLine(*this, kParent, nullptr, giant, {}, plan).isEmpty());
        EXPECT_FALSE(planLine(*this, kParent, nullptr, nullptr, {bear}, plan).isEmpty());
        EXPECT_TRUE(plan.effects.isEmpty());
    }
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
}

TEST_F(CloneTargetTest, TargetedBecomesACopyOfTheChoicesPick)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    EffectPlan plan;
    QString picked;
    ASSERT_EQ(planLine(*this,
                       "AB$ Clone | Cost$ 2 | CloneTarget$ Targeted | Choices$ Creature.Other | "
                       "ValidTgts$ Creature.YouCtrl | Duration$ UntilEndOfTurn",
                       nullptr, bear, {}, plan, &picked)
                  .toStdString(),
              std::string());
    EXPECT_EQ(picked, QString("Test Giant")); // the bear itself is not offered
    ASSERT_EQ(plan.effects.size(), 1);
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    plan.effects.first()->execute(ges, steps);
    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant"));
    EXPECT_TRUE(bear->isTempCopy());
    EXPECT_TRUE(giant->getCopyOf().isEmpty());
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    handler->undo(game, steps.first(), ges);
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
}

TEST_F(CloneTargetTest, TargetedWithNothingToCopyRefuses)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    EffectPlan plan;
    EXPECT_FALSE(planLine(*this,
                          "AB$ Clone | CloneTarget$ Targeted | Choices$ Creature.Other | ValidTgts$ Creature.YouCtrl",
                          nullptr, bear, {}, plan)
                     .isEmpty());
    EXPECT_TRUE(plan.effects.isEmpty());
}

TEST_F(CloneTargetTest, OtherCloneTargetValuesStayManual)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    for (const char *line :
         {"DB$ Clone | CloneTarget$ Self | ValidTgts$ Creature",
          "DB$ Clone | CloneTarget$ ReplacedCard | ValidTgts$ Creature",
          "DB$ Clone | CloneTarget$ Valid Creature.YouCtrl | Choices$ Creature | ValidTgts$ Creature",
          "DB$ Clone | CloneTarget$ ParentTarget | ValidTgts$ Creature | Duration$ UntilHostLeavesPlay"}) {
        EffectPlan plan;
        EXPECT_FALSE(planLine(*this, QString::fromLatin1(line), nullptr, giant, {bear}, plan).isEmpty()) << line;
        EXPECT_TRUE(plan.effects.isEmpty()) << line;
    }
}

} // namespace
