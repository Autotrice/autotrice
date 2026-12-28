/** @file t8_616_other_static_restrictions_test.cpp
 *  @brief T8-616: `IgnoreEffectCost$ N` on a "players can't search libraries" static (Leonin Arbiter). Any player may
 *         pay {N}, a special action, to ignore that permanent's effect until end of turn. The real Forge script is read
 *         from FORGE_CARDSFOLDER.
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
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/cant_target.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// Built standalone, so this file defines the global the server library draws from.
RNG_Abstract *rng = nullptr;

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

QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const QString kArbiter = QStringLiteral("l/leonin_arbiter.txt");

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Leonin Arbiter", "Leonin Arbiter", "Test Tutor", "Test Tutor", "Test Tutor"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class IgnoreEffectTest : public ::testing::Test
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
        if (realScript(kArbiter).isEmpty()) {
            GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
        }
        rng = &testRng;
        server.library.addScript("leonin arbiter", realScript(kArbiter));
        server.library.addScript("tutor", "Name:Test Tutor\nManaCost:1 G\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ "
                                          "Library | Destination$ Hand | ChangeType$ Creature | Reveal$ True\n");
        server.library.addScript("bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n");
        for (int i = 0; i < 2; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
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
                          .startingLifeTotal = 20,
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

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name);
    }

    static Server_Card *move(Server_Player *player, const QString &name, const char *to)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove card;
                card.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&card}, zone(player, to), 0, 0), Response::RespOk);
                return zone(player, to)->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c->getCount();
            }
        }
        return -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                c->setCount(value);
                return;
            }
        }
        ADD_FAILURE() << "no pool counter";
    }

    static Response::ResponseCode
    ignore(Server_Player *player, const Server_Player *controller, const Server_Card *card)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_player_id(controller->getPlayerId());
        cmd.set_ignore_effect(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdActivateAbility(cmd, rc, ges);
    }

    static Response::ResponseCode undoMana(Server_Player *player)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoMana(cmd, rc, ges);
    }

    /// Answers an open search by finding nothing, so the resolution finishes and can be undone.
    static void failToFind(Server_Player *player, const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext)) {
                Command_PromptResponse cmd;
                cmd.set_prompt_id(event.GetExtension(Event_PromptRequest::ext).prompt().prompt_id());
                ResponseContainer rc(0);
                GameEventStorage answered;
                EXPECT_EQ(player->cmdPromptResponse(cmd, rc, answered), Response::RespOk);
                return;
            }
        }
        ADD_FAILURE() << "no search prompt";
    }

    /// Casts and resolves a tutor, then undoes it; true when a search prompt opened.
    static bool searchOpens(Server_Game *game, Server_Player *player)
    {
        Server_Card *spell = move(player, "Test Tutor", ZoneNames::STACK);
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdResolveCard(cmd, rc, ges), Response::RespOk);
        const bool opened = game->getPendingResolve() != nullptr;
        if (opened) {
            failToFind(player, ges);
        }
        Command_UndoResolve undo;
        GameEventStorage undoEvents;
        EXPECT_EQ(player->cmdUndoResolve(undo, rc, undoEvents), Response::RespOk);
        // Back to the library, so the next call finds a tutor.
        Server_CardZone *stack = zone(player, ZoneNames::STACK);
        if (!stack->getCards().isEmpty()) {
            CardToMove back;
            back.set_card_id(stack->getCards().last()->getId());
            GameEventStorage moveEvents;
            EXPECT_EQ(player->moveCard(moveEvents, stack, {&back}, zone(player, ZoneNames::DECK), 0, 0),
                      Response::RespOk);
        }
        return opened;
    }
};

TEST_F(IgnoreEffectTest, ArbiterScriptIsSupportedAndOtherCostFormsStayRefused)
{
    const auto parse = [](const QString &cost) {
        return rules::LibrarySearchStatic::parse(rules::ScriptAbility::parse(
            QStringLiteral("Mode$ Continuous | Affected$ Player | AddKeyword$ CantSearchLibrary | IgnoreEffectCost$ ") +
            cost));
    };
    EXPECT_TRUE(parse("2").supported());
    EXPECT_EQ(parse("2").ignoreCost, 2);
    for (const char *other : {"Sac<1/Permanent>", "ExileFromGrave<3/Card>", "0", "X", "1 W", ""}) {
        EXPECT_FALSE(parse(other).supported()) << other;
    }
}

TEST_F(IgnoreEffectTest, PayingLetsOnlyThePayerSearchAndUndoRefunds)
{
    Server_Card *arbiter = move(players[0], "Leonin Arbiter", ZoneNames::TABLE);
    EXPECT_FALSE(searchOpens(game, players[1]));
    setPool(players[1], "x", 3);
    ASSERT_EQ(ignore(players[1], players[0], arbiter), Response::RespOk);
    EXPECT_EQ(pool(players[1], "x"), 1);
    EXPECT_TRUE(searchOpens(game, players[1]));
    EXPECT_FALSE(searchOpens(game, players[0])) << "only the player who paid ignores it";
}

TEST_F(IgnoreEffectTest, UndoManaRefundsAndRestoresTheRestriction)
{
    Server_Card *arbiter = move(players[0], "Leonin Arbiter", ZoneNames::TABLE);
    setPool(players[0], "x", 2);
    ASSERT_EQ(ignore(players[0], players[0], arbiter), Response::RespOk);
    ASSERT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 2);
    EXPECT_FALSE(searchOpens(game, players[0]));
}

TEST_F(IgnoreEffectTest, UndoManaIsRefusedOnceTheSearchHappened)
{
    Server_Card *arbiter = move(players[0], "Leonin Arbiter", ZoneNames::TABLE);
    setPool(players[0], "x", 2);
    ASSERT_EQ(ignore(players[0], players[0], arbiter), Response::RespOk);
    Server_Card *spell = move(players[0], "Test Tutor", ZoneNames::STACK);
    Command_ResolveCard cmd;
    cmd.set_card_id(spell->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_NE(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 0);
    failToFind(players[0], ges);
    EXPECT_NE(undoMana(players[0]), Response::RespOk);
    // Undoing the resolution takes the use back, so the payment can be undone again.
    Command_UndoResolve undo;
    GameEventStorage undoEvents;
    ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoEvents), Response::RespOk);
    EXPECT_EQ(undoMana(players[0]), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 2);
}

TEST_F(IgnoreEffectTest, RefusedWithoutTheManaAndWithoutSuchAStatic)
{
    Server_Card *arbiter = move(players[0], "Leonin Arbiter", ZoneNames::TABLE);
    Server_Card *bear = move(players[0], "Test Bear", ZoneNames::TABLE);
    setPool(players[0], "x", 1);
    EXPECT_NE(ignore(players[0], players[0], arbiter), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 1);
    setPool(players[0], "x", 4);
    EXPECT_NE(ignore(players[0], players[0], bear), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 4);
    EXPECT_FALSE(searchOpens(game, players[0]));
    // Paying twice for the same permanent is refused: it would buy nothing.
    ASSERT_EQ(ignore(players[0], players[0], arbiter), Response::RespOk);
    EXPECT_NE(ignore(players[0], players[0], arbiter), Response::RespOk);
    EXPECT_EQ(pool(players[0], "x"), 2);
}

TEST_F(IgnoreEffectTest, EachArbiterIsPaidSeparatelyAndTheIgnoreEndsWithTheTurn)
{
    Server_Card *first = move(players[0], "Leonin Arbiter", ZoneNames::TABLE);
    Server_Card *second = move(players[0], "Leonin Arbiter", ZoneNames::TABLE);
    setPool(players[0], "x", 4);
    ASSERT_EQ(ignore(players[0], players[0], first), Response::RespOk);
    EXPECT_FALSE(searchOpens(game, players[0]));
    ASSERT_EQ(ignore(players[0], players[0], second), Response::RespOk);
    EXPECT_TRUE(searchOpens(game, players[0]));
    Command_NextTurn next;
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdNextTurn(next, rc, ges), Response::RespOk);
    EXPECT_FALSE(searchOpens(game, players[0]));
}

} // namespace
