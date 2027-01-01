/** @file copy_spell_test.cpp
 *  @brief COPY-SPELL: CopySpellAbility on the server. A targeted spell copy with the original's targets, undo,
 * refusals, a cast trigger copying the spell it is about, and an ability copying a triggered ability. Made-up cards.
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
#include "movecard_test_fixture.h"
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
#include <libcockatrice/protocol/pb/color.pb.h>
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
#include <libcockatrice/rules/trigger_spellcast.h>
#include <libcockatrice/rules/turn_history.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using QuietUserInterface = movecard_test::RefusalRecordingUserInterface;

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"twin", "Name:Test Twin\nManaCost:U U\nTypes:Instant\n"
             "A:SP$ CopySpellAbility | ValidTgts$ Instant,Sorcery | TargetType$ Spell | MayChooseTarget$ True\n"},
    {"twinstant",
     "Name:Test Twin Instant\nManaCost:U U\nTypes:Instant\n"
     "A:SP$ CopySpellAbility | ValidTgts$ Instant,Sorcery | TargetType$ Instant | MayChooseTarget$ True\n"},
    {"rite", "Name:Test Rite\nManaCost:1 B\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"twin_ctrl",
     "Name:Test Twin Ctrl\nManaCost:U U\nTypes:Instant\n"
     "A:SP$ CopySpellAbility | ValidTgts$ Instant,Sorcery | TargetType$ Spell | Controller$ NextOpponentToYourLeft\n"},
    {"mimic", "Name:Test Mimic\nManaCost:U U\nTypes:Instant\n"
              "A:SP$ CopySpellAbility | ValidTgts$ Card | TargetType$ Spell | MayChooseTarget$ True\n"},
    {"echo",
     "Name:Test Echo\nManaCost:2 U\nTypes:Enchantment\n"
     "T:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
     "Execute$ TrigCopy\n"
     "SVar:TrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | MayChooseTarget$ True\n"},
    {"gainer",
     "Name:Test Gainer\nManaCost:1 W\nTypes:Enchantment\n"
     "T:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
     "Execute$ TrigLife\n"
     "SVar:TrigLife:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"resonator", "Name:Test Resonator\nManaCost:2\nTypes:Artifact\n"
                  "A:AB$ CopySpellAbility | Cost$ 2 T | TargetType$ Triggered.YouCtrl | ValidTgts$ Card,Emblem | "
                  "MayChooseTarget$ True\n"},
    // Both faces have a cast trigger at index 0 with a different effect: a copy of the back face's offer must run the
    // back face's line, not the front face's at the same index.
    {"herald", "Name:Test Herald\nManaCost:1 W\nTypes:Creature Human\nPT:1/1\n"
               "T:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | TriggerZones$ "
               "Battlefield | Execute$ FrontGain\n"
               "SVar:FrontGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"
               "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Herald Back\nTypes:Creature Human\nPT:1/1\n"
               "T:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | TriggerZones$ "
               "Battlefield | Execute$ BackGain\n"
               "SVar:BackGain:DB$ GainLife | Defined$ You | LifeAmount$ 5\n"},
    {"chorus",
     "Name:Test Chorus\nManaCost:2 U\nTypes:Enchantment\n"
     "T:Mode$ SpellCast | ValidCard$ Instant | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | "
     "Execute$ TrigEach\n"
     "SVar:TrigEach:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | CopyForEachCanTarget$ Creature\n"},
    {"growth",
     "Name:Test Growth\nManaCost:G\nTypes:Instant\nA:SP$ Pump | ValidTgts$ Creature | NumAtt$ +3 | NumDef$ +3\n"},
    {"warden", "Name:Test Warden\nManaCost:2\nTypes:Creature Human\nPT:1/1\n"
               "S:Mode$ CantTarget | ValidTarget$ Creature.Self | ValidSA$ Spell | Description$ Cant be targeted.\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"wall", "Name:Test Wall\nManaCost:1 G\nTypes:Creature Wall\nPT:0/7\n"},
    {"spiritmimic", "Name:Test Spirit Mimic\nManaCost:U U\nTypes:Instant\n"
                    "A:SP$ CopySpellAbility | ValidTgts$ Card | TargetType$ Spell | SetPower$ 1 | SetToughness$ 1 | "
                    "AddTypes$ Spirit | SetColor$ Red\n"},
    {"fork", "Name:Test Fork\nManaCost:1 R R\nTypes:Instant\n"
             "A:SP$ CopySpellAbility | ValidTgts$ Instant,Sorcery | TargetType$ Spell | SetColor$ Red\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Bolt",      "Test Twin",   "Test Twin Instant", "Test Twin Instant", "Test Rite",
                             "Test Twin Ctrl", "Test Mimic",  "Test Spirit Mimic", "Test Echo",         "Test Gainer",
                             "Test Resonator", "Test Herald", "Test Bear",         "Test Bear",         "Test Bear",
                             "Test Fork",      "Test Chorus", "Test Growth",       "Test Warden",       "Test Bolt",
                             "Test Wall"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class CopySpellTest : public movecard_test::MoveCardTestBase<3, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    ResponseContainer rc{0};

    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        MoveCardTestBase::SetUp();
    }

    void startGame(bool automate = true)
    {
        startSeatedGame({.deck = makeDeck(), .automate = automate}, rc);
        if (HasFatalFailure()) {
            return;
        }
        ASSERT_EQ(game->turn().getActivePlayer(), players[0]->getPlayerId());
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

    /// Shows @p face on @p card, as the client's face attribute does.
    Response::ResponseCode setFace(Server_Player *player, Server_Card *card, const QString &face)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrActiveFace);
        cmd->set_attr_value(face.toStdString());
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
        cmd->mutable_arrow_color()->set_r(200);
        cmd->mutable_arrow_color()->set_a(255);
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

    /// The server's refusals sent to the first player, for a failing assertion's message.
    QString refusalText() const
    {
        return uis[0] ? uis[0]->refusals.join(QStringLiteral("; ")) : QString();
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

TEST_F(CopySpellTest, TargetedSpellCopyKeepsTargetsAndResolves)
{
    startGame();
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *twin = place(players[0], "Test Twin", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {twin}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], twin, players[0], bolt), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], twin), Response::RespOk);
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1);
    Server_Card *copy = copies.first();
    EXPECT_EQ(copy->getName(), "Test Bolt");
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(bolt)) << "the original stays on the stack";
    const QList<Server_Arrow *> arrows = arrowsFrom(players[0], copy);
    ASSERT_EQ(arrows.size(), 1) << "the copy has the original's target";
    EXPECT_EQ(arrows.first()->getTargetItem(), players[1]);

    ASSERT_EQ(resolveCmd(players[0], copy), Response::RespOk);
    EXPECT_EQ(life(players[1]), 37);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty()) << "a resolved copy ceases to exist";
    ASSERT_EQ(resolveCmd(players[0], bolt), Response::RespOk);
    EXPECT_EQ(life(players[1]), 34);
}

// t8-120: TargetType$ Instant copies an instant spell, and refuses a sorcery (the card word is judged on the face).
TEST_F(CopySpellTest, TargetTypeCardWordLimitsWhatIsCopied)
{
    startGame();
    Server_Card *rite = place(players[0], "Test Rite", ZoneNames::HAND);
    Server_Card *firstTwin = place(players[0], "Test Twin Instant", ZoneNames::HAND);
    ASSERT_TRUE(rite && firstTwin);
    ASSERT_EQ(moveCmd(players[0], {rite}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {firstTwin}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], firstTwin, players[0], rite), Response::RespOk);
    resolveCmd(players[0], firstTwin);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty()) << "a sorcery is not an Instant";
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(firstTwin)) << "refused, so it stays";

    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *secondTwin = place(players[0], "Test Twin Instant", ZoneNames::HAND);
    ASSERT_TRUE(bolt && secondTwin);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {secondTwin}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], secondTwin, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], secondTwin), Response::RespOk);
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1) << "an instant spell is an Instant";
    EXPECT_EQ(copies.first()->getName(), "Test Bolt");
}

TEST_F(CopySpellTest, ACopyIsNotCountedAsCastSinceYourLastTurn)
{
    startGame();
    const auto count = [this] {
        return game->getTurnHistory()->countCastsSinceLastTurn(
            rules::SpellFilter::parse(QStringLiteral("Card.nonCreature+YouCtrl")), players[0]->getPlayerId());
    };
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *twin = place(players[0], "Test Twin", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {twin}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], twin, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], twin), Response::RespOk);
    ASSERT_EQ(copiesOn(players[0]).size(), 1);
    EXPECT_EQ(count(), 2) << "the two spells cast, not the copy";
    game->turn().setActivePlayer(players[1]->getPlayerId());
    game->turn().setActivePlayer(players[0]->getPlayerId());
    EXPECT_EQ(count(), 2) << "still the previous turn's two casts on the next turn";
}

TEST_F(CopySpellTest, UndoTakesTheCopyOffTheStack)
{
    startGame();
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *twin = place(players[0], "Test Twin", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {twin}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], twin, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], twin), Response::RespOk);
    ASSERT_EQ(copiesOn(players[0]).size(), 1);

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
    EXPECT_EQ(zone(players[0], ZoneNames::STACK)->getCards().size(), 2) << "the original and the copy spell are back";
}

// #4615: the arrows are a player value: undoing the resolve of a spell copy gives back each one it took away, the
// original spell's too when the copy's damage takes their shared target off the battlefield.
class CopyUndoArrowsTest : public CopySpellTest
{
protected:
    Server_Card *bolt = nullptr;
    Server_Card *twin = nullptr;

    /// Every arrow in the game: owner, id, ends (by object and by place), colour and phases.
    QStringList arrowList() const
    {
        QStringList result;
        for (Server_Player *player : players) {
            for (const Server_Arrow *arrow : player->getArrows()) {
                const Server_Card *start = arrow->getStartCard();
                const auto *target = qobject_cast<Server_Card *>(arrow->getTargetItem());
                const auto *targetPlayer = qobject_cast<Server_Player *>(arrow->getTargetItem());
                const color drawn = arrow->getColor();
                result.append(
                    QStringLiteral("owner %1 id %2: %3 (%4) to %5, colour %6/%7/%8/%9, phases %10 to %11, %12")
                        .arg(player->getPlayerId())
                        .arg(arrow->getId())
                        .arg(start->getName())
                        .arg(start->getId())
                        .arg(target ? QStringLiteral("%1 (%2)").arg(target->getName()).arg(target->getId())
                                    : QStringLiteral("player %1").arg(targetPlayer->getPlayerId()))
                        .arg(drawn.r())
                        .arg(drawn.g())
                        .arg(drawn.b())
                        .arg(drawn.a())
                        .arg(arrow->getPhaseCreated())
                        .arg(arrow->getPhaseDeleted())
                        .arg(static_cast<int>(arrow->getDrawnLegality())));
            }
        }
        result.sort();
        return result;
    }

    /// Casts the Bolt at @p target (or at @p holder) and the Twin at the Bolt.
    void castBoth(Server_Player *holder, Server_Card *target)
    {
        bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
        twin = place(players[0], "Test Twin", ZoneNames::HAND);
        ASSERT_TRUE(bolt && twin);
        ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
        ASSERT_EQ(arrowTo(players[0], bolt, holder, target), Response::RespOk);
        ASSERT_EQ(moveCmd(players[0], {twin}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
        ASSERT_EQ(arrowTo(players[0], twin, players[0], bolt), Response::RespOk);
    }

    /// Resolves the Twin, undoes that and resolves it again, then resolves the copy and undoes it, comparing the
    /// arrows each time. @p arrowsWhileResolved is how many are left once the copy has resolved.
    void resolveAndUndo(int arrowsWhileResolved)
    {
        const QStringList beforeTwin = arrowList();
        ASSERT_EQ(resolveCmd(players[0], twin), Response::RespOk) << refusalText().toStdString();
        ASSERT_EQ(undoCmd(players[0]), Response::RespOk) << refusalText().toStdString();
        EXPECT_EQ(arrowList().join('\n').toStdString(), beforeTwin.join('\n').toStdString());

        Server_Card *twinBack = nullptr;
        for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
            if (card->getName() == QLatin1String("Test Twin")) {
                twinBack = card;
            }
        }
        ASSERT_TRUE(twinBack);
        ASSERT_EQ(resolveCmd(players[0], twinBack), Response::RespOk) << refusalText().toStdString();
        ASSERT_EQ(copiesOn(players[0]).size(), 1);

        const QStringList beforeCopy = arrowList();
        ASSERT_EQ(resolveCmd(players[0], copiesOn(players[0]).first()), Response::RespOk);
        EXPECT_EQ(arrowList().size(), arrowsWhileResolved) << arrowList().join('\n').toStdString();
        ASSERT_EQ(undoCmd(players[0]), Response::RespOk) << refusalText().toStdString();
        EXPECT_EQ(arrowList().join('\n').toStdString(), beforeCopy.join('\n').toStdString());
        ASSERT_EQ(copiesOn(players[0]).size(), 1);
        EXPECT_EQ(arrowsFrom(players[0], copiesOn(players[0]).first()).size(), 1);
    }
};

TEST_F(CopyUndoArrowsTest, TargetThatDies)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NO_FATAL_FAILURE(castBoth(players[1], bear));
    resolveAndUndo(0);
}

// The target is made again by the undo too.
TEST_F(CopyUndoArrowsTest, TargetTokenThatDies)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(bear);
    bear->setDestroyOnZoneChange(true);
    ASSERT_NO_FATAL_FAILURE(castBoth(players[1], bear));
    resolveAndUndo(0);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(CopyUndoArrowsTest, TargetThatStays)
{
    startGame();
    Server_Card *wall = place(players[1], "Test Wall", ZoneNames::TABLE);
    ASSERT_NO_FATAL_FAILURE(castBoth(players[1], wall));
    resolveAndUndo(1);
}

TEST_F(CopyUndoArrowsTest, TargetPlayer)
{
    startGame();
    ASSERT_NO_FATAL_FAILURE(castBoth(players[1], nullptr));
    resolveAndUndo(1);
}

TEST_F(CopyUndoArrowsTest, TwoPlayersArrowsToTheTargetThatDies)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NO_FATAL_FAILURE(castBoth(players[1], bear));
    ASSERT_EQ(pointFrom(players[2], players[0], bolt, bear), Response::RespOk);
    resolveAndUndo(0);
}

TEST_F(CopySpellTest, CopyingANonSpellOrAnUnreadableFormIsRefused)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *twin = place(players[0], "Test Twin", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {twin}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], twin, players[0], bear), Response::RespOk);
    resolveCmd(players[0], twin);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty()) << "a permanent is not a spell on the stack";
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(twin));
}

// t8-065: `Controller$` names who makes the copy through the shared player reader. The seat to your left is
// players[1] here (seats are player id order), so the copy goes on their stack, not the caster's.
TEST_F(CopySpellTest, ControllerNamesWhoMakesTheCopy)
{
    startGame();
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *ctrl = place(players[0], "Test Twin Ctrl", ZoneNames::HAND);
    ASSERT_TRUE(bolt && ctrl);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {ctrl}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], ctrl, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ctrl), Response::RespOk);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty()) << "not the caster's copy";
    const QList<Server_Card *> copies = copiesOn(players[1]);
    ASSERT_EQ(copies.size(), 1) << "the player to the caster's left copies it";
    EXPECT_EQ(copies.first()->getName(), "Test Bolt");
}

TEST_F(CopySpellTest, CastTriggerCopiesTheSpellItIsAbout)
{
    startGame();
    place(players[0], "Test Echo", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0]).first()), Response::RespOk);
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1);
    EXPECT_EQ(copies.first()->getName(), "Test Bolt");
    EXPECT_EQ(arrowsFrom(players[0], copies.first()).size(), 1);
    EXPECT_TRUE(offers(players[0]).isEmpty()) << "a copy is not cast, so it sets off no cast trigger";
}

TEST_F(CopySpellTest, AbilityCopiesATriggeredAbility)
{
    startGame();
    place(players[0], "Test Gainer", ZoneNames::TABLE);
    Server_Card *resonator = place(players[0], "Test Resonator", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *trigger = offers(players[0]).first();

    ASSERT_EQ(activateCmd(players[0], resonator, 0), Response::RespOk);
    Server_Card *ability = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedAbility()) {
            ability = card;
        }
    }
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrowTo(players[0], ability, players[0], trigger), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ability), Response::RespOk) << refusalText().toStdString();
    ASSERT_EQ(offers(players[0]).size(), 2) << "the copied trigger is on the stack";

    const int before = life(players[0]);
    // CR 405.5: the copy is above the original, so it resolves first.
    const QList<Server_Card *> gained = offers(players[0]);
    for (auto it = gained.crbegin(); it != gained.crend(); ++it) {
        ASSERT_EQ(resolveCmd(players[0], *it), Response::RespOk);
    }
    EXPECT_EQ(life(players[0]), before + 2);
}

// COPY-SPELL: a copy of an ability keeps the original's snapshotted source zone-change count (LKI, CR 400.7 / 707.10),
// not the source's count now, so "dealt damage by the source" checks stay with the object that made the ability.
TEST_F(CopySpellTest, CopyOfATriggerKeepsTheOriginalsOfferedSourceZoneChanges)
{
    startGame();
    place(players[0], "Test Gainer", ZoneNames::TABLE);
    Server_Card *resonator = place(players[0], "Test Resonator", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *trigger = offers(players[0]).first();
    const int lki = resonator->getZoneChanges() + 5; // as if the trigger's source had changed zones since
    trigger->setOfferedSourceZoneChanges(lki);

    ASSERT_EQ(activateCmd(players[0], resonator, 0), Response::RespOk);
    Server_Card *ability = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedAbility()) {
            ability = card;
        }
    }
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrowTo(players[0], ability, players[0], trigger), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ability), Response::RespOk) << refusalText().toStdString();
    ASSERT_EQ(offers(players[0]).size(), 2);
    for (Server_Card *offer : offers(players[0])) {
        EXPECT_EQ(offer->getOfferedSourceZoneChanges(), lki);
    }
}

// COPY-SPELL: a copy of an offered trigger keeps the face it shows. The back face's trigger and the front face's sit
// at the same index with different effects; the copy must run the back face's, as the original does.
TEST_F(CopySpellTest, CopyOfATriggerFromAShowingBackFaceKeepsTheFace)
{
    startGame();
    Server_Card *herald = place(players[0], "Test Herald", ZoneNames::TABLE);
    ASSERT_NE(herald, nullptr);
    ASSERT_EQ(setFace(players[0], herald, "Test Herald Back"), Response::RespOk);
    Server_Card *resonator = place(players[0], "Test Resonator", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *trigger = offers(players[0]).first();
    ASSERT_EQ(trigger->getActiveFace(), "Test Herald Back");

    ASSERT_EQ(activateCmd(players[0], resonator, 0), Response::RespOk);
    Server_Card *ability = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (card->isOfferedAbility()) {
            ability = card;
        }
    }
    ASSERT_NE(ability, nullptr);
    ASSERT_EQ(arrowTo(players[0], ability, players[0], trigger), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], ability), Response::RespOk) << refusalText().toStdString();
    ASSERT_EQ(offers(players[0]).size(), 2);

    Server_Card *copy = nullptr;
    for (Server_Card *offer : offers(players[0])) {
        copy = offer != trigger ? offer : copy;
    }
    ASSERT_NE(copy, nullptr);
    const int before = life(players[0]);
    ASSERT_EQ(resolveCmd(players[0], copy), Response::RespOk) << refusalText().toStdString();
    EXPECT_EQ(life(players[0]), before + 5) << "the back face's effect, not the front face's";
}

// COPY-SPELL: a copy of a permanent spell becomes a token permanent on resolve, and undo puts the copy back.
TEST_F(CopySpellTest, CopyOfAPermanentSpellBecomesATokenPermanentAndUndoRestoresIt)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *twin = place(players[0], "Test Mimic", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {twin}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], twin, players[0], bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], twin), Response::RespOk) << refusalText().toStdString();
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1);
    Server_Card *copy = copies.first();
    EXPECT_EQ(copy->getCopyOf(), QString("Test Bear")) << "the copy keeps what it copies for its resolve";

    ASSERT_EQ(resolveCmd(players[0], copy), Response::RespOk);
    EXPECT_TRUE(copiesOn(players[0]).isEmpty());
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 1);
    Server_Card *token = table->getCards().first();
    EXPECT_EQ(token->getName(), QString("Test Bear"));
    EXPECT_EQ(token->getPT(), QString("2/2"));
    EXPECT_EQ(token->getCopyOf(), QString("Test Bear"));

    ASSERT_EQ(undoCmd(players[0]), Response::RespOk);
    EXPECT_TRUE(table->getCards().isEmpty()) << "undo takes the token off the battlefield";
    EXPECT_EQ(copiesOn(players[0]).size(), 1) << "and puts the copy spell back";
    EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(bear)) << "the original is untouched";
}

// T8-152: "except the copy is a 1/1 red Spirit in addition to its other types" rides the copy token's mods.
TEST_F(CopySpellTest, CopyExceptionsSetPowerToughnessTypesAndColour)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *twin = place(players[0], "Test Spirit Mimic", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {twin}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], twin, players[0], bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], twin), Response::RespOk) << refusalText().toStdString();
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1);
    const CardRulesState::CopyMods mods = copies.first()->getCopyMods();
    EXPECT_TRUE(mods.setsPower);
    EXPECT_EQ(mods.power, 1);
    EXPECT_TRUE(mods.setsToughness);
    EXPECT_EQ(mods.toughness, 1);
    EXPECT_EQ(mods.addTypes, QStringList{"Spirit"});
    EXPECT_TRUE(mods.setsColor);
    EXPECT_EQ(mods.colors, QStringList{"Red"});
    ASSERT_EQ(resolveCmd(players[0], copies.first()), Response::RespOk);
    Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
    ASSERT_EQ(table->getCards().size(), 1);
    EXPECT_EQ(table->getCards().first()->getPT(), QString("1/1"));
}

// #4690: the copy spell's own exceptions come on top of those the copied spell has as a copy (CR 707.2, 707.9b).
TEST_F(CopySpellTest, ExceptionsOfACopyOfACopySpellReplaceTheCopiedOnes)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *twin = place(players[0], "Test Spirit Mimic", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {twin}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    bear->setCopyOf("Test Bear");
    CardRulesState::CopyMods first; // "a black Zombie in addition to its other colors and types"
    first.addTypes = QStringList{"Zombie"};
    first.addColors = QStringList{"Black"};
    bear->setCopyMods(first);
    ASSERT_EQ(arrowTo(players[0], twin, players[0], bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], twin), Response::RespOk) << refusalText().toStdString();
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1);
    const rules::CardFacts facts = serverrules::factsOf(server.library, copies.first(), true);
    EXPECT_EQ(facts.colors, QStringList{"Red"});
    EXPECT_TRUE(facts.types.contains("Zombie") && facts.types.contains("Spirit"));
}

// T8-152: Fork ("except the copy is red") copies an instant: the colour rides the copy's mods, the original's don't
// change.
TEST_F(CopySpellTest, ForkCopyOfAnInstantIsRedAndLeavesTheOriginalAlone)
{
    startGame();
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *fork = place(players[0], "Test Fork", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {fork}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], fork, players[0], bolt), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], fork), Response::RespOk) << refusalText().toStdString();
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1);
    const CardRulesState::CopyMods mods = copies.first()->getCopyMods();
    EXPECT_TRUE(mods.setsColor);
    EXPECT_EQ(mods.colors, QStringList{"Red"});
    EXPECT_FALSE(mods.setsPower);
    EXPECT_FALSE(mods.setsToughness);
    EXPECT_TRUE(mods.addTypes.isEmpty());
    const CardRulesState::CopyMods original = bolt->getCopyMods();
    EXPECT_FALSE(original.setsColor);
    EXPECT_TRUE(original.colors.isEmpty());
}

// COPY-SPELL: the copy keeps the choices made for the original: X and the chosen modes (707.10).
TEST_F(CopySpellTest, ACopyKeepsTheOriginalsXAndChosenModes)
{
    startGame();
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::HAND);
    Server_Card *twin = place(players[0], "Test Mimic", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {bear}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    bear->setXPaid(3);
    bear->setCastModes({QStringLiteral("ModeA")});
    ASSERT_EQ(moveCmd(players[0], {twin}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], twin, players[0], bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], twin), Response::RespOk) << refusalText().toStdString();
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1);
    EXPECT_EQ(copies.first()->getXPaid(), 3);
    EXPECT_TRUE(copies.first()->getCastModesChosen());
    EXPECT_EQ(copies.first()->getCastModes(), QStringList{"ModeA"});
}

// COPY-FOR-EACH: one copy per other creature the spell could target, each aimed at that one creature.
class CopyForEachTest : public CopySpellTest
{
protected:
    /// Casts a Growth at the first bear with a Chorus out, and returns the Chorus offer.
    struct Setup
    {
        Server_Card *first = nullptr;
        Server_Card *growth = nullptr;
        Server_Card *offer = nullptr;
    };
    Setup cast(Server_Card *first)
    {
        Setup setup;
        setup.first = first;
        setup.growth = place(players[0], "Test Growth", ZoneNames::HAND);
        EXPECT_EQ(moveCmd(players[0], {setup.growth}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
        EXPECT_EQ(arrowTo(players[0], setup.growth, players[0], first), Response::RespOk);
        const QList<Server_Card *> found = offers(players[0]);
        EXPECT_EQ(found.size(), 1);
        setup.offer = found.value(0);
        return setup;
    }
    static const Server_Card *targetOf(Server_Player *player, const Server_Card *copy)
    {
        const QList<Server_Arrow *> arrows = arrowsFrom(player, copy);
        return arrows.size() == 1 ? qobject_cast<const Server_Card *>(arrows.first()->getTargetItem()) : nullptr;
    }
};

TEST_F(CopyForEachTest, OneCopyPerOtherCreatureAimedAtIt)
{
    startGame();
    place(players[0], "Test Chorus", ZoneNames::TABLE);
    Server_Card *a = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *b = place(players[0], "Test Bear", ZoneNames::TABLE);
    const Setup setup = cast(a);
    ASSERT_NE(setup.offer, nullptr);
    ASSERT_EQ(resolveCmd(players[0], setup.offer), Response::RespOk) << refusalText().toStdString();
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1);
    EXPECT_EQ(targetOf(players[0], copies.first()), b);
}

TEST_F(CopyForEachTest, PhasedOutCreatureIsNotATarget)
{
    startGame();
    place(players[0], "Test Chorus", ZoneNames::TABLE);
    Server_Card *a = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *b = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *ghost = place(players[0], "Test Bear", ZoneNames::TABLE);
    ghost->setPhasedOut(true);
    const Setup setup = cast(a);
    ASSERT_NE(setup.offer, nullptr);
    ASSERT_EQ(resolveCmd(players[0], setup.offer), Response::RespOk) << refusalText().toStdString();
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1);
    EXPECT_EQ(targetOf(players[0], copies.first()), b);
}

TEST_F(CopyForEachTest, CantTargetStaticKeepsACreatureOut)
{
    startGame();
    place(players[0], "Test Chorus", ZoneNames::TABLE);
    Server_Card *a = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *b = place(players[0], "Test Bear", ZoneNames::TABLE);
    place(players[0], "Test Warden", ZoneNames::TABLE);
    const Setup setup = cast(a);
    ASSERT_NE(setup.offer, nullptr);
    ASSERT_EQ(resolveCmd(players[0], setup.offer), Response::RespOk) << refusalText().toStdString();
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1) << "the warden can't be targeted";
    EXPECT_EQ(targetOf(players[0], copies.first()), b);
}

TEST_F(CopyForEachTest, FaceDownCreatureIsATarget)
{
    startGame();
    place(players[0], "Test Chorus", ZoneNames::TABLE);
    Server_Card *a = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *b = place(players[0], "Test Bear", ZoneNames::TABLE);
    b->setFaceDown(true);
    const Setup setup = cast(a);
    ASSERT_NE(setup.offer, nullptr);
    ASSERT_EQ(resolveCmd(players[0], setup.offer), Response::RespOk) << refusalText().toStdString();
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1);
    EXPECT_EQ(targetOf(players[0], copies.first()), b);
}

TEST_F(CopyForEachTest, CopyStillAimedWhenTheOriginalTargetLeftPlay)
{
    startGame();
    place(players[0], "Test Chorus", ZoneNames::TABLE);
    Server_Card *a = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *b = place(players[0], "Test Bear", ZoneNames::TABLE);
    const Setup setup = cast(a);
    ASSERT_NE(setup.offer, nullptr);
    ASSERT_EQ(moveCmd(players[0], {a}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    ASSERT_TRUE(arrowsFrom(players[0], setup.growth).isEmpty()) << "the original's arrow went with its target";
    ASSERT_EQ(resolveCmd(players[0], setup.offer), Response::RespOk) << refusalText().toStdString();
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1);
    EXPECT_EQ(targetOf(players[0], copies.first()), b);
}

// COPY-SPELL: the copy keeps how the original was cast (707.10). A spell has one mode, the later one (CR 118.9a).
TEST_F(CopySpellTest, ACopyKeepsTheCastMode)
{
    startGame();
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *mimic = place(players[0], "Test Mimic", ZoneNames::HAND);

    // Put bolt on stack and set the modes
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    bolt->setCastMode(CastMode::Overload);
    bolt->setCastMode(CastMode::Evoke);
    bolt->setCastMode(CastMode::Surge);

    // Put mimic on stack and target bolt
    ASSERT_EQ(moveCmd(players[0], {mimic}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], mimic, players[0], bolt), Response::RespOk);

    // Resolve the copy ability
    ASSERT_EQ(resolveCmd(players[0], mimic), Response::RespOk) << refusalText().toStdString();

    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1);

    // The copy has the same mode as the original
    EXPECT_EQ(copies.first()->castAs().mode, CastMode::Surge);

    // A normal spell has no mode by default
    Server_Card *normalBolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    ASSERT_EQ(moveCmd(players[0], {normalBolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    EXPECT_EQ(normalBolt->castAs().mode, CastMode::Normal);
}

// #2906, CR 115.1 / 707.10: an arrow another player draws from the spell is only a pointer, so the copy takes only the
// controller's own targets.
TEST_F(CopySpellTest, AnotherPlayersPointerIsNotCopiedAsATarget)
{
    startGame();
    Server_Card *bear = place(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *bolt = place(players[0], "Test Bolt", ZoneNames::HAND);
    Server_Card *twin = place(players[0], "Test Twin", ZoneNames::HAND);
    ASSERT_TRUE(bear && bolt && twin);
    ASSERT_EQ(moveCmd(players[0], {bolt}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], bolt, players[1], nullptr), Response::RespOk);
    ASSERT_EQ(pointFrom(players[2], players[0], bolt, bear), Response::RespOk);
    ASSERT_EQ(moveCmd(players[0], {twin}, ZoneNames::HAND, ZoneNames::STACK), Response::RespOk);
    ASSERT_EQ(arrowTo(players[0], twin, players[0], bolt), Response::RespOk);

    ASSERT_EQ(resolveCmd(players[0], twin), Response::RespOk);
    const QList<Server_Card *> copies = copiesOn(players[0]);
    ASSERT_EQ(copies.size(), 1);
    const QList<Server_Arrow *> arrows = arrowsFrom(players[0], copies.first());
    ASSERT_EQ(arrows.size(), 1) << "only the controller's own arrow is copied";
    EXPECT_EQ(arrows.first()->getTargetItem(), players[1]);
    EXPECT_TRUE(arrowsFrom(players[2], copies.first()).isEmpty());
}

} // namespace
