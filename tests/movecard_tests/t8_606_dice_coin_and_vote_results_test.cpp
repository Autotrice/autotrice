/** @file t8_606_dice_coin_and_vote_results_test.cpp
 *  @brief T8-606: dice, coin and vote results: a card vote that remembers every voted card with its count
 *         (RememberVotedObjects$), one roll per player (RememberHighestPlayer$) and one flip per player
 *         (RememberResult$). Scripts are made up from the real cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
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

using rules::ScriptAbility;

/// Every blocking reason of the first face of @p text, the way the coverage dump collects them.
QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return {QStringLiteral("unparsed")};
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    reasons.removeDuplicates();
    return reasons;
}

/// @p vote as the spell link of a made-up sorcery.
QStringList voteReasons(const QString &vote)
{
    return faceReasons(QStringLiteral("Name:Test Vote\nTypes:Sorcery\nA:SP$ %1\n").arg(vote));
}

// ---- server side: the card vote --------------------------------------------------------------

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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"elftoken", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    {"trap", "Name:Test Trap\nManaCost:2 U\nTypes:Instant\n"
             "A:SP$ Vote | Defined$ Player | Secretly$ True | StoreVoteNum$ True | VoteCard$ Creature.YouDontCtrl | "
             "RememberVotedObjects$ True | SubAbility$ DBRepeatStun\n"
             "SVar:DBRepeatStun:DB$ RepeatEach | UseImprinted$ True | DefinedCards$ Remembered | RepeatSubAbility$ "
             "DBPutCounter | AmountFromVotes$ True | SubAbility$ DBCleanup\n"
             "SVar:DBPutCounter:DB$ PutCounter | Defined$ Imprinted | CounterType$ STUN | CounterNum$ Votes | "
             "SubAbility$ DBTap\n"
             "SVar:DBTap:DB$ Tap | Defined$ Imprinted\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"judgment", "Name:Test Judgment\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ Player | VoteCard$ Creature | "
                 "VoteSubAbility$ DBExile\nSVar:DBExile:DB$ ChangeZone | Defined$ Remembered | Origin$ Battlefield | "
                 "Destination$ Exile\n"},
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
    for (const char *name : {"Test Trap", "Test Judgment"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DiceCoinVoteTest : public ::testing::Test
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

    static QString zoneOf(const Server_Card *card)
    {
        return card && card->getZone() ? card->getZone()->getName() : QString();
    }

    /// Casts @p name from @p player's hand onto the stack.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        return put(player, name, ZoneNames::STACK);
    }

    /// The number of options a prompt carried.
    static int optionCount(const Event_PromptRequest &request)
    {
        return request.has_prompt() ? request.prompt().options_size() : 0;
    }
};

/// The `kind` of the stun counter the Trap script puts.
int stunOf(const Server_Card *card)
{
    return card->getCounter(Server_Card::canonicalCounterId(QStringLiteral("stun")));
}

// ---- rules side ------------------------------------------------------------------------------------------

TEST(T8_606Rules, TrapTheTrespassersShapeIsSupported)
{
    const QString trap = QString::fromLatin1(kScripts[3][1]);
    EXPECT_EQ(faceReasons(trap), QStringList{});
}

TEST(T8_606Rules, VotedObjectsAreOnlyReadWithACardVoteThatStoresCounts)
{
    const auto reasons = [](const QString &vote) {
        return faceReasons(QStringLiteral("Name:T\nTypes:Instant\nA:SP$ %1\n").arg(vote));
    };
    EXPECT_FALSE(reasons(QStringLiteral("Vote | Defined$ Player | VoteCard$ Creature | RememberVotedObjects$ True | "
                                        "StoreVoteNum$ True | SubAbility$ X"))
                     .contains(QStringLiteral("param:Vote.RememberVotedObjects")));
    // Without the counts, or without a card pool, nothing reads the remembered objects.
    EXPECT_TRUE(reasons(QStringLiteral("Vote | Defined$ Player | VoteCard$ Creature | RememberVotedObjects$ True"))
                    .contains(QStringLiteral("param:Vote.RememberVotedObjects")));
    EXPECT_TRUE(reasons(QStringLiteral("Vote | Defined$ Player | Choices$ A,B | RememberVotedObjects$ True"))
                    .contains(QStringLiteral("param:Vote.RememberVotedObjects")));
    // StoreVoteNum with a card vote and nothing remembered stays manual (t8-174).
    EXPECT_FALSE(reasons(QStringLiteral("Vote | Defined$ Player | VoteCard$ Creature | StoreVoteNum$ True")).isEmpty());
}

TEST(T8_606Rules, AmountFromVotesNeedsAVoteThatRememberedItsObjects)
{
    const QString head = QStringLiteral("Name:T\nTypes:Instant\nA:SP$ %1\n");
    const QString loop = QStringLiteral("SVar:R:DB$ RepeatEach | UseImprinted$ True | DefinedCards$ Remembered | "
                                        "RepeatSubAbility$ P | AmountFromVotes$ True\n"
                                        "SVar:P:DB$ PutCounter | Defined$ Imprinted | CounterType$ STUN | "
                                        "CounterNum$ Votes\n");
    EXPECT_FALSE(faceReasons(head.arg(QStringLiteral("Draw | SubAbility$ R")) + loop).isEmpty());
    EXPECT_FALSE(
        faceReasons(head.arg(QStringLiteral("Vote | Defined$ Player | VoteCard$ Creature | SubAbility$ R")) + loop)
            .isEmpty());
}

// ---- server side: Trap the Trespassers ---------------------------------------------------------------------

TEST_F(DiceCoinVoteTest, EveryVotedCreatureGetsItsVoteCountInStunCountersAndTaps)
{
    startGame();
    Server_Card *first = put(players[1], "Test Bear");
    Server_Card *second = put(players[1], "Test Bear");
    Server_Card *unvoted = put(players[1], "Test Bear");
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    ASSERT_NE(unvoted, nullptr);
    Server_Card *spell = cast(players[0], "Test Trap");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(optionCount(requestOf(ges)), 3) << "the pool is the creatures the caster doesn't control";
    GameEventStorage a1;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a1), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage a2;
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, a2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    // Two votes for the first creature: two counters. The creature with no vote is left alone.
    EXPECT_EQ(stunOf(first), 2);
    EXPECT_TRUE(first->getTapped());
    EXPECT_EQ(stunOf(unvoted), 0);
    EXPECT_FALSE(unvoted->getTapped());
    EXPECT_EQ(stunOf(second), 0);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(stunOf(first), 0) << "one undo takes every counter back";
    EXPECT_FALSE(first->getTapped());
}

TEST_F(DiceCoinVoteTest, SplitVotesGiveEachCreatureItsOwnCount)
{
    startGame();
    Server_Card *first = put(players[1], "Test Bear");
    Server_Card *second = put(players[1], "Test Bear");
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    Server_Card *spell = cast(players[0], "Test Trap");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage a1;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a1), Response::RespOk);
    GameEventStorage a2;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {1}, a2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(stunOf(first), 1);
    EXPECT_EQ(stunOf(second), 1);
    EXPECT_TRUE(first->getTapped());
    EXPECT_TRUE(second->getTapped());
}

TEST_F(DiceCoinVoteTest, NoCreaturesToVoteForResolvesWithNoPasses)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    ASSERT_NE(mine, nullptr);
    Server_Card *spell = cast(players[0], "Test Trap");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nobody has a creature to vote for, so nothing is asked";
    EXPECT_EQ(stunOf(mine), 0);
    EXPECT_FALSE(mine->getTapped());
    EXPECT_EQ(zoneOf(spell), QString(ZoneNames::GRAVE));
}

TEST_F(DiceCoinVoteTest, OnlyTheWinnersStillRunForAVoteThatDoesNotKeepEveryVote)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    Server_Card *spell = cast(players[0], "Test Judgment");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage a1;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, a1), Response::RespOk);
    GameEventStorage a2;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, a2), Response::RespOk);
    EXPECT_EQ(zoneOf(mine), QString(ZoneNames::EXILE));
    EXPECT_EQ(zoneOf(theirs), QString(ZoneNames::TABLE));
}

} // namespace
