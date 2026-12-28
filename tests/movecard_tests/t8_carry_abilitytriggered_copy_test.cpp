// Built by the *_test.cpp glob in tests/movecard_tests/CMakeLists.txt (test-list.cmake was removed in #3694).
/** @file t8_carry_abilitytriggered_copy_test.cpp
 *  @brief Mode$ AbilityTriggered (ValidMode ChangesZone, ValidSource, TriggeredOwnAbility): a creature entering
 *         causes a triggered ability of that creature to trigger, and the watcher copies it (Defined$
 *         TriggeredSpellAbility). Made-up cards.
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
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

RNG_Abstract *rng = nullptr; // standalone test: the server code reads this global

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
    {"spawn", "Name:Test Spawn\nManaCost:2 U\nTypes:Creature Horror\nPT:2/2\n"
              "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
              "Execute$ TrigGain | TriggerDescription$ When this enters, gain 1 life.\n"
              "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"mimic", "Name:Test Mimic\nManaCost:2 U\nTypes:Creature Fish\nPT:2/3\n"
              "T:Mode$ AbilityTriggered | TriggerZones$ Battlefield | ValidDestination$ Battlefield | "
              "ValidMode$ ChangesZone,ChangesZoneAll | Execute$ DBCopy | ValidSource$ Creature.OppCtrl | "
              "TriggeredOwnAbility$ True | TriggerDescription$ Copy it.\n"
              "SVar:DBCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Optional$ True | "
              "MayChooseTarget$ True\n"},
    {"watcher", "Name:Test Watcher\nManaCost:2 U\nTypes:Creature Fish\nPT:1/1\n"
                "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.Other | "
                "TriggerZones$ Battlefield | Execute$ TrigGain | TriggerDescription$ Gain 1 life.\n"
                "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"scout", "Name:Test Scout\nManaCost:1 R\nTypes:Creature Soldier\nPT:2/2\n"
              "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigGain | TriggerDescription$ Gain 1 life.\n"
              "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"quest", "Name:Test Quest\nManaCost:1 R\nTypes:Enchantment\n"
              "T:Mode$ AbilityTriggered | TriggerZones$ Battlefield | ValidMode$ Attacks,AttackersDeclared | "
              "Execute$ TrigPut | ValidSource$ Creature.YouCtrl | TriggeredOwnAbility$ True\n"
              "SVar:TrigPut:DB$ PutCounter | Defined$ Self | CounterType$ QUEST | CounterNum$ 1 | SubAbility$ DBCopy\n"
              "SVar:DBCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | Optional$ True | "
              "MayChooseTarget$ True | ConditionPresent$ Card.Self+counters_GE2_QUEST\n"},
    {"mimicallies", "Name:Test Mimic Allies\nManaCost:2 U\nTypes:Creature Fish\nPT:2/3\n"
                    "T:Mode$ AbilityTriggered | TriggerZones$ Battlefield | ValidDestination$ Battlefield | "
                    "ValidMode$ ChangesZone | Execute$ DBCopy | ValidSource$ Creature.YouCtrl | "
                    "TriggeredOwnAbility$ True\n"
                    "SVar:DBCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Spawn", "Test Mimic", "Test Mimic Allies", "Test Watcher", "Test Scout", "Test Quest"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class AbilityTriggeredCopyTest : public ::testing::Test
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

    Event_PromptRequest lastPrompt; ///< The prompt the last command asked, if any.

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        const Response::ResponseCode response = player->processGameCommand(command, rc, ges);
        lastPrompt = Event_PromptRequest();
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_PromptRequest::ext) &&
                !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
                lastPrompt = event.GetExtension(Event_PromptRequest::ext);
            }
        }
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

    Response::ResponseCode declareAndConfirm(Server_Player *player, const Server_Card *card)
    {
        Command_DeclareAttacker declare;
        declare.set_card_id(card->getId());
        declare.set_defender_player_id(players[1]->getPlayerId());
        declare.set_defender_card_id(-1);
        GameEventStorage ges;
        const Response::ResponseCode response = player->cmdDeclareAttacker(declare, rc, ges);
        ges.sendToGame(game);
        if (response != Response::RespOk) {
            return response;
        }
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        confirm.set_unconfirm(false);
        GameEventStorage ges2;
        const Response::ResponseCode result = player->cmdConfirmCombat(confirm, rc, ges2);
        ges2.sendToGame(game);
        return result;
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

TEST_F(AbilityTriggeredCopyTest, OpponentCreatureEnteringLetsTheWatcherCopyItsTrigger)
{
    startGame();
    place(players[0], "Test Mimic", ZoneNames::TABLE);
    Server_Card *spawn = place(players[1], "Test Spawn", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], {spawn}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    ASSERT_EQ(offers(players[1]).size(), 1) << "the entering creature's own trigger";
    ASSERT_EQ(offers(players[0]).size(), 1) << "the watcher's AbilityTriggered offer";
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    // Optional$ True: the controller says yes.
    if (lastPrompt.has_prompt()) {
        Command_PromptResponse reply;
        reply.set_prompt_id(lastPrompt.prompt().prompt_id());
        reply.add_option(0);
        GameEventStorage done;
        ASSERT_EQ(players[0]->cmdPromptResponse(reply, rc, done), Response::RespOk);
        done.sendToGame(game);
    }
    ASSERT_EQ(offers(players[0]).size(), 1) << "the copy of the trigger waits on the watcher's stack";
    EXPECT_EQ(offers(players[1]).size(), 1) << "the original is untouched";
    const int before = life(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    EXPECT_EQ(life(players[0]), before + 1) << "the copy gains life for the copier";

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(life(players[0]), before);
}

TEST_F(AbilityTriggeredCopyTest, ValidSourceIsJudgedAgainstTheEnteringCreature)
{
    startGame();
    place(players[0], "Test Mimic", ZoneNames::TABLE);
    Server_Card *spawn = place(players[0], "Test Spawn", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {spawn}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 1) << "only the creature's own trigger: it is not an opponent's";
}

TEST_F(AbilityTriggeredCopyTest, AnotherPermanentsTriggerOnTheSameEntryDoesNotRaiseTheEvent)
{
    startGame();
    place(players[0], "Test Mimic", ZoneNames::TABLE);
    place(players[1], "Test Watcher", ZoneNames::TABLE);
    Server_Card *spawn = place(players[1], "Test Spawn", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[1], {spawn}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    EXPECT_EQ(offers(players[1]).size(), 2) << "the spawn's own trigger and the watcher's";
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getOfferCount(), 1)
        << "only the entering creature's own trigger raises the event";
}

TEST_F(AbilityTriggeredCopyTest, AttackingCreatureRaisesItAndAConditionedCopyIsOnlyOfferedOnceItHolds)
{
    startGame();
    game->setActivePhase(5);
    Server_Card *quest = place(players[0], "Test Quest", ZoneNames::TABLE);
    Server_Card *scout = place(players[0], "Test Scout", ZoneNames::TABLE);
    ASSERT_EQ(declareAndConfirm(players[0], scout), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 2) << "the scout's own trigger and the quest's";
    Server_Card *own = nullptr;
    Server_Card *watch = nullptr;
    for (Server_Card *offer : offers(players[0])) {
        (offer->getName() == "Test Quest" ? watch : own) = offer;
    }
    ASSERT_NE(watch, nullptr);
    ASSERT_NE(own, nullptr);
    // The copy is gated by a counter the same chain puts on: asking up front would ask while the gate is closed, so
    // the resolution is refused whole and nothing is asked or changed.
    const int questId = quest->counterIdForType(QStringLiteral("QUEST"));
    resolveCmd(players[0], watch);
    EXPECT_FALSE(lastPrompt.has_prompt()) << "no may-copy question while the gate is closed";
    EXPECT_EQ(quest->getCounter(questId), 0) << "a refused resolution changes nothing";
    EXPECT_EQ(offers(players[0]).size(), 2) << "both triggers wait: the player handles it by hand";
}

} // namespace
