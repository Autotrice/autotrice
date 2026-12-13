/** @file delayed_spell_cast_test.cpp
 *  @brief DELAYED-SPELL-CAST: a delayed `Mode$ SpellCast` trigger ("when you next cast an instant or sorcery
 *         spell this turn, copy it") registered by a resolving spell: one-shot, filters, lapse, undo, refusals.
 *         Made-up cards.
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
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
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
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"bolt2", "Name:Test Spark\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1\n"},
    {"mirror", "Name:Test Mirror\nManaCost:1 R\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1 | SubAbility$ Delay\n"
               "SVar:Delay:DB$ DelayedTrigger | Mode$ SpellCast | ValidCard$ Instant,Sorcery | "
               "ValidActivatingPlayer$ You | ThisTurn$ True | Execute$ TrigCopy\n"
               "SVar:TrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | MayChooseTarget$ True\n"},
    {"open", "Name:Test Open\nManaCost:1 R\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1 | SubAbility$ Delay\n"
             "SVar:Delay:DB$ DelayedTrigger | Mode$ SpellCast | ValidCard$ Instant,Sorcery | "
             "ValidActivatingPlayer$ You | Execute$ TrigCopy\n"
             "SVar:TrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | MayChooseTarget$ True\n"},
    {"static", "Name:Test Static\nManaCost:1 R\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1 | SubAbility$ Delay\n"
               "SVar:Delay:DB$ DelayedTrigger | Mode$ SpellCast | ValidCard$ Instant,Sorcery | "
               "ValidActivatingPlayer$ You | ThisTurn$ True | Static$ True | Execute$ TrigCopy\n"
               "SVar:TrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | MayChooseTarget$ True\n"},
    {"badfilter", "Name:Test Badfilter\nManaCost:1 R\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1 | SubAbility$ Delay\n"
                  "SVar:Delay:DB$ DelayedTrigger | Mode$ SpellCast | ValidCard$ Instant.Bogus | "
                  "ValidActivatingPlayer$ You | ThisTurn$ True | Execute$ TrigCopy\n"
                  "SVar:TrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | MayChooseTarget$ True\n"},
    {"badexec", "Name:Test Badexec\nManaCost:1 R\nTypes:Instant\nA:SP$ GainLife | LifeAmount$ 1 | SubAbility$ Delay\n"
                "SVar:Delay:DB$ DelayedTrigger | Mode$ SpellCast | ValidCard$ Instant,Sorcery | "
                "ValidActivatingPlayer$ You | ThisTurn$ True | Execute$ TrigNone\n"
                "SVar:TrigNone:DB$ Bogus | Defined$ TriggeredSpellAbility\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bolt", "Test Bolt", "Test Spark", "Test Mirror", "Test Mirror", "Test Open",
                             "Test Static", "Test Badfilter", "Test Badexec", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class DelayedSpellCastTest : public ::testing::Test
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
    Response::ResponseCode moveCmd(Server_Player *player, const QList<Server_Card *> &cards, const char *from,
                                   const char *to)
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
} // namespace


TEST_F(DelayedSpellCastTest, CopiesTheNextMatchingSpellOnlyOnce)
{
    startGame();
    Server_Card *mirror = place(players[0], "Test Mirror", ZoneNames::HAND);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *spark = place(players[0], "Test Spark", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {mirror}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], mirror), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1) << "the delayed trigger is registered";

    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    // CR 603.7b: a second matching spell the same turn finds the trigger spent.
    ASSERT_EQ(moveCmd(players[0], {spark}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], spark, players[1], nullptr), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);

    // The copy is of the spell that set it off, though another spell sits above it on the stack.
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1);
    EXPECT_EQ(copies.first()->getName(), "Test Bolt");
}

TEST_F(DelayedSpellCastTest, ASpellThatDoesNotMatchOrIsNotYoursDoesNotUseItUp)
{
    startGame();
    Server_Card *mirror = place(players[0], "Test Mirror", ZoneNames::HAND);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *theirs = place(players[1], "Test Bolt", ZoneNames::HAND);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {mirror}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], mirror), Response::RespOk);

    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a creature spell is not an instant or sorcery";
    ASSERT_EQ(moveCmd(players[1], {theirs}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[1], theirs, players[2], nullptr), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "an opponent's spell is not yours";
    EXPECT_TRUE(offers(players[1]).isEmpty());
    ASSERT_EQ(game->getEffectStatics().size(), 1) << "nothing was spent";

    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(DelayedSpellCastTest, ThisTurnLapsesButWithoutItTheTriggerWaits)
{
    startGame();
    Server_Card *mirror = place(players[0], "Test Mirror", ZoneNames::HAND);
    Server_Card *open = place(players[0], "Test Open", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {mirror}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], mirror), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {open}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], open), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 2);
    game->setActivePlayer(1);
    game->setActivePlayer(0);
    ASSERT_EQ(game->getEffectStatics().size(), 1) << "the ThisTurn one lapsed, the other waits";
    const int before = offers(players[0]).size(); // Mirror was still live when Open was cast
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), before + 1) << "the ThisTurn one lapsed; the open one fires";
}

TEST_F(DelayedSpellCastTest, TwoInstancesBothTriggerOnTheSameSpell)
{
    startGame();
    for (int i = 0; i < 2; ++i) {
        Server_Card *mirror = place(players[0], "Test Mirror", ZoneNames::HAND);
        ASSERT_EQ(moveCmd(players[0], {mirror}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
        ASSERT_EQ(resolveCmd(players[0], mirror), Response::RespOk);
    }
    ASSERT_EQ(game->getEffectStatics().size(), 2);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 2);
}

TEST_F(DelayedSpellCastTest, UndoOfTheResolveRemovesTheTrigger)
{
    startGame();
    Server_Card *mirror = place(players[0], "Test Mirror", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {mirror}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], mirror), Response::RespOk);
    ASSERT_EQ(game->getEffectStatics().size(), 1);
    GameCommand command;
    command.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    EXPECT_TRUE(game->getEffectStatics().isEmpty());
}

TEST_F(DelayedSpellCastTest, UnreadFormsRegisterNothing)
{
    for (const char *name : {"Test Static", "Test Badfilter", "Test Badexec"}) {
        startGame();
        Server_Card *card = place(players[0], name, ZoneNames::HAND);
        ASSERT_EQ(moveCmd(players[0], {card}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
        resolveCmd(players[0], card);
        EXPECT_TRUE(game->getEffectStatics().isEmpty()) << name;
        delete game;
        game = nullptr;
    }
}
