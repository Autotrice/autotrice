/** @file fix_4100_board_eval_scope_test.cpp
 *  @brief #4100: read-only board passes share one BoardEvalScope, counted through board index builds.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
#include "game/server_eval_cache.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    {"test_forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"test_bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"test_flyer", "Name:Test Flyer\nManaCost:2 U\nTypes:Creature Bird\nPT:2/1\nK:Flying\n"},
    {"test_orgg",
     "Name:Test Orgg\nManaCost:4 R\nTypes:Creature Orgg\nPT:6/6\nK:You may assign CARDNAME's combat damage divided as "
     "you choose among defending player and/or any number of creatures they control.\n"},
    {"test_moat",
     "Name:Test Moat\nManaCost:2 W\nTypes:Enchantment\nS:Mode$ CantAttack | ValidCard$ Creature.OppCtrl\n"},
    {"test_rage",
     "Name:Test Rage\nManaCost:1 R\nTypes:Enchantment\nS:Mode$ MustAttack | ValidCreature$ Creature.YouCtrl\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class BoardEvalScopeTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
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
                          .commanderRules = false,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    Server_Card *put(Server_Player *player, const QString &name, const char *toZone = ZoneNames::TABLE)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        auto *card = new Server_Card({name, QString()}, player->newCardId(), 0, 0);
        hand->insertCard(card, -1, 0);
        Server_CardZone *dest = zone(player, toZone);
        if (dest == hand) {
            return card;
        }
        const QList<Server_Card *> before = dest->getCards();
        CardToMove cardMove;
        cardMove.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, hand, {&cardMove}, dest, 0, 0), Response::RespOk);
        for (Server_Card *moved : dest->getCards()) {
            if (!before.contains(moved)) {
                // The server only knows P/T from the client's card database; tests set it.
                if (name == QLatin1String("Test Bear")) {
                    moved->setPT(QStringLiteral("2/2"));
                } else if (name == QLatin1String("Test Flyer")) {
                    moved->setPT(QStringLiteral("2/1"));
                } else if (name == QLatin1String("Test Orgg")) {
                    moved->setPT(QStringLiteral("6/6"));
                }
                return moved;
            }
        }
        ADD_FAILURE() << name.toStdString() << " did not arrive";
        return nullptr;
    }

    /// 30 permanents per player (60 on the table), well past the 40+ of the issue.
    void populateBigBoard(bool withRestrictions)
    {
        for (int p = 0; p < 2; ++p) {
            for (int i = 0; i < 12; ++i) {
                ASSERT_NE(put(players[p], QStringLiteral("Test Forest")), nullptr);
            }
            for (int i = 0; i < 8; ++i) {
                ASSERT_NE(put(players[p], QStringLiteral("Test Bear")), nullptr);
            }
            for (int i = 0; i < 8; ++i) {
                ASSERT_NE(put(players[p], QStringLiteral("Test Flyer")), nullptr);
            }
        }
        if (withRestrictions) {
            ASSERT_NE(put(players[1], QStringLiteral("Test Moat")), nullptr);
            ASSERT_NE(put(players[0], QStringLiteral("Test Rage")), nullptr);
        }
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    Response::ResponseCode declareAttackersCommand(Server_Player *player, const Server_Card *card, int defenderPlayer)
    {
        GameCommand command;
        auto *declare = command.MutableExtension(Command_DeclareAttacker::ext);
        declare->set_card_id(card->getId());
        declare->set_defender_player_id(defenderPlayer);
        declare->set_defender_card_id(-1);
        return send(player, command);
    }

    Response::ResponseCode confirmCombatCommand(Server_Player *player, Command_ConfirmCombat::Step step)
    {
        GameCommand command;
        command.MutableExtension(Command_ConfirmCombat::ext)->set_step(step);
        return send(player, command);
    }
};

struct Counts
{
    quint64 builds = 0;
    quint64 unscoped = 0;
};

Counts indexCounts()
{
    return {serverrules::boardIndexBuiltCount(), serverrules::unscopedBoardIndexBuiltCount()};
}

Counts deltaSince(const Counts &before)
{
    const Counts now = indexCounts();
    return {now.builds - before.builds, now.unscoped - before.unscoped};
}

TEST_F(BoardEvalScopeTest, TurnStartPowerSurgeCountBuildsOneScopedIndex)
{
    // Player 1's turn starts with a big untapped board: the NumPowerSurgeLands count must not build an index per land.
    for (int i = 0; i < 18; ++i) {
        ASSERT_NE(put(players[1], QStringLiteral("Test Forest")), nullptr);
    }
    for (int i = 0; i < 12; ++i) {
        ASSERT_NE(put(players[1], QStringLiteral("Test Bear")), nullptr);
    }
    for (int i = 0; i < 10; ++i) {
        ASSERT_NE(put(players[1], QStringLiteral("Test Flyer")), nullptr);
    }
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }
    const Counts before = indexCounts();
    game->setActivePlayer(players[1]->getPlayerId());
    const Counts used = deltaSince(before);
    EXPECT_EQ(game->getTurnHistory()->untappedLandsAtTurnStart.value(players[1]->getPlayerId()), 18);
    EXPECT_EQ(used.unscoped, 0U) << "turn start built " << used.builds << " indexes, " << used.unscoped
                                 << " outside a scope";
    EXPECT_LE(used.builds, 12U) << "turn start built " << used.builds << " indexes";
    std::cerr << "[PERF] TurnStartPowerSurgeCount: builds=" << used.builds << " unscoped=" << used.unscoped << "\n";
}

TEST_F(BoardEvalScopeTest, DeclareAttackersCommandAndRestrictionChecksShareScopes)
{
    populateBigBoard(true);
    Server_Card *attacker = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Test Bear")) {
            attacker = card;
            break;
        }
    }
    ASSERT_NE(attacker, nullptr);
    game->setActivePhase(combat::DECLARE_ATTACKERS_PHASE);

    const Counts before = indexCounts();
    ASSERT_EQ(declareAttackersCommand(players[0], attacker, players[1]->getPlayerId()), Response::RespOk);
    const Counts declared = deltaSince(before);
    EXPECT_TRUE(attacker->getAttacking());
    EXPECT_EQ(declared.unscoped, 0U) << "declare attacker built " << declared.builds << " indexes, "
                                     << declared.unscoped << " outside a scope";
    EXPECT_LE(declared.builds, 8U) << "declare attacker built " << declared.builds << " indexes";
    std::cerr << "[PERF] DeclareAttackersCommand: builds=" << declared.builds << " unscoped=" << declared.unscoped
              << "\n";

    // Direct checks (as other callers run them) each build the index once inside their own scope.
    {
        const Counts checkBefore = indexCounts();
        const QList<CombatIssue> issues =
            combatRestrictionIssues(game, server.library, game->getCombat().getAttacks(), false);
        const Counts check = deltaSince(checkBefore);
        EXPECT_FALSE(issues.isEmpty());
        EXPECT_EQ(check.builds, 1U) << "combatRestrictionIssues built " << check.builds << " indexes";
        EXPECT_EQ(check.unscoped, 0U);
    }
    {
        const CombatAttack &attack = game->getCombat().getAttacks().first();
        const Server_Card *blocker = nullptr;
        for (Server_Card *card : zone(players[1], ZoneNames::TABLE)->getCards()) {
            if (card->getName() == QLatin1String("Test Flyer")) {
                blocker = card;
                break;
            }
        }
        ASSERT_NE(blocker, nullptr);
        const Counts checkBefore = indexCounts();
        const BlockVerdict verdict = blockVerdict(game, server.library, attack, attacker, blocker);
        const Counts check = deltaSince(checkBefore);
        EXPECT_EQ(verdict.kind, BlockVerdict::Legal);
        EXPECT_LE(check.builds, 1U) << "blockVerdict built " << check.builds << " indexes";
        EXPECT_EQ(check.unscoped, 0U);
    }
}

TEST_F(BoardEvalScopeTest, CombatDamagePlanningAndKeywordDivisionBuildOneScopedIndex)
{
    // A 40+ permanent board where only three of the defender's permanents are creatures: the division keyword's
    // askKeywordDivision reads every permanent's types, while the offered splits stay under the server's cap.
    for (int i = 0; i < 40; ++i) {
        ASSERT_NE(put(players[1], QStringLiteral("Test Forest")), nullptr);
    }
    for (int i = 0; i < 3; ++i) {
        ASSERT_NE(put(players[1], QStringLiteral("Test Bear")), nullptr);
    }
    for (int i = 0; i < 10; ++i) {
        ASSERT_NE(put(players[0], QStringLiteral("Test Forest")), nullptr);
    }
    Server_Card *orgg = put(players[0], QStringLiteral("Test Orgg"));
    ASSERT_NE(orgg, nullptr);
    {
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }
    game->setActivePhase(combat::DECLARE_ATTACKERS_PHASE);
    ASSERT_EQ(declareAttackersCommand(players[0], orgg, players[1]->getPlayerId()), Response::RespOk);
    ASSERT_EQ(confirmCombatCommand(players[0], Command_ConfirmCombat::ATTACKERS), Response::RespOk);
    game->setActivePhase(combat::DECLARE_BLOCKERS_PHASE);
    ASSERT_EQ(confirmCombatCommand(players[1], Command_ConfirmCombat::BLOCKERS), Response::RespOk);

    // The division keyword asks the attacking player how the Orgg splits its damage among the defender's creatures:
    // that planning half only reads the board (one scope) and opens a prompt instead of changing it.
    const Counts before = indexCounts();
    CombatResolver resolver(game, server.library);
    Command_DealCombatDamage cmd;
    GameEventStorage ges;
    QString summary;
    const QString refused = resolver.deal(players[0], cmd, ges, summary);
    const Counts planned = deltaSince(before);
    EXPECT_FALSE(refused.isEmpty());
    EXPECT_NE(game->getPendingResolve(), nullptr) << refused.toStdString();
    EXPECT_EQ(planned.unscoped, 0U) << "combat planning built " << planned.builds << " indexes, " << planned.unscoped
                                    << " outside a scope";
    // One build for the planning pass, and at most one more for the prompt's own read-only scope.
    EXPECT_LE(planned.builds, 2U) << "combat planning built " << planned.builds << " indexes";
    std::cerr << "[PERF] CombatDamagePlanning: builds=" << planned.builds << " unscoped=" << planned.unscoped << "\n";

    // answerDeal's planning pass also shares one scope, even when the answer is refused before anything changes.
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    const Counts answerBefore = indexCounts();
    const Response::ResponseCode answer = CombatResolver::answerDeal(game, *pending, {QStringLiteral("bogus")}, ges);
    const Counts answered = deltaSince(answerBefore);
    EXPECT_EQ(answer, Response::RespContextError);
    EXPECT_EQ(answered.unscoped, 0U) << "answerDeal planned with " << answered.builds << " indexes, "
                                     << answered.unscoped << " outside a scope";
    EXPECT_EQ(answered.builds, 1U) << "answerDeal planning built " << answered.builds << " indexes";
    std::cerr << "[PERF] CombatDamageAnswerPlanning: builds=" << answered.builds << " unscoped=" << answered.unscoped
              << "\n";
}

} // namespace
