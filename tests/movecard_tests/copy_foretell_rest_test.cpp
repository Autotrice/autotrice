/** @file copy_foretell_rest_test.cpp
 *  @brief W22-12 + W23-12: Temporary clones, GainThisAbility, and remaining foretell shapes: W22-12 + W23-12: Temporary
 * clones, GainThisAbility, and remaining foretell shapes Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effect_duration.h"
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
#include <libcockatrice/rules/script_support.h>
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
    {"shell", "Name:Test Shell\nManaCost:3\nTypes:Creature Shapeshifter\nPT:0/0\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 30; ++i) {
        deck.addCard(i % 2 ? "Test Bear" : "Test Shell", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopyForetellRestTest : public ::testing::Test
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
};

/// Plans and executes `link` for @p shell (the Clone's own permanent); returns the undo steps.
QList<ResolveUndoStep> runClone(Server_Game *game,
                                const rules::CardScriptLibrary &library,
                                Server_Player *caster,
                                Server_Player *other,
                                Server_Card *shell,
                                const char *text,
                                QString *refusal = nullptr)
{
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    EXPECT_NE(handler, nullptr);
    const rules::ScriptAbility link = rules::ScriptAbility::parse(QString::fromLatin1(text));
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = caster;
    ctx.library = &library;
    ctx.sourcePermanent = shell;
    ctx.players = {caster, other};
    ctx.ask = [&](const PromptSpec &spec, QStringList &keys) {
        keys = {spec.options.value(0).key};
        return true;
    };
    EffectPlan plan;
    const QString reason = handler->plan(link, ctx, plan);
    if (refusal) {
        *refusal = reason;
    }
    QList<ResolveUndoStep> steps;
    GameEventStorage ges;
    for (const auto &effect : plan.effects) {
        effect->execute(ges, steps);
    }
    return steps;
}

void endTurn(Server_Game *game)
{
    serverrules::DurationMoment moment;
    moment.kind = serverrules::DurationMoment::TurnEnd;
    moment.activePlayer = game->getActivePlayer();
    GameEventStorage ges;
    game->sweepDurations(moment, ges);
}

TEST_F(CopyForetellRestTest, EndOfTurnCloneRevertsAtCleanup)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    Server_Card *shell = put(players[0], "Test Shell");
    ASSERT_NE(shell, nullptr);
    QString refusal;
    const auto steps = runClone(game, server.library, players[0], players[1], shell,
                                "DB$ Clone | Choices$ Creature.Other | Duration$ UntilEndOfTurn", &refusal);
    ASSERT_EQ(refusal.toStdString(), std::string());
    ASSERT_EQ(steps.size(), 1);
    EXPECT_EQ(shell->getCopyOf(), QString("Test Bear"));
    EXPECT_TRUE(shell->isTempCopy());
    EXPECT_EQ(serverrules::faceOf(server.library, shell)->pt, QString("2/2"));

    endTurn(game);
    EXPECT_TRUE(shell->getCopyOf().isEmpty());
    EXPECT_FALSE(shell->isTempCopy());
    EXPECT_EQ(serverrules::faceOf(server.library, shell)->pt, QString("0/0"));
    EXPECT_FALSE(shell->getAnnotation().contains("Copy of"));
}

TEST_F(CopyForetellRestTest, PermanentCloneSurvivesCleanup)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    Server_Card *shell = put(players[0], "Test Shell");
    ASSERT_NE(shell, nullptr);
    const auto steps =
        runClone(game, server.library, players[0], players[1], shell, "DB$ Clone | Choices$ Creature.Other");
    ASSERT_EQ(steps.size(), 1);
    EXPECT_FALSE(shell->isTempCopy());
    endTurn(game);
    EXPECT_EQ(shell->getCopyOf(), QString("Test Bear"));
}

TEST_F(CopyForetellRestTest, UndoingAnEndOfTurnCloneClearsTheTimer)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    Server_Card *shell = put(players[0], "Test Shell");
    ASSERT_NE(shell, nullptr);
    const auto steps = runClone(game, server.library, players[0], players[1], shell,
                                "DB$ Clone | Choices$ Creature.Other | Duration$ UntilEndOfTurn");
    ASSERT_EQ(steps.size(), 1);
    const EffectHandler *handler = EffectHandlerRegistry::instance().find("Clone");
    GameEventStorage ges;
    EXPECT_TRUE(handler->checkUndo(game, steps.first()).isEmpty());
    handler->undo(game, steps.first(), ges);
    EXPECT_TRUE(shell->getCopyOf().isEmpty());
    EXPECT_FALSE(shell->isTempCopy());
    // A later cleanup leaves the card alone.
    endTurn(game);
    EXPECT_TRUE(shell->getCopyOf().isEmpty());
}

// #3682: the copy is tied to its source, which is still on the battlefield.
TEST_F(CopyForetellRestTest, CloneUntilHostLeavesPlayIsTiedToItsSource)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    Server_Card *shell = put(players[0], "Test Shell");
    ASSERT_NE(shell, nullptr);
    QString refusal;
    const auto steps = runClone(game, server.library, players[0], players[1], shell,
                                "DB$ Clone | Choices$ Creature.Other | Duration$ UntilHostLeavesPlay", &refusal);
    EXPECT_EQ(refusal.toStdString(), std::string());
    EXPECT_EQ(steps.size(), 1);
    EXPECT_EQ(shell->getCopyOf(), QString("Test Bear"));
    EXPECT_TRUE(shell->isTempCopyTiedToSource());
}

TEST_F(CopyForetellRestTest, UnreadDurationAndGainThisAbilityAreRefused)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    Server_Card *shell = put(players[0], "Test Shell");
    ASSERT_NE(shell, nullptr);
    for (const char *text : {"DB$ Clone | Choices$ Creature.Other | Duration$ UntilTargetedUntaps",
                             "DB$ Clone | Choices$ Creature.Other | GainThisAbility$ True"}) {
        QString refusal;
        const auto steps = runClone(game, server.library, players[0], players[1], shell, text, &refusal);
        EXPECT_FALSE(refusal.isEmpty()) << text;
        EXPECT_TRUE(steps.isEmpty()) << text;
        EXPECT_TRUE(shell->getCopyOf().isEmpty()) << text;
    }
}

} // namespace
