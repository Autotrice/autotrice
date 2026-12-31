/** @file change_targets_test.cpp
 *  @brief CHANGE-TARGETS: ChangeTargets on the server. A spell's one target changes by a pick, undo restores it, "you
 * may" can keep it, and the unsupported variants stay manual. Made-up cards.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QList>
#include <QString>
#include <algorithm>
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
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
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
#include <libcockatrice/rules/change_targets.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every movecard test links it); SetUp points it at LowestRng.

namespace
{

using movecard_test::LowestRng;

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
using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"deflect", "Name:Test Deflect\nManaCost:U U\nTypes:Instant\n"
                "A:SP$ ChangeTargets | TargetType$ Spell.singleTarget | ValidTgts$ Card | TgtPrompt$ x\n"},
    {"redirect", "Name:Test Redirect\nManaCost:U U\nTypes:Instant\n"
                 "A:SP$ ChangeTargets | TargetType$ Spell | Optional$ True | ValidTgts$ Card\n"},
    {"magnet",
     "Name:Test Magnet\nManaCost:U U\nTypes:Instant\n"
     "A:SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | DefinedMagnet$ Self | ChangeSingleTarget$ True\n"},
    {"magnetizer", "Name:Test Magnetizer\nManaCost:1 U\nTypes:Creature Human Wizard\nPT:1/1\n"
                   "A:AB$ ChangeTargets | Cost$ T | TargetType$ Spell,Activated,Triggered | ValidTgts$ Card | "
                   "DefinedMagnet$ Self\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"pest", "Name:Test Pest\nManaCost:X X G\nTypes:Sorcery\n"
             "A:SP$ Destroy | TargetMin$ 0 | TargetMax$ X | ValidTgts$ Artifact,Enchantment | TgtPrompt$ x\n"
             "SVar:X:Count$xPaid\n"},
    {"relic", "Name:Test Relic\nManaCost:2\nTypes:Artifact\n"},
    {"swat", "Name:Test Swat\nManaCost:1 R\nTypes:Instant\n"
             "A:SP$ ChangeTargets | TargetType$ Spell,Activated,Triggered | Optional$ True | ValidTgts$ Card,Emblem\n"},
    {"reroute", "Name:Test Reroute\nManaCost:U\nTypes:Instant\n"
                "A:SP$ ChangeTargets | TargetType$ Activated | ValidTgts$ Card\n"},
    {"triggeronly", "Name:Test Trigger Only\nManaCost:U\nTypes:Instant\n"
                    "A:SP$ ChangeTargets | TargetType$ Triggered | ValidTgts$ Card\n"},
    {"pinger", "Name:Test Pinger\nManaCost:1 R\nTypes:Creature Human\nPT:1/1\n"
               "A:AB$ DealDamage | Cost$ T | ValidTgts$ Any | NumDmg$ 1\n"},
    {"flametongue",
     "Name:Test Flametongue\nManaCost:3 R\nTypes:Creature Kavu\nPT:4/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDmg\n"
     "SVar:TrigDmg:DB$ DealDamage | ValidTgts$ Any | NumDmg$ 2\n"},
    {"rebound",
     "Name:Test Rebound\nManaCost:U U\nTypes:Instant\n"
     "A:SP$ ChangeTargets | TargetType$ Spell.numTargets EQ1 | TargetValidTargeting$ Player | ValidTgts$ Card | "
     "TargetRestriction$ Player\n"},
    {"bounce", "Name:Test Bounce\nManaCost:U\nTypes:Instant\n"
               "A:SP$ TargetOnly | ValidTgts$ Card | TgtZone$ Stack | SubAbility$ DBChange\n"
               "SVar:DBChange:DB$ ChangeTargets | Defined$ Targeted | TargetType$ Spell\n"},
    {"chef", "Name:Test Chef\nManaCost:U\nTypes:Instant\n"
             "A:SP$ TargetOnly | ValidTgts$ Card | TgtZone$ Stack | RememberTargets$ True | SubAbility$ DBChange\n"
             "SVar:DBChange:DB$ ChangeTargets | Defined$ Remembered | TargetType$ Spell\n"},
    {"meddle", "Name:Test Meddle\nManaCost:U\nTypes:Instant\n"
               "A:SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | TargetRestriction$ Creature.Other\n"},
    {"wildmagic", "Name:Test Wild Magic\nManaCost:U U\nTypes:Instant\n"
                  "A:SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | RandomTarget$ True\n"},
    {"narrow", "Name:Test Narrow\nManaCost:U U\nTypes:Instant\n"
               "A:SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | ChangeSingleTarget$ True\n"},
    {"boltbender", "Name:Test Boltbender\nManaCost:U U\nTypes:Instant\n"
                   "A:SP$ ChangeTargets | Defined$ ValidStack SpellAbility | TargetType$ Spell | Optional$ True\n"},
    {"mirror", "Name:Test Mirror\nManaCost:2\nTypes:Artifact\n"
               "A:AB$ ChangeTargets | Cost$ T | TargetType$ Spell.singleTarget+IsTargeting You | ValidTgts$ Card | "
               "TargetRestriction$ Player | ChangeSingleTarget$ True\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Bolt",       "Test Deflect", "Test Redirect",    "Test Magnet", "Test Magnetizer", "Test Bear",
          "Test Rebound",    "Test Pest",    "Test Relic",       "Test Relic",  "Test Relic",      "Test Swat",
          "Test Swat",       "Test Pinger",  "Test Flametongue", "Test Bounce", "Test Chef",       "Test Meddle",
          "Test Wild Magic", "Test Narrow",  "Test Mirror",      "Test Mirror", "Test Bolt",       "Test Boltbender",
          "Test Reroute",    "Test Trigger Only", "Test Reroute", "Test Trigger Only"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class ChangeTargetsTest : public ::testing::Test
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

    /// An arrow drawn by @p drawer from @p spell on @p holder's stack to a card: a pointer when @p drawer is not the
    /// holder.
    Response::ResponseCode
    pointFrom(Server_Player *drawer, Server_Player *holder, Server_Card *spell, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(holder->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(spell->getId());
        cmd->set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd->set_target_zone(target->getZone()->getName().toStdString());
        cmd->set_target_card_id(target->getId());
        return send(drawer, command);
    }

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

TEST(ChangeTargetsSpecTest, ParsesTheSupportedShapesAndRefusesTheRest)
{
    using rules::ChangeTargetsSpec;
    ChangeTargetsSpec spec;
    ASSERT_TRUE(ChangeTargetsSpec::parse(
        rules::ScriptAbility::parse(
            "SP$ ChangeTargets | TargetType$ SpellAbility.singleTarget | ValidTgts$ Card,Emblem | "
            "TgtPrompt$ x | SpellDescription$ y"),
        spec));
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.singleTarget);
    EXPECT_TRUE(spec.allowsKind("Activated", false));
    ASSERT_TRUE(ChangeTargetsSpec::parse(
        rules::ScriptAbility::parse("DB$ ChangeTargets | Defined$ TriggeredSpellAbility | Optional$ True"), spec));
    EXPECT_TRUE(spec.isSupported());
    EXPECT_TRUE(spec.optional);
    ASSERT_TRUE(ChangeTargetsSpec::parse(
        rules::ScriptAbility::parse("DB$ ChangeTargets | Defined$ Targeted | Optional$ True"), spec));
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.defined, QStringLiteral("Targeted"));
    ASSERT_TRUE(ChangeTargetsSpec::parse(rules::ScriptAbility::parse("DB$ ChangeTargets | Defined$ Remembered"), spec));
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.defined, QStringLiteral("Remembered"));
    ASSERT_TRUE(ChangeTargetsSpec::parse(
        rules::ScriptAbility::parse("SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | DefinedMagnet$ Self"),
        spec));
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.definedMagnet, QStringLiteral("Self"));
    ASSERT_TRUE(ChangeTargetsSpec::parse(
        rules::ScriptAbility::parse(
            "SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | DefinedMagnet$ Enchanted"),
        spec));
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.definedMagnet, QStringLiteral("Enchanted"));
    for (const char *text :
         {"DB$ ChangeTargets | Defined$ SourceFirstSpell | Optional$ True",
          "SP$ ChangeTargets | TargetType$ Spell.numTargets EQ2 | ValidTgts$ Card",
          "SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | TargetValidTargeting$ Creature.cmcLEX",
          "SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | TargetRestriction$ Creature.cmcLEX",
          "SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | UnlessCost$ 2"}) {
        ASSERT_TRUE(ChangeTargetsSpec::parse(rules::ScriptAbility::parse(text), spec));
        EXPECT_FALSE(spec.isSupported()) << text;
    }
    ASSERT_TRUE(ChangeTargetsSpec::parse(
        rules::ScriptAbility::parse("SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | TargetRestriction$ "
                                    "Creature.Other"),
        spec));
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.hasRestriction());
    EXPECT_TRUE(spec.restrictsCards);
    EXPECT_TRUE(spec.restrictPlayers.isEmpty());
    ASSERT_TRUE(ChangeTargetsSpec::parse(
        rules::ScriptAbility::parse(
            "SP$ ChangeTargets | TargetType$ Spell.numTargets EQ1 | TargetValidTargeting$ Player | "
            "ValidTgts$ Card | TargetRestriction$ Player"),
        spec));
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.singleTarget);
    EXPECT_TRUE(spec.hasTargeting());
    EXPECT_TRUE(ChangeTargetsSpec::playerAdmitted(spec.targetingPlayers, false));
    EXPECT_EQ(spec.restrictPlayers.size(), 1);
    ASSERT_TRUE(ChangeTargetsSpec::parse(
        rules::ScriptAbility::parse(
            "SP$ ChangeTargets | TargetType$ Spell | TargetValidTargeting$ Creature,You | ValidTgts$ Card"),
        spec));
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(ChangeTargetsSpec::playerAdmitted(spec.targetingPlayers, true));
    EXPECT_FALSE(ChangeTargetsSpec::playerAdmitted(spec.targetingPlayers, false));
    ASSERT_TRUE(ChangeTargetsSpec::parse(
        rules::ScriptAbility::parse("DB$ ChangeTargets | Defined$ TriggeredSpellAbility | RandomTarget$ True | "
                                    "RandomTargetRestriction$ Creature.YouCtrl"),
        spec));
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.randomTarget);
    EXPECT_TRUE(spec.hasRandomRestriction());
    ASSERT_TRUE(ChangeTargetsSpec::parse(
        rules::ScriptAbility::parse(
            "SP$ ChangeTargets | TargetType$ Spell | ValidTgts$ Card | ChangeSingleTarget$ True"),
        spec));
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_TRUE(spec.changeSingleTarget);
    EXPECT_FALSE(ChangeTargetsSpec::parse(rules::ScriptAbility::parse("SP$ Draw | NumCards$ 1"), spec));
}

TEST_F(ChangeTargetsTest, DeflectPicksANewTargetAndUndoRestoresIt)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *deflect = place(players[0], "Test Deflect", ZoneNames::HAND);
    ASSERT_TRUE(bear && bolt && deflect);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {deflect}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], deflect, players[0], bolt), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], deflect), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const PromptSpec &spec = game->getPendingResolve()->spec;
    EXPECT_EQ(spec.kind, PromptSpec::PickMode) << "players and a creature are offered";
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), players[1]) << "nothing changes until answered";
    int bearIndex = -1;
    for (int i = 0; i < spec.options.size(); ++i) {
        EXPECT_NE(spec.options[i].playerId == players[1]->getPlayerId() && spec.options[i].cardId < 0, true)
            << "the current target is not offered";
        if (spec.options[i].cardId == bear->getId()) {
            bearIndex = i;
        }
    }
    ASSERT_GE(bearIndex, 0);
    Command_PromptResponse answer;
    answer.set_prompt_id(game->getPendingResolve()->promptId);
    answer.add_option(unsigned(bearIndex));
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, done), Response::RespOk);
    const QList<Server_Arrow *> arrows = arrowsFrom(players[0], bolt);
    ASSERT_EQ(arrows.size(), 1);
    EXPECT_EQ(arrows.first()->getTargetItem(), bear);
    EXPECT_FALSE(zone(players[0], ZoneNames::STACK)->getCards().contains(deflect));

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    const QList<Server_Arrow *> back = arrowsFrom(players[0], bolt);
    ASSERT_EQ(back.size(), 1);
    EXPECT_EQ(back.first()->getTargetItem(), players[1]);
}

// CR 115.7: a player changing a spell's target may leave it unchanged.
TEST_F(ChangeTargetsTest, DeflectMayLeaveTheTargetUnchanged)
{
    startGame();
    place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *deflect = place(players[0], "Test Deflect", ZoneNames::HAND);
    ASSERT_TRUE(bolt && deflect);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {deflect}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], deflect, players[0], bolt), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], deflect), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.min, 0) << "leaving the target unchanged is allowed";
    Command_PromptResponse answer;
    answer.set_prompt_id(game->getPendingResolve()->promptId);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, done), Response::RespOk) << "an empty answer is accepted";
    const QList<Server_Arrow *> arrows = arrowsFrom(players[0], bolt);
    ASSERT_EQ(arrows.size(), 1);
    EXPECT_EQ(arrows.first()->getTargetItem(), players[1]) << "the target is unchanged";
}

TEST_F(ChangeTargetsTest, RandomTargetPicksWithoutAsking)
{
    startGame();
    ASSERT_TRUE(place(players[2], "Test Bear", ZoneNames::TABLE));
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *wild = place(players[0], "Test Wild Magic", ZoneNames::HAND);
    ASSERT_TRUE(bolt && wild);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {wild}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], wild, players[0], bolt), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], wild), Response::RespOk);
    // RandomTarget$ True: the server picks, so no prompt is raised (the test RNG takes the lowest candidate).
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "a random pick asks nothing";
    const QList<Server_Arrow *> arrows = arrowsFrom(players[0], bolt);
    ASSERT_EQ(arrows.size(), 1);
    EXPECT_NE(arrows.first()->getTargetItem(), players[1]) << "the target changed";
}

TEST_F(ChangeTargetsTest, ChangeSingleTargetChangesOneOfSeveral)
{
    startGame();
    Server_Card *first = place(players[1], "Test Relic", ZoneNames::TABLE);
    Server_Card *second = place(players[2], "Test Relic", ZoneNames::TABLE);
    Server_Card *third = place(players[2], "Test Relic", ZoneNames::TABLE);
    Server_Card *pest = place(players[0], "Test Pest", ZoneNames::HAND);
    Server_Card *narrow = place(players[0], "Test Narrow", ZoneNames::HAND);
    ASSERT_TRUE(first && second && third && pest && narrow);
    ASSERT_EQ(moveCmd(players[0], {pest}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    pest->setXPaid(2);
    ASSERT_EQ(arrowTo(players[0], pest, players[1], first), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], pest, players[2], second), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {narrow}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], narrow, players[0], pest), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], narrow), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the one target it changes is picked";
    unsigned thirdIndex = 0;
    const auto &options = game->getPendingResolve()->spec.options;
    for (int i = 0; i < options.size(); ++i) {
        if (options[i].cardId == third->getId()) {
            thirdIndex = unsigned(i);
        }
    }
    Command_PromptResponse pick;
    pick.set_prompt_id(game->getPendingResolve()->promptId);
    pick.add_option(thirdIndex);
    GameEventStorage picked;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, picked), Response::RespOk);

    // Only the first arrow changed; the other target is untouched.
    QList<Server_ArrowTarget *> targets;
    for (Server_Arrow *arrow : arrowsFrom(players[0], pest)) {
        targets.append(arrow->getTargetItem());
    }
    EXPECT_EQ(targets.size(), 2);
    EXPECT_FALSE(targets.contains(first)) << "the first arrow was changed";
    EXPECT_TRUE(targets.contains(second)) << "the second arrow was left";
    EXPECT_TRUE(targets.contains(third)) << "the new target";
}

// #729: Deflecting Swat on Pest Infestation ("up to X target artifacts and/or enchantments", no controller restriction)
// must offer every player's artifacts, not only the caster's.
TEST_F(ChangeTargetsTest, SwatOnAnUpToXSpellOffersEveryPlayersArtifacts)
{
    startGame();
    Server_Card *mine = place(players[0], "Test Relic", ZoneNames::TABLE);
    Server_Card *theirs = place(players[2], "Test Relic", ZoneNames::TABLE);
    Server_Card *pest = place(players[0], "Test Pest", ZoneNames::HAND);
    Server_Card *swat = place(players[2], "Test Swat", ZoneNames::HAND);
    ASSERT_TRUE(mine && theirs && pest && swat);
    ASSERT_EQ(moveCmd(players[0], {pest}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    pest->setXPaid(1);
    ASSERT_EQ(arrowTo(players[0], pest, players[0], mine), Response::RespOk);
    ASSERT_EQ(moveCmd(players[2], {swat}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[2], swat, players[0], pest), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[2], swat), Response::RespOk);
    const auto offers = [&](const Server_Card *card) {
        for (const auto &option : game->getPendingResolve()->spec.options) {
            if (option.cardId == card->getId()) {
                return true;
            }
        }
        return false;
    };
    // "You may" is asked first (yes is the first option); then the pick of a new target.
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the swat asks";
    if (!offers(theirs) && !offers(mine)) {
        Command_PromptResponse yes;
        yes.set_prompt_id(game->getPendingResolve()->promptId);
        yes.add_option(0u);
        GameEventStorage ges;
        ASSERT_EQ(players[2]->cmdPromptResponse(yes, rc, ges), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr) << "a pick of new targets follows";
    }
    const bool offersTheirs = offers(theirs);
    ASSERT_TRUE(offersTheirs) << "the other player's artifact is a legal target for the caster's Pest";

    // Move it there, then the Pest resolves with X=1 (DanFLewis/webatrice#270: TargetMax$ X) and destroys it.
    unsigned theirsIndex = 0;
    const auto &options = game->getPendingResolve()->spec.options;
    for (int i = 0; i < options.size(); ++i) {
        if (options[i].cardId == theirs->getId()) {
            theirsIndex = unsigned(i);
        }
    }
    Command_PromptResponse pick;
    pick.set_prompt_id(game->getPendingResolve()->promptId);
    pick.add_option(theirsIndex);
    GameEventStorage picked;
    ASSERT_EQ(players[2]->cmdPromptResponse(pick, rc, picked), Response::RespOk);
    ASSERT_EQ(arrowsFrom(players[0], pest).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], pest).first()->getTargetItem(), theirs);

    ASSERT_EQ(resolveCmd(players[0], pest), Response::RespOk);
    EXPECT_FALSE(zone(players[2], ZoneNames::TABLE)->getCards().contains(theirs)) << "the moved target is destroyed";
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(mine)) << "the old target is spared";
}

TEST_F(ChangeTargetsTest, RedirectIsAskedAsYouMayAndNoKeepsTheTarget)
{
    startGame();
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *redirect = place(players[0], "Test Redirect", ZoneNames::HAND);
    ASSERT_TRUE(bolt && redirect);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {redirect}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], redirect, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], redirect), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::Confirm) << "\"you may\"";
    Command_PromptResponse no;
    no.set_prompt_id(game->getPendingResolve()->promptId);
    no.add_option(1);
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(no, rc, done), Response::RespOk);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), players[1]);
    EXPECT_FALSE(zone(players[0], ZoneNames::STACK)->getCards().contains(redirect)) << "the spell still resolved";
}

TEST_F(ChangeTargetsTest, RedirectYesPicksAPlayer)
{
    startGame();
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *redirect = place(players[0], "Test Redirect", ZoneNames::HAND);
    ASSERT_TRUE(bolt && redirect);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {redirect}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], redirect, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], redirect), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_PromptResponse yes;
    yes.set_prompt_id(game->getPendingResolve()->promptId);
    yes.add_option(0);
    GameEventStorage first;
    ASSERT_EQ(players[0]->cmdPromptResponse(yes, rc, first), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickPlayer);
    const PromptSpec &spec = game->getPendingResolve()->spec;
    int index = -1;
    for (int i = 0; i < spec.options.size(); ++i) {
        if (spec.options[i].playerId == players[2]->getPlayerId()) {
            index = i;
        }
    }
    ASSERT_GE(index, 0);
    Command_PromptResponse pick;
    pick.set_prompt_id(game->getPendingResolve()->promptId);
    pick.add_option(unsigned(index));
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, done), Response::RespOk);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), players[2]);
}

TEST_F(ChangeTargetsTest, MagnetVariantStaysManual)
{
    startGame();
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *magnet = place(players[0], "Test Magnet", ZoneNames::HAND);
    ASSERT_TRUE(bolt && magnet);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {magnet}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], magnet, players[0], bolt), Response::RespOk);
    resolveCmd(players[0], magnet);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), players[1]);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(magnet)) << "refused, so it stays on the stack";
}

TEST_F(ChangeTargetsTest, MagnetOnAPermanentRetargetsASpellToItAndUndoRestores)
{
    startGame();
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *magnetizer = place(players[0], "Test Magnetizer", ZoneNames::TABLE);
    ASSERT_TRUE(bolt && magnetizer);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(activateCmd(players[0], magnetizer), Response::RespOk);
    Server_Card *abilityToken = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->isOfferedAbility()) {
            abilityToken = c;
            break;
        }
    }
    ASSERT_NE(abilityToken, nullptr);
    ASSERT_EQ(arrowTo(players[0], abilityToken, players[0], bolt), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], abilityToken), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "DefinedMagnet$ decides, so there is no prompt";
    ASSERT_EQ(arrowsFrom(players[0], bolt).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), magnetizer);

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), players[1]);
}

TEST_F(ChangeTargetsTest, ReboundRedirectsAPlayerTargetToAPlayerAndUndoRestoresIt)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *rebound = place(players[0], "Test Rebound", ZoneNames::HAND);
    ASSERT_TRUE(bear && bolt && rebound);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {rebound}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], rebound, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], rebound), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const PromptSpec &spec = game->getPendingResolve()->spec;
    EXPECT_EQ(spec.kind, PromptSpec::PickPlayer) << "TargetRestriction$ Player offers no creature";
    int index = -1;
    for (int i = 0; i < spec.options.size(); ++i) {
        EXPECT_LT(spec.options[i].cardId, 0);
        if (spec.options[i].playerId == players[2]->getPlayerId()) {
            index = i;
        }
    }
    ASSERT_GE(index, 0);
    Command_PromptResponse pick;
    pick.set_prompt_id(game->getPendingResolve()->promptId);
    pick.add_option(unsigned(index));
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, done), Response::RespOk);
    ASSERT_EQ(arrowsFrom(players[0], bolt).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), players[2]);

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    ASSERT_EQ(arrowsFrom(players[0], bolt).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), players[1]);
}

TEST_F(ChangeTargetsTest, ReboundLeavesASpellThatTargetsACreatureAlone)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *rebound = place(players[0], "Test Rebound", ZoneNames::HAND);
    ASSERT_TRUE(bear && bolt && rebound);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[2], bear), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {rebound}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], rebound, players[0], bolt), Response::RespOk);
    EXPECT_NE(resolveCmd(players[0], rebound), Response::RespOk)
        << "TargetValidTargeting$ Player: a creature target isn't a legal spell";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_EQ(arrowsFrom(players[0], bolt).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), bear);
}

TEST_F(ChangeTargetsTest, SwatRedirectsActivatedAndTriggeredAbilitiesAndUndoRestores)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *pinger = place(players[0], "Test Pinger", ZoneNames::TABLE);
    Server_Card *swat1 = place(players[0], "Test Swat", ZoneNames::HAND);
    Server_Card *swat2 = place(players[0], "Test Swat", ZoneNames::HAND);
    Server_Card *kavu = place(players[0], "Test Flametongue", ZoneNames::HAND);
    ASSERT_TRUE(bear && pinger && swat1 && swat2 && kavu);

    // 1. Activated ability on the stack: target player 1 -> retarget to bear -> undo restores player 1.
    ASSERT_EQ(activateCmd(players[0], pinger), Response::RespOk);
    Server_Card *abilityToken = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->isOfferedAbility()) {
            abilityToken = c;
            break;
        }
    }
    ASSERT_NE(abilityToken, nullptr);
    ASSERT_EQ(arrowTo(players[0], abilityToken, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {swat1}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], swat1, players[0], abilityToken), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], swat1), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::Confirm);
    {
        Command_PromptResponse yes;
        yes.set_prompt_id(game->getPendingResolve()->promptId);
        yes.add_option(0);
        GameEventStorage step1;
        ASSERT_EQ(players[0]->cmdPromptResponse(yes, rc, step1), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr);
        const PromptSpec &spec = game->getPendingResolve()->spec;
        int bearIndex = -1;
        for (int i = 0; i < spec.options.size(); ++i) {
            if (spec.options[i].cardId == bear->getId()) {
                bearIndex = i;
            }
        }
        ASSERT_GE(bearIndex, 0);
        Command_PromptResponse pick;
        pick.set_prompt_id(game->getPendingResolve()->promptId);
        pick.add_option(unsigned(bearIndex));
        GameEventStorage done;
        ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, done), Response::RespOk);
    }
    ASSERT_EQ(arrowsFrom(players[0], abilityToken).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], abilityToken).first()->getTargetItem(), bear);
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(arrowsFrom(players[0], abilityToken).first()->getTargetItem(), players[1]);

    // 2. Triggered ability on the stack: target player 1 -> retarget to bear.
    ASSERT_EQ(moveCmd(players[0], {kavu}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    Server_Card *triggerToken = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->isOfferedTrigger() && !c->isOfferedAbility()) {
            triggerToken = c;
            break;
        }
    }
    ASSERT_NE(triggerToken, nullptr);
    ASSERT_EQ(arrowTo(players[0], triggerToken, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {swat2}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], swat2, players[0], triggerToken), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], swat2), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    {
        Command_PromptResponse yes;
        yes.set_prompt_id(game->getPendingResolve()->promptId);
        yes.add_option(0);
        GameEventStorage step1;
        ASSERT_EQ(players[0]->cmdPromptResponse(yes, rc, step1), Response::RespOk);
        ASSERT_NE(game->getPendingResolve(), nullptr);
        const PromptSpec &spec = game->getPendingResolve()->spec;
        int bearIndex = -1;
        for (int i = 0; i < spec.options.size(); ++i) {
            if (spec.options[i].cardId == bear->getId()) {
                bearIndex = i;
            }
        }
        ASSERT_GE(bearIndex, 0);
        Command_PromptResponse pick;
        pick.set_prompt_id(game->getPendingResolve()->promptId);
        pick.add_option(unsigned(bearIndex));
        GameEventStorage done;
        ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, done), Response::RespOk);
    }
    ASSERT_EQ(arrowsFrom(players[0], triggerToken).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], triggerToken).first()->getTargetItem(), bear);
}

TEST_F(ChangeTargetsTest, ActivatedOnlyChangeTargetsAcceptsAnActivatedAbility)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *pinger = place(players[0], "Test Pinger", ZoneNames::TABLE);
    Server_Card *reroute = place(players[0], "Test Reroute", ZoneNames::HAND);
    ASSERT_TRUE(bear && pinger && reroute);

    ASSERT_EQ(activateCmd(players[0], pinger), Response::RespOk);
    Server_Card *abilityToken = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->isOfferedAbility()) {
            abilityToken = c;
            break;
        }
    }
    ASSERT_NE(abilityToken, nullptr);
    ASSERT_EQ(arrowTo(players[0], abilityToken, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {reroute}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], reroute, players[0], abilityToken), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], reroute), Response::RespOk)
        << "an activated ability is a legal target for TargetType$ Activated";
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const PromptSpec &spec = game->getPendingResolve()->spec;
    ASSERT_EQ(spec.kind, PromptSpec::PickMode);
    int bearIndex = -1;
    for (int i = 0; i < spec.options.size(); ++i) {
        if (spec.options[i].cardId == bear->getId()) {
            bearIndex = i;
        }
    }
    ASSERT_GE(bearIndex, 0);
    Command_PromptResponse pick;
    pick.set_prompt_id(game->getPendingResolve()->promptId);
    pick.add_option(unsigned(bearIndex));
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, done), Response::RespOk);
    ASSERT_EQ(arrowsFrom(players[0], abilityToken).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], abilityToken).first()->getTargetItem(), bear);
}

TEST_F(ChangeTargetsTest, TriggeredOnlyChangeTargetsRefusesAnActivatedAbility)
{
    startGame();
    Server_Card *pinger = place(players[0], "Test Pinger", ZoneNames::TABLE);
    Server_Card *triggerOnly = place(players[0], "Test Trigger Only", ZoneNames::HAND);
    ASSERT_TRUE(pinger && triggerOnly);

    ASSERT_EQ(activateCmd(players[0], pinger), Response::RespOk);
    Server_Card *abilityToken = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->isOfferedAbility()) {
            abilityToken = c;
            break;
        }
    }
    ASSERT_NE(abilityToken, nullptr);
    ASSERT_EQ(arrowTo(players[0], abilityToken, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {triggerOnly}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], triggerOnly, players[0], abilityToken), Response::RespOk);
    EXPECT_NE(resolveCmd(players[0], triggerOnly), Response::RespOk)
        << "an activated ability is not a legal target for TargetType$ Triggered";
}

TEST_F(ChangeTargetsTest, SeveralArrowsAreEachChangedAndUndoRestoresEveryArrow)
{
    startGame();
    Server_Card *first = place(players[0], "Test Relic", ZoneNames::TABLE);
    Server_Card *second = place(players[1], "Test Relic", ZoneNames::TABLE);
    Server_Card *third = place(players[1], "Test Relic", ZoneNames::TABLE);
    Server_Card *fourth = place(players[2], "Test Relic", ZoneNames::TABLE);
    Server_Card *pest = place(players[0], "Test Pest", ZoneNames::HAND);
    Server_Card *redirect = place(players[0], "Test Redirect", ZoneNames::HAND);
    ASSERT_TRUE(first && second && third && fourth && pest && redirect);

    ASSERT_EQ(moveCmd(players[0], {pest}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    pest->setXPaid(2);
    ASSERT_EQ(arrowTo(players[0], pest, players[0], first), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], pest, players[1], second), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {redirect}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], redirect, players[0], pest), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], redirect), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::Confirm);
    {
        Command_PromptResponse yes;
        yes.set_prompt_id(game->getPendingResolve()->promptId);
        yes.add_option(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdPromptResponse(yes, rc, ges), Response::RespOk);
    }
    // One pick per arrow, in arrow order.
    for (Server_Card *want : {third, fourth}) {
        ASSERT_NE(game->getPendingResolve(), nullptr);
        const PromptSpec &spec = game->getPendingResolve()->spec;
        ASSERT_EQ(spec.kind, PromptSpec::PickCards) << want->getName().toStdString();
        int index = -1;
        for (int i = 0; i < spec.options.size(); ++i) {
            if (spec.options[i].cardId == want->getId()) {
                index = i;
            }
        }
        ASSERT_GE(index, 0) << want->getName().toStdString();
        Command_PromptResponse pick;
        pick.set_prompt_id(game->getPendingResolve()->promptId);
        pick.add_option(unsigned(index));
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, ges), Response::RespOk);
    }
    QList<Server_Arrow *> changed = arrowsFrom(players[0], pest);
    ASSERT_EQ(changed.size(), 2);
    std::sort(changed.begin(), changed.end(),
              [](const Server_Arrow *a, const Server_Arrow *b) { return a->getId() < b->getId(); });
    EXPECT_EQ(changed[0]->getTargetItem(), third);
    EXPECT_EQ(changed[1]->getTargetItem(), fourth);

    // One undo step per changed arrow, so the single undo restores both (in reverse order, so only the set is fixed).
    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    QList<Server_ArrowTarget *> restored;
    for (Server_Arrow *arrow : arrowsFrom(players[0], pest)) {
        restored.append(arrow->getTargetItem());
    }
    ASSERT_EQ(restored.size(), 2);
    EXPECT_TRUE(restored.contains(first));
    EXPECT_TRUE(restored.contains(second));
}

// t8-120: TargetType$ Spell.singleTarget+IsTargeting You redirects only a spell that targets the source's controller.
TEST_F(ChangeTargetsTest, MirrorRedirectsOnlyASpellThatTargetsYou)
{
    startGame();
    Server_Card *mirror = place(players[0], "Test Mirror", ZoneNames::TABLE);
    Server_Card *secondMirror = place(players[0], "Test Mirror", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_TRUE(mirror && secondMirror && bolt);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[0], nullptr), Response::RespOk); // the bolt targets you

    const auto activateMirror = [&](Server_Card *artifact) {
        EXPECT_EQ(activateCmd(players[0], artifact), Response::RespOk);
        Server_Card *abilityToken = nullptr;
        for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (c->isOfferedAbility()) {
                abilityToken = c;
                break;
            }
        }
        EXPECT_NE(abilityToken, nullptr);
        if (abilityToken) {
            EXPECT_EQ(arrowTo(players[0], abilityToken, players[0], bolt), Response::RespOk);
        }
        return abilityToken;
    };

    Server_Card *abilityToken = activateMirror(mirror);
    ASSERT_NE(abilityToken, nullptr);
    ASSERT_EQ(resolveCmd(players[0], abilityToken), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the bolt targets you, so its target is offered";
    const PromptSpec &spec = game->getPendingResolve()->spec;
    EXPECT_EQ(spec.kind, PromptSpec::PickPlayer) << "TargetRestriction$ Player offers no creature";
    int index = -1;
    for (int i = 0; i < spec.options.size(); ++i) {
        EXPECT_LT(spec.options[i].cardId, 0);
        if (spec.options[i].playerId == players[2]->getPlayerId()) {
            index = i;
        }
    }
    ASSERT_GE(index, 0);
    Command_PromptResponse pick;
    pick.set_prompt_id(game->getPendingResolve()->promptId);
    pick.add_option(unsigned(index));
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, done), Response::RespOk);
    ASSERT_EQ(arrowsFrom(players[0], bolt).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), players[2]);

    // The bolt now targets someone else: the ability refuses and stays on the stack.
    Server_Card *refused = activateMirror(secondMirror);
    ASSERT_NE(refused, nullptr);
    resolveCmd(players[0], refused);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(refused))
        << "refused, so it stays on the stack";
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), players[2]);
}

TEST_F(ChangeTargetsTest, FaceDownSpellChangesItsArrowWithoutReadingItsFace)
{
    startGame();
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *deflect = place(players[0], "Test Deflect", ZoneNames::HAND);
    ASSERT_TRUE(bolt && deflect);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {deflect}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], deflect, players[0], bolt), Response::RespOk);
    bolt->setFaceDown(true);

    ASSERT_EQ(resolveCmd(players[0], deflect), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const PromptSpec &spec = game->getPendingResolve()->spec;
    EXPECT_EQ(spec.kind, PromptSpec::PickPlayer);
    EXPECT_FALSE(spec.text.contains(QStringLiteral("Test Bolt"))) << "a face-down spell is never named";
    int index = -1;
    for (int i = 0; i < spec.options.size(); ++i) {
        EXPECT_LT(spec.options[i].cardId, 0) << "the arrow points at a player, so only players are public peers";
        if (spec.options[i].playerId == players[2]->getPlayerId()) {
            index = i;
        }
    }
    ASSERT_GE(index, 0);
    Command_PromptResponse pick;
    pick.set_prompt_id(game->getPendingResolve()->promptId);
    pick.add_option(unsigned(index));
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, done), Response::RespOk);
    ASSERT_EQ(arrowsFrom(players[0], bolt).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), players[2]);

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    ASSERT_EQ(arrowsFrom(players[0], bolt).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), players[1]);
}

// A face-down spell's restrictions are hidden, so the pick offers every public card of the current target's kind,
// not only those in the current target's zone.
TEST_F(ChangeTargetsTest, FaceDownSpellOffersEveryPlayersPermanent)
{
    startGame();
    Server_Card *mine = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *others = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *deflect = place(players[0], "Test Deflect", ZoneNames::HAND);
    ASSERT_TRUE(mine && theirs && others && bolt && deflect);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], theirs), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {deflect}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], deflect, players[0], bolt), Response::RespOk);
    bolt->setFaceDown(true);

    ASSERT_EQ(resolveCmd(players[0], deflect), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const PromptSpec &spec = game->getPendingResolve()->spec;
    bool offered = false;
    for (const PromptOption &option : spec.options) {
        offered = offered || (option.cardId == others->getId() && option.playerId == players[2]->getPlayerId());
    }
    EXPECT_TRUE(offered) << "a card on another player's battlefield is a public peer";
}

TEST_F(ChangeTargetsTest, DefinedTargetedChangesTheEarlierLinksSpell)
{
    startGame();
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *bounce = place(players[0], "Test Bounce", ZoneNames::HAND);
    ASSERT_TRUE(bolt && bounce);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {bounce}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bounce, players[0], bolt), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], bounce), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the earlier link's target spell is changed";
    const PromptSpec &spec = game->getPendingResolve()->spec;
    EXPECT_EQ(spec.kind, PromptSpec::PickPlayer);
    int index = -1;
    for (int i = 0; i < spec.options.size(); ++i) {
        if (spec.options[i].playerId == players[2]->getPlayerId()) {
            index = i;
        }
    }
    ASSERT_GE(index, 0);
    Command_PromptResponse pick;
    pick.set_prompt_id(game->getPendingResolve()->promptId);
    pick.add_option(unsigned(index));
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, done), Response::RespOk);
    ASSERT_EQ(arrowsFrom(players[0], bolt).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), players[2]);

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), players[1]);
}

TEST_F(ChangeTargetsTest, DefinedRememberedChangesTheRememberedSpell)
{
    startGame();
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *chef = place(players[0], "Test Chef", ZoneNames::HAND);
    ASSERT_TRUE(bolt && chef);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {chef}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], chef, players[0], bolt), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], chef), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the remembered spell is changed";
    const PromptSpec &spec = game->getPendingResolve()->spec;
    EXPECT_EQ(spec.kind, PromptSpec::PickPlayer);
    int index = -1;
    for (int i = 0; i < spec.options.size(); ++i) {
        if (spec.options[i].playerId == players[2]->getPlayerId()) {
            index = i;
        }
    }
    ASSERT_GE(index, 0);
    Command_PromptResponse pick;
    pick.set_prompt_id(game->getPendingResolve()->promptId);
    pick.add_option(unsigned(index));
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, done), Response::RespOk);
    ASSERT_EQ(arrowsFrom(players[0], bolt).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), players[2]);
}

// Boltbender: `Defined$ ValidStack SpellAbility | Optional$ True` asks one optional pick per arrow of every other
// object on the stack (no separate yes / no), so one spell can be redirected while another keeps its target.
TEST_F(ChangeTargetsTest, ValidStackRedirectsSomeOtherSpellsAndLeavesOthersAlone)
{
    startGame();
    Server_Card *boltA = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *boltB = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *bender = place(players[0], "Test Boltbender", ZoneNames::HAND);
    ASSERT_TRUE(boltA && boltB && bender);
    ASSERT_EQ(moveCmd(players[0], {boltA}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], boltA, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {boltB}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], boltB, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {bender}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], bender), Response::RespOk);
    int picks = 0;
    while (game->getPendingResolve() != nullptr && picks < 4) {
        const PromptSpec &spec = game->getPendingResolve()->spec;
        ASSERT_EQ(spec.kind, PromptSpec::PickPlayer) << "the pick itself is the only question, not a yes / no first";
        EXPECT_EQ(spec.min, 0) << "any number of the other spells may be left alone";
        Command_PromptResponse answer;
        answer.set_prompt_id(game->getPendingResolve()->promptId);
        if (picks == 0) { // the newest spell on the stack is asked first
            int index = -1;
            for (int i = 0; i < spec.options.size(); ++i) {
                if (spec.options[i].playerId == players[2]->getPlayerId()) {
                    index = i;
                }
            }
            ASSERT_GE(index, 0);
            answer.add_option(unsigned(index));
        }
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, ges), Response::RespOk);
        ++picks;
    }
    EXPECT_EQ(picks, 2) << "one pick per other spell";
    ASSERT_EQ(arrowsFrom(players[0], boltA).size(), 1);
    ASSERT_EQ(arrowsFrom(players[0], boltB).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], boltA).first()->getTargetItem(), players[1]) << "kept";
    EXPECT_EQ(arrowsFrom(players[0], boltB).first()->getTargetItem(), players[2]) << "redirected";

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(arrowsFrom(players[0], boltB).first()->getTargetItem(), players[1]);
}

TEST_F(ChangeTargetsTest, TargetRestrictionCardSelectorNarrowsTheNewTarget)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *otherBear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *relic = place(players[0], "Test Relic", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *meddle = place(players[0], "Test Meddle", ZoneNames::HAND);
    ASSERT_TRUE(bear && otherBear && relic && bolt && meddle);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[2], bear), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {meddle}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], meddle, players[0], bolt), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], meddle), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const PromptSpec &spec = game->getPendingResolve()->spec;
    EXPECT_EQ(spec.kind, PromptSpec::PickCards) << "TargetRestriction$ Creature.Other offers no player";
    int index = -1;
    for (int i = 0; i < spec.options.size(); ++i) {
        EXPECT_GE(spec.options[i].cardId, 0);
        const bool isRelic =
            spec.options[i].playerId == players[0]->getPlayerId() && spec.options[i].cardId == relic->getId();
        const bool isOldTarget =
            spec.options[i].playerId == players[2]->getPlayerId() && spec.options[i].cardId == bear->getId();
        EXPECT_FALSE(isRelic) << "a non-creature is not offered";
        EXPECT_FALSE(isOldTarget) << "the old target is not offered";
        if (spec.options[i].playerId == players[1]->getPlayerId() && spec.options[i].cardId == otherBear->getId()) {
            index = i;
        }
    }
    ASSERT_GE(index, 0);
    Command_PromptResponse pick;
    pick.set_prompt_id(game->getPendingResolve()->promptId);
    pick.add_option(unsigned(index));
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(pick, rc, done), Response::RespOk);
    ASSERT_EQ(arrowsFrom(players[0], bolt).size(), 1);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), otherBear);

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_EQ(arrowsFrom(players[0], bolt).first()->getTargetItem(), bear);
}

// #2906, CR 115.1: another player's pointer on the spell is not one of its targets: it is not changed, and what it
// points at is still a legal new target.
TEST_F(ChangeTargetsTest, AnotherPlayersPointerIsNotAChangedTargetOrTaken)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *deflect = place(players[0], "Test Deflect", ZoneNames::HAND);
    ASSERT_TRUE(bear && bolt && deflect);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(pointFrom(players[2], players[0], bolt, bear), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {deflect}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], deflect, players[0], bolt), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], deflect), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const PromptSpec &spec = game->getPendingResolve()->spec;
    int bearIndex = -1;
    for (int i = 0; i < spec.options.size(); ++i) {
        if (spec.options[i].cardId == bear->getId()) {
            bearIndex = i;
        }
    }
    ASSERT_GE(bearIndex, 0) << "the pointer's card is still a legal new target";
    Command_PromptResponse answer;
    answer.set_prompt_id(game->getPendingResolve()->promptId);
    answer.add_option(unsigned(bearIndex));
    GameEventStorage done;
    ASSERT_EQ(players[0]->cmdPromptResponse(answer, rc, done), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "one prompt: only the controller's own arrow is changed";
    const QList<Server_Arrow *> own = arrowsFrom(players[0], bolt);
    ASSERT_EQ(own.size(), 1);
    EXPECT_EQ(own.first()->getTargetItem(), bear);
    const QList<Server_Arrow *> pointer = arrowsFrom(players[2], bolt);
    ASSERT_EQ(pointer.size(), 1) << "the pointer is left as it was";
    EXPECT_EQ(pointer.first()->getTargetItem(), bear);
}
