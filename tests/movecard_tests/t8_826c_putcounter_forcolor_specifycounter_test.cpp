// Scope: ForColor$ (Call the Spirit Dragons) and SpecifyCounter$ (Exotic Pets) on PutCounter.
// Picked up by the tests/movecard_tests *_test.cpp glob.
// Picked up by the tests/movecard_tests *_test.cpp glob (develop removed test-list.cmake in #3694).
/** @file t8_826c_putcounter_forcolor_specifycounter_test.cpp
 *  @brief PutCounter `ForColor$` (one pick per colour) and `SpecifyCounter$` (one pick of a new token per kind of
 *         counter), support check, resolve and undo. Made-up copies of Call the Spirit Dragons and Exotic Pets.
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

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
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
    {"wdragon", "Name:White Dragon\nManaCost:W\nTypes:Creature Dragon\nPT:2/2\n"},
    {"wdragon2", "Name:White Dragon Two\nManaCost:W\nTypes:Creature Dragon\nPT:2/2\n"},
    {"rdragon", "Name:Red Dragon\nManaCost:R\nTypes:Creature Dragon\nPT:2/2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"dragons", "Name:Test Dragons\nManaCost:W U B R G\nTypes:Sorcery\n"
                "A:SP$ PutCounter | Choices$ Dragon.ChosenColor+YouCtrl | ChoiceTitle$ Choose a Dragon for "
                "chosenColor | CounterType$ P1P1 | CounterNum$ 1 | RememberPut$ True | ForColor$ True | "
                "SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"pets", "Name:Test Pets\nManaCost:1 W U\nTypes:Sorcery\n"
             "A:SP$ Token | TokenScript$ u_1_1_fish_unblockable | TokenAmount$ 2 | RememberTokens$ True | "
             "SubAbility$ DBPutCounter\n"
             "SVar:DBPutCounter:DB$ PutCounter | CounterTypes$ EachType_Creature.YouCtrl | Choices$ "
             "Creature.IsRemembered | SpecifyCounter$ True | SubAbility$ DBCleanup\n"
             "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 24; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (const char *name : {"White Dragon", "White Dragon Two", "Red Dragon", "Test Dragons", "Test Pets"}) {
        for (int i = 0; i < 2; ++i) {
            deck.addCard(name, "main");
        }
    }
    return deck.writeToString_Native().toStdString();
}

class T8826cTest : public ::testing::Test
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
        server.library.addTokenScript("u_1_1_fish_unblockable",
                                      "Name:Fish Token\nManaCost:no cost\nColors:blue\nTypes:Creature Fish\nPT:1/1\n");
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

    static void setCounter(Server_Player *controller, Server_Card *card, const char *type, int value)
    {
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_counter_type(type);
        cmd.set_counter_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(controller->cmdSetCardCounter(cmd, rc, ges), Response::RespOk);
    }

    static int countOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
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

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice notice = event.GetExtension(Event_GameLogNotice::ext);
                if (notice.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                    return QString::fromStdString(notice.reason());
                }
            }
        }
        return {};
    }
};

void answer(Server_Player *player, Server_Game *game, int option)
{
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_PromptResponse cmd;
    cmd.set_prompt_id(game->getPendingResolve()->promptId);
    cmd.add_option(option);
    ResponseContainer rc(0);
    GameEventStorage answered;
    ASSERT_EQ(player->cmdPromptResponse(cmd, rc, answered), Response::RespOk);
}

QStringList reasonsOf(const char *line)
{
    return rules::checkAbilityLink(rules::ScriptAbility::parse(QString::fromLatin1(line)));
}

const char *kForColor = "DB$ PutCounter | Choices$ Dragon.ChosenColor+YouCtrl | ChoiceTitle$ Choose a Dragon for "
                        "chosenColor | CounterType$ P1P1 | CounterNum$ 1 | RememberPut$ True | ForColor$ True";
const char *kSpecify = "DB$ PutCounter | CounterTypes$ EachType_Creature.YouCtrl | Choices$ Creature.IsRemembered | "
                       "SpecifyCounter$ True";

TEST_F(T8826cTest, ForColorSupport)
{
    EXPECT_EQ(reasonsOf(kForColor), QStringList{});
    // The pick must name the colour once, and the form takes one plain kind and nothing that changes the pick.
    EXPECT_FALSE(reasonsOf("DB$ PutCounter | Choices$ Dragon.YouCtrl | CounterType$ P1P1 | ForColor$ True").isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ PutCounter | Choices$ Dragon.ChosenColor+YouCtrl | CounterType$ P1P1 | ForColor$ False")
                     .isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ PutCounter | Choices$ Dragon.ChosenColor+YouCtrl | CounterType$ P1P1,P0M1 | "
                           "ForColor$ True")
                     .isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ PutCounter | Defined$ Self | Choices$ Dragon.ChosenColor+YouCtrl | "
                           "CounterType$ P1P1 | ForColor$ True")
                     .isEmpty());
    for (const char *extra : {"ChoiceAmount$ 2", "ChoiceOptional$ True", "Chooser$ Opponent", "UpTo$ True",
                              "DividedAsYouChoose$ 3", "CounterNumPerDefined$ 2", "RememberAmount$ True"}) {
        const QString line = QString::fromLatin1(kForColor) + QStringLiteral(" | ") + QString::fromLatin1(extra);
        EXPECT_FALSE(rules::checkAbilityLink(rules::ScriptAbility::parse(line)).isEmpty()) << extra;
    }
}

TEST_F(T8826cTest, SpecifyCounterSupport)
{
    EXPECT_EQ(reasonsOf(kSpecify), QStringList{});
    // A kind-set word that is not EachType_ is no longer read as a counter name.
    EXPECT_FALSE(reasonsOf("DB$ PutCounter | CounterTypes$ EachType_Creature.YouCtrl | Defined$ Self").isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ PutCounter | CounterTypes$ Creature.YouCtrl | Choices$ Creature.IsRemembered | "
                           "SpecifyCounter$ True")
                     .isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ PutCounter | CounterTypes$ EachType_Creature.YouCtrl | Choices$ Creature | "
                           "SpecifyCounter$ True")
                     .isEmpty());
    EXPECT_FALSE(reasonsOf("DB$ PutCounter | CounterTypes$ EachType_Creature.YouCtrl | Choices$ "
                           "Creature.IsRemembered | SpecifyCounter$ False")
                     .isEmpty());
    for (const char *extra : {"CounterType$ P1P1", "Defined$ Self", "ValidTgts$ Creature", "RememberPut$ True",
                              "ChoiceAmount$ 2", "Chooser$ Opponent", "ChoiceTitle$ Pick"}) {
        const QString line = QString::fromLatin1(kSpecify) + QStringLiteral(" | ") + QString::fromLatin1(extra);
        EXPECT_FALSE(rules::checkAbilityLink(rules::ScriptAbility::parse(line)).isEmpty()) << extra;
    }
}

TEST_F(T8826cTest, BothCardsReportNoGap)
{
    for (const char *path : {"dragons", "pets"}) {
        const rules::CardScript script = rules::CardScript::parse(
            QString::fromLatin1(qstrcmp(path, "dragons") == 0 ? kScripts[4][1] : kScripts[5][1]));
        const rules::FaceSupport s = rules::checkSupport(script.faces[0]);
        ASSERT_EQ(s.abilities.size(), 1) << path;
        EXPECT_TRUE(s.abilities[0].supported) << path << ": " << s.abilities[0].reasons.join(", ").toStdString();
    }
}

TEST_F(T8826cTest, ForColorPutsOneCounterOnTheDragonOfEachColourAndUndoRemovesThem)
{
    startGame();
    Server_Card *white = put(players[0], "White Dragon");
    Server_Card *red = put(players[0], "Red Dragon");
    ASSERT_TRUE(white && red);
    Server_Card *spell = put(players[0], "Test Dragons", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr); // one Dragon of each colour: nothing to ask
    EXPECT_EQ(countOf(white, "p1p1"), 1);
    EXPECT_EQ(countOf(red, "p1p1"), 1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(countOf(white, "p1p1"), 0);
    EXPECT_EQ(countOf(red, "p1p1"), 0);
}

TEST_F(T8826cTest, ForColorAsksOnlyForAColourWithSeveralDragons)
{
    startGame();
    Server_Card *whiteOne = put(players[0], "White Dragon");
    Server_Card *whiteTwo = put(players[0], "White Dragon Two");
    Server_Card *red = put(players[0], "Red Dragon");
    ASSERT_TRUE(whiteOne && whiteTwo && red);
    Server_Card *spell = put(players[0], "Test Dragons", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains(QLatin1String("white")));
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    answer(players[0], game, 1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    const int ones = countOf(whiteOne, "p1p1");
    const int twos = countOf(whiteTwo, "p1p1");
    EXPECT_EQ(ones + twos, 1);
    EXPECT_EQ(twos, 1); // option 1 is the second Dragon
    EXPECT_EQ(countOf(red, "p1p1"), 1);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    EXPECT_EQ(countOf(whiteOne, "p1p1") + countOf(whiteTwo, "p1p1") + countOf(red, "p1p1"), 0);
}

TEST_F(T8826cTest, SpecifyCounterPutsEachKindOnATokenOfTheCastersPickAndUndoRemovesThem)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    Server_Card *other = put(players[1], "Test Bear"); // not yours: its counters are not counted
    ASSERT_TRUE(bear && other);
    setCounter(players[0], bear, "vigilance", 1);
    setCounter(players[0], bear, "reach", 2);
    setCounter(players[1], other, "trample", 1);
    Server_Card *spell = put(players[0], "Test Pets", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // Two kinds (reach, vigilance, in that order), two tokens: the first kind goes on token 1, the second on token 0.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(players[0], game, 1);
    answer(players[0], game, 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    QList<Server_Card *> fish;
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (c->getName() == QLatin1String("Fish Token")) {
            fish.append(c);
        }
    }
    ASSERT_EQ(fish.size(), 2);
    EXPECT_EQ(countOf(fish[1], "reach"), 1); // one counter of the kind, not the bear's two
    EXPECT_EQ(countOf(fish[0], "vigilance"), 1);
    EXPECT_EQ(countOf(fish[0], "reach"), 0);
    EXPECT_EQ(countOf(fish[1], "vigilance"), 0);
    EXPECT_EQ(countOf(fish[0], "trample") + countOf(fish[1], "trample"), 0);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(players[0], undone), Response::RespOk);
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        EXPECT_NE(c->getName(), QLatin1String("Fish Token"));
    }
    EXPECT_EQ(countOf(bear, "vigilance"), 1);
    EXPECT_EQ(countOf(bear, "reach"), 2);
}

TEST_F(T8826cTest, SpecifyCounterWithNoCountersOnYourCreaturesPutsNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Pets", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    int fish = 0;
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        fish += c->getName() == QLatin1String("Fish Token");
        EXPECT_TRUE(c->getCounters().isEmpty());
    }
    EXPECT_EQ(fish, 2);
}

} // namespace
