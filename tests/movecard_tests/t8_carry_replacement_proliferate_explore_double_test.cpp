/** @file t8_carry_replacement_proliferate_explore_double_test.cpp
 *  @brief `R:Event$ Proliferate ... ReplaceWith ReplaceEffect (ReplaceCount$Num/Twice)` (Tekuthal) and
 *         `R:Event$ Explore ... DB$ Explore | Defined$ ReplacedCard | Num$ 2` (Topography Tracker): the holder's
 *         proliferate runs twice and its creatures' explores run twice, undo restores both, and other forms stay
 *         manual. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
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
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>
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

const char *kTekuthal =
    "Name:Test Tekuthal\nManaCost:2 U U\nTypes:Legendary Creature Horror\nPT:3/5\n"
    "R:Event$ Proliferate | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ ProlifTwice | "
    "AILogic$ DoubleLife | Description$ If you would proliferate, proliferate twice instead.\n"
    "SVar:ProlifTwice:DB$ ReplaceEffect | VarName$ Num | VarValue$ ReplaceCount$Num/Twice\n";
const char *kTracker = "Name:Test Tracker\nManaCost:2 G\nTypes:Creature Merfolk Scout\nPT:2/2\n"
                       "R:Event$ Explore | ActiveZones$ Battlefield | ValidExplorer$ Creature.YouCtrl | "
                       "ReplaceWith$ Explore1 | Description$ If a creature you control would explore, instead it "
                       "explores, then it explores again.\n"
                       "SVar:Explore1:DB$ Explore | Defined$ ReplacedCard | Num$ 2\n";
// A line shape the reader does not know: it must keep refusing.
const char *kOddProlif = "Name:Test Odd\nManaCost:U\nTypes:Creature Horror\nPT:1/1\n"
                         "R:Event$ Proliferate | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Odd\n"
                         "SVar:Odd:DB$ ReplaceEffect | VarName$ Num | VarValue$ ReplaceCount$Num/Plus.1\n";

const char *kScripts[][2] = {
    {"prolif", "Name:Test Proliferate\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Proliferate\n"},
    {"explore", "Name:Test Explore All\nManaCost:G\nTypes:Sorcery\n"
                "A:SP$ Explore | Defined$ Valid Creature.YouCtrl\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"watcher", "Name:Test Prolif Watcher\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ Proliferate | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Proliferate", "main");
    deck.addCard("Test Explore All", "main");
    deck.addCard("Test Tekuthal", "main");
    deck.addCard("Test Tracker", "main");
    deck.addCard("Test Odd", "main");
    deck.addCard("Test Prolif Watcher", "main");
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DoubleReplacementTest : public ::testing::Test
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
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        server.library.addScript("tekuthal", kTekuthal);
        server.library.addScript("tracker", kTracker);
        server.library.addScript("odd", kOddProlif);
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

    /// Moves the first library card called @p name to @p zone (the top of the library when @p zone is the deck).
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to == deck ? to->getCards().first() : to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd->add_option(o);
        }
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges)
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Puts two Forests on top of the library (the second pick skips the one already on top).
    static void twoForestsOnTop(Server_Player *player)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        for (int placed = 0; placed < 2; ++placed) {
            const QList<Server_Card *> cards = deck->getCards();
            for (int i = placed; i < cards.size(); ++i) {
                if (cards[i]->getName() == "Forest") {
                    CardToMove move;
                    move.set_card_id(i);
                    GameEventStorage ges;
                    ASSERT_EQ(player->moveCard(ges, deck, {&move}, deck, 0, 0), Response::RespOk);
                    break;
                }
            }
        }
    }

    int watcherOffers(Server_Player *p) const
    {
        int offered = 0;
        for (Server_Card *card : p->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                offered += card->getOfferCount();
            }
        }
        return offered;
    }

    static int handSize(Server_Player *p)
    {
        return p->getZones().value(ZoneNames::HAND)->getCards().size();
    }

    /// Resolves the proliferate sorcery and answers every round picking the first option; returns the rounds asked.
    int proliferateRounds()
    {
        GameEventStorage ges;
        EXPECT_EQ(resolve(players[0], put(players[0], "Test Proliferate", ZoneNames::STACK), ges), Response::RespOk);
        int rounds = 0;
        Event_PromptRequest request = requestOf(ges);
        while (request.prompt().options_size() > 0 && rounds < 5) {
            ++rounds;
            GameEventStorage next;
            EXPECT_EQ(answer(players[0], request.prompt().prompt_id(), {0}, next), Response::RespOk);
            request = requestOf(next);
        }
        return rounds;
    }
};

TEST_F(DoubleReplacementTest, ReplacementLinesAreRead)
{
    const auto kindOf = [](const char *script) {
        const rules::CardScript card = rules::CardScript::parse(script);
        const rules::CardFace &face = card.faces.at(0);
        return rules::ReplacementSpec::parse(face, face.replacements.first()).kind;
    };
    EXPECT_EQ(kindOf(kTekuthal), rules::ReplacementSpec::RepeatEventLine);
    EXPECT_EQ(kindOf(kTracker), rules::ReplacementSpec::RepeatEventLine);
    EXPECT_NE(kindOf(kOddProlif), rules::ReplacementSpec::RepeatEventLine);
    const rules::CardScript tek = rules::CardScript::parse(kTekuthal);
    EXPECT_FALSE(rules::checkSupport(tek.faces.at(0)).vetoedByReplacement);
    const rules::CardScript odd = rules::CardScript::parse(kOddProlif);
    EXPECT_TRUE(rules::checkSupport(odd.faces.at(0)).vetoedByReplacement);
}

TEST_F(DoubleReplacementTest, ProliferateAsksOnceWithoutTheLine)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(bear->setCounterByType("charge", 1));
    EXPECT_EQ(proliferateRounds(), 1);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("charge")), 2);
}

TEST_F(DoubleReplacementTest, TekuthalProliferatesTwiceAndUndoRestores)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(bear->setCounterByType("charge", 1));
    put(players[0], "Test Tekuthal", ZoneNames::TABLE);
    EXPECT_EQ(proliferateRounds(), 2);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("charge")), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("charge")), 1);
}

// Each doubled proliferate is its own action (CR 701.34): its triggers fire even when a round picks nothing,
// and even when nothing has a counter.
TEST_F(DoubleReplacementTest, TekuthalFiresTheProliferateTriggerTwiceEvenWithNoPicks)
{
    startGame();
    put(players[0], "Test Prolif Watcher", ZoneNames::TABLE);
    put(players[0], "Test Tekuthal", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(bear->setCounterByType("charge", 1));
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Proliferate", ZoneNames::STACK), ges), Response::RespOk);
    Event_PromptRequest request = requestOf(ges);
    ASSERT_GT(request.prompt().options_size(), 0);
    GameEventStorage first;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {}, first), Response::RespOk); // round 1: nothing
    request = requestOf(first);
    ASSERT_GT(request.prompt().options_size(), 0);
    first.sendToGame(game);
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {}, second), Response::RespOk); // round 2: nothing
    second.sendToGame(game);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("charge")), 1);
    EXPECT_EQ(watcherOffers(players[0]), 2);
}

TEST_F(DoubleReplacementTest, TekuthalFiresTheProliferateTriggerTwiceWithNothingToProliferate)
{
    startGame();
    put(players[0], "Test Prolif Watcher", ZoneNames::TABLE);
    put(players[0], "Test Tekuthal", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Proliferate", ZoneNames::STACK), ges), Response::RespOk);
    ges.sendToGame(game);
    EXPECT_EQ(watcherOffers(players[0]), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
}

TEST_F(DoubleReplacementTest, AnOpponentsTekuthalDoesNotDoubleMyProliferate)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(bear->setCounterByType("charge", 1));
    put(players[1], "Test Tekuthal", ZoneNames::TABLE);
    EXPECT_EQ(proliferateRounds(), 1);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("charge")), 2);
}

TEST_F(DoubleReplacementTest, AnUnreadProliferateLineStillRefuses)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(bear->setCounterByType("charge", 1));
    put(players[0], "Test Odd", ZoneNames::TABLE);
    GameEventStorage ges;
    resolve(players[0], put(players[0], "Test Proliferate", ZoneNames::STACK), ges);
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("charge")), 1);
}

TEST_F(DoubleReplacementTest, TrackerExploresTwiceAndUndoRestores)
{
    startGame();
    Server_Card *tracker = put(players[0], "Test Tracker", ZoneNames::TABLE);
    twoForestsOnTop(players[0]);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Explore All", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand + 2) << "two lands: it explored twice";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_NE(tracker, nullptr);
}

TEST_F(DoubleReplacementTest, WithoutTheLineAnExploreIsOnce)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    twoForestsOnTop(players[0]);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Explore All", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand + 1);
}

} // namespace
