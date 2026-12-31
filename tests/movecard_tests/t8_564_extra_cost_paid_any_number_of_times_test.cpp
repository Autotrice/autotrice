/** @file t8_564_extra_cost_paid_any_number_of_times_test.cpp
 *  @brief T8-564 (block 19a): `K:Replicate:<cost>` is an optional additional cost paid any number of times. The payer
 *         announces the count in Command_PayCost; the server charges the cost that many times, records the count on the
 *         spell apart from the kick count, and the cast trigger copies the spell that many times. Undo takes the
 *         payment and the count back. Conspire and a non-mana replicate cost stay manual (named in the PR).
 *         Made-up scripts only.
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

#include <QFile>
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
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_inc_counter.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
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
    {"repbolt", "Name:Test Replicate Bolt\nManaCost:R\nTypes:Instant\nK:Replicate:1\nA:SP$ DealDamage | ValidTgts$ Any "
                "| NumDmg$ 3\n"},
    {"repenergy", "Name:Test Replicate Energy\nManaCost:R\nTypes:Instant\nK:Replicate:PayEnergy<1>\nA:SP$ DealDamage | "
                  "ValidTgts$ Any | NumDmg$ 3\n"},
    {"repkick", "Name:Test Replicate Kicker\nManaCost:R\nTypes:Instant\nK:Replicate:1\nK:Kicker:1\nA:SP$ DealDamage | "
                "ValidTgts$ Any | NumDmg$ 3\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Replicate Bolt", "main");
        deck.addCard("Test Replicate Energy", "main");
        deck.addCard("Test Replicate Kicker", "main");
    }
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ReplicateTest : public ::testing::Test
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
        resolveFromUnder(player, command, ges);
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

} // namespace

/// Pays @p spell's cost for @p player with @p kicks sent as the announced count; returns the response code.
static Response::ResponseCode
payWith(Server_Player *player, const Server_Card *spell, int kicks, Response_PayCost *out = nullptr)
{
    Command_PayCost cmd;
    cmd.set_card_id(spell->getId());
    if (kicks >= 0) {
        cmd.set_kicks(kicks);
    }
    ResponseContainer rc(0);
    GameEventStorage ges;
    const Response::ResponseCode code = player->cmdPayCost(cmd, rc, ges);
    if (out) {
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            *out = *re;
        }
    }
    return code;
}

static void setPool(Server_Player *player, const QString &name, int value)
{
    for (Server_Counter *c : player->getCounters()) {
        if (c->getName() == name) {
            ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
            return;
        }
    }
    FAIL() << "no pool " << name.toStdString();
}

static int poolOf(Server_Player *player, const QString &name)
{
    for (Server_Counter *c : player->getCounters()) {
        if (c->getName() == name) {
            return c->getCount();
        }
    }
    return -1;
}

#define CAST_REP(var, name)                                                                                            \
    Server_Card *var = place(players[0], (name), ZoneNames::HAND);                                                     \
    ASSERT_EQ(moveCmd(players[0], {var}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);                        \
    ASSERT_EQ(arrowTo(players[0], var, players[1], nullptr), Response::RespOk)

TEST(ReplicateScript, ExpandsToASupportedSelfTriggerAndOnlyAManaCostIsRead)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(kScripts[0][1]));
    ASSERT_EQ(script.faces.size(), 1);
    EXPECT_EQ(script.faces[0].triggers.size(), 1);
    const rules::FaceSupport support = rules::checkSupport(script.faces[0]);
    for (const auto &a : support.abilities) {
        EXPECT_TRUE(a.reasons.isEmpty()) << a.source.toStdString() << ": " << a.reasons.join(",").toStdString();
    }
    for (const auto &k : support.keywordLines) {
        EXPECT_TRUE(k.parsed) << k.reasons.join(",").toStdString();
    }
    // A replicate cost that is not mana (PayEnergy) stays manual: the keyword line is not read.
    const rules::CardScript energy = rules::CardScript::parse(QString::fromUtf8(kScripts[1][1]));
    const rules::FaceSupport energySupport = rules::checkSupport(energy.faces[0]);
    bool refused = false;
    for (const auto &k : energySupport.keywordLines) {
        refused = refused || !k.parsed;
    }
    EXPECT_TRUE(refused);
}

TEST_F(ReplicateTest, TwoReplicatesChargeTheCostTwiceAndMakeTwoCopiesThatKeepTheTarget)
{
    startGame();
    CAST_REP(spell, "Test Replicate Bolt");
    setPool(players[0], "r", 3);
    Response_PayCost response;
    const Response::ResponseCode code = payWith(players[0], spell, 2, &response);
    std::string why;
    for (const std::string &issue : response.issues()) {
        why += issue + "; ";
    }
    ASSERT_TRUE(response.paid()) << "code " << code << " issues " << why;
    EXPECT_EQ(poolOf(players[0], "r"), 0) << "R plus {1} twice";
    EXPECT_EQ(spell->getTimesReplicated(), 2);
    EXPECT_EQ(spell->getTimesKicked(), -1) << "a replicated spell is not kicked";
    const QList<Server_Card *> mine = offers(players[0]);
    ASSERT_EQ(mine.size(), 1);
    ASSERT_EQ(resolveCmd(players[0], mine[0]), Response::RespOk);
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 2);
    for (Server_Card *copy : copies) {
        EXPECT_EQ(copy->getName(), "Test Replicate Bolt");
        EXPECT_EQ(copy->getTimesKicked(), -1);
        const QList<Server_Arrow *> arrows = arrowsFrom(players[0], copy);
        ASSERT_EQ(arrows.size(), 1) << "each copy needs its target arrow";
        EXPECT_EQ(arrows.first()->getTargetItem(), players[1]);
    }
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a copy is not cast, so it has no replicate trigger";
    for (Server_Card *copy : copies) {
        ASSERT_EQ(resolveCmd(players[0], copy), Response::RespOk);
    }
    EXPECT_EQ(life(players[1]), 34) << "two copies of a 3-damage spell";
}

TEST_F(ReplicateTest, ZeroReplicatesMakesNoCopies)
{
    startGame();
    CAST_REP(spell, "Test Replicate Bolt");
    setPool(players[0], "r", 1);
    ASSERT_EQ(payWith(players[0], spell, 0), Response::RespOk);
    EXPECT_EQ(spell->getTimesReplicated(), 0);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
}

TEST_F(ReplicateTest, UndoingThePaymentTakesBackTheCountAndTheMana)
{
    startGame();
    CAST_REP(spell, "Test Replicate Bolt");
    setPool(players[0], "r", 3);
    ASSERT_EQ(payWith(players[0], spell, 2), Response::RespOk);
    ASSERT_EQ(spell->getTimesReplicated(), 2);
    Command_UndoMana undo;
    ResponseContainer urc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdUndoMana(undo, urc, ges), Response::RespOk);
    EXPECT_EQ(spell->getTimesReplicated(), -1);
    EXPECT_EQ(poolOf(players[0], "r"), 3);
}

TEST_F(ReplicateTest, ACountWithoutPayingStaysManual)
{
    startGame();
    CAST_REP(spell, "Test Replicate Bolt");
    setPool(players[0], "r", 1);
    // Paid by the table's own choice (no count announced): the count is unknown, so the copy trigger is left to the
    // players rather than guessing none.
    ASSERT_EQ(payWith(players[0], spell, -1), Response::RespOk);
    EXPECT_EQ(spell->getTimesReplicated(), -1);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
}

TEST_F(ReplicateTest, ANonManaReplicateCostIsNotPaidByTheServer)
{
    startGame();
    CAST_REP(spell, "Test Replicate Energy");
    setPool(players[0], "r", 1);
    Response_PayCost response;
    payWith(players[0], spell, 1, &response);
    EXPECT_FALSE(response.paid());
    EXPECT_EQ(spell->getTimesReplicated(), -1);
}

TEST_F(ReplicateTest, ReplicateBesideKickerIsNotPaidByTheServer)
{
    startGame();
    CAST_REP(spell, "Test Replicate Kicker");
    setPool(players[0], "r", 3);
    payWith(players[0], spell, 1);
    EXPECT_EQ(spell->getTimesReplicated(), -1) << "the count would be ambiguous with the kick count";
}
