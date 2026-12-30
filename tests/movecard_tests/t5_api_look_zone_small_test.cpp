/** @file t5_api_look_zone_small_test.cpp
 *  @brief Tests for the small long-tail APIs: DayTime (day/night, Value$ Day|Night|Switch, undo) and
 *         TapOrUntapAll / TaporUntapAll (the caster's direction prompt, mass tap or untap, undo). Scripts are
 *         made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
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
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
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
    {"day", "Name:Test Day\nManaCost:1 W\nTypes:Sorcery\nA:SP$ DayTime | Value$ Day\n"},
    {"night", "Name:Test Night\nManaCost:1 B\nTypes:Sorcery\nA:SP$ DayTime | Value$ Night\n"},
    {"switch", "Name:Test Switch\nManaCost:2\nTypes:Sorcery\nA:SP$ DayTime | Value$ Switch\n"},
    {"twilight", "Name:Test Twilight\nManaCost:1 U\nTypes:Sorcery\nA:SP$ DayTime | Value$ Twilight\n"},
    {"flipall", "Name:Test Flip All\nManaCost:2 U\nTypes:Sorcery\nA:SP$ TapOrUntapAll | ValidCards$ Creature\n"},
    {"oldflip", "Name:Test Old Flip\nManaCost:2 U\nTypes:Sorcery\n"
                "A:SP$ TaporUntapAll | ValidCards$ Creature | ValidMessage$ creatures\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 4; ++i) {
        for (const char *name :
             {"Test Day", "Test Night", "Test Switch", "Test Twilight", "Test Flip All", "Test Old Flip"}) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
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

    /// Resolves @p card from @p player's stack, keeping the events so a prompt can be answered.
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

    /// The last prompt question among @p ges' events, answered with @p option (an index into its options).
    void answerPrompt(Server_Player *player, const GameEventStorage &ges, int option)
    {
        Event_PromptRequest request;
        bool found = false;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                const Event_PromptRequest candidate = event.GetExtension(Event_PromptRequest::ext);
                if (candidate.prompt().options_size() > 0 || !found) {
                    request = candidate;
                    found = true;
                }
            }
        }
        ASSERT_TRUE(found);
        Command_PromptResponse answer;
        answer.set_prompt_id(request.prompt().prompt_id());
        answer.add_option(option);
        GameEventStorage done;
        ASSERT_EQ(player->cmdPromptResponse(answer, rc, done), Response::RespOk);
    }

    static int tappedCount(Server_Player *player)
    {
        int n = 0;
        for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            n += card->getTapped() ? 1 : 0;
        }
        return n;
    }
};

TEST_F(LookZoneSmallTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ DayTime | Value$ Day")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ DayTime | Value$ Night")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("AB$ DayTime | Value$ Switch")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ DayTime | Value$ Day | Bogus$ 1")),
              QStringList{QStringLiteral("param:DayTime.Bogus")});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ DayTime | Value$ Twilight")),
              QStringList{QStringLiteral("param:DayTime.Value")});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ DayTime")),
              QStringList{QStringLiteral("param:DayTime.Value")});

    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ TapOrUntapAll | ValidCards$ Creature")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ TapOrUntapAll | ValidTgts$ Player | ValidCards$ Card.ChosenType | ValidMessage$ permanents")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ TaporUntapAll | ValidCards$ Creature")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ TapOrUntapAll")).isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ TapOrUntapAll | ValidCards$ Creature | RememberTapped$ True"))
            .isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ TapOrUntapAll | ValidCards$ Creature | ValidTgts$ Creature"))
            .isEmpty());
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("DayTime")), nullptr);
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("TapOrUntapAll")), nullptr);
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("TaporUntapAll")), nullptr);
}

TEST_F(LookZoneSmallTest, DayTimeBecomesDayAndUndoes)
{
    startGame();
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Neither);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], place(players[0], "Test Day", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Day);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Neither);
}

TEST_F(LookZoneSmallTest, DayTimeSwitchFlips)
{
    startGame();
    GameEventStorage ges;
    // Neither becomes night ("otherwise, it becomes night").
    ASSERT_EQ(resolve(players[0], place(players[0], "Test Switch", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Night);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Neither);
    // Night becomes day.
    game->setDayTime(Server_Game::DayTime::Night);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], place(players[0], "Test Switch", ZoneNames::STACK), ges2), Response::RespOk);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Day);
    // Day becomes night.
    GameEventStorage ges3;
    ASSERT_EQ(resolve(players[0], place(players[0], "Test Switch", ZoneNames::STACK), ges3), Response::RespOk);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Night);
}

TEST_F(LookZoneSmallTest, DayTimeAlreadyDayChangesNothing)
{
    startGame();
    game->setDayTime(Server_Game::DayTime::Day);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], place(players[0], "Test Day", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Day);
}

TEST_F(LookZoneSmallTest, AnUnreadableDayTimeValueRefusesAtResolve)
{
    startGame();
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], place(players[0], "Test Twilight", ZoneNames::STACK), ges),
              Response::RespContextError);
    EXPECT_EQ(game->getDayTime(), Server_Game::DayTime::Neither);
}

TEST_F(LookZoneSmallTest, TapOrUntapAllAsksThenTapsEverythingAndUndoes)
{
    startGame();
    place(players[1], "Test Bear", ZoneNames::TABLE);
    place(players[2], "Test Bear", ZoneNames::TABLE);
    place(players[2], "Forest", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], place(players[0], "Test Flip All", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(tappedCount(players[1]) + tappedCount(players[2]), 0) << "nothing changes until answered";
    answerPrompt(players[0], ges, 0); // tap them
    EXPECT_EQ(tappedCount(players[1]), 1);
    EXPECT_EQ(tappedCount(players[2]), 1); // a land is not a creature
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tappedCount(players[1]) + tappedCount(players[2]), 0);
}

TEST_F(LookZoneSmallTest, TapOrUntapAllCanUntapEverything)
{
    startGame();
    place(players[1], "Test Bear", ZoneNames::TABLE)->setTapped(true);
    place(players[2], "Test Bear", ZoneNames::TABLE)->setTapped(true);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], place(players[0], "Test Old Flip", ZoneNames::STACK), ges), Response::RespOk);
    answerPrompt(players[0], ges, 1); // untap them
    EXPECT_EQ(tappedCount(players[1]), 0);
    EXPECT_EQ(tappedCount(players[2]), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tappedCount(players[1]), 1);
    EXPECT_EQ(tappedCount(players[2]), 1);
}

} // namespace
