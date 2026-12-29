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
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_draw.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).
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
        keepAllOpeningHands(game);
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

TEST_F(TurnHistoryTest, AttackingCreaturesAreKeptWithTheirFacts)
{
    startGame();
    Server_Card *bear = move(players[0], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    TriggerEvent event;
    event.kind = rules::TriggerSpec::Event::Attacks;
    event.subject = bear;
    event.controllerId = players[0]->getPlayerId();
    event.defenderPlayerId = players[1]->getPlayerId();
    event.facts = serverrules::factsOf(server.library, bear, true);
    game->noteTriggerEvent(event);
    EXPECT_EQ(eval(players[0], "Count$CreaturesAttackedThisTurn Creature.YouCtrl"), 1);
    EXPECT_EQ(eval(players[0], "Count$CreaturesAttackedThisTurn Creature.YouDontCtrl"), 0);
    EXPECT_EQ(eval(players[0], "Count$CreaturesAttackedThisTurn Elf"), 0);
    EXPECT_EQ(eval(players[1], "Count$CreaturesAttackedThisTurn Creature.OppCtrl"), 1);
    // A second attack by the same creature counts twice.
    game->noteTriggerEvent(event);
    EXPECT_EQ(eval(players[0], "Count$CreaturesAttackedThisTurn Creature.YouCtrl"), 2);
}

TEST_F(TurnHistoryTest, AttackedYouTheirLastTurnFollowsEachPlayersOwnTurn)
{
    startGame();
    EXPECT_EQ(eval(players[0], "PlayerCountPlayers$HasPropertyattackedYouTheirLastTurn"), 0);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk); // now player 1's turn; player 0 has a last turn with no attacks
    Server_Card *bear = move(players[1], "Test Bear", ZoneNames::DECK, ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    game->noteAttackedPlayer({bear->getSerial(), bear->getZoneChanges()}, players[0]->getPlayerId(), true,
                             players[1]->getPlayerId());
    // The attack is this turn's, not last turn's, yet.
    EXPECT_EQ(eval(players[0], "PlayerCountPlayers$HasPropertyattackedYouTheirLastTurn"), 0);
    ASSERT_EQ(nextTurn(players[1]), Response::RespOk); // player 1's attacks become their last turn's
    EXPECT_EQ(eval(players[0], "PlayerCountPlayers$HasPropertyattackedYouTheirLastTurn"), 1);
    EXPECT_EQ(eval(players[0], "PlayerCountOpponents$HasPropertyattackedYouTheirLastTurn"), 1);
    EXPECT_EQ(eval(players[0], "PlayerCountRegisteredOpponents$HasPropertyattackedYouTheirLastTurn"), 1);
    // Seen from player 1, nobody attacked them last turn.
    EXPECT_EQ(eval(players[1], "PlayerCountPlayers$HasPropertyattackedYouTheirLastTurn"), 0);
    // Player 1 keeps that record through player 0's turn: it is the last turn *they* took.
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(eval(players[0], "PlayerCountPlayers$HasPropertyattackedYouTheirLastTurn"), 1);
}

TEST_F(TurnHistoryTest, SurveilledCardsAreCounted)
{
    startGame();
    EXPECT_EQ(eval(players[0], "Count$YouSurveilThisTurn"), 0);
    // What the Surveil handler notes once its cards are looked at.
    game->notePlayerEvent(rules::TriggerSpec::Event::Surveil, players[0]->getPlayerId(), 2);
    EXPECT_EQ(eval(players[0], "Count$YouSurveilThisTurn"), 2);
    EXPECT_EQ(eval(players[1], "Count$YouSurveilThisTurn"), 0);
    // A new turn forgets it.
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_EQ(eval(players[0], "Count$YouSurveilThisTurn"), 0);
}

TEST_F(TurnHistoryTest, TopOfLibraryManaValueNeedsTheListedLibrary)
{
    const rules::CountExpr expr = rules::CountExpr::parse("Count$TopOfLibraryCMC", {});
    ASSERT_TRUE(expr.isSupported());
    EXPECT_TRUE(expr.usesLibraryCards()); // the server lists the library only when this holds
    rules::BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // library not listed: stays manual
    board.yourLibrary = QList<rules::CardFacts>{};
    EXPECT_EQ(expr.evaluate(board), 0);
    rules::CardFacts top;
    top.cmcKnown = true;
    top.cmc = 4;
    board.yourLibrary = QList<rules::CardFacts>{top};
    EXPECT_EQ(expr.evaluate(board), 4);
    board.yourLibrary->first().cmcKnown = false;
    EXPECT_EQ(expr.evaluate(board), std::nullopt);
}

TEST_F(TurnHistoryTest, ManaPoolCountsReadThePool)
{
    const rules::CountExpr all = rules::CountExpr::parse("Count$ManaPool:All", {});
    const rules::CountExpr green = rules::CountExpr::parse("Count$ManaPool:green", {});
    const rules::CountExpr red = rules::CountExpr::parse("Count$ManaPool:Red", {});
    ASSERT_TRUE(all.isSupported() && green.isSupported() && red.isSupported());
    rules::BoardView board;
    EXPECT_EQ(all.evaluate(board), std::nullopt);  // no pool known
    board.manaPool = QList<int>{1, 0, 0, 2, 3, 0}; // WUBRGC
    EXPECT_EQ(all.evaluate(board), 6);
    EXPECT_EQ(green.evaluate(board), 3);
    EXPECT_EQ(red.evaluate(board), 2);
}

TEST_F(TurnHistoryTest, TeamworkCountReadsTheCastRecord)
{
    const rules::CountExpr expr = rules::CountExpr::parse("Count$Teamwork.4.2", {});
    ASSERT_TRUE(expr.isSupported());
    rules::BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // the cast was not seen
    board.teamwork = false;                        // the server never offers the teamwork cost
    EXPECT_EQ(expr.evaluate(board), 2);
    board.teamwork = true;
    EXPECT_EQ(expr.evaluate(board), 4);
}

TEST_F(TurnHistoryTest, ExiledWithSumsTheCardsExiledWithTheSource)
{
    const rules::CountExpr amount = rules::CountExpr::parse("ExiledWith$Amount", {});
    const rules::CountExpr cmc = rules::CountExpr::parse("ExiledWith$CardManaCost", {});
    ASSERT_TRUE(amount.isSupported() && cmc.isSupported());
    rules::BoardView board;
    EXPECT_EQ(amount.evaluate(board), std::nullopt); // no record: manual
    rules::CardFacts a;
    a.cmcKnown = true;
    a.cmc = 3;
    rules::CardFacts b;
    b.cmcKnown = true;
    b.cmc = 1;
    board.exiledWith = QList<rules::CardFacts>{a, b};
    EXPECT_EQ(amount.evaluate(board), 2);
    EXPECT_EQ(cmc.evaluate(board), 4);
}

TEST_F(TurnHistoryTest, TargetedPlayerCountersAndDiscards)
{
    startGame();
    rules::BoardView board;
    board.viewerId = players[0]->getPlayerId();
    board.targetPlayerId = players[1]->getPlayerId();
    board.turnHistory = game->getTurnHistory();
    board.targetPlayerCounters.insert(QStringLiteral("poison"), 2);
    board.targetPlayerCommanderCasts = 1;
    const auto value = [&board](const char *text) {
        const rules::CountExpr expr = rules::CountExpr::parse(QString::fromLatin1(text), {});
        EXPECT_TRUE(expr.isSupported()) << text;
        return expr.evaluate(board);
    };
    EXPECT_EQ(value("TargetedPlayer$Counters.Poison"), 2);
    EXPECT_EQ(value("TargetedPlayer$TotalCommanderCastFromCommandZone"), 1);
    EXPECT_EQ(value("TargetedPlayer$CardsDiscardedThisTurn"), 0);
}

TEST_F(TurnHistoryTest, DiscardedCardIdsAreKeptForMayhem)
{
    startGame();
    Server_Card *bear = move(players[0], "Test Bear", ZoneNames::DECK, ZoneNames::HAND);
    Server_Card *relic = move(players[0], "Test Relic", ZoneNames::DECK, ZoneNames::HAND);
    ASSERT_TRUE(bear && relic);
    EXPECT_FALSE(game->getTurnHistory()->wasDiscarded(bear->getSerial()));
    EXPECT_FALSE(game->getTurnHistory()->wasDiscarded(0)) << "no card identity is never discarded";
    // A plain hand-to-graveyard move is no discard...
    move(players[0], "Test Relic", ZoneNames::HAND, ZoneNames::GRAVE);
    EXPECT_FALSE(game->getTurnHistory()->wasDiscarded(relic->getSerial()));
    // ...while a discard (as the server notes one) is kept by card identity.
    move(players[0], "Test Bear", ZoneNames::HAND, ZoneNames::GRAVE);
    game->noteDiscard(bear, players[0]->getPlayerId());
    EXPECT_TRUE(game->getTurnHistory()->wasDiscarded(bear->getSerial()));
    EXPECT_FALSE(game->getTurnHistory()->wasDiscarded(relic->getSerial()));
    // A new turn forgets it.
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    EXPECT_FALSE(game->getTurnHistory()->wasDiscarded(bear->getSerial()));
}

TEST_F(TurnHistoryTest, ValidSelfReadsOnlyTheSourceCard)
{
    const rules::CountExpr expr = rules::CountExpr::parse("Count$ValidSelf Card$CreatureType", {});
    ASSERT_TRUE(expr.isSupported());
    rules::BoardView board;
    EXPECT_EQ(expr.evaluate(board), std::nullopt); // no source card
    rules::CardFacts card;
    card.typesKnown = true;
    card.types = {QStringLiteral("Creature"), QStringLiteral("Elf"), QStringLiteral("Warrior")};
    board.sourceCard = card;
    EXPECT_EQ(expr.evaluate(board), 2);
}

} // namespace
