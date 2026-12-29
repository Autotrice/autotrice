/** @file discard_trigger_test.cpp
 *  @brief Mode$ Discarded triggers offered after the Discard effect and after cycling (TRIG-DISCARD).
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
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
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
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
#include <libcockatrice/rules/script_support.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (this test is in grouped-tests.cmake).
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
    {"any_discard", "Name:Test Any Discard\nManaCost:2\nTypes:Artifact\n"
                    "T:Mode$ Discarded | ValidCard$ Card | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                    "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"my_discard", "Name:Test My Discard\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ Discarded | ValidPlayer$ You | ValidCard$ Creature | TriggerZones$ Battlefield | "
                   "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"opp_discard", "Name:Test Opp Discard\nManaCost:2\nTypes:Artifact\n"
                    "T:Mode$ Discarded | ValidPlayer$ Opponent | ValidCard$ Card.YouOwn | TriggerZones$ Battlefield | "
                    "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"cause_discard", "Name:Test Cause Discard\nManaCost:2\nTypes:Artifact\n"
                      "T:Mode$ Discarded | ValidCard$ Card | ValidCause$ Spell | TriggerZones$ Battlefield | "
                      "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"holding", "Name:Test Holding\nManaCost:2\nTypes:Artifact\n"
                "T:Mode$ Discarded | ValidCard$ Card.YouCtrl | TriggerZones$ Battlefield | Execute$ TrigExile\n"
                "SVar:TrigExile:DB$ ChangeZone | Defined$ TriggeredCard | Origin$ Graveyard | Destination$ Exile\n"},
    {"copier", "Name:Test Copier\nManaCost:2\nTypes:Artifact\n"
               "T:Mode$ Discarded | ValidCard$ Creature.YouOwn | TriggerZones$ Battlefield | Execute$ TrigCopy\n"
               "SVar:TrigCopy:DB$ CopyPermanent | Defined$ TriggeredCard | SetPower$ 4 | SetToughness$ 4 | "
               "TokenTapped$ True\n"},
    {"churner", "Name:Test Churner\nManaCost:B\nTypes:Sorcery\n"
                "A:SP$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | DiscardValid$ Card.Creature\n"},
    {"cycler", "Name:Test Cycler\nManaCost:3 G\nTypes:Creature Beast\nPT:3/3\nK:Cycling:2\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Any Discard", "Test My Discard", "Test Opp Discard", "Test Cause Discard",
                             "Test Churner", "Test Cycler", "Test Holding", "Test Copier"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DiscardTriggerTest : public ::testing::Test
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

    void startGame(bool automate = true)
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
                          .automateCardEffects = automate};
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

    /// Moves the first card called @p name from the library to @p to (a zone name) outside any command.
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
                move.set_card_id(index); // hidden zones address a card by position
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
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    Response::ResponseCode cycleCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_zone(ZoneNames::HAND);
        cmd->set_card_id(card->getId());
        cmd->set_cycle(true);
        cmd->set_pay_cost(false);
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p card from hand to graveyard.
    Response::ResponseCode moveCmd(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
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
};

TEST_F(DiscardTriggerTest, CyclingOffersByDiscarderAndCard)
{
    startGame();
    place(players[0], "Test Any Discard", ZoneNames::TABLE);
    place(players[0], "Test My Discard", ZoneNames::TABLE);
    place(players[1], "Test Opp Discard", ZoneNames::TABLE);
    place(players[1], "Test Cause Discard", ZoneNames::TABLE);
    Server_Card *cycler = place(players[0], "Test Cycler", ZoneNames::HAND);

    ASSERT_EQ(cycleCmd(players[0], cycler), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(offers(players[0]).size(), 2) << "any-card and my-creature watchers";
    EXPECT_EQ(offers(players[1]).size(), 0) << "Card.YouOwn is not theirs; ValidCause$ stays manual";
}

TEST_F(DiscardTriggerTest, OpponentDiscardIsNotMyDiscard)
{
    startGame();
    place(players[0], "Test My Discard", ZoneNames::TABLE);
    place(players[1], "Test Any Discard", ZoneNames::TABLE);
    Server_Card *cycler = place(players[1], "Test Cycler", ZoneNames::HAND);

    ASSERT_EQ(cycleCmd(players[1], cycler), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 0) << "ValidPlayer$ You is the watcher's controller";
    EXPECT_EQ(offers(players[1]).size(), 1);
}

TEST_F(DiscardTriggerTest, OpponentPlayerFilterJudgesOwnership)
{
    startGame();
    place(players[0], "Test Opp Discard", ZoneNames::TABLE);
    Server_Card *theirs = place(players[1], "Test Cycler", ZoneNames::HAND);
    ASSERT_EQ(cycleCmd(players[1], theirs), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 0) << "an opponent discarded, but the card is not the watcher's own";
}

TEST_F(DiscardTriggerTest, DiscardEffectOffers)
{
    startGame();
    place(players[0], "Test Any Discard", ZoneNames::TABLE);
    // Empty the hand into the library, then hold exactly one creature so the discard needs no question.
    while (!zone(players[0], ZoneNames::HAND)->getCards().isEmpty()) {
        CardToMove move;
        move.set_card_id(0);
        GameEventStorage mg;
        ASSERT_EQ(players[0]->moveCard(mg, zone(players[0], ZoneNames::HAND), {&move}, zone(players[0], ZoneNames::DECK), 0, 0),
                  Response::RespOk);
    }
    place(players[0], "Test Cycler", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Test Churner", ZoneNames::STACK);

    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_GE(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(DiscardTriggerTest, ManualMoveIsNotADiscard)
{
    startGame();
    place(players[0], "Test Any Discard", ZoneNames::TABLE);
    Server_Card *cycler = place(players[0], "Test Cycler", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], cycler, ZoneNames::HAND, ZoneNames::GRAVE), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

// DR2a: Defined$ TriggeredCard on a Discarded trigger is the card in the graveyard it was discarded to.
TEST_F(DiscardTriggerTest, TriggeredCardIsTheDiscardedCardInTheGraveyard)
{
    startGame();
    place(players[0], "Test Holding", ZoneNames::TABLE);
    Server_Card *cycler = place(players[0], "Test Cycler", ZoneNames::HAND);
    ASSERT_EQ(cycleCmd(players[0], cycler), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1);

    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_TRUE(zone(players[0], ZoneNames::GRAVE)->getCards().isEmpty());
    ASSERT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().first()->getName(), QStringLiteral("Test Cycler"));
}

// Hashaton's shape: a token copy of the discarded card, read from the card as it was (it is in the graveyard now).
TEST_F(DiscardTriggerTest, CopyOfTheDiscardedCardUsesItsLastKnownFacts)
{
    startGame();
    place(players[0], "Test Copier", ZoneNames::TABLE);
    Server_Card *cycler = place(players[0], "Test Cycler", ZoneNames::HAND);
    ASSERT_EQ(cycleCmd(players[0], cycler), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    int copies = 0;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        copies += card->getName() == QStringLiteral("Test Cycler");
    }
    EXPECT_EQ(copies, 1);
    EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), 1) << "the discarded card stays where it is";
}

// CR 400.7: a card that left the graveyard before the trigger resolved is a new object; nothing happens to it.
TEST_F(DiscardTriggerTest, TriggeredCardThatMovedAgainIsLeftAlone)
{
    startGame();
    place(players[0], "Test Holding", ZoneNames::TABLE);
    Server_Card *cycler = place(players[0], "Test Cycler", ZoneNames::HAND);
    ASSERT_EQ(cycleCmd(players[0], cycler), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *offer = offers(players[0]).first();
    ASSERT_EQ(
        moveCmd(players[0], zone(players[0], ZoneNames::GRAVE)->getCards().first(), ZoneNames::GRAVE, ZoneNames::HAND),
        Response::RespOk);

    resolveCmd(players[0], offer);
    EXPECT_TRUE(zone(players[0], ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().contains(cycler));
}

TEST_F(DiscardTriggerTest, AutomationOffOffersNothing)
{
    startGame(false);
    place(players[0], "Test Any Discard", ZoneNames::TABLE);
    Server_Card *cycler = place(players[0], "Test Cycler", ZoneNames::HAND);
    cycleCmd(players[0], cycler);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

} // namespace
