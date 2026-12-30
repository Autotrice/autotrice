/** @file t8_kw_mayflashsac_test.cpp
 *  @brief `K:MayFlashSac`: the spell may be cast as though it had flash; if the cast needed that, the permanent it
 *         becomes is sacrificed at the end of the turn (a delayed trigger). Uses made-up scripts only.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
#include "game/server_counter.h"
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
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
    QList<int> notices;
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"sacreflex", "Name:Test Sac Reflexes\nManaCost:1\nTypes:Creature Human\nPT:1/1\nK:MayFlashSac\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Reflexes", "Test Flash Reflexes", "Test Instant Reflexes",
                             "Test Sac Reflexes", "Test Odd Reflexes"}) {
        for (int i = 0; i < 5; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

/// The server's reply to Command_PayCost, as the client reads it.
struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;
};

class T8KwMayFlashSacTest : public ::testing::Test
{
protected:
    QuietRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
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
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to; returns it.
    Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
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

    void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    void setPhase(Server_Player *player, int phase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(phase);
        GameEventStorage ges;
        ASSERT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    static int pool(Server_Player *player, const QString &name)
    {
        for (const Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == name) {
                return counter->getCount();
            }
        }
        return -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        for (Server_Counter *counter : player->getCounters()) {
            if (counter->getName() == name) {
                ASSERT_TRUE(counter->setCount(value) || counter->getCount() == value);
                return;
            }
        }
        ADD_FAILURE() << "no pool counter " << name.toStdString();
    }

    /// Command_PayCost for @p spell, reading the Response_PayCost back.
    Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, bool preview = false)
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        cmd.set_preview(preview);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer undoRc(0);
        return player->cmdUndoMana(cmd, undoRc, ges);
    }

    static bool noticed(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
                return true;
            }
        }
        return false;
    }
};

} // namespace

// Cast off sorcery timing, MayFlashSac grants the flash and marks the spell; the permanent it becomes owes a
// sacrifice at the next end step, and the sacrifice happens.
TEST_F(T8KwMayFlashSacTest, OffTimingCastIsAllowedAndSacrificedLater)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *sac = put(p, "Test Sac Reflexes", ZoneNames::HAND);
    ASSERT_NE(sac, nullptr);
    setPhase(p, 4);
    move(p, sac, ZoneNames::HAND, ZoneNames::STACK);
    EXPECT_TRUE(serverrules::castTimingRefusal(game, server.library, p->getPlayerId(), sac).isEmpty());
    setPool(p, "g", 1);
    GameEventStorage ges;
    const Paid cast = pay(p, sac, ges);
    ASSERT_EQ(cast.code, Response::RespOk);
    EXPECT_TRUE(cast.response.paid());
    EXPECT_FALSE(noticed(ges, Event_GameLogNotice::CAST_RESTRICTED));
    EXPECT_TRUE(sac->isMayFlashSacrificed());

    Command_ResolveCard resolve;
    resolve.set_card_id(sac->getId());
    ResponseContainer resolveRc(0);
    GameEventStorage resolveGes;
    ASSERT_EQ(p->cmdResolveCard(resolve, resolveRc, resolveGes), Response::RespOk);
    ASSERT_EQ(sac->getZone()->getName(), QString(ZoneNames::TABLE));
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    EXPECT_EQ(game->getEndStepDuties().first().cardId, sac->getId());
    EXPECT_EQ(game->getEndStepDuties().first().what(), EndStepDuty::What::Sacrifice);

    // The end step is not the cleanup step: the permanent is still there. The turn ending sacrifices it.
    game->setActivePhase(10);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 1);
    game->nextTurn();
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

// Cast in the end step, it is sacrificed in that same turn's cleanup, not a turn later.
TEST_F(T8KwMayFlashSacTest, CastInTheEndStepIsSacrificedInThatCleanup)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *sac = put(p, "Test Sac Reflexes", ZoneNames::HAND);
    ASSERT_NE(sac, nullptr);
    game->setActivePhase(10);
    move(p, sac, ZoneNames::HAND, ZoneNames::STACK);
    setPool(p, "g", 1);
    GameEventStorage ges;
    ASSERT_EQ(pay(p, sac, ges).code, Response::RespOk);
    Command_ResolveCard resolve;
    resolve.set_card_id(sac->getId());
    ResponseContainer resolveRc(0);
    GameEventStorage resolveGes;
    ASSERT_EQ(p->cmdResolveCard(resolve, resolveRc, resolveGes), Response::RespOk);
    ASSERT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 1);
    game->nextTurn();
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1);
}

// Undoing the resolution takes the permanent and its sacrifice duty back together.
TEST_F(T8KwMayFlashSacTest, UndoResolveDropsTheDuty)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *sac = put(p, "Test Sac Reflexes", ZoneNames::HAND);
    ASSERT_NE(sac, nullptr);
    setPhase(p, 4);
    move(p, sac, ZoneNames::HAND, ZoneNames::STACK);
    setPool(p, "g", 1);
    GameEventStorage ges;
    ASSERT_EQ(pay(p, sac, ges).code, Response::RespOk);
    Command_ResolveCard resolve;
    resolve.set_card_id(sac->getId());
    ResponseContainer resolveRc(0);
    GameEventStorage resolveGes;
    ASSERT_EQ(p->cmdResolveCard(resolve, resolveRc, resolveGes), Response::RespOk);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    Command_UndoResolve undo;
    ResponseContainer undoRc(0);
    GameEventStorage undoGes;
    ASSERT_EQ(p->cmdUndoResolve(undo, undoRc, undoGes), Response::RespOk);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 0);
}

// Cast at sorcery timing the flash is not used, so nothing is owed.
TEST_F(T8KwMayFlashSacTest, SorceryTimingCastOwesNothing)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *sac = put(p, "Test Sac Reflexes", ZoneNames::HAND);
    ASSERT_NE(sac, nullptr);
    setPhase(p, 3);
    move(p, sac, ZoneNames::HAND, ZoneNames::STACK);
    setPool(p, "g", 1);
    GameEventStorage ges;
    ASSERT_EQ(pay(p, sac, ges).code, Response::RespOk);
    EXPECT_FALSE(sac->isMayFlashSacrificed());
    Command_ResolveCard resolve;
    resolve.set_card_id(sac->getId());
    ResponseContainer resolveRc(0);
    GameEventStorage resolveGes;
    ASSERT_EQ(p->cmdResolveCard(resolve, resolveRc, resolveGes), Response::RespOk);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

// Undoing the payment takes the mark back; a card without the keyword is still refused at instant speed.
TEST_F(T8KwMayFlashSacTest, UndoClearsTheMarkAndBearIsRefused)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *sac = put(p, "Test Sac Reflexes", ZoneNames::HAND);
    ASSERT_NE(sac, nullptr);
    setPhase(p, 4);
    move(p, sac, ZoneNames::HAND, ZoneNames::STACK);
    setPool(p, "g", 1);
    GameEventStorage ges;
    ASSERT_EQ(pay(p, sac, ges).code, Response::RespOk);
    ASSERT_TRUE(sac->isMayFlashSacrificed());
    GameEventStorage undoGes;
    EXPECT_EQ(undoMana(p, undoGes), Response::RespOk);
    EXPECT_FALSE(sac->isMayFlashSacrificed());
    EXPECT_EQ(pool(p, "g"), 1);

    Server_Card *bear = put(p, "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    move(p, bear, ZoneNames::HAND, ZoneNames::STACK);
    GameEventStorage bearGes;
    EXPECT_EQ(pay(p, bear, bearGes).code, Response::RespContextError);
    EXPECT_FALSE(bear->isMayFlashSacrificed());
}
