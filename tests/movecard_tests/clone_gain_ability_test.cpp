/** @file clone_gain_ability_test.cpp
 *  @brief Clone GainThisAbility: Clone GainThisAbility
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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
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

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).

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
    {"stage", "Name:Test Stage\nManaCost:\nTypes:Land\n"
              "A:AB$ Clone | Cost$ 2 T | ValidTgts$ Land | GainThisAbility$ True\n"},
    {"forest", "Name:Test Forest\nManaCost:\nTypes:Land Forest\nA:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"plain", "Name:Test Plains\nManaCost:\nTypes:Land Plains\nA:AB$ Mana | Cost$ T | Produced$ W\n"},
    {"sub", "Name:Test Sub\nManaCost:\nTypes:Land\n"
            "A:AB$ Clone | Cost$ T | ValidTgts$ Land | SubAbility$ DBCopy\n"
            "SVar:DBCopy:DB$ Clone | ValidTgts$ Land | GainThisAbility$ True\n"},
    {"shifter", "Name:Test Shifter\nManaCost:\nTypes:Land\n"
                "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ TrigShift | TriggerZones$ Battlefield\n"
                "SVar:TrigShift:DB$ Clone | ValidTgts$ Land | GainThisAbility$ True | AddSVars$ TrigShift,Note\n"
                "SVar:Note:Count$Valid Land.YouCtrl\n"},
    {"orphan", "Name:Test Orphan\nManaCost:\nTypes:Land\n"
               "SVar:TrigOrphan:DB$ Clone | ValidTgts$ Land | GainThisAbility$ True | AddSVars$ TrigOrphan\n"},
    {"broken", "Name:Test Broken\nManaCost:\nTypes:Land\n"
               "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Execute$ TrigBroken | TriggerZones$ Battlefield\n"
               "SVar:TrigBroken:DB$ Clone | ValidTgts$ Land | GainThisAbility$ True | AddTriggers$ GrantedTrig | "
               "AddSVars$ GrantedTrig\n"
               "SVar:GrantedTrig:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
               "Execute$ NotGranted\n"
               "SVar:NotGranted:DB$ Draw | Defined$ You | NumCards$ 1\n"},
};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + QLatin1Char('/') + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Stage", "Test Forest", "Test Plains", "Test Sub", "Test Shifter",
                             "Test Orphan", "Test Broken", "Volrath, the Shapestealer"}) {
        for (int i = 0; i < 6; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class CloneGainAbilityTest : public ::testing::Test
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
        const QString volrath = realScript(QStringLiteral("v/volrath_the_shapestealer.txt"));
        if (!volrath.isEmpty()) {
            server.library.addScript("Volrath, the Shapestealer", volrath);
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

/// Plans @p line as the Clone ability of @p source targeting @p target.
QString
planClone(CloneGainAbilityTest &t, const QString &line, Server_Card *source, Server_Card *target, EffectPlan &plan)
{
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    EXPECT_NE(handler, nullptr);
    EffectPlanContext ctx;
    ctx.game = t.game;
    ctx.caster = t.players[0];
    ctx.library = &t.server.library;
    ctx.sourcePermanent = source;
    if (const rules::CardFace *face = serverrules::printedFaceOf(t.server.library, source)) {
        ctx.svars = &face->svars;
    }
    ctx.players = {t.players[0], t.players[1], t.players[2]};
    ctx.targeted = true;
    ctx.targetCard = target;
    ctx.targetZone = ZoneNames::TABLE;
    ctx.targetController = qobject_cast<Server_Player *>(target->getZone()->getPlayer());
    return handler->plan(rules::ScriptAbility::parse(line), ctx, plan);
}

int abilityCount(CloneGainAbilityTest &t, const Server_Card *card, const char *api)
{
    int n = 0;
    if (const rules::CardFace *face = serverrules::printedFaceOf(t.server.library, card)) {
        for (const rules::ScriptAbility &a : face->abilities) {
            n += a.api == QLatin1String(api) ? 1 : 0;
        }
    }
    return n;
}

const QString kStageLine = QStringLiteral("AB$ Clone | Cost$ 2 T | ValidTgts$ Land | GainThisAbility$ True");

TEST_F(CloneGainAbilityTest, TheCopyKeepsTheAbilityThatMadeItAndUndoGivesItBack)
{
    startGame();
    Server_Card *stage = put(players[0], "Test Stage");
    Server_Card *forest = put(players[1], "Test Forest");
    ASSERT_NE(stage, nullptr);
    ASSERT_NE(forest, nullptr);
    EXPECT_EQ(abilityCount(*this, stage, "Clone"), 1);

    EffectPlan plan;
    ASSERT_EQ(planClone(*this, kStageLine, stage, forest, plan).toStdString(), std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    plan.effects.first()->execute(ges, steps);
    ASSERT_EQ(steps.size(), 1);

    EXPECT_EQ(stage->getCopyOf(), QString("Test Forest"));
    EXPECT_EQ(stage->getCopyMods().grantedAbility, kStageLine);
    EXPECT_FALSE(stage->getCopyMods().isEmpty());
    // The Forest's mana ability and the ability that made the copy.
    EXPECT_EQ(abilityCount(*this, stage, "Mana"), 1);
    EXPECT_EQ(abilityCount(*this, stage, "Clone"), 1);
    EXPECT_TRUE(stage->getAnnotation().contains("has this ability"));
    // The copied card itself is not touched.
    EXPECT_EQ(abilityCount(*this, forest, "Clone"), 0);

    // The copy can become a copy again, and still has the ability afterwards.
    Server_Card *plains = put(players[2], "Test Plains");
    EffectPlan second;
    ASSERT_EQ(planClone(*this, kStageLine, stage, plains, second).toStdString(), std::string());
    QList<ResolveUndoStep> steps2;
    second.effects.first()->execute(ges, steps2);
    EXPECT_EQ(stage->getCopyOf(), QString("Test Plains"));
    EXPECT_EQ(abilityCount(*this, stage, "Clone"), 1);

    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    ASSERT_EQ(steps2.size(), 1);
    EXPECT_TRUE(handler->checkUndo(game, steps2.first()).isEmpty());
    handler->undo(game, steps2.first(), ges);
    EXPECT_EQ(stage->getCopyOf(), QString("Test Forest"));
    EXPECT_EQ(stage->getCopyMods().grantedAbility, kStageLine);

    handler->undo(game, steps.first(), ges);
    EXPECT_TRUE(stage->getCopyOf().isEmpty());
    EXPECT_TRUE(stage->getCopyMods().isEmpty());
    EXPECT_EQ(abilityCount(*this, stage, "Clone"), 1);
    EXPECT_EQ(abilityCount(*this, stage, "Mana"), 0);
}

TEST_F(CloneGainAbilityTest, RealVolrathActivatedTwiceInTheWindowRevertsToVolrathAtMyNextTurn)
{
    if (realScript(QStringLiteral("v/volrath_the_shapestealer.txt")).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *volrath = put(players[0], "Volrath, the Shapestealer");
    Server_Card *forest = put(players[1], "Test Forest");
    Server_Card *plains = put(players[2], "Test Plains");
    ASSERT_NE(volrath, nullptr);
    const QString line = QStringLiteral("AB$ Clone | Cost$ 1 | ValidTgts$ Creature.HasCounters | Duration$ "
                                        "UntilYourNextTurn | SetPower$ 7 | SetToughness$ 5 | GainThisAbility$ True");
    GameEventStorage ges;
    EffectPlan first;
    ASSERT_EQ(planClone(*this, line, volrath, forest, first).toStdString(), std::string());
    QList<ResolveUndoStep> steps1;
    first.effects.first()->execute(ges, steps1);
    ASSERT_TRUE(volrath->isTempCopy());
    EffectPlan second; // the same ending time: allowed
    ASSERT_EQ(planClone(*this, line, volrath, plains, second).toStdString(), std::string());
    QList<ResolveUndoStep> steps2;
    second.effects.first()->execute(ges, steps2);
    EXPECT_EQ(volrath->getCopyOf(), QString("Test Plains"));
    // another ending time or a permanent copy is not
    EffectPlan other;
    EXPECT_FALSE(planClone(*this, QString(line).replace("UntilYourNextTurn", "UntilEndOfTurn"), volrath, forest, other)
                     .isEmpty());
    EXPECT_FALSE(planClone(*this, QString(line).remove(QStringLiteral("Duration$ UntilYourNextTurn | ")), volrath,
                           forest, other)
                     .isEmpty());
    const int mine = players[0]->getPlayerId();
    game->setActivePlayer(players[1]->getPlayerId());
    EXPECT_EQ(volrath->getCopyOf(), QString("Test Plains"));
    game->setActivePlayer(mine);
    EXPECT_FALSE(volrath->isTempCopy());
    EXPECT_TRUE(volrath->getCopyOf().isEmpty());
    EXPECT_TRUE(volrath->getCopyMods().isEmpty());
}

TEST_F(CloneGainAbilityTest, OtherFormsAreRefusedAndChangeNothing)
{
    startGame();
    Server_Card *sub = put(players[0], "Test Sub");
    Server_Card *forest = put(players[1], "Test Forest");
    // t8-094: a temporary duration is read (the temp-copy record reverts the copy); a false value is still refused.
    for (const char *line : {"AB$ Clone | Cost$ T | ValidTgts$ Land | GainThisAbility$ False"}) {
        EffectPlan plan;
        EXPECT_FALSE(planClone(*this, QString::fromLatin1(line), sub, forest, plan).isEmpty()) << line;
        EXPECT_TRUE(plan.effects.isEmpty()) << line;
    }
    // Q5a: the sub-ability form (the card's own DBCopy link, run as SubAbility$ of its root ability) is read: the
    // copy keeps the root ability and the SVar. A line no SVar holds is still refused (loop above).
    const rules::CardFace *face = serverrules::printedFaceOf(server.library, sub);
    ASSERT_NE(face, nullptr);
    const QString dbLine = face->svars.value(QStringLiteral("DBCopy"));
    ASSERT_FALSE(dbLine.isEmpty());
    EffectPlan subPlan;
    EXPECT_EQ(planClone(*this, dbLine, sub, forest, subPlan).toStdString(), std::string());
    ASSERT_EQ(subPlan.effects.size(), 1);
    EXPECT_TRUE(sub->getCopyOf().isEmpty()); // planning changes nothing
    EXPECT_TRUE(sub->getCopyMods().isEmpty());
}

TEST_F(CloneGainAbilityTest, TriggeredFormKeepsTheTriggerAndItsSvarsAndUndoGivesThemBack)
{
    startGame();
    Server_Card *shifter = put(players[0], "Test Shifter");
    Server_Card *forest = put(players[1], "Test Forest");
    ASSERT_NE(shifter, nullptr);
    const rules::CardFace *printed = serverrules::printedFaceOf(server.library, shifter);
    ASSERT_NE(printed, nullptr);
    const QString line = printed->svars.value(QStringLiteral("TrigShift"));
    ASSERT_FALSE(line.isEmpty());

    EffectPlan plan;
    ASSERT_EQ(planClone(*this, line, shifter, forest, plan).toStdString(), std::string());
    ASSERT_EQ(plan.effects.size(), 1);
    GameEventStorage ges;
    QList<ResolveUndoStep> steps;
    plan.effects.first()->execute(ges, steps);
    ASSERT_EQ(steps.size(), 1);

    EXPECT_EQ(shifter->getCopyOf(), QString("Test Forest"));
    const rules::CardFace *copy = serverrules::printedFaceOf(server.library, shifter);
    ASSERT_NE(copy, nullptr);
    // The Forest's mana ability, plus the host's trigger and the SVars it runs on.
    EXPECT_EQ(abilityCount(*this, shifter, "Mana"), 1);
    ASSERT_EQ(copy->triggers.size(), 1);
    EXPECT_EQ(copy->triggers.first().param(QStringLiteral("Execute")), QString("TrigShift"));
    EXPECT_EQ(copy->svars.value(QStringLiteral("TrigShift")), line);
    EXPECT_EQ(copy->svars.value(QStringLiteral("Note")), QString("Count$Valid Land.YouCtrl"));
    EXPECT_TRUE(shifter->getAnnotation().contains("has this ability"));
    // The copied card is untouched.
    EXPECT_TRUE(serverrules::printedFaceOf(server.library, forest)->triggers.isEmpty());

    // It can become a copy again and still has the trigger.
    Server_Card *plains = put(players[2], "Test Plains");
    EffectPlan second;
    ASSERT_EQ(planClone(*this, line, shifter, plains, second).toStdString(), std::string());
    QList<ResolveUndoStep> steps2;
    second.effects.first()->execute(ges, steps2);
    EXPECT_EQ(shifter->getCopyOf(), QString("Test Plains"));
    EXPECT_EQ(serverrules::printedFaceOf(server.library, shifter)->triggers.size(), 1);

    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    ASSERT_EQ(steps2.size(), 1);
    handler->undo(game, steps2.first(), ges);
    EXPECT_EQ(shifter->getCopyOf(), QString("Test Forest"));
    handler->undo(game, steps.first(), ges);
    EXPECT_TRUE(shifter->getCopyOf().isEmpty());
    EXPECT_TRUE(shifter->getCopyMods().isEmpty());
    EXPECT_TRUE(serverrules::printedFaceOf(server.library, shifter)->triggers.size() == 1); // its own, unchanged
}

TEST_F(CloneGainAbilityTest, TriggeredFormWithoutItsTriggerOnTheSourceIsRefused)
{
    startGame();
    Server_Card *orphan = put(players[0], "Test Orphan");
    Server_Card *forest = put(players[1], "Test Forest");
    ASSERT_NE(orphan, nullptr);
    const QString line = serverrules::printedFaceOf(server.library, orphan)->svars.value(QStringLiteral("TrigOrphan"));
    EffectPlan plan;
    EXPECT_FALSE(planClone(*this, line, orphan, forest, plan).isEmpty());
    EXPECT_TRUE(plan.effects.isEmpty());
    EXPECT_TRUE(orphan->getCopyOf().isEmpty());
}

TEST_F(CloneGainAbilityTest, GrantedTriggerThatRunsAnUngrantedSVarIsRefused)
{
    startGame();
    Server_Card *broken = put(players[0], "Test Broken");
    Server_Card *forest = put(players[1], "Test Forest");
    ASSERT_NE(broken, nullptr);
    ASSERT_NE(forest, nullptr);
    const rules::CardFace *face = serverrules::printedFaceOf(server.library, broken);
    ASSERT_NE(face, nullptr);
    const QString line = face->svars.value(QStringLiteral("TrigBroken"));
    ASSERT_FALSE(line.isEmpty());
    // GrantedTrig's Execute$ names NotGranted, which AddSVars$ does not carry: planning refuses instead of
    // building a copy whose trigger points at an SVar its face does not define.
    EffectPlan plan;
    EXPECT_FALSE(planClone(*this, line, broken, forest, plan).isEmpty());
    EXPECT_TRUE(plan.effects.isEmpty());
    EXPECT_TRUE(broken->getCopyOf().isEmpty());
    EXPECT_TRUE(broken->getCopyMods().isEmpty());
}

/// The copied face with its granted ability is cached by address. A new face at an old address must be read again, also
/// when it has the same name and as many abilities.
TEST_F(CloneGainAbilityTest, ANewFaceAtAnOldAddressIsRead)
{
    Server_Card copy({"Test Stage", ""}, 1, 0, 0);
    copy.setCopyOf(QStringLiteral("Test Forest"));
    CardRulesState::CopyMods mods;
    mods.grantedAbility = kStageLine;
    copy.setCopyMods(mods);
    const rules::CardFace *face = serverrules::printedFaceOf(server.library, &copy);
    ASSERT_NE(face, nullptr);
    ASSERT_EQ(face->abilities.size(), 2);
    ASSERT_EQ(face->abilities.first().param("Produced"), QStringLiteral("G"));

    const auto forest = server.library.find(QStringLiteral("Test Forest"));
    auto &printed = const_cast<rules::CardFace &>(forest.script->faces[forest.face]);
    printed.abilities = {rules::ScriptAbility::parse("AB$ Mana | Cost$ T | Produced$ R")};
    face = serverrules::printedFaceOf(server.library, &copy);
    ASSERT_NE(face, nullptr);
    ASSERT_EQ(face->abilities.size(), 2);
    EXPECT_EQ(face->abilities.first().param("Produced"), QStringLiteral("R"));

    printed.types = QStringLiteral("Land Mountain");
    EXPECT_EQ(serverrules::printedFaceOf(server.library, &copy)->types, QStringLiteral("Land Mountain"));
}

} // namespace
