/** @file clone_defined_test.cpp
 *  @brief Q5a: Clone of a Defined card and Clone GainThisAbility (31 cards): Q5a: Clone of a Defined card and Clone
 * GainThisAbility (31 cards) Uses made-up scripts only.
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
    {"trighost", "Name:Test Trig Host\nManaCost:\nTypes:Creature Shade\nPT:1/1\n"
                 "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ TrigCopy | TriggerZones$ Battlefield\n"
                 "SVar:TrigCopy:AB$ Clone | Cost$ 1 | Defined$ Self | GainThisAbility$ True\n"},
    {"roothost", "Name:Test Root Host\nManaCost:\nTypes:Creature Shade\nPT:1/1\n"
                 "A:AB$ ChangeZone | Cost$ T | Origin$ Hand | Destination$ Battlefield | SubAbility$ RootCopy\n"
                 "SVar:RootCopy:DB$ Clone | Defined$ Self | GainThisAbility$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Giant", "Test Trig Host", "Test Root Host"}) {
        for (int i = 0; i < 10; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class CloneDefinedTest : public ::testing::Test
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
};

/// Plans @p line (a Clone link) for the permanent @p source with the context a resolve gives it.
struct PlanFixture
{
    RememberedCards remembered;
    QMap<QString, QString> svars;
    QStringList asked;
    QString answer = QStringLiteral("yes");
    Server_Card *triggered = nullptr;
};

QString planClone(CloneDefinedTest &t, const QString &line, Server_Card *source, PlanFixture &f, EffectPlan &plan)
{
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    EXPECT_NE(handler, nullptr);
    EffectPlanContext ctx;
    ctx.game = t.game;
    ctx.caster = t.players[0];
    ctx.library = &t.server.library;
    ctx.sourcePermanent = source;
    ctx.players = {t.players[0], t.players[1], t.players[2]};
    ctx.remembered = &f.remembered;
    ctx.svars = &f.svars;
    ctx.triggeredCard = f.triggered;
    ctx.ask = [&f](const PromptSpec &spec, QStringList &keys) {
        f.asked.append(spec.text);
        keys = {f.answer};
        return true;
    };
    return handler->plan(rules::ScriptAbility::parse(line), ctx, plan);
}

void run(CloneDefinedTest &t, EffectPlan &plan, QList<ResolveUndoStep> &steps)
{
    GameEventStorage ges;
    for (const auto &effect : plan.effects) {
        effect->execute(ges, steps);
    }
    (void)t;
}

TEST_F(CloneDefinedTest, RememberedCardInTheGraveyardIsCopiedAndUndoGivesItBack)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant", ZoneNames::GRAVE);
    PlanFixture f;
    f.remembered.produced = true;
    f.remembered.cards = {giant};
    EffectPlan plan;
    ASSERT_EQ(planClone(*this, "DB$ Clone | Defined$ Remembered", bear, f, plan).toStdString(), std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    QList<ResolveUndoStep> steps;
    run(*this, plan, steps);
    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant"));
    EXPECT_FALSE(bear->isTempCopy());
    ASSERT_EQ(steps.size(), 1);
    GameEventStorage ges;
    EffectHandlerRegistry::instance().find("Clone")->undo(game, steps.first(), ges);
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
}

TEST_F(CloneDefinedTest, RememberedLkiAndExiledRememberedCardsWork)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant", ZoneNames::EXILE);
    PlanFixture f;
    f.remembered.produced = true;
    f.remembered.cards = {giant};
    EffectPlan plan;
    ASSERT_EQ(planClone(*this, "DB$ Clone | Defined$ RememberedLKI | CloneTarget$ Self | Duration$ UntilEndOfTurn",
                        bear, f, plan)
                  .toStdString(),
              std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    QList<ResolveUndoStep> steps;
    run(*this, plan, steps);
    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant"));
    EXPECT_TRUE(bear->isTempCopy());
}

TEST_F(CloneDefinedTest, NothingRememberedChangesNothingAndTwoCardsAreRefused)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant", ZoneNames::GRAVE);
    Server_Card *other = put(players[1], "Test Giant", ZoneNames::GRAVE);
    {
        PlanFixture f;
        f.remembered.produced = true;
        EffectPlan plan;
        EXPECT_EQ(planClone(*this, "DB$ Clone | Defined$ Remembered", bear, f, plan).toStdString(), std::string());
        EXPECT_TRUE(plan.effects.isEmpty());
    }
    {
        PlanFixture f;
        f.remembered.produced = true;
        f.remembered.cards = {giant, other};
        EffectPlan plan;
        EXPECT_FALSE(planClone(*this, "DB$ Clone | Defined$ Remembered", bear, f, plan).isEmpty());
        EXPECT_TRUE(plan.effects.isEmpty());
    }
    {
        PlanFixture f; // no earlier link remembered anything: the server can't know
        EffectPlan plan;
        EXPECT_FALSE(planClone(*this, "DB$ Clone | Defined$ Remembered", bear, f, plan).isEmpty());
        EXPECT_TRUE(plan.effects.isEmpty());
    }
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
}

TEST_F(CloneDefinedTest, ImprintedCardIsCopiedWithTheLinksExceptions)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    PlanFixture f;
    f.remembered.imprinted = {giant};
    EffectPlan plan;
    ASSERT_EQ(planClone(*this,
                        "DB$ Clone | Defined$ Imprinted | Duration$ UntilEndOfTurn | SetPower$ 1 | SetToughness$ 1",
                        bear, f, plan)
                  .toStdString(),
              std::string());
    QList<ResolveUndoStep> steps;
    run(*this, plan, steps);
    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant"));
    EXPECT_TRUE(bear->getCopyMods().setsPower);
    GameEventStorage ges;
    EffectHandlerRegistry::instance().find("Clone")->undo(game, steps.first(), ges);
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
    EXPECT_FALSE(bear->getCopyMods().setsPower);
}

TEST_F(CloneDefinedTest, TriggeredCardIsCopiedWhileOnTheBattlefield)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant");
    PlanFixture f;
    f.triggered = giant;
    EffectPlan plan;
    ASSERT_EQ(planClone(*this, "DB$ Clone | Defined$ TriggeredCardLKICopy", bear, f, plan).toStdString(),
              std::string());
    QList<ResolveUndoStep> steps;
    run(*this, plan, steps);
    EXPECT_EQ(bear->getCopyOf(), QString("Test Giant"));
}

TEST_F(CloneDefinedTest, TriggeredCardThatLeftWithoutRecordIsRefused)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant", ZoneNames::GRAVE);
    PlanFixture f;
    f.triggered = giant;
    EffectPlan plan;
    EXPECT_FALSE(planClone(*this, "DB$ Clone | Defined$ TriggeredCardLKICopy", bear, f, plan).isEmpty());
    EXPECT_TRUE(plan.effects.isEmpty());
    EXPECT_TRUE(bear->getCopyOf().isEmpty());
}

TEST_F(CloneDefinedTest, SelfKeepsTheNameAndAppliesTheExceptions)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    PlanFixture f;
    EffectPlan plan;
    ASSERT_EQ(planClone(*this,
                        "AB$ Clone | Cost$ 1 | Defined$ Self | SetPower$ 4 | SetToughness$ 4 | "
                        "Duration$ UntilEndOfTurn",
                        bear, f, plan)
                  .toStdString(),
              std::string());
    QList<ResolveUndoStep> steps;
    run(*this, plan, steps);
    EXPECT_TRUE(bear->isTempCopy());
    EXPECT_EQ(bear->getCopyMods().power, 4);
}

TEST_F(CloneDefinedTest, OptionalAsksAndDeclinedChangesNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *giant = put(players[1], "Test Giant", ZoneNames::GRAVE);
    PlanFixture f;
    f.remembered.produced = true;
    f.remembered.cards = {giant};
    f.answer = QStringLiteral("no");
    EffectPlan plan;
    EXPECT_EQ(planClone(*this, "DB$ Clone | Defined$ Remembered | Optional$ True", bear, f, plan).toStdString(),
              std::string());
    EXPECT_EQ(f.asked.size(), 1);
    EXPECT_TRUE(plan.effects.isEmpty());
    f.answer = QStringLiteral("yes");
    EXPECT_EQ(planClone(*this, "DB$ Clone | Defined$ Remembered | Optional$ True", bear, f, plan).toStdString(),
              std::string());
    EXPECT_EQ(plan.effects.size(), 1);
}

TEST_F(CloneDefinedTest, GainThisAbilityOnTheTriggerLineKeepsTheTrigger)
{
    startGame();
    Server_Card *host = put(players[0], "Test Trig Host");
    Server_Card *giant = put(players[1], "Test Giant");
    PlanFixture f;
    f.svars = {{"TrigCopy", "AB$ Clone | Cost$ 1 | Defined$ Self | GainThisAbility$ True"}};
    f.svars["TrigCopy"] = "AB$ Clone | Cost$ 1 | Defined$ Self | GainThisAbility$ True";
    (void)giant;
    EffectPlan plan;
    ASSERT_EQ(planClone(*this, f.svars.value("TrigCopy"), host, f, plan).toStdString(), std::string());
    QList<ResolveUndoStep> steps;
    run(*this, plan, steps);
    const QString granted = host->getCopyMods().grantedAbility;
    EXPECT_TRUE(granted.contains("T:Mode$ Phase")) << granted.toStdString();
    EXPECT_TRUE(granted.contains("SVar:TrigCopy:AB$ Clone")) << granted.toStdString();
    GameEventStorage ges;
    EffectHandlerRegistry::instance().find("Clone")->undo(game, steps.first(), ges);
    EXPECT_TRUE(host->getCopyMods().grantedAbility.isEmpty());
}

TEST_F(CloneDefinedTest, GainThisAbilityOnASubAbilityKeepsTheRootAbility)
{
    startGame();
    Server_Card *host = put(players[0], "Test Root Host");
    PlanFixture f;
    f.svars = {{"RootCopy", "DB$ Clone | Defined$ Self | GainThisAbility$ True"}};
    EffectPlan plan;
    ASSERT_EQ(planClone(*this, f.svars.value("RootCopy"), host, f, plan).toStdString(), std::string());
    QList<ResolveUndoStep> steps;
    run(*this, plan, steps);
    const QString granted = host->getCopyMods().grantedAbility;
    EXPECT_TRUE(granted.contains("AB$ ChangeZone")) << granted.toStdString();
    EXPECT_TRUE(granted.contains("SVar:RootCopy:")) << granted.toStdString();
}

TEST_F(CloneDefinedTest, GainThisAbilityWithNothingRunningItOnTheSourceIsRefused)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    PlanFixture f;
    f.svars = {{"Lone", "DB$ Clone | Defined$ Self | GainThisAbility$ True"}};
    EffectPlan plan;
    EXPECT_FALSE(planClone(*this, f.svars.value("Lone"), bear, f, plan).isEmpty());
    EXPECT_TRUE(plan.effects.isEmpty());
}

TEST_F(CloneDefinedTest, TopOfLibraryCardIsCopied)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_CardZone *deck = zone(players[0], ZoneNames::DECK);
    ASSERT_FALSE(deck->getCards().isEmpty());
    const QString top = deck->getCards().first()->getName();
    PlanFixture f;
    EffectPlan plan;
    ASSERT_EQ(planClone(*this, "DB$ Clone | Defined$ TopOfLibrary | CloneTarget$ Self | Duration$ UntilEndOfTurn", bear,
                        f, plan)
                  .toStdString(),
              std::string());
    ASSERT_EQ(plan.effects.size(), 1) << "the top library card is copied, not silently skipped";
    QList<ResolveUndoStep> steps;
    run(*this, plan, steps);
    EXPECT_EQ(bear->getCopyOf(), top);
}

// Clone Legion: `Valid Creature.TargetedPlayerCtrl` reads the link's targeted player, so it resolves on a board with
// creatures and copies only the targeted player's.
TEST_F(CloneDefinedTest, CopyPermanentOfTheTargetedPlayersCreatures)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[1], "Test Giant");
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("CopyPermanent");
    ASSERT_NE(handler, nullptr);
    RememberedCards remembered;
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.players = {players[0], players[1], players[2]};
    ctx.remembered = &remembered;
    ctx.targeted = true;
    ctx.targetPlayer = players[1];
    ctx.ask = [](const PromptSpec &, QStringList &keys) {
        keys = {QStringLiteral("yes")};
        return true;
    };
    EffectPlan plan;
    EXPECT_EQ(handler
                  ->plan(rules::ScriptAbility::parse("DB$ CopyPermanent | ValidTgts$ Player | Defined$ Valid "
                                                     "Creature.TargetedPlayerCtrl"),
                         ctx, plan)
                  .toStdString(),
              std::string());
    EXPECT_EQ(plan.effects.size(), 1);
}

} // namespace
