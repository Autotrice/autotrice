/** @file g6_late_followups_test.cpp
 *  @brief review-G6 follow-ups (#4384, #4401): the LateLink records (seg.lateLinks) through the plan loop. A RepeatEach
 *         splice before late links moves their chain indexes by the splice's shift, and a pause saves the records
 *         and the resume reads them back unchanged. Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/effects/late_link.h"
#include "game/game_config.h"
#include "game/resolve_pause.h"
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
#include <libcockatrice/rules/script_support.h>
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
    // A ChooseNumber, then a RepeatEach over the three players (one link per pass: the splice's shift is 2), then two
    // late unless links that read the number. Both late records sit after the RepeatEach and move with its splice.
    {"eachstudy",
     "Name:Test Each Study\nManaCost:B\nTypes:Sorcery\n"
     "A:SP$ ChooseNumber | Defined$ You | Min$ 0 | Max$ 3 | SubAbility$ DBEach\n"
     "SVar:DBEach:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBGain | SubAbility$ DBDraw\n"
     "SVar:DBGain:DB$ GainLife | Defined$ Player.IsRemembered | LifeAmount$ 1\n"
     "SVar:DBDraw:DB$ Draw | Defined$ You | NumCards$ X | UnlessCost$ PayLife<X> | UnlessPayer$ You | "
     "UnlessSwitched$ True | SubAbility$ DBHeal\n"
     "SVar:DBHeal:DB$ GainLife | Defined$ You | LifeAmount$ 5 | UnlessCost$ PayLife<X> | UnlessPayer$ You | "
     "UnlessSwitched$ True\n"
     "SVar:X:Count$ChosenNumber\n"},
    // A search (asked at resolve), then a RepeatEach over the three players (shift 2), then a vote that waits for the
    // search: the plan pauses at the vote, whose record the splice moved, and the resume expands it from the saved
    // record.
    {"eachseek", "Name:Test Each Seek\nManaCost:B\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | ChangeNum$ 1 | "
                 "SubAbility$ DBEach\n"
                 "SVar:DBEach:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBGain | SubAbility$ DBVote\n"
                 "SVar:DBGain:DB$ GainLife | Defined$ Player.IsRemembered | LifeAmount$ 1\n"
                 "SVar:DBVote:DB$ Vote | Defined$ Player | Choices$ DBUp,DBDown\n"
                 "SVar:DBUp:DB$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ Up\n"
                 "SVar:DBDown:DB$ LoseLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ Down\n"},
    // A search, then a vote that waits for it, last. The pause saves the vote's record and the resume reads it back:
    // the vote is expanded there.
    {"seekvote", "Name:Test Seek Vote\nManaCost:B\nTypes:Sorcery\n"
                 "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | ChangeNum$ 1 | "
                 "SubAbility$ DBVote\n"
                 "SVar:DBVote:DB$ Vote | Defined$ Player | Choices$ DBUp,DBDown\n"
                 "SVar:DBUp:DB$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ Up\n"
                 "SVar:DBDown:DB$ LoseLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ Down\n"},
    // review-G6 (#4413): the two chosen Discard modes with no Defined$ (the affected player is the target).
    {"lookdiscard", "Name:Test Look Discard\nManaCost:B\nTypes:Sorcery\n"
                    "A:SP$ Discard | ValidTgts$ Opponent | NumCards$ 1 | Mode$ LookYouChoose\n"},
    {"revealdiscard", "Name:Test Reveal Discard\nManaCost:B\nTypes:Sorcery\n"
                      "A:SP$ Discard | ValidTgts$ Opponent | NumCards$ 1 | Mode$ RevealTgtChoose\n"},
    // #4412: a search, then a vote that waits for it, then a link after the vote (each player gains 1 life).
    {"seekvotegain", "Name:Test Seek Vote Gain\nManaCost:B\nTypes:Sorcery\n"
                     "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | ChangeNum$ 1 | "
                     "SubAbility$ DBVote\n"
                     "SVar:DBVote:DB$ Vote | Defined$ Player | Choices$ DBUp,DBDown | SubAbility$ DBGain\n"
                     "SVar:DBUp:DB$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ Up\n"
                     "SVar:DBDown:DB$ LoseLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ Down\n"
                     "SVar:DBGain:DB$ GainLife | Defined$ Player | LifeAmount$ 1\n"},
    // #4412: the passes of the loop can pause themselves, so the chain can't pause before the vote.
    {"eachscryseek", "Name:Test Each Scry Seek\nManaCost:B\nTypes:Sorcery\n"
                     "A:SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | ChangeNum$ 1 | "
                     "SubAbility$ DBEach\n"
                     "SVar:DBEach:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBScry | "
                     "SubAbility$ DBVote\n"
                     "SVar:DBScry:DB$ Scry | ScryNum$ 1\n"
                     "SVar:DBVote:DB$ Vote | Defined$ Player | Choices$ DBUp,DBDown\n"
                     "SVar:DBUp:DB$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ Up\n"
                     "SVar:DBDown:DB$ LoseLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ Down\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Each Study", "main");
    deck.addCard("Test Each Seek", "main");
    deck.addCard("Test Seek Vote", "main");
    deck.addCard("Test Seek Vote Gain", "main");
    deck.addCard("Test Each Scry Seek", "main");
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class G6LateFollowupsTest : public ::testing::Test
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

/// Answers the open question with its option @p index, as its responder.
Response::ResponseCode answerIndex(Server_Game *game, int index, GameEventStorage &ges)
{
    const PendingResolve *pending = game->getPendingResolve();
    if (!pending || index >= pending->spec.options.size()) {
        ADD_FAILURE() << "no option " << index << " in " << labelsOf(pending);
        return Response::RespContextError;
    }
    return answerLabel(game, pending->spec.options.at(index).key, ges);
}

int handSize(Server_Player *player)
{
    return player->getZones().value(ZoneNames::HAND)->getCards().size();
}

/// review-G6 (#4401): the RepeatEach splice (shift 2: three passes for one link) moves both late unless records
/// past it. Each is asked at its own link, in order: the Draw's payment, then the GainLife's. A record left at its
/// old index would sit on a pass link, and the Draw would run (or be dropped) without its question.
TEST_F(G6LateFollowupsTest, LateUnlessRecordsAfterARepeatEachSpliceMoveWithIt)
{
    startGame();
    CAST(spell, "Test Each Study", players[0]);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << gapsOf(game);
    ASSERT_NE(game->getPendingResolve(), nullptr) << gapsOf(game);
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 4)
        << "the number, 0 .. 3: " << labelsOf(game->getPendingResolve());
    GameEventStorage picked;
    ASSERT_EQ(answerIndex(game, 2, picked), Response::RespOk) << gapsOf(game);

    ASSERT_NE(game->getPendingResolve(), nullptr) << "the Draw's payment is asked; gaps " << gapsOf(game);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay) << labelsOf(game->getPendingResolve());
    GameEventStorage paid;
    ASSERT_EQ(answerLabel(game, QStringLiteral("pay"), paid), Response::RespOk) << gapsOf(game); // pay 2 life: draw 2

    ASSERT_NE(game->getPendingResolve(), nullptr) << "the GainLife's payment is asked next; gaps " << gapsOf(game);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay) << labelsOf(game->getPendingResolve());
    GameEventStorage declined;
    ASSERT_EQ(answerLabel(game, QStringLiteral("decline"), declined), Response::RespOk)
        << gapsOf(game); // decline: no +5

    EXPECT_EQ(game->getPendingResolve(), nullptr) << labelsOf(game->getPendingResolve());
    EXPECT_EQ(handSize(players[0]), hand + 2);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 1 - 2) << "the pass's +1, the Draw's 2 life, no +5";
    EXPECT_EQ(players[1]->getLifeTotal(), 41);
    EXPECT_EQ(players[2]->getLifeTotal(), 41);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    for (Server_Player *each : players) {
        EXPECT_EQ(each->getLifeTotal(), 40);
    }
}

/// #4412: a RepeatEach over players ahead of a late vote is a chain the plan can pause in: the search is asked,
/// then every player's vote in turn order, and undo puts everything back.
TEST_F(G6LateFollowupsTest, LateVoteAfterARepeatEachSplicePausesForTheVotes)
{
    startGame();
    CAST(spell, "Test Each Seek", players[0]);
    const int hand = handSize(players[0]);
    const int library = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << gapsOf(game);
    ASSERT_NE(game->getPendingResolve(), nullptr) << gapsOf(game);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards) << "the search is asked first";
    GameEventStorage searched;
    ASSERT_EQ(answerIndex(game, 0, searched), Response::RespOk) << gapsOf(game);
    EXPECT_EQ(handSize(players[0]), hand + 1) << "the search ran before the pause";
    for (int voter = 0; voter < 3; ++voter) {
        ASSERT_NE(game->getPendingResolve(), nullptr) << "voter " << voter << "; gaps " << gapsOf(game);
        EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickMode) << labelsOf(game->getPendingResolve());
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_EQ(pending->responderId, players[voter]->getPlayerId()) << "each player votes in turn order";
        ASSERT_TRUE(pending->paused && pending->paused->resume)
            << "voter " << voter << ": the vote is asked after a pause";
        const resolvepause::PauseResumeState &resume = *pending->paused->resume;
        EXPECT_EQ(resume.nextLinkIndex, 4);
        ASSERT_EQ(resume.links.size(), 5);
        EXPECT_EQ(resume.links.at(4).api, QStringLiteral("Vote"));
        ASSERT_EQ(resume.lateLinks.size(), 1);
        EXPECT_EQ(resume.lateLinks.at(0).why, resolvesegment::LateLink::Why::VoteAfterQuestion);
        EXPECT_EQ(resume.lateLinks.at(0).chainIndex, 4);
        GameEventStorage voted;
        ASSERT_EQ(answerLabel(game, QStringLiteral("Up"), voted), Response::RespOk) << gapsOf(game);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr) << labelsOf(game->getPendingResolve());
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 1 + 3) << "the pass's +1 and Up's +3";
    EXPECT_EQ(players[1]->getLifeTotal(), 41);
    EXPECT_EQ(players[2]->getLifeTotal(), 41);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library);
    for (Server_Player *each : players) {
        EXPECT_EQ(each->getLifeTotal(), 40);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

/// #4412: a late vote followed by more links pauses at the vote, and the links after it run after the votes.
TEST_F(G6LateFollowupsTest, LateVoteFollowedByALinkPausesAndRunsTheLinkAfterTheVotes)
{
    startGame();
    CAST(spell, "Test Seek Vote Gain", players[0]);
    const int hand = handSize(players[0]);
    const int library = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << gapsOf(game);
    ASSERT_NE(game->getPendingResolve(), nullptr) << gapsOf(game);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards) << "the search is asked first";
    GameEventStorage searched;
    ASSERT_EQ(answerIndex(game, 0, searched), Response::RespOk) << gapsOf(game);
    EXPECT_EQ(handSize(players[0]), hand + 1);
    for (Server_Player *each : players) {
        EXPECT_EQ(each->getLifeTotal(), 40) << "the GainLife after the vote has not run yet";
    }
    for (int voter = 0; voter < 3; ++voter) {
        ASSERT_NE(game->getPendingResolve(), nullptr) << "voter " << voter << "; gaps " << gapsOf(game);
        EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickMode) << labelsOf(game->getPendingResolve());
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_EQ(pending->responderId, players[voter]->getPlayerId()) << "each player votes in turn order";
        ASSERT_TRUE(pending->paused && pending->paused->resume)
            << "voter " << voter << ": the vote is asked after a pause";
        const resolvepause::PauseResumeState &resume = *pending->paused->resume;
        EXPECT_EQ(resume.nextLinkIndex, 1);
        ASSERT_EQ(resume.links.size(), 3);
        EXPECT_EQ(resume.links.at(1).api, QStringLiteral("Vote"));
        EXPECT_EQ(resume.links.at(2).api, QStringLiteral("GainLife"));
        ASSERT_EQ(resume.lateLinks.size(), 1);
        EXPECT_EQ(resume.lateLinks.at(0).why, resolvesegment::LateLink::Why::VoteAfterQuestion);
        EXPECT_EQ(resume.lateLinks.at(0).chainIndex, 1);
        GameEventStorage voted;
        ASSERT_EQ(answerLabel(game, QStringLiteral("Up"), voted), Response::RespOk) << gapsOf(game);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr) << labelsOf(game->getPendingResolve());
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 3 + 1) << "Up's +3 and the GainLife's +1";
    EXPECT_EQ(players[1]->getLifeTotal(), 40 + 1) << "each player gains 1 after the vote";
    EXPECT_EQ(players[2]->getLifeTotal(), 40 + 1);

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library);
    for (Server_Player *each : players) {
        EXPECT_EQ(each->getLifeTotal(), 40);
    }
}

/// #4412: a chain that still can't pause (the loop's passes can pause themselves) is refused when it resolves, before
/// the search asks its question.
TEST_F(G6LateFollowupsTest, ANonPausableLateVoteChainIsRefusedBeforeTheSearchIsAsked)
{
    startGame();
    CAST(spell, "Test Each Scry Seek", players[0]);
    const int hand = handSize(players[0]);
    const int library = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk) << gapsOf(game);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no question is asked: " << labelsOf(game->getPendingResolve());
    EXPECT_NE(gapsOf(game).find("refused:resolve/Vote/vote:late:no-pause"), std::string::npos) << gapsOf(game);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library);
    for (Server_Player *each : players) {
        EXPECT_EQ(each->getLifeTotal(), 40);
    }
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(spell))
        << "the spell waits to be resolved by hand";
}

/// review-G6 (#4384): the pause at the late vote saves its record (resume->lateLinks) and the resume reads it back
/// (seg.lateLinks): the vote is expanded at the paused link and asked of every player, after the search. Undo of the
/// two segments puts everything back.
TEST_F(G6LateFollowupsTest, LateVoteRecordIsSavedWithThePauseAndReadBackByTheResume)
{
    startGame();
    CAST(spell, "Test Seek Vote", players[0]);
    const int hand = handSize(players[0]);
    const int library = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << gapsOf(game);
    ASSERT_NE(game->getPendingResolve(), nullptr) << gapsOf(game);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards) << "the search is asked first";
    GameEventStorage searched;
    ASSERT_EQ(answerIndex(game, 0, searched), Response::RespOk) << gapsOf(game);
    EXPECT_EQ(handSize(players[0]), hand + 1) << "the search ran before the pause";

    for (int voter = 0; voter < 3; ++voter) {
        ASSERT_NE(game->getPendingResolve(), nullptr) << "voter " << voter << "; gaps " << gapsOf(game);
        EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickMode) << labelsOf(game->getPendingResolve());
        const PendingResolve *pending = game->getPendingResolve();
        EXPECT_EQ(pending->responderId, players[voter]->getPlayerId()) << "each player votes in turn order";
        // The saved record the resume reads back: one VoteAfterQuestion record at the vote's link (index 1, after the
        // search at 0), which is where the resume picks up.
        ASSERT_TRUE(pending->paused && pending->paused->resume)
            << "voter " << voter << ": the vote is asked after a pause";
        const resolvepause::PauseResumeState &resume = *pending->paused->resume;
        EXPECT_EQ(resume.nextLinkIndex, 1);
        ASSERT_EQ(resume.links.size(), 2);
        EXPECT_EQ(resume.links.at(1).api, QStringLiteral("Vote"));
        ASSERT_EQ(resume.lateLinks.size(), 1);
        EXPECT_EQ(resume.lateLinks.at(0).why, resolvesegment::LateLink::Why::VoteAfterQuestion);
        EXPECT_EQ(resume.lateLinks.at(0).chainIndex, 1);
        GameEventStorage voted;
        ASSERT_EQ(answerLabel(game, QStringLiteral("Up"), voted), Response::RespOk) << gapsOf(game);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr) << labelsOf(game->getPendingResolve());
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 3) << "Up wins the vote: its link runs once";

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), library);
    for (Server_Player *each : players) {
        EXPECT_EQ(each->getLifeTotal(), 40);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

/// review-G6 (#4413): Discard Mode$ LookYouChoose and Mode$ RevealTgtChoose are supported without a Defined$ (the
/// affected player is the target); asks_at_resolve_test pins RevealTgtChoose only with a Defined$ You.
TEST_F(G6LateFollowupsTest, ChosenDiscardModesWithoutDefinedAreSupported)
{
    auto ability = [&](const char *name) {
        rules::AbilitySupport none;
        const auto found = server.library.find(QString::fromLatin1(name));
        if (!found || found.script->faces.isEmpty()) {
            none.reasons = QStringList{QStringLiteral("no script")};
            return none;
        }
        const rules::FaceSupport support = rules::checkSupport(found.script->faces[0]);
        if (support.abilities.isEmpty()) {
            none.reasons = QStringList{QStringLiteral("no ability")};
            return none;
        }
        return support.abilities.at(0);
    };
    const rules::AbilitySupport look = ability("Test Look Discard");
    EXPECT_TRUE(look.reasons.isEmpty()) << look.reasons.join(' ').toStdString();
    EXPECT_TRUE(look.supported);
    const rules::AbilitySupport reveal = ability("Test Reveal Discard");
    EXPECT_TRUE(reveal.reasons.isEmpty()) << reveal.reasons.join(' ').toStdString();
    EXPECT_TRUE(reveal.supported);
}

} // namespace
