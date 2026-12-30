/** @file search_each_test.cpp
 *  @brief SEARCH-EACH: a library search with `ChangeType$ EACH A & B` asks once per type. Scripts are made-up cards.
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
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_shuffle.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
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
    {"verge", "Name:Test Verge\nManaCost:2\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ "
              "Battlefield | ChangeType$ EACH Forest & Plains | Tapped$ True\n"},
    {"armory", "Name:Test Armory\nManaCost:2\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Library | Destination$ Hand | "
               "ChangeType$ EACH Forest & Plains\n"},
    {"dredge", "Name:Test Dredge\nManaCost:2\nTypes:Sorcery\n"
               "A:SP$ Mill | NumCards$ 3 | Defined$ You | RememberMilled$ True | SubAbility$ DBPick\n"
               "SVar:DBPick:DB$ ChangeZone | Hidden$ True | Origin$ Graveyard,Exile | Destination$ Battlefield | "
               "ChangeType$ EACH Creature.YouOwn+IsRemembered & Land.YouOwn+IsRemembered | Optional$ True | "
               "SubAbility$ DBCleanup\nSVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"regrow", "Name:Test Regrow\nManaCost:2\nTypes:Sorcery\nA:SP$ ChangeZone | Hidden$ True | Origin$ Graveyard | "
               "Destination$ Hand | ChangeType$ EACH Forest.YouOwn & Plains.YouOwn\n"},
    {"decision", "Name:Test Decision\nManaCost:2\nTypes:Sorcery\nA:SP$ ChangeZone | Hidden$ True | Origin$ Hand | "
                 "Destination$ Battlefield | ChangeType$ EACH Creature.YouOwn & Land.YouOwn | Optional$ True\n"},
    {"dryad", "Name:Test Dryad\nManaCost:no cost\nTypes:Land Creature Dryad\nPT:1/1\n"},
    {"forest", "Name:Test Forest\nManaCost:no cost\nTypes:Land Forest\n"},
    {"savannah", "Name:Test Savannah\nManaCost:no cost\nTypes:Land Forest Plains\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Verge", "Test Armory", "Test Dredge", "Test Regrow", "Test Decision", "Test Dryad", "Test Forest", "Test Savannah", "Test Savannah"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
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

// `RNG_Abstract *rng` itself is defined once for the grouped movecard tests; SetUp points it at testRng.
class SearchEachTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library to the stack, so only bears are left near the top.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Puts the last card called @p name in the library on top of it, or into @p zone.
    static Server_Card *place(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *exile = player->getZones().value(ZoneNames::EXILE);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = static_cast<int>(cards.size()) - 1; i >= 0; --i) {
            if (cards[i]->getName() == name) {
                CardToMove out;
                out.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&out}, exile, 0, 0), Response::RespOk);
                CardToMove in;
                in.set_card_id(cards[i]->getId());
                EXPECT_EQ(player->moveCard(ges, exile, {&in}, player->getZones().value(zone), 0, 0), Response::RespOk);
                return cards[i];
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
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

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};

int countNamed(Server_Player *player, const char *zone, const QString &name)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(zone)->getCards()) {
        n += card->getName() == name ? 1 : 0;
    }
    return n;
}

TEST_F(SearchEachTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ ChangeZone | Cost$ 2 T | Origin$ Library | Destination$ "
                                                    "Battlefield | ChangeType$ EACH Forest & Plains | Tapped$ True")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Origin$ Library | Destination$ Hand | "
                                                       "ChangeType$ EACH Forest & Card.notARealTest"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Origin$ Library | Destination$ Hand | "
                                                       "ChangeType$ EACH Forest & "))
                     .isEmpty());
    // A graveyard pick reads it too, as up to one card per type; a hand pick does not.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Hidden$ True | Origin$ Graveyard | Destination$ "
                                                    "Hand | ChangeType$ EACH Creature.YouOwn & Land.YouOwn")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Hidden$ True | Origin$ Graveyard | Destination$ "
                                                       "Hand | ChangeType$ EACH Creature & Land | ChangeNum$ 2"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ ChangeZone | Hidden$ True | Origin$ Graveyard,Exile | "
                                                       "Destination$ Hand | ChangeType$ EACH Creature & Land"))
                     .isEmpty()); // across both zones only the remembered cards
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Hidden$ True | Origin$ Hand | Destination$ "
                                                    "Battlefield | ChangeType$ EACH Creature & Land | Optional$ True")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Hidden$ True | Origin$ Hand | Destination$ "
                                                       "Battlefield | ChangeType$ EACH Creature & Land | ChangeNum$ 2"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Hidden$ True | Origin$ Hand | Destination$ "
                                                       "Exile | ChangeType$ EACH Creature & Land"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ ChangeZone | Hidden$ True | Origin$ Hand | Destination$ "
                                                       "Battlefield | ChangeType$ EACH Creature & "))
                     .isEmpty());
}

TEST_F(SearchEachTest, HandPickOneCreatureAndOneLand)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Decision");
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *forest = place(players[0], "Test Forest", ZoneNames::HAND);
    place(players[0], "Test Savannah", ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest creature = requestOf(ges);
    ASSERT_EQ(creature.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(creature.prompt().min(), 0u);
    EXPECT_EQ(creature.prompt().max(), 1u);
    GameEventStorage second;
    unsigned pick = 0;
    for (int i = 0; i < creature.prompt().options_size(); ++i) {
        pick = creature.prompt().options(i).card_id() == bear->getId() ? unsigned(i) : pick;
    }
    ASSERT_EQ(answer(players[0], creature.prompt().prompt_id(), {pick}, second), Response::RespOk);
    const Event_PromptRequest land = requestOf(second);
    ASSERT_EQ(land.prompt().options_size(), 2);
    unsigned landPick = 0;
    for (int i = 0; i < land.prompt().options_size(); ++i) {
        landPick = land.prompt().options(i).card_id() == forest->getId() ? unsigned(i) : landPick;
    }
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], land.prompt().prompt_id(), {landPick}, done), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Forest"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Savannah"), 1);
}

TEST_F(SearchEachTest, HandPickCanDeclineEitherType)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Decision");
    place(players[0], "Test Bear", ZoneNames::HAND);
    place(players[0], "Test Forest", ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {}, second), Response::RespOk);
    const Event_PromptRequest land = requestOf(second);
    ASSERT_EQ(land.prompt().options_size(), 1);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], land.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Forest"), 1);
}

TEST_F(SearchEachTest, HandCardOfBothTypesFillsOneSlot)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Decision");
    Server_Card *both = place(players[0], "Test Dryad", ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest creature = requestOf(ges);
    ASSERT_EQ(creature.prompt().options_size(), 1);
    EXPECT_EQ(creature.prompt().options(0).card_id(), both->getId());
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], creature.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u); // the land slot has nothing else to offer
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Dryad"), 1);
}

TEST_F(SearchEachTest, OnePickPerTypeAndACardCountsOnce)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Verge");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const unsigned first = pendingId();
    ASSERT_NE(first, 0u);
    const Event_PromptRequest one = requestOf(ges);
    ASSERT_EQ(one.prompt().options_size(), 3); // Forest and two Savannahs
    int savannah = -1;
    for (int i = 0; i < 3; ++i) {
        if (one.prompt().options(i).card().name() == "Test Savannah") {
            savannah = i;
        }
    }
    ASSERT_GE(savannah, 0);
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], first, {unsigned(savannah)}, second), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    ASSERT_EQ(requestOf(second).prompt().options_size(), 1); // the other Savannah only
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {0}, done), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Savannah"), 2);
    for (const Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        EXPECT_TRUE(card->getTapped());
    }
}

TEST_F(SearchEachTest, MayFailToFindOneTypeAndHandIsRevealed)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Armory");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_EQ(answer(players[0], pendingId(), {}, ges), Response::RespOk);
    ASSERT_NE(pendingId(), 0u);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pendingId(), {0}, done), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Savannah"), 1);
    const auto notices = noticesOf(done, Event_GameLogNotice::LIBRARY_SEARCHED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_NE(notices[0].reason().find("Test Savannah"), std::string::npos);
}

TEST_F(SearchEachTest, MilledCardsAreOfferedOnePerTypeAndUndo)
{
    startGame();
    place(players[0], "Test Savannah", ZoneNames::GRAVE); // there before: not milled this way, never offered
    Server_Card *spell = cast(players[0], "Test Dredge");
    place(players[0], "Test Armory", ZoneNames::DECK);
    place(players[0], "Test Forest", ZoneNames::DECK);
    place(players[0], "Test Bear", ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    // The cards are the first question: taking none of a type is how "you may" is declined.
    const Event_PromptRequest creature = requestOf(ges);
    ASSERT_EQ(creature.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(creature.prompt().min(), 0u);
    EXPECT_EQ(creature.prompt().max(), 1u);
    ASSERT_EQ(creature.prompt().options_size(), 1);
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], creature.prompt().prompt_id(), {0}, second), Response::RespOk);
    const Event_PromptRequest land = requestOf(second);
    ASSERT_EQ(land.prompt().options_size(), 1);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], land.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Forest"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Armory"), 1);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Savannah"), 1);

    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Forest"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Armory"), 0);
}

TEST_F(SearchEachTest, AMissingTypeIsNotAskedAboutAndDecliningTakesNothing)
{
    startGame();
    Server_Card *spell = cast(players[0], "Test Dredge");
    place(players[0], "Test Bear", ZoneNames::DECK);
    place(players[0], "Test Armory", ZoneNames::DECK);
    place(players[0], "Test Verge", ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {}, done), Response::RespOk);
    EXPECT_EQ(pendingId(), 0u); // no land was milled
    EXPECT_EQ(countNamed(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countNamed(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(SearchEachTest, AGraveyardCardOfBothTypesCountsOnce)
{
    startGame();
    Server_Card *both = place(players[0], "Test Savannah", ZoneNames::GRAVE);
    place(players[0], "Test Savannah", ZoneNames::GRAVE);
    Server_Card *spell = cast(players[0], "Test Regrow");
    const int hand = countNamed(players[0], ZoneNames::HAND, "Test Savannah");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest forest = requestOf(ges);
    ASSERT_EQ(forest.prompt().options_size(), 2);
    const unsigned pick = forest.prompt().options(0).card_id() == both->getId() ? 0 : 1;
    GameEventStorage second;
    ASSERT_EQ(answer(players[0], forest.prompt().prompt_id(), {pick}, second), Response::RespOk);
    const Event_PromptRequest plains = requestOf(second);
    ASSERT_EQ(plains.prompt().options_size(), 1);
    EXPECT_NE(plains.prompt().options(0).card_id(), both->getId());
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], plains.prompt().prompt_id(), {0}, done), Response::RespOk);
    EXPECT_EQ(countNamed(players[0], ZoneNames::HAND, "Test Savannah"), hand + 2);
}

} // namespace
