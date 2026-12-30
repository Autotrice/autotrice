/** @file proliferate_replacement_test.cpp
 *  @brief COUNTERS-GATE: Proliferate respects counter replacement effects. Scripts are made-up cards.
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
#include <libcockatrice/protocol/pb/command_create_counter.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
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
    {"prolif", "Name:Test Proliferate\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Proliferate\n"},
    {"twice", "Name:Test Twice\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Proliferate | Amount$ 2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"season", "Name:Test Season\nManaCost:4 G\nTypes:Enchantment\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield | "
               "EffectOnly$ True | ReplaceWith$ DoubleCounters | Description$ twice\n"
               "SVar:DoubleCounters:DB$ ReplaceCounter | Amount$ Y\n"
               "SVar:Y:ReplaceCount$CounterNum/Twice\n"},
    {"scales", "Name:Test Scales\nManaCost:G\nTypes:Enchantment\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl+inZoneBattlefield | "
               "ValidCounterType$ P1P1 | ReplaceWith$ AddOneMoreCounters | Description$ one more\n"
               "SVar:AddOneMoreCounters:DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | Amount$ X\n"
               "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
    {"oddity", "Name:Test Oddity\nManaCost:G\nTypes:Enchantment\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl | "
               "ReplaceWith$ Mystery | Description$ something odd\n"
               "SVar:Mystery:DB$ Draw | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    deck.addCard("Test Proliferate", "main");
    deck.addCard("Test Proliferate", "main");
    deck.addCard("Test Twice", "main");
    deck.addCard("Test Season", "main");
    deck.addCard("Test Scales", "main");
    deck.addCard("Test Oddity", "main");
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ProliferateReplacementTest : public ::testing::Test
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

    /// The reason a resolve was refused, or empty.
    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    /// Resolves @p spell and picks every option in each of @p rounds questions.
    void proliferateEverything(Server_Player *caster, Server_Card *spell, int rounds = 1)
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
        Event_PromptRequest request = requestOf(ges);
        for (int i = 0; i < rounds; ++i) {
            ASSERT_GT(request.prompt().options_size(), 0);
            std::vector<unsigned> all;
            for (int o = 0; o < request.prompt().options_size(); ++o) {
                all.push_back(static_cast<unsigned>(o));
            }
            Command_PromptResponse cmd;
            cmd.set_prompt_id(request.prompt().prompt_id());
            for (const unsigned o : all) {
                cmd.add_option(o);
            }
            ResponseContainer rc(0);
            GameEventStorage next;
            ASSERT_EQ(caster->cmdPromptResponse(cmd, rc, next), Response::RespOk);
            request = requestOf(next);
        }
    }

    static int plusOnes(Server_Card *card)
    {
        return card->getCounter(card->counterIdForType("+1/+1"));
    }
};

TEST_F(ProliferateReplacementTest, DoublingSeasonDoublesAProliferatedCounter)
{
    startGame();
    put(players[0], "Test Season", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    counters(bear, "+1/+1", 2);
    counters(bear, "charge", 1);
    proliferateEverything(players[0], put(players[0], "Test Proliferate", ZoneNames::STACK));
    EXPECT_EQ(plusOnes(bear), 4); // two more, not one
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("charge")), 3);
}

TEST_F(ProliferateReplacementTest, HardenedScalesAddsOneMoreToPlusCountersOnly)
{
    startGame();
    put(players[0], "Test Scales", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    counters(bear, "+1/+1", 2);
    counters(bear, "charge", 1);
    proliferateEverything(players[0], put(players[0], "Test Proliferate", ZoneNames::STACK));
    EXPECT_EQ(plusOnes(bear), 4);
    EXPECT_EQ(bear->getCounter(bear->counterIdForType("charge")), 2);
}

TEST_F(ProliferateReplacementTest, AnotherPlayersHardenedScalesDoesNothing)
{
    startGame();
    put(players[1], "Test Scales", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *third = put(players[2], "Test Bear", ZoneNames::TABLE);
    for (Server_Card *card : {mine, theirs, third}) {
        counters(card, "+1/+1", 2);
    }
    proliferateEverything(players[0], put(players[0], "Test Proliferate", ZoneNames::STACK));
    EXPECT_EQ(plusOnes(mine), 3);
    EXPECT_EQ(plusOnes(theirs), 4); // the line's own controller still gets the extra one
    EXPECT_EQ(plusOnes(third), 3);
}

TEST_F(ProliferateReplacementTest, UnreadCounterReplacementOfAnotherPlayerIsNotAboutTheseCounters)
{
    startGame();
    put(players[1], "Test Oddity", ZoneNames::TABLE); // `Permanent.YouCtrl`: only players[1]'s permanents
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    counters(bear, "+1/+1", 2);
    proliferateEverything(players[0], put(players[0], "Test Proliferate", ZoneNames::STACK));
    EXPECT_EQ(plusOnes(bear), 3);
}

TEST_F(ProliferateReplacementTest, UnreadCounterReplacementRefusesBeforeAsking)
{
    startGame();
    Server_Card *oddity = put(players[0], "Test Oddity", ZoneNames::TABLE);
    ASSERT_NE(oddity, nullptr);
    // No permanent has a counter: the line has nothing to apply to, so the resolve is not refused.
    {
        GameEventStorage ges;
        EXPECT_EQ(resolve(players[0], put(players[0], "Test Proliferate", ZoneNames::STACK), ges), Response::RespOk)
            << refusalOf(ges).toStdString();
        EXPECT_EQ(requestOf(ges).prompt().options_size(), 0);
    }
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    counters(bear, "+1/+1", 2);
    Server_Card *spell = put(players[0], "Test Proliferate", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("Test Oddity")) << refusalOf(ges).toStdString();
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0); // refused before any question
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(plusOnes(bear), 2);
}

TEST_F(ProliferateReplacementTest, PlayerCountersIgnoreAPermanentOnlyReplacement)
{
    startGame();
    put(players[0], "Test Season", ZoneNames::TABLE);
    put(players[0], "Test Scales", ZoneNames::TABLE);
    Server_Counter *energy = makeCounter(players[0], "energy", 3);
    Server_Counter *rad = makeCounter(players[1], "rad", 1);
    Server_Counter *ticket = makeCounter(players[1], "ticket", 2);
    proliferateEverything(players[0], put(players[0], "Test Proliferate", ZoneNames::STACK));
    EXPECT_EQ(energy->getCount(), 4); // not doubled
    EXPECT_EQ(rad->getCount(), 2);
    EXPECT_EQ(ticket->getCount(), 3);
}

TEST_F(ProliferateReplacementTest, TwoRoundsThenUndoRestoresAll)
{
    startGame();
    put(players[0], "Test Scales", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    counters(bear, "+1/+1", 1);
    Server_Counter *energy = makeCounter(players[0], "energy", 3);
    proliferateEverything(players[0], put(players[0], "Test Twice", ZoneNames::STACK), 2);
    EXPECT_EQ(plusOnes(bear), 5); // each round adds two
    EXPECT_EQ(energy->getCount(), 5);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(plusOnes(bear), 1);
    EXPECT_EQ(energy->getCount(), 3);
}

} // namespace
