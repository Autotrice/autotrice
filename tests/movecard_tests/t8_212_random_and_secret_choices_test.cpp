/** @file t8_212_random_and_secret_choices_test.cpp
 *  @brief Secret group ChooseNumber (Wheel of Misfortune, Menacing Ogre, Expert-Level Safe, Goblin Game): each player
 *         answers a private prompt, the numbers are revealed together, and the script's results run per player. The
 *         card scripts are the real Forge files (FORGE_CARDSFOLDER).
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

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_game_say.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
// Grouped test: `RNG_Abstract *rng` is defined once for the group (movecard_rng.cpp); flash-gate looks for this
// mention.
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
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

// Made up: the TargetedAndYou chooser set with a match result, which only Expert-Level Safe prints.
const char *kSafe = "Name:Test Safe\nManaCost:1 G\nTypes:Sorcery\n"
                    "A:SP$ TargetOnly | ValidTgts$ Opponent | SubAbility$ Pick\n"
                    "SVar:Pick:DB$ ChooseNumber | Defined$ TargetedAndYou | Secretly$ True | Min$ 1 | Max$ 3 | "
                    "MatchedAbility$ Win | UnmatchedAbility$ Lose\n"
                    "SVar:Win:DB$ GainLife | Defined$ You | LifeAmount$ 5\n"
                    "SVar:Lose:DB$ LoseLife | Defined$ You | LifeAmount$ 2\n";

// Made up: a second target after the choice, so the opponent is not the spell's only target.
const char *kTwo = "Name:Test Two\nManaCost:1 G\nTypes:Sorcery\n"
                   "A:SP$ TargetOnly | ValidTgts$ Opponent | SubAbility$ Pick\n"
                   "SVar:Pick:DB$ ChooseNumber | Defined$ TargetedAndYou | Secretly$ True | Min$ 1 | Max$ 3 | "
                   "MatchedAbility$ Win | UnmatchedAbility$ Lose | SubAbility$ Zap\n"
                   "SVar:Win:DB$ GainLife | Defined$ You | LifeAmount$ 5\n"
                   "SVar:Lose:DB$ LoseLife | Defined$ You | LifeAmount$ 2\n"
                   "SVar:Zap:DB$ Destroy | ValidTgts$ Creature\n";

const char *kReal[] = {"w/wheel_of_misfortune.txt", "m/menacing_ogre.txt", "e/expert_level_safe.txt",
                       "g/goblin_game.txt"};

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

QStringList reasonsOf(const QString &file)
{
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(realScript(file)).faces.first());
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    return reasons;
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

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Wheel of Misfortune", "Menacing Ogre", "Expert-Level Safe", "Goblin Game", "Test Safe",
                             "Test Safe", "Test Two", "Test Hexproofer"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class SecretNumberTest : public ::testing::Test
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
        if (realScript(kReal[0]).isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        server.library.addScript("forest", "Name:Forest\nTypes:Basic Land Forest\n");
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        server.library.addScript("safe", kSafe);
        server.library.addScript("two", kTwo);
        server.library.addScript("hexproofer", "Name:Test Hexproofer\nManaCost:2\nTypes:Enchantment\n"
                                               "S:Mode$ Continuous | Affected$ You | AddKeyword$ Hexproof\n");
        for (const char *file : kReal) {
            server.library.addScript(file, realScript(file));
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

    void startGame(int seats = 2)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = seats,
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
        for (int i = 0; i < seats; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < seats; ++i) {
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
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

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode bidAnswer(Server_Player *player, unsigned promptId, int amount, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_amount(amount);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// Resolves @p card (a permanent spell) and then the enters trigger it offers.
    void resolveWithEnters(Server_Card *card)
    {
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], card, ges), Response::RespOk);
        game->takeResolveEntered(); // what the command handler does after a permanent spell's resolve
        game->offerTriggers(ges);
        Server_Card *trigger = zone(players[0], ZoneNames::STACK)->getCards().value(0);
        ASSERT_NE(trigger, nullptr) << "no enters trigger was offered";
        GameEventStorage ev;
        ASSERT_EQ(resolve(players[0], trigger, ev), Response::RespOk);
    }

    /// Draws an arrow from @p spell, the caster's, to @p target.
    void aim(const Server_Card *spell, const Server_Player *target)
    {
        Command_CreateArrow toPlayer;
        toPlayer.set_start_player_id(players[0]->getPlayerId());
        toPlayer.set_start_zone(ZoneNames::STACK);
        toPlayer.set_start_card_id(spell->getId());
        toPlayer.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(toPlayer, rc, ges), Response::RespOk);
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }

    static Response::ResponseCode number(Server_Player *player, unsigned promptId, int value, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.add_amount(value);
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }
};

QString said(const GameEventStorage &ges)
{
    QString all;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameSay::ext)) {
            all += QString::fromStdString(event.GetExtension(Event_GameSay::ext).message());
        }
    }
    return all;
}

QString noticed(const GameEventStorage &ges)
{
    QString all;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            all += QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
        }
    }
    return all;
}

// A free number is an amount; a number from a short list is the option at (number - 1).
#define NUMBER(who, value)                                                                                             \
    do {                                                                                                               \
        ASSERT_NE(game->getPendingResolve(), nullptr);                                                                 \
        ASSERT_EQ(game->getPendingResolve()->responderId, players[who]->getPlayerId());                                \
        ASSERT_EQ(number(players[who], game->getPendingResolve()->promptId, value, last), Response::RespOk)            \
            << said(last).toStdString();                                                                               \
    } while (false)

TEST(SecretNumberSupport, TheRealScriptsAreSupported)
{
    if (realScript(kReal[0]).isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *file : {"w/wheel_of_misfortune.txt", "m/menacing_ogre.txt", "g/goblin_game.txt"}) {
        EXPECT_EQ(reasonsOf(file).join(QStringLiteral(", ")).toStdString(), "") << file;
    }
    // The secret choice itself is closed; the card's exile pile is what still blocks it.
    EXPECT_EQ(reasonsOf("e/expert_level_safe.txt").join(QStringLiteral(", ")).toStdString(),
              "param:Sacrifice.SacValid-missing, param:ChangeZoneAll.ChangeNum, expr:ChangeZone.ChangeNum");
}

TEST_F(SecretNumberTest, WheelDamagesTheHighestAndRefillsEveryoneButTheLowest)
{
    startGame();
    Server_Card *wheel = put(players[0], "Wheel of Misfortune", ZoneNames::STACK);
    const int mine = handSize(players[0]);
    const int theirs = handSize(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], wheel, ges), Response::RespOk);
    GameEventStorage last;
    NUMBER(0, 4);
    EXPECT_EQ(players[0]->getLifeTotal(), 40) << "nothing happens before every number is in";
    NUMBER(1, 2);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(said(last).contains("A: 4, B: 2")) << said(last).toStdString();
    EXPECT_EQ(players[0]->getLifeTotal(), 36);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(handSize(players[0]), 7);
    EXPECT_EQ(handSize(players[1]), theirs);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(handSize(players[0]), mine);
    EXPECT_EQ(handSize(players[1]), theirs);
}

TEST_F(SecretNumberTest, OgreMakesTheHighestLoseThatMuchLife)
{
    startGame();
    Server_Card *ogre = put(players[0], "Menacing Ogre", ZoneNames::STACK);
    resolveWithEnters(ogre);
    GameEventStorage last;
    NUMBER(0, 1);
    NUMBER(1, 3);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 37);
    Server_Card *onBoard = zone(players[0], ZoneNames::TABLE)->getCards().value(0);
    ASSERT_NE(onBoard, nullptr);
    EXPECT_EQ(onBoard->getCounter(onBoard->counterIdForType(QStringLiteral("P1P1"))), 0)
        << "the caster is not among the highest";
}

TEST_F(SecretNumberTest, OgreGetsCountersWhenItsControllerTiesForHighest)
{
    startGame();
    Server_Card *ogre = put(players[0], "Menacing Ogre", ZoneNames::STACK);
    resolveWithEnters(ogre);
    GameEventStorage last;
    NUMBER(0, 2);
    NUMBER(1, 2);
    EXPECT_EQ(players[0]->getLifeTotal(), 38);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    Server_Card *onBoard = zone(players[0], ZoneNames::TABLE)->getCards().value(0);
    ASSERT_NE(onBoard, nullptr);
    EXPECT_EQ(onBoard->getCounter(onBoard->counterIdForType(QStringLiteral("P1P1"))), 2)
        << onBoard->getAnnotation().toStdString();
}

TEST_F(SecretNumberTest, GoblinGameLosesTheNumberThenHalfForTheFewest)
{
    startGame();
    Server_Card *goblins = put(players[0], "Goblin Game", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], goblins, ges), Response::RespOk);
    GameEventStorage last;
    NUMBER(0, 3);
    NUMBER(1, 5);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 18) << "40 - 3, then half of 37 rounded up";
    EXPECT_EQ(players[1]->getLifeTotal(), 35);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(SecretNumberTest, TargetedAndYouRunsTheMatchedOrUnmatchedResult)
{
    startGame();
    for (const auto &[theirs, life] : {std::pair{2, 45}, std::pair{3, 43}}) {
        Server_Card *safe = put(players[0], "Test Safe", ZoneNames::STACK);
        aim(safe, players[1]);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], safe, ges), Response::RespOk);
        for (const auto &[who, value] : {std::pair{0, 2}, std::pair{1, theirs}}) {
            ASSERT_NE(game->getPendingResolve(), nullptr);
            ASSERT_EQ(game->getPendingResolve()->responderId, players[who]->getPlayerId());
            GameEventStorage picked;
            ASSERT_EQ(answer(players[who], game->getPendingResolve()->promptId, {unsigned(value - 1)}, picked),
                      Response::RespOk);
        }
        EXPECT_EQ(players[0]->getLifeTotal(), life) << "a match gains 5, anything else then loses 2";
    }
}

TEST_F(SecretNumberTest, ATargetThatBecomesIllegalFizzlesTheSpell)
{
    startGame();
    Server_Card *safe = put(players[0], "Test Safe", ZoneNames::STACK);
    aim(safe, players[1]);
    put(players[1], "Test Hexproofer");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], safe, ges), Response::RespOk) << said(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nobody is asked for a number";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_TRUE(noticed(ges).contains("fizzled")) << noticed(ges).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
}

TEST_F(SecretNumberTest, ATargetedPlayerWhoLeavesFizzlesTheSpell)
{
    startGame(3);
    Server_Card *safe = put(players[0], "Test Safe", ZoneNames::STACK);
    aim(safe, players[1]);
    ResponseContainer rc(0);
    GameEventStorage left;
    ASSERT_EQ(players[1]->cmdConcede(Command_Concede(), rc, left), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], safe, ges), Response::RespOk) << said(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nobody is asked for a number";
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
}

TEST_F(SecretNumberTest, AnIllegalTargetIsLeftOutWhileAnotherTargetIsLegal)
{
    startGame();
    Server_Card *two = put(players[0], "Test Two", ZoneNames::STACK);
    Server_Card *bear = put(players[0], "Test Bear");
    aim(two, players[1]);
    ASSERT_EQ(arrow(players[0], two, bear), Response::RespOk);
    put(players[1], "Test Hexproofer");
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], two, ges), Response::RespOk) << said(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    GameEventStorage picked;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {1u}, picked), Response::RespOk)
        << said(picked).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "the opponent is not asked";
    EXPECT_EQ(players[0]->getLifeTotal(), 45) << "a lone number matches itself";
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().isEmpty()) << "the legal target is still destroyed";
}

TEST_F(SecretNumberTest, WheelTiesForHighestAreAllDamagedAndRefilled)
{
    startGame(3);
    Server_Card *wheel = put(players[0], "Wheel of Misfortune", ZoneNames::STACK);
    const int third = handSize(players[2]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], wheel, ges), Response::RespOk);
    GameEventStorage last;
    NUMBER(0, 5);
    NUMBER(1, 5);
    NUMBER(2, 1);
    EXPECT_EQ(players[0]->getLifeTotal(), 35);
    EXPECT_EQ(players[1]->getLifeTotal(), 35);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
    EXPECT_EQ(handSize(players[0]), 7);
    EXPECT_EQ(handSize(players[1]), 7);
    EXPECT_EQ(handSize(players[2]), third);
}

TEST_F(SecretNumberTest, WheelWithEveryNumberTiedDiscardsNothing)
{
    startGame();
    Server_Card *wheel = put(players[0], "Wheel of Misfortune", ZoneNames::STACK);
    const int mine = handSize(players[0]);
    const int theirs = handSize(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], wheel, ges), Response::RespOk);
    GameEventStorage last;
    NUMBER(0, 3);
    NUMBER(1, 3);
    EXPECT_EQ(players[0]->getLifeTotal(), 37);
    EXPECT_EQ(players[1]->getLifeTotal(), 37);
    EXPECT_EQ(handSize(players[0]), mine);
    EXPECT_EQ(handSize(players[1]), theirs);
}

TEST_F(SecretNumberTest, WheelWithAllZeroesDealsNoDamage)
{
    startGame();
    Server_Card *wheel = put(players[0], "Wheel of Misfortune", ZoneNames::STACK);
    const int mine = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], wheel, ges), Response::RespOk);
    GameEventStorage last;
    NUMBER(0, 0);
    NUMBER(1, 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(handSize(players[0]), mine);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1) << "the spell resolved";
}

TEST(SecretNumberSupport, AGroupSecretNumberWithNoResultStaysManual)
{
    const char *script = "Name:Test Blind\nManaCost:1\nTypes:Sorcery\n"
                         "A:SP$ ChooseNumber | Defined$ Player | Secretly$ True\n";
    const rules::FaceSupport support = rules::checkSupport(rules::CardScript::parse(script).faces.first());
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:ChooseNumber.Secretly")))
        << reasons.join(QStringLiteral(", ")).toStdString();
}

} // namespace
