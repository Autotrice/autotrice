/** @file gain_control_test.cpp
 *  @brief Tests for GainControl (CTRL-S1b): support check, permanent and until-end-of-turn control changes,
 *         the return at turn end, pruning, refusals and undo. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/effect_handler.h"
#include "game/effects/step_effects.h"
#include "game/game_config.h"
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

#include <QFile>
#include <QProcessEnvironment>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"threaten", "Name:Test Threaten\nManaCost:2 R\nTypes:Sorcery\n"
                 "A:SP$ GainControl | ValidTgts$ Creature | LoseControl$ EOT | Untap$ True | AddKWs$ Haste\n"},
    {"combatloan", "Name:Test Combat Loan\nManaCost:2 R\nTypes:Sorcery\n"
                   "A:SP$ GainControl | ValidTgts$ Creature | LoseControl$ EndOfCombat\n"},
    {"steal", "Name:Test Steal\nManaCost:3 U\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Creature\n"},
    {"grab", "Name:Test Grab\nManaCost:3 U\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Artifact\n"},
    {"borrow", "Name:Test Borrow\nManaCost:3 U\nTypes:Sorcery\n"
               "A:SP$ GainControl | ValidTgts$ Creature | LoseControl$ EOT\n"},
    {"borrowart", "Name:Test Borrow Artifact\nManaCost:3 U\nTypes:Sorcery\n"
                  "A:SP$ GainControl | ValidTgts$ Artifact | LoseControl$ EOT\n"},
    {"aurasteal", "Name:Test Aura Steal\nManaCost:3 U\nTypes:Sorcery\n"
                  "A:SP$ GainControl | ValidTgts$ Creature | LoseControl$ LeavesPlay\n"},
    {"giver",
     "Name:Test Giver\nManaCost:3 U\nTypes:Sorcery\nA:SP$ GainControl | ValidTgts$ Opponent | Defined$ Self\n"},
    {"chainsteal", "Name:Test Chain Steal\nManaCost:3 U\nTypes:Sorcery\n"
                   "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBSteal\n"
                   "SVar:DBSteal:DB$ GainControl | Defined$ Targeted\n"},
    {"swap", "Name:Test Swap\nManaCost:3 U\nTypes:Sorcery\n"
             "A:SP$ ExchangeControl | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2\n"},
    // GAINCONTROL-DURATION: `for as long as you control CARDNAME` (Aladdin), `...and it remains tapped` (Old Man of the
    // Sea) and a player-given gain (Wrong Turn).
    {"aladdin", "Name:Test Aladdin\nManaCost:2 R R\nTypes:Creature Human\nPT:1/1\n"
                "A:AB$ GainControl | Cost$ T | ValidTgts$ Creature | LoseControl$ LeavesPlay,LoseControl\n"},
    {"oldman", "Name:Test Old Man\nManaCost:2 U U\nTypes:Creature Elemental\nPT:2/2\n"
               "A:AB$ GainControl | Cost$ T | ValidTgts$ Creature | LoseControl$ Untap,LeavesPlay,LoseControl\n"},
    {"wrongturn", "Name:Test Wrong Turn\nManaCost:2 U\nTypes:Sorcery\n"
                  "A:SP$ TargetOnly | ValidTgts$ Opponent | SubAbility$ DBGive\n"
                  "SVar:DBGive:DB$ GainControl | ValidTgts$ Creature | NewController$ ParentTarget\n"},
    {"massborrow", "Name:Test Mass Borrow\nManaCost:3 U U\nTypes:Sorcery\n"
                   "A:SP$ GainControl | AllValid$ Creature.OppCtrl | NewController$ You | LoseControl$ EOT | "
                   "Untap$ True\n"},
    // PLAYER-TARGET-GAIN: a permanent that hands itself to a targeted opponent.
    {"jinx", "Name:Test Jinx\nManaCost:2\nTypes:Artifact\n"
             "A:AB$ GainControl | Cost$ T | Defined$ Self | ValidTgts$ Opponent\n"},
    // GAINCONTROL-NEXTTURN: `until the end of your next turn`.
    {"lease", "Name:Test Lease\nManaCost:3 U\nTypes:Sorcery\n"
              "A:SP$ GainControl | ValidTgts$ Creature | LoseControl$ UntilTheEndOfYourNextTurn | Untap$ True\n"},
    // One target for each opponent, the count worked out from the face's SVar (`TargetMax$ OneEach`).
    {"ransom", "Name:Test Ransom\nManaCost:2 U\nTypes:Sorcery\n"
               "A:SP$ GainControl | ValidTgts$ Creature.OppCtrl | TargetMin$ 0 | TargetMax$ OneEach | "
               "TargetsForEachPlayer$ True\nSVar:OneEach:PlayerCountOpponents$Amount\n"},
    // #4867: a later link of the same resolve acts on the permanent that just changed hands.
    {"mutiny", "Name:Test Mutiny\nManaCost:2 R\nTypes:Sorcery\n"
               "A:SP$ GainControl | ValidTgts$ Creature | SubAbility$ DBCounter\n"
               "SVar:DBCounter:DB$ PutCounter | Defined$ Targeted | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"drain", "Name:Test Drain\nManaCost:2 R\nTypes:Sorcery\n"
              "A:SP$ GainControl | ValidTgts$ Creature | SubAbility$ DBRemove\n"
              "SVar:DBRemove:DB$ RemoveCounter | Defined$ Targeted | CounterType$ P1P1 | CounterNum$ 1\n"},
    // The resolve itself sends the permanent away and brings it back: the later link means the new object.
    {"flicktapall",
     "Name:Test Flicker Tap\nManaCost:U\nTypes:Sorcery\n"
     "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Exile | "
     "RememberChanged$ True | SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Exile | Destination$ Battlefield | "
     "SubAbility$ DBTap\n"
     "SVar:DBTap:DB$ TapAll | ValidCards$ Creature\n"},
    {"flickall",
     "Name:Test Flicker All\nManaCost:U\nTypes:Sorcery\n"
     "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Exile | "
     "RememberChanged$ True | SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Exile | Destination$ Battlefield | "
     "SubAbility$ DBCounter\n"
     "SVar:DBCounter:DB$ PutCounterAll | ValidCards$ Creature | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"rouse", "Name:Test Rouse\nManaCost:2 R\nTypes:Sorcery\n"
              "A:SP$ GainControl | ValidTgts$ Creature | SubAbility$ DBUntap\n"
              "SVar:DBUntap:DB$ Untap | Defined$ Targeted\n"},
    // #4877: the same with pumps.
    {"instinct", "Name:Test Instinct\nManaCost:3 R\nTypes:Sorcery\n"
                 "A:SP$ GainControl | ValidTgts$ Creature | Untap$ True | LoseControl$ EOT | SubAbility$ DBPump\n"
                 "SVar:DBPump:DB$ Pump | Defined$ Targeted | NumAtt$ +2 | KW$ Haste\n"},
    {"fling", "Name:Test Doomed Loan\nManaCost:3 R\nTypes:Sorcery\n"
              "A:SP$ GainControl | ValidTgts$ Creature | SubAbility$ DBPump\n"
              "SVar:DBPump:DB$ Pump | Defined$ Targeted | KW$ Haste | AtEOT$ Sacrifice\n"},
    {"freeze", "Name:Test Cold Loan\nManaCost:3 U\nTypes:Sorcery\n"
               "A:SP$ GainControl | ValidTgts$ Creature | SubAbility$ DBPump\n"
               "SVar:DBPump:DB$ Pump | Defined$ Targeted | "
               "KW$ HIDDEN This card doesn't untap during your next untap step. | Duration$ Permanent\n"},
    {"flickpump",
     "Name:Test Flicker Pump\nManaCost:U\nTypes:Sorcery\n"
     "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Exile | "
     "RememberChanged$ True | SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Exile | Destination$ Battlefield | "
     "SubAbility$ DBPump\n"
     "SVar:DBPump:DB$ PumpAll | ValidCards$ Creature | NumAtt$ +2 | KW$ Haste\n"},
    // #4877: the same with a goad and with damage.
    {"incite", "Name:Test Incite\nManaCost:2 R\nTypes:Sorcery\n"
               "A:SP$ GainControl | ValidTgts$ Creature | SubAbility$ DBGoad\n"
               "SVar:DBGoad:DB$ Goad | Defined$ Targeted\n"},
    {"calm", "Name:Test Calm\nManaCost:2 R\nTypes:Sorcery\n"
             "A:SP$ GainControl | ValidTgts$ Creature | SubAbility$ DBGoad\n"
             "SVar:DBGoad:DB$ Goad | Defined$ Targeted | NoLonger$ True\n"},
    {"flickgoad",
     "Name:Test Flicker Goad\nManaCost:U\nTypes:Sorcery\n"
     "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Exile | "
     "RememberChanged$ True | SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Exile | Destination$ Battlefield | "
     "SubAbility$ DBGoad\n"
     "SVar:DBGoad:DB$ Goad | Defined$ Valid Creature\n"},
    {"singe", "Name:Test Singe\nManaCost:2 R\nTypes:Sorcery\n"
              "A:SP$ GainControl | ValidTgts$ Creature,Planeswalker | SubAbility$ DBDamage\n"
              "SVar:DBDamage:DB$ DealDamage | Defined$ Targeted | NumDmg$ 1\n"},
    {"scorch", "Name:Test Scorch\nManaCost:2 R\nTypes:Sorcery\n"
               "A:SP$ GainControl | ValidTgts$ Creature | SubAbility$ DBDamage\n"
               "SVar:DBDamage:DB$ DealDamage | Defined$ Targeted | NumDmg$ 2\n"},
    {"flickdamage",
     "Name:Test Flicker Damage\nManaCost:U\nTypes:Sorcery\n"
     "A:SP$ ChangeZoneAll | ChangeType$ Creature | Origin$ Battlefield | Destination$ Exile | "
     "RememberChanged$ True | SubAbility$ DBReturn\n"
     "SVar:DBReturn:DB$ ChangeZoneAll | ChangeType$ Card.IsRemembered | Origin$ Exile | Destination$ Battlefield | "
     "SubAbility$ DBDamage\n"
     "SVar:DBDamage:DB$ DamageAll | ValidCards$ Creature | NumDmg$ 1\n"},
    {"walker", "Name:Test Walker\nManaCost:3\nTypes:Legendary Planeswalker Test\nLoyalty:4\n"},
    {"rock", "Name:Test Rock\nManaCost:2\nTypes:Artifact\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
};

/// The real script of @p file ("a/aladdin.txt"), or an empty string when FORGE_CARDSFOLDER is unset.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"a/aladdin.txt", "realaladdin"},
    {"w/wrong_turn.txt", "realwrongturn"},
    {"m/mark_of_mutiny.txt", "realmarkofmutiny"},
    {"t/traitorous_instinct.txt", "realtraitorousinstinct"},
    {"b/besmirch.txt", "realbesmirch"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Threaten",
                             "Test Combat Loan",
                             "Test Lease",
                             "Test Steal",
                             "Test Grab",
                             "Test Borrow",
                             "Test Borrow Artifact",
                             "Test Aura Steal",
                             "Test Giver",
                             "Test Chain Steal",
                             "Test Swap",
                             "Test Aladdin",
                             "Test Old Man",
                             "Test Wrong Turn",
                             "Test Mass Borrow",
                             "Aladdin",
                             "Wrong Turn",
                             "Test Jinx",
                             "Test Ransom",
                             "Test Rock",
                             "Test Mutiny",
                             "Test Drain",
                             "Test Rouse",
                             "Mark of Mutiny",
                             "Test Flicker Tap",
                             "Test Flicker All",
                             "Test Instinct",
                             "Test Doomed Loan",
                             "Test Cold Loan",
                             "Test Flicker Pump",
                             "Traitorous Instinct",
                             "Test Incite",
                             "Test Calm",
                             "Test Flicker Goad",
                             "Test Singe",
                             "Test Scorch",
                             "Test Flicker Damage",
                             "Test Walker",
                             "Besmirch",
                             "Test Bear"}) {
        for (int i = 0; i < 4; ++i) {
            deck.addCard(name, "main");
        }
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class GainControlTest : public movecard_test::MoveCardTestBase<3, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (const auto &real : kRealScripts) {
            if (const QString text = realScript(real[0]); !text.isEmpty()) {
                server.library.addScript(real[1], text);
            }
        }
        MoveCardTestBase::SetUp();
    }

    void startGame()
    {
        startSeatedGame({.deck = makeDeck()});
    }

    /// Moves the first card called @p name from the library to @p zone.
    static Server_Card *put(Server_Player *player, const QString &name, const char *zone)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *to = player->getZones().value(zone);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, to, 0, 0), Response::RespOk);
                return to->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Casts @p spell at @p target: puts it on the stack with an arrow and resolves it.
    Response::ResponseCode castAt(Server_Player *caster, const QString &spell, Server_Card *target)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, target); // an arrow to a face-down card is refused: the resolve then has no target
        return resolve(caster, onStack);
    }

    /// Casts the two-target @p spell at @p a and @p b.
    Response::ResponseCode castAtTwo(Server_Player *caster, const QString &spell, Server_Card *a, Server_Card *b)
    {
        Server_Card *onStack = put(caster, spell, ZoneNames::STACK);
        (void)arrow(caster, onStack, a);
        (void)arrow(caster, onStack, b);
        return resolve(caster, onStack);
    }

    /// Enters a card from hand onto the battlefield by a move, as a client would, and returns it.
    Server_Card *enter(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::HAND);
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(ZoneNames::HAND);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(ZoneNames::TABLE);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        return player->getZones().value(ZoneNames::TABLE)->getCard(card->getId());
    }

    static Server_Card *offerOn(Server_Player *player)
    {
        for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger()) {
                return card;
            }
        }
        return nullptr;
    }
};

TEST_F(GainControlTest, SupportCheck)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ GainControl | ValidTgts$ Creature")), QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "SP$ GainControl | ValidTgts$ Creature | LoseControl$ EOT | Untap$ True | AddKWs$ Haste")),
              QStringList{});
    // GAINCONTROL-DURATION: until-source durations and a controller named by an earlier link are read; the rest is not.
    for (const char *line : {"AB$ GainControl | ValidTgts$ Creature | LoseControl$ LeavesPlay",
                             "AB$ GainControl | ValidTgts$ Creature | LoseControl$ Untap,LeavesPlay,LoseControl",
                             "DB$ GainControl | ValidTgts$ Creature | NewController$ ParentTarget",
                             "DB$ GainControl | Defined$ Self | NewController$ TargetedPlayer",
                             "AB$ GainControl | Defined$ Self | ValidTgts$ Opponent",
                             "DB$ GainControl | Defined$ Self | ValidTgts$ Player"}) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(line)), QStringList{}) << line;
    }
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "AB$ GainControl | ValidTgts$ Creature | LoseControl$ UntilTheEndOfYourNextTurn | Untap$ True")),
              QStringList{});
    // T8-717: `LoseControl$ EndOfCombat` runs on one permanent; mixed with another duration, or on a mass take, it
    // stays.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ GainControl | Defined$ Self | LoseControl$ EndOfCombat")),
              QStringList{});
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ GainControl | Defined$ Self | LoseControl$ EndOfCombat,EOT"))
            .isEmpty());
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("SP$ GainControl | AllValid$ Creature | LoseControl$ EndOfCombat"))
            .isEmpty());
    for (const char *line :
         {"AB$ GainControl | ValidTgts$ Creature | LoseControl$ UntilTheEndOfYourNextTurn,LeavesPlay",
          "AB$ GainControl | ValidTgts$ Creature | LoseControl$ UntilSourceUnattached",
          "AB$ GainControl | ValidTgts$ Creature | LoseControl$ LeavesPlay,StaticCommandCheck",
          "AB$ GainControl | ValidTgts$ Creature | LoseControl$ EOT,LeavesPlay",
          "DB$ GainControl | Defined$ Self | NewController$ TriggeredPlayer"}) {
        EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse(line)).isEmpty()) << line;
    }
    // automated by #2227: AddKWs$ is always an until-end-of-turn grant (gain_control_handler adds an EOT buff), so it
    // is read beside any control duration.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ GainControl | ValidTgts$ Creature | AddKWs$ Haste")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "AB$ GainControl | ValidTgts$ Creature | LoseControl$ UntilTheEndOfYourNextTurn | AddKWs$ Haste")),
              QStringList{});
    // automated by #1653 (S1a2): a player target with no Defined$ hands the effect's own permanent (Defined$ Self) to
    // that player, as Forge does. A player target beside another new controller still stays manual.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ GainControl | ValidTgts$ Opponent")), QStringList{});
    EXPECT_FALSE(
        checkAbilityLink(ScriptAbility::parse("DB$ GainControl | ValidTgts$ Opponent | NewController$ You")).isEmpty());
    // TARGETS-NONE-2: the card comes from Defined$ when the link has no ValidTgts.
    for (const char *form : {"Self", "Targeted", "ParentTarget", "Enchanted", "Equipped", "Remembered"}) {
        EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(QStringLiteral("DB$ GainControl | Defined$ %1").arg(form))),
                  QStringList{})
            << form;
    }
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("DB$ GainControl | Defined$ TriggeredCard")).isEmpty());
    // automated by #1364 (A1): with neither ValidTgts$ nor Defined$ the link acts on its own permanent (Defined$ Self).
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ GainControl")), QStringList{});
    // automated by #3398: an opponent of the controller gains control.
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("SP$ GainControl | ValidTgts$ Creature | NewController$ Opponent")),
              QStringList{});
    EXPECT_FALSE(checkAbilityLink(
                     ScriptAbility::parse("SP$ GainControl | ValidTgts$ Creature | NewController$ NonsenseController"))
                     .isEmpty());
    EXPECT_FALSE(checkAbilityLink(ScriptAbility::parse("SP$ GainControl | ValidTgts$ Creature | Bogus$ 1")).isEmpty());
    EXPECT_EQ(checkAbilityLink(
                  ScriptAbility::parse("SP$ ExchangeControl | ValidTgts$ Creature | TargetMin$ 2 | TargetMax$ 2")),
              QStringList{});
    EXPECT_NE(EffectHandlerRegistry::instance().find(QStringLiteral("GainControl")), nullptr);
}

namespace
{
Response::ResponseCode attachTo(Server_Player *owner, const Server_Card *child, const Server_Card *host)
{
    Command_AttachCard cmd;
    cmd.set_start_zone(ZoneNames::TABLE);
    cmd.set_card_id(child->getId());
    cmd.set_target_player_id(host->getZone()->getPlayer()->getPlayerId());
    cmd.set_target_zone(ZoneNames::TABLE);
    cmd.set_target_card_id(host->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    return owner->cmdAttachCard(cmd, rc, ges);
}
} // namespace

TEST_F(GainControlTest, ForEachOpponentTakesOneTargetFromEach)
{
    startGame();
    Server_Card *first = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Ransom", ZoneNames::STACK);
    ASSERT_NE(first, nullptr);
    ASSERT_NE(second, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, first), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, second), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(first->getZone()->getPlayer(), players[0]);
    EXPECT_EQ(second->getZone()->getPlayer(), players[0]);
}

TEST_F(GainControlTest, StealingAnAttachedPermanentKeepsItAttachedAndUndoRestoresIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *rock = put(players[1], "Test Rock", ZoneNames::TABLE);
    ASSERT_EQ(attachTo(players[1], rock, bear), Response::RespOk);
    ASSERT_EQ(rock->getParentCard(), bear);
    ASSERT_EQ(castAt(players[0], "Test Grab", rock), Response::RespOk);
    Server_CardZone *mine = players[0]->getZones().value(ZoneNames::TABLE);
    Server_Card *taken = mine->getCards().isEmpty() ? nullptr : mine->getCards().first();
    ASSERT_NE(taken, nullptr);
    EXPECT_EQ(taken->getName(), "Test Rock");
    EXPECT_EQ(taken->getParentCard(), bear);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    Server_CardZone *theirs = players[1]->getZones().value(ZoneNames::TABLE);
    EXPECT_EQ(mine->getCards().size(), 0);
    ASSERT_EQ(theirs->getCards().size(), 2);
    for (Server_Card *card : theirs->getCards()) {
        if (card->getName() == "Test Rock") {
            EXPECT_EQ(card->getParentCard(), bear);
        }
    }
}

TEST_F(GainControlTest, StealingAHostKeepsItsAttachmentAttached)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *rock = put(players[1], "Test Rock", ZoneNames::TABLE);
    ASSERT_EQ(attachTo(players[1], rock, bear), Response::RespOk);
    ASSERT_EQ(castAt(players[0], "Test Steal", bear), Response::RespOk);
    ASSERT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *moved = players[0]->getZones().value(ZoneNames::TABLE)->getCards().first();
    ASSERT_EQ(moved->getAttachedCards().size(), 1);
    EXPECT_EQ(moved->getAttachedCards().first()->getName(), "Test Rock");
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    ASSERT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 2);
    for (Server_Card *card : players[1]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getName() == "Test Rock") {
            EXPECT_NE(card->getParentCard(), nullptr);
        }
    }
}

TEST_F(GainControlTest, TemporaryGainControlReturnsAttachedPermanentAndHostAndPostResolveAttachBlocksUndo)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *rock = put(players[1], "Test Rock", ZoneNames::TABLE);
    Server_Card *rock2 = put(players[0], "Test Rock", ZoneNames::TABLE);
    ASSERT_EQ(attachTo(players[1], rock, bear), Response::RespOk);

    // Temporary (EOT) steal of the attached permanent returns it and keeps it attached.
    ASSERT_EQ(castAt(players[0], "Test Borrow Artifact", rock), Response::RespOk);
    ASSERT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 2);
    game->turn().setActivePlayer(1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    ASSERT_EQ(bear->getAttachedCards().size(), 1);

    // Temporary (EOT) steal of the host keeps attachment, and returns cleanly at end of turn.
    ASSERT_EQ(castAt(players[0], "Test Borrow", bear), Response::RespOk);
    ASSERT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 2);
    game->turn().setActivePlayer(0);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    ASSERT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 2);
    Server_Card *returnedBear = nullptr;
    for (Server_Card *card : players[1]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card->getName() == "Test Bear") {
            returnedBear = card;
        }
    }
    ASSERT_NE(returnedBear, nullptr);
    ASSERT_EQ(returnedBear->getAttachedCards().size(), 1);

    // Post-resolve attachment onto a stolen host blocks undo cleanly.
    ASSERT_EQ(castAt(players[0], "Test Steal", returnedBear), Response::RespOk);
    Server_Card *stolenBear = players[0]->getZones().value(ZoneNames::TABLE)->getCards().last();
    ASSERT_EQ(attachTo(players[0], rock2, stolenBear), Response::RespOk);
    EXPECT_NE(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(stolenBear->getAttachedCards().size(), 2);
}

TEST_F(GainControlTest, APermanentStealMovesTheCardAndUndoGivesItBack)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Steal", bear), Response::RespOk);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    ASSERT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().first(), bear);
    // Nothing is due back at a turn end.
    game->turn().setActivePlayer(1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    ASSERT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().first(), bear);
}

TEST_F(GainControlTest, ATempStealUntapsGrantsHasteAndGivesTheCardBackAtTurnEnd)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    bear->setTapped(true);
    ASSERT_EQ(castAt(players[0], "Test Threaten", bear), Response::RespOk);
    ASSERT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_TRUE(game->buffs().eotKeywordsOf(0, bear->getId()).contains("Haste"));
    game->turn().setActivePlayer(1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    ASSERT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().first(), bear);
    EXPECT_TRUE(game->buffs().getEotBuffs().isEmpty());
    // The turn after, nothing moves again.
    game->turn().setActivePlayer(2);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(GainControlTest, AnEndOfCombatStealGivesTheCardBackWhenTheCombatPhaseEnds)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    game->turn().setActivePhase(4); // beginning of combat
    ASSERT_EQ(castAt(players[0], "Test Combat Loan", bear), Response::RespOk);
    ASSERT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    game->turn().setActivePhase(8); // still the combat phase: the permanent stays
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    game->turn().setActivePhase(9); // second main: the combat phase is over
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    ASSERT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().first(), bear);
}

TEST_F(GainControlTest, AnEndOfCombatStealStillEndsWithTheTurnWhenCombatWasNeverLeft)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Combat Loan", bear), Response::RespOk);
    ASSERT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    game->turn().setActivePlayer(1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(GainControlTest, AnUntilYourNextTurnEndStealIsKeptThroughTheCastersNextTurnAndUndoDropsIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    game->turn().setActivePlayer(0); // the caster's turn is under way
    ASSERT_EQ(castAt(players[0], "Test Lease", bear), Response::RespOk);
    auto mine = [&] { return players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(); };
    ASSERT_EQ(mine(), 1);
    game->turn().setActivePlayer(1); // the end of the caster's own turn: not yet
    EXPECT_EQ(mine(), 1);
    game->turn().setActivePlayer(0); // the end of the opponent's turn; the caster's next turn begins
    EXPECT_EQ(mine(), 1);
    game->turn().setActivePlayer(1); // the end of the caster's next turn: back
    EXPECT_EQ(mine(), 0);
    ASSERT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().first(), bear);
}

TEST_F(GainControlTest, UndoOfAnUntilYourNextTurnEndStealGivesTheCardBackAndNothingIsDueLater)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    game->turn().setActivePlayer(0); // the caster's turn is under way
    ASSERT_EQ(castAt(players[0], "Test Lease", bear), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    game->turn().setActivePlayer(1);
    game->turn().setActivePlayer(0);
    game->turn().setActivePlayer(1);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(GainControlTest, UndoOfATempStealRestoresTappedStateAndDropsTheReturn)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    bear->setTapped(true);
    ASSERT_EQ(castAt(players[0], "Test Threaten", bear), Response::RespOk);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_TRUE(game->buffs().getEotBuffs().isEmpty());
    // The undone return must not fire and move the card again.
    game->turn().setActivePlayer(1);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
}

TEST_F(GainControlTest, ACardThatLeftIsPrunedAndUndoIsRefused)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Borrow", bear), Response::RespOk);
    // The taker puts it into their own graveyard by hand: undo is refused, and the turn end brings nothing back.
    Server_CardZone *table = players[0]->getZones().value(ZoneNames::TABLE);
    CardToMove move;
    move.set_card_id(bear->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[0]->moveCard(ges, table, {&move}, players[0]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    EXPECT_EQ(undoResolve(players[0]), Response::RespContextError);
    game->turn().setActivePlayer(1);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    // CR 400.3: the stolen bear goes to its owner's graveyard, not the taker's.
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 1); // the spell
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::GRAVE)->getCards().size(), 1); // the bear
}

TEST_F(GainControlTest, StealingTwiceInATurnReturnsTheCardToTheFirstController)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Borrow", bear), Response::RespOk);
    ASSERT_EQ(castAt(players[2], "Test Borrow", bear), Response::RespOk);
    EXPECT_EQ(players[2]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    game->turn().setActivePlayer(1);
    EXPECT_EQ(players[2]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(GainControlTest, UnsupportedShapesStayManual)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(castAt(players[0], "Test Aura Steal", bear), Response::RespContextError); // LeavesPlay duration
    EXPECT_EQ(castAt(players[0], "Test Giver", bear), Response::RespContextError);      // no player was targeted
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
}

TEST_F(GainControlTest, ADefinedTargetedStealTakesTheEarlierLinksTargetAndUndoGivesItBack)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Chain Steal", bear), Response::RespOk);
    ASSERT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().first(), bear);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(GainControlTest, AnExchangeSwapsTwoCreaturesAndUndoSwapsThemBack)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAtTwo(players[0], "Test Swap", mine, theirs), Response::RespOk);
    Server_CardZone *t0 = players[0]->getZones().value(ZoneNames::TABLE);
    Server_CardZone *t1 = players[1]->getZones().value(ZoneNames::TABLE);
    ASSERT_EQ(t0->getCards().size(), 1);
    ASSERT_EQ(t1->getCards().size(), 1);
    EXPECT_EQ(t0->getCards().first(), theirs);
    EXPECT_EQ(t1->getCards().first(), mine);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(t0->getCards().size(), 1);
    ASSERT_EQ(t1->getCards().size(), 1);
    EXPECT_EQ(t0->getCards().first(), mine);
    EXPECT_EQ(t1->getCards().first(), theirs);
}

TEST_F(GainControlTest, AnExchangeOfAnAttachedPermanentStillSwapsAndUndoSwapsBack)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *rock = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(attachTo(players[1], rock, theirs), Response::RespOk);
    // An attached permanent (a creature attached by hand, standing in for an Aura) is exchanged for the other player's
    // creature.
    ASSERT_EQ(castAtTwo(players[0], "Test Swap", mine, rock), Response::RespOk);
    Server_CardZone *t0 = players[0]->getZones().value(ZoneNames::TABLE);
    Server_CardZone *t1 = players[1]->getZones().value(ZoneNames::TABLE);
    EXPECT_TRUE(t0->getCards().contains(rock));
    EXPECT_TRUE(t1->getCards().contains(mine));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(t0->getCards().contains(mine));
    EXPECT_TRUE(t1->getCards().contains(rock));
}

TEST_F(GainControlTest, AnExchangeOfAHostWithAttachmentsCanBeUndone)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *rock = put(players[1], "Test Rock", ZoneNames::TABLE);
    ASSERT_EQ(attachTo(players[1], rock, theirs), Response::RespOk);
    ASSERT_EQ(castAtTwo(players[0], "Test Swap", mine, theirs), Response::RespOk);
    Server_CardZone *t0 = players[0]->getZones().value(ZoneNames::TABLE);
    EXPECT_TRUE(t0->getCards().contains(theirs));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(t0->getCards().contains(mine));
    EXPECT_TRUE(players[1]->getZones().value(ZoneNames::TABLE)->getCards().contains(theirs));
}

TEST_F(GainControlTest, AnExchangeOfTwoCreaturesOfOneControllerDoesNothing)
{
    startGame();
    Server_Card *a = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *b = put(players[1], "Test Bear", ZoneNames::TABLE);
    (void)castAtTwo(players[0], "Test Swap", a, b);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 0);
}

TEST_F(GainControlTest, AnExchangeWithATargetThatLeftDoesNothing)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *onStack = put(players[0], "Test Swap", ZoneNames::STACK);
    (void)arrow(players[0], onStack, mine);
    (void)arrow(players[0], onStack, theirs);
    Server_CardZone *t1 = players[1]->getZones().value(ZoneNames::TABLE);
    CardToMove move;
    move.set_card_id(theirs->getId());
    GameEventStorage ges;
    ASSERT_EQ(players[1]->moveCard(ges, t1, {&move}, players[1]->getZones().value(ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    (void)resolve(players[0], onStack);
    ASSERT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(players[0]->getZones().value(ZoneNames::TABLE)->getCards().first(), mine);
    EXPECT_EQ(t1->getCards().size(), 0);
}

/// GAINCONTROL-DURATION: an activated GainControl that lasts while its source stays.
class GainControlDurationTest : public GainControlTest
{
protected:
    /// Activates ability 0 of @p source aimed at @p target and resolves it.
    Response::ResponseCode activateAt(Server_Player *player, Server_Card *source, Server_Card *target)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(source->getId());
        cmd.set_ability_index(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const Response::ResponseCode code = player->cmdActivateAbility(cmd, rc, ges);
        if (code != Response::RespOk) {
            return code;
        }
        Server_Card *token = player->getZones().value(ZoneNames::STACK)->getCards().last();
        (void)arrow(player, token, target);
        return resolve(player, token);
    }

    /// A client's Command_MoveCard of one card, so the statics recompute that follows every command runs.
    static void moveByCommand(Server_Player *player, Server_Card *card, const char *to)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(to);
        cmd->set_x(0);
        cmd->set_y(0);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    static void setTappedByCommand(Server_Player *player, Server_Card *card, bool tapped)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    static int tableSize(Server_Player *player)
    {
        return player->getZones().value(ZoneNames::TABLE)->getCards().size();
    }
};

} // namespace

TEST_F(GainControlDurationTest, ADefinedSelfIsGivenToTheTargetedOpponentAndUndoGivesItBack)
{
    startGame();
    Server_Card *jinx = put(players[0], "Test Jinx", ZoneNames::TABLE);
    Command_ActivateAbility activate;
    activate.set_card_id(jinx->getId());
    activate.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(activate, rc, ges), Response::RespOk);
    Server_Card *token = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    Command_CreateArrow cmd;
    cmd.set_start_player_id(players[0]->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(token->getId());
    cmd.set_target_player_id(players[2]->getPlayerId());
    ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    ASSERT_EQ(resolve(players[0], token), Response::RespOk);
    EXPECT_EQ(tableSize(players[0]), 0);
    ASSERT_EQ(tableSize(players[2]), 1);
    EXPECT_EQ(players[2]->getZones().value(ZoneNames::TABLE)->getCards().first(), jinx);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tableSize(players[0]), 1);
    EXPECT_EQ(tableSize(players[2]), 0);
}

TEST_F(GainControlDurationTest, TheCardGoesBackWhenTheSourceLeavesTheBattlefield)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aladdin = put(players[0], "Test Aladdin", ZoneNames::TABLE);
    ASSERT_EQ(activateAt(players[0], aladdin, bear), Response::RespOk);
    ASSERT_EQ(tableSize(players[0]), 2);
    EXPECT_EQ(tableSize(players[1]), 0);
    // Not tied to the turn: two turn ends later it is still taken.
    game->turn().setActivePlayer(1);
    game->turn().setActivePlayer(2);
    EXPECT_EQ(tableSize(players[1]), 0);
    // A reconnecting client changes nothing server side.
    ResponseContainer joined(1);
    game->createGameJoinedEvent(players[0], joined, true);
    EXPECT_EQ(tableSize(players[1]), 0);
    moveByCommand(players[0], aladdin, ZoneNames::GRAVE);
    EXPECT_EQ(tableSize(players[0]), 0);
    ASSERT_EQ(tableSize(players[1]), 1);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().first(), bear);
    // It does not come back twice, and the finished effect is gone for good.
    moveByCommand(players[1], bear, ZoneNames::HAND);
    EXPECT_EQ(tableSize(players[1]), 0);
}

TEST_F(GainControlDurationTest, UndoDropsTheEffectAndASecondUndoStepKeepsItWorking)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aladdin = put(players[0], "Test Aladdin", ZoneNames::TABLE);
    ASSERT_EQ(activateAt(players[0], aladdin, bear), Response::RespOk);
    ResponseContainer joined(1);
    game->createGameJoinedEvent(players[0], joined, true);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(tableSize(players[1]), 1);
    // The undone effect must not fire later.
    moveByCommand(players[0], aladdin, ZoneNames::GRAVE);
    EXPECT_EQ(tableSize(players[1]), 1);
    EXPECT_EQ(tableSize(players[0]), 0);
}

TEST_F(GainControlDurationTest, TheSourceChangingControllerEndsALoseControlEffect)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aladdin = put(players[0], "Test Aladdin", ZoneNames::TABLE);
    ASSERT_EQ(activateAt(players[0], aladdin, bear), Response::RespOk);
    // Another player takes Aladdin for good: the effect ends, the bear goes back, Aladdin stays stolen.
    ASSERT_EQ(castAt(players[2], "Test Steal", aladdin), Response::RespOk);
    GameEventStorage after; // the statics recompute a client's resolve command ends with
    game->recomputeStatics(after);
    EXPECT_EQ(tableSize(players[1]), 1);
    EXPECT_EQ(tableSize(players[0]), 0);
    EXPECT_EQ(tableSize(players[2]), 1);
}

TEST_F(GainControlDurationTest, AnUntapConditionEndsTheEffectWhenTheSourceUntaps)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *oldman = put(players[0], "Test Old Man", ZoneNames::TABLE);
    oldman->setTapped(true); // the ability's {T} cost, which the player pays
    ASSERT_EQ(activateAt(players[0], oldman, bear), Response::RespOk);
    ASSERT_EQ(tableSize(players[0]), 2);
    EXPECT_EQ(tableSize(players[1]), 0);
    setTappedByCommand(players[0], oldman, false);
    EXPECT_EQ(tableSize(players[0]), 1);
    ASSERT_EQ(tableSize(players[1]), 1);
}

TEST_F(GainControlDurationTest, AnUntapConditionAlreadyUnmetAtResolutionDoesNothing)
{
    // CR 611.2b: "for as long as ... remains tapped" with the source untapped when the effect would begin.
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *oldman = put(players[0], "Test Old Man", ZoneNames::TABLE);
    ASSERT_FALSE(oldman->getTapped());
    ASSERT_EQ(activateAt(players[0], oldman, bear), Response::RespOk);
    EXPECT_EQ(tableSize(players[0]), 1);
    ASSERT_EQ(tableSize(players[1]), 1);
    // Nothing lingers: tapping and untapping the source later moves nothing.
    setTappedByCommand(players[0], oldman, true);
    setTappedByCommand(players[0], oldman, false);
    EXPECT_EQ(tableSize(players[0]), 1);
    EXPECT_EQ(tableSize(players[1]), 1);
}

TEST_F(GainControlDurationTest, ASourceThatChangedHandsBeforeResolutionDoesNothing)
{
    // CR 611.2b: "for as long as you control" when the ability's controller no longer controls the source.
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aladdin = put(players[0], "Test Aladdin", ZoneNames::TABLE);
    Command_ActivateAbility cmd;
    cmd.set_card_id(aladdin->getId());
    cmd.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
    Server_Card *token = players[0]->getZones().value(ZoneNames::STACK)->getCards().last();
    (void)arrow(players[0], token, bear);
    // In response another player takes Aladdin for good.
    ASSERT_EQ(castAt(players[2], "Test Steal", aladdin), Response::RespOk);
    ASSERT_EQ(tableSize(players[2]), 1);
    ASSERT_EQ(resolve(players[0], token), Response::RespOk);
    EXPECT_EQ(tableSize(players[1]), 1);
    EXPECT_EQ(tableSize(players[0]), 0);
    // Nothing lingers: Aladdin leaving later moves nothing.
    moveByCommand(players[2], aladdin, ZoneNames::GRAVE);
    EXPECT_EQ(tableSize(players[1]), 1);
}

TEST_F(GainControlDurationTest, ALaterPermanentStealWinsAndItsUndoBringsTheEffectBack)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aladdin = put(players[0], "Test Aladdin", ZoneNames::TABLE);
    ASSERT_EQ(activateAt(players[0], aladdin, bear), Response::RespOk);
    ASSERT_EQ(castAt(players[2], "Test Steal", bear), Response::RespOk);
    ASSERT_EQ(tableSize(players[2]), 1);
    // Aladdin leaving no longer matters: the permanent steal came later.
    ASSERT_EQ(undoResolve(players[2]), Response::RespOk);
    ASSERT_EQ(tableSize(players[0]), 2);
    moveByCommand(players[0], aladdin, ZoneNames::GRAVE);
    EXPECT_EQ(tableSize(players[1]), 1);
    EXPECT_EQ(tableSize(players[0]), 0);
}

TEST_F(GainControlDurationTest, StackedEffectsEndingOldestFirstReturnTheCardToItsOwner)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *first = put(players[0], "Test Aladdin", ZoneNames::TABLE);
    Server_Card *second = put(players[2], "Test Aladdin", ZoneNames::TABLE);
    ASSERT_EQ(activateAt(players[0], first, bear), Response::RespOk);
    ASSERT_EQ(activateAt(players[2], second, bear), Response::RespOk);
    ASSERT_EQ(tableSize(players[2]), 2);
    // CR 613.7: the earlier effect ends; the later one still holds the card.
    moveByCommand(players[0], first, ZoneNames::GRAVE);
    EXPECT_EQ(tableSize(players[2]), 2);
    // The later one ends: nothing is left, so the card goes home, not to the first taker.
    moveByCommand(players[2], second, ZoneNames::GRAVE);
    EXPECT_EQ(tableSize(players[0]), 0);
    EXPECT_EQ(tableSize(players[2]), 0);
    ASSERT_EQ(tableSize(players[1]), 1);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().first(), bear);
}

TEST_F(GainControlDurationTest, StackedEffectsEndingNewestFirstHandTheCardBackToTheOlderEffect)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *first = put(players[0], "Test Aladdin", ZoneNames::TABLE);
    Server_Card *second = put(players[2], "Test Aladdin", ZoneNames::TABLE);
    ASSERT_EQ(activateAt(players[0], first, bear), Response::RespOk);
    ASSERT_EQ(activateAt(players[2], second, bear), Response::RespOk);
    moveByCommand(players[2], second, ZoneNames::GRAVE);
    // The older effect is still running, so it controls the card again.
    EXPECT_EQ(tableSize(players[2]), 0);
    EXPECT_EQ(tableSize(players[0]), 2);
    EXPECT_EQ(tableSize(players[1]), 0);
    // And it still ends with its source.
    moveByCommand(players[0], first, ZoneNames::GRAVE);
    EXPECT_EQ(tableSize(players[0]), 0);
    EXPECT_EQ(tableSize(players[1]), 1);
}

TEST_F(GainControlDurationTest, ATemporaryStealOfATakenPermanentStaysManual)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *aladdin = put(players[0], "Test Aladdin", ZoneNames::TABLE);
    ASSERT_EQ(activateAt(players[0], aladdin, bear), Response::RespOk);
    EXPECT_EQ(castAt(players[2], "Test Borrow", bear), Response::RespContextError);
    EXPECT_EQ(tableSize(players[0]), 2);
}

TEST_F(GainControlDurationTest, AControlSpellWithNoSourcePermanentStaysManual)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    EXPECT_EQ(castAt(players[0], "Test Aura Steal", bear), Response::RespContextError);
    EXPECT_EQ(tableSize(players[1]), 1);
}

TEST_F(GainControlDurationTest, TheNewControllerIsThePlayerAnEarlierLinkTargeted)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Wrong Turn", ZoneNames::STACK);
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        cmd.set_target_player_id(players[1]->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(tableSize(players[0]), 0);
    ASSERT_EQ(tableSize(players[1]), 1);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().first(), bear);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tableSize(players[0]), 1);
    EXPECT_EQ(tableSize(players[1]), 0);
}

TEST_F(GainControlDurationTest, RealAladdinTakesAnArtifactUntilItLeavesAndUndoGivesItBack)
{
    if (realScript("a/aladdin.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *rock = put(players[1], "Test Rock", ZoneNames::TABLE);
    Server_Card *aladdin = put(players[0], "Aladdin", ZoneNames::TABLE);
    ASSERT_NE(aladdin, nullptr);
    ASSERT_EQ(activateAt(players[0], aladdin, rock), Response::RespOk);
    ASSERT_EQ(tableSize(players[0]), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(tableSize(players[1]), 1);
    ASSERT_EQ(activateAt(players[0], aladdin, rock), Response::RespOk);
    ASSERT_EQ(tableSize(players[0]), 2);
    moveByCommand(players[0], aladdin, ZoneNames::GRAVE);
    EXPECT_EQ(tableSize(players[0]), 0);
    ASSERT_EQ(tableSize(players[1]), 1);
    EXPECT_EQ(players[1]->getZones().value(ZoneNames::TABLE)->getCards().first(), rock);
}

TEST_F(GainControlDurationTest, RealWrongTurnGivesTheCreatureToTheTargetedOpponent)
{
    if (realScript("w/wrong_turn.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Wrong Turn", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    Command_CreateArrow cmd;
    cmd.set_start_player_id(players[0]->getPlayerId());
    cmd.set_start_zone(ZoneNames::STACK);
    cmd.set_start_card_id(spell->getId());
    cmd.set_target_player_id(players[2]->getPlayerId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
    EXPECT_EQ(tableSize(players[0]), 0);
    ASSERT_EQ(tableSize(players[2]), 1);
    EXPECT_EQ(players[2]->getZones().value(ZoneNames::TABLE)->getCards().first(), bear);
}

// #4501: the examples from the issue. A control change records the id the card had, and undo gives it back with the
// stale "Owner: <name>" note dropped.
TEST_F(GainControlTest, WrongTurnUndoRestoresIdAndDropsOwnerNote)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    const int originalId = bear->getId();
    Server_Card *wrong = put(players[0], "Test Wrong Turn", ZoneNames::STACK);
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(players[0]->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(wrong->getId());
        cmd.set_target_player_id(players[2]->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
    }
    ASSERT_EQ(arrow(players[0], wrong, bear), Response::RespOk);
    ASSERT_EQ(resolve(players[0], wrong), Response::RespOk);
    ASSERT_EQ(bear->getZone()->getPlayer(), players[2]);
    ASSERT_TRUE(bear->getAnnotation().contains(QStringLiteral("Owner: A"))) << bear->getAnnotation().toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getZone(), players[0]->getZones().value(ZoneNames::TABLE));
    EXPECT_EQ(bear->getId(), originalId);
    EXPECT_TRUE(bear->getAnnotation().isEmpty()) << bear->getAnnotation().toStdString();
}

TEST_F(GainControlTest, ExchangeUndoRestoresBothIdsAndDropsOwnerNotes)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    mine->setAnnotation("keep this note");
    const int mineId = mine->getId();
    const int theirsId = theirs->getId();
    ASSERT_EQ(castAtTwo(players[0], "Test Swap", mine, theirs), Response::RespOk);
    ASSERT_EQ(theirs->getZone()->getPlayer(), players[0]);
    ASSERT_EQ(mine->getZone()->getPlayer(), players[1]);
    ASSERT_TRUE(theirs->getAnnotation().contains(QStringLiteral("Owner: B")));
    ASSERT_TRUE(mine->getAnnotation().contains(QStringLiteral("Owner: A")));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(mine->getZone()->getPlayer(), players[0]);
    EXPECT_EQ(theirs->getZone()->getPlayer(), players[1]);
    EXPECT_EQ(mine->getId(), mineId);
    EXPECT_EQ(theirs->getId(), theirsId);
    EXPECT_EQ(mine->getAnnotation(), QStringLiteral("keep this note"));
    EXPECT_TRUE(theirs->getAnnotation().isEmpty()) << theirs->getAnnotation().toStdString();
}

TEST_F(GainControlTest, ThreatenReturnAtEndOfTurnRestoresIdAndDropsOwnerNote)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    const int originalId = bear->getId();
    ASSERT_EQ(castAt(players[0], "Test Threaten", bear), Response::RespOk);
    ASSERT_EQ(bear->getZone()->getPlayer(), players[0]);
    ASSERT_TRUE(bear->getAnnotation().contains(QStringLiteral("Owner: B")));
    game->turn().setActivePlayer(1);
    ASSERT_EQ(bear->getZone()->getPlayer(), players[1]);
    EXPECT_EQ(bear->getId(), originalId);
    EXPECT_TRUE(bear->getAnnotation().isEmpty()) << bear->getAnnotation().toStdString();
}

TEST_F(GainControlTest, OwnerNoteCleanupKeepsTheOtherAnnotationLines)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    bear->setAnnotation(QStringLiteral("first note\nsecond note"));
    const int originalId = bear->getId();
    ASSERT_EQ(castAt(players[0], "Test Threaten", bear), Response::RespOk);
    ASSERT_EQ(bear->getAnnotation(), QStringLiteral("Owner: B\n\nfirst note\nsecond note"));
    game->turn().setActivePlayer(1);
    ASSERT_EQ(bear->getZone()->getPlayer(), players[1]);
    EXPECT_EQ(bear->getId(), originalId);
    EXPECT_EQ(bear->getAnnotation(), QStringLiteral("first note\nsecond note"));
}

TEST_F(GainControlTest, ReturningCardTakesANewIdWhenItsOldIdIsTaken)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    const int originalId = bear->getId();
    ASSERT_EQ(castAt(players[0], "Test Steal", bear), Response::RespOk);
    ASSERT_EQ(bear->getZone()->getPlayer(), players[0]);
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(other, nullptr);
    other->setId(originalId);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    ASSERT_EQ(bear->getZone()->getPlayer(), players[1]);
    EXPECT_NE(bear->getId(), originalId);
    EXPECT_NE(bear->getId(), other->getId());
    EXPECT_TRUE(bear->getAnnotation().isEmpty()) << bear->getAnnotation().toStdString();
}

TEST_F(GainControlDurationTest, EveryControlChangeHandlerStepGivesBackTheIdAndDropsTheOwnerNoteAfterUndo)
{
    enum class Step
    {
        Permanent,
        Temporary,
        Exchange,
        WrongTurn,
        Mass,
        DefinedTarget,
        WhileSource,
    };
    struct Expected
    {
        Server_Card *card;
        Server_Player *owner;
        int id;
    };
    const QList<Step> steps = {Step::Permanent, Step::Temporary,     Step::Exchange,   Step::WrongTurn,
                               Step::Mass,      Step::DefinedTarget, Step::WhileSource};
    for (Step step : steps) {
        const char *label = "";
        if (game) {
            delete game;
            game = nullptr;
        }
        startGame();
        QList<Expected> expected;
        switch (step) {
            case Step::Permanent:
            case Step::Temporary: {
                label = step == Step::Permanent ? "permanent steal" : "until end of turn";
                Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
                ASSERT_NE(bear, nullptr);
                const int id = bear->getId();
                ASSERT_EQ(castAt(players[0], step == Step::Permanent ? "Test Steal" : "Test Threaten", bear),
                          Response::RespOk);
                ASSERT_EQ(bear->getZone()->getPlayer(), players[0]);
                ASSERT_TRUE(bear->getAnnotation().contains(QStringLiteral("Owner: B")));
                expected.append({bear, players[1], id});
                break;
            }
            case Step::Exchange: {
                label = "exchange";
                Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
                Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
                ASSERT_NE(mine, nullptr);
                ASSERT_NE(theirs, nullptr);
                const int mineId = mine->getId();
                const int theirsId = theirs->getId();
                ASSERT_EQ(castAtTwo(players[0], "Test Swap", mine, theirs), Response::RespOk);
                ASSERT_TRUE(theirs->getAnnotation().contains(QStringLiteral("Owner: B")));
                ASSERT_TRUE(mine->getAnnotation().contains(QStringLiteral("Owner: A")));
                expected.append({mine, players[0], mineId});
                expected.append({theirs, players[1], theirsId});
                break;
            }
            case Step::WrongTurn: {
                label = "wrong turn";
                Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
                ASSERT_NE(bear, nullptr);
                const int id = bear->getId();
                Server_Card *spell = put(players[0], "Test Wrong Turn", ZoneNames::STACK);
                ASSERT_NE(spell, nullptr);
                Command_CreateArrow cmd;
                cmd.set_start_player_id(players[0]->getPlayerId());
                cmd.set_start_zone(ZoneNames::STACK);
                cmd.set_start_card_id(spell->getId());
                cmd.set_target_player_id(players[2]->getPlayerId());
                ResponseContainer rc(0);
                GameEventStorage ges;
                ASSERT_EQ(players[0]->cmdCreateArrow(cmd, rc, ges), Response::RespOk);
                ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
                ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
                ASSERT_EQ(bear->getZone()->getPlayer(), players[2]);
                ASSERT_TRUE(bear->getAnnotation().contains(QStringLiteral("Owner: A")));
                expected.append({bear, players[0], id});
                break;
            }
            case Step::Mass: {
                label = "mass take";
                Server_Card *bearB = put(players[1], "Test Bear", ZoneNames::TABLE);
                Server_Card *bearC = put(players[2], "Test Bear", ZoneNames::TABLE);
                ASSERT_NE(bearB, nullptr);
                ASSERT_NE(bearC, nullptr);
                const int idB = bearB->getId();
                const int idC = bearC->getId();
                Server_Card *spell = put(players[0], "Test Mass Borrow", ZoneNames::STACK);
                ASSERT_EQ(resolve(players[0], spell), Response::RespOk);
                ASSERT_EQ(bearB->getZone()->getPlayer(), players[0]);
                ASSERT_EQ(bearC->getZone()->getPlayer(), players[0]);
                ASSERT_TRUE(bearB->getAnnotation().contains(QStringLiteral("Owner: B")));
                ASSERT_TRUE(bearC->getAnnotation().contains(QStringLiteral("Owner: C")));
                expected.append({bearB, players[1], idB});
                expected.append({bearC, players[2], idC});
                break;
            }
            case Step::DefinedTarget: {
                label = "defined target";
                Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
                ASSERT_NE(bear, nullptr);
                const int id = bear->getId();
                ASSERT_EQ(castAt(players[0], "Test Chain Steal", bear), Response::RespOk);
                ASSERT_EQ(bear->getZone()->getPlayer(), players[0]);
                ASSERT_TRUE(bear->getAnnotation().contains(QStringLiteral("Owner: B")));
                expected.append({bear, players[1], id});
                break;
            }
            case Step::WhileSource: {
                label = "while source";
                Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
                Server_Card *aladdin = put(players[0], "Test Aladdin", ZoneNames::TABLE);
                ASSERT_NE(bear, nullptr);
                ASSERT_NE(aladdin, nullptr);
                const int id = bear->getId();
                ASSERT_EQ(activateAt(players[0], aladdin, bear), Response::RespOk);
                ASSERT_EQ(bear->getZone()->getPlayer(), players[0]);
                ASSERT_TRUE(bear->getAnnotation().contains(QStringLiteral("Owner: B")));
                expected.append({bear, players[1], id});
                break;
            }
        }
        SCOPED_TRACE(label);
        ASSERT_FALSE(expected.isEmpty());
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        for (const Expected &each : expected) {
            EXPECT_EQ(each.card->getZone(), each.owner->getZones().value(ZoneNames::TABLE));
            EXPECT_EQ(each.card->getId(), each.id);
            EXPECT_FALSE(each.card->getAnnotation().contains(QStringLiteral("Owner:")))
                << each.card->getAnnotation().toStdString();
        }
    }
}

namespace
{

// #4867: a step planned for a permanent follows it to its new controller's battlefield.
class CounterAfterControlTest : public GainControlTest
{
protected:
    static int plusCounters(const Server_Card *card)
    {
        const int id = card->counterIdForType(QStringLiteral("P1P1"));
        return id < 0 ? 0 : card->getCounter(id);
    }

    /// Casts @p name at @p target and returns the players named by the card counter events about @p target.
    QList<int> counterEventPlayers(const QString &name, Server_Card *target)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        EXPECT_EQ(arrow(players[0], spell, target), Response::RespOk);
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk);
        QList<int> named;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_SetCardCounter::ext) &&
                event.GetExtension(Event_SetCardCounter::ext).card_id() == target->getId()) {
                named.append(event.player_id());
            }
        }
        return named;
    }

    void expectHeldBy(int index, const Server_Card *card)
    {
        ASSERT_NE(card->getZone(), nullptr);
        EXPECT_EQ(card->getZone()->getName(), QString(ZoneNames::TABLE));
        EXPECT_EQ(card->getZone()->getPlayer(), players[index]);
    }

    void stealWithCounterAndUndo(const QString &name)
    {
        startGame();
        put(players[0], "Test Rock", ZoneNames::TABLE); // the creature gets another card id on this battlefield
        Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
        EXPECT_EQ(counterEventPlayers(name, bear), QList<int>{players[0]->getPlayerId()});
        expectHeldBy(0, bear);
        EXPECT_EQ(plusCounters(bear), 1);
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        expectHeldBy(1, bear);
        EXPECT_EQ(plusCounters(bear), 0);
    }
};

} // namespace

TEST_F(CounterAfterControlTest, ACounterFollowsTheStolenCreatureAndUndoTakesItOffFirst)
{
    stealWithCounterAndUndo("Test Mutiny");
}

TEST_F(CounterAfterControlTest, RealMarkOfMutinyPutsItsCounter)
{
    if (realScript("m/mark_of_mutiny.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    stealWithCounterAndUndo("Mark of Mutiny");
}

TEST_F(CounterAfterControlTest, ACounterComesOffTheStolenCreature)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[1], "Test Mutiny", bear), Response::RespOk);
    ASSERT_EQ(plusCounters(bear), 1);
    EXPECT_EQ(counterEventPlayers("Test Drain", bear), QList<int>{players[0]->getPlayerId()});
    expectHeldBy(0, bear);
    EXPECT_EQ(plusCounters(bear), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    expectHeldBy(1, bear);
    EXPECT_EQ(plusCounters(bear), 1);
}

TEST_F(CounterAfterControlTest, AnUntapLinkUntapsTheStolenCreature)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    bear->setTapped(true);
    ASSERT_EQ(castAt(players[0], "Test Rouse", bear), Response::RespOk);
    expectHeldBy(0, bear);
    EXPECT_FALSE(bear->getTapped());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    expectHeldBy(1, bear);
    EXPECT_TRUE(bear->getTapped());
}

TEST_F(CounterAfterControlTest, ACreatureThatLeftAndCameBackGetsNoCounter)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    const RememberedObject planned = recordObject(bear);
    EXPECT_EQ(battlefieldHolder(planned), players[1]);
    ASSERT_EQ(castAt(players[0], "Test Steal", bear), Response::RespOk);
    EXPECT_EQ(battlefieldHolder(planned), players[0]);

    const auto moveBear = [&](const char *from, const char *to) {
        CardToMove move;
        move.set_card_id(bear->getId());
        GameEventStorage ges;
        Server_Player *holder = qobject_cast<Server_Player *>(bear->getZone()->getPlayer());
        ASSERT_EQ(holder->moveCard(ges, holder->getZones().value(from), {&move}, holder->getZones().value(to), 0, 0),
                  Response::RespOk);
    };
    moveBear(ZoneNames::TABLE, ZoneNames::EXILE);
    EXPECT_EQ(battlefieldHolder(planned), nullptr);
    moveBear(ZoneNames::EXILE, ZoneNames::TABLE);
    ASSERT_EQ(bear->getZone()->getName(), QString(ZoneNames::TABLE));
    EXPECT_EQ(battlefieldHolder(planned), nullptr); // it came back as a new object (CR 400.7)

    // The planner refuses a counter on a creature it knows will have left, so the step is run directly.
    resolvearms::Step step{stepkind::NamedCounter, {}, 1};
    step.card = bear;
    step.controller = players[0];
    step.subject = planned;
    step.counterType = QStringLiteral("P1P1");
    const QSet<const Server_Card *> killed;
    Server_Game *const runGame = players[0]->getGame();
    GameEventStorage ges;
    ResolveRecord record;
    Server_Player *const caster = players[0];
    Server_Card *const noCard = nullptr;
    const QList<Server_Player *> everyone = {players[0], players[1], players[2]};
    const bool pausing = false;
    const QList<Server_Card *> damageOrder;
    QMap<const Server_Card *, int> dealt;
    QList<Event_GameLogNotice> notices;
    QHash<const Server_Card *, resolvepause::SavedCardRef> remaps;
    QHash<int, QList<Server_Card *>> tokenGroups;
    const std::shared_ptr<std::function<void(const resolvearms::Step &)>> leaveRunner;
    resolvearms::StepRun run{killed,         runGame,  ges,         record,  caster,      noCard,
                             server.library, everyone, noCard,      pausing, damageOrder, dealt,
                             notices,        remaps,   tokenGroups, {},      leaveRunner};
    step.op->execute(step, run);
    EXPECT_EQ(plusCounters(bear), 0);
    EXPECT_TRUE(record.steps.isEmpty());
    step.subject = recordObject(bear); // the same step planned for the new object does put it
    step.controller = players[0];
    step.op->execute(step, run);
    EXPECT_EQ(plusCounters(bear), 1);
}

TEST_F(CounterAfterControlTest, ACreatureTheResolveBringsBackGetsItsCounterAndTap)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    for (const char *name : {"Test Flicker All", "Test Flicker Tap"}) {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        Command_ResolveCard cmd;
        cmd.set_card_id(spell->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdResolveCard(cmd, rc, ges), Response::RespOk) << name;
        expectHeldBy(0, bear);
        if (spell->getName() == QLatin1String("Test Flicker All")) {
            EXPECT_EQ(plusCounters(bear), 1);
        } else {
            EXPECT_TRUE(bear->getTapped());
        }
    }
}

namespace
{

// #4877: a pump planned for a permanent follows it to its new controller's battlefield.
class PumpAfterControlTest : public CounterAfterControlTest
{
protected:
    /// Whether @p card has +2/+0 and haste where it is now.
    void expectPumped(const Server_Card *card)
    {
        const int playerId = card->getZone()->getPlayer()->getPlayerId();
        int power = 0;
        int toughness = 0;
        game->buffs().eotDeltaOf(playerId, card->getId(), power, toughness);
        EXPECT_EQ(power, 2);
        EXPECT_EQ(toughness, 0);
        EXPECT_TRUE(game->buffs().eotKeywordsOf(playerId, card->getId()).contains("Haste"));
    }

    void stealWithPumpAndUndo(const QString &name)
    {
        startGame();
        put(players[0], "Test Rock", ZoneNames::TABLE); // the creature gets another card id on this battlefield
        Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
        bear->setTapped(true);
        ASSERT_EQ(castAt(players[0], name, bear), Response::RespOk);
        expectHeldBy(0, bear);
        EXPECT_FALSE(bear->getTapped());
        expectPumped(bear);
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        expectHeldBy(1, bear);
        EXPECT_TRUE(bear->getTapped());
        EXPECT_TRUE(game->buffs().getEotBuffs().isEmpty());
    }
};

} // namespace

TEST_F(PumpAfterControlTest, APumpFollowsTheStolenCreatureAndUndoTakesItOffFirst)
{
    stealWithPumpAndUndo("Test Instinct");
}

TEST_F(PumpAfterControlTest, RealTraitorousInstinctPumpsTheCreature)
{
    if (realScript("t/traitorous_instinct.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    stealWithPumpAndUndo("Traitorous Instinct");
}

TEST_F(PumpAfterControlTest, TheEndStepDutyIsOnTheStolenCreature)
{
    startGame();
    put(players[0], "Test Rock", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Doomed Loan", bear), Response::RespOk);
    expectHeldBy(0, bear);
    ASSERT_EQ(game->getEndStepDuties().size(), 1);
    EXPECT_EQ(game->getEndStepDuties().first().playerId, players[0]->getPlayerId());
    EXPECT_EQ(game->getEndStepDuties().first().cardId, bear->getId());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    expectHeldBy(1, bear);
    EXPECT_TRUE(game->getEndStepDuties().isEmpty());
}

TEST_F(PumpAfterControlTest, TheUntapMarkIsOnTheStolenCreature)
{
    startGame();
    put(players[0], "Test Rock", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Cold Loan", bear), Response::RespOk);
    expectHeldBy(0, bear);
    EXPECT_TRUE(bear->getDoesntUntap());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    expectHeldBy(1, bear);
    EXPECT_FALSE(bear->getDoesntUntap());
}

TEST_F(PumpAfterControlTest, ACreatureTheResolveBringsBackGetsItsPump)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Flicker Pump", ZoneNames::STACK)), Response::RespOk);
    expectHeldBy(0, bear);
    expectPumped(bear);
}

namespace
{

// #4877: a goad planned for a permanent follows it to its new controller's battlefield.
class GoadAfterControlTest : public CounterAfterControlTest
{
protected:
    /// Whether the one goad of the game is player 0's and on @p card where it is now.
    void expectGoaded(const Server_Card *card)
    {
        QList<EndOfTurnBuff> goads;
        for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
            if (buff.goadedBy >= 0) {
                goads.append(buff);
            }
        }
        ASSERT_EQ(goads.size(), 1);
        EXPECT_EQ(goads.first().goadedBy, players[0]->getPlayerId());
        EXPECT_EQ(goads.first().targetPlayerId, card->getZone()->getPlayer()->getPlayerId());
        EXPECT_EQ(goads.first().targetCardId, card->getId());
    }

    void stealWithGoadAndUndo(const QString &name)
    {
        startGame();
        put(players[0], "Test Rock", ZoneNames::TABLE); // the creature gets another card id on this battlefield
        Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
        ASSERT_EQ(castAt(players[0], name, bear), Response::RespOk);
        expectHeldBy(0, bear);
        expectGoaded(bear);
        ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
        expectHeldBy(1, bear);
        EXPECT_TRUE(game->buffs().getEotBuffs().isEmpty());
    }
};

// #4877: the same with damage.
class DamageAfterControlTest : public CounterAfterControlTest
{
};

} // namespace

TEST_F(GoadAfterControlTest, AGoadFollowsTheStolenCreatureAndUndoTakesItOffFirst)
{
    stealWithGoadAndUndo("Test Incite");
}

TEST_F(GoadAfterControlTest, RealBesmirchGoadsTheCreature)
{
    if (realScript("b/besmirch.txt").isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    stealWithGoadAndUndo("Besmirch");
}

TEST_F(GoadAfterControlTest, EndingAGoadFindsTheStolenCreature)
{
    startGame();
    put(players[0], "Test Rock", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    EndOfTurnBuff goad;
    goad.targetPlayerId = players[1]->getPlayerId();
    goad.targetCardId = bear->getId();
    goad.goadedBy = players[0]->getPlayerId();
    goad.duration = serverrules::Duration::permanent();
    effecthandlers::addBuffsRecordedByCaller(game, {goad});
    ASSERT_EQ(castAt(players[0], "Test Calm", bear), Response::RespOk);
    expectHeldBy(0, bear);
    EXPECT_TRUE(game->buffs().getEotBuffs().isEmpty());
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    expectHeldBy(1, bear);
    expectGoaded(bear);
}

TEST_F(GoadAfterControlTest, ACreatureTheResolveBringsBackIsGoaded)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Flicker Goad", ZoneNames::STACK)), Response::RespOk);
    expectHeldBy(0, bear);
    expectGoaded(bear);
}

TEST_F(DamageAfterControlTest, DamageIsMarkedOnTheStolenCreatureAndUndoTakesItOffFirst)
{
    startGame();
    put(players[0], "Test Rock", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Singe", bear), Response::RespOk);
    expectHeldBy(0, bear);
    EXPECT_EQ(bear->getDamage(), 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    expectHeldBy(1, bear);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(DamageAfterControlTest, LethalDamagePutsTheStolenCreatureIntoItsOwnersGraveyard)
{
    startGame();
    put(players[0], "Test Rock", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(castAt(players[0], "Test Scorch", bear), Response::RespOk);
    ASSERT_NE(bear->getZone(), nullptr);
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(bear->getZone()->getPlayer(), players[1]);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    expectHeldBy(1, bear);
    EXPECT_EQ(bear->getDamage(), 0);
}

TEST_F(DamageAfterControlTest, DamageTakesLoyaltyOffTheStolenPlaneswalker)
{
    startGame();
    put(players[0], "Test Rock", ZoneNames::TABLE);
    Server_Card *walker = put(players[1], "Test Walker", ZoneNames::TABLE);
    const int loyalty = walker->counterIdForType(QStringLiteral("LOYALTY"));
    walker->setCounter(loyalty, 4);
    ASSERT_EQ(castAt(players[0], "Test Singe", walker), Response::RespOk);
    expectHeldBy(0, walker);
    EXPECT_EQ(walker->getCounter(loyalty), 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    expectHeldBy(1, walker);
    EXPECT_EQ(walker->getCounter(loyalty), 4);
}

TEST_F(DamageAfterControlTest, ACreatureTheResolveBringsBackIsDamaged)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(resolve(players[0], put(players[0], "Test Flicker Damage", ZoneNames::STACK)), Response::RespOk);
    expectHeldBy(0, bear);
    EXPECT_EQ(bear->getDamage(), 1);
}
