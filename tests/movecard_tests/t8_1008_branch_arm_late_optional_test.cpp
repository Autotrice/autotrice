/** @file t8_1008_branch_arm_late_optional_test.cpp
 *  @brief t8-1008: an Optional$ on a paused Branch arm (Primal Amulet) is asked in the resumed segment, after the
 *         count holds (CR 608.2d). No skips the link and remembers nothing; yes runs it.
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
    // Primal Amulet's charge ability as an activated ability (Forge triggers it on a cast spell).
    {"amulet",
     "Name:Test Amulet\nManaCost:4\nTypes:Artifact\nA:AB$ PutCounter | Cost$ 0 | Defined$ Self | CounterType$ CHARGE | "
     "CounterNum$ 1 | SubAbility$ DBBranch\nSVar:DBBranch:DB$ Branch | BranchConditionSVar$ FullyCharged | "
     "TrueSubAbility$ DBRemoveCtrs\nSVar:DBRemoveCtrs:DB$ RemoveCounter | Defined$ Self | CounterType$ CHARGE | "
     "CounterNum$ All | Optional$ True | RememberAmount$ True | SubAbility$ DBTransform\nSVar:DBTransform:DB$ SetState "
     "| Defined$ Self | Mode$ Transform | ConditionCheckSVar$ Discharged | SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ "
     "Cleanup | ClearRemembered$ True\nSVar:FullyCharged:Count$Valid "
     "Card.Self+counters_GE4_CHARGE\nSVar:Discharged:Count$RememberedSize\nAlternateMode:"
     "DoubleFaced\n\nALTERNATE\n\nName:Test Wellspring\nTypes:Land\n"},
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
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Amulet", "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8LateOptionalTest : public ::testing::Test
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

// Primal Amulet as Forge scripts it.
const QString kPrimalAmuletText = QStringLiteral(
    "Name:Primal Amulet\nManaCost:4\nTypes:Artifact\n"
    "T:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
    "Execute$ TrigCharge\n"
    "SVar:TrigCharge:DB$ PutCounter | Defined$ Self | CounterType$ CHARGE | CounterNum$ 1 | SubAbility$ DBBranch\n"
    "SVar:DBBranch:DB$ Branch | BranchConditionSVar$ FullyCharged | TrueSubAbility$ DBRemoveCtrs\n"
    "SVar:DBRemoveCtrs:DB$ RemoveCounter | Defined$ Self | CounterType$ CHARGE | CounterNum$ All | Optional$ True | "
    "RememberAmount$ True | SubAbility$ DBTransform\n"
    "SVar:DBTransform:DB$ SetState | Defined$ Self | Mode$ Transform | ConditionCheckSVar$ Discharged | "
    "SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:FullyCharged:Count$Valid Card.Self+counters_GE4_CHARGE\nSVar:Discharged:Count$RememberedSize\n"
    "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Primal Wellspring\nManaCost:no cost\nTypes:Land\n");

QStringList reasonsOf(const QString &text)
{
    QStringList all;
    const rules::CardScript script = rules::CardScript::parse(text);
    if (!script.faces.isEmpty()) {
        for (const rules::AbilitySupport &ability : rules::checkSupport(script.faces[0]).abilities) {
            all.append(ability.reasons);
        }
    }
    return all;
}

int charge(Server_Card *card)
{
    return card->getCounter(card->counterIdForType(QStringLiteral("CHARGE")));
}

TEST(T8LateOptionalParser, PrimalAmuletIsNotRefusedForItsBranch)
{
    const QStringList reasons = reasonsOf(kPrimalAmuletText);
    EXPECT_FALSE(reasons.contains(QStringLiteral("branch:after-putcounter"))) << reasons.join(' ').toStdString();
    EXPECT_FALSE(reasons.contains(QStringLiteral("param:Branch.nested-condition"))) << reasons.join(' ').toStdString();
}

// A guarded-form arm with an Optional stays refused: only the paused form asks it late.
TEST(T8LateOptionalParser, AnOptionalArmThatTargetsStaysRefused)
{
    QString text = kPrimalAmuletText;
    text.replace(QStringLiteral("DB$ RemoveCounter | Defined$ Self"),
                 QStringLiteral("DB$ RemoveCounter | ValidTgts$ Artifact"));
    EXPECT_TRUE(reasonsOf(text).contains(QStringLiteral("branch:after-putcounter")))
        << reasonsOf(text).join(' ').toStdString();
}

class T8LateOptionalRun : public T8LateOptionalTest
{
protected:
    Server_Card *amulet = nullptr;

    /// Puts the amulet with @p counters CHARGE counters on it, activates it and resolves the ability.
    void charge(int counters, GameEventStorage &ges)
    {
        startGame();
        game->setActivePlayer(players[0]->getPlayerId());
        game->setActivePhase(3);
        amulet = put(players[0], "Test Amulet");
        ASSERT_NE(amulet, nullptr);
        if (counters > 0) {
            ASSERT_TRUE(amulet->setCounterByType(QStringLiteral("CHARGE"), counters));
        }
        GameEventStorage act;
        ASSERT_EQ(activate(players[0], amulet, act), Response::RespOk) << gaps().join('\n').toStdString();
        Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
        ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
        EXPECT_EQ(refusalOf(ges), QString()) << gaps().join('\n').toStdString();
    }

    Response::ResponseCode say(bool yes, GameEventStorage &ges)
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            ADD_FAILURE() << "no question is open";
            return Response::RespContextError;
        }
        Command_PromptResponse cmd;
        cmd.set_prompt_id(pending->promptId);
        cmd.add_option(yes ? 0 : 1);
        ResponseContainer rc(0);
        return players[0]->cmdPromptResponse(cmd, rc, ges);
    }
};

// The fourth counter makes the count hold, then the "you may" is asked (CR 608.2d); yes removes all four and
// transforms the amulet.
TEST_F(T8LateOptionalRun, YesRemovesTheCountersAndTransforms)
{
    GameEventStorage ges;
    charge(3, ges);
    EXPECT_EQ(::charge(amulet), 4) << "the counter lands before the question";
    ASSERT_NE(game->getPendingResolve(), nullptr)
        << "the you-may is asked once the count holds; charge " << ::charge(amulet) << " face "
        << amulet->getActiveFace().toStdString() << "\n"
        << gaps().join('\n').toStdString();
    GameEventStorage answer;
    ASSERT_EQ(say(true, answer), Response::RespOk) << refusalOf(answer).toStdString();
    EXPECT_EQ(refusalOf(answer), QString()) << gaps().join('\n').toStdString();
    EXPECT_EQ(::charge(amulet), 0);
    EXPECT_EQ(amulet->getActiveFace(), QStringLiteral("Test Wellspring"));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

// No skips the removal; nothing is remembered, so the transform's gate fails too.
TEST_F(T8LateOptionalRun, NoKeepsTheCountersAndTheFront)
{
    GameEventStorage ges;
    charge(3, ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answer;
    ASSERT_EQ(say(false, answer), Response::RespOk) << refusalOf(answer).toStdString();
    EXPECT_EQ(::charge(amulet), 4);
    EXPECT_EQ(amulet->getActiveFace(), QString());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

// The third counter leaves the count short: no question, no removal.
TEST_F(T8LateOptionalRun, BelowTheCountNothingIsAsked)
{
    GameEventStorage ges;
    charge(2, ges);
    EXPECT_EQ(::charge(amulet), 3);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(amulet->getActiveFace(), QString());
}

TEST_F(T8LateOptionalRun, UndoAfterYesRestoresTheAmulet)
{
    GameEventStorage ges;
    charge(3, ges);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage answer;
    ASSERT_EQ(say(true, answer), Response::RespOk);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(::charge(amulet), 3);
    EXPECT_EQ(amulet->getActiveFace(), QString());
}
} // namespace
