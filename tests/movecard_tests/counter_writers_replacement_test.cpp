/** @file counter_writers_replacement_test.cpp
 *  @brief COUNTER-WRITERS: Incubate, Dig with counters, Amass and Blight respect counter replacement effects. Scripts
 *         are made-up cards.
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
    {"incubate", "Name:Test Incubate\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Incubate | Amount$ 2\n"},
    {"amass", "Name:Test Amass\nManaCost:2 B\nTypes:Sorcery\nA:SP$ Amass | Type$ Zombie | Num$ 2\n"},
    {"blightme", "Name:Test Blight Me\nManaCost:2 B\nTypes:Sorcery\nA:SP$ Blight | Num$ 3 | Defined$ You\n"},
    {"blightopp", "Name:Test Blight Opp\nManaCost:2 B\nTypes:Sorcery\nA:SP$ Blight | Num$ 2 | Defined$ Opponent\n"},
    {"digcounters", "Name:Test Dig Counters\nManaCost:G\nTypes:Sorcery\nA:SP$ Dig | DigNum$ 3 | ChangeNum$ 1 | "
                    "DestinationZone$ Battlefield | DestinationZone2$ Graveyard | WithCounters$ P1P1 | "
                    "WithCountersAmount$ 2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"season", "Name:Test Season\nManaCost:4 G\nTypes:Enchantment\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl+inZoneBattlefield | "
               "ReplaceWith$ DoubleCounters | Description$ twice\n"
               "SVar:DoubleCounters:DB$ ReplaceCounter | Amount$ Y\n"
               "SVar:Y:ReplaceCount$CounterNum/Twice\n"},
    {"lessener", "Name:Test Lessener\nManaCost:1 W\nTypes:Creature Human\nPT:2/1\n"
                 "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Creature.YouCtrl | "
                 "ValidCounterType$ M1M1 | ReplaceWith$ AddOneLess | Description$ one less\n"
                 "SVar:AddOneLess:DB$ ReplaceCounter | ValidCounterType$ M1M1 | ChooseCounter$ True | Amount$ X\n"
                 "SVar:X:ReplaceCount$CounterNum/Minus.1\n"},
    {"oddity", "Name:Test Oddity\nManaCost:G\nTypes:Enchantment\n"
               "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ Permanent.YouCtrl | "
               "ReplaceWith$ Mystery | Description$ something odd\n"
               "SVar:Mystery:DB$ Draw | NumCards$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Incubate", "Test Amass", "Test Amass", "Test Blight Me", "Test Blight Opp",
                             "Test Dig Counters", "Test Season", "Test Lessener", "Test Oddity"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CounterWritersTest : public ::testing::Test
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
        server.library.addTokenScript("incubator_c_0_0_a_phyrexian", R"(Name:Incubator Token
ManaCost:no cost
Types:Artifact Incubator
A:AB$ SetState | Cost$ 2 | Mode$ Transform | SpellDescription$ Transform this token.
AlternateMode:DoubleFaced
Oracle:

ALTERNATE

Name:Phyrexian Token
ManaCost:no cost
Types:Artifact Creature Phyrexian
PT:0/0
Oracle:
)");
        server.library.addTokenScript("b_0_0_zombie_army", "Name:Zombie Army Token\nManaCost:no cost\nColors:black\n"
                                                           "Types:Creature Zombie Army\nPT:0/0\nOracle:\n");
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
        resolveFromUnder(player, cmd.card_id(), ges);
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

    /// The tokens and permanents on @p player's battlefield that carry a script, i.e. what a resolve created.
    static QList<Server_Card *> tokensOf(Server_Player *player)
    {
        QList<Server_Card *> made;
        for (Server_Card *c : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (!c->getTokenScript().isEmpty()) {
                made.append(c);
            }
        }
        return made;
    }

    static int plusOnes(Server_Card *card)
    {
        return card->getCounter(card->counterIdForType("+1/+1"));
    }

    static int minusOnes(Server_Card *card)
    {
        return card->getCounter(card->counterIdForType("-1/-1"));
    }

    static int tableSize(Server_Player *player)
    {
        return player->getZones().value(ZoneNames::TABLE)->getCards().size();
    }

    static int handSize(Server_Player *player)
    {
        return player->getZones().value(ZoneNames::HAND)->getCards().size();
    }

    /// Everything on @p player's battlefield with its +1/+1 and -1/-1 counters, to compare before and after.
    static QList<int> counterSnapshot(Server_Player *player)
    {
        QList<int> snap;
        for (Server_Card *c : player->getZones().value(ZoneNames::TABLE)->getCards()) {
            snap << c->getId() << plusOnes(c) << minusOnes(c);
        }
        return snap;
    }
};

TEST_F(CounterWritersTest, IncubateCountersAreDoubledByDoublingSeasonAndOneUndoRestoresAll)
{
    startGame();
    put(players[0], "Test Season", ZoneNames::TABLE);
    put(players[1], "Test Season", ZoneNames::TABLE); // another player's line changes nothing here
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Incubate", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    const QList<Server_Card *> made = tokensOf(players[0]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(plusOnes(made[0]), 4); // incubate 2, twice
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(tokensOf(players[0]).isEmpty());
}

TEST_F(CounterWritersTest, AnotherPlayersUnreadReplacementIsNotAboutTheseCounters)
{
    startGame();
    put(players[1], "Test Oddity", ZoneNames::TABLE); // `Permanent.YouCtrl`: only players[1]'s permanents
    for (const char *name : {"Test Incubate", "Test Amass"}) {
        SCOPED_TRACE(name);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], put(players[0], name, ZoneNames::STACK), ges), Response::RespOk)
            << refusalOf(ges).toStdString();
        ASSERT_EQ(tokensOf(players[0]).size(), 1);
        EXPECT_EQ(plusOnes(tokensOf(players[0]).first()), 2);
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    }
}

TEST_F(CounterWritersTest, IncubateWithAnUnreadReplacementRefusesAndChangesNothing)
{
    startGame();
    put(players[0], "Test Oddity", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Incubate", ZoneNames::STACK);
    const int table = tableSize(players[0]);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("Test Oddity")) << refusalOf(ges).toStdString();
    EXPECT_EQ(tableSize(players[0]), table);
    EXPECT_TRUE(tokensOf(players[0]).isEmpty());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(CounterWritersTest, DigWithCountersGetsTheReplacedAmount)
{
    startGame();
    put(players[0], "Test Season", ZoneNames::TABLE);
    game->clearTriggerEvents(); // the command ends: Season does not enter together with what is dug up
    Server_CardZone *deck = players[0]->getZones().value(ZoneNames::DECK);
    Server_Card *spell = put(players[0], "Test Dig Counters", ZoneNames::STACK);
    const int pickedId = deck->getCards().at(1)->getId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const Event_PromptRequest pick = requestOf(ges);
    ASSERT_NE(pick.prompt().prompt_id(), 0u);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], pick.prompt().prompt_id(), {1}, done), Response::RespOk);
    Server_Card *entered = players[0]->getZones().value(ZoneNames::TABLE)->getCard(pickedId);
    ASSERT_NE(entered, nullptr);
    EXPECT_EQ(plusOnes(entered), 4); // two counters, twice
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCard(pickedId), nullptr);
}

TEST_F(CounterWritersTest, DigWithCountersAndAnUnreadReplacementRefusesBeforeAsking)
{
    startGame();
    put(players[2], "Test Oddity", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Dig Counters", ZoneNames::STACK);
    const int libraryBefore = players[0]->getZones().value(ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("Test Oddity")) << refusalOf(ges).toStdString();
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().size(), libraryBefore);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(CounterWritersTest, AmassCountersOnANewArmyAreDoubled)
{
    startGame();
    put(players[0], "Test Season", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Amass", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    const QList<Server_Card *> made = tokensOf(players[0]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(plusOnes(made[0]), 4);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(tokensOf(players[0]).isEmpty());
}

TEST_F(CounterWritersTest, AmassCountersOnAnExistingArmyAreDoubledAndUndoRestoresThem)
{
    startGame();
    put(players[0], "Test Season", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Amass", ZoneNames::STACK), ges), Response::RespOk);
    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Amass", ZoneNames::STACK), again), Response::RespOk)
        << refusalOf(again).toStdString();
    const QList<Server_Card *> made = tokensOf(players[0]);
    ASSERT_EQ(made.size(), 1);
    EXPECT_EQ(plusOnes(made[0]), 8);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(plusOnes(tokensOf(players[0]).first()), 4);
}

TEST_F(CounterWritersTest, AmassWithAnUnreadReplacementRefusesAndChangesNothing)
{
    startGame();
    put(players[0], "Test Oddity", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Amass", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("Test Oddity")) << refusalOf(ges).toStdString();
    EXPECT_TRUE(tokensOf(players[0]).isEmpty());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(CounterWritersTest, BlightUsesTheFewestMinusCountersOrderForTheCreaturesController)
{
    startGame();
    put(players[0], "Test Season", ZoneNames::TABLE);
    Server_Card *lessener = put(players[0], "Test Lessener", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Blight Me", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    EXPECT_EQ(minusOnes(lessener), 4); // one fewer first (3 -> 2), then doubled; doubling first would give 5
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(minusOnes(lessener), 0);
}

TEST_F(CounterWritersTest, BlightOnOpponentsAppliesEachOwnersLinesAndOneUndoRestoresAll)
{
    startGame();
    put(players[1], "Test Season", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Lessener", ZoneNames::TABLE); // doubling and "one fewer"
    put(players[2], "Test Season", ZoneNames::TABLE);
    Server_Card *third = put(players[2], "Test Bear", ZoneNames::TABLE); // doubling only
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);  // not an opponent: untouched
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Blight Opp", ZoneNames::STACK), ges), Response::RespOk)
        << refusalOf(ges).toStdString();
    EXPECT_EQ(minusOnes(theirs), 2);
    EXPECT_EQ(minusOnes(third), 4);
    EXPECT_EQ(minusOnes(mine), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(minusOnes(theirs), 0);
    EXPECT_EQ(minusOnes(third), 0);
}

TEST_F(CounterWritersTest, BlightWithAnUnreadReplacementRefusesBeforeAnyoneIsAsked)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[2], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Oddity", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Blight Opp", ZoneNames::STACK);
    const QList<int> before1 = counterSnapshot(players[1]);
    const QList<int> before2 = counterSnapshot(players[2]);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("Test Oddity")) << refusalOf(ges).toStdString();
    EXPECT_EQ(requestOf(ges).prompt().options_size(), 0);
    EXPECT_EQ(counterSnapshot(players[1]), before1);
    EXPECT_EQ(counterSnapshot(players[2]), before2);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    Q_UNUSED(second)
    Q_UNUSED(other)
}

} // namespace
