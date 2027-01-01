/** @file alt_cost_test.cpp
 *  @brief Tests for ALT-COST: the payer says in Command_PayCost (alt_cost) that a spell is cast for its
 *         `Mode$ AlternativeCost` static; CostPayer checks the condition, then charges that cost instead of the mana
 * cost. The commander-gated free spells are read from real Forge scripts (FORGE_CARDSFOLDER; skipped when unset).
 *  @ingroup Tests
 */

// RNG_Abstract *rng is provided by movecard_rng.cpp (every grouped movecard test links it).
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_card_effects.h"
#include "game/server_cardzone.h"
#include "game/server_cast_options.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_effect_statics.h"
#include "game/server_game.h"
#include "game/server_mana.h"
#include "game/server_player.h"
#include "game/server_prompt.h"
#include "game/server_rules_capabilities.h"
#include "movecard_test_fixture.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QProcessEnvironment>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_card_support.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

namespace
{

using movecard_test::LowestRng;

using movecard_test::QuietUserInterface;

using movecard_test::ScriptedServer;

const char *kScripts[][2] = {
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"swamp", "Name:Swamp\nTypes:Basic Land Swamp\n"},
    {"plains", "Name:Plains\nTypes:Basic Land Plains\n"},
    // PayLife<X>: a made-up sorcery whose X is paid as life and read by the effect.
    {"deluge", "Name:Test Deluge\nManaCost:2 B\nTypes:Sorcery\nA:SP$ PumpAll | Cost$ 2 B PayLife<X> | ValidCards$ "
               "Creature | NumAtt$ -X | NumDef$ -X | SpellDescription$ All creatures get -X/-X until end of turn.\n"
               "SVar:X:Count$xPaid\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"scout", "Name:Test Scout\nManaCost:1 G\nTypes:Creature Scout\nPT:1/1\n"},
    {"life", "Name:Test Life\nManaCost:2 G\nTypes:Instant\nS:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ "
             "All | Cost$ PayLife<3> | IsPresent$ Forest.YouCtrl\nA:SP$ Draw | NumCards$ 1\n"},
    {"night", "Name:Test Night\nManaCost:2 U\nTypes:Instant\nS:Mode$ AlternativeCost | ValidSA$ Spell.Self | "
              "EffectZone$ All | Cost$ 0 | Condition$ NotPlayerTurn\nA:SP$ Draw | NumCards$ 1\n"},
    {"once", "Name:Test Once\nManaCost:1 G\nTypes:Instant\nS:Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ "
             "Card.Self | ValidPlayer$ You | Cost$ 0 | EffectZone$ All | CheckSVar$ X | SVarCompare$ EQ0\n"
             "SVar:X:Count$YouCastThisGame\nA:SP$ Draw | NumCards$ 1\n"},
    {"oddly", "Name:Test Odd\nManaCost:2 U\nTypes:Instant\nS:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ "
              "All | Cost$ 0 | Bogus$ Treasure\nA:SP$ Draw | NumCards$ 1\n"},
    {"rhox",
     "Name:Test Rhox\nManaCost:2 G G\nTypes:Instant\nS:Mode$ AlternativeCost | ValidSA$ Spell.Self | EffectZone$ "
     "All | Cost$ G | ManaRestriction$ Treasure\nA:SP$ Draw | NumCards$ 1\n"},
    {"blue", "Name:Test Blue Card\nManaCost:U\nTypes:Instant\nA:SP$ Draw | NumCards$ 1\n"},
    {"sacalt", "Name:Test Sac\nManaCost:2 R\nTypes:Instant\nS:Mode$ AlternativeCost | ValidSA$ Spell.Self | "
               "EffectZone$ All | Cost$ Sac<1/Creature> | Description$ x\nA:SP$ Draw | NumCards$ 1\n"},
    {"revpick", "Name:Test Reveal Pick\nManaCost:2 R\nTypes:Instant\nS:Mode$ AlternativeCost | ValidSA$ Spell.Self | "
                "EffectZone$ All | Cost$ Reveal<1/Creature> | Description$ x\nA:SP$ Draw | NumCards$ 1\n"},
    {"behpick", "Name:Test Behold Pick\nManaCost:2 R\nTypes:Instant\nS:Mode$ AlternativeCost | ValidSA$ Spell.Self | "
                "EffectZone$ All | Cost$ Behold<1/Creature> | Description$ x\nA:SP$ Draw | NumCards$ 1\n"},
    {"retalt", "Name:Test Return\nManaCost:2 R\nTypes:Instant\nS:Mode$ AlternativeCost | ValidSA$ Spell.Self | "
               "EffectZone$ All | Cost$ R Return<1/Creature> | Description$ x\nA:SP$ Draw | NumCards$ 1\n"},
    {"revealalt", "Name:Test Reveal Alt\nManaCost:2 R\nTypes:Instant\nS:Mode$ AlternativeCost | ValidSA$ Spell.Self | "
                  "EffectZone$ All | Cost$ Reveal<2/SameColor> | Description$ x\nA:SP$ Draw | NumCards$ 1\n"},
    {"kick", "Name:Test Kick\nManaCost:2 G\nTypes:Instant\nK:Kicker:1\nS:Mode$ AlternativeCost | ValidSA$ Spell.Self | "
             "EffectZone$ All | Cost$ G\nA:SP$ Draw | NumCards$ 1\n"},
    // ALT-COST-DESC: StackDescription$ is Forge's text for the stack, not a part of the cost.
    {"stackalt", "Name:Test Stack Alt\nManaCost:2 U\nTypes:Instant\nS:Mode$ AlternativeCost | ValidSA$ Spell.Self | "
                 "EffectZone$ All | Cost$ U | StackDescription$ If the {U} cost was paid, draw a card.\n"
                 "A:SP$ Draw | NumCards$ 1\n"},
    // SHOAL-X: the exiled card's mana value is the announced X, read back by the effect as Count$xPaid.
    {"blue2", "Name:Test Blue Two\nManaCost:1 U\nTypes:Enchantment\n"},
    {"shoal", "Name:Test Shoal\nManaCost:3 U\nTypes:Instant\nS:Mode$ AlternativeCost | ValidSA$ Spell.Self | "
              "EffectZone$ All | Cost$ ExileFromHand<1/Card.Enchantment+cmcEQX/enchantment card> | Announce$ X | "
              "Description$ x\nA:SP$ GainLife | LifeAmount$ X\nSVar:X:Count$xPaid\n"},
    {"gravealt", "Name:Test Grave Alt\nManaCost:2 W\nTypes:Instant\nS:Mode$ AlternativeCost | ValidSA$ Spell.Self | "
                 "EffectZone$ All | Cost$ 1 W ExileFromGrave<1/Creature> | Description$ x\nA:SP$ Draw | NumCards$ 1\n"},
    // Convoke and Improvise given to spells on the stack (Fallaji Wayfarer, Inspiring Statuary).
    {"banner", "Name:Test Banner\nManaCost:1\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Convoke\n"},
    {"statuary", "Name:Test Statuary\nManaCost:1\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Card.YouCtrl | AffectedZone$ Stack | AddKeyword$ Improvise\n"},
    {"elf", "Name:Test Harmony Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"},
    {"dork", "Name:Test Harmony Dork\nManaCost:G\nTypes:Creature Elf Druid\nPT:1/1\n"
             "A:AB$ Mana | Cost$ T | Produced$ G\n"},
    {"harmonygift", "Name:Test Harmony Gift\nManaCost:5 G\nTypes:Sorcery\nK:Harmonize:G\nK:Gift\n"
                    "SVar:GiftAbility:DB$ Draw | Defined$ Promised | NumCards$ 1 | GiftDescription$ a card\n"
                    "A:SP$ Draw | NumCards$ 1\n"},
    {"golem", "Name:Test Harmony Golem\nManaCost:1\nTypes:Artifact Creature Golem\nPT:1/1\n"},
    // KW-HARMONIZE: cast from the graveyard for the Harmonize cost, exiling the spell when it leaves the stack.
    {"harmonize", "Name:Test Harmonize\nManaCost:5 G\nTypes:Sorcery\nK:Harmonize:3 G\nA:SP$ Draw | NumCards$ 1\n"},
    // KW-SNEAK: an alternative cost usable during declare blockers by returning an unblocked attacker.
    {"sneak", "Name:Test Sneak\nManaCost:3 U\nTypes:Creature Human Ninja\nPT:2/2\nK:Sneak:1 U\n"},
    {"sneaksorc", "Name:Test Sneak Spell\nManaCost:2 U\nTypes:Sorcery\nK:Sneak:U\nA:SP$ Draw | NumCards$ 1\n"},
    // A permanent that grants a cost to other spells (Rooftop Storm).
    {"storm", "Name:Test Storm\nManaCost:5 U\nTypes:Enchantment\nS:Mode$ AlternativeCost | ValidSA$ Spell | ValidCard$ "
              "Creature.Bear | ValidPlayer$ You | Cost$ 0 | Description$ x\n"},
    {"reprieve", "Name:Test Reprieve\nManaCost:1 W\nTypes:Instant\nA:SP$ ChangeZone | ValidTgts$ Card.inZoneStack | "
                 "TgtZone$ Stack | Origin$ Stack | Destination$ Hand\n"},
    // CAST-OPTION tests: a breach-style Escape grant, a Yawgmoth's Will-style MayPlay permission, an Omniscience-style
    // hand waiver, a Flashback card, a Jump-start card and an own-alternative-cost Bear beside Test Storm's granted
    // cost.
    {"breach", "Name:Test Breach\nManaCost:1 R\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ "
               "Card.YouOwn+nonLand | AffectedZone$ Graveyard | AddKeyword$ Escape:CardManaCost "
               "ExileFromGrave<3/Card.Other> | Description$ x\n"},
    // The real Forge scripts of Oblivion Ring and Underworld Breach.
    {"oblivion_ring",
     "Name:Oblivion Ring\n"
     "ManaCost:2 W\n"
     "Types:Enchantment\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigExile | "
     "TriggerDescription$ When CARDNAME enters, exile another target nonland permanent.\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | ValidCard$ Card.Self | Execute$ TrigReturn | "
     "TriggerDescription$ When CARDNAME leaves the battlefield, return the exiled card to the battlefield under its "
     "owner's control.\n"
     "SVar:TrigExile:DB$ ChangeZone | IsCurse$ True | ValidTgts$ Permanent.nonLand+Other | TgtPrompt$ Choose another "
     "target nonland permanent | Origin$ Battlefield | Destination$ Exile\n"
     "SVar:TrigReturn:DB$ ChangeZone | Defined$ ExiledWith | Origin$ Exile | Destination$ Battlefield\n"
     "SVar:PlayMain1:TRUE\n"
     "SVar:OblivionRing:TRUE\n"},
    {"underworld_breach",
     "Name:Underworld Breach\n"
     "ManaCost:1 R\n"
     "Types:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Card.YouOwn+nonLand | AffectedZone$ Graveyard | AddKeyword$ Escape:CardManaCost "
     "ExileFromGrave<3/Card.Other/other> | Description$ Each nonland card in your graveyard has escape. The escape "
     "cost is equal to the card's mana cost plus exile three other cards from your graveyard. (You may cast cards from "
     "your graveyard for their escape cost.)\n"
     "T:Mode$ Phase | Phase$ End of Turn | TriggerZones$ Battlefield | Execute$ TrigSac | TriggerDescription$ At the "
     "beginning of the end step, sacrifice CARDNAME.\n"
     "SVar:TrigSac:DB$ Sacrifice | SacValid$ Self\n"
     "SVar:EndOfTurnLeavePlay:True\n"
     "SVar:PlayMain1:TRUE\n"},
    {"will", "Name:Test Will\nManaCost:2 B\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ Card.YouOwn | "
             "AffectedZone$ Graveyard | MayPlay$ True | Description$ x\n"},
    {"omni", "Name:Test Omni\nManaCost:7 U U U\nTypes:Enchantment\nS:Mode$ Continuous | Affected$ "
             "Card.nonLand+YouOwn | AffectedZone$ Hand | MayPlay$ True | MayPlayWithoutManaCost$ True | Description$ "
             "x\n"},
    {"flashspell", "Name:Test Flash Spell\nManaCost:R\nTypes:Sorcery\nK:Flashback:2 R\nA:SP$ Draw | NumCards$ 1\n"},
    {"shoulder", "Name:Test Shoulder\nManaCost:R\nTypes:Instant\nK:Jump-start\nA:SP$ Draw | NumCards$ 1\n"},
    {"beamer", "Name:Test Beamer\nManaCost:3 R\nTypes:Instant\nK:Beam me up:1 R\nA:SP$ GainLife | Cost$ 3 R | Defined$ "
               "You | LifeAmount$ 2\n"},
    {"ownaltbear", "Name:Test Own Alt Bear\nManaCost:2 G\nTypes:Creature Bear\nPT:2/2\nS:Mode$ AlternativeCost | "
                   "ValidSA$ Spell.Self | EffectZone$ All | Cost$ G\n"},
    // CAST-OPTION permissions from the graveyard/exile: a plain MayPlay, a free cast and a {2} cast (Dauthi
    // Voidwalker, Omniscience, airbend-style grants).
    {"voidwalker",
     "Name:Test Voidwalker\nManaCost:1 B\nTypes:Creature Spirit\nPT:2/2\n"
     "S:Mode$ Continuous | Affected$ Card.nonLand+YouOwn | MayPlay$ True | MayPlayWithoutManaCost$ True | "
     "EffectZone$ Battlefield | AffectedZone$ Exile\n"},
    {"freecaster",
     "Name:Test Free Caster\nManaCost:1\nTypes:Creature Wizard\nPT:1/1\n"
     "S:Mode$ Continuous | Affected$ Card.nonLand+YouOwn | MayPlay$ True | MayPlayWithoutManaCost$ True | "
     "EffectZone$ Battlefield | AffectedZone$ Graveyard\n"},
    {"twocaster", "Name:Test Two Caster\nManaCost:1\nTypes:Creature Wizard\nPT:1/1\n"
                  "S:Mode$ Continuous | Affected$ Card.nonLand+YouOwn | MayPlay$ True | MayPlayAltManaCost$ 2 | "
                  "EffectZone$ Battlefield | AffectedZone$ Exile\n"},
    {"plainexilecaster",
     "Name:Test Plain Exile Caster\nManaCost:1\nTypes:Creature Wizard\nPT:1/1\n"
     "S:Mode$ Continuous | Affected$ Card.nonLand+YouOwn | MayPlay$ True | EffectZone$ Battlefield | "
     "AffectedZone$ Exile\n"},
    {"bigbeast", "Name:Test Big Beast\nManaCost:4 G G\nTypes:Creature Beast\nPT:6/6\n"},
    // Price-only MayPlay line (Fires of Invention shape): it names a price, never a permission to cast from the zone.
    {"priceonly",
     "Name:Test Price Only\nManaCost:1\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Card.nonLand+YouOwn | AffectedZone$ Hand,Graveyard,Exile | MayPlay$ True | "
     "MayPlayWithoutManaCost$ True | MayPlayDontGrantZonePermissions$ True | EffectZone$ Battlefield\n"},
    // A printed Escape card (Underworld Breach grants it a second Escape).
    {"escapespell", "Name:Test Escape Spell\nManaCost:R\nTypes:Sorcery\nK:Escape:2 R ExileFromGrave<2/Card.Other>\n"
                    "A:SP$ Draw | NumCards$ 1\n"},
};

/// The real script of @p file ("f/fierce_guardianship.txt"), or an empty string.
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"f/fierce_guardianship.txt", "fierce"}, {"d/deadly_rollick.txt", "rollick"},
    {"f/force_of_negation.txt", "negation"}, {"i/invigorate.txt", "invigorate"},
    {"s/skyshroud_cutter.txt", "cutter"},    {"r/refreshing_rain.txt", "rain"},
    {"m/massacre.txt", "massacre"},          {"f/force_of_vigor.txt", "vigor"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Rhox",
                             "Test Bear",
                             "Test Deluge",
                             "Test Life",
                             "Test Night",
                             "Test Odd",
                             "Test Kick",
                             "Test Blue Card",
                             "Test Sac",
                             "Test Return",
                             "Test Reveal Alt",
                             "Test Reveal Pick",
                             "Test Behold Pick",
                             "Force of Vigor",
                             "Fierce Guardianship",
                             "Deadly Rollick",
                             "Force of Negation",
                             "Invigorate",
                             "Refreshing Rain",
                             "Massacre",
                             "Test Stack Alt",
                             "Test Shoal",
                             "Test Blue Two",
                             "Test Grave Alt",
                             "Test Harmonize",
                             "Test Reprieve",
                             "Test Sneak",
                             "Test Sneak Spell",
                             "Test Scout",
                             "Skyshroud Cutter",
                             "Test Storm",
                             "Test Once",
                             "Test Once",
                             "Oblivion Ring",
                             "Test Breach",
                             "Underworld Breach",
                             "Test Will",
                             "Test Omni",
                             "Test Flash Spell",
                             "Test Shoulder",
                             "Test Beamer",
                             "Test Own Alt Bear",
                             "Test Voidwalker",
                             "Test Free Caster",
                             "Test Two Caster",
                             "Test Plain Exile Caster",
                             "Test Big Beast",
                             "Test Price Only",
                             "Test Escape Spell",
                             "Test Banner",
                             "Test Statuary",
                             "Test Harmony Elf",
                             "Test Harmony Golem",
                             "Test Harmony Dork",
                             "Test Harmony Gift"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Swamp", "main");
        deck.addCard("Plains", "main");
    }
    for (int i = 0; i < 30; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

struct Paid
{
    Response::ResponseCode code = Response::RespInternalError;
    Response_PayCost response;
    bool hasResponse = false;

    [[nodiscard]] bool hasIssueContaining(const char *text) const
    {
        for (const std::string &issue : response.issues()) {
            if (QString::fromStdString(issue).contains(QLatin1String(text))) {
                return true;
            }
        }
        return false;
    }
};

struct Pay
{
    bool preview = false;
    int kicks = -1; ///< times kicked; negative sends none
    bool alt = false;
    bool altFalse = false; ///< send alt_cost = false explicitly
    QString castOption;    ///< CAST-OPTION key; empty sends none
    bool buyback = false;
    int x = -1; ///< announced X; negative sends none
    bool hasPayment = false;
    int w = 0, u = 0, b = 0, r = 0, g = 0, c = 0;
    QList<int> sources;          ///< card ids to tap (ability 0)
    QList<QString> sourceChoice; ///< one choice per source, empty for none
};

class AltCostTest : public movecard_test::MoveCardTestBase<2, LowestRng, QuietUserInterface, ScriptedServer>
{
protected:
    void SetUp() override
    {
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        for (const auto &[file, name] : kRealScripts) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(name, text);
            }
        }
        MoveCardTestBase::SetUp();
    }

    void startGame(bool commander = false, bool automate = true)
    {
        startSeatedGame({.deck = makeDeck(), .commander = commander, .automate = automate});
        if (HasFatalFailure()) {
            return;
        }
        game->setActivePhase(3); // FLASH-TIMING: first main phase, so sorcery-speed casts are allowed
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    /// Moves the first card called @p name from hand or library to @p to and returns it.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getName() == name) {
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : cards[i]->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    /// Moves the card with id @p id from @p player's hand or library to @p to and returns it.
    static Server_Card *putById(Server_Player *player, int id, const char *to = ZoneNames::TABLE)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                if (cards[i]->getId() != id) {
                    continue;
                }
                CardToMove move;
                // A hidden zone (the library) names the position; every other zone the card id.
                move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : id);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0), Response::RespOk);
                return zone(player, to)->getCard(id);
            }
        }
        return nullptr;
    }

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
    }

    /// Puts @p name in @p player's graveyard and casts it from there; returns the spell on the stack.
    Server_Card *castFromGrave(Server_Player *player, const QString &name)
    {
        Server_Card *card = put(player, name, ZoneNames::GRAVE);
        if (!card) {
            return nullptr;
        }
        move(player, card, ZoneNames::GRAVE, ZoneNames::STACK);
        return zone(player, ZoneNames::STACK)->getCard(card->getId());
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

    static Server_Counter *counter(Server_Player *player, const QString &name)
    {
        for (Server_Counter *c : player->getCounters()) {
            if (c->getName() == name) {
                return c;
            }
        }
        return nullptr;
    }

    static int pool(Server_Player *player, const QString &name)
    {
        const Server_Counter *c = counter(player, name);
        return c ? c->getCount() : -1;
    }

    static void setPool(Server_Player *player, const QString &name, int value)
    {
        Server_Counter *c = counter(player, name);
        ASSERT_NE(c, nullptr);
        ASSERT_TRUE(c->setCount(value) || c->getCount() == value);
    }

    static Paid pay(Server_Player *player, const Server_Card *spell, GameEventStorage &ges, const Pay &p = {})
    {
        Command_PayCost cmd;
        cmd.set_card_id(spell ? spell->getId() : 12345);
        cmd.set_preview(p.preview);
        if (p.kicks >= 0) {
            cmd.set_kicks(p.kicks);
        }
        if (p.x >= 0) {
            cmd.set_x(p.x);
        }
        if (p.buyback) {
            cmd.set_buyback(true);
        }
        if (p.alt) {
            cmd.set_alt_cost(true);
        } else if (p.altFalse) {
            cmd.set_alt_cost(false);
        }
        if (!p.castOption.isEmpty()) {
            cmd.set_cast_option(p.castOption.toStdString());
        }
        if (p.hasPayment) {
            auto *m = cmd.mutable_payment();
            m->set_w(p.w);
            m->set_u(p.u);
            m->set_b(p.b);
            m->set_r(p.r);
            m->set_g(p.g);
            m->set_c(p.c);
        }
        for (int i = 0; i < p.sources.size(); ++i) {
            auto *source = cmd.add_sources();
            source->set_card_id(p.sources[i]);
            if (!p.sourceChoice.value(i).isEmpty()) {
                source->add_choice(p.sourceChoice[i].toStdString());
            }
        }
        ResponseContainer rc(0);
        Paid result;
        result.code = player->cmdPayCost(cmd, rc, ges);
        if (auto *re = dynamic_cast<Response_PayCost *>(rc.getResponseExtension())) {
            result.response = *re;
            result.hasResponse = true;
        }
        return result;
    }

    static Response::ResponseCode undoMana(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoMana cmd;
        ResponseContainer rc(0);
        return player->cmdUndoMana(cmd, rc, ges);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// Resolves @p card through the game-command pipeline (what a client's command takes), so the enters
    /// processing that follows a resolve runs.
    static Response::ResponseCode resolveCommand(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }

    /// Moves every card called @p name out of the hand of @p player into the library.
    static void emptyHandOf(Server_Player *player, const QString &name)
    {
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                move(player, card, ZoneNames::HAND, ZoneNames::DECK);
            }
        }
    }

    /// Answers the open prompt with option @p index, or cancels it when negative.
    void answer(Server_Player *player, int index)
    {
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        Command_PromptResponse cmd;
        cmd.set_prompt_id(prompt->promptId);
        if (index < 0) {
            cmd.set_cancel(true);
        } else {
            cmd.add_option(index);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
    }

    /// The first game-log notice's type and reason a command left in @p ges ("type: reason").
    static QString refusalNotice(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext)) {
                const Event_GameLogNotice &notice = event.GetExtension(Event_GameLogNotice::ext);
                return QStringLiteral("%1: %2").arg(notice.notice_type()).arg(QString::fromStdString(notice.reason()));
            }
        }
        return {};
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }

    static Response::ResponseCode
    confirm(Server_Player *player, Command_ConfirmCombat::Step step, GameEventStorage &ges)
    {
        Command_ConfirmCombat cmd;
        cmd.set_step(step);
        cmd.set_force(true);
        ResponseContainer rc(0);
        return player->cmdConfirmCombat(cmd, rc, ges);
    }

    /// Player 0 declares @p attacker against player 1 (it is the declare attackers step).
    void declareAttacker(Server_Card *attacker)
    {
        Command_DeclareAttacker decl;
        decl.set_card_id(attacker->getId());
        decl.set_defender_player_id(1);
        decl.set_defender_card_id(-1);
        decl.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdDeclareAttacker(decl, rc, ges), Response::RespOk);
    }

    /// The attackers are confirmed and the game is in the declare blockers step.
    void confirmAttackers()
    {
        GameEventStorage ges;
        ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::ATTACKERS, ges), Response::RespOk);
        game->setActivePhase(6);
    }

    void declareBlocker(Server_Card *blocker, Server_Card *attacker)
    {
        Command_DeclareBlocker block;
        block.set_card_id(blocker->getId());
        block.set_attacker_player_id(0);
        block.set_attacker_card_id(attacker->getId());
        block.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(players[1]->cmdDeclareBlocker(block, rc, ges), Response::RespOk);
    }

    void confirmBlockers()
    {
        GameEventStorage ges;
        ASSERT_EQ(confirm(players[1], Command_ConfirmCombat::BLOCKERS, ges), Response::RespOk);
    }

    /// Player 0 attacks player 1 with @p attacker; @p blocker (player 1's) blocks it when given; blocks confirmed.
    void attack(Server_Card *attacker, Server_Card *blocker = nullptr)
    {
        game->setActivePhase(5);
        declareAttacker(attacker);
        confirmAttackers();
        if (blocker) {
            declareBlocker(blocker, attacker);
        }
        confirmBlockers();
    }
};

#define NEED_SCRIPTS()                                                                                                 \
    if (realScript("f/fierce_guardianship.txt").isEmpty()) {                                                           \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

/// Casts @p name onto the stack and returns the spell.
#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

TEST_F(AltCostTest, FreeSpellWithACommanderIsPaidWithNothingAndRecordsNoMana)
{
    NEED_SCRIPTS();
    startGame(true);
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    bear->setCommander(true);
    CAST(spell, "Fierce Guardianship", p);
    GameEventStorage previewEvents;
    Paid preview = pay(p, spell, previewEvents, Pay{.preview = true, .alt = true});
    ASSERT_EQ(preview.code, Response::RespOk);
    EXPECT_EQ(preview.response.cost(), "0");
    EXPECT_TRUE(preview.response.alt_cost_paid());
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.alt = true});
    EXPECT_EQ(paid.code, Response::RespOk);
    EXPECT_TRUE(paid.response.paid()) << "status " << paid.response.status();
    EXPECT_TRUE(paid.response.alt_cost_paid());
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
}

TEST_F(AltCostTest, WithoutTheFieldTheFullManaCostIsPriced)
{
    NEED_SCRIPTS();
    startGame(true);
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    bear->setCommander(true);
    CAST(spell, "Fierce Guardianship", p);
    GameEventStorage ges;
    Paid preview = pay(p, spell, ges, Pay{.preview = true});
    EXPECT_EQ(preview.response.cost(), "2 U");
    EXPECT_FALSE(preview.response.alt_cost_paid());
}

TEST_F(AltCostTest, RefusedWhenTheCommanderIsNotOnTheBattlefield)
{
    NEED_SCRIPTS();
    startGame(true);
    Server_Player *p = players[0];
    put(p, "Test Bear"); // not a commander
    CAST(spell, "Deadly Rollick", p);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.alt = true});
    EXPECT_EQ(paid.code, Response::RespContextError);
    EXPECT_FALSE(paid.response.paid());
    EXPECT_TRUE(paid.hasIssueContaining("condition isn't met"));
    EXPECT_EQ(undoMana(p, ges), Response::RespContextError) << "nothing was recorded";
}

TEST_F(AltCostTest, CostsTheServerCannotPayStayManualWithAReason)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Reveal Alt", p);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.alt = true});
    EXPECT_FALSE(paid.response.paid());
    EXPECT_TRUE(paid.hasIssueContaining("alt-cost:unreadable"));
    EXPECT_TRUE(paid.hasIssueContaining("cost:Reveal"));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(AltCostTest, ExileFromHandAsksWhichCardAndUndoReturnsIt)
{
    NEED_SCRIPTS();
    startGame();
    Server_Player *p = players[1]; // not the active player: the cost's condition holds
    emptyHandOf(p, "Test Blue Card");
    Server_Card *blue = put(p, "Test Blue Card", ZoneNames::HAND);
    ASSERT_NE(blue, nullptr);
    CAST(negation, "Force of Negation", p);
    const int hand = handSize(p);
    GameEventStorage ges;
    Paid asked = pay(p, negation, ges, Pay{.alt = true});
    EXPECT_FALSE(asked.response.paid());
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    EXPECT_EQ(prompt->spec.kind, PromptSpec::PickCards);
    ASSERT_EQ(prompt->spec.options.size(), 1) << "only a blue card may pay";
    EXPECT_EQ(prompt->spec.options.first().cardId, blue->getId());
    EXPECT_EQ(handSize(p), hand) << "nothing moves before the answer";
    answer(p, 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(handSize(p), hand - 1);
    EXPECT_NE(zone(p, ZoneNames::EXILE)->getCard(blue->getId()), nullptr);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_EQ(handSize(p), hand);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(blue->getId()), nullptr);
}

TEST_F(AltCostTest, ShoalAlternativeCostAnnouncesXFromTheExiledCard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *enchant = put(p, "Test Blue Two", ZoneNames::HAND);
    ASSERT_NE(enchant, nullptr);
    for (Server_Card *card : QList<Server_Card *>(zone(p, ZoneNames::HAND)->getCards())) {
        if (card != enchant && card->getName() == QLatin1String("Test Blue Two")) {
            move(p, card, ZoneNames::HAND, ZoneNames::DECK);
        }
    }
    CAST(spell, "Test Shoal", p);
    GameEventStorage ges;
    Paid asked = pay(p, spell, ges, Pay{.alt = true});
    EXPECT_FALSE(asked.response.paid());
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    EXPECT_EQ(prompt->spec.kind, PromptSpec::PickCards);
    ASSERT_EQ(prompt->spec.options.size(), 1) << "only the enchantment card may pay";
    EXPECT_EQ(prompt->spec.options.first().cardId, enchant->getId());
    answer(p, 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(spell->getXPaid(), 2) << "the exiled card's mana value is the announced X";
    EXPECT_NE(zone(p, ZoneNames::EXILE)->getCard(enchant->getId()), nullptr);
    // The effect reads the same X: resolving gains X life.
    const int life = p->getLifeTotal();
    EXPECT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), life + 2);
}

TEST_F(AltCostTest, ShoalAlternativeCostUndoRestoresHandAndX)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *enchant = put(p, "Test Blue Two", ZoneNames::HAND);
    ASSERT_NE(enchant, nullptr);
    for (Server_Card *card : QList<Server_Card *>(zone(p, ZoneNames::HAND)->getCards())) {
        if (card != enchant && card->getName() == QLatin1String("Test Blue Two")) {
            move(p, card, ZoneNames::HAND, ZoneNames::DECK);
        }
    }
    CAST(spell, "Test Shoal", p);
    GameEventStorage ges;
    pay(p, spell, ges, Pay{.alt = true});
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, 0);
    ASSERT_EQ(spell->getXPaid(), 2);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_EQ(spell->getXPaid(), -1) << "the undo clears the X the payment recorded";
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(enchant->getId()), nullptr);
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCard(enchant->getId()), nullptr);
}

TEST_F(AltCostTest, ExileFromGraveAsTheAlternativeCostAsksForAGraveyardCard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear", ZoneNames::GRAVE);
    ASSERT_NE(bear, nullptr);
    CAST(spell, "Test Grave Alt", p);
    setPool(p, "w", 2);
    GameEventStorage ges;
    Paid asked = pay(p, spell, ges, Pay{.alt = true});
    EXPECT_FALSE(asked.response.paid());
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    EXPECT_EQ(prompt->spec.kind, PromptSpec::PickCards);
    ASSERT_EQ(prompt->spec.options.size(), 1) << "only the creature in the graveyard may pay";
    EXPECT_EQ(prompt->spec.options.first().cardId, bear->getId());
    answer(p, 0);
    EXPECT_NE(zone(p, ZoneNames::EXILE)->getCard(bear->getId()), nullptr);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::GRAVE)->getCard(bear->getId()), nullptr);
}

TEST_F(AltCostTest, StackDescriptionIsADescriptionNotABlocker)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Stack Alt", p);
    GameEventStorage ges;
    Paid preview = pay(p, spell, ges, Pay{.preview = true, .alt = true});
    ASSERT_EQ(preview.code, Response::RespOk);
    EXPECT_TRUE(preview.response.alt_cost_paid());
    EXPECT_EQ(preview.response.cost(), "U");
}

TEST_F(AltCostTest, CancellingThePickLeavesTheSpellUncast)
{
    NEED_SCRIPTS();
    startGame();
    Server_Player *p = players[1];
    emptyHandOf(p, "Test Blue Card");
    Server_Card *blue = put(p, "Test Blue Card", ZoneNames::HAND);
    CAST(negation, "Force of Negation", p);
    GameEventStorage ges;
    pay(p, negation, ges, Pay{.alt = true});
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, -1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(blue->getId()), nullptr);
    EXPECT_EQ(undoMana(p, ges), Response::RespContextError) << "nothing was paid";
}

TEST_F(AltCostTest, ExileFromHandIsRefusedWithoutAMatchingCard)
{
    NEED_SCRIPTS();
    startGame();
    Server_Player *p = players[1];
    emptyHandOf(p, "Test Blue Card");
    CAST(negation, "Force of Negation", p);
    GameEventStorage ges;
    Paid paid = pay(p, negation, ges, Pay{.alt = true});
    EXPECT_EQ(paid.code, Response::RespContextError);
    EXPECT_FALSE(paid.response.paid());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(AltCostTest, ExileFromHandOnYourOwnTurnIsRefusedByItsCondition)
{
    NEED_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Blue Card", ZoneNames::HAND);
    CAST(negation, "Force of Negation", p);
    GameEventStorage ges;
    Paid paid = pay(p, negation, ges, Pay{.alt = true});
    EXPECT_TRUE(paid.hasIssueContaining("condition isn't met"));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(AltCostTest, ExileFromHandTakesAGreenCardForTheGreenSpell)
{
    NEED_SCRIPTS();
    startGame();
    Server_Player *p = players[1];
    emptyHandOf(p, "Test Blue Card");
    CAST(vigor, "Force of Vigor", p);
    GameEventStorage ges;
    Paid paid = pay(p, vigor, ges, Pay{.alt = true});
    EXPECT_EQ(paid.code, Response::RespContextError) << "a Forest is colourless and the blue card is not green";
}

TEST_F(AltCostTest, AnOpponentGainsTheLifeAndUndoTakesItBack)
{
    NEED_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    Server_Player *opponent = players[1];
    put(p, "Forest");
    CAST(invigorate, "Invigorate", p);
    const int life = opponent->getLifeTotal();
    const int mine = p->getLifeTotal();
    GameEventStorage ges;
    Paid paid = pay(p, invigorate, ges, Pay{.alt = true});
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "one opponent: nothing to ask";
    EXPECT_EQ(opponent->getLifeTotal(), life + 3);
    EXPECT_EQ(p->getLifeTotal(), mine);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_EQ(opponent->getLifeTotal(), life);
}

TEST_F(AltCostTest, EachOtherPlayerGainsTheLifeAndUndoTakesItBack)
{
    NEED_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    Server_Player *opponent = players[1];
    put(p, "Forest");
    CAST(cutter, "Skyshroud Cutter", p);
    const int life = opponent->getLifeTotal();
    GameEventStorage ges;
    Paid paid = pay(p, cutter, ges, Pay{.alt = true});
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(opponent->getLifeTotal(), life + 5);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_EQ(opponent->getLifeTotal(), life);
}

TEST_F(AltCostTest, InvigorateNeedsAForest)
{
    NEED_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    CAST(invigorate, "Invigorate", p);
    GameEventStorage ges;
    Paid paid = pay(p, invigorate, ges, Pay{.alt = true});
    EXPECT_FALSE(paid.response.paid());
    EXPECT_TRUE(paid.hasIssueContaining("condition isn't met"));
}

// ALTCOST-SVAR: CheckSVar$ and CheckSecondSVar$ must both hold (Refreshing Rain: an opponent controls a Swamp and you
// control a Forest; Massacre: an opponent controls a Plains and you control a Swamp).
TEST_F(AltCostTest, TwoSVarConditionsBothTrueFreeAndUndone)
{
    NEED_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    put(players[1], "Swamp");
    put(p, "Forest");
    CAST(rain, "Refreshing Rain", p);
    GameEventStorage previewEvents;
    Paid preview = pay(p, rain, previewEvents, Pay{.preview = true, .alt = true});
    ASSERT_EQ(preview.code, Response::RespOk);
    EXPECT_EQ(preview.response.cost(), "0");
    GameEventStorage ges;
    Paid paid = pay(p, rain, ges, Pay{.alt = true});
    EXPECT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_TRUE(paid.response.alt_cost_paid());
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    GameEventStorage again;
    Paid repaid = pay(p, rain, again, Pay{.alt = true});
    EXPECT_TRUE(repaid.response.paid()) << "after undo the spell can be paid again: " << repaid.response.DebugString();
}

TEST_F(AltCostTest, TwoSVarConditionsFirstFalseIsRefused)
{
    NEED_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    put(p, "Forest"); // you have the Forest, but no opponent Swamp
    CAST(rain, "Refreshing Rain", p);
    GameEventStorage ges;
    Paid paid = pay(p, rain, ges, Pay{.alt = true});
    EXPECT_FALSE(paid.response.paid());
    EXPECT_TRUE(paid.hasIssueContaining("condition isn't met"));
}

TEST_F(AltCostTest, TwoSVarConditionsSecondFalseIsRefused)
{
    NEED_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    put(players[1], "Swamp"); // an opponent Swamp, but you have no Forest
    CAST(rain, "Refreshing Rain", p);
    GameEventStorage ges;
    Paid paid = pay(p, rain, ges, Pay{.alt = true});
    EXPECT_FALSE(paid.response.paid());
    EXPECT_TRUE(paid.hasIssueContaining("condition isn't met"));
}

TEST_F(AltCostTest, MassacreNeedsAnOpponentPlainsAndYourSwamp)
{
    NEED_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    put(p, "Swamp");
    CAST(massacre, "Massacre", p);
    GameEventStorage refusedEvents;
    EXPECT_FALSE(pay(p, massacre, refusedEvents, Pay{.alt = true}).response.paid());
    put(players[1], "Plains");
    GameEventStorage ges;
    Paid paid = pay(p, massacre, ges, Pay{.alt = true});
    EXPECT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
}

TEST_F(AltCostTest, SacrificeAsksWhichPermanentAndUndoBringsItBack)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    CAST(spell, "Test Sac", p);
    GameEventStorage ges;
    pay(p, spell, ges, Pay{.alt = true});
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    ASSERT_EQ(prompt->spec.options.size(), 1);
    EXPECT_EQ(prompt->spec.options.first().cardId, bear->getId());
    answer(p, 0);
    EXPECT_EQ(zone(p, ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
    EXPECT_NE(zone(p, ZoneNames::GRAVE)->getCard(bear->getId()), nullptr);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
}

// #3563: the snapshot of the sacrificed creature holds its pump, so the undo gives it back once and not twice.
TEST_F(AltCostTest, UndoingASacrificeForACostGivesThePumpBackOnce)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    EndOfTurnBuff pump;
    pump.targetPlayerId = p->getPlayerId();
    pump.targetCardId = bear->getId();
    pump.addPower = 3;
    pump.addToughness = 3;
    game->addEotBuffs({pump});
    GameEventStorage ges;
    game->recomputeStatics(ges);
    ASSERT_EQ(bear->getPT(), "5/5");
    CAST(spell, "Test Sac", p);
    pay(p, spell, ges, Pay{.alt = true});
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, 0);
    ASSERT_NE(zone(p, ZoneNames::GRAVE)->getCard(bear->getId()), nullptr);
    game->recomputeStatics(ges);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
    ASSERT_EQ(undoMana(p, ges), Response::RespOk);
    game->recomputeStatics(ges);
    ASSERT_EQ(zone(p, ZoneNames::TABLE)->getCard(bear->getId()), bear);
    EXPECT_EQ(game->getEotBuffs().size(), 1);
    EXPECT_EQ(bear->getPT(), "5/5");
}

TEST_F(AltCostTest, ReturnPaysItsManaAndSendsThePermanentToHand)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    CAST(spell, "Test Return", p);
    setPool(p, "r", 1);
    GameEventStorage ges;
    pay(p, spell, ges, Pay{.alt = true});
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, 0);
    EXPECT_EQ(pool(p, "r"), 0);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(bear->getId()), nullptr);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::TABLE)->getCard(bear->getId()), nullptr);
    EXPECT_EQ(pool(p, "r"), 1);
}

TEST_F(AltCostTest, ARevealAlternativeCostShowsTheCardAndCastsTheSpell)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    CAST(spell, "Test Reveal Pick", p);
    GameEventStorage ges;
    Paid asked = pay(p, spell, ges, Pay{.alt = true});
    EXPECT_FALSE(asked.hasIssueContaining("alt-cost:unreadable"));
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    ASSERT_EQ(prompt->spec.options.size(), 1);
    EXPECT_EQ(prompt->spec.options.first().cardId, bear->getId());
    answer(p, 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(bear->getId()), nullptr) << "a shown card stays in hand";
    ASSERT_TRUE(spell->getPaidRevealed().has_value());
    ASSERT_EQ(spell->getPaidRevealed()->size(), 1);
    EXPECT_EQ(spell->getPaidRevealed()->first().name, QStringLiteral("Test Bear"));
}

TEST_F(AltCostTest, ABeholdAlternativeCostShowsTheCardAndCastsTheSpell)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear", ZoneNames::HAND);
    ASSERT_NE(bear, nullptr);
    CAST(spell, "Test Behold Pick", p);
    GameEventStorage ges;
    Paid asked = pay(p, spell, ges, Pay{.alt = true});
    EXPECT_FALSE(asked.hasIssueContaining("alt-cost:unreadable"));
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    ASSERT_EQ(prompt->spec.options.size(), 1);
    EXPECT_EQ(prompt->spec.options.first().cardId, bear->getId());
    answer(p, 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(bear->getId()), nullptr) << "a beheld card stays in hand";
    ASSERT_TRUE(spell->getPaidRevealed().has_value());
    ASSERT_EQ(spell->getPaidRevealed()->size(), 1);
    EXPECT_EQ(spell->getPaidRevealed()->first().name, QStringLiteral("Test Bear"));
}

TEST_F(AltCostTest, SacrificeWithNoCreatureIsRefused)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Sac", p);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.alt = true});
    EXPECT_EQ(paid.code, Response::RespContextError);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(AltCostTest, LifeCostIsPaidAndUndone)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Forest");
    CAST(spell, "Test Life", p);
    const int life = p->getLifeTotal();
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.alt = true});
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(p->getLifeTotal(), life - 3);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), life);
}

TEST_F(AltCostTest, PayLifeXPricesXLifeAndIsNotLeftManual)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Deluge", p);
    GameEventStorage ges;
    Paid preview = pay(p, spell, ges, Pay{.preview = true, .x = 2});
    ASSERT_TRUE(preview.hasResponse);
    for (const std::string &reason : preview.response.reasons()) {
        EXPECT_NE(reason, "cost:PayLife") << "PayLife<X> must be priced, not left manual";
    }
    EXPECT_EQ(preview.response.life(), 2) << "X life is the price when X is 2";
}

TEST_F(AltCostTest, PayLifeXIsPaidSetsXAndUndoReturnsTheLife)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Deluge", p);
    setPool(p, "b", 3);
    const int life = p->getLifeTotal();
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.x = 3, .hasPayment = true, .b = 3});
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(p->getLifeTotal(), life - 3);
    EXPECT_EQ(spell->getXPaid(), 3) << "the effect reads the announced X";
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), life);
}

TEST_F(AltCostTest, PayLifeXAboveTheLifeTotalIsRefusedAndChangesNothing)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Deluge", p);
    setPool(p, "b", 1);
    const int life = p->getLifeTotal();
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.x = life + 1, .hasPayment = true, .b = 1});
    EXPECT_FALSE(paid.response.paid());
    EXPECT_EQ(p->getLifeTotal(), life);
    EXPECT_LE(spell->getXPaid(), 0) << "X was not set";
}

TEST_F(AltCostTest, PayLifeXCanBeZero)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Deluge", p);
    setPool(p, "b", 1);
    const int life = p->getLifeTotal();
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.x = 0, .hasPayment = true, .b = 1});
    EXPECT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(p->getLifeTotal(), life);
}

TEST_F(AltCostTest, PayLifeXWithoutAnAnnouncedXAsksForIt)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Deluge", p);
    const int life = p->getLifeTotal();
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges);
    EXPECT_FALSE(paid.response.paid());
    EXPECT_TRUE(paid.hasIssueContaining("the cost has X"));
    EXPECT_EQ(p->getLifeTotal(), life) << "cancelling pays nothing";
}

TEST_F(AltCostTest, ConditionNamedByTheTurnIsRead)
{
    startGame();
    Server_Player *active = players[0];
    Server_Player *other = players[1];
    ASSERT_EQ(game->getActivePlayer(), active->getPlayerId());
    CAST(onTurn, "Test Night", active);
    GameEventStorage ges;
    Paid refused = pay(active, onTurn, ges, Pay{.alt = true});
    EXPECT_FALSE(refused.response.paid());
    EXPECT_TRUE(refused.hasIssueContaining("condition isn't met"));
    CAST(offTurn, "Test Night", other);
    Paid paid = pay(other, offTurn, ges, Pay{.alt = true});
    EXPECT_TRUE(paid.response.paid()) << paid.response.DebugString();
}

TEST_F(AltCostTest, FirstSpellCastThisGameIsFreeAndASecondIsRefused)
{
    startGame();
    Server_Player *p = players[0];
    CAST(first, "Test Once", p);
    GameEventStorage ges;
    Paid free = pay(p, first, ges, Pay{.alt = true});
    EXPECT_TRUE(free.response.paid()) << free.response.DebugString();
    EXPECT_EQ(game->spellsCastThisGame(p->getPlayerId()), 1);
    CAST(second, "Test Once", p);
    Paid refused = pay(p, second, ges, Pay{.alt = true});
    EXPECT_FALSE(refused.response.paid());
    EXPECT_TRUE(refused.hasIssueContaining("condition isn't met")) << refused.response.DebugString();
}

TEST_F(AltCostTest, PreviewFromHandAfterACastIsNotFree)
{
    startGame();
    Server_Player *p = players[0];
    CAST(first, "Test Once", p);
    GameEventStorage ges;
    Paid free = pay(p, first, ges, Pay{.alt = true});
    ASSERT_TRUE(free.response.paid()) << free.response.DebugString();
    ASSERT_EQ(game->spellsCastThisGame(p->getPlayerId()), 1);
    Server_Card *inHand = put(p, "Test Once");
    ASSERT_NE(inHand, nullptr);
    GameEventStorage previewEvents;
    Paid preview = pay(p, inHand, previewEvents, Pay{.preview = true, .alt = true});
    EXPECT_FALSE(preview.response.alt_cost_paid()) << preview.response.DebugString();
    EXPECT_EQ(game->spellsCastThisGame(p->getPlayerId()), 1);
}

TEST_F(AltCostTest, UnreadableStaticStaysManual)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Odd", p);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.alt = true});
    EXPECT_FALSE(paid.response.paid());
    EXPECT_TRUE(paid.hasIssueContaining("param:Bogus"));
}

TEST_F(AltCostTest, ManaRestrictionOnTheAlternativeCostRefusesAForestAndFloatingMana)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Rhox", p);
    // The alternative cost is read (no "unreadable" issue) but its mana may come only from Treasures.
    Server_Card *forest = put(p, "Forest");
    ASSERT_NE(forest, nullptr);
    GameEventStorage ges;
    Paid viaForest = pay(p, spell, ges, Pay{.alt = true, .hasPayment = true, .g = 1, .sources = {forest->getId()}});
    EXPECT_FALSE(viaForest.response.paid()) << viaForest.response.DebugString();
    EXPECT_FALSE(viaForest.hasIssueContaining("unreadable"));
    EXPECT_FALSE(forest->getTapped());
    setPool(p, "g", 1);
    GameEventStorage ges2;
    Paid viaPool = pay(p, spell, ges2, Pay{.alt = true});
    EXPECT_FALSE(viaPool.response.paid()) << viaPool.response.DebugString();
    EXPECT_EQ(pool(p, "g"), 1);
}

TEST_F(AltCostTest, ManaRestrictionAcceptsFloatingManaRecordedAsFromATreasure)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Rhox", p);
    // A Treasure was sacrificed for {G} beforehand: the pool holds that mana with its recorded origin.
    setPool(p, "g", 1);
    rules::ProvenanceLot lot;
    lot.type = rules::ManaPool::indexOf(QLatin1Char('G'));
    lot.count = 1;
    lot.facts = rules::ManaOrigin::Treasure | rules::ManaOrigin::Artifact;
    p->restrictedMana().addProvenance(lot);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.alt = true});
    EXPECT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(pool(p, "g"), 0);
}

TEST_F(AltCostTest, ManaRestrictionRefusesAManualPoolPaymentOfMixedFloatingMana)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Rhox", p);
    // One {G} from a Treasure and one from a Forest: only the Treasure's may pay, so two can't be spent.
    setPool(p, "g", 2);
    rules::ProvenanceLot lot;
    lot.type = rules::ManaPool::indexOf(QLatin1Char('G'));
    lot.count = 1;
    lot.facts = rules::ManaOrigin::Treasure | rules::ManaOrigin::Artifact;
    p->restrictedMana().addProvenance(lot);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.alt = true, .hasPayment = true, .g = 2});
    EXPECT_FALSE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(pool(p, "g"), 2);
    GameEventStorage ges2;
    Paid ok = pay(p, spell, ges2, Pay{.alt = true, .hasPayment = true, .g = 1});
    EXPECT_TRUE(ok.response.paid()) << ok.response.DebugString();
    // The Treasure's lot was the one spent: the leftover {G} has no Treasure lot left, so it can't pay a second time.
    EXPECT_EQ(pool(p, "g"), 1);
    EXPECT_TRUE(p->restrictedMana().provenance().isEmpty());
}

TEST_F(AltCostTest, KickerStillAddsToTheAlternativeCost)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Kick", p);
    setPool(p, "g", 1);
    GameEventStorage previewEvents;
    Paid preview = pay(p, spell, previewEvents, Pay{.preview = true, .kicks = 1, .alt = true});
    EXPECT_EQ(preview.response.cost(), "G 1");
    EXPECT_EQ(preview.response.kicks_paid(), 1);
}

TEST_F(AltCostTest, AutomationOffRefuses)
{
    startGame(false, false);
    Server_Player *p = players[0];
    CAST(spell, "Test Life", p);
    GameEventStorage ges;
    EXPECT_EQ(pay(p, spell, ges, Pay{.alt = true}).code, Response::RespFunctionNotAllowed);
    EXPECT_EQ(pay(p, spell, ges, Pay{.castOption = QStringLiteral("normal")}).code, Response::RespFunctionNotAllowed);
}

QList<Event_GameLogNotice> altNotices(const GameEventStorage &ges)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::ALT_COST_PAID) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

QList<Event_GameLogNotice> exileNotices(const GameEventStorage &ges)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::ALT_CAST_EXILED) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

// #2718 / T8-641: a cost a permanent grants to other spells is not the card's own: it offers no alternative cost, and
// the payment reads the grant for the spells the line names.
TEST_F(AltCostTest, ACostGrantedToOtherSpellsIsReadOnlyForTheSpellsItNames)
{
    startGame();
    Response_CardSupport storm;
    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QStringLiteral("Test Storm"), QString(), storm));
    EXPECT_EQ(storm.alt_costs_size(), 0) << "the cost is not for casting this card";
    const rules::CardScriptLibrary::Lookup found = server.library.find(QStringLiteral("Test Storm"));
    ASSERT_NE(found.script, nullptr);
    // T8-641: the cost it grants to Bears is read at payment, so the script is no longer vetoed.
    EXPECT_FALSE(rules::checkSupport(found.script->faces.first()).vetoed);

    put(players[0], "Test Storm");
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    setPool(players[0], "g", 2);
    GameEventStorage ges;
    EXPECT_EQ(pay(players[0], bear, ges, {.alt = true}).code, Response::RespOk) << refusalNotice(ges).toStdString();
    EXPECT_EQ(pool(players[0], "g"), 2) << "the granted cost is {0}";
}

TEST_F(AltCostTest, ASpellTheGrantingLineDoesNotNameKeepsItsManaCost)
{
    startGame();
    put(players[0], "Test Storm");
    setPool(players[0], "g", 2);
    Server_Card *scout = put(players[0], "Test Scout", ZoneNames::STACK);
    GameEventStorage ges2;
    EXPECT_NE(pay(players[0], scout, ges2, {.alt = true}).code, Response::RespOk);
    GameEventStorage ges3;
    EXPECT_EQ(pay(players[0], scout, ges3).code, Response::RespOk) << refusalNotice(ges3).toStdString();
    EXPECT_EQ(pool(players[0], "g"), 0);
}

// ALT-COST-ADVERTISE: the card preview lists the spell's alternative costs, readable or not.
TEST_F(AltCostTest, CardSupportAdvertisesTheAlternativeCosts)
{
    startGame();
    Response_CardSupport life, odd, tap, bear;
    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QStringLiteral("Test Life"), QString(), life));
    ASSERT_EQ(life.alt_costs_size(), 1);
    EXPECT_EQ(life.alt_costs(0).index(), 0u);
    EXPECT_EQ(life.alt_costs(0).cost(), "PayLife<3>");
    EXPECT_EQ(life.alt_costs(0).text(), "Alternative cost: PayLife<3>");
    EXPECT_TRUE(life.alt_costs(0).automated());
    EXPECT_FALSE(life.alt_costs(0).has_reason());

    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QStringLiteral("Test Odd"), QString(), odd));
    ASSERT_EQ(odd.alt_costs_size(), 1);
    EXPECT_FALSE(odd.alt_costs(0).automated());
    EXPECT_NE(odd.alt_costs(0).reason().find("Bogus"), std::string::npos) << odd.alt_costs(0).reason();

    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QStringLiteral("Test Reveal Alt"), QString(), tap));
    ASSERT_EQ(tap.alt_costs_size(), 1);
    EXPECT_EQ(tap.alt_costs(0).text(), "x") << "the Description$ is the label";
    EXPECT_FALSE(tap.alt_costs(0).automated());

    Response_CardSupport shoal, stackAlt;
    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QStringLiteral("Test Shoal"), QString(), shoal));
    ASSERT_EQ(shoal.alt_costs_size(), 1);
    EXPECT_TRUE(shoal.alt_costs(0).automated()) << shoal.alt_costs(0).reason();
    ASSERT_TRUE(
        serverrules::describeCardSupport(&server.library, QStringLiteral("Test Stack Alt"), QString(), stackAlt));
    ASSERT_EQ(stackAlt.alt_costs_size(), 1);
    EXPECT_TRUE(stackAlt.alt_costs(0).automated()) << stackAlt.alt_costs(0).reason();

    ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QStringLiteral("Test Bear"), QString(), bear));
    EXPECT_EQ(bear.alt_costs_size(), 0);
}

TEST_F(AltCostTest, RealScriptsAdvertiseTheirAlternativeCost)
{
    NEED_SCRIPTS();
    startGame();
    for (const char *name : {"Fierce Guardianship", "Force of Negation", "Deadly Rollick"}) {
        Response_CardSupport out;
        ASSERT_TRUE(serverrules::describeCardSupport(&server.library, QString::fromLatin1(name), QString(), out));
        ASSERT_GE(out.alt_costs_size(), 1) << name;
        EXPECT_TRUE(out.alt_costs(0).automated()) << name << ": " << out.alt_costs(0).reason();
        EXPECT_FALSE(out.alt_costs(0).text().empty()) << name;
        EXPECT_EQ(out.alt_costs(0).text().find("CARDNAME"), std::string::npos) << name;
    }
}

// ALT-COST-ADVERTISE: paying the alternative cost puts a notice in the game log; the full mana cost and a preview
// don't.
TEST_F(AltCostTest, PayingTheAlternativeCostSendsALogNotice)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Forest");
    CAST(spell, "Test Life", p);
    GameEventStorage previewEvents;
    pay(p, spell, previewEvents, Pay{.preview = true, .alt = true});
    EXPECT_TRUE(altNotices(previewEvents).isEmpty());
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.alt = true});
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    const QList<Event_GameLogNotice> notices = altNotices(ges);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices.first().card_id(), spell->getId());
    EXPECT_EQ(notices.first().card_name(), "Test Life");
    EXPECT_EQ(notices.first().reason(), "PayLife<3>");
}

TEST_F(AltCostTest, PayingTheManaCostSendsNoAltNotice)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Night", p);
    setPool(p, "u", 3);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{});
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_TRUE(altNotices(ges).isEmpty());
}

// KW-HARMONIZE: cast from the graveyard for the Harmonize cost, tapping a creature to reduce it by its power, then
// exiling the spell instead of putting it in the graveyard.

TEST_F(AltCostTest, HarmonizeIsPricedFromTheGraveyard)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = castFromGrave(p, "Test Harmonize");
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(spell->getCastFromZone(), QString(ZoneNames::GRAVE));
    GameEventStorage ges;
    Paid preview = pay(p, spell, ges, Pay{.preview = true, .alt = true});
    ASSERT_EQ(preview.code, Response::RespOk);
    EXPECT_TRUE(preview.response.alt_cost_paid());
    EXPECT_EQ(preview.response.cost(), "3 G") << "the Harmonize cost, not the {5}{G} mana cost";
}

TEST_F(AltCostTest, HarmonizeTapsACreatureToReduceItsCostAndUndoUntapsIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = castFromGrave(p, "Test Harmonize");
    ASSERT_NE(spell, nullptr);
    setPool(p, "g", 2);
    GameEventStorage ges;
    Paid asked = pay(p, spell, ges, Pay{.alt = true});
    EXPECT_FALSE(asked.response.paid());
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    ASSERT_EQ(prompt->spec.options.size(), 1) << "the only untapped creature";
    EXPECT_EQ(prompt->spec.options.first().cardId, bear->getId());
    answer(p, 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(pool(p, "g"), 0) << "{3 G} less the bear's power 2 is {1 G}, paid with two green mana";
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_FALSE(bear->getTapped()) << "the undo untaps the creature with the rest of the cast";
    EXPECT_EQ(pool(p, "g"), 2);
}

TEST_F(AltCostTest, DecliningTheHarmonizeTapPaysTheFullCost)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *spell = castFromGrave(p, "Test Harmonize");
    ASSERT_NE(spell, nullptr);
    setPool(p, "g", 5);
    GameEventStorage ges;
    pay(p, spell, ges, Pay{.alt = true});
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    Command_PromptResponse cmd; // no option: the tap is optional
    cmd.set_prompt_id(prompt->promptId);
    ResponseContainer rc(0);
    GameEventStorage answerGes;
    ASSERT_EQ(p->cmdPromptResponse(cmd, rc, answerGes), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(pool(p, "g"), 1) << "the whole {3 G} was paid";
}

/// Answers the open cost question with the option for @p card, or with none for nullptr.
static void pickForCost(Server_Game *game, Server_Player *player, const Server_Card *card)
{
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    Command_PromptResponse cmd;
    cmd.set_prompt_id(prompt->promptId);
    for (int i = 0; card && i < prompt->spec.options.size(); ++i) {
        if (prompt->spec.options[i].cardId == card->getId()) {
            cmd.add_option(i);
        }
    }
    ASSERT_EQ(cmd.option_size(), card ? 1 : 0) << "the card is not offered";
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(player->cmdPromptResponse(cmd, rc, ges), Response::RespOk);
}

// CR 702.51b: Harmonize lowers the cost by the power of one creature, Convoke pays what is left with others.
TEST_F(AltCostTest, HarmonizeAndConvokeUseDifferentCreaturesInOnePayment)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Banner");
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *elf = put(p, "Test Harmony Elf");
    Server_Card *spell = castFromGrave(p, "Test Harmonize");
    ASSERT_TRUE(bear && elf && spell);
    setPool(p, "g", 1);
    GameEventStorage ges;
    pay(p, spell, ges, Pay{.alt = true});
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains("harmonize"));
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 2);
    pickForCost(game, p, bear);
    // {3 G} less 2 is {1 G}: one green floats, the other creature may convoke. The bear is spoken for.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains("convoke"));
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 1);
    EXPECT_FALSE(bear->getTapped()) << "nothing is paid while a question is open";
    pickForCost(game, p, elf);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_TRUE(elf->getTapped());
    EXPECT_EQ(pool(p, "g"), 0);
    EXPECT_EQ(undoMana(p, ges), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_FALSE(elf->getTapped());
    EXPECT_EQ(pool(p, "g"), 1);
}

// The spell is only payable through the reduction: as a Convoke tap the same creature would be worth {1}.
TEST_F(AltCostTest, HarmonizeReductionIsKeptWhenTheSpellHasConvoke)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Banner");
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *spell = castFromGrave(p, "Test Harmonize");
    ASSERT_TRUE(bear && spell);
    setPool(p, "g", 2);
    GameEventStorage ges;
    pay(p, spell, ges, Pay{.alt = true});
    pickForCost(game, p, bear);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no other creature is left to convoke with";
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(pool(p, "g"), 0) << "the bear paid once: {1 G} came from the pool";
}

TEST_F(AltCostTest, ACreatureNotTappedForHarmonizeMayStillConvoke)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Banner");
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *spell = castFromGrave(p, "Test Harmonize");
    ASSERT_TRUE(bear && spell);
    setPool(p, "g", 3);
    GameEventStorage ges;
    pay(p, spell, ges, Pay{.alt = true});
    pickForCost(game, p, nullptr);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains("convoke"));
    pickForCost(game, p, bear);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(pool(p, "g"), 0) << "{3 G}: three from the pool, one from the bear";
}

// The only creature pays with its mana, or is tapped already, so Harmonize has nothing to ask. The Gift question that
// follows is answered for itself and is not taken for the Harmonize tap.
TEST_F(AltCostTest, AGiftQuestionIsNotReadAsAHarmonizeTapThatWasNeverAsked)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *dork = put(p, "Test Harmony Dork");
    ASSERT_NE(dork, nullptr);
    dork->setSummoningSick(false);
    Server_Card *spell = castFromGrave(p, "Test Harmony Gift");
    ASSERT_NE(spell, nullptr);
    const int opponent = players[1]->getPlayerId();
    for (const auto &[promised, tappedBefore] :
         {std::pair{-1, false}, std::pair{opponent, false}, std::pair{-1, true}, std::pair{opponent, true}}) {
        dork->setTapped(tappedBefore);
        setPool(p, "g", tappedBefore ? 1 : 0);
        GameEventStorage ges;
        pay(p, spell, ges, Pay{.alt = true, .sources = tappedBefore ? QList<int>{} : QList<int>{dork->getId()}});
        const PendingResolve *prompt = game->getPendingResolve();
        ASSERT_NE(prompt, nullptr);
        ASSERT_TRUE(prompt->spec.text.contains("gift")) << prompt->spec.text.toStdString();
        EXPECT_EQ(prompt->spec.min, 1) << "no gift is an option of its own";
        int index = -1;
        for (int i = 0; i < prompt->spec.options.size(); ++i) {
            index = prompt->spec.options[i].key == QStringLiteral("p%1").arg(promised) ? i : index;
        }
        ASSERT_GE(index, 0);
        answer(p, index);
        EXPECT_EQ(game->getPendingResolve(), nullptr) << "asked once";
        EXPECT_TRUE(dork->getTapped());
        EXPECT_EQ(spell->getGiftPromisedTo(), promised);
        ASSERT_EQ(undoMana(p, ges), Response::RespOk);
        EXPECT_EQ(dork->getTapped(), tappedBefore);
    }
}

// The same for Improvise: the creature tapped for Harmonize need not be an artifact, and is no Improvise tap.
TEST_F(AltCostTest, HarmonizeAndImproviseAreAskedSeparately)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Statuary");
    Server_Card *bear = put(p, "Test Bear");
    Server_Card *golem = put(p, "Test Harmony Golem");
    Server_Card *spell = castFromGrave(p, "Test Harmonize");
    ASSERT_TRUE(bear && golem && spell);
    setPool(p, "g", 1);
    GameEventStorage ges;
    pay(p, spell, ges, Pay{.alt = true});
    pickForCost(game, p, bear);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains("improvise"));
    pickForCost(game, p, golem);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_TRUE(golem->getTapped());
    EXPECT_EQ(pool(p, "g"), 0);
}

TEST_F(AltCostTest, HarmonizeSpellIsExiledWhenItResolvesAndUndoRestoresIt)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = castFromGrave(p, "Test Harmonize");
    ASSERT_NE(spell, nullptr);
    const int id = spell->getId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::EXILE)->getCard(id), nullptr) << "exiled, not put into the graveyard";
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCard(id), nullptr);
    EXPECT_TRUE(zone(p, ZoneNames::STACK)->getCards().isEmpty());
    const QList<Event_GameLogNotice> notices = exileNotices(ges);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices.first().reason(), "harmonize");
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(p, undoGes), Response::RespOk);
    EXPECT_TRUE(zone(p, ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_EQ(zone(p, ZoneNames::STACK)->getCards().size(), 1);
}

TEST_F(AltCostTest, AHarmonizeSpellSentToHandIsExiledInstead)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = castFromGrave(p, "Test Harmonize");
    ASSERT_NE(spell, nullptr);
    Server_Card *reprieve = put(p, "Test Reprieve", ZoneNames::STACK);
    ASSERT_NE(reprieve, nullptr);
    ASSERT_EQ(arrow(p, reprieve, spell), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, reprieve, ges), Response::RespOk);
    int exiled = 0;
    int inHand = 0;
    for (const Server_Card *card : zone(p, ZoneNames::EXILE)->getCards()) {
        exiled += card->getName() == QLatin1String("Test Harmonize") ? 1 : 0;
    }
    for (const Server_Card *card : zone(p, ZoneNames::HAND)->getCards()) {
        inHand += card->getName() == QLatin1String("Test Harmonize") ? 1 : 0;
    }
    EXPECT_EQ(exiled, 1) << "a Harmonize spell leaves the stack into exile, not the hand";
    EXPECT_EQ(inHand, 0);
}

TEST_F(AltCostTest, HarmonizeCastFromHandGoesToTheGraveyard)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Harmonize", p);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1);
    EXPECT_TRUE(zone(p, ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_TRUE(exileNotices(ges).isEmpty());
}

TEST_F(AltCostTest, HarmonizeWithNoCreatureToTapPaysTheCostAsIs)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = castFromGrave(p, "Test Harmonize");
    ASSERT_NE(spell, nullptr);
    setPool(p, "g", 4);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.alt = true});
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nothing to ask";
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(pool(p, "g"), 0) << "{3 G} is four mana";
}

// KW-SNEAK: an alternative cost usable only during the declare blockers step, returning an unblocked attacker.

TEST_F(AltCostTest, SneakIsRefusedOutsideTheDeclareBlockersStep)
{
    startGame(); // first main phase
    Server_Player *p = players[0];
    CAST(spell, "Test Sneak", p);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.alt = true});
    EXPECT_FALSE(paid.response.paid());
    EXPECT_TRUE(paid.hasIssueContaining("declare blockers"))
        << paid.response.DebugString() << " notice: " << refusalNotice(ges).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(AltCostTest, SneakIsRefusedWithoutAnUnblockedAttacker)
{
    startGame();
    Server_Player *p = players[0];
    game->setActivePhase(6); // declare blockers, but nothing is attacking
    CAST(spell, "Test Sneak", p);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.alt = true});
    EXPECT_FALSE(paid.response.paid());
    EXPECT_TRUE(paid.hasIssueContaining("unblocked attacker")) << paid.response.DebugString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(AltCostTest, SneakReturnsTheAttackerAndThePermanentEntersTappedAttacking)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    attack(bear);
    CAST(spell, "Test Sneak", p);
    const int spellId = spell->getId();
    setPool(p, "u", 1);
    setPool(p, "g", 1);
    GameEventStorage ges;
    Paid asked = pay(p, spell, ges, Pay{.alt = true});
    ASSERT_FALSE(asked.response.paid());
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr) << "the attacker to return is asked for; notice: " << refusalNotice(ges).toStdString();
    ASSERT_EQ(prompt->spec.options.size(), 1);
    EXPECT_EQ(prompt->spec.options.first().cardId, bear->getId());
    answer(p, 0);
    EXPECT_EQ(pool(p, "u"), 0);
    EXPECT_EQ(pool(p, "g"), 0);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(bear->getId()), nullptr) << "the attacker went back to hand";
    EXPECT_EQ(game->getCombat().findAttack(0, bear->getId()), nullptr);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolveCommand(p, spell, resolveGes), Response::RespOk);
    Server_Card *entered = zone(p, ZoneNames::TABLE)->getCard(spellId);
    ASSERT_NE(entered, nullptr) << "the creature spell resolved onto the battlefield";
    EXPECT_EQ(entered->getName(), QString("Test Sneak"));
    EXPECT_TRUE(entered->getTapped()) << "Sneak enters tapped";
    EXPECT_TRUE(entered->getAttacking());
    const CombatAttack *entry = game->getCombat().findAttack(0, entered->getId());
    ASSERT_NE(entry, nullptr) << "it entered attacking";
    EXPECT_EQ(entry->defenderPlayerId, 1);
    EXPECT_TRUE(entry->enteredAttacking) << "put onto the battlefield attacking, so no attack triggers";
    EXPECT_TRUE(game->getCombat().getNinjutsuDefenders().isEmpty()) << "the pending defender was used";
}

TEST_F(AltCostTest, UndoingTheSneakPaymentPutsTheAttackerBackAttacking)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    attack(bear);
    CAST(spell, "Test Sneak", p);
    setPool(p, "u", 1);
    setPool(p, "g", 1);
    GameEventStorage ges;
    pay(p, spell, ges, Pay{.alt = true});
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, 0);
    ASSERT_NE(zone(p, ZoneNames::HAND)->getCard(bear->getId()), nullptr);
    GameEventStorage undoGes;
    ASSERT_EQ(undoMana(p, undoGes), Response::RespOk);
    ASSERT_EQ(zone(p, ZoneNames::TABLE)->getCards().size(), 1);
    Server_Card *restored = zone(p, ZoneNames::TABLE)->getCards().first();
    EXPECT_EQ(restored->getName(), QString("Test Bear"));
    const CombatAttack *entry = game->getCombat().findAttack(0, restored->getId());
    ASSERT_NE(entry, nullptr) << "undo puts the attacker back in combat";
    EXPECT_EQ(entry->defenderPlayerId, 1);
    EXPECT_TRUE(game->getCombat().getNinjutsuDefenders().isEmpty());
    EXPECT_EQ(pool(p, "u"), 1) << "the mana came back too";
}

TEST_F(AltCostTest, SneakOnASorceryReturnsTheAttackerWithoutEntering)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    attack(bear);
    CAST(spell, "Test Sneak Spell", p);
    setPool(p, "u", 1);
    GameEventStorage ges;
    pay(p, spell, ges, Pay{.alt = true});
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(p, 0);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(bear->getId()), nullptr);
    EXPECT_EQ(pool(p, "u"), 0);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(p, spell, resolveGes), Response::RespOk);
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCards().size(), 1) << "a sorcery just resolves";
    EXPECT_TRUE(game->getCombat().getAttacks().isEmpty());
}

TEST_F(AltCostTest, TheSneakPickListsOnlyUnblockedAttackers)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *blocked = put(p, "Test Bear");
    Server_Card *open = put(p, "Test Scout");
    Server_Card *blocker = put(players[1], "Test Bear");
    ASSERT_NE(blocked, nullptr);
    ASSERT_NE(open, nullptr);
    ASSERT_NE(blocker, nullptr);
    game->setActivePhase(5);
    declareAttacker(blocked);
    declareAttacker(open);
    confirmAttackers();
    declareBlocker(blocker, blocked);
    confirmBlockers();
    CAST(spell, "Test Sneak", p);
    setPool(p, "u", 1);
    setPool(p, "g", 1);
    GameEventStorage ges;
    Paid asked = pay(p, spell, ges, Pay{.alt = true});
    ASSERT_FALSE(asked.response.paid());
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    ASSERT_EQ(prompt->spec.options.size(), 1) << "the blocked attacker can't pay";
    EXPECT_EQ(prompt->spec.options.first().cardId, open->getId());
}

TEST_F(AltCostTest, SneakCardCastDuringDeclareBlockersForItsNormalCostIsRefusedByTiming)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *bear = put(p, "Test Bear");
    ASSERT_NE(bear, nullptr);
    attack(bear); // declare blockers, with an unblocked attacker
    CAST(spell, "Test Sneak", p);
    setPool(p, "u", 1);
    setPool(p, "x", 3); // its normal cost, {3}{U}
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges); // no alt_cost: the printed keyword does not open the window
    EXPECT_EQ(paid.code, Response::RespContextError);
    EXPECT_TRUE(refusalNotice(ges).contains("sorcery speed")) << refusalNotice(ges).toStdString();
}

TEST_F(AltCostTest, SneakEnterUsesTheCastersPermanentNotAnOpponentsCardWithTheSameId)
{
    startGame();
    game->setActivePlayer(1);
    Server_Player *caster = players[1];
    Server_Card *bear = put(caster, "Test Bear");
    ASSERT_NE(bear, nullptr);
    game->setActivePhase(5);
    {
        Command_DeclareAttacker decl;
        decl.set_card_id(bear->getId());
        decl.set_defender_player_id(0);
        decl.set_defender_card_id(-1);
        decl.set_force(true);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(caster->cmdDeclareAttacker(decl, rc, ges), Response::RespOk);
    }
    {
        GameEventStorage ges;
        ASSERT_EQ(confirm(caster, Command_ConfirmCombat::ATTACKERS, ges), Response::RespOk);
    }
    game->setActivePhase(6);
    {
        GameEventStorage ges;
        ASSERT_EQ(confirm(players[0], Command_ConfirmCombat::BLOCKERS, ges), Response::RespOk);
    }
    CAST(spell, "Test Sneak", caster);
    const int spellId = spell->getId();
    // Card ids are only unique per player: the opponent has a permanent with the spell's id.
    Server_Card *decoy = putById(players[0], spellId);
    ASSERT_NE(decoy, nullptr) << "the opponent has a card with the same id";
    setPool(caster, "u", 1);
    setPool(caster, "g", 1);
    GameEventStorage ges;
    Paid asked = pay(caster, spell, ges, Pay{.alt = true});
    ASSERT_FALSE(asked.response.paid());
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(caster, 0);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolveCommand(caster, spell, resolveGes), Response::RespOk);
    EXPECT_FALSE(decoy->getTapped()) << "the opponent's permanent is not the entering one";
    EXPECT_FALSE(decoy->getAttacking());
    Server_Card *entered = zone(caster, ZoneNames::TABLE)->getCard(spellId);
    ASSERT_NE(entered, nullptr) << "the creature spell resolved onto the battlefield";
    EXPECT_TRUE(entered->getTapped()) << "Sneak enters tapped";
    EXPECT_TRUE(entered->getAttacking());
    EXPECT_TRUE(game->getCombat().getNinjutsuDefenders().isEmpty()) << "the pending defender was used";
}

// CAST-OPTION: the cast-option list is the one record used for pricing, client offers and stack-leave.
namespace
{
QStringList optionKeys(const QList<serverrules::CastOption> &options)
{
    QStringList keys;
    for (const serverrules::CastOption &option : options) {
        keys << option.key;
    }
    return keys;
}

QString optionKey(const QList<serverrules::CastOption> &options,
                  std::function<bool(const serverrules::CastOption &)> pick)
{
    for (const serverrules::CastOption &option : options) {
        if (pick(option)) {
            return option.key;
        }
    }
    return {};
}
} // namespace

TEST_F(AltCostTest, EveryCastRouteStoresACastOption)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Harmonize", p);
    EXPECT_FALSE(spell->getCastOption().isEmpty()) << "the move onto the stack stored a cast option";
    EXPECT_FALSE(spell->getCastOptionExilesOnLeave());
}

TEST_F(AltCostTest, OmniscienceStyleWaiverIsOfferedForAHandCastAndPricedFree)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Omni");
    Server_Card *card = put(p, "Test Blue Card", ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    // The list reaches clients through Response_CardSupport.alt_costs, with the key to send back.
    Command_QueryCardSupport query;
    query.set_card_name("Test Blue Card");
    query.set_card_id(card->getId());
    ResponseContainer rc(0);
    ASSERT_EQ(p->cmdQueryCardSupport(query, rc), Response::RespOk);
    auto *support = dynamic_cast<Response_CardSupport *>(rc.getResponseExtension());
    ASSERT_NE(support, nullptr);
    QStringList listed;
    for (const auto &entry : support->alt_costs()) {
        if (entry.has_option()) {
            listed << QString::fromStdString(entry.option());
        }
    }
    EXPECT_TRUE(listed.contains(QStringLiteral("normal"))) << listed.join(',').toStdString();

    move(p, card, ZoneNames::HAND, ZoneNames::STACK);
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCard(card->getId());
    ASSERT_NE(spell, nullptr);
    const QList<serverrules::CastOption> options = serverrules::castOptionsFor(game, server.library, p, spell);
    EXPECT_TRUE(optionKeys(options).contains(QStringLiteral("normal"))) << optionKeys(options).join(',').toStdString();
    const QString freeKey = optionKey(options, [](const serverrules::CastOption &o) { return o.free; });
    ASSERT_FALSE(freeKey.isEmpty()) << optionKeys(options).join(',').toStdString();
    EXPECT_TRUE(listed.contains(freeKey)) << listed.join(',').toStdString();

    GameEventStorage normalGes;
    Paid normal = pay(p, spell, normalGes, Pay{.preview = true});
    ASSERT_EQ(normal.code, Response::RespOk) << normal.response.DebugString();
    EXPECT_EQ(normal.response.cost(), "U") << "a request naming nothing keeps the normal cost";
    EXPECT_EQ(normal.response.cast_option(), "normal");

    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.preview = true, .castOption = freeKey});
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    EXPECT_EQ(paid.response.cost(), "0");
    EXPECT_EQ(paid.response.cast_option(), freeKey.toStdString());
    EXPECT_EQ(pool(p, "u"), 0) << "preview changed nothing";
}

TEST_F(AltCostTest, ARequestWithoutCastOptionUsesTheNormalCostWhenItIsPossible)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Stack Alt", ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    move(p, card, ZoneNames::HAND, ZoneNames::STACK);
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCard(card->getId());
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.preview = true});
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    EXPECT_EQ(paid.response.cost(), "2 U") << "no cast_option still means the normal cost";
    EXPECT_EQ(paid.response.cast_option(), "normal");
    EXPECT_FALSE(paid.response.alt_cost_paid());
}

TEST_F(AltCostTest, ARequestWithoutCastOptionFromAnotherZoneDoesNotPickAnAlternative)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *card = put(p, "Test Stack Alt", ZoneNames::EXILE);
    ASSERT_NE(card, nullptr);
    move(p, card, ZoneNames::EXILE, ZoneNames::STACK);
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCard(card->getId());
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.preview = true});
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    EXPECT_EQ(paid.response.cost(), "2 U") << "an alternative cost is never picked unless asked for";
    EXPECT_EQ(paid.response.cast_option(), "normal");
}

TEST_F(AltCostTest, APlainPermissionDoesNotMakeANormalCastAmbiguous)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Will");
    Server_Card *card = put(p, "Test Blue Card", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    move(p, card, ZoneNames::GRAVE, ZoneNames::STACK);
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCard(card->getId());
    ASSERT_NE(spell, nullptr);
    setPool(p, "u", 1);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges);
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    EXPECT_TRUE(paid.response.paid());
    EXPECT_EQ(paid.response.cost(), "U");
    EXPECT_EQ(paid.response.cast_option(), "normal");
}

TEST_F(AltCostTest, BreachEscapeOfAFlashbackCardIsChosenAndGoesToTheGraveyard)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Breach");
    Server_Card *card = put(p, "Test Flash Spell", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    // Three other cards for the Escape exile cost.
    ASSERT_NE(put(p, "Test Bear", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(put(p, "Test Scout", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(put(p, "Test Blue Card", ZoneNames::GRAVE), nullptr);
    move(p, card, ZoneNames::GRAVE, ZoneNames::STACK);
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCard(card->getId());
    ASSERT_NE(spell, nullptr);
    const QList<serverrules::CastOption> options = serverrules::castOptionsFor(game, server.library, p, spell);
    const QStringList keys = optionKeys(options);
    EXPECT_TRUE(keys.contains(QStringLiteral("kw:Flashback:0"))) << keys.join(',').toStdString();
    const QString escapeKey = optionKey(options, [](const serverrules::CastOption &o) {
        return o.kind == serverrules::CastOptionKind::GraveyardKeyword && o.spec.kind == rules::AltCastSpec::Escape;
    });
    ASSERT_FALSE(escapeKey.isEmpty()) << keys.join(',').toStdString();

    GameEventStorage unnamedGes;
    Paid noOption = pay(p, spell, unnamedGes, Pay{.preview = true});
    ASSERT_EQ(noOption.code, Response::RespOk) << noOption.response.DebugString();
    EXPECT_EQ(noOption.response.cost(), "2 R") << "nothing named keeps develop's order: Flashback comes first";
    EXPECT_EQ(noOption.response.cast_option(), "kw:Flashback:0");

    GameEventStorage choosePreview;
    Paid chosen = pay(p, spell, choosePreview, Pay{.preview = true, .castOption = escapeKey});
    ASSERT_EQ(chosen.code, Response::RespOk) << chosen.response.DebugString();
    EXPECT_EQ(chosen.response.cost(), "R") << "Escape costs the card's mana cost plus exiling three other cards";
    GameEventStorage flashbackPreview;
    Paid flashback =
        pay(p, spell, flashbackPreview, Pay{.preview = true, .castOption = QStringLiteral("kw:Flashback:0")});
    ASSERT_EQ(flashback.code, Response::RespOk) << flashback.response.DebugString();
    EXPECT_EQ(flashback.response.cost(), "2 R");

    // Pay by Escape and resolve: the spell goes to the graveyard (Escape does not exile it, CR 702.138).
    setPool(p, "r", 1);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.castOption = escapeKey, .hasPayment = true, .r = 1});
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    Command_PromptResponse answerCmd;
    answerCmd.set_prompt_id(prompt->promptId);
    for (int i = 0; i < 3; ++i) {
        answerCmd.add_option(i);
    }
    ResponseContainer rcAnswer(0);
    GameEventStorage answerGes;
    ASSERT_EQ(p->cmdPromptResponse(answerCmd, rcAnswer, answerGes), Response::RespOk);
    EXPECT_EQ(spell->getCastOption(), escapeKey);
    EXPECT_FALSE(spell->getCastOptionExilesOnLeave());
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(p, spell, resolveGes), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::GRAVE)->getCard(card->getId()), nullptr) << "Escape is not exiled";
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCard(card->getId()), nullptr);
}

/// #4594, CR 607.2a: the cards Underworld Breach's granted Escape exiles are not exiled with the escaped Oblivion Ring.
/// When the Ring leaves, only the permanent it exiled returns; the escape cards stay in exile.
TEST_F(AltCostTest, GrantedEscapeExileIsNotExiledWithTheEscapedOblivionRing)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Underworld Breach");
    Server_Card *bear = put(players[1], "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *card = put(p, "Oblivion Ring", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    ASSERT_NE(put(p, "Test Scout", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(put(p, "Test Blue Card", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(put(p, "Test Flash Spell", ZoneNames::GRAVE), nullptr);
    move(p, card, ZoneNames::GRAVE, ZoneNames::STACK);
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCard(card->getId());
    ASSERT_NE(spell, nullptr);
    const QList<serverrules::CastOption> options = serverrules::castOptionsFor(game, server.library, p, spell);
    const QString escapeKey = optionKey(options, [](const serverrules::CastOption &o) {
        return o.kind == serverrules::CastOptionKind::GraveyardKeyword && o.spec.kind == rules::AltCastSpec::Escape;
    });
    ASSERT_FALSE(escapeKey.isEmpty()) << optionKeys(options).join(',').toStdString();
    setPool(p, "w", 3);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.castOption = escapeKey, .hasPayment = true, .w = 3});
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    const PendingResolve *prompt = game->getPendingResolve();
    ASSERT_NE(prompt, nullptr);
    Command_PromptResponse answerCmd;
    answerCmd.set_prompt_id(prompt->promptId);
    for (int i = 0; i < 3; ++i) {
        answerCmd.add_option(i);
    }
    ResponseContainer rcAnswer(0);
    GameEventStorage answerGes;
    ASSERT_EQ(p->cmdPromptResponse(answerCmd, rcAnswer, answerGes), Response::RespOk);
    ASSERT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 3);
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    game->offerTriggers(ges);

    const auto offerOn = [&]() -> Server_Card * {
        for (Server_Card *each : zone(p, ZoneNames::STACK)->getCards()) {
            if (each->isOfferedTrigger()) {
                return each;
            }
        }
        return nullptr;
    };
    Server_Card *enters = offerOn();
    ASSERT_NE(enters, nullptr);
    ASSERT_EQ(arrow(p, enters, bear), Response::RespOk);
    ASSERT_EQ(resolve(p, enters, ges), Response::RespOk);
    ASSERT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 1) << "the Ring exiled the Bear";

    // The Ring is destroyed: its leave trigger returns what it exiled.
    GameCommand command;
    auto *dies = command.MutableExtension(Command_MoveCard::ext);
    dies->set_start_player_id(p->getPlayerId());
    dies->set_start_zone(ZoneNames::TABLE);
    dies->mutable_cards_to_move()->add_card()->set_card_id(spell->getId());
    dies->set_target_player_id(p->getPlayerId());
    dies->set_target_zone(ZoneNames::GRAVE);
    dies->set_x(0);
    dies->set_y(0);
    ResponseContainer rc(0);
    ASSERT_EQ(p->processGameCommand(command, rc, ges), Response::RespOk);
    Server_Card *leaves = offerOn();
    ASSERT_NE(leaves, nullptr);
    ASSERT_EQ(resolve(p, leaves, ges), Response::RespOk);
    EXPECT_TRUE(zone(players[1], ZoneNames::EXILE)->getCards().isEmpty());
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 1) << "the Bear returned";
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCards().size(), 3) << "the escape cards stay in exile";
}

TEST_F(AltCostTest, FlashbackCardUnderYawgmothsWillCanBeCastForItsManaCostAndStaysInGrave)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Will");
    Server_Card *card = put(p, "Test Flash Spell", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    move(p, card, ZoneNames::GRAVE, ZoneNames::STACK);
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCard(card->getId());
    ASSERT_NE(spell, nullptr);
    const QList<serverrules::CastOption> options = serverrules::castOptionsFor(game, server.library, p, spell);
    const QStringList keys = optionKeys(options);
    EXPECT_TRUE(keys.contains(QStringLiteral("normal"))) << keys.join(',').toStdString();
    EXPECT_TRUE(keys.contains(QStringLiteral("kw:Flashback:0"))) << keys.join(',').toStdString();
    GameEventStorage optionlessGes;
    Paid noOption = pay(p, spell, optionlessGes, Pay{.preview = true});
    ASSERT_EQ(noOption.code, Response::RespOk) << noOption.response.DebugString();
    EXPECT_EQ(noOption.response.cost(), "R") << "a request naming nothing keeps the normal cost";
    EXPECT_EQ(noOption.response.cast_option(), "normal");

    setPool(p, "r", 1);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.castOption = QStringLiteral("normal")});
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    EXPECT_TRUE(paid.response.paid()) << paid.response.DebugString();
    EXPECT_EQ(paid.response.cost(), "R");
    EXPECT_EQ(paid.response.cast_option(), "normal");
    EXPECT_FALSE(spell->getCastOptionExilesOnLeave());
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(p, spell, resolveGes), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::GRAVE)->getCard(card->getId()), nullptr) << "normal cast goes to the graveyard";
    EXPECT_EQ(zone(p, ZoneNames::EXILE)->getCard(card->getId()), nullptr);
}

TEST_F(AltCostTest, BeamMeUpIsNotChargedUnderYawgmothsWill)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Will");
    Server_Card *card = put(p, "Test Beamer", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    move(p, card, ZoneNames::GRAVE, ZoneNames::STACK);
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCard(card->getId());
    ASSERT_NE(spell, nullptr);
    const QList<serverrules::CastOption> options = serverrules::castOptionsFor(game, server.library, p, spell);
    const QStringList keys = optionKeys(options);
    EXPECT_TRUE(keys.contains(QStringLiteral("normal"))) << keys.join(',').toStdString();
    EXPECT_TRUE(keys.contains(QStringLiteral("kw:BeamMeUp:0"))) << keys.join(',').toStdString();
    GameEventStorage previewGes;
    Paid normal = pay(p, spell, previewGes, Pay{.preview = true, .castOption = QStringLiteral("normal")});
    ASSERT_EQ(normal.code, Response::RespOk) << normal.response.DebugString();
    EXPECT_EQ(normal.response.cost(), "3 R");
    setPool(p, "r", 4);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.castOption = QStringLiteral("normal")});
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    EXPECT_TRUE(paid.response.paid());
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no creature return is asked for";
}

TEST_F(AltCostTest, FistStyleGrantedCostBesideTheSpellsOwnAltAreBothOfferedAndPicked)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Storm");
    Server_Card *card = put(p, "Test Own Alt Bear", ZoneNames::HAND);
    ASSERT_NE(card, nullptr);
    // The client asks about the card in hand: alt_costs carries both options with their keys.
    Command_QueryCardSupport query;
    query.set_card_name("Test Own Alt Bear");
    query.set_card_id(card->getId());
    ResponseContainer rc(0);
    ASSERT_EQ(p->cmdQueryCardSupport(query, rc), Response::RespOk);
    auto *support = dynamic_cast<Response_CardSupport *>(rc.getResponseExtension());
    ASSERT_NE(support, nullptr);
    QStringList listed;
    for (const auto &entry : support->alt_costs()) {
        if (entry.has_option()) {
            listed << QString::fromStdString(entry.option());
        }
    }
    EXPECT_TRUE(listed.contains(QStringLiteral("alt:0"))) << listed.join(',').toStdString();
    EXPECT_TRUE(listed.contains(QStringLiteral("granted-alt:0"))) << listed.join(',').toStdString();
    EXPECT_TRUE(listed.contains(QStringLiteral("normal"))) << listed.join(',').toStdString();

    move(p, card, ZoneNames::HAND, ZoneNames::STACK);
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCard(card->getId());
    ASSERT_NE(spell, nullptr);
    GameEventStorage ownGes;
    Paid own = pay(p, spell, ownGes, Pay{.preview = true, .castOption = QStringLiteral("alt:0")});
    ASSERT_EQ(own.code, Response::RespOk) << own.response.DebugString();
    EXPECT_EQ(own.response.cost(), "G");
    EXPECT_TRUE(own.response.alt_cost_paid());
    GameEventStorage grantedGes;
    Paid granted = pay(p, spell, grantedGes, Pay{.preview = true, .castOption = QStringLiteral("granted-alt:0")});
    ASSERT_EQ(granted.code, Response::RespOk) << granted.response.DebugString();
    EXPECT_EQ(granted.response.cost(), "0");
    EXPECT_TRUE(granted.response.alt_cost_paid());
    GameEventStorage payGes;
    Paid paid = pay(p, spell, payGes, Pay{.castOption = QStringLiteral("granted-alt:0")});
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    EXPECT_TRUE(paid.response.paid());
    EXPECT_EQ(paid.response.cast_option(), "granted-alt:0");
}

TEST_F(AltCostTest, FreePermissionFromExileIsChosenWithoutACastOption)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Voidwalker");
    Server_Card *card = put(p, "Test Big Beast", ZoneNames::EXILE);
    ASSERT_NE(card, nullptr);
    move(p, card, ZoneNames::EXILE, ZoneNames::STACK);
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCard(card->getId());
    ASSERT_NE(spell, nullptr);
    const QList<serverrules::CastOption> options = serverrules::castOptionsFor(game, server.library, p, spell);
    const QStringList keys = optionKeys(options);
    const QString freeKey = optionKey(options, [](const serverrules::CastOption &o) { return o.free; });
    ASSERT_FALSE(freeKey.isEmpty()) << keys.join(',').toStdString();
    EXPECT_FALSE(keys.contains(QStringLiteral("normal")))
        << "a free permission is the only possible option: " << keys.join(',').toStdString();

    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.preview = true});
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    EXPECT_EQ(paid.response.cost(), "0") << "no cast_option cast through the free permission";
    EXPECT_EQ(paid.response.cast_option(), freeKey.toStdString());
    EXPECT_FALSE(paid.response.alt_cost_paid());
    EXPECT_TRUE(paid.hasIssueContaining("without paying its mana cost"));
}

TEST_F(AltCostTest, FreePermissionBeatsAPlainPermissionWithoutACastOption)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Will");
    put(p, "Test Free Caster");
    Server_Card *card = put(p, "Test Blue Card", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    move(p, card, ZoneNames::GRAVE, ZoneNames::STACK);
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCard(card->getId());
    ASSERT_NE(spell, nullptr);
    const QList<serverrules::CastOption> options = serverrules::castOptionsFor(game, server.library, p, spell);
    const QStringList keys = optionKeys(options);
    const QString freeKey = optionKey(options, [](const serverrules::CastOption &o) { return o.free; });
    ASSERT_FALSE(freeKey.isEmpty()) << keys.join(',').toStdString();
    EXPECT_TRUE(keys.contains(QStringLiteral("normal")))
        << "the plain permission still offers the normal cost: " << keys.join(',').toStdString();

    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.preview = true});
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    EXPECT_EQ(paid.response.cost(), "0") << "the free permission wins when nothing is named, as on develop";
    EXPECT_EQ(paid.response.cast_option(), freeKey.toStdString());

    GameEventStorage normalGes;
    Paid normal = pay(p, spell, normalGes, Pay{.preview = true, .castOption = QStringLiteral("normal")});
    ASSERT_EQ(normal.code, Response::RespOk) << normal.response.DebugString();
    EXPECT_EQ(normal.response.cost(), "U");
    EXPECT_EQ(normal.response.cast_option(), "normal");
}

TEST_F(AltCostTest, CheaperAltManaPermissionIsChargedWithoutACastOption)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Two Caster");
    Server_Card *card = put(p, "Test Big Beast", ZoneNames::EXILE);
    ASSERT_NE(card, nullptr);
    move(p, card, ZoneNames::EXILE, ZoneNames::STACK);
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCard(card->getId());
    ASSERT_NE(spell, nullptr);
    QList<serverrules::CastOption> options = serverrules::castOptionsFor(game, server.library, p, spell);
    QString altKey = optionKey(options, [](const serverrules::CastOption &o) {
        return o.kind == serverrules::CastOptionKind::Permission && !o.altMana.isEmpty();
    });
    ASSERT_FALSE(altKey.isEmpty()) << optionKeys(options).join(',').toStdString();
    EXPECT_FALSE(optionKeys(options).contains(QStringLiteral("normal")))
        << "the {2} permission is the only possible option";

    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.preview = true});
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    EXPECT_EQ(paid.response.cost(), "2") << "no cast_option cast through the {2} permission";
    EXPECT_EQ(paid.response.cast_option(), altKey.toStdString());
    EXPECT_TRUE(paid.hasIssueContaining("cast for the alternative mana cost 2"));

    // Beside a plain permission the cheaper {2} permission still wins when nothing is named.
    put(p, "Test Plain Exile Caster");
    options = serverrules::castOptionsFor(game, server.library, p, spell);
    EXPECT_TRUE(optionKeys(options).contains(QStringLiteral("normal"))) << optionKeys(options).join(',').toStdString();
    GameEventStorage bothGes;
    Paid cheaper = pay(p, spell, bothGes, Pay{.preview = true});
    ASSERT_EQ(cheaper.code, Response::RespOk) << cheaper.response.DebugString();
    EXPECT_EQ(cheaper.response.cost(), "2");
    EXPECT_EQ(cheaper.response.cast_option(), altKey.toStdString());
}

TEST_F(AltCostTest, ExplicitAltCostFalseKeepsTheGraveyardKeyword)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = castFromGrave(p, "Test Flash Spell");
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    Paid preview = pay(p, spell, ges, Pay{.preview = true, .altFalse = true});
    ASSERT_EQ(preview.code, Response::RespOk) << preview.response.DebugString();
    EXPECT_EQ(preview.response.cost(), "2 R");
    EXPECT_EQ(preview.response.cast_option(), "kw:Flashback:0") << "alt_cost = false means the same as leaving it out";
}

TEST_F(AltCostTest, PriceOnlyFreeLineDoesNotOverrideFlashback)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Price Only");
    Server_Card *card = put(p, "Test Flash Spell", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    move(p, card, ZoneNames::GRAVE, ZoneNames::STACK);
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCard(card->getId());
    ASSERT_NE(spell, nullptr);
    const QList<serverrules::CastOption> options = serverrules::castOptionsFor(game, server.library, p, spell);
    EXPECT_FALSE(optionKey(options, [](const serverrules::CastOption &o) { return o.priceOnly && o.free; }).isEmpty())
        << optionKeys(options).join(',').toStdString();
    GameEventStorage previewGes;
    Paid preview = pay(p, spell, previewGes, Pay{.preview = true});
    ASSERT_EQ(preview.code, Response::RespOk) << preview.response.DebugString();
    EXPECT_EQ(preview.response.cost(), "2 R") << "the Flashback cost, not 0";
    EXPECT_EQ(preview.response.cast_option(), "kw:Flashback:0");
    setPool(p, "r", 3);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{});
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    EXPECT_TRUE(paid.response.paid()) << paid.response.DebugString();
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(p, spell, resolveGes), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::EXILE)->getCard(card->getId()), nullptr)
        << "a Flashback cast is exiled after resolving";
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCard(card->getId()), nullptr);
}

TEST_F(AltCostTest, PriceOnlyFreeLineIsNotStoredForAHandPaidFlashback)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Price Only");
    Server_Card *card = put(p, "Test Flash Spell", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    move(p, card, ZoneNames::GRAVE, ZoneNames::STACK);
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCard(card->getId());
    ASSERT_NE(spell, nullptr);
    EXPECT_EQ(spell->getCastOption(), QStringLiteral("kw:Flashback:0"))
        << "the stored option must be the keyword, not the price-only line";
    EXPECT_TRUE(spell->getCastOptionExilesOnLeave());
    setPool(p, "r", 3);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.hasPayment = true, .r = 3});
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    ASSERT_TRUE(paid.response.paid()) << paid.response.DebugString();
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(p, spell, resolveGes), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::EXILE)->getCard(card->getId()), nullptr) << "a hand-paid Flashback spell still exiles";
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCard(card->getId()), nullptr);
}

TEST_F(AltCostTest, PriceOnlyFreeLineDoesNotWaiveANormalCast)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Price Only");
    Server_Card *card = put(p, "Test Blue Card", ZoneNames::EXILE);
    ASSERT_NE(card, nullptr);
    move(p, card, ZoneNames::EXILE, ZoneNames::STACK);
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCard(card->getId());
    ASSERT_NE(spell, nullptr);
    const QList<serverrules::CastOption> options = serverrules::castOptionsFor(game, server.library, p, spell);
    EXPECT_FALSE(optionKey(options, [](const serverrules::CastOption &o) { return o.priceOnly && o.free; }).isEmpty())
        << "it stays in the list for a client that names it";
    GameEventStorage ges;
    Paid preview = pay(p, spell, ges, Pay{.preview = true});
    ASSERT_EQ(preview.code, Response::RespOk) << preview.response.DebugString();
    EXPECT_EQ(preview.response.cost(), "U");
    EXPECT_EQ(preview.response.cast_option(), "normal");
}

TEST_F(AltCostTest, PrintedEscapeIsChosenOverABreachGrant)
{
    startGame();
    Server_Player *p = players[0];
    put(p, "Test Breach");
    Server_Card *card = put(p, "Test Escape Spell", ZoneNames::GRAVE);
    ASSERT_NE(card, nullptr);
    ASSERT_NE(put(p, "Test Bear", ZoneNames::GRAVE), nullptr);
    ASSERT_NE(put(p, "Test Scout", ZoneNames::GRAVE), nullptr);
    move(p, card, ZoneNames::GRAVE, ZoneNames::STACK);
    Server_Card *spell = zone(p, ZoneNames::STACK)->getCard(card->getId());
    ASSERT_NE(spell, nullptr);
    const QList<serverrules::CastOption> options = serverrules::castOptionsFor(game, server.library, p, spell);
    const QStringList keys = optionKeys(options);
    EXPECT_TRUE(keys.contains(QStringLiteral("kw:Escape:0"))) << keys.join(',').toStdString();
    EXPECT_TRUE(keys.contains(QStringLiteral("kw:Escape:g0"))) << keys.join(',').toStdString();
    GameEventStorage ges;
    Paid preview = pay(p, spell, ges, Pay{.preview = true});
    ASSERT_EQ(preview.code, Response::RespOk) << preview.response.DebugString();
    EXPECT_EQ(preview.response.cost(), "2 R") << "the printed Escape cost";
    EXPECT_EQ(preview.response.cast_option(), "kw:Escape:0");
}

TEST_F(AltCostTest, HarmonizeCastWithoutTheAlternativeKeepsItsExile)
{
    startGame();
    Server_Player *p = players[0];
    Server_Card *spell = castFromGrave(p, "Test Harmonize");
    ASSERT_NE(spell, nullptr);
    GameEventStorage previewGes;
    Paid preview = pay(p, spell, previewGes, Pay{.preview = true});
    ASSERT_EQ(preview.code, Response::RespOk) << preview.response.DebugString();
    EXPECT_EQ(preview.response.cost(), "5 G");
    setPool(p, "g", 5);
    GameEventStorage ges;
    Paid paid = pay(p, spell, ges, Pay{.hasPayment = true, .g = 5});
    ASSERT_EQ(paid.code, Response::RespOk) << paid.response.DebugString();
    EXPECT_TRUE(paid.response.paid()) << paid.response.DebugString();
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(p, spell, resolveGes), Response::RespOk);
    EXPECT_NE(zone(p, ZoneNames::EXILE)->getCard(spell->getId()), nullptr)
        << "the stored Harmonize exile is kept when nothing is named";
    EXPECT_EQ(zone(p, ZoneNames::GRAVE)->getCard(spell->getId()), nullptr);
}

TEST_F(AltCostTest, AutomationOffRefusesANamedCastOption)
{
    startGame(false, false);
    Server_Player *p = players[0];
    CAST(spell, "Test Bear", p);
    CostPayRequest request;
    request.hasCastOption = true;
    request.castOption = QStringLiteral("normal");
    GameEventStorage ges;
    const CostPayResult result = CostPayer(game, p, &server.library).pay(spell, request, {}, &ges);
    EXPECT_EQ(result.outcome, CostPayResult::Refused)
        << "a named cast_option is refused when automation off leaves no option list";
    EXPECT_NE(result.reason.indexOf(QStringLiteral("is not an option here")), -1) << result.reason.toStdString();
    EXPECT_EQ(result.castOption, QString());
}

} // namespace
