/** @file proliferate_test.cpp
 *  @brief Tests for Explore (CR 701.44) and the Taps trigger that starts it: support check, offer on a hand tap,
 *         land, nonland keep or graveyard, empty library, and undo. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>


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
    {"explorer", "Name:Test Explorer\nManaCost:2 G\nTypes:Creature Scout\nPT:1/1\n"
                 "T:Mode$ Taps | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigExplore\n"
                 "SVar:TrigExplore:DB$ Explore\n"},
    {"lord", "Name:Test Merfolk Lord\nManaCost:2 U\nTypes:Creature Merfolk\nPT:1/1\n"
             "T:Mode$ Taps | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigExplore\n"
             "SVar:TrigExplore:DB$ Explore | Defined$ Valid Creature.Merfolk+YouCtrl\n"},
    {"twice", "Name:Test Twice Explorer\nManaCost:2 G\nTypes:Creature Scout\nPT:1/1\n"
              "T:Mode$ Taps | ValidCard$ Card.Self | TriggerZones$ Battlefield | Execute$ TrigExplore\n"
              "SVar:TrigExplore:DB$ Explore | Num$ 2\n"},
    {"merfolk", "Name:Test Merfolk\nManaCost:U\nTypes:Creature Merfolk\nPT:1/1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"void", "Name:Test Void\nManaCost:1 B\nTypes:Enchantment\n"
             "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card | Destination$ Graveyard | "
             "ReplaceWith$ Exiled\n"
             "SVar:Exiled:DB$ ChangeZone | Defined$ ReplacedCard | Origin$ Graveyard | Destination$ Exile\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Explorer", "main");
    deck.addCard("Test Merfolk Lord", "main");
    deck.addCard("Test Twice Explorer", "main");
    deck.addCard("Test Merfolk", "main");
    deck.addCard("Test Void", "main");
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

// Note: this test is grouped; the `RNG_Abstract *rng = nullptr;` global the server library references is defined by the
// group, not here.
class ExploreTest : public ::testing::Test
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

    static void counters(Server_Card *card, const QString &type, int value)
    {
        EXPECT_TRUE(card->setCounterByType(type, value));
    }

    static Server_Counter *makeCounter(Server_Player *player, const char *name, int value)
    {
        Command_CreateCounter cmd;
        cmd.set_counter_name(name);
        cmd.set_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateCounter(cmd, rc, ges), Response::RespOk);
        return player->getCounters().last();
    }

    static Response::ResponseCode answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options,
                                         GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
                return event.GetExtension(Event_PromptRequest::ext);
            }
        }
        return {};
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

} // namespace



/// Puts the first library card called @p name on top of the library.
static void toTop(Server_Player *player, const QString &name)
{
    Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
    const QList<Server_Card *> cards = deck->getCards();
    for (int i = 0; i < cards.size(); ++i) {
        if (cards[i]->getName() == name) {
            CardToMove move;
            move.set_card_id(i);
            GameEventStorage ges;
            ASSERT_EQ(player->moveCard(ges, deck, {&move}, deck, 0, 0), Response::RespOk);
            return;
        }
    }
    ADD_FAILURE() << "no " << name.toStdString();
}

static int plusCounters(const Server_Card *card)
{
    return card->getCounter(card->counterIdForType("P1P1"));
}

static Server_Card *offerOf(Server_Player *player)
{
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            return card;
        }
    }
    return nullptr;
}

TEST_F(ExploreTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Explore")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Explore | Defined$ Self")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Explore | Defined$ Valid Creature.Merfolk+YouCtrl")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Explore | Defined$ Valid Creature.NoSuchSelector!")).isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Explore | Num$ 2")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Explore | Num$ 0")).isEmpty());
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Explore | ValidTgts$ Creature.YouCtrl")), QStringList{});
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("Explore")), nullptr);
}

/// Taps the explorer by hand and returns the offered trigger.
#define TAP_AND_OFFER(explorer)                                                                                    \
    {                                                                                                              \
        GameCommand command;                                                                                       \
        auto *tap = command.MutableExtension(Command_SetCardAttr::ext);                                            \
        tap->set_zone(ZoneNames::TABLE);                                                                           \
        tap->set_card_id((explorer)->getId());                                                                     \
        tap->set_attribute(AttrTapped);                                                                            \
        tap->set_attr_value("1");                                                                                  \
        ResponseContainer tapRc(0);                                                                                \
        GameEventStorage tapGes;                                                                                   \
        ASSERT_EQ(players[0]->processGameCommand(command, tapRc, tapGes), Response::RespOk);                       \
    }

TEST_F(ExploreTest, HandTapOffersTheTriggerAndALandGoesToHand)
{
    startGame();
    Server_Card *explorer = put(players[0], "Test Explorer", ZoneNames::TABLE);
    toTop(players[0], "Forest");
    TAP_AND_OFFER(explorer);
    Server_Card *offer = offerOf(players[0]);
    ASSERT_NE(offer, nullptr) << "Explore is supported, so the Taps trigger is offered";
    const int handBefore = players[0]->getZones().value(ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0) << "a land asks nothing";
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), handBefore + 1);
    EXPECT_EQ(plusCounters(explorer), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().first()->getName(), "Forest");
}

TEST_F(ExploreTest, NumTwoExploresTwiceInOneResolve)
{
    startGame();
    Server_Card *explorer = put(players[0], "Test Twice Explorer", ZoneNames::TABLE);
    toTop(players[0], "Test Bear");
    toTop(players[0], "Forest");
    TAP_AND_OFFER(explorer);
    Server_Card *offer = offerOf(players[0]);
    ASSERT_NE(offer, nullptr);
    const int handBefore = players[0]->getZones().value(ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offer, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_EQ(request.prompt().options_size(), 2) << "the second explore reveals the nonland Bear";
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), handBefore + 1)
        << "the first was a land";
    EXPECT_EQ(plusCounters(explorer), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(plusCounters(explorer), 0);
}

TEST_F(ExploreTest, NonlandGetsACounterAndCanStayOnTop)
{
    startGame();
    Server_Card *explorer = put(players[0], "Test Explorer", ZoneNames::TABLE);
    toTop(players[0], "Test Bear");
    TAP_AND_OFFER(explorer);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offerOf(players[0]), ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_EQ(request.prompt().options_size(), 2);
    EXPECT_EQ(plusCounters(explorer), 0) << "nothing changes until answered";
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(plusCounters(explorer), 1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().first()->getName(), "Test Bear");
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(plusCounters(explorer), 0);
}

TEST_F(ExploreTest, NonlandCanGoToTheGraveyardAndUndoReturnsIt)
{
    startGame();
    Server_Card *explorer = put(players[0], "Test Explorer", ZoneNames::TABLE);
    toTop(players[0], "Test Bear");
    TAP_AND_OFFER(explorer);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offerOf(players[0]), ges), Response::RespOk);
    const int graveBefore = players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size();
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {1}, done), Response::RespOk);
    EXPECT_EQ(plusCounters(explorer), 1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size(), graveBefore + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(plusCounters(explorer), 0);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size(), graveBefore);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().first()->getName(), "Test Bear");
}

// A replacement that changes where the revealed nonland card goes is not applied silently: the answer is refused
// and nothing moves.
TEST_F(ExploreTest, AMoveReplacementOnTheGraveyardStaysManual)
{
    startGame();
    ASSERT_NE(put(players[0], "Test Void", ZoneNames::TABLE), nullptr);
    Server_Card *explorer = put(players[0], "Test Explorer", ZoneNames::TABLE);
    toTop(players[0], "Test Bear");
    TAP_AND_OFFER(explorer);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offerOf(players[0]), ges), Response::RespOk);
    const int graveBefore = players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size();
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {1}, done), Response::RespContextError);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size(), graveBefore) << "nothing moved";
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().first()->getName(), "Test Bear");
    EXPECT_EQ(plusCounters(explorer), 0) << "a refused plan changes nothing";
}

TEST_F(ExploreTest, EmptyLibraryStillGetsTheCounter)
{
    startGame();
    Server_Card *explorer = put(players[0], "Test Explorer", ZoneNames::TABLE);
    TAP_AND_OFFER(explorer);
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    Server_CardZone *exile = players[0]->getZones().value(ZoneNames::EXILE);
    while (!deck->getCards().isEmpty()) {
        CardToMove move;
        move.set_card_id(0);
        GameEventStorage moveGes;
        ASSERT_EQ(players[0]->moveCard(moveGes, deck, {&move}, exile, 0, 0), Response::RespOk);
    }
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offerOf(players[0]), ges), Response::RespOk);
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0);
    EXPECT_EQ(plusCounters(explorer), 1);
}

TEST_F(ExploreTest, ValidDefinedExploresEachMatchingCreatureInTurn)
{
    startGame();
    Server_Card *lord = put(players[0], "Test Merfolk Lord", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Merfolk", ZoneNames::TABLE);
    Server_Card *bystander = put(players[0], "Test Bear", ZoneNames::TABLE);
    toTop(players[0], "Test Bear");
    TAP_AND_OFFER(lord);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offerOf(players[0]), ges), Response::RespOk);
    Event_PromptRequest first = requestOf(ges);
    ASSERT_EQ(first.prompt().options_size(), 2);
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], first.prompt().prompt_id(), {0}, second), Response::RespOk); // leave it on top
    Event_PromptRequest next = requestOf(second);
    ASSERT_EQ(next.prompt().options_size(), 2) << "the card left on top is revealed again";
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], next.prompt().prompt_id(), {1}, done), Response::RespOk); // graveyard
    EXPECT_EQ(plusCounters(lord) + plusCounters(other), 2);
    EXPECT_EQ(plusCounters(bystander), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(plusCounters(lord) + plusCounters(other), 0);
}

TEST_F(ExploreTest, ValidDefinedLandLeavesTheLibraryForTheNextExplorer)
{
    startGame();
    Server_Card *lord = put(players[0], "Test Merfolk Lord", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Merfolk", ZoneNames::TABLE);
    toTop(players[0], "Test Bear");
    toTop(players[0], "Forest");
    TAP_AND_OFFER(lord);
    const int handBefore = players[0]->getZones().value(ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offerOf(players[0]), ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_EQ(request.prompt().options_size(), 2) << "the first explorer took the land; the second sees the bear";
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), handBefore + 1);
    EXPECT_EQ(plusCounters(lord) + plusCounters(other), 1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().first()->getName(), "Test Bear");
}