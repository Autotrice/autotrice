/** @file ward_costs_test.cpp
 *  @brief Ward with a PayLife, Discard, Sac or Blight cost is asked for and charged by the server, from the spell's
 *         controller. Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <gtest/gtest.h>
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/unless_spec.h>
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
    {"lifeward", "Name:Test Lifeward\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Ward:PayLife<3>\n"},
    {"discardward", "Name:Test Discardward\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Ward:Discard<1/Card>\n"},
    {"sacward", "Name:Test Sacward\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Ward:Sac<1/Creature>\n"},
    {"blightward", "Name:Test Blightward\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Ward:Blight<2>\n"},
    {"waterward", "Name:Test Waterward\nManaCost:2\nTypes:Creature Bear\nPT:2/2\nK:Ward:Waterbend<4>\n"},
    {"plain", "Name:Test Plain\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"},
    {"big", "Name:Test Big\nManaCost:4\nTypes:Creature Beast\nPT:4/4\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2\nTypes:Enchantment\n"
                "T:Mode$ CounterAddedOnce | ValidCard$ Creature.inRealZoneBattlefield | CounterType$ M1M1 | "
                "TriggerZones$ Battlefield | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"bolt",
     "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature | TgtPrompt$ Choose a creature\n"},
    {"proofbolt", "Name:Test Proof Bolt\nManaCost:R\nTypes:Instant\nK:CantBeCountered\n"
                  "A:SP$ Destroy | ValidTgts$ Creature | TgtPrompt$ Choose a creature\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Lifeward", "Test Discardward", "Test Sacward", "Test Blightward", "Test Waterward", "Test Plain",
          "Test Plain", "Test Big", "Test Big", "Test Watcher", "Test Bolt", "Test Bolt", "Test Proof Bolt"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

int minus(Server_Card *card)
{
    return card->getCounter(card->counterIdForType("-1/-1"));
}

class WardCostsTest : public ::testing::Test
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
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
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
        ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static int count(Server_Player *player, const char *name)
    {
        return zone(player, name)->getCards().size();
    }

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
                move.set_card_id(index);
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

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode arrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    static QList<Server_Card *> offers(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                result.append(card);
            }
        }
        return result;
    }

    /// The player the open question is addressed to (nullptr when none is open).
    Server_Player *asked() const
    {
        const PendingResolve *pending = game->getPendingResolve();
        if (!pending) {
            return nullptr;
        }
        for (Server_Player *player : players) {
            if (player->getPlayerId() == pending->responderId) {
                return player;
            }
        }
        return nullptr;
    }

    Response::ResponseCode respond(int option)
    {
        const PendingResolve *pending = game->getPendingResolve();
        Server_Player *who = asked();
        if (!pending || !who) {
            return Response::RespNotInRoom;
        }
        // Through the command path a client uses, which is what offers the triggers the resolve raised.
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_PromptResponse::ext);
        cmd->set_prompt_id(pending->promptId);
        cmd->add_option(option);
        return send(who, command);
    }

    /// Whether the gap log holds a refused resolve.
    bool resolveGap() const
    {
        for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
            if (gap.code == QLatin1String("refused:resolve")) {
                return true;
            }
        }
        return false;
    }

    /// Moves @p card between two of @p player's own zones by hand.
    void moveAway(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
        ASSERT_EQ(card->getZone()->getName(), QString(to));
    }

    /// Answers every question after the Ward one (the payer's own picks) with the first option.
    void finishPicks(Server_Player *payer)
    {
        for (int guard = 0; guard < 6 && game->getPendingResolve(); ++guard) {
            EXPECT_EQ(asked(), payer) << "the payer makes their own picks";
            ASSERT_EQ(respond(0), Response::RespOk);
        }
        ASSERT_EQ(game->getPendingResolve(), nullptr);
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        ResponseContainer rc2(0);
        return player->cmdUndoResolve(cmd, rc2, ges);
    }

    /// Bolt of players[0] aimed at the permanent @p warded of players[1]; resolves the Ward offer and leaves the Ward
    /// question open (when there is one).
    Server_Card *boltAt(Server_Card *warded, const char *bolt = "Test Bolt")
    {
        Server_Card *spell = place(players[0], bolt, ZoneNames::STACK);
        EXPECT_NE(spell, nullptr);
        EXPECT_EQ(arrowCmd(players[0], spell, players[1], warded), Response::RespOk);
        return spell;
    }

    Response::ResponseCode resolveWard()
    {
        EXPECT_EQ(offers(players[1]).size(), 1);
        return resolveCmd(players[1], offers(players[1])[0]);
    }
};

TEST_F(WardCostsTest, PayLifePaysFromTheSpellsControllerAndKeepsTheSpell)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Lifeward", ZoneNames::TABLE);
    Server_Card *bolt = boltAt(warded);
    ASSERT_EQ(resolveWard(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(asked(), players[0]) << "not the controller of the warded permanent";
    ASSERT_EQ(respond(0), Response::RespOk);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_EQ(players[0]->getLifeTotal(), 37);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(players[2]->getLifeTotal(), 40);
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40) << "one undo reverses the payment";
}

TEST_F(WardCostsTest, DecliningPaysNothingAndCountersTheSpellAndUndoRestoresBoth)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Lifeward", ZoneNames::TABLE);
    Server_Card *bolt = boltAt(warded);
    ASSERT_EQ(resolveWard(), Response::RespOk);
    ASSERT_EQ(respond(1), Response::RespOk);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::STACK)) << "one undo brings the spell back";
}

TEST_F(WardCostsTest, TooLittleLifeIsNotOfferedAndTheSpellIsCountered)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Lifeward", ZoneNames::TABLE);
    Server_Card *bolt = boltAt(warded);
    ASSERT_TRUE(players[0]->getCounters().value(0)->setCount(2));
    EXPECT_EQ(resolveWard(), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nothing is asked of a payer who can't pay";
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(players[0]->getLifeTotal(), 2);
}

TEST_F(WardCostsTest, DiscardIsPickedByTheSpellsControllerFromTheirOwnHand)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Discardward", ZoneNames::TABLE);
    Server_Card *bolt = boltAt(warded);
    place(players[0], "Forest", ZoneNames::HAND);
    place(players[0], "Forest", ZoneNames::HAND);
    const int hand0 = count(players[0], ZoneNames::HAND);
    const int hand1 = count(players[1], ZoneNames::HAND);
    const int hand2 = count(players[2], ZoneNames::HAND);
    const int grave0 = count(players[0], ZoneNames::GRAVE);
    ASSERT_GE(hand0, 2);
    ASSERT_EQ(resolveWard(), Response::RespOk);
    EXPECT_EQ(asked(), players[0]);
    ASSERT_EQ(respond(0), Response::RespOk);
    finishPicks(players[0]);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand0 - 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), grave0 + 1);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), hand1) << "the Ward permanent's controller discards nothing";
    EXPECT_EQ(count(players[2], ZoneNames::HAND), hand2);
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand0) << "one undo returns the discarded card";
}

TEST_F(WardCostsTest, DiscardWithAnEmptyHandCannotBePaid)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Discardward", ZoneNames::TABLE);
    Server_Card *bolt = boltAt(warded);
    while (count(players[0], ZoneNames::HAND) > 0) {
        place(players[0], zone(players[0], ZoneNames::HAND)->getCards().first()->getName(), ZoneNames::TABLE);
    }
    EXPECT_EQ(resolveWard(), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(WardCostsTest, SacrificeTakesTheSpellsControllersOwnCreatureOnly)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Sacward", ZoneNames::TABLE);
    Server_Card *mine = place(players[0], "Test Plain", ZoneNames::TABLE);
    Server_Card *third = place(players[2], "Test Plain", ZoneNames::TABLE);
    Server_Card *bolt = boltAt(warded);
    ASSERT_EQ(resolveWard(), Response::RespOk);
    EXPECT_EQ(asked(), players[0]);
    ASSERT_EQ(respond(0), Response::RespOk);
    finishPicks(players[0]);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_EQ(mine->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(warded->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(third->getZone()->getName(), QString(ZoneNames::TABLE));
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_EQ(mine->getZone()->getName(), QString(ZoneNames::TABLE));
}

TEST_F(WardCostsTest, SacrificeWithNoMatchingPermanentCountersTheSpell)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Sacward", ZoneNames::TABLE);
    place(players[2], "Test Plain", ZoneNames::TABLE); // other players' creatures are not the payer's to give
    Server_Card *bolt = boltAt(warded);
    EXPECT_EQ(resolveWard(), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(WardCostsTest, BlightPutsTwoCountersOnTheSpellsControllersCreatureAndRaisesTheEvent)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Blightward", ZoneNames::TABLE);
    // A 4/4: two -1/-1 counters leave it alive (a 2/2 would die to them and be put in the graveyard).
    Server_Card *mine = place(players[0], "Test Big", ZoneNames::TABLE);
    Server_Card *theirs = place(players[2], "Test Big", ZoneNames::TABLE);
    place(players[2], "Test Watcher", ZoneNames::TABLE);
    Server_Card *bolt = boltAt(warded);
    ASSERT_EQ(resolveWard(), Response::RespOk);
    EXPECT_EQ(asked(), players[0]);
    ASSERT_EQ(respond(0), Response::RespOk);
    finishPicks(players[0]);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_EQ(minus(mine), 2);
    EXPECT_EQ(minus(theirs), 0);
    EXPECT_EQ(minus(warded), 0);
    EXPECT_EQ(offers(players[2]).size(), 1) << "the usual counters-added event reaches a CounterAddedOnce watcher";
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_EQ(minus(mine), 0) << "one undo takes the counters back";
}

TEST_F(WardCostsTest, BlightWithNoCreatureCannotBePaid)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Blightward", ZoneNames::TABLE);
    Server_Card *bolt = boltAt(warded);
    EXPECT_EQ(resolveWard(), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(WardCostsTest, ASpellThatCantBecounteredIsStillNotCountered)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Lifeward", ZoneNames::TABLE);
    Server_Card *bolt = boltAt(warded, "Test Proof Bolt");
    ASSERT_EQ(resolveWard(), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nothing to pay for: Ward can't counter it";
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

TEST_F(WardCostsTest, WardDoesNothingWhenItsSpellIsGoneAndUndoBringsTheTriggerBack)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Lifeward", ZoneNames::TABLE);
    Server_Card *bolt = boltAt(warded);
    moveAway(players[0], bolt, ZoneNames::STACK, ZoneNames::GRAVE); // another player countered it first
    uis[1]->notices.clear();
    ASSERT_EQ(resolveWard(), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "there is nothing to pay for";
    EXPECT_TRUE(offers(players[1]).isEmpty());
    EXPECT_TRUE(uis[1]->notices.contains(Event_GameLogNotice::CARD_RESOLVED));
    EXPECT_FALSE(uis[1]->notices.contains(Event_GameLogNotice::RESOLVE_REFUSED));
    EXPECT_FALSE(uis[1]->notices.contains(Event_GameLogNotice::SPELL_COUNTERED));
    EXPECT_FALSE(resolveGap());
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_EQ(offers(players[1]).size(), 1);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(resolveWard(), Response::RespOk) << "the trigger that came back resolves the same way";
}

TEST_F(WardCostsTest, WardWithACostNotReadAlsoDoesNothingWhenItsSpellIsGone)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Waterward", ZoneNames::TABLE);
    Server_Card *bolt = boltAt(warded);
    moveAway(players[0], bolt, ZoneNames::STACK, ZoneNames::GRAVE);
    EXPECT_EQ(resolveWard(), Response::RespOk);
    EXPECT_TRUE(offers(players[1]).isEmpty());
    EXPECT_FALSE(resolveGap());
}

TEST_F(WardCostsTest, WardDoesNothingWhenItsSpellAndItsPermanentAreGone)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Lifeward", ZoneNames::TABLE);
    Server_Card *bolt = boltAt(warded);
    moveAway(players[1], warded, ZoneNames::TABLE, ZoneNames::GRAVE);
    moveAway(players[0], bolt, ZoneNames::STACK, ZoneNames::GRAVE);
    EXPECT_EQ(resolveWard(), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(offers(players[1]).isEmpty());
}

TEST_F(WardCostsTest, WardStillCountersWhenItsPermanentLeftTheBattlefield)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Lifeward", ZoneNames::TABLE);
    Server_Card *bolt = boltAt(warded);
    moveAway(players[1], warded, ZoneNames::TABLE, ZoneNames::GRAVE);
    ASSERT_EQ(resolveWard(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(asked(), players[0]);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains("Test Lifeward"));
    ASSERT_EQ(respond(1), Response::RespOk);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::GRAVE));
    ASSERT_EQ(undo(players[1]), Response::RespOk);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::STACK));
    // The offer that came back still knows the cost, and paying it keeps the spell.
    ASSERT_EQ(resolveWard(), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(respond(0), Response::RespOk);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::STACK));
    EXPECT_EQ(players[0]->getLifeTotal(), 37);
}

TEST_F(WardCostsTest, AnOfferWithNoKnownCostKeepsTheNoticeWhenItsPermanentLeft)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Lifeward", ZoneNames::TABLE);
    Server_Card *bolt = boltAt(warded);
    ASSERT_EQ(offers(players[1]).size(), 1);
    offers(players[1])[0]->setOfferedTriggerSvar(QString());
    moveAway(players[1], warded, ZoneNames::TABLE, ZoneNames::GRAVE);
    EXPECT_NE(resolveWard(), Response::RespOk);
    EXPECT_EQ(offers(players[1]).size(), 1) << "a refusal changes nothing";
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::STACK));
}

TEST_F(WardCostsTest, AFormNotReadStaysByHand)
{
    startGame();
    Server_Card *warded = place(players[1], "Test Waterward", ZoneNames::TABLE);
    Server_Card *bolt = boltAt(warded);
    EXPECT_NE(resolveWard(), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(bolt->getZone()->getName(), QString(ZoneNames::STACK)) << "a refusal changes nothing";
}

TEST(WardCostsParseTest, TheWardFormsAreReadAsPayableParts)
{
    for (const char *cost : {"PayLife<3>", "Discard<1/Card>", "Sac<1/Creature>", "Sac<2/Permanent>", "Blight<2>",
                             "Discard<1/Enchantment;Instant;Sorcery/enchantment, instant or sorcery card>",
                             "Sac<1/Artifact.Legendary;Creature.Legendary/legendary artifact or legendary creature>"}) {
        const rules::UnlessSpec spec = rules::UnlessSpec::parse(
            rules::ScriptAbility::parse(QStringLiteral("DB$ GainLife | UnlessCost$ %1").arg(QString::fromUtf8(cost))));
        EXPECT_TRUE(spec.isSupported() && spec.hasPart && !spec.hasMana) << cost;
        EXPECT_EQ(spec.paymentLinks(2).size(), 1) << cost;
    }
    const rules::UnlessSpec blight =
        rules::UnlessSpec::parse(rules::ScriptAbility::parse(QStringLiteral("DB$ GainLife | UnlessCost$ Blight<2>")));
    EXPECT_EQ(blight.paymentLinks(2).first().api, QStringLiteral("Blight"));
    const rules::UnlessSpec evidence = rules::UnlessSpec::parse(
        rules::ScriptAbility::parse(QStringLiteral("DB$ GainLife | UnlessCost$ CollectEvidence<4>")));
    EXPECT_TRUE(evidence.isSupported() && evidence.hasPart && !evidence.hasMana);
    for (const char *cost : {"Waterbend<4>", "CollectEvidence<X>", "AddCounterYou<5/POISON>", "Discard<1/Card>:2",
                             "PayLife<X/life equal to power>"}) {
        const rules::UnlessSpec spec = rules::UnlessSpec::parse(
            rules::ScriptAbility::parse(QStringLiteral("DB$ GainLife | UnlessCost$ %1").arg(QString::fromUtf8(cost))));
        EXPECT_FALSE(spec.isSupported() && !spec.manaOnly() == false) << cost;
        EXPECT_FALSE(spec.isSupported() && spec.hasPart) << cost;
    }
}

TEST(WardCostsParseTest, CounterAddedOnceAcceptsTheBattlefieldQualifier)
{
    const rules::TriggerSpec plain = rules::TriggerSpec::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ CounterAddedOnce | ValidCard$ Creature.inRealZoneBattlefield | CounterType$ M1M1 | "
                       "TriggerZones$ Battlefield | Execute$ TrigX")));
    EXPECT_TRUE(plain.supported()) << plain.unsupported.join(", ").toStdString();
    const rules::TriggerSpec self = rules::TriggerSpec::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ CounterAddedOnce | ValidCard$ Card.Self+inRealZoneBattlefield | TriggerZones$ "
                       "Battlefield | Execute$ TrigX")));
    EXPECT_TRUE(self.supported()) << self.unsupported.join(", ").toStdString();
}

} // namespace
