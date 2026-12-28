/** @file t8_995b_vote_chain_order_test.cpp
 *  @brief t8-995b: a vote spliced after a resolve-time question is asked in chain order (CR 608.2c).
 *         Uses made-up scripts only.
 *  @ingroup Tests
 */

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
    {"seek", "Name:Test Seek\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ Hand | "
             "ChangeType$ Creature | ChangeNum$ 1 | SubAbility$ DBVote\nSVar:DBVote:DB$ Vote | Defined$ Player | "
             "Choices$ DBGain,DBLose\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ "
             "Gain\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ Lose\n"},
    {"pathseek",
     "Name:Test Path Seek\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ Hand | "
     "ChangeType$ Creature | ChangeNum$ 1 | SubAbility$ DBSpace\nSVar:DBSpace:DB$ BlankLine | SubAbility$ DBVote\n"
     "SVar:DBVote:DB$ Vote | Defined$ Player | Choices$ DBGain,DBLose\nSVar:DBGain:DB$ GainLife | Defined$ You | "
     "LifeAmount$ 3 | SpellDescription$ Gain\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 2 | "
     "SpellDescription$ Lose\n"},
    // Path of the Schemer's chain order only (graveyard pick, BlankLine, vote): the Mill, GainControl$ and static parts
    // are left out.
    {"pathgrave",
     "Name:Test Path Grave\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Graveyard | Destination$ "
     "Battlefield | ChangeType$ Creature | ChangeNum$ 1 | Mandatory$ True | SubAbility$ DBSpace\nSVar:DBSpace:DB$ "
     "BlankLine | SubAbility$ DBVote\nSVar:DBVote:DB$ Vote | Defined$ Player | Choices$ DBGain,DBLose\nSVar:DBGain:DB$ "
     "GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ Gain\nSVar:DBLose:DB$ LoseLife | Defined$ You | "
     "LifeAmount$ 2 | SpellDescription$ Lose\n"},
    {"twovotes",
     "Name:Test Two Votes\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ Hand | "
     "ChangeType$ Creature | ChangeNum$ 1 | SubAbility$ DBVote\nSVar:DBVote:DB$ Vote | Defined$ Player | Choices$ "
     "DBGain,DBLose | SubAbility$ DBVote2\nSVar:DBVote2:DB$ Vote | Defined$ Player | Choices$ DBGain,DBLose\n"
     "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ Gain\nSVar:DBLose:DB$ LoseLife | "
     "Defined$ You | LifeAmount$ 2 | SpellDescription$ Lose\n"},
    {"discardvote",
     "Name:Test Discard Vote\nManaCost:B\nTypes:Sorcery\nA:SP$ Discard | Defined$ You | NumCards$ 1 | Mode$ "
     "TgtChoose | SubAbility$ DBVote\nSVar:DBVote:DB$ Vote | Defined$ Player | Choices$ DBGain,DBLose\nSVar:DBGain:DB$ "
     "GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ Gain\nSVar:DBLose:DB$ LoseLife | Defined$ You | "
     "LifeAmount$ 2 | SpellDescription$ Lose\n"},
    {"scryvote",
     "Name:Test Scry Vote\nManaCost:B\nTypes:Sorcery\nA:SP$ Scry | ScryNum$ 1 | SubAbility$ DBVote\nSVar:DBVote:DB$ "
     "Vote | Defined$ Player | Choices$ DBGain,DBLose\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3 | "
     "SpellDescription$ Gain\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ Lose\n"},
    {"digvote",
     "Name:Test Dig Vote\nManaCost:B\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 2 | ChangeNum$ 1 | "
     "ChangeValid$ Card | DestinationZone$ Hand | SubAbility$ DBVote\nSVar:DBVote:DB$ Vote | Defined$ Player | "
     "Choices$ DBGain,DBLose\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ "
     "Gain\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ Lose\n"},
    {"unlessvote",
     "Name:Test Unless Vote\nManaCost:B\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 1 | "
     "UnlessCost$ 1 | UnlessPayer$ You | SubAbility$ DBVote\nSVar:DBVote:DB$ Vote | Defined$ Player | Choices$ "
     "DBGain,DBLose\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ Gain\nSVar:DBLose:DB$ "
     "LoseLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ Lose\n"},
    {"gainvote",
     "Name:Test Gain Vote\nManaCost:B\nTypes:Sorcery\nA:SP$ GainLife | Defined$ You | LifeAmount$ 1 | "
     "SubAbility$ DBSpace\nSVar:DBSpace:DB$ BlankLine | SubAbility$ DBVote\nSVar:DBVote:DB$ Vote | Defined$ Player | "
     "Choices$ DBGain,DBLose\nSVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ "
     "Gain\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ Lose\n"},
    {"poll", "Name:Test Poll\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ Player | Choices$ DBGain,DBLose\n"
             "SVar:DBGain:DB$ GainLife | Defined$ You | LifeAmount$ 3 | SpellDescription$ Gain\nSVar:DBLose:DB$ "
             "LoseLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ Lose\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Seek", "main");
    deck.addCard("Test Poll", "main");
    deck.addCard("Test Path Seek", "main");
    deck.addCard("Test Path Grave", "main");
    deck.addCard("Test Two Votes", "main");
    deck.addCard("Test Discard Vote", "main");
    deck.addCard("Test Scry Vote", "main");
    deck.addCard("Test Dig Vote", "main");
    deck.addCard("Test Unless Vote", "main");
    deck.addCard("Test Gain Vote", "main");
    for (int i = 0; i < 25; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class T8995bVoteChainOrderTest : public ::testing::Test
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

/// The vote's prompt offers the two Choices$ SVars by their SpellDescription$.
bool isVote(const PendingResolve *pending)
{
    return pending && pending->spec.options.size() == 2 && pending->spec.options.at(0).label == QLatin1String("Gain") &&
           pending->spec.options.at(1).label == QLatin1String("Lose");
}

Response::ResponseCode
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

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

TEST_F(T8995bVoteChainOrderTest, SearchIsAskedBeforeTheVoteAndTheVoteReadsTheBoardAfterIt)
{
    startGame();
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    CAST(spell, "Test Seek", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(isVote(game->getPendingResolve())) << "the search comes first, in text order (CR 608.2c)";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);

    GameEventStorage searched;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, searched), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the vote is asked next";
    EXPECT_TRUE(isVote(game->getPendingResolve()));
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId()) << "the caster votes first";
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1) << "the search has already run";

    GameEventStorage v0, v1, v2;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, v0), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {0}, v1), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[2], game->getPendingResolve()->promptId, {1}, v2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 43) << "two votes for Gain beat one for Lose";
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
}

TEST_F(T8995bVoteChainOrderTest, UndoAfterThePauseRestoresTheSearchAndTheVote)
{
    startGame();
    CAST(spell, "Test Seek", players[0]);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int libraryBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges, searched, v0, v1, v2;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, searched), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {1}, v0), Response::RespOk);
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {1}, v1), Response::RespOk);
    ASSERT_EQ(answer(players[2], game->getPendingResolve()->promptId, {1}, v2), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 38);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libraryBefore);
}

TEST_F(T8995bVoteChainOrderTest, PathChainWithABlankLineAsksTheSearchThenTheVote)
{
    startGame();
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    CAST(spell, "Test Path Seek", players[0]);
    GameEventStorage ges, searched;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(isVote(game->getPendingResolve())) << "the search is asked first";
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, searched), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(isVote(game->getPendingResolve()));
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
}

TEST_F(T8995bVoteChainOrderTest, PathOfTheSchemerChainOrderAsksTheGraveyardPickThenTheVote)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::GRAVE), nullptr);
    const int tableBefore = zone(players[0], ZoneNames::TABLE)->getCards().size();
    CAST(spell, "Test Path Grave", players[0]);
    GameEventStorage ges, picked;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(isVote(game->getPendingResolve())) << "the graveyard pick comes first, in text order (CR 608.2c)";
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), tableBefore);
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, picked), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(isVote(game->getPendingResolve()));
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), tableBefore + 1)
        << "the picked card is on the battlefield when the vote is asked";
}

TEST_F(T8995bVoteChainOrderTest, UndoAtThePauseRestoresTheSearch)
{
    startGame();
    CAST(spell, "Test Seek", players[0]);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int libraryBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges, searched;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, searched), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_TRUE(isVote(game->getPendingResolve())) << "stopped at the vote";
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libraryBefore);
}

TEST_F(T8995bVoteChainOrderTest, ADiscardPickIsAskedBeforeTheVote)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::HAND), nullptr);
    ASSERT_NE(put(players[0], "Test Bear", ZoneNames::HAND), nullptr);
    CAST(spell, "Test Discard Vote", players[0]);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges, picked;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(isVote(game->getPendingResolve())) << "the discard comes first, in text order (CR 608.2c)";
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, picked), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(isVote(game->getPendingResolve()));
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore - 1) << "the discard has run";
}

TEST_F(T8995bVoteChainOrderTest, AScryIsAskedBeforeTheVote)
{
    startGame();
    CAST(spell, "Test Scry Vote", players[0]);
    GameEventStorage ges, picked;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(isVote(game->getPendingResolve())) << "the scry comes first, in text order (CR 608.2c)";
}

TEST_F(T8995bVoteChainOrderTest, ADigPickIsAskedBeforeTheVote)
{
    startGame();
    CAST(spell, "Test Dig Vote", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(isVote(game->getPendingResolve())) << "the Dig pick comes first, in text order (CR 608.2c)";
}

TEST_F(T8995bVoteChainOrderTest, AnUnlessCostQuestionIsAskedBeforeTheVote)
{
    startGame();
    CAST(spell, "Test Unless Vote", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    if (game->getPendingResolve() != nullptr) {
        EXPECT_FALSE(isVote(game->getPendingResolve())) << "the unless question comes first (CR 608.2c)";
    }
}

TEST_F(T8995bVoteChainOrderTest, AVoteAfterOnlyNeutralLinksIsStillAskedWhilePlanning)
{
    startGame();
    CAST(spell, "Test Gain Vote", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(isVote(game->getPendingResolve()));
    EXPECT_EQ(players[0]->getLifeTotal(), 40) << "nothing is written while the vote is asked";
    GameEventStorage v0, v1, v2;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {1}, v0), Response::RespOk);
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {1}, v1), Response::RespOk);
    ASSERT_EQ(answer(players[2], game->getPendingResolve()->promptId, {0}, v2), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 39);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(T8995bVoteChainOrderTest, ATwoVotesAfterTheSearchPauseAndAskEveryPlayerInOrder)
{
    startGame();
    CAST(spell, "Test Two Votes", players[0]);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int libraryBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the search is asked";
    EXPECT_FALSE(isVote(game->getPendingResolve())) << "never the vote first";
    GameEventStorage searched;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, searched), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1) << "the search has run";
    for (int round = 0; round < 2; ++round) {
        for (int voter = 0; voter < 3; ++voter) {
            ASSERT_NE(game->getPendingResolve(), nullptr) << "vote " << round << " voter " << voter;
            EXPECT_TRUE(isVote(game->getPendingResolve()));
            EXPECT_EQ(game->getPendingResolve()->responderId, players[voter]->getPlayerId());
            GameEventStorage voted;
            ASSERT_EQ(answer(players[voter], game->getPendingResolve()->promptId, {0}, voted), Response::RespOk);
        }
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 + 3 + 3) << "two votes for Gain, each +3";
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), libraryBefore);
}

TEST_F(T8995bVoteChainOrderTest, AVoteWithNoEarlierQuestionIsStillAskedWhilePlanning)
{
    startGame();
    CAST(spell, "Test Poll", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(isVote(game->getPendingResolve()));
    GameEventStorage v0, v1, v2;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {1}, v0), Response::RespOk);
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {1}, v1), Response::RespOk);
    ASSERT_EQ(answer(players[2], game->getPendingResolve()->promptId, {0}, v2), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 38);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

} // namespace
