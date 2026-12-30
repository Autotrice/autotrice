/** @file t8_1007b_branch_pause_after_counter_test.cpp
 *  @brief t8-1007b: a Branch after a counter whose arm asks nothing but cannot be guarded is planned after a pause,
 *         so the count includes the counter just put on (CR 608.2c). The plan loop refuses with branch:after-<api>
 *         when the pause is needed but cannot be taken. Strixhaven Stadium itself stays manual: its arm ends in a
 *         LosesGame. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    // The arm (a TapAll with a gate of its own) asks nobody, but canGuardArm refuses it, so branchPausable decides.
    {"pauser", "Name:Test Pauser\nManaCost:B\nTypes:Sorcery\n"
               "A:SP$ PutCounter | ValidTgts$ Creature.YouCtrl | CounterType$ CHARGE | CounterNum$ 1 | SubAbility$ "
               "DBBranch\nSVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | "
               "TrueSubAbility$ DBTap\nSVar:X:Count$Valid Creature.YouCtrl+counters_GE2_CHARGE\nSVar:Y:Count$Valid "
               "Creature.YouCtrl\nSVar:DBTap:DB$ TapAll | ValidCards$ Creature.YouCtrl | ConditionCheckSVar$ Y | "
               "ConditionSVarCompare$ GE1\n"},
    // The same with a missing SubAbility after the Branch: that turns pausing off, so the pause is needed but refused.
    {"pauserskip", "Name:Test Pauser Skip\nManaCost:B\nTypes:Sorcery\n"
                   "A:SP$ PutCounter | ValidTgts$ Creature.YouCtrl | CounterType$ CHARGE | CounterNum$ 1 | SubAbility$ "
                   "DBBranch\nSVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | "
                   "TrueSubAbility$ DBTap | SubAbility$ DBMissing\nSVar:X:Count$Valid "
                   "Creature.YouCtrl+counters_GE2_CHARGE\nSVar:Y:Count$Valid Creature.YouCtrl\nSVar:DBTap:DB$ TapAll | "
                   "ValidCards$ Creature.YouCtrl | ConditionCheckSVar$ Y | ConditionSVarCompare$ GE1\n"},
    // A two-link arm: the TapAll after the gated GainLife runs on the same verdict.
    // Two Branches on one count with different thresholds: the second must never borrow the first's verdict.
    {"pauserpair",
     "Name:Test Pauser Pair\nManaCost:B\nTypes:Sorcery\n"
     "A:SP$ PutCounter | ValidTgts$ Creature.YouCtrl | CounterType$ CHARGE | CounterNum$ 1 | SubAbility$ DBBranch\n"
     "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | TrueSubAbility$ DBGain | "
     "SubAbility$ DBBranch2\nSVar:DBBranch2:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE2 | "
     "TrueSubAbility$ DBGainMore\nSVar:X:Count$Valid Creature.YouCtrl+counters_GE2_CHARGE\n"
     "SVar:Y:Count$Valid Creature.YouCtrl\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 2 | "
     "ConditionCheckSVar$ Y | ConditionSVarCompare$ GE1\nSVar:DBGainMore:DB$ GainLife | Defined$ You | "
     "LifeAmount$ 5 | ConditionCheckSVar$ Y | ConditionSVarCompare$ GE1\n"},
    {"pausertwo",
     "Name:Test Pauser Two\nManaCost:B\nTypes:Sorcery\n"
     "A:SP$ PutCounter | ValidTgts$ Creature.YouCtrl | CounterType$ CHARGE | CounterNum$ 1 | SubAbility$ DBBranch\n"
     "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE1 | TrueSubAbility$ DBGain\n"
     "SVar:X:Count$Valid Creature.YouCtrl+counters_GE2_CHARGE\nSVar:Y:Count$Valid Creature.YouCtrl\n"
     "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 2 | ConditionCheckSVar$ Y | ConditionSVarCompare$ GE1 | "
     "SubAbility$ DBTap\nSVar:DBTap:DB$ TapAll | ValidCards$ Creature.YouCtrl\n"},
};

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 3; ++i) {
        deck.addCard("Test Pauser", "main");
    }
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Pauser Skip", "main");
    }
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Pauser Two", "main");
    }
    deck.addCard("Test Pauser Pair", "main");
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8BranchPauseTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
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
        keepAllOpeningHands(game);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode activate(Server_Player *player, Server_Card *source, GameEventStorage &ges)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_zone(source->getZone() ? source->getZone()->getName().toStdString() : "table");
        cmd.set_ability_index(0);
        cmd.set_pay_cost(true);
        ResponseContainer rc(0);
        return player->cmdActivateAbility(cmd, rc, ges);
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

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// Answers the open question with the option for card @p cardId.
    Response::ResponseCode answerPending(Server_Player *player, int cardId, GameEventStorage &ges)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "no question is open";
            return Response::RespContextError;
        }
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending->promptId);
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].cardId == cardId) {
                cmd.add_option(i);
                ResponseContainer rc(0);
                return player->cmdPromptResponse(cmd, rc, ges);
            }
        }
        ADD_FAILURE() << "card " << cardId << " is not an option";
        return Response::RespContextError;
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }

    /// The gap records written so far, as `code: detail`, for a failing expectation.
    QStringList gaps() const
    {
        QStringList out;
        for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
            out << gap.code + QStringLiteral(": ") + gap.detail;
        }
        return out;
    }

    /// The reason of a RESOLVE_REFUSED notice in @p ges, empty when the resolve was not refused.
    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
            }
        }
        return {};
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

QStringList reasonsOfScript(const QString &text)
{
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(text).faces[0]);
    QStringList all;
    for (const rules::AbilitySupport &ability : support.abilities) {
        all.append(ability.reasons);
    }
    return all;
}

QString scriptOf(const char *key)
{
    for (const auto &[path, text] : kScripts) {
        if (qstrcmp(path, key) == 0) {
            return QString::fromUtf8(text);
        }
    }
    return {};
}

// Strixhaven Stadium as Forge scripts it: the arm ends in a LosesGame, so it stays manual.
const QString kStadiumText = QStringLiteral(
    "Name:Strixhaven Stadium\nManaCost:3\nTypes:Artifact\n"
    "T:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Opponent | CombatDamage$ True | "
    "Execute$ TrigPutCounter | TriggerZones$ Battlefield\n"
    "SVar:TrigPutCounter:DB$ PutCounter | Defined$ Self | CounterType$ POINT | CounterNum$ 1 | SubAbility$ DBBranch\n"
    "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ X | BranchConditionSVarCompare$ GE10 | "
    "TrueSubAbility$ DBRemoveAll\n"
    "SVar:DBRemoveAll:DB$ RemoveCounter | Defined$ Self | CounterType$ POINT | CounterNum$ All | "
    "SubAbility$ DBLosesGame\nSVar:DBLosesGame:DB$ LosesGame | Defined$ TriggeredTarget\n"
    "SVar:X:Count$CardCounters.POINT\n");

int charge(Server_Card *card)
{
    return card->getCounter(card->counterIdForType(QStringLiteral("CHARGE")));
}

TEST(T8BranchPauseParser, AcceptsAnArmThatAsksNothing)
{
    EXPECT_FALSE(reasonsOfScript(scriptOf("pauser")).contains(QStringLiteral("branch:after-putcounter")))
        << reasonsOfScript(scriptOf("pauser")).join(' ').toStdString();
}

TEST(T8BranchPauseParser, StillRefusesALosesGameArm)
{
    QString loses = scriptOf("pauser");
    loses.replace(QStringLiteral("DB$ TapAll | ValidCards$ Creature.YouCtrl"),
                  QStringLiteral("DB$ LosesGame | Defined$ Player.Opponent"));
    EXPECT_TRUE(reasonsOfScript(loses).contains(QStringLiteral("branch:after-putcounter")))
        << reasonsOfScript(loses).join(' ').toStdString();
}

TEST(T8BranchPauseParser, StrixhavenStadiumStaysManual)
{
    QStringList all;
    for (const rules::CardFace &face : rules::CardScript::parse(kStadiumText).faces) {
        for (const rules::AbilitySupport &ability : rules::checkSupport(face).abilities) {
            all.append(ability.reasons);
        }
    }
    EXPECT_TRUE(all.contains(QStringLiteral("branch:after-putcounter"))) << all.join(' ').toStdString();
}

// The second CHARGE counter reaches the count, so the arm runs: the count is read after the PutCounter (CR 608.2c).
TEST_F(T8BranchPauseTest, TheCounterThatReachesTheCountRunsTheArm)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(bear->setCounterByType(QStringLiteral("CHARGE"), 1));
    CAST(spell, "Test Pauser", players[0]);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(refusalOf(ges), QString()) << gaps().join('\n').toStdString();
    EXPECT_EQ(charge(bear), 2);
    EXPECT_TRUE(bear->getTapped()) << "the count includes the counter just put on";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(T8BranchPauseTest, ACounterBelowTheCountSkipsTheArm)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    CAST(spell, "Test Pauser", players[0]);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(refusalOf(ges), QString()) << gaps().join('\n').toStdString();
    EXPECT_EQ(charge(bear), 1);
    EXPECT_FALSE(bear->getTapped());
}

TEST_F(T8BranchPauseTest, UndoAfterThePauseTakesBackTheCounterAndTheArm)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(bear->setCounterByType(QStringLiteral("CHARGE"), 1));
    CAST(spell, "Test Pauser", players[0]);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_TRUE(bear->getTapped());
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(charge(bear), 1);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(spell->getZone()->getName(), ZoneNames::STACK);
}

// Every link of the arm follows the one verdict, read once after the pause.
TEST_F(T8BranchPauseTest, EveryLinkOfTheArmRunsOnTheVerdict)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(bear->setCounterByType(QStringLiteral("CHARGE"), 1));
    CAST(spell, "Test Pauser Two", players[0]);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(refusalOf(ges), QString()) << gaps().join('\n').toStdString();
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), 42);
}

TEST_F(T8BranchPauseTest, ASkippedArmSkipsEveryLink)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    CAST(spell, "Test Pauser Two", players[0]);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

// The pause is needed but the plan can't pause: the arms are never planned with the count from before the
// PutCounter. The plan loop refuses with branch:after-putcounter and records it.
TEST_F(T8BranchPauseTest, RefusedWhenThePlanCannotPause)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(bear->setCounterByType(QStringLiteral("CHARGE"), 1));
    CAST(spell, "Test Pauser Skip", players[0]);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_NE(refusalOf(ges).indexOf(QStringLiteral("branch:after-putcounter")), -1)
        << refusalOf(ges).toStdString() << " / " << gaps().join('\n').toStdString();
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(charge(bear), 1);
    // The plan loop's own refusal (not expandLink's): it records the arm link it stopped at.
    bool planLoopGap = false;
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        planLoopGap =
            planLoopGap || (gap.code == QStringLiteral("refused:resolve") && gap.api == QStringLiteral("TapAll") &&
                            gap.detail == QStringLiteral("branch:after-putcounter"));
    }
    EXPECT_TRUE(planLoopGap) << gaps().join('\n').toStdString();
}

// One bear going from one CHARGE counter to two: X is 1, so the GE1 Branch holds and the GE2 one does not. The second
// Branch stays manual today (an arm of another Branch is ahead of it); either way it never runs on the first's verdict.
TEST_F(T8BranchPauseTest, ASecondBranchOnTheSameCountNeverBorrowsTheFirstVerdict)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    ASSERT_TRUE(bear->setCounterByType(QStringLiteral("CHARGE"), 1));
    CAST(spell, "Test Pauser Pair", players[0]);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_NE(players[0]->getLifeTotal(), 40 + 2 + 5) << gaps().join('\n').toStdString();
    EXPECT_NE(players[0]->getLifeTotal(), 40 + 5);
}
} // namespace
