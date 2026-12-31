/** @file trigger_word_gate_test.cpp
 *  @brief PlayerTurn$, Threshold$, Hellbent$, Metalcraft$, Delirium$ and Revolt$ True as gates on any trigger mode.
 *         Scripts are made-up cards in Forge syntax.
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
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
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
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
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
    {"revolt_etb", "Name:Test Revolt Watcher\nManaCost:2\nTypes:Artifact\n"
                   "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other+YouCtrl | "
                   "Revolt$ True | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                   "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"delirium_attack", "Name:Test Delirium Attacker\nManaCost:2\nTypes:Artifact\n"
                        "T:Mode$ Attacks | ValidCard$ Creature.YouCtrl | Delirium$ True | TriggerZones$ Battlefield | "
                        "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"life_turn", "Name:Test Life Turn\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ LifeGained | ValidPlayer$ Player | PlayerTurn$ True | TriggerZones$ Battlefield | "
                  "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"threshold_draw", "Name:Test Threshold Draw\nManaCost:2\nTypes:Artifact\n"
                       "T:Mode$ Drawn | ValidCard$ Card.YouCtrl | Threshold$ True | TriggerZones$ Battlefield | "
                       "Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"two_words", "Name:Test Two Words\nManaCost:2\nTypes:Artifact\n"
                  "T:Mode$ Drawn | ValidCard$ Card.YouCtrl | Threshold$ True | Hellbent$ True | "
                  "TriggerZones$ Battlefield | Execute$ TrigLife\nSVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
    {"relic", "Name:Test Relic\nManaCost:1\nTypes:Artifact\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"},
    {"cantrip", "Name:Test Cantrip\nManaCost:U\nTypes:Sorcery\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Revolt Watcher", "Test Delirium Attacker", "Test Life Turn", "Test Threshold Draw", "Test Two Words",
          "Test Relic", "Test Bolt", "Test Cantrip", "Test Bear", "Test Bear", "Test Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class TriggerWordGateTest : public ::testing::Test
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
        passAsJudge(command, ges);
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

    Response::ResponseCode nextTurnCmd(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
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

    /// `sender` (default `from`) is the player who draws the arrow; `from` owns the stack the source sits on.
    Response::ResponseCode arrowCmd(Server_Player *from,
                                    Server_Card *source,
                                    Server_Player *to,
                                    Server_Card *target,
                                    Server_Player *sender = nullptr)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_target_card_id(target->getId());
        return send(sender ? sender : from, command);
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

    static constexpr int kDeclareAttackers = 5;

    void attack(Server_Card *creature)
    {
        Command_DeclareAttacker cmd;
        cmd.set_card_id(creature->getId());
        cmd.set_defender_player_id(1);
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        ges.sendToGame(game);
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges2;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges2), Response::RespOk);
        ges2.sendToGame(game);
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }
};

rules::TriggerSpec specOf(const QString &params)
{
    return rules::TriggerSpec::parse(rules::ScriptAbility::parse(params));
}

TEST_F(TriggerWordGateTest, RevoltOffersOnlyAfterAPermanentLeft)
{
    startGame();
    place(players[0], "Test Revolt Watcher", ZoneNames::TABLE);
    Server_Card *first = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *early = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {early}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "nothing has left the battlefield this turn";

    ASSERT_EQ(moveCmd(players[0], {first}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    Server_Card *second = place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {second}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "a permanent left this turn";
}

TEST_F(TriggerWordGateTest, AttacksWithDeliriumNeedsFourTypesInTheGraveyard)
{
    startGame();
    place(players[0], "Test Delirium Attacker", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    place(players[0], "Test Bear", ZoneNames::GRAVE);
    place(players[0], "Test Relic", ZoneNames::GRAVE);
    place(players[0], "Test Bolt", ZoneNames::GRAVE);
    attack(place(players[0], "Test Bear", ZoneNames::TABLE));
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "three card types is not delirium";
}

TEST_F(TriggerWordGateTest, AttacksWithDeliriumOffersWithFourTypes)
{
    startGame();
    place(players[0], "Test Delirium Attacker", ZoneNames::TABLE);
    game->setActivePhase(kDeclareAttackers);
    for (const char *name : {"Test Bear", "Test Relic", "Test Bolt", "Test Cantrip"}) {
        place(players[0], name, ZoneNames::GRAVE);
    }
    attack(place(players[0], "Test Bear", ZoneNames::TABLE));
    EXPECT_EQ(offers(players[0]).size(), 1);
}

TEST_F(TriggerWordGateTest, LifeGainedPlayerTurnIsYourTurnOnly)
{
    startGame();
    place(players[0], "Test Life Turn", ZoneNames::TABLE);
    ASSERT_EQ(lifeCmd(players[1], 2), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "an opponent gained life on my turn";

    ASSERT_EQ(nextTurnCmd(players[0]), Response::RespOk);
    ASSERT_EQ(game->getActivePlayer(), players[1]->getPlayerId());
    const int before = int(offers(players[0]).size());
    ASSERT_EQ(lifeCmd(players[1], 2), Response::RespOk);
    EXPECT_EQ(int(offers(players[0]).size()), before) << "on the opponent's turn the gate is closed";
}

TEST_F(TriggerWordGateTest, ThresholdLostBeforeResolveDoesNothing)
{
    startGame();
    place(players[0], "Test Threshold Draw", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "an empty graveyard is not threshold";

    QList<Server_Card *> grave;
    for (int i = 0; i < 7; ++i) {
        grave.append(place(players[0], "Forest", ZoneNames::GRAVE));
    }
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);

    ASSERT_EQ(moveCmd(players[0], {grave.last()}, ZoneNames::GRAVE, ZoneNames::HAND), Response::RespOk);
    const int before = life(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(life(players[0]), before) << "threshold was lost before it resolved";
}

TEST_F(TriggerWordGateTest, TwoWordsOnOneTriggerStayManual)
{
    startGame();
    place(players[0], "Test Two Words", ZoneNames::TABLE);
    for (int i = 0; i < 7; ++i) {
        place(players[0], "Forest", ZoneNames::GRAVE);
    }
    ASSERT_EQ(drawCmd(players[0], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(TriggerWordGateTest, SpecsMapOnlyTheTrueFormAndOneCondition)
{
    const QString zone = "Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.YouCtrl";
    const rules::TriggerSpec revolt = specOf(zone + " | Revolt$ True");
    EXPECT_TRUE(revolt.supported());
    EXPECT_TRUE(revolt.revolt);

    // #2164 read Revolt$ None as the inverse count gate (not the revolt flag); beside another gate it stays manual.
    EXPECT_TRUE(specOf(zone + " | Revolt$ None").supported());
    EXPECT_FALSE(specOf(zone + " | Revolt$ None").revolt);
    EXPECT_FALSE(specOf(zone + " | Revolt$ None | IsPresent$ Creature.YouCtrl").supported());
    EXPECT_FALSE(specOf(zone + " | PlayerTurn$ False").supported());
    EXPECT_FALSE(specOf(zone + " | Threshold$ False").supported());

    const rules::TriggerSpec turn = specOf(zone + " | PlayerTurn$ True");
    EXPECT_TRUE(turn.supported());
    EXPECT_TRUE(turn.gate.conditional);
    EXPECT_EQ(turn.gate.named, "PlayerTurn");

    const rules::TriggerSpec two = specOf(zone + " | Hellbent$ True | Metalcraft$ True");
    EXPECT_FALSE(two.supported());
    EXPECT_TRUE(two.unsupported.contains("trigger-param:ChangesZone.Hellbent"));
    EXPECT_TRUE(two.unsupported.contains("trigger-param:ChangesZone.Metalcraft"));
    EXPECT_FALSE(two.gate.conditional);

    const rules::TriggerSpec beside = specOf(zone + " | Condition$ Threshold | Hellbent$ True");
    EXPECT_FALSE(beside.supported());
    EXPECT_TRUE(beside.unsupported.contains("trigger-param:ChangesZone.Hellbent"));
}

TEST_F(TriggerWordGateTest, ModesThatReadTheirOwnWordsAreNotGatedTwice)
{
    const rules::TriggerSpec cast = specOf("Mode$ SpellCast | ValidCard$ Creature | PlayerTurn$ True");
    EXPECT_TRUE(cast.supported());
    EXPECT_FALSE(cast.gate.conditional);
    EXPECT_EQ(cast.turn, rules::TriggerSpec::TurnFilter::YourTurn);

    const rules::TriggerSpec lost = specOf("Mode$ LifeLost | ValidPlayer$ Opponent | PlayerTurn$ True");
    EXPECT_TRUE(lost.supported());
    EXPECT_FALSE(lost.gate.conditional);

    const rules::TriggerSpec phase =
        specOf("Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | Delirium$ True | Revolt$ True");
    EXPECT_TRUE(phase.supported());
    EXPECT_TRUE(phase.revolt);
    EXPECT_EQ(phase.gate.named, "Delirium");

    const rules::TriggerSpec castRevolt = specOf("Mode$ SpellCast | ValidCard$ Creature | Revolt$ True");
    EXPECT_FALSE(castRevolt.supported()) << "a spell's own trigger is judged without the revolt check";
}

} // namespace
