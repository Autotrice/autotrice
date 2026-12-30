/** @file descend_spent_gate_resolve_test.cpp
 *  @brief `ValidPlayer$ You.descended` on Phase triggers and `CheckSVar$ CastSA>Count$Adamant_N...` on enter and
 *         cast triggers on the server: offers, the intervening-if recheck on resolution, and undo. Made-up cards.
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

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/count_expr.h>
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
    {"descender", "Name:Test Descender\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You.descended | TriggerZones$ Battlefield | "
                  "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"bear", "Name:Test Bear\nManaCost:2\nTypes:Creature Bear\nPT:2/2\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"},
    {"kithkin", "Name:Test Kithkin\nManaCost:2 W W\nTypes:Creature Kithkin\nPT:2/2\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                "CheckSVar$ CastSA>Count$Adamant_2.White.2.0 | ValidCard$ Card.Self | Execute$ TrigLife\n"
                "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"drowner", "Name:Test Drowner\nManaCost:3 U\nTypes:Creature Merfolk\nPT:3/3\n"
                "T:Mode$ SpellCast | ValidCard$ Card.Self | CheckSVar$ CastSA>Count$Adamant_1.Colorless.0.1 | "
                "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Descender", "Test Kithkin", "Test Drowner"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Bear", "main");
        deck.addCard("Test Bolt", "main");
    }
    return deck.writeToString_Native().toStdString();
}


class DescendSpentGateTest : public ::testing::Test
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

    /// Moves the first card called @p name from the library or hand to @p to outside any command.
    static Server_Card *place(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::DECK, ZoneNames::HAND}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int index = 0; index < cards.size(); ++index) {
                if (cards[index]->getName() != name || from == to) {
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

    /// Moves @p card to @p to with the move command, so the server also notes what entered (a trigger can be offered).
    Server_Card *commandMove(Server_Player *player, Server_Card *card, const char *to)
    {
        Server_CardZone *from = card->getZone();
        const QList<Server_Card *> before = zone(player, to)->getCards();
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from->getName().toStdString());
        cmd->mutable_cards_to_move()->add_card()->set_card_id(from->getName() == QLatin1String(ZoneNames::DECK)
                                                                  ? from->getCards().indexOf(card)
                                                                  : card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        for (Server_Card *added : zone(player, to)->getCards()) {
            if (!before.contains(added)) {
                return added;
            }
        }
        return nullptr;
    }

    Response::ResponseCode cast(Server_Player *player, const QString &name)
    {
        Server_Card *card = place(player, name, ZoneNames::HAND);
        if (!card) {
            return Response::RespNameNotFound;
        }
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_x(0);
        cmd->set_y(0);
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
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

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static void setLife(Server_Player *player, int value)
    {
        player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->setCount(value);
    }

    Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    void endStepOf(int player)
    {
        // Starting a turn clears the turn history, so only a different player's turn is started here.
        if (game->getActivePlayer() != players[player]->getPlayerId()) {
            game->setActivePlayer(players[player]->getPlayerId());
        }
        game->setActivePhase(10);
    }

    /// Moves @p card to @p to as the owner would by hand; returns the card in its new zone.
    Server_Card *moveTo(Server_Player *player, Server_Card *card, const char *to)
    {
        Server_CardZone *from = card->getZone();
        const QList<Server_Card *> before = zone(player, to)->getCards();
        CardToMove move;
        // A library is addressed by position, every other zone by card id.
        move.set_card_id(from->getName() == QLatin1String(ZoneNames::DECK) ? from->getCards().indexOf(card)
                                                                           : card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, from, {&move}, zone(player, to), 0, 0), Response::RespOk);
        ges.sendToGame(game);
        for (Server_Card *added : zone(player, to)->getCards()) {
            if (!before.contains(added)) {
                return added;
            }
        }
        return nullptr;
    }

    /// Puts a card of @p name into @p to from the library, as a move outside any cast.
    Server_Card *putIn(Server_Player *player, const QString &name, const char *to)
    {
        return place(player, name, to);
    }

    Server_Card *createToken(Server_Player *player)
    {
        Command_CreateToken token;
        token.set_zone(ZoneNames::TABLE);
        token.set_card_name("Pebble");
        token.set_pt("1/1");
        token.set_destroy_on_zone_change(true);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdCreateToken(token, rc, ges), Response::RespOk);
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == "Pebble") {
                return card;
            }
        }
        return nullptr;
    }

    Response::ResponseCode nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    /// Hand -> stack (mana recorded as @p spent) -> battlefield. An empty list is a cast the server did not charge.
    Server_Card *castPaid(Server_Player *player, const QString &name, const QList<int> &spent)
    {
        Server_Card *onStack = nullptr;
        if (spent.isEmpty()) {
            // The real cast command: the server notes the cast but nobody paid through it.
            if (cast(player, name) != Response::RespOk) {
                return nullptr;
            }
            for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
                if (card->getName() == name) {
                    onStack = card;
                }
            }
        } else {
            Server_Card *hand = place(player, name, ZoneNames::HAND);
            onStack = hand ? moveTo(player, hand, ZoneNames::STACK) : nullptr;
        }
        if (!onStack) {
            return nullptr;
        }
        if (!spent.isEmpty()) {
            onStack->setManaSpent(spent);
        }
        return commandMove(player, onStack, ZoneNames::TABLE);
    }

    int offerCount(Server_Player *player)
    {
        return static_cast<int>(offers(player).size());
    }
};

TEST_F(DescendSpentGateTest, NothingDescendedMeansNoOffer)
{
    startGame();
    place(players[0], "Test Descender", ZoneNames::TABLE);
    endStepOf(0);
    EXPECT_EQ(offerCount(players[0]), 0);
}

TEST_F(DescendSpentGateTest, DiscardedMilledAndDyingPermanentCardsDescend)
{
    startGame();
    place(players[0], "Test Descender", ZoneNames::TABLE);
    Server_Card *discard = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(discard, nullptr);
    ASSERT_NE(moveTo(players[0], discard, ZoneNames::GRAVE), nullptr);
    endStepOf(0);
    EXPECT_EQ(offerCount(players[0]), 1) << "a discarded creature card";
}

TEST_F(DescendSpentGateTest, AMilledCardDescends)
{
    startGame();
    place(players[0], "Test Descender", ZoneNames::TABLE);
    Server_Card *top = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(top, nullptr);
    Server_Card *library = moveTo(players[0], top, ZoneNames::DECK);
    ASSERT_NE(library, nullptr);
    ASSERT_NE(moveTo(players[0], library, ZoneNames::GRAVE), nullptr);
    endStepOf(0);
    EXPECT_EQ(offerCount(players[0]), 1) << "a creature card from the library";
}

TEST_F(DescendSpentGateTest, ADyingPermanentDescendsAndResolutionRechecksAndUndoRestores)
{
    startGame();
    place(players[0], "Test Descender", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(moveTo(players[0], bear, ZoneNames::GRAVE), nullptr);
    endStepOf(0);
    ASSERT_EQ(offerCount(players[0]), 1);
    const int before = life(players[0]);
    ASSERT_EQ(resolve(players[0], offers(players[0]).last()), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(DescendSpentGateTest, AnInstantATokenOrAnotherPlayersGraveyardDoNotDescend)
{
    startGame();
    place(players[0], "Test Descender", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_NE(bolt, nullptr);
    ASSERT_NE(moveTo(players[0], bolt, ZoneNames::GRAVE), nullptr);
    endStepOf(0);
    EXPECT_EQ(offerCount(players[0]), 0) << "an instant is not a permanent card";

    Server_Card *token = createToken(players[0]);
    ASSERT_NE(token, nullptr);
    moveTo(players[0], token, ZoneNames::GRAVE);
    endStepOf(0);
    EXPECT_EQ(offerCount(players[0]), 0) << "a token is not a card";

    Server_Card *theirs = place(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(theirs, nullptr);
    ASSERT_NE(moveTo(players[1], theirs, ZoneNames::GRAVE), nullptr);
    endStepOf(0);
    EXPECT_EQ(offerCount(players[0]), 0) << "it went to another player's graveyard";
}

TEST_F(DescendSpentGateTest, OnlyTheWatchersOwnerAndOnlyOnTheirEndStep)
{
    startGame();
    place(players[1], "Test Descender", ZoneNames::TABLE);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(moveTo(players[1], bear, ZoneNames::GRAVE), nullptr);
    endStepOf(0);
    EXPECT_EQ(offerCount(players[1]), 0) << "another player's end step";
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    Server_Card *second = place(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(second, nullptr);
    ASSERT_NE(moveTo(players[1], second, ZoneNames::GRAVE), nullptr);
    endStepOf(1);
    EXPECT_EQ(offerCount(players[1]), 1) << "its own end step, after it descended on its own turn";
}

TEST_F(DescendSpentGateTest, NextTurnResetsIt)
{
    startGame();
    place(players[1], "Test Descender", ZoneNames::TABLE);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(moveTo(players[1], bear, ZoneNames::GRAVE), nullptr);
    ASSERT_EQ(nextTurn(players[0]), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    endStepOf(1);
    EXPECT_EQ(offerCount(players[1]), 0) << "the card went to the graveyard last turn";
}

TEST_F(DescendSpentGateTest, AdamantNeedsTheMinimumOfTheColour)
{
    startGame();
    Server_Card *two = castPaid(players[0], "Test Kithkin", {2, 0, 0, 0, 0, 0});
    ASSERT_NE(two, nullptr);
    EXPECT_EQ(offerCount(players[0]), 1) << "two white spent";
    Server_Card *one = castPaid(players[1], "Test Kithkin", {1, 0, 0, 0, 0, 0});
    ASSERT_NE(one, nullptr);
    EXPECT_EQ(offerCount(players[1]), 0) << "one white spent";
    Server_Card *other = castPaid(players[2], "Test Kithkin", {0, 4, 0, 0, 0, 0});
    ASSERT_NE(other, nullptr);
    EXPECT_EQ(offerCount(players[2]), 0) << "four blue, no white";
}

TEST_F(DescendSpentGateTest, AdamantWithNoRecordedManaIsUnknownSoStillOffered)
{
    startGame();
    // Dragged hand -> battlefield: an uncast put-in and a cast made by hand look alike, so nothing is judged.
    Server_Card *hand = place(players[0], "Test Kithkin", ZoneNames::HAND);
    ASSERT_NE(hand, nullptr);
    ASSERT_NE(commandMove(players[0], hand, ZoneNames::TABLE), nullptr);
    EXPECT_EQ(offerCount(players[0]), 1) << "dragged onto the battlefield: unknown, never zero spent";
    Server_Card *manual = castPaid(players[1], "Test Kithkin", {});
    ASSERT_NE(manual, nullptr);
    EXPECT_EQ(offerCount(players[1]), 1) << "a cast the server did not charge: unknown, left to the player";
}

TEST_F(DescendSpentGateTest, AdamantSpellCastWithUnrecordedManaIsUnknownSoStillOffered)
{
    startGame();
    ASSERT_EQ(cast(players[0], "Test Drowner"), Response::RespOk);
    // The server did not charge this cast, so the spent mana is unknown (never "none spent") and the trigger is
    // offered for the player to judge, as for any gate the server cannot read.
    EXPECT_EQ(offerCount(players[0]), 1);
}

} // namespace
