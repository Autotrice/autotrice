/** @file t6u_choice_apis_b_test.cpp
 *  @brief Choice APIs, part B: TwoPiles' defaults (remembered cards, activator separator) and its remembered Zone$,
 *         and Vote's `VoteMessage$`, `EachVote$` and `VoteSubAbility$`. Made-up cards drive the mechanics; EachVote$
 *         also runs on the real Expropriate (#2255).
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{

/// Returns the lowest allowed value: a one-choice prompt takes its first option.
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
    // TwoPiles with neither DefinedCards$ nor Separator$: the remembered cards are separated, by the activator.
    {"pile_default",
     "Name:Test Pile Default\nManaCost:B\nTypes:Instant\nA:SP$ PeekAndReveal | PeekAmount$ 3 | RememberRevealed$ "
     "True | NoPeek$ True | SubAbility$ DBPiles\nSVar:DBPiles:DB$ TwoPiles | Defined$ You | ChosenPile$ DBHand | "
     "UnchosenPile$ DBGrave\nSVar:DBHand:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ "
     "Hand\nSVar:DBGrave:DB$ ChangeZone | Defined$ Remembered | Origin$ Library | Destination$ Graveyard\n"},
    // Zone$ names where the remembered cards are (the library here), not only a targeted pile's zone.
    {"pile_zone",
     "Name:Test Pile Zone\nManaCost:B\nTypes:Instant\nA:SP$ PeekAndReveal | PeekAmount$ 2 | RememberRevealed$ "
     "True | NoPeek$ True | SubAbility$ DBPiles\nSVar:DBPiles:DB$ TwoPiles | Defined$ You | DefinedCards$ "
     "Remembered | Zone$ Library | ChosenPile$ DBHand | UnchosenPile$ DBGrave\nSVar:DBHand:DB$ ChangeZone | Defined$ "
     "Remembered | Origin$ Library | Destination$ Hand\nSVar:DBGrave:DB$ ChangeZone | Defined$ Remembered | Origin$ "
     "Library | Destination$ Graveyard\n"},
    {"vote_msg",
     "Name:Test Vote Message\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ Player | Choices$ VGain,VLose | "
     "VoteMessage$ Pick a side\nSVar:VGain:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SpellDescription$ "
     "Gain\nSVar:VLose:DB$ GainLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ Lose\n"},
    {"vote_each",
     "Name:Test Vote Each\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ Player | Choices$ VGain,VLose | "
     "EachVote$ True\nSVar:VGain:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SpellDescription$ Gain\nSVar:VLose:DB$ "
     "GainLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ Lose\n"},
    {"vote_each_bad",
     "Name:Test Vote Each Bad\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ Player | Choices$ VGain,VLose | "
     "EachVote$ Maybe\nSVar:VGain:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SpellDescription$ Gain\nSVar:VLose:DB$ "
     "GainLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ Lose\n"},
    {"expropriate",
     "Name:Test Sorcery Alpha\nManaCost:7 U U\nTypes:Sorcery\nA:SP$ Vote | Defined$ Player | Choices$ DBTime,DBMoney | "
     "EachVote$ True | SubAbility$ DBChange | SpellDescription$ Council's dilemma\nSVar:DBTime:DB$ AddTurn | "
     "Defined$ You | NumTurns$ 1 | SpellDescription$ Time\nSVar:DBMoney:DB$ ChooseCard | Defined$ You | Choices$ "
     "Permanent.RememberedPlayerOwn | Mandatory$ True | SubAbility$ DBControl | SpellDescription$ Money\n"
     "SVar:DBControl:DB$ GainControl | Defined$ ChosenCard | NewController$ You\nSVar:DBChange:DB$ ChangeZone | "
     "Origin$ Stack | Destination$ Exile | StackDescription$ None\n"},
    // A made-up council's dilemma whose choices read the voter: `Defined$ Remembered` chooses / gains life, and
    // `RememberedPlayerCtrl` names the voter's creatures.
    {"vote_council",
     "Name:Test Vote Council\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ Player | Choices$ DBTake,DBLife | "
     "EachVote$ True\nSVar:DBTake:DB$ ChooseCard | Defined$ Remembered | Choices$ Creature.RememberedPlayerCtrl | "
     "Mandatory$ True | SubAbility$ DBControl | SpellDescription$ Take\nSVar:DBControl:DB$ GainControl | Defined$ "
     "ChosenCard | NewController$ You\nSVar:DBLife:DB$ GainLife | Defined$ Remembered | LifeAmount$ 1 | "
     "SpellDescription$ Life\n"},
    {"vote_sub",
     "Name:Test Vote Sub\nManaCost:B\nTypes:Sorcery\nA:SP$ Vote | Defined$ Player | Choices$ VGain,VLose | "
     "VoteSubAbility$ DBAfter\nSVar:VGain:DB$ GainLife | Defined$ You | LifeAmount$ 1 | SpellDescription$ Gain\n"
     "SVar:VLose:DB$ GainLife | Defined$ You | LifeAmount$ 2 | SpellDescription$ Lose\nSVar:DBAfter:DB$ GainLife | "
     "Defined$ You | LifeAmount$ 5\n"},
    // AssignGroup: the caster sorts every player into a friend or foe group, then each choice runs once per player
    // of its group with that player remembered.
    {"assign_group",
     "Name:Test Assign Group\nManaCost:B\nTypes:Sorcery\nA:SP$ AssignGroup | Defined$ Player | Choices$ AGFriend,AGFoe "
     "| AILogic$ FriendOrFoe\nSVar:AGFriend:DB$ GainLife | Defined$ Remembered | LifeAmount$ 1 | SpellDescription$ "
     "Friend\nSVar:AGFoe:DB$ GainLife | Defined$ Remembered | LifeAmount$ 2 | SpellDescription$ Foe\n"},
    // A choice that is itself a RepeatEach over the group: the server unwraps it and runs the inner chain per player.
    {"assign_group_nested",
     "Name:Test Assign Group Nested\nManaCost:B\nTypes:Sorcery\nA:SP$ AssignGroup | Defined$ Player | Choices$ "
     "ANFriend,ANFoe\nSVar:ANFriend:DB$ RepeatEach | RepeatPlayers$ Remembered | RepeatSubAbility$ ANSub\n"
     "SVar:ANFoe:DB$ GainLife | Defined$ Remembered | LifeAmount$ 5\nSVar:ANSub:DB$ GainLife | Defined$ Remembered | "
     "LifeAmount$ 1\n"},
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
    for (const char *name : {"Test Pile Default", "Test Pile Zone", "Test Vote Message", "Test Vote Each",
                             "Test Vote Each Bad", "Test Vote Sub", "Test Sorcery Alpha", "Test Vote Council",
                             "Test Assign Group", "Test Assign Group Nested"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChoiceApisBTest : public ::testing::Test
{
protected:
    LowestRng testRng;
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
                    CardToMove cardToMove;
                    cardToMove.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0),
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

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// The player the pending question is addressed to.
    Server_Player *responder() const
    {
        if (!game->getPendingResolve()) {
            return nullptr;
        }
        for (Server_Player *p : players) {
            if (p->getPlayerId() == game->getPendingResolve()->responderId) {
                return p;
            }
        }
        return nullptr;
    }

    /// Answers the pending question with @p options, as its responder.
    Response::ResponseCode answerPending(std::initializer_list<unsigned> options)
    {
        Server_Player *who = responder();
        if (!who) {
            return Response::RespContextError;
        }
        GameEventStorage ges;
        return answer(who, game->getPendingResolve()->promptId, options, ges);
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

int handSize(Server_Player *player)
{
    return int(player->getZones().value(ZoneNames::HAND)->getCards().size());
}

// Without DefinedCards$ the cards an earlier link remembered are separated; without Separator$ the activator is.
TEST_F(ChoiceApisBTest, TwoPilesDefaultsToRememberedCardsAndActivatorSeparator)
{
    startGame();
    const int hand0 = handSize(players[0]);
    const int grave0 = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    CAST(spell, "Test Pile Default", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(responder(), players[0]) << "no Separator$: the activator separates";
    ASSERT_EQ(answerPending({0, 1}), Response::RespOk); // pile 1 = the first two revealed cards
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(responder(), players[0]) << "Defined$ You chooses";
    ASSERT_EQ(answerPending({1}), Response::RespOk); // pile 2 = the last card
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand0 + 1) << "the chosen pile went to the hand";
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), grave0 + 2 + 1)
        << "the other pile and the spell went to the graveyard";
    // One undo puts both piles back.
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand0);
}

// Zone$ is read beside remembered cards too (it only narrowed targeted piles before).
TEST_F(ChoiceApisBTest, TwoPilesZoneIsReadBesideRememberedCards)
{
    startGame();
    const int hand0 = handSize(players[0]);
    CAST(spell, "Test Pile Zone", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerPending({0}), Response::RespOk); // pile 1 = the first card
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerPending({0}), Response::RespOk); // the first pile goes to the hand
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(players[0]), hand0 + 1);
}

// VoteMessage$ is the text of every voter's prompt.
TEST_F(ChoiceApisBTest, VoteMessageIsThePromptText)
{
    startGame();
    CAST(spell, "Test Vote Message", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_TRUE(request.has_prompt());
    EXPECT_EQ(request.prompt().text(), "Pick a side");
    ASSERT_EQ(answerPending({1}), Response::RespOk);
    ASSERT_EQ(answerPending({1}), Response::RespOk);
    ASSERT_EQ(answerPending({1}), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 42) << "the most-voted choice ran once";
}

// EachVote$ runs a choice once for each vote cast for it (#2255), not once per voted choice.
TEST_F(ChoiceApisBTest, EachVoteRunsEveryVotedChoice)
{
    startGame();
    CAST(spell, "Test Vote Each", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(answerPending({0}), Response::RespOk); // A: Gain
    ASSERT_EQ(answerPending({1}), Response::RespOk); // B: Lose
    ASSERT_EQ(answerPending({0}), Response::RespOk); // C: Gain
    EXPECT_EQ(players[0]->getLifeTotal(), 44) << "Gain ran twice (1 + 1) and Lose once (2)";
}

// Expropriate's money vote (#2255) takes "a permanent owned by the voter". The owner is recorded on the
// battlefield now, so the vote is asked and the chosen permanent changes controller.
TEST_F(ChoiceApisBTest, ExpropriateMoneyVoteTakesAnOwnedPermanent)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    CAST(spell, "Test Sorcery Alpha", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(answerPending({0}), Response::RespOk); // A: Time
    ASSERT_EQ(answerPending({1}), Response::RespOk); // B: Money
    ASSERT_NE(game->getPendingResolve(), nullptr) << "a prompt is left after B's money vote";
    ASSERT_EQ(answerPending({0}), Response::RespOk); // C: Time
    EXPECT_EQ(bear->getZone()->getPlayer(), players[0]) << "the money vote gave B's permanent to the caster";
    EXPECT_EQ(bear->getOwnerPlayerId(), players[1]->getPlayerId()) << "a control change leaves the owner";
}

// EachVote$ with a creature each voter controls: every take vote has its own voter choose one of their creatures, and
// every life vote gains its voter (the remembered player) 1 life (#2255).
TEST_F(ChoiceApisBTest, EachVoteRemembersTheVoterOfEachVote)
{
    startGame();
    Server_Card *bBear = put(players[1], "Test Bear");
    Server_Card *cBear = put(players[2], "Test Bear");
    ASSERT_NE(bBear, nullptr);
    ASSERT_NE(cBear, nullptr);
    CAST(spell, "Test Vote Council", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(answerPending({1}), Response::RespOk); // A: life
    ASSERT_EQ(answerPending({0}), Response::RespOk); // B: take
    ASSERT_EQ(answerPending({0}), Response::RespOk); // C: take
    for (Server_Player *voter : {players[1], players[2]}) {
        // Each take vote: its voter picks among their own creatures (one each here), if asked at all.
        if (game->getPendingResolve()) { // a single candidate may be picked without asking
            EXPECT_EQ(responder(), voter);
            ASSERT_EQ(answerPending({0}), Response::RespOk);
        }
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    const QList<Server_Card *> mine = zone(players[0], ZoneNames::TABLE)->getCards();
    EXPECT_TRUE(mine.contains(bBear)) << "B's take vote: B chose B's bear";
    EXPECT_TRUE(mine.contains(cBear)) << "C's take vote: C chose C's bear";
    EXPECT_EQ(players[0]->getLifeTotal(), 41) << "A's life vote gained A 1 life";
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
}

// The same card with two life votes by B and one by A: each vote gains its own voter 1 life.
TEST_F(ChoiceApisBTest, EachVoteRunsOncePerVoteForItsVoter)
{
    startGame();
    CAST(spell, "Test Vote Council", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(answerPending({1}), Response::RespOk); // A: life
    ASSERT_EQ(answerPending({1}), Response::RespOk); // B: life
    ASSERT_EQ(answerPending({1}), Response::RespOk); // C: life
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    for (Server_Player *p : players) {
        EXPECT_EQ(p->getLifeTotal(), 41) << "one life vote each, for the voter";
    }
}

// EachVote$ is a True flag: any other value stays manual.
TEST_F(ChoiceApisBTest, EachVoteMustBeTrue)
{
    startGame();
    CAST(spell, "Test Vote Each Bad", players[0]);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk) << "EachVote$ Maybe is not automated";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(requestOf(ges).has_prompt());
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

// VoteSubAbility$ runs after the vote's branch.
TEST_F(ChoiceApisBTest, VoteSubAbilityRunsAfterTheVote)
{
    startGame();
    CAST(spell, "Test Vote Sub", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(answerPending({0}), Response::RespOk);
    ASSERT_EQ(answerPending({0}), Response::RespOk);
    ASSERT_EQ(answerPending({0}), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 46) << "Gain (1) then the sub-ability (5)";
}

// AssignGroup: only the caster is asked, once per player; each choice then runs once per player of its group, with
// that player remembered (Defined$ Remembered), and one undo takes the whole assignment back.
TEST_F(ChoiceApisBTest, AssignGroupRunsEachChoiceForThePlayersOfItsGroup)
{
    startGame();
    CAST(spell, "Test Assign Group", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_TRUE(request.has_prompt());
    EXPECT_EQ(request.prompt().text(), "A: friend or foe");
    ASSERT_EQ(answerPending({0}), Response::RespOk); // A: friend
    ASSERT_EQ(answerPending({0}), Response::RespOk); // B: friend
    ASSERT_EQ(answerPending({1}), Response::RespOk); // C: foe
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 41) << "A is a friend: 1 life";
    EXPECT_EQ(players[1]->getLifeTotal(), 41) << "B is a friend: 1 life";
    EXPECT_EQ(players[2]->getLifeTotal(), 42) << "C is a foe: 2 life";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    for (Server_Player *p : players) {
        EXPECT_EQ(p->getLifeTotal(), 40) << "one undo takes back every group's choice";
    }
}

// A choice that is a RepeatEach over the group runs its inner chain for every player of that group.
TEST_F(ChoiceApisBTest, AssignGroupUnwrapsARepeatedChoice)
{
    startGame();
    CAST(spell, "Test Assign Group Nested", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(answerPending({0}), Response::RespOk); // A: friend
    ASSERT_EQ(answerPending({0}), Response::RespOk); // B: friend
    ASSERT_EQ(answerPending({1}), Response::RespOk); // C: foe
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 41);
    EXPECT_EQ(players[1]->getLifeTotal(), 41);
    EXPECT_EQ(players[2]->getLifeTotal(), 45) << "the foe choice is not a loop: 5 life";
}

} // namespace
