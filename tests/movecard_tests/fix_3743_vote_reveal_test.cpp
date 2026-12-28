/** @file fix_3743_vote_reveal_test.cpp
 *  @brief #3743: once every vote is in, the table is told who voted for what, for Choices$, VoteCard$ and VotePlayer$,
 *         in secret and open votes. A secret vote shows nothing before the last vote. Scripts are made up.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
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
#include <libcockatrice/protocol/pb/event_game_say.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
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
    {"elf", "Name:Test Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    {"secretchoices", "Name:Test Secret Choices\nManaCost:B\nTypes:Sorcery\n"
                      "A:SP$ Vote | Defined$ Player | Choices$ DBGain,DBLose | Secretly$ True\n"
                      "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SpellDescription$ Gain\n"
                      "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1 | SpellDescription$ Lose\n"},
    {"openchoices", "Name:Test Open Choices\nManaCost:B\nTypes:Sorcery\n"
                    "A:SP$ Vote | Defined$ Player | Choices$ DBGain,DBLose\n"
                    "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SpellDescription$ Gain\n"
                    "SVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 1 | SpellDescription$ Lose\n"},
    {"secretcards", "Name:Test Secret Cards\nManaCost:B\nTypes:Sorcery\n"
                    "A:SP$ Vote | Defined$ Player | VoteCard$ Creature | Secretly$ True | VoteSubAbility$ DBGain\n"
                    "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"opencards", "Name:Test Open Cards\nManaCost:B\nTypes:Sorcery\n"
                  "A:SP$ Vote | Defined$ Player | VoteCard$ Creature | VoteSubAbility$ DBGain\n"
                  "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"secretpeople", "Name:Test Secret People\nManaCost:B\nTypes:Sorcery\n"
                     "A:SP$ Vote | Defined$ Player | VotePlayer$ Player | Secretly$ True | VoteSubAbility$ DBGain\n"
                     "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"openpeople", "Name:Test Open People\nManaCost:B\nTypes:Sorcery\n"
                   "A:SP$ Vote | Defined$ Player | VotePlayer$ Player | VoteSubAbility$ DBGain\n"
                   "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Secret Choices", "Test Open Choices", "Test Secret Cards", "Test Open Cards",
                             "Test Secret People", "Test Open People"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Elf", "main");
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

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

QStringList said(const GameEventStorage &ges)
{
    QStringList messages;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameSay::ext)) {
            messages.append(QString::fromStdString(event.GetExtension(Event_GameSay::ext).message()));
        }
    }
    return messages;
}

int optionOf(const PendingResolve *pending, const QString &label)
{
    if (!pending) {
        ADD_FAILURE() << "no pending resolve";
        return -1;
    }
    for (int i = 0; i < pending->spec.options.size(); ++i) {
        if (pending->spec.options.at(i).label == label) {
            return i;
        }
    }
    ADD_FAILURE() << "no option " << label.toStdString() << " in \"" << pending->spec.text.toStdString() << "\"";
    return -1;
}

QString promptText(const Event_PromptRequest &request)
{
    return request.has_prompt() ? QString::fromStdString(request.prompt().text()) : QString();
}

class VoteRevealTest : public ::testing::Test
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
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

TEST_F(VoteRevealTest, SecretChoicesVoteShowsNothingUntilTheLastVoteThenRevealsAll)
{
    startGame();
    CAST(spell, "Test Secret Choices", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage a1;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {1u}, a1), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const Event_PromptRequest second = requestOf(a1);
    ASSERT_TRUE(second.has_prompt());
    EXPECT_EQ(promptText(second).indexOf("votes so far"), -1) << "secret voting hides the earlier votes";
    EXPECT_TRUE(said(a1).isEmpty()) << "nothing is revealed before the last vote";
    GameEventStorage a2;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0u}, a2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(said(a2), QStringList{QStringLiteral("Test Secret Choices: the votes are A: Lose, B: Gain.")});
}

TEST_F(VoteRevealTest, OpenChoicesVoteShowsVotesSoFarAndRevealsTheLastVote)
{
    startGame();
    CAST(spell, "Test Open Choices", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage a1;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0u}, a1), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const Event_PromptRequest second = requestOf(a1);
    ASSERT_TRUE(second.has_prompt());
    EXPECT_NE(promptText(second).indexOf("votes so far: A: Gain"), -1) << "open voting shows the earlier votes";
    EXPECT_TRUE(said(a1).isEmpty());
    GameEventStorage a2;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {1u}, a2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(said(a2), QStringList{QStringLiteral("Test Open Choices: the votes are A: Gain, B: Lose.")});
}

TEST_F(VoteRevealTest, SecretCardsVoteShowsNothingUntilTheLastVoteThenRevealsAll)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    ASSERT_NE(put(players[1], "Test Elf"), nullptr);
    CAST(spell, "Test Secret Cards", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const int bear = optionOf(game->getPendingResolve(), QStringLiteral("Test Bear"));
    ASSERT_GE(bear, 0);
    GameEventStorage a1;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {unsigned(bear)}, a1), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const Event_PromptRequest second = requestOf(a1);
    ASSERT_TRUE(second.has_prompt());
    EXPECT_EQ(promptText(second).indexOf("votes so far"), -1) << "secret voting hides the earlier votes";
    EXPECT_EQ(promptText(second).indexOf("Test Bear"), -1) << "the card an earlier voter chose stays hidden";
    EXPECT_TRUE(said(a1).isEmpty()) << "nothing is revealed before the last vote";
    const int elf = optionOf(game->getPendingResolve(), QStringLiteral("Test Elf"));
    ASSERT_GE(elf, 0);
    GameEventStorage a2;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {unsigned(elf)}, a2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(said(a2), QStringList{QStringLiteral("Test Secret Cards: the votes are A: Test Bear, B: Test Elf.")});
}

TEST_F(VoteRevealTest, OpenCardsVoteShowsVotesSoFarAndRevealsTheLastVote)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bear"), nullptr);
    ASSERT_NE(put(players[1], "Test Elf"), nullptr);
    CAST(spell, "Test Open Cards", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const int bear = optionOf(game->getPendingResolve(), QStringLiteral("Test Bear"));
    ASSERT_GE(bear, 0);
    GameEventStorage a1;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {unsigned(bear)}, a1), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const Event_PromptRequest second = requestOf(a1);
    ASSERT_TRUE(second.has_prompt());
    EXPECT_NE(promptText(second).indexOf("votes so far: A: Test Bear"), -1) << "open voting shows the earlier votes";
    EXPECT_TRUE(said(a1).isEmpty());
    const int elf = optionOf(game->getPendingResolve(), QStringLiteral("Test Elf"));
    ASSERT_GE(elf, 0);
    GameEventStorage a2;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {unsigned(elf)}, a2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(said(a2), QStringList{QStringLiteral("Test Open Cards: the votes are A: Test Bear, B: Test Elf.")});
}

TEST_F(VoteRevealTest, SecretPlayersVoteShowsNothingUntilTheLastVoteThenRevealsAll)
{
    startGame();
    CAST(spell, "Test Secret People", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const int b = optionOf(game->getPendingResolve(), QStringLiteral("B"));
    ASSERT_GE(b, 0);
    GameEventStorage a1;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {unsigned(b)}, a1), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const Event_PromptRequest second = requestOf(a1);
    ASSERT_TRUE(second.has_prompt());
    EXPECT_EQ(promptText(second).indexOf("votes so far"), -1) << "secret voting hides the earlier votes";
    EXPECT_EQ(promptText(second).indexOf("A: B"), -1) << "the player an earlier voter chose stays hidden";
    EXPECT_TRUE(said(a1).isEmpty()) << "nothing is revealed before the last vote";
    const int a = optionOf(game->getPendingResolve(), QStringLiteral("A"));
    ASSERT_GE(a, 0);
    GameEventStorage a2;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {unsigned(a)}, a2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(said(a2), QStringList{QStringLiteral("Test Secret People: the votes are A: B, B: A.")});
}

TEST_F(VoteRevealTest, OpenPlayersVoteShowsVotesSoFarAndRevealsTheLastVote)
{
    startGame();
    CAST(spell, "Test Open People", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const int b = optionOf(game->getPendingResolve(), QStringLiteral("B"));
    ASSERT_GE(b, 0);
    GameEventStorage a1;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {unsigned(b)}, a1), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const Event_PromptRequest second = requestOf(a1);
    ASSERT_TRUE(second.has_prompt());
    EXPECT_NE(promptText(second).indexOf("votes so far: A: B"), -1) << "open voting shows the earlier votes";
    EXPECT_TRUE(said(a1).isEmpty());
    const int a = optionOf(game->getPendingResolve(), QStringLiteral("A"));
    ASSERT_GE(a, 0);
    GameEventStorage a2;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {unsigned(a)}, a2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(said(a2), QStringList{QStringLiteral("Test Open People: the votes are A: B, B: A.")});
}

} // namespace
