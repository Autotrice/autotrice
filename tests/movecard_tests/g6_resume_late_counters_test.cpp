/** @file g6_resume_late_counters_test.cpp
 *  @brief review-G6-L2: a link the plan expands late (a late vote, a late unless, a late Repeat pass) carries on
 *         from the counters the segment holds (linkexpand::resumeLate / commitLate): a die it rolls is a new die, not
 *         a replay of an earlier one, and a question it asks is an answer the segment used. Uses made-up scripts
 *         only.
 *  @ingroup Tests
 */

#include "game/effects/link_expand.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <algorithm>
#include <deque>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

class QuietRng : public RNG_Abstract
{
public:
    std::deque<int> queue; ///< the next results, front first; the low end once it runs out
    unsigned int rand(int min, int) override
    {
        if (queue.empty()) {
            return static_cast<unsigned int>(min);
        }
        const int next = queue.front();
        queue.pop_front();
        return static_cast<unsigned int>(next);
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
    // An optional Repeat whose pass rolls a die (t8-818d), then a vote that waits for it; the vote's Roll option
    // rolls a second die. The vote is planned in the segment the "again?" answer resumes.
    {"dicevote",
     "Name:Test Dice Vote\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatOptional$ True | RepeatSubAbility$ "
     "DBRollA | SubAbility$ DBVote\nSVar:DBRollA:DB$ RollDice | Sides$ 6 | ResultSubAbilities$ 1-3:DBLowA,4-6:DBHighA\n"
     "SVar:DBLowA:DB$ GainLife | Defined$ You | LifeAmount$ 1\nSVar:DBHighA:DB$ GainLife | Defined$ You | "
     "LifeAmount$ 2\nSVar:DBVote:DB$ Vote | Defined$ Player | Choices$ DBRoll,DBLose\nSVar:DBRoll:DB$ RollDice | "
     "Sides$ 6 | ResultSubAbilities$ 1-3:DBLowB,4-6:DBHighB | SpellDescription$ Roll\nSVar:DBLose:DB$ LoseLife | "
     "Defined$ You | LifeAmount$ 2 | SpellDescription$ Lose\nSVar:DBLowB:DB$ LoseLife | Defined$ You | LifeAmount$ "
     "10\nSVar:DBHighB:DB$ GainLife | Defined$ You | LifeAmount$ 10\n"},
    // An optional Repeat whose pass asks a choice (t8-818d): each later pass is expanded at the marker, in the segment
    // the "again?" answer resumes, and asks its choice there.
    {"choicerepeat",
     "Name:Test Choice Repeat\nManaCost:B\nTypes:Sorcery\nA:SP$ Repeat | RepeatOptional$ True | RepeatSubAbility$ "
     "DBPick\nSVar:DBPick:DB$ GenericChoice | Defined$ You | Choices$ DBOne,DBTwo\nSVar:DBOne:DB$ GainLife | "
     "Defined$ You | LifeAmount$ 1 | ChoiceDescription$ One\nSVar:DBTwo:DB$ GainLife | Defined$ You | LifeAmount$ 2 | "
     "ChoiceDescription$ Two\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Dice Vote", "main");
    deck.addCard("Test Choice Repeat", "main");
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class G6ResumeLateCountersTest : public ::testing::Test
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

/// The labels of the open question, for a failure message.
std::string labelsOf(const PendingResolve *pending)
{
    QStringList labels;
    if (pending) {
        for (const auto &option : pending->spec.options) {
            labels << option.key + QStringLiteral("=") + option.label;
        }
    }
    return labels.join(QStringLiteral(", ")).toStdString();
}

/// Every gap the game logged, for a failure message.
std::string gapsOf(Server_Game *game)
{
    QStringList seen;
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        seen << gap.code + QStringLiteral("/") + gap.api + QStringLiteral("/") + gap.detail;
    }
    return seen.join(QStringLiteral("; ")).toStdString();
}

/// Answers the open question with the option labelled @p label (or keyed @p label).
Response::ResponseCode answerLabel(Server_Game *game, const QString &label, GameEventStorage &ges)
{
    const PendingResolve *pending = game->getPendingResolve();
    if (!pending) {
        ADD_FAILURE() << "no open question";
        return Response::RespContextError;
    }
    int index = -1;
    for (int i = 0; i < pending->spec.options.size(); ++i) {
        if (pending->spec.options.at(i).label == label || pending->spec.options.at(i).key == label) {
            index = i;
            break;
        }
    }
    if (index < 0) {
        ADD_FAILURE() << "no option " << label.toStdString() << " in " << labelsOf(pending);
        return Response::RespContextError;
    }
    Server_Player *responder = nullptr;
    for (auto *each : game->getPlayers()) {
        auto *player = qobject_cast<Server_Player *>(each);
        if (player && player->getPlayerId() == pending->responderId) {
            responder = player;
        }
    }
    if (!responder) {
        ADD_FAILURE() << "no responder";
        return Response::RespContextError;
    }
    Command_PromptResponse cmd;
    cmd.set_prompt_id(pending->promptId);
    cmd.add_option(unsigned(index));
    ResponseContainer rc(0);
    return responder->cmdPromptResponse(cmd, rc, ges);
}

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

/// The first die rolls 1 (the low branch: +1 life); the vote picks Roll; the second die is a new die and rolls 6
/// (the high branch: +10). A late vote that restarted the roll count would read the first die's 1 again (-10).
TEST_F(G6ResumeLateCountersTest, ADieAfterALateVoteIsANewDieNotTheEarlierOne)
{
    startGame();
    testRng.queue = {1, 6}; // after the opening shuffles
    CAST(spell, "Test Dice Vote", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << gapsOf(game);
    std::string seen;
    for (int asked = 0; asked < 6 && game->getPendingResolve(); ++asked) {
        seen += labelsOf(game->getPendingResolve()) + " | ";
        const PendingResolve *pending = game->getPendingResolve();
        const bool vote = std::any_of(pending->spec.options.cbegin(), pending->spec.options.cend(),
                                      [](const auto &o) { return o.label == QLatin1String("Roll"); });
        GameEventStorage answered;
        ASSERT_EQ(answerLabel(game, vote ? QStringLiteral("Roll") : pending->spec.options.last().label, answered),
                  Response::RespOk)
            << seen << gapsOf(game);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr) << seen;
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 1 + 10)
        << "the first die rolled 1, the second die 6; asked " << seen << "; gaps " << gapsOf(game);
    EXPECT_TRUE(testRng.queue.empty()) << "both dice were rolled";
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

/// A choice asked by a later pass of an optional Repeat is an answer the resumed segment used: the replan that
/// checks the answers reaches the same questions and accepts them (#2900, t8-818d).
TEST_F(G6ResumeLateCountersTest, AChoiceInALaterRepeatPassIsCountedAsAnAnswer)
{
    startGame();
    CAST(spell, "Test Choice Repeat", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << gapsOf(game);
    const QStringList script = {QStringLiteral("DBOne"), QStringLiteral("yes"), QStringLiteral("DBTwo"),
                                QStringLiteral("no")};
    std::string seen;
    for (const QString &pick : script) {
        ASSERT_NE(game->getPendingResolve(), nullptr) << "asked " << seen;
        seen += labelsOf(game->getPendingResolve()) + " | ";
        GameEventStorage answered;
        ASSERT_EQ(answerLabel(game, pick, answered), Response::RespOk) << seen << gapsOf(game);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr) << seen;
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 1 + 2) << "asked " << seen;
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

/// Every counter a late expansion carries on from is read from the segment and written back to it, and the answers
/// the late expansion took count as the segment's.
TEST(G6ResumeLateCounters, EveryCounterIsCopiedAndCommittedBack)
{
    const rules::CardScriptLibrary library;
    resolvesegment::SegmentContext seg{nullptr, nullptr, library};
    seg.rollsPlanned = 3;
    seg.offersPlanned = 4;
    seg.randomCharmsPlanned = 5;
    seg.unlessPoolLeft.insert(7, rules::ManaPool());
    seg.unlessGraveTaken.insert(7, 2);
    seg.unlessQuestions = 6;
    seg.answersUsed = 2;

    linkexpand::ExpansionState state{nullptr, nullptr, library, nullptr};
    linkexpand::copyLateCounters(seg, state);
    EXPECT_EQ(state.rollsPlanned, 3);
    EXPECT_EQ(state.offersPlanned, 4);
    EXPECT_EQ(state.randomCharmsPlanned, 5);
    EXPECT_EQ(state.unlessPoolLeft.keys(), QList<int>({7}));
    EXPECT_EQ(state.unlessGraveTaken.value(7), 2);
    EXPECT_EQ(state.unlessQuestions, 6);

    state.rollsPlanned = 13;
    state.offersPlanned = 14;
    state.randomCharmsPlanned = 15;
    state.unlessPoolLeft.insert(8, rules::ManaPool());
    state.unlessGraveTaken.insert(8, 1);
    state.unlessQuestions = 16;
    state.answersTaken = 3;
    linkexpand::commitLate(seg, state);
    EXPECT_EQ(seg.rollsPlanned, 13);
    EXPECT_EQ(seg.offersPlanned, 14);
    EXPECT_EQ(seg.randomCharmsPlanned, 15);
    EXPECT_EQ(seg.unlessPoolLeft.keys(), QList<int>({7, 8}));
    EXPECT_EQ(seg.unlessGraveTaken.value(8), 1);
    EXPECT_EQ(seg.unlessQuestions, 16);
    EXPECT_EQ(seg.answersUsed, 2 + 3);
}

} // namespace
