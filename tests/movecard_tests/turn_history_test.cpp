/** @file turn_history_test.cpp
 *  @brief The per-turn history the count expressions read (life, draws, attackers, moves, casts), its reset at
 *         turn start and its restore on undo. Made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <iostream>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_draw.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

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
    void sendProtocolItem(const GameEventContainer &container) override
    {
        for (const GameEvent &event : container.event_list()) {
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                notices.append(event.GetExtension(Event_GameLogNotice::ext).notice_type());
            }
        }
    }
    QList<int> notices;
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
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
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"},
    {"gain", "Name:Test Gain\nManaCost:1\nTypes:Instant\nA:SP$ GainLife | Cost$ 1 | LifeAmount$ 3\n"},
    {"census", "Name:Test Census\nManaCost:1\nTypes:Instant\nA:SP$ GainLife | Cost$ 1 | LifeAmount$ X\n"
               "SVar:X:PlayerCountPlayers$HasPropertyLostLifeThisTurn\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Bear", "Test Relic", "Test Gain", "Test Gain", "Test Census"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TurnHistoryTest : public ::testing::Test
{
protected:
    LowestRng testRng;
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from @p fromZone to @p toZone outside any command; returns the moved card.
    Server_Card *move(Server_Player *player, const QString &name, const char *fromZone, const char *toZone)
    {
        const QList<Server_Card *> cards = zone(player, fromZone)->getCards();
        for (int index = 0; index < cards.size(); ++index) {
            Server_Card *card = cards[index];
            if (card->getName() == name) {
                const QList<Server_Card *> before = zone(player, toZone)->getCards();
                CardToMove cm;
                cm.set_card_id(QString(fromZone) == ZoneNames::DECK ? index : card->getId()); // a library is addressed by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, fromZone), {&cm}, zone(player, toZone), 0, 0),
                          Response::RespOk);
                for (Server_Card *c : zone(player, toZone)->getCards()) {
                    if (!before.contains(c)) {
                        return c;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in " << fromZone;
        return nullptr;
    }

    void gainLife(Server_Player *player, int delta)
    {
        Command_IncCounter cmd;
        cmd.set_counter_id(Server_Player::LIFE_COUNTER_ID);
        cmd.set_delta(delta);
        GameEventStorage ges;
        ASSERT_EQ(player->cmdIncCounter(cmd, rc, ges), Response::RespOk);
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// Evaluates a Forge count from @p player's side against the history now.
    std::optional<int> eval(Server_Player *player, const QString &expr)
    {
        const rules::CountExpr parsed = rules::CountExpr::parse(expr, {});
        EXPECT_TRUE(parsed.isSupported()) << expr.toStdString() << " " << parsed.unsupported.join(",").toStdString();
        rules::BoardView board;
        board.turnHistory = game->getTurnHistory();
        board.viewerId = player->getPlayerId();
        for (Server_Player *p : players) {
            if (p != player) {
                board.opponentIds.append(p->getPlayerId());
            }
        }
        return parsed.evaluate(board);
    }
};

TEST_F(TurnHistoryTest, LifeGainedAndLostAreCountedPerPlayer)
{
    startGame();
    gainLife(players[0], 3);
    gainLife(players[0], 2);
    gainLife(players[1], -4);
    EXPECT_EQ(eval(players[0], "Count$LifeYouGainedThisTurn"), 5);
    EXPECT_EQ(eval(players[1], "Count$LifeYouGainedThisTurn"), 0);
    EXPECT_EQ(eval(players[0], "Count$LifeOppsLostThisTurn"), 4);
    EXPECT_EQ(eval(players[1], "Count$LifeOppsLostThisTurn"), 0);
    EXPECT_EQ(eval(players[0], "Count$LifeYouGainedThisTurn/Plus.1"), 6);
}

TEST_F(TurnHistoryTest, PlayersWhoLostLifeAreCountedOnce)
{
    startGame();
    EXPECT_EQ(eval(players[0], "PlayerCountPlayers$HasPropertyLostLifeThisTurn"), 0);
    gainLife(players[1], -1);
    gainLife(players[1], -2);
    EXPECT_EQ(eval(players[0], "PlayerCountPlayers$HasPropertyLostLifeThisTurn"), 1);
    EXPECT_EQ(eval(players[0], "PlayerCountOpponents$HasPropertyLostLifeThisTurn"), 1);
    EXPECT_EQ(eval(players[0], "PlayerCountRegisteredOpponents$HasPropertyLostLifeThisTurn/Twice"), 2);
    EXPECT_EQ(eval(players[1], "PlayerCountOpponents$HasPropertyLostLifeThisTurn"), 0);
    gainLife(players[0], -1);
    gainLife(players[0], 5); // gaining it back does not undo having lost it
    EXPECT_EQ(eval(players[0], "PlayerCountPlayers$HasPropertyLostLifeThisTurn"), 2);
}

TEST_F(TurnHistoryTest, AResolvingSpellReadsWhoLostLife)
{
    startGame();
    gainLife(players[0], -1);
    gainLife(players[1], -1);
    move(players[0], "Test Census", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *spell = move(players[0], "Test Census", ZoneNames::HAND, ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameCommand resolve;
    resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(resolve, rc, ges), Response::RespOk);
    EXPECT_EQ(eval(players[0], "Count$LifeYouGainedThisTurn"), 2);
}

TEST_F(TurnHistoryTest, DrawsAreCounted)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(players[0]->drawCards(ges, 2), Response::RespOk);
    EXPECT_EQ(eval(players[0], "Count$YouDrewThisTurn"), 2);
    EXPECT_EQ(eval(players[1], "Count$YouDrewThisTurn"), 0);
}

TEST_F(TurnHistoryTest, UndoDrawTakesTheCardBack)
{
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(players[0]->drawCards(ges, 2), Response::RespOk);
    Command_UndoDraw cmd;
    ASSERT_EQ(players[0]->cmdUndoDraw(cmd, rc, ges), Response::RespOk);
    EXPECT_EQ(eval(players[0], "Count$YouDrewThisTurn"), 1);
}

TEST_F(TurnHistoryTest, AttackersAreCounted)
{
    startGame();
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::Attacks;
    event.controllerId = players[0]->getPlayerId();
    game->noteTriggerEvent(event);
    game->noteTriggerEvent(event);
    EXPECT_EQ(eval(players[0], "Count$AttackersDeclared"), 2);
    EXPECT_EQ(eval(players[1], "Count$AttackersDeclared"), 0);
}

TEST_F(TurnHistoryTest, MorbidAndEnteredCountMovesByTypeZoneAndController)
{
    startGame();
    EXPECT_EQ(eval(players[0], "Count$Morbid.1.0"), 0);
    Server_Card *bear = move(players[0], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    move(players[1], "Test Relic", ZoneNames::DECK, ZoneNames::TABLE);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnEntered_Battlefield_Permanent.YouCtrl"), 1);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnEntered_Battlefield_Permanent"), 2);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnEntered_Battlefield_Artifact.YouCtrl"), 0);
    EXPECT_EQ(eval(players[0], "Count$Morbid.1.0"), 0);
    ASSERT_NE(bear, nullptr);
    CardToMove cm;
    cm.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&cm}, zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    EXPECT_EQ(eval(players[0], "Count$Morbid.1.0"), 1);
    EXPECT_EQ(eval(players[1], "Count$Morbid.1.0"), 1); // any creature, whoever's
    EXPECT_EQ(eval(players[0], "Count$ThisTurnEntered_Graveyard_from_Battlefield_Creature"), 1);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnEntered_Graveyard_from_Battlefield_Creature.YouCtrl"), 1);
    EXPECT_EQ(eval(players[1], "Count$ThisTurnEntered_Graveyard_from_Battlefield_Creature.YouCtrl"), 0);
}

TEST_F(TurnHistoryTest, SpellsCastAreCountedByFilter)
{
    startGame();
    const auto cast = [&](Server_Player *p, const QString &name) {
        move(p, name, ZoneNames::HAND, ZoneNames::STACK);
    };
    move(players[0], "Test Gain", ZoneNames::DECK, ZoneNames::HAND);
    move(players[0], "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    cast(players[0], "Test Gain");
    cast(players[0], "Test Bear");
    EXPECT_EQ(eval(players[0], "Count$ThisTurnCast_Card.YouCtrl"), 2);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnCast_Card.nonCreature+YouCtrl"), 1);
    EXPECT_EQ(eval(players[1], "Count$ThisTurnCast_Card.YouCtrl"), 0);
    EXPECT_EQ(eval(players[1], "Count$ThisTurnCast_Card"), 2);
}

TEST_F(TurnHistoryTest, ANewTurnClearsEverything)
{
    startGame();
    gainLife(players[0], 3);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->drawCards(ges, 1), Response::RespOk);
    move(players[0], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(eval(players[0], "Count$LifeYouGainedThisTurn"), 0);
    EXPECT_EQ(eval(players[0], "Count$YouDrewThisTurn"), 0);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnEntered_Battlefield_Creature"), 0);
}

TEST_F(TurnHistoryTest, UndoingAResolveRestoresTheHistory)
{
    startGame();
    move(players[0], "Test Gain", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *spell = move(players[0], "Test Gain", ZoneNames::HAND, ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(eval(players[0], "Count$LifeYouGainedThisTurn"), 0);
    GameCommand resolve;
    resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->processGameCommand(resolve, rc, ges), Response::RespOk);
    EXPECT_EQ(eval(players[0], "Count$LifeYouGainedThisTurn"), 3);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnEntered_Graveyard_from_Stack_Card"), 1);
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    GameEventStorage ges2;
    ASSERT_EQ(players[0]->processGameCommand(undo, rc, ges2), Response::RespOk);
    EXPECT_EQ(eval(players[0], "Count$LifeYouGainedThisTurn"), 0);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnEntered_Graveyard_from_Stack_Card"), 0);
    EXPECT_EQ(eval(players[0], "Count$ThisTurnCast_Card.YouCtrl"), 1); // the cast was before the resolve
}

TEST_F(TurnHistoryTest, AutomationOffKeepsNoHistory)
{
    startGame(false);
    gainLife(players[0], 3);
    EXPECT_EQ(eval(players[0], "Count$LifeYouGainedThisTurn"), 0);
    EXPECT_TRUE(game->getTurnHistory()->moves.isEmpty());
}

} // namespace
