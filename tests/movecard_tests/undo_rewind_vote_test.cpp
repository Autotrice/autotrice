/** @file undo_rewind_vote_test.cpp
 *  @brief UNDO-S4: an undo or rewind-to-point whose range holds other players' entries asks those players first. An
 *  own-only range runs at once; otherwise one request is pending until everyone asked approves (the rewind runs),
 *  one denies, the requester withdraws, a state-changing command arrives, the time runs out, or the asked player
 *  leaves. Made-up cards.
 */

#include "game/game_config.h"
#include "game/game_state_snapshot.h"
#include "game/rewind_vote.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/undo_entries.h"
#include "game_state_dump.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QElapsedTimer>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_rewind_vote.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_leave.pb.h>
#include <libcockatrice/protocol/pb/event_rewind_vote.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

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
    int approvalAsks = 0; ///< Event_RewindApprovalAsked events this client was sent
    void sendProtocolItem(const GameEventContainer &cont) override
    {
        for (int i = 0; i < cont.event_list_size(); ++i) {
            if (cont.event_list(i).HasExtension(Event_RewindApprovalAsked::ext)) {
                ++approvalAsks;
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"gain1", "Name:Test Gain1\nManaCost:1 G\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"rush", "Name:Test Rush\nManaCost:R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature.YouCtrl | NumAtt$ +2\n"},
    {"tapper", "Name:Test Tapper\nManaCost:2\nTypes:Artifact\nA:AB$ GainLife | Cost$ T | LifeAmount$ 1\n"},
    {"meadow", "Name:Test Meadow\nTypes:Land\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"elf", "Name:Test Elf\nManaCost:1 G\nTypes:Creature Elf\nPT:1/1\n"
            "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
            "Execute$ TrigLife | TriggerDescription$ When CARDNAME enters, gain 1 life.\n"
            "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Gain1", "Test Bear", "Test Elf", "Test Rush", "Test Tapper"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 60; ++i) {
        deck.addCard("Test Meadow", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class UndoRewindVoteTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    QuietUserInterface *judgeUi = nullptr;
    bool thirdIsJudge = false; ///< seat 2 joins as a judge (a player with a judge's powers)

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 3; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered |
                                    (thirdIsJudge && i == 2 ? ServerInfo_User::IsJudge : 0));
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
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
        for (int i = 0; i < 3; ++i) {
            GameRoleInfo role;
            role.isJudge = thirdIsJudge && i == 2;
            game->addPlayer(uis[i], rc, role, false);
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
        game->turn().setActivePhase(3); // the first main phase, where lands are played
    }

    void TearDown() override
    {
        delete game;
        delete judgeUi;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    /// Moves the first library card called @p name to @p zone (outside any command, so no entry).
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                const QList<Server_Card *> already = to->getCards();
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                for (Server_Card *card : to->getCards()) { // a zone may put the card at either end
                    if (!already.contains(card)) {
                        // No command ends here, so tell what every command tells (the mana summaries, web#854).
                        player->getGame()->recomputeStatics(ges);
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode run(Server_Player *player, const GameCommand &command)
    {
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static GameCommand moveCommand(Server_Player *player, const char *from, const char *to, Server_Card *card)
    {
        GameCommand command;
        auto *move = command.MutableExtension(Command_MoveCard::ext);
        move->set_start_player_id(player->getPlayerId());
        move->set_start_zone(from);
        move->set_target_player_id(player->getPlayerId());
        move->set_target_zone(to);
        move->set_x(0);
        move->set_y(0);
        move->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        return command;
    }

    static GameCommand tokenCommand(const char *name)
    {
        GameCommand command;
        auto *token = command.MutableExtension(Command_CreateToken::ext);
        token->set_zone(ZoneNames::TABLE);
        token->set_card_name(name);
        token->set_pt("1/1");
        token->set_destroy_on_zone_change(true);
        token->set_x(2);
        token->set_y(1);
        return command;
    }

    static GameCommand resolveCommand(Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return command;
    }

    Response::ResponseCode undo(Server_Player *player, std::optional<int> toId = std::nullopt)
    {
        GameCommand command;
        auto *undoCmd = command.MutableExtension(Command_UndoResolve::ext);
        if (toId) {
            undoCmd->set_to_record_id(*toId);
        }
        return run(player, command);
    }

    struct Scene
    {
        Server_Player *a = nullptr;
        Server_Player *b = nullptr;
        Server_Player *c = nullptr;
        int landEntry = -1;
        QStringList before;
        int entriesBefore = 0;
    };

    /// The active player A plays a land (entry landEntry), then B creates a token (and C too when @p withC).
    Scene setup(bool withC = false)
    {
        Scene s;
        s.a = active();
        s.b = players[(s.a->getPlayerId() + 1) % 3];
        s.c = players[(s.a->getPlayerId() + 2) % 3];
        Server_Card *land = put(s.a, "Test Meadow", ZoneNames::HAND);
        undoentries::clearKeyframes(game); // the set-up above ran outside any command: keyframe it afresh
        undoentries::captureKeyframe(game);
        s.before = dump();
        s.entriesBefore = entries();
        EXPECT_EQ(run(s.a, moveCommand(s.a, ZoneNames::HAND, ZoneNames::TABLE, land)), Response::RespOk);
        s.landEntry = newest().id;
        EXPECT_EQ(run(s.b, tokenCommand("Goblin")), Response::RespOk);
        if (withC) {
            EXPECT_EQ(run(s.c, tokenCommand("Imp")), Response::RespOk);
        }
        return s;
    }

    Response::ResponseCode vote(Server_Player *player, Command_RewindVote::Vote value)
    {
        GameCommand command;
        command.MutableExtension(Command_RewindVote::ext)->set_vote(value);
        return run(player, command);
    }

    QStringList dump() const
    {
        return gamedump::dumpState(game);
    }

    void expectSame(const QStringList &want)
    {
        EXPECT_TRUE(dump() == want) << gamedump::firstDifference(want, dump()).toStdString();
    }

    int entries() const
    {
        return game->resolveRecordCount();
    }

    const ResolveRecord &newest() const
    {
        return game->lastUndoEntry();
    }

    static int handIndex(Server_Player *player, const Server_Card *card)
    {
        return int(player->getZones().value(ZoneNames::HAND)->getCards().indexOf(const_cast<Server_Card *>(card)));
    }

    /// The player whose turn it is (the one whose commands the manual-play checks allow).
    Server_Player *active() const
    {
        return players[game->turn().getActivePlayer()];
    }
};

TEST_F(UndoRewindVoteTest, AnOwnOnlyRangeRunsAtOnce)
{
    Server_Player *a = active();
    put(a, "Test Meadow", ZoneNames::HAND);
    const QStringList before = dump();
    ASSERT_EQ(run(a, moveCommand(a, ZoneNames::HAND, ZoneNames::TABLE,
                                 a->getZones().value(ZoneNames::HAND)->getCards().first())),
              Response::RespOk);
    const int target = newest().id;
    ASSERT_EQ(undo(a, target), Response::RespOk);
    EXPECT_FALSE(rewindvote::isPending(game));
    expectSame(before);
}

TEST_F(UndoRewindVoteTest, AMixedRangeOpensARequestAndChangesNothing)
{
    const auto s = setup();
    const QStringList now = dump();
    const int entriesNow = entries();

    EXPECT_EQ(undo(s.a, s.landEntry), Response::RespOk);
    ASSERT_TRUE(rewindvote::isPending(game));
    const auto &request = *game->undoState().rewind;
    EXPECT_EQ(request.requesterId, s.a->getPlayerId());
    EXPECT_EQ(request.targetRecordId, s.landEntry);
    ASSERT_EQ(request.actionCounts.size(), 1);
    EXPECT_EQ(request.actionCounts.value(s.b->getPlayerId()), 1);
    EXPECT_EQ(entries(), entriesNow);
    expectSame(now);
}

TEST_F(UndoRewindVoteTest, APlainUndoOfAnotherPlayersLatestEntryAlsoAsks)
{
    const auto s = setup();
    const QStringList now = dump();
    EXPECT_EQ(undo(s.a), Response::RespOk);
    ASSERT_TRUE(rewindvote::isPending(game));
    EXPECT_EQ(game->undoState().rewind->targetRecordId, game->lastUndoEntry().id); // pinned to a concrete entry
    expectSame(now);
}

TEST_F(UndoRewindVoteTest, EveryoneApprovingRunsTheRewind)
{
    const auto s = setup();
    ASSERT_EQ(undo(s.a, s.landEntry), Response::RespOk);
    ASSERT_EQ(vote(s.b, Command_RewindVote::APPROVE), Response::RespOk);
    EXPECT_FALSE(rewindvote::isPending(game));
    expectSame(s.before);
    EXPECT_EQ(entries(), s.entriesBefore);
}

// #4732: a {T} cost paid by activating is in the activator's own entry: they are asked, and the approved rewind untaps.
TEST_F(UndoRewindVoteTest, AnotherPlayersTapAbilityIsAskedAboutAndUntapped)
{
    Server_Player *a = active();
    Server_Player *b = players[(a->getPlayerId() + 1) % 3];
    Server_Card *land = put(a, "Test Meadow", ZoneNames::HAND);
    Server_Card *tapper = put(b, "Test Tapper", ZoneNames::TABLE);
    ASSERT_TRUE(land && tapper);
    undoentries::clearKeyframes(game); // the set-up ran outside any command: keyframe it afresh
    undoentries::captureKeyframe(game);
    const QStringList before = dump();
    ASSERT_EQ(run(a, moveCommand(a, ZoneNames::HAND, ZoneNames::TABLE, land)), Response::RespOk);
    const int landEntry = newest().id;
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
    cmd->set_card_id(tapper->getId());
    cmd->set_ability_index(0);
    ASSERT_EQ(run(b, command), Response::RespOk);
    ASSERT_TRUE(tapper->getTapped());

    ASSERT_EQ(undo(a, landEntry), Response::RespOk);
    ASSERT_TRUE(rewindvote::isPending(game));
    EXPECT_EQ(game->undoState().rewind->actionCounts.value(b->getPlayerId()), 1);
    EXPECT_TRUE(tapper->getTapped());
    ASSERT_EQ(vote(b, Command_RewindVote::APPROVE), Response::RespOk);
    EXPECT_FALSE(rewindvote::isPending(game));
    EXPECT_FALSE(tapper->getTapped());
    expectSame(before);
}

TEST_F(UndoRewindVoteTest, ADenialCancelsAndChangesNothing)
{
    const auto s = setup();
    const QStringList now = dump();
    ASSERT_EQ(undo(s.a, s.landEntry), Response::RespOk);
    ASSERT_EQ(vote(s.b, Command_RewindVote::DENY), Response::RespOk);
    EXPECT_FALSE(rewindvote::isPending(game));
    expectSame(now);
}

TEST_F(UndoRewindVoteTest, OnlyAskedPlayersMayAnswerAndTheRequesterMayWithdraw)
{
    const auto s = setup();
    const QStringList now = dump();
    ASSERT_EQ(undo(s.a, s.landEntry), Response::RespOk);
    EXPECT_EQ(vote(s.c, Command_RewindVote::APPROVE), Response::RespFunctionNotAllowed);
    EXPECT_EQ(vote(s.b, Command_RewindVote::WITHDRAW), Response::RespFunctionNotAllowed);
    EXPECT_TRUE(rewindvote::isPending(game));
    EXPECT_EQ(vote(s.a, Command_RewindVote::WITHDRAW), Response::RespOk);
    EXPECT_FALSE(rewindvote::isPending(game));
    EXPECT_EQ(vote(s.b, Command_RewindVote::APPROVE), Response::RespContextError);
    expectSame(now);
}

// #4683: an answer to an earlier request does not count for this one, and a player who conceded has no say.
TEST_F(UndoRewindVoteTest, AStaleOrConcededAnswerIsRefused)
{
    const auto s = setup();
    ASSERT_EQ(undo(s.a, s.landEntry), Response::RespOk);
    const int requestId = game->undoState().rewind->id;
    GameCommand stale;
    auto *answer = stale.MutableExtension(Command_RewindVote::ext);
    answer->set_vote(Command_RewindVote::APPROVE);
    answer->set_request_id(requestId + 1);
    EXPECT_EQ(run(s.b, stale), Response::RespContextError);
    ASSERT_TRUE(rewindvote::isPending(game));
    s.b->setConceded(true);
    EXPECT_EQ(vote(s.b, Command_RewindVote::APPROVE), Response::RespContextError);
    EXPECT_TRUE(rewindvote::isPending(game));
}

TEST_F(UndoRewindVoteTest, AStateChangingCommandCancelsTheRequest)
{
    const auto s = setup();
    ASSERT_EQ(undo(s.a, s.landEntry), Response::RespOk);
    ASSERT_TRUE(rewindvote::isPending(game));
    ASSERT_EQ(run(s.c, tokenCommand("Goblin")), Response::RespOk);
    EXPECT_FALSE(rewindvote::isPending(game));
    EXPECT_EQ(vote(s.b, Command_RewindVote::APPROVE), Response::RespContextError);
}

TEST_F(UndoRewindVoteTest, TheTimeoutCancelsTheRequest)
{
    const auto s = setup();
    const QStringList now = dump();
    ASSERT_EQ(undo(s.a, s.landEntry), Response::RespOk);
    GameEventStorage ges;
    for (int second = 1; second < rewindvote::TIMEOUT_SECONDS; ++second) {
        rewindvote::tick(game, ges);
        ASSERT_TRUE(rewindvote::isPending(game)) << second;
    }
    rewindvote::tick(game, ges);
    EXPECT_FALSE(rewindvote::isPending(game));
    expectSame(now);
}

TEST_F(UndoRewindVoteTest, AnAskedPlayerLeavingCancelsTheRequestAndRewindsNothing)
{
    const auto s = setup(true);
    const Server_CardZone *table = s.a->getZones().value(ZoneNames::TABLE);
    const QList<Server_Card *> onTable = table->getCards();
    ASSERT_EQ(undo(s.a, s.landEntry), Response::RespOk);
    ASSERT_EQ(game->undoState().rewind->actionCounts.size(), 2);
    ASSERT_EQ(vote(s.b, Command_RewindVote::APPROVE), Response::RespOk);
    ASSERT_TRUE(rewindvote::isPending(game));
    game->removeParticipant(s.c, Event_Leave::USER_LEFT);
    EXPECT_FALSE(rewindvote::isPending(game)); // leaving is not an approval: the remaining approvals do not run it
    EXPECT_EQ(table->getCards(), onTable) << "nothing was taken back";
    EXPECT_EQ(entries(), 0) << "a player who leaves ends what can be undone";
}

TEST_F(UndoRewindVoteTest, TheLastAskedPlayerLeavingCancelsInsteadOfRunning)
{
    const auto s = setup();
    const Server_CardZone *table = s.a->getZones().value(ZoneNames::TABLE);
    const QList<Server_Card *> onTable = table->getCards();
    ASSERT_EQ(undo(s.a, s.landEntry), Response::RespOk);
    game->removeParticipant(s.b, Event_Leave::USER_LEFT);
    EXPECT_FALSE(rewindvote::isPending(game));
    EXPECT_EQ(table->getCards(), onTable) << "nothing was taken back";
    EXPECT_EQ(entries(), 0) << "a player who leaves ends what can be undone";
}

TEST_F(UndoRewindVoteTest, ANewEntryAfterTheRequestOpenedCancelsTheApprovedRewind)
{
    const auto s = setup();
    ASSERT_EQ(undo(s.a, s.landEntry), Response::RespOk);
    game->pushSnapshotEntry(s.b->getPlayerId(), QStringLiteral("late"),
                            std::make_shared<const gamestate::GameStateDelta>());
    ASSERT_EQ(vote(s.b, Command_RewindVote::APPROVE), Response::RespOk);
    EXPECT_FALSE(rewindvote::isPending(game));
    EXPECT_EQ(game->lastUndoEntry().spellName, QStringLiteral("late")); // nothing was taken back
}

TEST_F(UndoRewindVoteTest, TheRequesterLeavingWithdrawsTheRequest)
{
    const auto s = setup();
    const QStringList now = dump();
    ASSERT_EQ(undo(s.a, s.landEntry), Response::RespOk);
    game->removeParticipant(s.a, Event_Leave::USER_LEFT);
    EXPECT_FALSE(rewindvote::isPending(game));
}

TEST_F(UndoRewindVoteTest, ASecondRequestWhileOneIsPendingIsRefused)
{
    const auto s = setup();
    ASSERT_EQ(undo(s.a, s.landEntry), Response::RespOk);
    EXPECT_EQ(undo(s.a, s.landEntry), Response::RespTooManyRequests);
    EXPECT_EQ(undo(s.a), Response::RespTooManyRequests);
    EXPECT_EQ(game->undoState().rewind->id, 1);
    EXPECT_TRUE(rewindvote::isPending(game));
}

TEST_F(UndoRewindVoteTest, ARangeOfSystemAndOwnEntriesNeedsNoVote)
{
    Server_Player *a = active();
    Server_Card *land = put(a, "Test Meadow", ZoneNames::HAND);
    ASSERT_EQ(run(a, moveCommand(a, ZoneNames::HAND, ZoneNames::TABLE, land)), Response::RespOk);
    const int landEntry = newest().id;
    ResolveRecord step; // a step the server passed on its own: no player actor
    step.casterPlayerId = -1;
    step.spellName = QStringLiteral("Step: upkeep");
    game->pushResolveRecord(step);
    EXPECT_TRUE(rewindvote::otherOwners(game, a->getPlayerId(), game->findResolveRecord(landEntry)).isEmpty());
    EXPECT_NE(undo(a, landEntry), Response::RespFunctionNotAllowed);
    EXPECT_FALSE(rewindvote::isPending(game));
}

// #2863: B's bear carries two -1/-1 counters set outside any command, so the next command's sweep kills it.
TEST_F(UndoRewindVoteTest, AStateBasedActionAfterMyCommandIsMineToUndoAtOnce)
{
    Server_Player *a = active();
    Server_Player *b = players[(a->getPlayerId() + 1) % 3];
    Server_Card *land = put(a, "Test Meadow", ZoneNames::HAND);
    Server_Card *bear = put(b, "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(bear->setCounterByType("-1/-1", 2));
    GameEventStorage ges;
    game->recomputeStatics(ges);
    undoentries::clearKeyframes(game);
    undoentries::captureKeyframe(game);
    const int firstNew = game->nextUndoEntryId();
    ASSERT_EQ(run(a, moveCommand(a, ZoneNames::HAND, ZoneNames::TABLE, land)), Response::RespOk);
    ASSERT_EQ(newest().spellName, QStringLiteral("State-based actions")); // A's command made B's bear die
    EXPECT_EQ(newest().casterPlayerId, a->getPlayerId());
    ASSERT_EQ(undo(a, firstNew), Response::RespOk);
    EXPECT_FALSE(rewindvote::isPending(game));
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE)); // B's bear is back, no vote needed
    EXPECT_EQ(b->getZones().value(ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(UndoRewindVoteTest, AStateBasedActionAfterAnotherPlayersCommandStillAsksThem)
{
    Server_Player *a = active();
    Server_Player *b = players[(a->getPlayerId() + 1) % 3];
    Server_Card *land = put(a, "Test Meadow", ZoneNames::HAND);
    undoentries::clearKeyframes(game);
    undoentries::captureKeyframe(game);
    const int firstNew = game->nextUndoEntryId();
    ASSERT_EQ(run(a, moveCommand(a, ZoneNames::HAND, ZoneNames::TABLE, land)), Response::RespOk);
    Server_Card *bear = put(a, "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(bear->setCounterByType("-1/-1", 2));
    GameEventStorage ges;
    game->recomputeStatics(ges);
    ASSERT_EQ(run(b, tokenCommand("Goblin")), Response::RespOk); // B's command: the sweep kills A's bear
    EXPECT_EQ(newest().casterPlayerId, b->getPlayerId());
    ASSERT_EQ(undo(a, firstNew), Response::RespOk);
    EXPECT_TRUE(rewindvote::isPending(game));
}

class UndoRewindVoteJudgeTest : public UndoRewindVoteTest
{
public:
    UndoRewindVoteJudgeTest()
    {
        thirdIsJudge = true;
    }
};

} // namespace

TEST_F(UndoRewindVoteJudgeTest, AJudgeRewindOverAnotherPlayersActionRunsAtOnceWithoutAsking)
{
    const auto s = setup(true); // the third seat is the judge: it created a token too
    ASSERT_TRUE(players[2]->isJudge());
    ASSERT_EQ(s.c, players[2]);
    for (auto *ui : uis) {
        ui->approvalAsks = 0;
    }

    EXPECT_EQ(undo(s.c, s.landEntry), Response::RespOk);
    EXPECT_FALSE(rewindvote::isPending(game));
    expectSame(s.before);
    EXPECT_EQ(entries(), s.entriesBefore);
    for (auto *ui : uis) {
        EXPECT_EQ(ui->approvalAsks, 0);
    }
}
