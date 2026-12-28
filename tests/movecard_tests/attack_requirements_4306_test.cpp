/** @file attack_requirements_4306_test.cpp
 *  @brief #4306: attack requirements (goad, MustAttack statics, MustAttackPlayer$ buffs) are read with or without
 *         declared attacks, warn when combat would pass without the required attack, and carry server markers.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
#include "game/server_game.h"
#include "game/server_keyword_statics.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QMap>
#include <QPair>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/event_card_effects_changed.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const auto &notice = event.GetExtension(Event_GameLogNotice::ext);
                notices.append(notice.notice_type());
                if (notice.notice_type() == Event_GameLogNotice::COMBAT_REFUSED) {
                    refusalReasons.append(QString::fromStdString(notice.reason()));
                }
            }
            if (event.HasExtension(Event_CardEffectsChanged::ext)) {
                for (const auto &card : event.GetExtension(Event_CardEffectsChanged::ext).cards()) {
                    QStringList goaders;
                    for (const std::string &goader : card.goaded_by()) {
                        goaders.append(QString::fromStdString(goader));
                    }
                    cardMarkers[card.card_id()] = {goaders, card.must_attack()};
                }
            }
        }
    }
    QList<int> notices;
    QStringList refusalReasons;
    QMap<int, QPair<QStringList, bool>> cardMarkers; // card id -> (goaded_by names, must_attack)
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"rage", "Name:Test Rage\nManaCost:1 R\nTypes:Enchantment\nS:Mode$ MustAttack | ValidCreature$ Creature.YouCtrl\n"},
    {"moat", "Name:Test Moat\nManaCost:2 W\nTypes:Enchantment\nS:Mode$ CantAttack | ValidCard$ Creature.OppCtrl\n"},
    {"gift", "Name:Test Gift\nManaCost:1 W\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Creature.YouCtrl | "
             "AddKeyword$ Flying | Condition$ TestNeverSupported\n"},
    {"arbiter", "Name:Test Arbiter\nManaCost:4\nTypes:Artifact Creature Construct\nPT:1/5\n"
                "S:Mode$ AttackRestrict | MaxAttackers$ 1 | Description$ No more than one creature can attack.\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bear", "Test Bear", "Test Bear", "Test Rage", "Test Moat", "Test Gift", "Test Arbiter"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AttackRequirements4306Test : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    ResponseContainer rc{0};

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
        ASSERT_EQ(game->getActivePlayer(), 0);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to the battlefield.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *moved : zone(player, to)->getCards()) {
                    if (!before.contains(moved)) {
                        moved->setSummoningSick(false);
                        return moved;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    void goad(Server_Card *card, int controllerId, int goaderId)
    {
        EndOfTurnBuff buff;
        buff.targetPlayerId = controllerId;
        buff.targetCardId = card->getId();
        buff.goadedBy = goaderId;
        game->addEotBuffs({buff});
    }

    void mustAttackPlayer(Server_Card *card, int controllerId, int defenderId)
    {
        EndOfTurnBuff buff;
        buff.targetPlayerId = controllerId;
        buff.targetCardId = card->getId();
        buff.mustAttackPlayerId = defenderId;
        game->addEotBuffs({buff});
    }

    Response::ResponseCode setPhase(Server_Player *player, int phase, bool force = false)
    {
        Command_SetActivePhase cmd;
        cmd.set_phase(phase);
        cmd.set_force(force);
        ResponseContainer localRc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdSetActivePhase(cmd, localRc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode nextTurn(Server_Player *player, bool force = false)
    {
        Command_NextTurn cmd;
        cmd.set_force(force);
        ResponseContainer localRc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdNextTurn(cmd, localRc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode runCommand(const GameCommand &command)
    {
        ResponseContainer localRc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = players[0]->processGameCommand(command, localRc, ges);
        ges.sendToGame(game);
        return code;
    }

    Response::ResponseCode declareAttacker(Server_Card *attacker, int defenderId)
    {
        GameCommand command;
        auto *declare = command.MutableExtension(Command_DeclareAttacker::ext);
        declare->set_card_id(attacker->getId());
        declare->set_defender_player_id(defenderId);
        declare->set_defender_card_id(-1);
        return runCommand(command);
    }

    Response::ResponseCode confirmAttackers()
    {
        GameCommand command;
        command.MutableExtension(Command_ConfirmCombat::ext)->set_step(Command_ConfirmCombat::ATTACKERS);
        return runCommand(command);
    }

    void clearNotices()
    {
        for (auto *ui : uis) {
            ui->notices.clear();
            ui->refusalReasons.clear();
            ui->cardMarkers.clear();
        }
    }

    QString refusalText() const
    {
        return uis[0]->refusalReasons.join(QStringLiteral(" | "));
    }

    QList<CombatIssue> issues(const QList<CombatAttack> &attacks)
    {
        return combatRestrictionIssues(game, server.library, attacks, false);
    }

    QStringList reasonsFor(const QList<CombatIssue> &list, int cardId)
    {
        QStringList reasons;
        for (const CombatIssue &issue : list) {
            if (issue.cardId == cardId) {
                reasons.append(issue.reason);
            }
        }
        return reasons;
    }
};

TEST_F(AttackRequirements4306Test, GoadedCreatureStopsLeavingCombatAndCanBeForced)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    goad(bear, 0, 1);
    game->setActivePhase(5);
    clearNotices();
    // Moving to the end step skips the declare attackers step.
    EXPECT_EQ(setPhase(players[0], 10), Response::RespContextError);
    EXPECT_EQ(game->getActivePhase(), 5);
    EXPECT_TRUE(refusalText().contains("Test Bear is goaded and must attack if able")) << refusalText().toStdString();
    // Moving to end of combat skips it too; the player can still go on with force.
    EXPECT_EQ(setPhase(players[0], 8, true), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 8);
}

TEST_F(AttackRequirements4306Test, GoadedCreatureStopsPassingTheTurnAndCanBeForced)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    goad(bear, 0, 1);
    game->setActivePhase(5);
    clearNotices();
    EXPECT_EQ(nextTurn(players[0]), Response::RespContextError);
    EXPECT_EQ(game->getActivePlayer(), 0);
    EXPECT_TRUE(refusalText().contains("Test Bear is goaded and must attack if able")) << refusalText().toStdString();
    EXPECT_EQ(nextTurn(players[0], true), Response::RespOk);
    EXPECT_NE(game->getActivePlayer(), 0);
}

TEST_F(AttackRequirements4306Test, MustAttackStaticWarnsWithNoAttackDeclared)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[0], "Test Rage");
    game->setActivePhase(5);
    clearNotices();
    EXPECT_EQ(setPhase(players[0], 10), Response::RespContextError);
    EXPECT_EQ(game->getActivePhase(), 5);
    EXPECT_TRUE(refusalText().contains("Test Bear must attack if able because of Test Rage"))
        << refusalText().toStdString();
    EXPECT_EQ(setPhase(players[0], 10, true), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 10);
}

TEST_F(AttackRequirements4306Test, MustAttackPlayerBuffWarnsWithNoAttackDeclared)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    mustAttackPlayer(bear, 0, 2);
    game->setActivePhase(5);
    clearNotices();
    EXPECT_EQ(setPhase(players[0], 10), Response::RespContextError);
    EXPECT_EQ(game->getActivePhase(), 5);
    EXPECT_TRUE(refusalText().contains("Test Bear must attack a specific player this turn if able"))
        << refusalText().toStdString();
    EXPECT_EQ(setPhase(players[0], 10, true), Response::RespOk);
}

TEST_F(AttackRequirements4306Test, TappedGoadedCreatureGivesNoWarning)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    bear->setTapped(true);
    goad(bear, 0, 1);
    game->setActivePhase(5);
    clearNotices();
    EXPECT_EQ(setPhase(players[0], 10), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 10);
    EXPECT_EQ(uis[0]->notices.count(Event_GameLogNotice::COMBAT_REFUSED), 0);
    EXPECT_TRUE(issues({}).isEmpty());
}

TEST_F(AttackRequirements4306Test, CantAttackGoadedCreatureGivesNoWarning)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    goad(bear, 0, 1);
    put(players[1], "Test Moat"); // creatures opponents control can't attack
    game->setActivePhase(5);
    clearNotices();
    EXPECT_EQ(setPhase(players[0], 10), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 10);
    EXPECT_EQ(uis[0]->notices.count(Event_GameLogNotice::COMBAT_REFUSED), 0);
    EXPECT_TRUE(issues({}).isEmpty());
}

TEST_F(AttackRequirements4306Test, GoadIsReadTheSameWithEmptyAndNonEmptyAttacks)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    goad(bear, 0, 1);
    CombatAttack attack;
    attack.attackerPlayerId = 0;
    attack.attackerCardId = other->getId();
    attack.defenderPlayerId = 1;
    const QStringList empty = reasonsFor(issues({}), bear->getId());
    const QStringList nonEmpty = reasonsFor(issues({attack}), bear->getId());
    ASSERT_FALSE(empty.isEmpty());
    EXPECT_EQ(empty, nonEmpty);
    EXPECT_TRUE(empty.first().contains("is goaded and must attack if able"));
    EXPECT_EQ(reasonsFor(attackRequirementIssues(game, server.library, {}), bear->getId()), empty);
    EXPECT_EQ(reasonsFor(attackRequirementIssues(game, server.library, {attack}), bear->getId()), empty);
}

TEST_F(AttackRequirements4306Test, MustAttackIsReadTheSameWithEmptyAndNonEmptyAttacks)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    put(players[0], "Test Rage");
    CombatAttack attack;
    attack.attackerPlayerId = 0;
    attack.attackerCardId = other->getId();
    attack.defenderPlayerId = 1;
    const QStringList empty = reasonsFor(issues({}), bear->getId());
    const QStringList nonEmpty = reasonsFor(issues({attack}), bear->getId());
    ASSERT_FALSE(empty.isEmpty());
    EXPECT_EQ(empty, nonEmpty);
    EXPECT_TRUE(empty.first().contains("must attack if able because of Test Rage"));
    EXPECT_EQ(reasonsFor(attackRequirementIssues(game, server.library, {}), bear->getId()), empty);
    EXPECT_EQ(reasonsFor(attackRequirementIssues(game, server.library, {attack}), bear->getId()), empty);
}

TEST_F(AttackRequirements4306Test, MustAttackPlayerBuffIsReadTheSameWithEmptyAndNonEmptyAttacks)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    mustAttackPlayer(bear, 0, 2);
    CombatAttack attack;
    attack.attackerPlayerId = 0;
    attack.attackerCardId = other->getId();
    attack.defenderPlayerId = 1;
    const QStringList empty = reasonsFor(issues({}), bear->getId());
    const QStringList nonEmpty = reasonsFor(issues({attack}), bear->getId());
    ASSERT_FALSE(empty.isEmpty());
    EXPECT_EQ(empty, nonEmpty);
    EXPECT_TRUE(empty.first().contains("must attack a specific player this turn if able"));
}

TEST_F(AttackRequirements4306Test, DeclareAttackersStepWithNoAttackersReportsTheGoad)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    goad(bear, 0, 1);
    game->setActivePhase(4);
    game->setActivePhase(5);
    bool named = false;
    for (const CombatIssue &issue : game->getCombat().getIssues()) {
        named = named || (issue.cardId == bear->getId() && issue.reason.contains("is goaded and must attack if able"));
    }
    EXPECT_TRUE(named) << "the declare attackers step with no attackers must report the goad";
}

TEST_F(AttackRequirements4306Test, UnknownAbleToAttackSaysCheckByHand)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[0], "Test Gift"); // a keyword grant with a condition the server can't evaluate
    put(players[0], "Test Rage");
    game->setActivePhase(5);
    clearNotices();
    EXPECT_EQ(setPhase(players[0], 10), Response::RespContextError);
    EXPECT_TRUE(refusalText().contains("Test Bear must attack if able because of Test Rage"))
        << refusalText().toStdString();
    EXPECT_TRUE(refusalText().contains("check by hand")) << refusalText().toStdString();
}

TEST_F(AttackRequirements4306Test, ServerCardCarriesGoadedByAndMustAttackMarkers)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    goad(bear, 0, 1);
    clearNotices();
    GameEventStorage ges;
    syncCardEffects(game, server.library, &ges);
    ges.sendToGame(game);
    ASSERT_TRUE(uis[0]->cardMarkers.contains(bear->getId()));
    EXPECT_EQ(uis[0]->cardMarkers[bear->getId()].first, QStringList{QStringLiteral("B")});
    EXPECT_TRUE(uis[0]->cardMarkers[bear->getId()].second);
    ServerInfo_Card info;
    bear->getInfo(&info, false, false);
    ASSERT_EQ(info.goaded_by_size(), 1);
    EXPECT_EQ(info.goaded_by(0), "B");
    EXPECT_TRUE(info.must_attack());
    // A second sync with no change sends nothing.
    clearNotices();
    GameEventStorage again;
    syncCardEffects(game, server.library, &again);
    again.sendToGame(game);
    EXPECT_TRUE(uis[0]->cardMarkers.isEmpty());
}

TEST_F(AttackRequirements4306Test, MustAttackStaticAndBuffCarryTheMustAttackMarker)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    put(players[0], "Test Rage");
    mustAttackPlayer(other, 0, 2);
    syncCardEffects(game, server.library, nullptr);
    for (Server_Card *card : {bear, other}) {
        const auto markers = attackRequirementMarkers(game, server.library);
        ASSERT_TRUE(markers.contains(card));
        EXPECT_TRUE(markers[card].mustAttack);
        EXPECT_TRUE(markers[card].goadedBy.isEmpty());
        ServerInfo_Card info;
        card->getInfo(&info, false, false);
        EXPECT_TRUE(info.must_attack());
        EXPECT_EQ(info.goaded_by_size(), 0);
    }
}

TEST_F(AttackRequirements4306Test, SecondIdenticalCommandGoesThroughWithoutForce)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    goad(bear, 0, 1);
    game->setActivePhase(5);
    clearNotices();
    EXPECT_EQ(setPhase(players[0], 10), Response::RespContextError);
    EXPECT_EQ(game->getActivePhase(), 5);
    EXPECT_EQ(setPhase(players[0], 10), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 10);
}

TEST_F(AttackRequirements4306Test, SecondIdenticalNextTurnGoesThroughWithoutForce)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    goad(bear, 0, 1);
    game->setActivePhase(5);
    clearNotices();
    EXPECT_EQ(nextTurn(players[0]), Response::RespContextError);
    EXPECT_EQ(game->getActivePlayer(), 0);
    EXPECT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_NE(game->getActivePlayer(), 0);
}

TEST_F(AttackRequirements4306Test, GoadedByEveryOpponentMayAttackAnyGoader)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    goad(bear, 0, 1);
    goad(bear, 0, 2);
    CombatAttack attack;
    attack.attackerPlayerId = 0;
    attack.attackerCardId = bear->getId();
    attack.defenderPlayerId = 1;
    EXPECT_TRUE(reasonsFor(issues({attack}), bear->getId()).isEmpty())
        << "every opponent goaded it, so attacking one of them is allowed";
    // With only one goader, attacking that goader while the other opponent is available is reported.
    Server_Card *other = put(players[0], "Test Bear");
    goad(other, 0, 1);
    CombatAttack otherAttack;
    otherAttack.attackerPlayerId = 0;
    otherAttack.attackerCardId = other->getId();
    otherAttack.defenderPlayerId = 1;
    const QStringList reasons = reasonsFor(issues({otherAttack}), other->getId());
    ASSERT_FALSE(reasons.isEmpty());
    EXPECT_TRUE(reasons.first().contains("other than its goader"));
}

TEST_F(AttackRequirements4306Test, AttackLimitLeavesNoUnmetGoadForTheOtherCreature)
{
    startGame();
    Server_Card *first = put(players[0], "Test Bear");
    Server_Card *second = put(players[0], "Test Bear");
    put(players[0], "Test Arbiter"); // no more than one creature can attack
    goad(first, 0, 1);
    goad(second, 0, 1);
    CombatAttack attack;
    attack.attackerPlayerId = 0;
    attack.attackerCardId = first->getId();
    attack.defenderPlayerId = 1;
    EXPECT_TRUE(reasonsFor(issues({attack}), second->getId()).isEmpty())
        << "the attack limit already uses the one allowed attacker";
}

TEST_F(AttackRequirements4306Test, ConfirmedAttackIgnoresACreatureThatBecameAbleLater)
{
    startGame();
    put(players[0], "Test Rage");
    game->setActivePhase(5);
    ASSERT_EQ(confirmAttackers(), Response::RespOk);
    Server_Card *later = put(players[0], "Test Bear");
    clearNotices();
    EXPECT_TRUE(reasonsFor(attackRequirementIssues(game, server.library, {}), later->getId()).isEmpty());
    EXPECT_EQ(setPhase(players[0], 6), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 6);
}

TEST_F(AttackRequirements4306Test, ConfirmedAttackKeepsTheWarningForACreatureThatStayedHome)
{
    startGame();
    Server_Card *home = put(players[0], "Test Bear");
    Server_Card *attacker = put(players[0], "Test Bear");
    goad(home, 0, 1);
    game->setActivePhase(5);
    ASSERT_EQ(declareAttacker(attacker, 1), Response::RespOk);
    ASSERT_EQ(confirmAttackers(), Response::RespOk);
    EXPECT_EQ(game->getActivePhase(), 5) << "the unmet goad keeps the declare attackers step stopped";
    const QList<CombatIssue> remaining = attackRequirementIssues(game, server.library, game->getCombat().getAttacks());
    EXPECT_FALSE(reasonsFor(remaining, home->getId()).isEmpty());
}

TEST_F(AttackRequirements4306Test, ConfirmingWithNoAttackersDoesNotSilenceGoadWhenPassingTheTurn)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    goad(bear, 0, 1);
    game->setActivePhase(5);
    ASSERT_EQ(confirmAttackers(), Response::RespOk);
    clearNotices();
    EXPECT_EQ(nextTurn(players[0]), Response::RespContextError);
    EXPECT_EQ(game->getActivePlayer(), 0);
    EXPECT_TRUE(refusalText().contains("Test Bear is goaded and must attack if able")) << refusalText().toStdString();
}

TEST_F(AttackRequirements4306Test, GoadedCreatureAttackingItsGoaderKeepsTheWarningAfterConfirm)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    goad(bear, 0, 1);
    game->setActivePhase(5);
    ASSERT_EQ(declareAttacker(bear, 1), Response::RespOk);
    ASSERT_EQ(confirmAttackers(), Response::RespOk);
    EXPECT_TRUE(bear->getTapped()) << "confirming tapped the attacker";
    EXPECT_EQ(game->getActivePhase(), 5) << "the unmet goad holds the step even after the attacker tapped";
    const QStringList remaining =
        reasonsFor(attackRequirementIssues(game, server.library, game->getCombat().getAttacks()), bear->getId());
    ASSERT_FALSE(remaining.isEmpty());
    EXPECT_TRUE(remaining.first().contains("other than its goader")) << remaining.first().toStdString();
}

TEST_F(AttackRequirements4306Test, OptionalAttackerUnderAnAttackLimitDoesNotSilenceTheGoad)
{
    startGame();
    Server_Card *goaded = put(players[0], "Test Bear");
    Server_Card *other = put(players[0], "Test Bear");
    put(players[0], "Test Arbiter"); // no more than one creature can attack
    goad(goaded, 0, 1);
    CombatAttack attack;
    attack.attackerPlayerId = 0;
    attack.attackerCardId = other->getId();
    attack.defenderPlayerId = 1;
    const QStringList reasons = reasonsFor(attackRequirementIssues(game, server.library, {attack}), goaded->getId());
    ASSERT_FALSE(reasons.isEmpty()) << "the goaded creature should have been the one attacker";
    EXPECT_TRUE(reasons.first().contains("is goaded and must attack if able")) << reasons.first().toStdString();
}

TEST_F(AttackRequirements4306Test, SkippedCombatAsksForNoGoatedAttack)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    goad(bear, 0, 1);
    game->addPhaseSkip(0, 4, 8, Server_Game::PhaseSkipSpan::NextOne);
    game->setActivePhase(3);
    clearNotices();
    game->setActivePhase(3);
    ResponseContainer localRc(0);
    Command_SetActivePhase cmd;
    cmd.set_phase(9);
    GameEventStorage ges;
    EXPECT_EQ(players[0]->cmdSetActivePhase(cmd, localRc, ges), Response::RespOk);
    EXPECT_EQ(uis[0]->notices.count(Event_GameLogNotice::COMBAT_REFUSED), 0);
}

} // namespace
