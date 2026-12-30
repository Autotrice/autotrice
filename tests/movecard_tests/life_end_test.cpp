/** @file life_end_test.cpp
 *  @brief Tests for LosesGame, WinsGame, SetLife and Poison (LIFE-END): the support check, the concede offer that never
 *         ends the game by itself, and the life and poison changes with undo. Scripts are made-up cards.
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

#include <QCoreApplication>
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

// This test is built into a grouped binary; its `RNG_Abstract *rng = nullptr;` lives in card_effects_test.cpp.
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
    {"lose", "Name:Test Lose\nManaCost:2 U\nTypes:Sorcery\nA:SP$ LosesGame | Defined$ You\n"},
    {"win", "Name:Test Win\nManaCost:2 U\nTypes:Sorcery\nA:SP$ WinsGame | Defined$ You\n"},
    {"setlife", "Name:Test SetLife\nManaCost:2 U\nTypes:Sorcery\nA:SP$ SetLife | Defined$ You | LifeAmount$ 7\n"},
    {"poison", "Name:Test Poison\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Poison | Defined$ You | Num$ 3\n"},
    // C1-5: "draw cards, then if your library has no cards in it, you win" (the gate is read after the draw).
    {"ultall", "Name:Test UltAll\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ N | SubAbility$ Win\n"
               "SVar:Win:DB$ WinsGame | Defined$ You | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0\n"
               "SVar:X:Count$ValidLibrary Card.YouOwn\nSVar:N:Count$ValidLibrary Card.YouOwn\n"},
    {"ultleave", "Name:Test UltLeave\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ N | SubAbility$ Win\n"
                 "SVar:Win:DB$ WinsGame | Defined$ You | ConditionCheckSVar$ X | ConditionSVarCompare$ EQ0\n"
                 "SVar:X:Count$ValidLibrary Card.YouOwn\nSVar:N:Count$ValidLibrary Card.YouOwn/Minus.1\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // S5c: the can't-lose layer of a GameLoss replacement.
    {"cantlose", "Name:Test CantLose\nManaCost:3\nTypes:Artifact\n"
                 "R:Event$ GameLoss | ActiveZones$ Battlefield | ValidPlayer$ You | Layer$ CantHappen | "
                 "Description$ You can't lose the game.\n"},
    {"oppcantlose", "Name:Test OppCantLose\nManaCost:3\nTypes:Artifact\n"
                    "R:Event$ GameLoss | ActiveZones$ Battlefield | ValidPlayer$ Opponent | Layer$ CantHappen | "
                    "Description$ Your opponents can't lose the game.\n"},
    {"zerolifeonly", "Name:Test ZeroLifeOnly\nManaCost:3\nTypes:Artifact\n"
                     "R:Event$ GameLoss | ActiveZones$ Battlefield | ValidPlayer$ You | "
                     "ValidLoseReason$ LifeReachedZero | Layer$ CantHappen | "
                     "Description$ You don't lose the game for having 0 or less life.\n"},
    // S5c: a damage floor (Worship).
    {"worship", "Name:Test Worship\nManaCost:2 W\nTypes:Enchantment\n"
                "R:Event$ LifeReduced | ActiveZones$ Battlefield | ValidPlayer$ You.lifeGE1 | Result$ LT1 | "
                "IsDamage$ True | ReplaceWith$ ReduceLoss | "
                "Description$ Damage that would reduce your life total to less than 1 reduces it to 1 instead.\n"
                "SVar:ReduceLoss:DB$ ReplaceEffect | VarName$ Amount | VarValue$ X\n"
                "SVar:X:ReplaceCount$Amount/LimitMax.Difference\n"
                "SVar:Difference:Count$YourLifeTotal/Minus.1\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | Defined$ Player.Opponent | NumDmg$ 5\n"},
    {"drain", "Name:Test Drain\nManaCost:B\nTypes:Sorcery\nA:SP$ LoseLife | Defined$ Player.Opponent | "
              "LifeAmount$ 5\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Lose", "Test Win", "Test SetLife", "Test Poison", "Test UltAll", "Test UltLeave", "Test CantLose",
          "Test OppCantLose", "Test ZeroLifeOnly", "Test Worship", "Test Bolt", "Test Drain"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class LifeEndTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};
    bool commanderRules = false;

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
                          .commanderRules = commanderRules,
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
};

TEST_F(LifeEndTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ LosesGame | Defined$ You")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ WinsGame | Defined$ You")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ LosesGame")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ SetLife | Defined$ You | LifeAmount$ 20")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ Poison | ValidTgts$ Opponent | Num$ 1")), QStringList{});
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ SetLife | Defined$ You")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Poison | Defined$ You")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ Poison | Defined$ You | Num$ Z")).isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ LosesGame | Bogus$ 1")).isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ SetLife | PlayerChoices$ Player | ChoiceAmount$ Any")).isEmpty());
    for (const char *api : {"LosesGame", "WinsGame", "SetLife", "Poison"}) {
        EXPECT_NE(EffectHandlerRegistry::instance().find(QString::fromLatin1(api)), nullptr) << api;
    }
}

TEST_F(LifeEndTest, LosesGameOffersConcedeAndDecliningChangesNothing)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Lose", ZoneNames::STACK), ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    EXPECT_EQ(ask.prompt().kind(), ServerInfo_Prompt::CONFIRM);
    ASSERT_EQ(ask.prompt().options_size(), 2);
    EXPECT_EQ(players[0]->getConceded(), false);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {1}, done), Response::RespOk); // keep playing
    QCoreApplication::processEvents();
    EXPECT_FALSE(players[0]->getConceded());
    EXPECT_TRUE(game->getGameStarted());
    bool noticed = false;
    for (const auto *item : done.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        noticed = noticed ||
                  (event.HasExtension(Event_GameLogNotice::ext) &&
                   event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::GAME_END_EFFECT);
    }
    EXPECT_TRUE(noticed);
}

// S5c: a `GameLoss | Layer$ CantHappen` line keeps its player in the game: the loss does nothing at all.
TEST_F(LifeEndTest, ACantLosePermanentTakesTheLossAway)
{
    startGame();
    put(players[0], "Test CantLose", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Lose", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_FALSE(requestOf(ges).has_prompt());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(players[0]->getConceded());
}

// #3913: while it is phased out, it shields nobody: the loss asks its player as usual.
TEST_F(LifeEndTest, APhasedOutCantLosePermanentShieldsNobody)
{
    startGame();
    put(players[0], "Test CantLose", ZoneNames::TABLE)->setPhasedOut(true);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Lose", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_TRUE(requestOf(ges).has_prompt());
}

TEST_F(LifeEndTest, AnOpponentsCantLoseLineShieldsTheOtherPlayer)
{
    startGame();
    put(players[1], "Test OppCantLose", ZoneNames::TABLE); // "your opponents can't lose": A can't
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Lose", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_FALSE(requestOf(ges).has_prompt());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

// A shield for one reason (0 life) does not stop a "you lose the game" effect, which names no reason.
TEST_F(LifeEndTest, AZeroLifeOnlyShieldDoesNotStopAnExplicitLoss)
{
    startGame();
    put(players[0], "Test ZeroLifeOnly", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Lose", ZoneNames::STACK), ges), Response::RespOk);
    ASSERT_TRUE(requestOf(ges).has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], requestOf(ges).prompt().prompt_id(), {1}, done), Response::RespOk);
    QCoreApplication::processEvents();
    EXPECT_FALSE(players[0]->getConceded());
}

TEST_F(LifeEndTest, LosesGameConcedesOnlyWhenAccepted)
{
    int argc = 1;
    char name[] = "life_end_test";
    char *argv[] = {name, nullptr};
    QCoreApplication app(argc, argv); // the deferred concede runs on the event loop
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], put(players[1], "Test Lose", ZoneNames::STACK), ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    GameEventStorage done;
    ASSERT_EQ(answer(players[1], ask.prompt().prompt_id(), {0}, done), Response::RespOk); // concede
    EXPECT_FALSE(players[1]->getConceded()); // not while the resolve is still running
    QCoreApplication::processEvents();
    EXPECT_TRUE(players[1]->getConceded());
    EXPECT_TRUE(game->getGameStarted()); // two players are left
}

TEST_F(LifeEndTest, WinsGameOffersOpponentsAConcede)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Win", ZoneNames::STACK), ges), Response::RespOk);
    const Event_PromptRequest first = requestOf(ges);
    ASSERT_TRUE(first.has_prompt());
    GameEventStorage second;
    ASSERT_EQ(answer(players[1], first.prompt().prompt_id(), {1}, second), Response::RespOk); // B declines
    const Event_PromptRequest next = requestOf(second);
    ASSERT_TRUE(next.has_prompt());
    GameEventStorage done;
    ASSERT_EQ(answer(players[2], next.prompt().prompt_id(), {1}, done), Response::RespOk); // C declines
    QCoreApplication::processEvents();
    for (auto *p : players) {
        EXPECT_FALSE(p->getConceded());
    }
    EXPECT_TRUE(game->getGameStarted());
}

// C1-5: the resolve pauses before the gated win, reads the gate after the draw, and only then asks the concede
// question.
TEST_F(LifeEndTest, GatedWinAfterDrawingTheWholeLibraryOffersTheConcede)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test UltAll", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().size(), 0);
    // The pause is not a question: the concede question for the other players is what waits on the game.
    const PendingResolve *first = game->getPendingResolve();
    ASSERT_NE(first, nullptr);
    EXPECT_EQ(first->responderId, players[1]->getPlayerId());
    bool partial = false;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        partial = partial || (event.HasExtension(Event_GameLogNotice::ext) &&
                              event.GetExtension(Event_GameLogNotice::ext).notice_type() ==
                                  Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
    }
    EXPECT_FALSE(partial);
    GameEventStorage second;
    ASSERT_EQ(answer(players[1], first->promptId, {1}, second), Response::RespOk); // B keeps playing
    const PendingResolve *next = game->getPendingResolve();
    ASSERT_NE(next, nullptr);
    EXPECT_EQ(next->responderId, players[2]->getPlayerId());
    GameEventStorage done;
    ASSERT_EQ(answer(players[2], next->promptId, {1}, done), Response::RespOk); // C keeps playing
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    for (auto *p : players) {
        EXPECT_FALSE(p->getConceded());
    }
    EXPECT_TRUE(game->getGameStarted());
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().size(), 0);
    const int handAfter = players[0]->getZones().value(ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_GT(players[0]->getZones().value(ZoneNames::DECK)->getCards().size(), 0);
    EXPECT_LT(players[0]->getZones().value(ZoneNames::HAND)->getCards().size(), handAfter);
}

TEST_F(LifeEndTest, GatedWinWithACardLeftInTheLibraryDoesNothing)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test UltLeave", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::DECK)->getCards().size(), 1);
    EXPECT_FALSE(requestOf(ges).has_prompt());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

// S5c: a LifeReduced line limits damage so the total does not drop below its floor (Worship).
TEST_F(LifeEndTest, ADamageFloorLimitsDamageAndUndoes)
{
    startGame();
    put(players[1], "Test Worship", ZoneNames::TABLE);
    GameEventStorage setup;
    players[1]->changeLife(-39, setup); // 40 -> 1
    ASSERT_EQ(players[1]->getLifeTotal(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Bolt", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 1) << "5 damage from 1 life is limited to 0";
    EXPECT_EQ(players[2]->getLifeTotal(), 35) << "the other opponent takes it normally";
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[2]->getLifeTotal(), 40) << "the damage is undone";
}

TEST_F(LifeEndTest, WithoutTheFloorTheDamageGoesBelowZero)
{
    startGame();
    GameEventStorage setup;
    players[1]->changeLife(-39, setup);
    ASSERT_EQ(players[1]->getLifeTotal(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Bolt", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), -4);
}

// The floor names IsDamage$ True: an ordinary life loss is not limited by it.
TEST_F(LifeEndTest, ADamageFloorDoesNotLimitOrdinaryLifeLoss)
{
    startGame();
    put(players[1], "Test Worship", ZoneNames::TABLE);
    GameEventStorage setup;
    players[1]->changeLife(-39, setup);
    ASSERT_EQ(players[1]->getLifeTotal(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Drain", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), -4);
}

TEST_F(LifeEndTest, SetLifeChangesTheTotalAndUndoes)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test SetLife", ZoneNames::STACK), ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 7);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(LifeEndTest, PoisonAddsCountersAndUndoes)
{
    commanderRules = true;
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Poison", ZoneNames::STACK), ges), Response::RespOk);
    const int id = players[0]->getPoisonCounterId();
    ASSERT_NE(id, -1);
    EXPECT_EQ(players[0]->getCounters().value(id)->getCount(), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(id)->getCount(), 0);
}

} // namespace
