/** @file t6_api_look_zone_small_test.cpp
 *  @brief Tests for the LookAt effect (second pass of t5b-api-look-zone-small): the named cards are shown to the
 *         caster alone in a private reveal, a face-down card with its face, and nothing moves or can be undone.
 *         Scripts are made-up cards.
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

#include <algorithm>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library; this standalone test defines it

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

class HighestRng : public RNG_Abstract
{
public:
    unsigned int rand(int, int max) override
    {
        return static_cast<unsigned int>(max);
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
    {"seer", "Name:Test Seer\nManaCost:U\nTypes:Creature Human Wizard\nPT:1/1\n"
             "A:SP$ LookAt | Defined$ Valid Card.faceDown\n"},
    {"recall", "Name:Test Recall\nManaCost:U\nTypes:Sorcery\n"
               "A:SP$ Mill | NumCards$ 2 | Defined$ You | RememberMilled$ True | SubAbility$ DBLook\n"
               "SVar:DBLook:DB$ LookAt | Defined$ Remembered\n"},
    {"empty", "Name:Test Empty\nManaCost:U\nTypes:Sorcery\nA:SP$ LookAt | Defined$ Remembered\n"},
    {"tidy", "Name:Test Tidy\nManaCost:B\nTypes:Sorcery\n"
             "A:SP$ ReorderZone | Zone$ Graveyard | Defined$ You | Random$ True\n"},
    {"sort", "Name:Test Sort\nManaCost:B\nTypes:Sorcery\nA:SP$ ReorderZone | Zone$ Graveyard | Defined$ You\n"},
    {"gather", "Name:Test Gather\nManaCost:B\nTypes:Sorcery\n"
               "A:SP$ ChangeZoneAll | ChangeType$ Card.Bear | Origin$ Graveyard | Destination$ Library | "
               "LibraryPosition$ -1 | RandomOrder$ True\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const char *name : {"Test Seer", "Test Recall", "Test Empty", "Test Tidy", "Test Sort"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    deck.addCard("Test Gather", "main");
    return deck.writeToString_Native().toStdString();
}

/// The private reveals (Event_RevealCards) sent to @p recipient.
QList<Event_RevealCards> privateRevealsOf(const GameEventStorage &ges, int recipient)
{
    QList<Event_RevealCards> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_RevealCards::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToPrivate) &&
            item->getPrivatePlayerId() == recipient) {
            result.append(event.GetExtension(Event_RevealCards::ext));
        }
    }
    return result;
}

class LookZoneSmallTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || qstrcmp(from, to) == 0) {
                    continue;
                }
                const QList<Server_Card *> before = zone(player, to)->getCards();
                CardToMove move;
                move.set_card_id(index); // hidden zones address a card by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                for (Server_Card *card : zone(player, to)->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Resolves @p card from @p player's stack, keeping the events so the reveal can be inspected.
    Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        return player->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// The last prompt with options among @p ges' events.
    static Event_PromptRequest promptOf(const GameEventStorage &ges)
    {
        Event_PromptRequest request;
        bool found = false;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                const Event_PromptRequest candidate = event.GetExtension(Event_PromptRequest::ext);
                if (candidate.prompt().options_size() > 0) {
                    request = candidate;
                    found = true;
                }
            }
        }
        EXPECT_TRUE(found);
        return request;
    }

    /// Answers the pending prompt with @p picks (option indexes, in the order chosen).
    Response::ResponseCode
    answer(Server_Player *player, const Event_PromptRequest &request, const QList<int> &picks, GameEventStorage &ges)
    {
        Command_PromptResponse reply;
        reply.set_prompt_id(request.prompt().prompt_id());
        for (int pick : picks) {
            reply.add_option(pick);
        }
        return player->cmdPromptResponse(reply, rc, ges);
    }

    static QList<int> ids(Server_Player *player, const char *zoneName)
    {
        QList<int> result;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            result.append(card->getId());
        }
        return result;
    }
};

TEST_F(LookZoneSmallTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ LookAt | Defined$ Remembered")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ LookAt | Defined$ Valid Card.faceDown")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ LookAt | ValidTgts$ Creature.faceDown")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ LookAt | Bogus$ 1")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ LookAt | Defined$ Bogus")).isEmpty());

    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ ReorderZone | Zone$ Graveyard | Defined$ You | Random$ True")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ ReorderZone | Zone$ Library | Defined$ You")).isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ ReorderZone | Zone$ Graveyard | Defined$ Opponent")).isEmpty());

    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ UnlockDoor | Mode$ Unlock | ValidTgts$ Room.YouCtrl | TargetMin$ 0 | TargetMax$ 1")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ UnlockDoor | Mode$ LockOrUnlock | ValidTgts$ Room.YouCtrl | "
                                                    "SorcerySpeed$ True")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ UnlockDoor | Mode$ Unlock | Choices$ Room.YouCtrl")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ UnlockDoor | ValidTgts$ Room.YouCtrl")).isEmpty());
}

TEST_F(LookZoneSmallTest, AFaceDownPermanentIsShownToTheCasterAlone)
{
    startGame();
    Server_Card *hidden = place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(hidden, nullptr);
    hidden->setFaceDown(true);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], place(players[0], "Test Seer", ZoneNames::STACK), ges), Response::RespOk);
    const QList<Event_RevealCards> mine = privateRevealsOf(ges, players[0]->getPlayerId());
    ASSERT_EQ(mine.size(), 1);
    ASSERT_EQ(mine[0].cards_size(), 1);
    EXPECT_EQ(mine[0].cards(0).name(), "Test Bear");
    EXPECT_TRUE(privateRevealsOf(ges, players[1]->getPlayerId()).isEmpty());
    EXPECT_TRUE(privateRevealsOf(ges, players[2]->getPlayerId()).isEmpty());
    EXPECT_TRUE(hidden->getFaceDown()) << "a look changes nothing";
}

TEST_F(LookZoneSmallTest, RememberedCardsAreShown)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], place(players[0], "Test Recall", ZoneNames::STACK), ges), Response::RespOk);
    const QList<Event_RevealCards> mine = privateRevealsOf(ges, players[0]->getPlayerId());
    ASSERT_EQ(mine.size(), 1);
    EXPECT_EQ(mine[0].cards_size(), 2);
    EXPECT_TRUE(privateRevealsOf(ges, players[1]->getPlayerId()).isEmpty());
}

TEST_F(LookZoneSmallTest, NothingRememberedShowsNothingAndIsFine)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], place(players[0], "Test Empty", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_TRUE(privateRevealsOf(ges, players[0]->getPlayerId()).isEmpty());
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
}

TEST_F(LookZoneSmallTest, ChosenReorderFollowsTheAnswerAndUndoes)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        place(players[0], "Test Bear", ZoneNames::GRAVE);
    }
    const QList<int> before = ids(players[0], ZoneNames::GRAVE);
    ASSERT_EQ(before.size(), 3);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], place(players[0], "Test Sort", ZoneNames::STACK), ges), Response::RespOk);
    const Event_PromptRequest request = promptOf(ges);
    QList<int> expected = before;
    std::reverse(expected.begin(), expected.end());
    QList<int> reversed;
    for (int id : expected) {
        for (int i = 0; i < request.prompt().options_size(); ++i) {
            if (request.prompt().options(i).card_id() == id) {
                reversed.append(i);
            }
        }
    }
    ASSERT_EQ(reversed.size(), before.size());
    GameEventStorage next;
    ASSERT_EQ(answer(players[0], request, reversed, next), Response::RespOk);
    QList<int> after;
    for (int id : ids(players[0], ZoneNames::GRAVE)) {
        if (before.contains(id)) {
            after.append(id); // the resolved sorcery itself is in the graveyard too
        }
    }
    EXPECT_EQ(after, expected) << "the first card picked is on top";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    QList<int> restored;
    for (int id : ids(players[0], ZoneNames::GRAVE)) {
        if (before.contains(id)) {
            restored.append(id);
        }
    }
    EXPECT_EQ(restored, before);
}

TEST_F(LookZoneSmallTest, RandomReorderKeepsEveryCardAndUndoRestoresTheOrder)
{
    startGame();
    for (int i = 0; i < 6; ++i) {
        place(players[0], "Test Bear", ZoneNames::GRAVE);
    }
    const QList<int> before = ids(players[0], ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], place(players[0], "Test Tidy", ZoneNames::STACK), ges), Response::RespOk);
    QList<int> after;
    for (int id : ids(players[0], ZoneNames::GRAVE)) {
        if (before.contains(id)) {
            after.append(id); // the resolved sorcery itself is in the graveyard too
        }
    }
    QList<int> sortedAfter = after;
    QList<int> sortedBefore = before;
    std::sort(sortedAfter.begin(), sortedAfter.end());
    std::sort(sortedBefore.begin(), sortedBefore.end());
    EXPECT_EQ(sortedAfter, sortedBefore) << "a reorder moves no card";
    if (after != before) {
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        QList<int> restored;
        for (int id : ids(players[0], ZoneNames::GRAVE)) {
            if (before.contains(id)) {
                restored.append(id);
            }
        }
        EXPECT_EQ(restored, before);
    }
}

// CR 701.20 / 706: the random order comes from the server RNG (so a seeded or scripted RNG fixes it), not from a
// separate global generator. A top-end RNG makes the Fisher-Yates order exact: the last card moves to the front.
TEST_F(LookZoneSmallTest, RandomReorderDrawsFromTheServerRng)
{
    HighestRng highest;
    rng = &highest;
    startGame();
    for (int i = 0; i < 6; ++i) {
        place(players[0], "Test Bear", ZoneNames::GRAVE);
    }
    const QList<int> before = ids(players[0], ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], place(players[0], "Test Tidy", ZoneNames::STACK), ges), Response::RespOk);
    QList<int> after;
    for (int id : ids(players[0], ZoneNames::GRAVE)) {
        if (before.contains(id)) {
            after.append(id);
        }
    }
    const QList<int> expected{before[5], before[0], before[1], before[2], before[3], before[4]};
    EXPECT_EQ(after, expected);
}

// CR 701.20 / 706: "put them on the bottom in a random order" draws from the server RNG, not a global generator.
// With a top-end RNG the bottom order is exact and repeatable (a global generator would vary run to run).
TEST_F(LookZoneSmallTest, BottomInRandomOrderDrawsFromTheServerRng)
{
    HighestRng highest;
    rng = &highest;
    startGame();
    QList<int> moved;
    for (int i = 0; i < 3; ++i) {
        moved.append(place(players[0], "Test Bear", ZoneNames::GRAVE)->getId());
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], place(players[0], "Test Gather", ZoneNames::STACK), ges), Response::RespOk);
    const QList<int> library = ids(players[0], ZoneNames::DECK);
    ASSERT_GE(library.size(), 3);
    EXPECT_EQ(library.mid(library.size() - 3), (QList<int>{moved[0], moved[2], moved[1]}));
}

TEST_F(LookZoneSmallTest, AnEmptyZoneNeedsNoReorder)
{
    startGame();
    // No graveyard card: the effect does nothing and there is nothing to undo.
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], place(players[0], "Test Tidy", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(ids(players[0], ZoneNames::GRAVE).size(), 1) << "only the resolved sorcery itself";
}

} // namespace
