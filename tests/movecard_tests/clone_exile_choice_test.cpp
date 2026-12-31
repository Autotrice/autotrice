/** @file clone_exile_choice_test.cpp
 *  @brief Issue 4784 (CR 707.2, 607.2a): a Clone link copies a card in exile that its source exiled (Lazav, Wearer of
 * Faces). Uses the real Lazav script.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effect_support_card_snapshot.h"
#include "game/effects/exiled_with.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "movecard_test_fixture.h"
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
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

using movecard_test::QuietRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"giant", "Name:Test Giant\nManaCost:4 R\nTypes:Creature Giant\nPT:5/5\n"},
    {"lazav_wearer_of_faces",
     "Name:Lazav, Wearer of Faces\n"
     "ManaCost:U B\n"
     "Types:Legendary Creature Shapeshifter Detective\n"
     "PT:2/3\n"
     "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigExile | TriggerDescription$ Whenever CARDNAME attacks, "
     "exile target card from a graveyard, then investigate.\n"
     "SVar:TrigExile:DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Card | SubAbility$ "
     "DBInvestigate\n"
     "SVar:DBInvestigate:DB$ Investigate\n"
     "T:Mode$ Sacrificed | ValidPlayer$ You | ValidCard$ Clue.YouCtrl | Execute$ TrigClone | TriggerZones$ "
     "Battlefield | TriggerDescription$ Whenever you sacrifice a Clue, you may have NICKNAME become a copy of a "
     "creature card exiled with it until end of turn.\n"
     "SVar:TrigClone:DB$ Clone | Choices$ Creature.ExiledWithSource | ChoiceZone$ Exile | Optional$ True | Duration$ "
     "UntilEndOfTurn\n"
     "Oracle:Whenever Lazav attacks, exile target card from a graveyard, then investigate.\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Giant", "Lazav, Wearer of Faces"}) {
        for (int i = 0; i < 10; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class CloneExileChoiceTest : public ::testing::Test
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

QString planClone(CloneExileChoiceTest &t, const QString &line, Server_Card *source, PlanFixture &f, EffectPlan &plan)
{
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    EXPECT_NE(handler, nullptr);
    EffectPlanContext ctx;
    ctx.game = t.game;
    ctx.caster = t.players[0];
    ctx.library = &t.server.library;
    ctx.sourcePermanent = source;
    ctx.spell = source; // as for a spell on the stack: the exiled-with host is the source itself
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

void run(CloneExileChoiceTest &t, EffectPlan &plan, QList<ResolveUndoStep> &steps)
{
    GameEventStorage ges;
    for (const auto &effect : plan.effects) {
        effect->execute(ges, steps);
    }
    (void)t;
}

const char *kLazavClone =
    "DB$ Clone | Choices$ Creature.ExiledWithSource | ChoiceZone$ Exile | Optional$ True | Duration$ UntilEndOfTurn";

TEST_F(CloneExileChoiceTest, SourceBecomesACopyOfACreatureCardItExiled)
{
    startGame();
    Server_Card *lazav = put(players[0], "Lazav, Wearer of Faces");
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::EXILE);
    Server_Card *giant = put(players[1], "Test Giant", ZoneNames::EXILE);
    ASSERT_NE(lazav, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(giant, nullptr);
    // The graveyard exile in Lazav's attack trigger is recorded with Lazav (CR 607.2a); the giant was exiled by
    // something else.
    effecthandlers::addExiledWithRecord(game, lazav, lazav->getZoneChanges(), players[0], bear);

    PlanFixture f;
    f.answer = effectsupport::cardOptionKey(bear);
    EffectPlan plan;
    ASSERT_EQ(planClone(*this, kLazavClone, lazav, f, plan).toStdString(), std::string());
    ASSERT_EQ(f.asked.size(), 1) << "Optional: the only pick is offered";
    EXPECT_TRUE(f.asked.first().contains("exile")) << f.asked.first().toStdString();
    ASSERT_EQ(plan.effects.size(), 1);
    QList<ResolveUndoStep> steps;
    run(*this, plan, steps);
    EXPECT_EQ(lazav->getCopyOf(), QString("Test Bear")) << "a copy of the exiled card, not of the giant";
    ASSERT_EQ(steps.size(), 1);
    GameEventStorage ges;
    EffectHandlerRegistry::instance().find("Clone")->undo(game, steps.first(), ges);
    EXPECT_TRUE(lazav->getCopyOf().isEmpty());
}

/// The real route: Lazav's own graveyard exile (a ChangeZone planned the way its attack trigger plans it) records the
/// card with Lazav (zone_handler.cpp planRecordingExile), then the Clone picks it. Nothing is seeded by hand.
TEST_F(CloneExileChoiceTest, ACardLazavExiledItselfIsTheOneItCanCopyAndUndoRestores)
{
    startGame();
    Server_Card *lazav = put(players[0], "Lazav, Wearer of Faces");
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *giant = put(players[1], "Test Giant", ZoneNames::EXILE); // exiled by something else
    ASSERT_NE(lazav, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(giant, nullptr);

    // The attack trigger's exile link, with Lazav as the source on the stack and the bear as its target.
    const EffectHandler *changeZone = EffectHandlerRegistry::instance().find("ChangeZone");
    ASSERT_NE(changeZone, nullptr);
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.sourcePermanent = lazav;
    ctx.spell = lazav;
    ctx.players = {players[0], players[1], players[2]};
    ctx.targeted = true;
    ctx.targetsKnown = true;
    ctx.targetCard = bear;
    ctx.targetZone = ZoneNames::GRAVE;
    ctx.targetController = players[1];
    ctx.targets = {EffectTarget{players[1], bear, players[1], ZoneNames::GRAVE}};
    ctx.chainTargets = ctx.targets;
    EffectPlan exilePlan;
    ASSERT_EQ(changeZone
                  ->plan(rules::ScriptAbility::parse(
                             "DB$ ChangeZone | Origin$ Graveyard | Destination$ Exile | ValidTgts$ Card"),
                         ctx, exilePlan)
                  .toStdString(),
              std::string());
    QList<ResolveUndoStep> exileSteps;
    run(*this, exilePlan, exileSteps);
    ASSERT_EQ(bear->getZone()->getName(), QString(ZoneNames::EXILE));

    PlanFixture f;
    f.answer = effectsupport::cardOptionKey(bear);
    EffectPlan plan;
    const QString line = QString::fromLatin1(kLazavClone) + QStringLiteral(" | AddColors$ Red");
    ASSERT_EQ(planClone(*this, line, lazav, f, plan).toStdString(), std::string());
    ASSERT_EQ(f.asked.size(), 1) << "the one card Lazav exiled is offered; the giant is not";
    ASSERT_EQ(plan.effects.size(), 1);
    QList<ResolveUndoStep> steps;
    run(*this, plan, steps);
    EXPECT_EQ(lazav->getCopyOf(), QString("Test Bear"));
    EXPECT_EQ(lazav->getCopyMods().addColors, QStringList{"Red"});
    ASSERT_EQ(steps.size(), 1);
    GameEventStorage ges;
    EffectHandlerRegistry::instance().find("Clone")->undo(game, steps.first(), ges);
    EXPECT_TRUE(lazav->getCopyOf().isEmpty());
    EXPECT_TRUE(lazav->getCopyMods().addColors.isEmpty());
}

TEST_F(CloneExileChoiceTest, NothingExiledWithTheSourceChangesNothing)
{
    startGame();
    Server_Card *lazav = put(players[0], "Lazav, Wearer of Faces");
    put(players[1], "Test Giant", ZoneNames::EXILE);
    PlanFixture f;
    EffectPlan plan;
    EXPECT_EQ(planClone(*this, kLazavClone, lazav, f, plan).toStdString(), std::string());
    EXPECT_TRUE(f.asked.isEmpty());
    EXPECT_TRUE(plan.effects.isEmpty());
}

TEST_F(CloneExileChoiceTest, LazavCloneLinkIsSupportedByTheRules)
{
    const rules::ScriptAbility link = rules::ScriptAbility::parse(QString::fromLatin1(kLazavClone));
    rules::CopySpec spec;
    ASSERT_TRUE(rules::CopySpec::parse(link, {}, spec));
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.choiceZone, QString("Exile"));
    // Olag's colour exception reads two colour names.
    rules::CopySpec olag;
    ASSERT_TRUE(rules::CopySpec::parse(rules::ScriptAbility::parse(QStringLiteral(
                                           "DB$ Clone | Choices$ Creature.ExiledWithSource | ChoiceZone$ Exile | "
                                           "AddColors$ Blue,Black")),
                                       {}, olag));
    EXPECT_EQ(olag.addColors, (QStringList{"Blue", "Black"}));
}

} // namespace
