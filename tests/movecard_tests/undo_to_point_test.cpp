/** @file undo_to_point_test.cpp
 *  @brief Tests for undoing resolves back to a chosen record (QOL-UNDO-TO-POINT): stable ids, all-or-nothing
 *         permission, a blocked middle record, and the published history. Made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/rewind_vote.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_rewind_vote.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_resolve_history_changed.pb.h>
#include <libcockatrice/protocol/pb/event_rewind_vote.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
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
    {"gain1", "Name:Test Gain1\nManaCost:1 G\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1\n"},
    {"gain2", "Name:Test Gain2\nManaCost:1 G\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 2\n"},
    {"gain4", "Name:Test Gain4\nManaCost:1 G\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 4\n"},
    {"meadow", "Name:Test Meadow\nTypes:Land\n"},
    {"hidden", "Name:Test Hidden\nManaCost:2 G\nTypes:Creature Elf\nPT:3/3\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Gain1", "Test Gain2", "Test Gain4", "Test Hidden"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 8; ++i) {
        deck.addCard("Test Meadow", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class UndoToPointTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    QuietUserInterface *judgeUis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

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
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        for (auto *ui : judgeUis) {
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

    /// Adds two judge spectators: every omniscient viewer must get its own full history event.
    void addJudgeSpectators()
    {
        for (int i = 0; i < 2; ++i) {
            ServerInfo_User user;
            user.set_name(QStringLiteral("Judge%1").arg(i).toStdString());
            judgeUis[i] = new QuietUserInterface(&server, user);
            ResponseContainer rc(0);
            GameRoleInfo role;
            role.isJudge = true;
            role.isSpectator = true;
            game->addPlayer(judgeUis[i], rc, role, false);
        }
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode
    undoTo(Server_Player *player, GameEventStorage &ges, std::optional<int> toId = std::nullopt)
    {
        Command_UndoResolve cmd;
        if (toId) {
            cmd.set_to_record_id(*toId);
        }
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode vote(Server_Player *player, Command_RewindVote::Vote value)
    {
        GameCommand command;
        command.MutableExtension(Command_RewindVote::ext)->set_vote(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// Puts "Test GainN" on the stack and resolves it for @p player.
    Server_Card *resolveGain(Server_Player *player, const QString &name)
    {
        Server_Card *spell = put(player, name, ZoneNames::STACK);
        GameEventStorage ges;
        EXPECT_EQ(resolve(player, spell, ges), Response::RespOk);
        return spell;
    }

    /// The entries of the newest Event_ResolveHistoryChanged in @p ges, or nullopt when none was sent.
    static std::optional<QList<int>> publishedIds(const GameEventStorage &ges)
    {
        std::optional<QList<int>> ids;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_ResolveHistoryChanged::ext)) {
                ids = QList<int>();
                for (const auto &entry : event.GetExtension(Event_ResolveHistoryChanged::ext).entries()) {
                    ids->append(entry.id());
                }
            }
        }
        return ids;
    }

    static int noticeCount(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        int n = 0;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            n += event.HasExtension(Event_GameLogNotice::ext) &&
                         event.GetExtension(Event_GameLogNotice::ext).notice_type() == type
                     ? 1
                     : 0;
        }
        return n;
    }

    /// The card name on each notice of @p type, keyed by the player the event is addressed to.
    static QList<QPair<int, QString>> noticeNames(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        QList<QPair<int, QString>> names;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                names.append({event.player_id(),
                              QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).card_name())});
            }
        }
        return names;
    }

    /// The newest history entry's label as each addressed player sees it, keyed by the event's player id.
    static QMap<int, QString> publishedLabels(const GameEventStorage &ges)
    {
        QMap<int, QString> labels;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (!event.HasExtension(Event_ResolveHistoryChanged::ext)) {
                continue;
            }
            const auto &entries = event.GetExtension(Event_ResolveHistoryChanged::ext).entries();
            if (!entries.empty()) {
                labels[event.player_id()] = QString::fromStdString(entries[entries.size() - 1].label());
            }
        }
        return labels;
    }

    /// Records ids, oldest first, as the game lists them.
    QList<int> historyIds() const
    {
        QList<int> ids;
        for (int i = 0; i < game->resolveRecordCount(); ++i) {
            ids.append(game->resolveRecordAt(i).id);
        }
        return ids;
    }

    int graveCount(Server_Player *player) const
    {
        return int(player->getZones().value(ZoneNames::GRAVE)->getCards().size());
    }

    /// Pushes the record a resolving face-down spell would leave: its real name, hidden, and the card in the
    /// graveyard where undo looks for it.
    void pushHiddenSpell()
    {
        Server_Card *card = put(players[0], "Test Hidden", ZoneNames::GRAVE);
        ASSERT_NE(card, nullptr);
        ResolveRecord record;
        record.casterPlayerId = players[0]->getPlayerId();
        record.spellCardId = card->getId();
        record.spellName = card->getName();
        record.spellNameHidden = true;
        game->pushResolveRecord(record);
    }
};

TEST_F(UndoToPointTest, UndoToTheFirstRecordTakesBackAllThreeNewestFirst)
{
    startGame();
    resolveGain(players[0], "Test Gain1");
    resolveGain(players[0], "Test Gain2");
    resolveGain(players[0], "Test Gain4");
    ASSERT_EQ(life(players[0]), 47);
    const QList<int> ids = historyIds();
    ASSERT_EQ(ids.size(), 3);
    EXPECT_LT(ids[0], ids[1]);
    EXPECT_LT(ids[1], ids[2]);

    GameEventStorage ges;
    ASSERT_EQ(undoTo(players[0], ges, ids[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(graveCount(players[0]), 0);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::STACK)->getCards().size(), 3);
    EXPECT_EQ(game->resolveRecordCount(), 0);
    EXPECT_EQ(noticeCount(ges, Event_GameLogNotice::RESOLVE_UNDONE), 3);
    EXPECT_EQ(noticeCount(ges, Event_GameLogNotice::UNDO_RESOLVE_FAILED), 0);
}

TEST_F(UndoToPointTest, UndoToAMiddleRecordKeepsTheOlderOnes)
{
    startGame();
    resolveGain(players[0], "Test Gain1");
    resolveGain(players[0], "Test Gain2");
    resolveGain(players[0], "Test Gain4");
    const QList<int> ids = historyIds();
    GameEventStorage ges;
    ASSERT_EQ(undoTo(players[0], ges, ids[1]), Response::RespOk);
    EXPECT_EQ(life(players[0]), 41);
    EXPECT_EQ(historyIds(), QList<int>({ids[0]}));
}

TEST_F(UndoToPointTest, NoTargetUndoesOnlyTheLatest)
{
    startGame();
    resolveGain(players[0], "Test Gain1");
    resolveGain(players[0], "Test Gain2");
    resolveGain(players[0], "Test Gain4");
    const QList<int> ids = historyIds();
    GameEventStorage ges;
    ASSERT_EQ(undoTo(players[0], ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 43);
    EXPECT_EQ(historyIds(), QList<int>({ids[0], ids[1]}));
}

TEST_F(UndoToPointTest, UnknownIdIsRefusedAndNothingChanges)
{
    startGame();
    resolveGain(players[0], "Test Gain1");
    resolveGain(players[0], "Test Gain2");
    const QList<int> ids = historyIds();
    GameEventStorage ges;
    EXPECT_EQ(undoTo(players[0], ges, 9999), Response::RespContextError);
    EXPECT_EQ(noticeCount(ges, Event_GameLogNotice::UNDO_RESOLVE_FAILED), 1);
    EXPECT_EQ(life(players[0]), 43);
    EXPECT_EQ(historyIds(), ids);
}

// A range that holds another player's record is not refused: it asks that player (the rewind vote), and nothing
// changes until they approve.
TEST_F(UndoToPointTest, ARecordOfSomeoneElseAsksThemAndChangesNothingUntilTheyApprove)
{
    startGame();
    resolveGain(players[0], "Test Gain1");
    resolveGain(players[1], "Test Gain2");
    const QList<int> ids = historyIds();
    GameEventStorage ges;
    EXPECT_EQ(undoTo(players[1], ges, ids[0]), Response::RespOk);
    EXPECT_TRUE(rewindvote::isPending(game));
    EXPECT_EQ(noticeCount(ges, Event_GameLogNotice::RESOLVE_UNDONE), 0);
    EXPECT_EQ(life(players[0]), 41);
    EXPECT_EQ(life(players[1]), 42);
    EXPECT_EQ(historyIds(), ids);

    // A decline leaves everything as it was.
    ASSERT_EQ(vote(players[0], Command_RewindVote::DENY), Response::RespOk);
    EXPECT_FALSE(rewindvote::isPending(game));
    EXPECT_EQ(life(players[0]), 41);
    EXPECT_EQ(life(players[1]), 42);
    EXPECT_EQ(historyIds(), ids);

    // An approval takes the whole range back.
    GameEventStorage again;
    ASSERT_EQ(undoTo(players[1], again, ids[0]), Response::RespOk);
    ASSERT_TRUE(rewindvote::isPending(game));
    ASSERT_EQ(vote(players[0], Command_RewindVote::APPROVE), Response::RespOk);
    EXPECT_FALSE(rewindvote::isPending(game));
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_TRUE(historyIds().isEmpty());
}

TEST_F(UndoToPointTest, ABlockedMiddleRecordStopsThereWithTheNewerOnesUndone)
{
    startGame();
    resolveGain(players[0], "Test Gain1");
    Server_Card *middle = resolveGain(players[0], "Test Gain2");
    resolveGain(players[0], "Test Gain4");
    const QList<int> ids = historyIds();
    // The middle spell leaves the graveyard, so its resolve can no longer be taken back.
    Server_CardZone *grave = players[0]->getZones().value(ZoneNames::GRAVE);
    Server_CardZone *exile = players[0]->getZones().value(ZoneNames::EXILE);
    CardToMove move;
    bool moved = false;
    for (Server_Card *card : grave->getCards()) {
        if (card->getName() == middle->getName()) {
            move.set_card_id(card->getId());
            GameEventStorage moveGes;
            ASSERT_EQ(players[0]->moveCard(moveGes, grave, {&move}, exile, 0, 0), Response::RespOk);
            moved = true;
            break;
        }
    }
    ASSERT_TRUE(moved);

    GameEventStorage ges;
    EXPECT_EQ(undoTo(players[0], ges, ids[0]), Response::RespContextError);
    EXPECT_EQ(life(players[0]), 43); // the newest (+4) is back, the blocked one and the oldest stay
    EXPECT_EQ(historyIds(), QList<int>({ids[0], ids[1]}));
    EXPECT_EQ(noticeCount(ges, Event_GameLogNotice::RESOLVE_UNDONE), 1);
    EXPECT_EQ(noticeCount(ges, Event_GameLogNotice::UNDO_RESOLVE_FAILED), 1);
}

TEST_F(UndoToPointTest, TheHistoryIsPublishedAndFollowsUndo)
{
    startGame();
    resolveGain(players[0], "Test Gain1");
    resolveGain(players[0], "Test Gain2");
    const QList<int> ids = historyIds();

    GameEventStorage flushGes;
    game->flushRulesState(flushGes);
    ASSERT_TRUE(publishedIds(flushGes).has_value());
    EXPECT_EQ(*publishedIds(flushGes), ids);
    for (const auto *item : flushGes.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_ResolveHistoryChanged::ext)) {
            const auto &entry = event.GetExtension(Event_ResolveHistoryChanged::ext).entries(1);
            EXPECT_EQ(entry.label(), "Test Gain2");
            EXPECT_EQ(entry.kind(), ServerInfo_ResolveHistoryEntry::SPELL);
            EXPECT_EQ(entry.controller_player_id(), players[0]->getPlayerId());
            EXPECT_GT(entry.turn(), 0);
        }
    }
    GameEventStorage again;
    game->flushRulesState(again);
    EXPECT_FALSE(publishedIds(again).has_value()); // nothing changed since

    GameEventStorage undoGes;
    ASSERT_EQ(undoTo(players[0], undoGes), Response::RespOk);
    GameEventStorage afterUndo;
    game->flushRulesState(afterUndo);
    ASSERT_TRUE(publishedIds(afterUndo).has_value());
    EXPECT_EQ(*publishedIds(afterUndo), QList<int>({ids[0]}));
    GameEventStorage undoAll;
    ASSERT_EQ(undoTo(players[0], undoAll, ids[0]), Response::RespOk);
    GameEventStorage cleared;
    game->flushRulesState(cleared);
    ASSERT_TRUE(publishedIds(cleared).has_value());
    EXPECT_TRUE(publishedIds(cleared)->isEmpty());
}

// #2088: CR 708.6 lets a controller see their own face-down card, so the published history and the undo notices
// name it for the controller (and a judge) and still say "a face-down spell" for everyone else.
TEST_F(UndoToPointTest, AFaceDownSpellIsNamedOnlyForItsController)
{
    startGame();
    // A face-down spell resolves by hand, so set up the record that resolve would push.
    pushHiddenSpell();
    ASSERT_EQ(game->resolveRecordCount(), 1);

    GameEventStorage flushGes;
    game->flushRulesState(flushGes);
    const QMap<int, QString> labels = publishedLabels(flushGes);
    EXPECT_EQ(labels.value(players[0]->getPlayerId()), QStringLiteral("Test Hidden"));
    EXPECT_EQ(labels.value(players[1]->getPlayerId()), QStringLiteral("a face-down spell"));

    // The opponent's undo asks the controller instead, and the request never names the spell.
    GameEventStorage oppGes;
    EXPECT_EQ(undoTo(players[1], oppGes), Response::RespOk);
    EXPECT_TRUE(rewindvote::isPending(game));
    EXPECT_EQ(graveCount(players[0]), 1);
    int requests = 0;
    for (const auto *item : oppGes.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_RewindRequested::ext)) {
            ++requests;
            EXPECT_EQ(QString::fromStdString(event.GetExtension(Event_RewindRequested::ext).target_label()),
                      QStringLiteral("a face-down spell"));
        }
    }
    EXPECT_EQ(requests, 1);
    ASSERT_EQ(vote(players[0], Command_RewindVote::DENY), Response::RespOk);

    // The controller's undo notice names it in their private copy; the public copy does not.
    GameEventStorage undoGes;
    ASSERT_EQ(undoTo(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(graveCount(players[0]), 0);
    bool controllerNamed = false;
    bool publicSeen = false;
    for (const auto &notice : noticeNames(undoGes, Event_GameLogNotice::RESOLVE_UNDONE)) {
        if (notice.first == players[0]->getPlayerId()) {
            controllerNamed |= notice.second == QLatin1String("Test Hidden");
        } else {
            publicSeen = true;
            EXPECT_EQ(notice.second, QStringLiteral("a face-down spell"));
        }
    }
    EXPECT_TRUE(controllerNamed);
    EXPECT_TRUE(publicSeen);
}

// #2088 review: the full-view history event goes to every judge or omniscient spectator, not only the last one.
TEST_F(UndoToPointTest, EveryOmniscientViewerGetsTheFullHistory)
{
    startGame();
    addJudgeSpectators();
    QList<int> judgeIds;
    for (const Server_AbstractParticipant *participant : game->getParticipants()) {
        if (participant && participant->isJudge()) {
            judgeIds.append(participant->getPlayerId());
        }
    }
    ASSERT_EQ(judgeIds.size(), 2);

    pushHiddenSpell();
    GameEventStorage flushGes;
    game->flushRulesState(flushGes);
    for (int judgeId : judgeIds) {
        bool named = false;
        for (const auto *item : flushGes.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.player_id() != judgeId || !event.HasExtension(Event_ResolveHistoryChanged::ext)) {
                continue;
            }
            const auto &entries = event.GetExtension(Event_ResolveHistoryChanged::ext).entries();
            named |= !entries.empty() && entries[entries.size() - 1].label() == "Test Hidden";
        }
        EXPECT_TRUE(named) << "judge " << judgeId;
    }
}

} // namespace
