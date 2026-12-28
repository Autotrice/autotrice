/** @file undo_rewind_resync_test.cpp
 *  @brief UNDO-S5: after a rewind that applied a Snapshot entry every participant gets one full Event_GameStateChanged,
 *  last, built per recipient (own hand visible, opponents see counts). Made-up cards.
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
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QElapsedTimer>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_rewind_vote.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_state_changed.pb.h>
#include <libcockatrice/protocol/pb/event_leave.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_player.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <optional>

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
    QList<GameEventContainer> received;
    void sendProtocolItem(const GameEventContainer &cont) override
    {
        received.append(cont);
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
    {"gain1", "Name:Test Gain1\nManaCost:1 G\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"rush", "Name:Test Rush\nManaCost:R\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature.YouCtrl | NumAtt$ +2\n"},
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
    for (const char *name : {"Test Gain1", "Test Bear", "Test Elf", "Test Rush"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 60; ++i) {
        deck.addCard("Test Meadow", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The Event_GameStateChanged events a recipient got, and where the last one sits among its events.
struct Seen
{
    QList<Event_GameStateChanged> states;
    int events = 0;
    int lastStateAt = -1;
};

Seen seen(const QuietUserInterface *ui)
{
    Seen out;
    for (const GameEventContainer &cont : ui->received) {
        for (int i = 0; i < cont.event_list_size(); ++i) {
            if (cont.event_list(i).HasExtension(Event_GameStateChanged::ext)) {
                out.states.append(cont.event_list(i).GetExtension(Event_GameStateChanged::ext));
                out.lastStateAt = out.events;
            }
            ++out.events;
        }
    }
    return out;
}

const ServerInfo_Zone *zoneOf(const Event_GameStateChanged &state, int playerId, const char *name)
{
    for (int i = 0; i < state.player_list_size(); ++i) {
        if (state.player_list(i).properties().player_id() != playerId) {
            continue;
        }
        for (int j = 0; j < state.player_list(i).zone_list_size(); ++j) {
            if (state.player_list(i).zone_list(j).name() == name) {
                return &state.player_list(i).zone_list(j);
            }
        }
    }
    return nullptr;
}

void clearReceived(QuietUserInterface *const *uis)
{
    for (int i = 0; i < 2; ++i) {
        uis[i]->received.clear();
    }
}

class UndoRewindResyncTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    QuietUserInterface *judgeUi = nullptr;
    QuietUserInterface *spectatorUi = nullptr;

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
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
        game->setActivePhase(3); // the first main phase, where lands are played
        clearReceived(uis);
    }

    void TearDown() override
    {
        delete game;
        delete judgeUi;
        delete spectatorUi;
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

    /// A spectator who sees only what the table shows (the game does not let spectators see everything).
    void addSpectator()
    {
        ServerInfo_User user;
        user.set_name("S");
        user.set_user_level(ServerInfo_User::IsRegistered);
        spectatorUi = new QuietUserInterface(&server, user);
        ResponseContainer rc(0);
        game->addPlayer(spectatorUi, rc, GameRoleInfo{.isJudge = false, .isSpectator = true}, false);
        spectatorUi->received.clear();
    }

    Response::ResponseCode vote(Server_Player *player, Command_RewindVote::Vote value)
    {
        GameCommand command;
        command.MutableExtension(Command_RewindVote::ext)->set_vote(value);
        return run(player, command);
    }

    /// The active player plays a land, the other creates a token, then the active player asks to rewind to the land:
    /// the other player is asked. Returns the other player.
    Server_Player *askOpponentToRewind()
    {
        Server_Player *a = active();
        Server_Player *b = players[1 - a->getPlayerId()];
        Server_Card *land = put(a, "Test Meadow", ZoneNames::HAND);
        EXPECT_EQ(run(a, moveCommand(a, ZoneNames::HAND, ZoneNames::TABLE, land)), Response::RespOk);
        const int landEntry = newest().id;
        EXPECT_EQ(run(b, tokenCommand("Goblin")), Response::RespOk);
        EXPECT_EQ(undo(a, landEntry), Response::RespOk);
        EXPECT_TRUE(rewindvote::isPending(game));
        return b;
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
        return players[game->getActivePlayer()];
    }
};

} // namespace

TEST_F(UndoRewindResyncTest, UndoOfASnapshotEntrySendsExactlyOneResyncToEachParticipantAsTheLastEvent)
{
    Server_Player *p = active();
    Server_Card *land = put(p, "Test Meadow", ZoneNames::HAND);
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::TABLE, land)), Response::RespOk);
    ASSERT_EQ(newest().kind, ResolveRecord::Snapshot);
    clearReceived(uis);

    ASSERT_EQ(undo(p), Response::RespOk);
    for (int i = 0; i < 2; ++i) {
        const Seen s = seen(uis[i]);
        EXPECT_EQ(s.states.size(), 1) << "player " << i;
        EXPECT_EQ(s.lastStateAt, s.events - 1) << "the resync is the last event of player " << i;
        if (!s.states.isEmpty()) {
            EXPECT_EQ(s.states.first().local_player_id(), players[i]->getPlayerId());
        }
    }
}

TEST_F(UndoRewindResyncTest, ARewindAcrossThreeEntriesSendsOneResyncNotThree)
{
    Server_Player *p = active();
    ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk);
    const int firstId = newest().id;
    ASSERT_EQ(run(p, tokenCommand("Soldier")), Response::RespOk);
    ASSERT_EQ(run(p, tokenCommand("Elemental")), Response::RespOk);
    clearReceived(uis);

    ASSERT_EQ(undo(p, firstId), Response::RespOk);
    for (int i = 0; i < 2; ++i) {
        EXPECT_EQ(seen(uis[i]).states.size(), 1) << "player " << i;
    }
}

TEST_F(UndoRewindResyncTest, AStepByStepRewindOfMixedEntriesAlsoSendsOneResync)
{
    Server_Player *p = active();
    Server_Card *spell = put(p, "Test Gain1", ZoneNames::STACK);
    ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk); // Snapshot
    const int firstId = newest().id;
    ASSERT_EQ(run(p, resolveCommand(spell)), Response::RespOk);   // a record
    ASSERT_EQ(run(p, tokenCommand("Soldier")), Response::RespOk); // Snapshot
    clearReceived(uis);

    ASSERT_EQ(undo(p, firstId), Response::RespOk);
    for (int i = 0; i < 2; ++i) {
        EXPECT_EQ(seen(uis[i]).states.size(), 1) << "player " << i;
    }
}

TEST_F(UndoRewindResyncTest, TheResyncMatchesTheRestoredServerState)
{
    Server_Player *p = active();
    const int phaseBefore = game->getActivePhase();
    Server_Card *land = put(p, "Test Meadow", ZoneNames::HAND);
    ASSERT_EQ(run(p, moveCommand(p, ZoneNames::HAND, ZoneNames::TABLE, land)), Response::RespOk);
    GameCommand phase;
    phase.MutableExtension(Command_SetActivePhase::ext)->set_phase(phaseBefore + 1);
    ASSERT_EQ(run(p, phase), Response::RespOk);
    ASSERT_EQ(game->getActivePhase(), phaseBefore + 1);
    ASSERT_EQ(newest().kind, ResolveRecord::Snapshot);
    clearReceived(uis);

    ASSERT_EQ(undo(p), Response::RespOk); // takes back the phase change
    ASSERT_EQ(game->getActivePhase(), phaseBefore);
    ASSERT_EQ(undo(p), Response::RespOk); // takes back the land
    EXPECT_EQ(land->getZone()->getName(), QString(ZoneNames::HAND));

    const Seen s = seen(uis[p->getPlayerId()]);
    ASSERT_EQ(s.states.size(), 2); // one per undo command
    const Event_GameStateChanged &state = s.states.last();
    EXPECT_EQ(int(state.active_phase()), game->getActivePhase());
    EXPECT_EQ(int(state.active_player_id()), game->getActivePlayer());
    const ServerInfo_Zone *table = zoneOf(state, p->getPlayerId(), ZoneNames::TABLE);
    const ServerInfo_Zone *hand = zoneOf(state, p->getPlayerId(), ZoneNames::HAND);
    ASSERT_NE(table, nullptr);
    ASSERT_NE(hand, nullptr);
    EXPECT_EQ(table->card_count(), p->getZones().value(ZoneNames::TABLE)->getCards().size());
    EXPECT_EQ(hand->card_count(), p->getZones().value(ZoneNames::HAND)->getCards().size());
    bool landInHand = false;
    for (int i = 0; i < hand->card_list_size(); ++i) {
        landInHand = landInHand || hand->card_list(i).id() == land->getId();
    }
    EXPECT_TRUE(landInHand);
}

TEST_F(UndoRewindResyncTest, TheOpponentsResyncCountsTheHandWithoutRevealingIt)
{
    Server_Player *p = active();
    Server_Player *opponent = players[1 - p->getPlayerId()];
    put(p, "Test Gain1", ZoneNames::HAND);
    ASSERT_EQ(run(p, tokenCommand("Goblin")), Response::RespOk);
    clearReceived(uis);

    ASSERT_EQ(undo(p), Response::RespOk);
    const Seen own = seen(uis[p->getPlayerId()]);
    const Seen other = seen(uis[opponent->getPlayerId()]);
    ASSERT_EQ(own.states.size(), 1);
    ASSERT_EQ(other.states.size(), 1);
    const int handSize = p->getZones().value(ZoneNames::HAND)->getCards().size();
    ASSERT_GT(handSize, 0);

    const ServerInfo_Zone *ownHand = zoneOf(own.states.first(), p->getPlayerId(), ZoneNames::HAND);
    const ServerInfo_Zone *seenHand = zoneOf(other.states.first(), p->getPlayerId(), ZoneNames::HAND);
    ASSERT_NE(ownHand, nullptr);
    ASSERT_NE(seenHand, nullptr);
    EXPECT_EQ(ownHand->card_list_size(), handSize);
    EXPECT_EQ(seenHand->card_count(), handSize);
    EXPECT_EQ(seenHand->card_list_size(), 0);
}

TEST_F(UndoRewindResyncTest, AnUndoOfARecordOnlyEntrySendsNoResync)
{
    Server_Player *p = active();
    Server_Card *gain = put(p, "Test Gain1", ZoneNames::STACK);
    ASSERT_EQ(run(p, resolveCommand(gain)), Response::RespOk);
    ASSERT_NE(newest().kind, ResolveRecord::Snapshot);
    clearReceived(uis);

    ASSERT_EQ(undo(p), Response::RespOk);
    for (int i = 0; i < 2; ++i) {
        EXPECT_EQ(seen(uis[i]).states.size(), 0) << "player " << i;
    }
}

TEST_F(UndoRewindResyncTest, ARewindAfterAnApprovalVoteSendsExactlyOneResyncAsTheLastEvent)
{
    Server_Player *b = askOpponentToRewind();
    clearReceived(uis);

    ASSERT_EQ(vote(b, Command_RewindVote::APPROVE), Response::RespOk);
    ASSERT_FALSE(rewindvote::isPending(game));
    for (int i = 0; i < 2; ++i) {
        const Seen s = seen(uis[i]);
        EXPECT_EQ(s.states.size(), 1) << "player " << i;
        EXPECT_EQ(s.lastStateAt, s.events - 1) << "the resync is the last event of player " << i;
    }
}

TEST_F(UndoRewindResyncTest, TheLastAskedPlayerLeavingCancelsTheRewindSoNoResyncShowsItRunning)
{
    Server_Player *b = askOpponentToRewind();
    Server_Player *a = players[1 - b->getPlayerId()];
    const int aId = a->getPlayerId();
    clearReceived(uis);

    game->removeParticipant(b, Event_Leave::OTHER); // leaving cancels the request: the rewind does not run
    EXPECT_FALSE(rewindvote::isPending(game));
    // Two seats: the game then also ends and sends its own state, so only the first state is the rewind's.
    int events = 0;
    int leaveAt = -1;
    int firstStateAt = -1;
    const Event_GameStateChanged *first = nullptr;
    for (const GameEventContainer &cont : uis[aId]->received) {
        for (int i = 0; i < cont.event_list_size(); ++i, ++events) {
            if (cont.event_list(i).HasExtension(Event_Leave::ext) && leaveAt < 0) {
                leaveAt = events;
            }
            if (cont.event_list(i).HasExtension(Event_GameStateChanged::ext) && !first) {
                firstStateAt = events;
                first = &cont.event_list(i).GetExtension(Event_GameStateChanged::ext);
            }
        }
    }
    EXPECT_GE(leaveAt, 0);
    if (first) { // the game ending sends its own state: it still has the land on the battlefield
        const ServerInfo_Zone *table = zoneOf(*first, aId, ZoneNames::TABLE);
        if (table) {
            EXPECT_GT(table->card_count(), 0) << "the rewind did not run";
        }
    }
    (void)firstStateAt;
}

TEST_F(UndoRewindResyncTest, ASpectatorGetsTheResyncWithoutHiddenCards)
{
    addSpectator();
    Server_Player *a = active();
    put(a, "Test Gain1", ZoneNames::HAND);
    ASSERT_EQ(run(a, tokenCommand("Goblin")), Response::RespOk);
    spectatorUi->received.clear();

    ASSERT_EQ(undo(a), Response::RespOk);
    const Seen s = seen(spectatorUi);
    ASSERT_EQ(s.states.size(), 1);
    EXPECT_EQ(s.lastStateAt, s.events - 1);
    const int handSize = a->getZones().value(ZoneNames::HAND)->getCards().size();
    ASSERT_GT(handSize, 0);
    const ServerInfo_Zone *hand = zoneOf(s.states.first(), a->getPlayerId(), ZoneNames::HAND);
    ASSERT_NE(hand, nullptr);
    EXPECT_EQ(hand->card_count(), handSize);
    EXPECT_EQ(hand->card_list_size(), 0);
}
