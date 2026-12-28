/** @file counter_defined_target_test.cpp
 *  @brief A2: Counter.Defined and Counter.TargetType: a SpellCast trigger counters the spell it is about, and
 *         TargetType$ words with controller / card limits. Uses made-up scripts only.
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
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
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
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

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
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"stubborn", "Name:Test Stubborn\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:CantBeCountered\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"hexer", "Name:Test Hexer\nManaCost:2 U\nTypes:Enchantment\n"
              "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Opponent | TriggerZones$ Battlefield | "
              "Execute$ TrigCounter\nSVar:TrigCounter:DB$ Counter | Defined$ TriggeredSpellAbility\n"},
    {"exiler", "Name:Test Exiler\nManaCost:2 U\nTypes:Enchantment\n"
               "T:Mode$ SpellCast | ValidCard$ Card | ValidActivatingPlayer$ Opponent | TriggerZones$ Battlefield | "
               "Execute$ TrigCounter\nSVar:TrigCounter:DB$ Counter | Defined$ TriggeredSpellAbility | "
               "Destination$ Exile\n"},
    {"noncreature", "Name:Test Noncreature Denial\nManaCost:U U\nTypes:Instant\n"
                    "A:SP$ Counter | TargetType$ Spell.nonCreature | ValidTgts$ Card\n"},
    {"theirs", "Name:Test Their Denial\nManaCost:U U\nTypes:Instant\n"
               "A:SP$ Counter | TargetType$ Spell.OppCtrl | ValidTgts$ Card\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bear", "Test Stubborn", "Test Bolt", "Test Hexer", "Test Exiler",
                             "Test Noncreature Denial", "Test Their Denial"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CounterDefinedTargetTest : public ::testing::Test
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
                if (cards[index]->getName() != name || from == to) {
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

    Response::ResponseCode drawCmd(Server_Player *player, int number)
    {
        GameCommand command;
        command.MutableExtension(Command_DrawCards::ext)->set_number(number);
        return send(player, command);
    }

    Response::ResponseCode tapCmd(Server_Player *player, Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card ? card->getId() : -1);
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        return send(player, command);
    }

    Response::ResponseCode activateCmd(Server_Player *player, Server_Card *card, int index = 0)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ActivateAbility::ext);
        cmd->set_card_id(card->getId());
        cmd->set_ability_index(index);
        return send(player, command);
    }

    Response::ResponseCode undoCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        return send(player, command);
    }

    /// A client's Command_MoveCard of @p cards in one command, from @p from to the same player's @p to.
    Response::ResponseCode
    moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(from);
        for (const Server_Card *card : cards) {
            cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        }
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        return send(player, command);
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode lifeCmd(Server_Player *player, int delta)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_IncCounter::ext);
        cmd->set_counter_id(0);
        cmd->set_delta(delta);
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

    /// An arrow from @p source on @p from's stack to a card (on whatever zone it is in) or, with no card, to @p to.
    Response::ResponseCode arrowTo(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        if (target) {
            cmd->set_target_zone(target->getZone()->getName().toStdString());
            cmd->set_target_card_id(target->getId());
        }
        return send(from, command);
    }

    static QList<Server_Card *> copiesOn(Server_Player *player)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->getDestroyOnZoneChange() && !card->isOfferedTrigger() && !card->isOfferedAbility()) {
                result.append(card);
            }
        }
        return result;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static QList<Server_Arrow *> arrowsFrom(Server_Player *player, const Server_Card *card)
    {
        QList<Server_Arrow *> result;
        for (Server_Arrow *arrow : player->getArrows()) {
            if (arrow->getStartCard() == card) {
                result.append(arrow);
            }
        }
        return result;
    }
};

bool onStack(Server_Player *player, const Server_Card *card)
{
    return card && card->getZone() && card->getZone()->getName() == QLatin1String(ZoneNames::STACK) &&
           card->getZone()->getPlayer() == player;
}

TEST_F(CounterDefinedTargetTest, TriggeredSpellIsCounteredAndUndoBringsItBack)
{
    startGame();
    place(players[0], "Test Hexer", ZoneNames::TABLE);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], {bear}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_FALSE(onStack(players[1], bear));
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1) << "countered: to its owner's graveyard";
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().first()->getName(), "Test Bear");

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(zone(players[1], ZoneNames::GRAVE)->getCards().isEmpty());
    EXPECT_TRUE(onStack(players[1], bear)) << "the countered spell is back on the stack";
    EXPECT_EQ(offers(players[0]).size(), 1) << "and so is the trigger";
}

TEST_F(CounterDefinedTargetTest, DestinationExileIsHonoured)
{
    startGame();
    place(players[0], "Test Exiler", ZoneNames::TABLE);
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_TRUE(zone(players[1], ZoneNames::GRAVE)->getCards().isEmpty());
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 1);
}

TEST_F(CounterDefinedTargetTest, ASpellThatCantBeCounteredIsLeftOnTheStack)
{
    startGame();
    place(players[0], "Test Hexer", ZoneNames::TABLE);
    Server_Card *stubborn = place(players[1], "Test Stubborn", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], {stubborn}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_TRUE(onStack(players[1], stubborn));
    EXPECT_TRUE(zone(players[1], ZoneNames::GRAVE)->getCards().isEmpty());
}

TEST_F(CounterDefinedTargetTest, NoTriggerWhenAutomationIsOff)
{
    startGame(false);
    place(players[0], "Test Hexer", ZoneNames::TABLE);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], {bear}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
    EXPECT_TRUE(onStack(players[1], bear)) << "nothing is automated";
}

TEST_F(CounterDefinedTargetTest, SpellNonCreatureCountersAnInstantNotACreature)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::HAND);
    Server_Card *bolt = place(players[1], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], {bear}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(moveCmd(players[1], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    Server_Card *denial = place(players[0], "Test Noncreature Denial", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {denial}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);

    // A creature spell is outside Spell.nonCreature: nothing is countered and the counterspell stays.
    ASSERT_EQ(arrowTo(players[0], denial, players[1], bear), Response::RespOk);
    resolveCmd(players[0], denial);
    EXPECT_TRUE(onStack(players[1], bear));
    EXPECT_TRUE(onStack(players[0], denial));
    for (Server_Arrow *arrow : arrowsFrom(players[0], denial)) {
        players[0]->deleteArrow(arrow->getId());
    }

    ASSERT_EQ(arrowTo(players[0], denial, players[1], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], denial), Response::RespOk);
    EXPECT_FALSE(onStack(players[1], bolt));
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_TRUE(onStack(players[1], bear));
}

TEST_F(CounterDefinedTargetTest, SpellOppCtrlRefusesYourOwnSpell)
{
    startGame();
    Server_Card *mine = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *theirs = place(players[1], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {mine}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(moveCmd(players[1], {theirs}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    Server_Card *denial = place(players[0], "Test Their Denial", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {denial}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);

    ASSERT_EQ(arrowTo(players[0], denial, players[0], mine), Response::RespOk);
    resolveCmd(players[0], denial);
    EXPECT_TRUE(onStack(players[0], mine));
    EXPECT_TRUE(onStack(players[0], denial));
    for (Server_Arrow *arrow : arrowsFrom(players[0], denial)) {
        players[0]->deleteArrow(arrow->getId());
    }

    ASSERT_EQ(arrowTo(players[0], denial, players[1], theirs), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], denial), Response::RespOk);
    EXPECT_FALSE(onStack(players[1], theirs));
    EXPECT_TRUE(onStack(players[0], mine));
}

} // namespace
