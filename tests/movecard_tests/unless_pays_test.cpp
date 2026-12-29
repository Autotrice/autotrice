/** @file unless_pays_test.cpp
 *  @brief UnlessCost$ prompts to the paying player (PROMPT-S6).
 *         Has its own scripts and deck; scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_mana.h"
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
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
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
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>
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
    {"tithe", "Name:Test Tithe\nManaCost:3 W\nTypes:Enchantment\n"
              "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
              "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ 2 | UnlessPayer$ TriggeredCardController\n"},
    {"levy", "Name:Test Levy\nManaCost:3 W\nTypes:Enchantment\n"
             "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ 1 | UnlessPayer$ Player\n"},
    {"toll", "Name:Test Toll\nManaCost:3 W\nTypes:Enchantment\n"
             "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ 2 | UnlessPayer$ TriggeredCardController | "
             "UnlessSwitched$ True\n"},
    {"tax", "Name:Test Tax\nManaCost:1\nTypes:Sorcery\n"
            "A:SP$ GainLife | LifeAmount$ 2 | UnlessCost$ 1 W | UnlessPayer$ You\n"},
    {"hard", "Name:Test Hard\nManaCost:1\nTypes:Sorcery\n"
             "A:SP$ GainLife | LifeAmount$ 2 | UnlessCost$ PayLife<2> | UnlessPayer$ You\n"},
    // A twobrid shard takes one mana of its colour, though its mana value is two.
    {"brid", "Name:Test Brid\nManaCost:1\nTypes:Sorcery\n"
             "A:SP$ GainLife | LifeAmount$ 2 | UnlessCost$ 2/W | UnlessPayer$ You\n"},
    // A Phyrexian shard may be paid with life, which the pool plan leaves as a choice.
    {"phyx", "Name:Test Phyx\nManaCost:1\nTypes:Sorcery\n"
             "A:SP$ GainLife | LifeAmount$ 2 | UnlessCost$ W/P | UnlessPayer$ You\n"},
    // #2351: a hybrid shard is paid with the first of its colours that is floating.
    {"hyb", "Name:Test Hyb\nManaCost:1\nTypes:Sorcery\n"
            "A:SP$ GainLife | LifeAmount$ 2 | UnlessCost$ W/U | UnlessPayer$ You\n"},
    // #2351: the fixed W is paid before the hybrid chooses, so W/U takes the U.
    {"hybw", "Name:Test Hybw\nManaCost:1\nTypes:Sorcery\n"
             "A:SP$ GainLife | LifeAmount$ 2 | UnlessCost$ W/U W | UnlessPayer$ You\n"},
    // #2351: with more mana floating than the cost needs, the fixed W still keeps its W.
    {"hybw1", "Name:Test Hybwone\nManaCost:1\nTypes:Sorcery\n"
              "A:SP$ GainLife | LifeAmount$ 2 | UnlessCost$ W/U W 1 | UnlessPayer$ You\n"},
    // #2351: one hybrid's pick must not strand the other (W/U takes U so W/B can take W).
    {"hyb2", "Name:Test Hybtwo\nManaCost:1\nTypes:Sorcery\n"
             "A:SP$ GainLife | LifeAmount$ 2 | UnlessCost$ W/U W/B 1 | UnlessPayer$ You\n"},
    // #2351: mana and a part; the ask gate judges the mana by the plan, not total vs mana value.
    {"mixed", "Name:Test Mixed\nManaCost:1\nTypes:Sorcery\n"
              "A:SP$ GainLife | LifeAmount$ 2 | UnlessCost$ 1 W PayLife<2> | UnlessPayer$ You\n"},
    // #4467: mana and a part; a short pool may still be paid by tapping untapped lands.
    {"mixedone", "Name:Test Mixedone\nManaCost:1\nTypes:Sorcery\n"
                 "A:SP$ GainLife | LifeAmount$ 2 | UnlessCost$ 1 PayLife<2> | UnlessPayer$ You\n"},
    // Eldrazi Spawn shape: a mana ability that does not tap, so a tapped permanent can still be sacrificed for mana.
    {"spawn", "Name:Test Spawn\nManaCost:0\nTypes:Creature Eldrazi Spawn\nPT:0/1\n"
              "A:AB$ Mana | Cost$ Sac<1/CARDNAME> | Produced$ C | SpellDescription$ Add {C}.\n"},
    // #2351: an unless cost followed by a question that isn't an unless cost.
    {"thencolor", "Name:Test Thencolor\nManaCost:1\nTypes:Sorcery\n"
                  "A:SP$ GainLife | LifeAmount$ 2 | UnlessCost$ 1 | UnlessPayer$ You | SubAbility$ DBColor\n"
                  "SVar:DBColor:DB$ ChooseColor\n"},
    // #2351: two unless costs for the same payer, on the spell's link and on its sub-link.
    {"twice", "Name:Test Twice\nManaCost:1\nTypes:Sorcery\n"
              "A:SP$ GainLife | LifeAmount$ 2 | UnlessCost$ 1 | UnlessPayer$ You | SubAbility$ DBMore\n"
              "SVar:DBMore:DB$ GainLife | LifeAmount$ 5 | UnlessCost$ 1 | UnlessPayer$ You\n"},
    {"leak", "Name:Test Leak\nManaCost:1 U\nTypes:Instant\n"
             "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | UnlessCost$ 3\n"},
    // Mundungu's cost, and mana with a sacrifice: the targeted spell's controller pays both or neither.
    {"snublife", "Name:Test Snublife\nManaCost:1 U\nTypes:Instant\n"
                 "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | UnlessCost$ 1 PayLife<1>\n"},
    {"snubland", "Name:Test Snubland\nManaCost:1 U\nTypes:Instant\n"
                 "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | UnlessCost$ 1 Sac<1/Land>\n"},
    // Chain Lightning's own lines: the target may pay to copy the spell.
    {"chain", "Name:Test Chain\nManaCost:R\nTypes:Sorcery\n"
              "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3 | SubAbility$ DBCopy\n"
              "SVar:DBCopy:DB$ CopySpellAbility | Defined$ Parent | Controller$ TargetedOrController | UnlessPayer$ "
              "TargetedOrController | UnlessCost$ R R | UnlessSwitched$ True | MayChooseTarget$ True\n"},
    // T5b: the parent link takes the target; the sub-link's payer is that target's controller.
    {"parent", "Name:Test Parent\nManaCost:1 G\nTypes:Sorcery\n"
               "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBDrain\n"
               "SVar:DBDrain:DB$ GainLife | Defined$ You | LifeAmount$ 2 | UnlessCost$ 1 | UnlessPayer$ "
               "TargetedController\n"},
    {"parentswap", "Name:Test Parentswap\nManaCost:1 G\nTypes:Sorcery\n"
                   "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBGift\n"
                   "SVar:DBGift:DB$ GainLife | Defined$ You | LifeAmount$ 2 | UnlessCost$ 1 | UnlessPayer$ "
                   "TargetedController | UnlessSwitched$ True\n"},
    {"parentplayer", "Name:Test Parentplayer\nManaCost:1 G\nTypes:Sorcery\n"
                     "A:SP$ TargetOnly | ValidTgts$ Player | SubAbility$ DBDrain\n"
                     "SVar:DBDrain:DB$ GainLife | Defined$ You | LifeAmount$ 2 | UnlessCost$ 1 | UnlessPayer$ "
                     "Targeted\n"},
    {"snub", "Name:Test Snub\nManaCost:1 U\nTypes:Instant\n"
             "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | UnlessCost$ 3 | UnlessPayer$ Targeted\n"},
    // L1c: the targeted spell's controller sacrifices from their own permanents instead of paying mana.
    {"snubsac",
     "Name:Test Snubsac\nManaCost:1 U\nTypes:Instant\n"
     "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | UnlessCost$ Sac<1/Creature;Land/creature or land> "
     "| UnlessPayer$ Targeted\n"},
    // L1d: the targeted spell's controller takes damage from the source instead of paying mana; X is counted.
    {"snubdmg",
     "Name:Test Snubdmg\nManaCost:1 U\nTypes:Instant\n"
     "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | UnlessCost$ DamageYou<4> | UnlessPayer$ Targeted\n"},
    {"snubdx",
     "Name:Test Snubdx\nManaCost:1 U\nTypes:Instant\n"
     "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | UnlessCost$ DamageYou<X> | UnlessPayer$ Targeted\n"
     "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"snubdisc", "Name:Test Snubdisc\nManaCost:1 U\nTypes:Instant\n"
                 "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | UnlessCost$ Discard<1/Card> | UnlessPayer$ "
                 "Targeted\n"},
    {"sink", "Name:Test Sink\nManaCost:X U\nTypes:Instant\n"
             "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | UnlessCost$ X\nSVar:X:Count$xPaid\n"},
    {"tariff", "Name:Test Tariff\nManaCost:X\nTypes:Sorcery\n"
               "A:SP$ GainLife | LifeAmount$ 2 | UnlessCost$ X | UnlessPayer$ You\nSVar:X:Count$xPaid\n"},
    {"pick", "Name:Test Pick\nManaCost:1\nTypes:Sorcery\n"
             "A:SP$ GainLife | LifeAmount$ 2 | UnlessCost$ Y | UnlessPayer$ You\nSVar:Y:Count$ChosenNumber\n"},
    {"energy", "Name:Test Energy\nManaCost:1\nTypes:Sorcery\n"
               "A:SP$ GainLife | LifeAmount$ 2 | UnlessCost$ PayEnergy<X> | UnlessPayer$ You\n"},
    // S3a2: UnlessResolveSubs$ gates the SubAbility$ chain on the payer's answer.
    {"subsa", "Name:Test Subsa\nManaCost:1\nTypes:Sorcery\n"
              "A:SP$ GainLife | LifeAmount$ 2 | UnlessCost$ 1 W | UnlessPayer$ You | UnlessResolveSubs$ WhenNotPaid | "
              "SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | LifeAmount$ 5\n"},
    {"subsb", "Name:Test Subsb\nManaCost:1\nTypes:Sorcery\n"
              "A:SP$ GainLife | LifeAmount$ 2 | UnlessCost$ 1 W | UnlessPayer$ You | UnlessResolveSubs$ WhenPaid | "
              "SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | LifeAmount$ 5\n"},
    {"subsc", "Name:Test Subsc\nManaCost:1 U\nTypes:Instant\n"
              "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | UnlessCost$ 3 | UnlessPayer$ Targeted | "
              "UnlessResolveSubs$ WhenNotPaid | SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | LifeAmount$ 4\n"},
    {"subsd", "Name:Test Subsd\nManaCost:1 U\nTypes:Instant\n"
              "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | UnlessCost$ 3 | UnlessPayer$ Targeted | "
              "UnlessResolveSubs$ WhenPaid | SubAbility$ DBGain\nSVar:DBGain:DB$ GainLife | LifeAmount$ 4\n"},
    // V3b: the remaining UnlessCost$ parts pay through ordinary effect links.
    {"revunless", "Name:Test Revunless\nManaCost:3 W\nTypes:Enchantment\n"
                  "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                  "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ Reveal<1/Bear> | UnlessPayer$ You\n"},
    {"tapunless", "Name:Test Tapunless\nManaCost:3 W\nTypes:Enchantment\n"
                  "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                  "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ tapXType<1/Bear> | UnlessPayer$ You\n"},
    {"lairunless", "Name:Test Lairunless\nManaCost:3 W\nTypes:Enchantment\n"
                   "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                   "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ Return<1/Land.nonLair/non-Lair land> | "
                   "UnlessPayer$ You\n"},
    {"discunless", "Name:Test Discunless\nManaCost:3 W\nTypes:Enchantment\n"
                   "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                   "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ Discard<1/Card> | UnlessPayer$ "
                   "TriggeredCardController\n"},
    {"addother", "Name:Test Addother\nManaCost:3 W\nTypes:Enchantment\n"
                 "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                 "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ AddCounter<1/OIL/Bear/a bear you control> | "
                 "UnlessPayer$ You | UnlessSwitched$ True\n"},
    // #2783: a tap cost an opponent pays, shaped like Charismatic Conqueror and Reservoir Kraken, and one of two
    // permanents that decides which part happens (Rent Is Due).
    {"tapentering", "Name:Test Tapentering\nManaCost:1 W\nTypes:Enchantment\n"
                    "T:Mode$ ChangesZone | TriggerZones$ Battlefield | Origin$ Any | Destination$ Battlefield | "
                    "ValidCard$ Creature.OppCtrl+untapped,Artifact.OppCtrl+untapped | Execute$ TrigLife\n"
                    "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ tapXType<1/Card.TriggeredCard/that "
                    "card> | UnlessPayer$ TriggeredCardLKIController\n"},
    {"taptide", "Name:Test Taptide\nManaCost:2 U U\nTypes:Creature Kraken\nPT:6/6\n"
                "T:Mode$ Phase | Phase$ BeginCombat | TriggerZones$ Battlefield | Execute$ TrigTap | "
                "PresentDefined$ Self | IsPresent$ Card.untapped\n"
                "SVar:TrigTap:DB$ Tap | Defined$ Self | UnlessCost$ tapXType<1/Creature> | UnlessPayer$ "
                "Player.Opponent | UnlessSwitched$ True | UnlessResolveSubs$ WhenPaid | SubAbility$ DBGain\n"
                "SVar:DBGain:DB$ GainLife | LifeAmount$ 4\n"},
    {"taprent",
     "Name:Test Taprent\nManaCost:W\nTypes:Enchantment\n"
     "T:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigDraw\n"
     "SVar:TrigDraw:DB$ Draw | UnlessCost$ tapXType<2/Creature;Treasure/creatures and/or Treasures> | "
     "UnlessPayer$ You | UnlessSwitched$ True | UnlessResolveSubs$ WhenNotPaid | SubAbility$ DBSac\n"
     "SVar:DBSac:DB$ Sacrifice | SacValid$ Self\n"},
    {"blightunless", "Name:Test Blightunless\nManaCost:3 W\nTypes:Enchantment\n"
                     "T:Mode$ Drawn | ValidCard$ Card.OppOwn | TriggerZones$ Battlefield | Execute$ TrigLife\n"
                     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ Blight<1> | UnlessPayer$ "
                     "TriggeredCardController\n"},
    // #2092: a trigger cost that sacrifices or returns the trigger's own source (Card.TriggeredSource).
    {"sacker", "Name:Test Sacker\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
               "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | Execute$ TrigUnless\n"
               "SVar:TrigUnless:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ Sac<1/Card.TriggeredSource> | "
               "UnlessPayer$ You\n"},
    {"returner", "Name:Test Returner\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                 "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | Execute$ TrigUnless\n"
                 "SVar:TrigUnless:DB$ GainLife | LifeAmount$ 3 | UnlessCost$ Return<1/Card.TriggeredSource> | "
                 "UnlessPayer$ You\n"},
    {"bear", "Name:Test Bear\nManaCost:1\nTypes:Creature Bear\nPT:2/2\n"},
    // t8-321: a cost priced from the card an earlier link remembered (Flash's "pay its mana cost reduced by {2}").
    {"flasher", "Name:Test Flasher\nManaCost:U\nTypes:Sorcery\n"
                "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Creature.YouOwn | "
                "RememberChanged$ True | SubAbility$ DBPay\n"
                "SVar:DBPay:DB$ GainLife | LifeAmount$ 2 | UnlessCost$ DefinedCost_Remembered_Minus2 | "
                "UnlessPayer$ You | SubAbility$ DBCleanup\n"
                "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"flasheropt", "Name:Test Flasheropt\nManaCost:U\nTypes:Sorcery\n"
                   "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ValidTgts$ Creature.YouOwn | "
                   "TargetMin$ 0 | TargetMax$ 1 | RememberChanged$ True | SubAbility$ DBPay\n"
                   "SVar:DBPay:DB$ GainLife | LifeAmount$ 2 | UnlessCost$ DefinedCost_Remembered_Minus2 | "
                   "UnlessPayer$ You | SubAbility$ DBCleanup\n"
                   "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    // t8-321 (Flash): a creature put onto the battlefield from hand, sacrificed unless its cost less {2} is paid.
    {"flashhand", "Name:Test Flashhand\nManaCost:R\nTypes:Instant\n"
                  "A:SP$ ChangeZone | Origin$ Hand | Destination$ Battlefield | ChangeType$ Creature | "
                  "ChangeNum$ 1 | RememberChanged$ True | SubAbility$ DBSac\n"
                  "SVar:DBSac:DB$ SacrificeAll | Defined$ Remembered | UnlessCost$ DefinedCost_Remembered_Minus2 | "
                  "UnlessPayer$ You | SubAbility$ DBCleanup\n"
                  "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"},
    {"bigbear", "Name:Test Bigbear\nManaCost:3 G\nTypes:Creature Bear\nPT:3/3\n"},
    {"nocostbear", "Name:Test Nocostbear\nTypes:Creature Bear\nPT:1/1\n"},
    {"freebear", "Name:Test Freebear\nManaCost:no cost\nTypes:Creature Bear\nPT:1/1\n"},
    {"insight", "Name:Test Insight\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
};

/// The Forge cardsfolder: FORGE_CARDSFOLDER is the folder itself, or the Forge checkout root.
QString cardsFolder()
{
    QString root = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    if (!root.isEmpty() && QFile::exists(root + QStringLiteral("/forge-gui/res/cardsfolder"))) {
        root += QStringLiteral("/forge-gui/res/cardsfolder");
    }
    return root;
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Tithe",          "Test Levy",       "Test Toll",         "Test Tax",        "Test Hard",
          "Test Brid",           "Test Phyx",       "Test Leak",         "Test Snub",       "Test Snubsac",
          "Test Snubdmg",        "Test Snubdx",     "Test Sink",         "Test Tariff",     "Test Pick",
          "Test Insight",        "Test Energy",     "Test Bear",         "Test Bear",       "Test Bear",
          "Abandon Attachments", "Crypt Lurker",    "Test Subsa",        "Test Subsb",      "Test Subsc",
          "Test Subsd",          "Test Subsb",      "Test Subsd",        "Test Insight",    "Test Revunless",
          "Test Tapunless",      "Test Lairunless", "Test Addother",     "Test Discunless", "Test Snubdisc",
          "Test Parent",         "Test Parentswap", "Test Parentplayer", "Test Sacker",     "Test Returner",
          "Test Flasher",        "Test Flasheropt", "Test Bigbear",      "Test Freebear",   "Test Nocostbear",
          "Test Flashhand"}) {
        deck.addCard(name, "main");
    }
    // #2351
    for (const char *name : {"Test Hyb", "Test Hybw", "Test Twice", "Test Twice", "Test Phyx", "Test Hybwone",
                             "Test Hybtwo", "Test Mixed", "Test Thencolor", "Test Thencolor"}) {
        deck.addCard(name, "main");
    }
    deck.addCard("Test Mixedone", "main"); // #4467
    deck.addCard("Test Spawn", "main");    // #4467
    for (int i = 0; i < 20; ++i) {
        deck.addCard("Forest", "main");
    }
    // #2783
    for (const char *name : {"Test Tapentering", "Test Taptide", "Test Taprent", "Test Blightunless", "Test Chain",
                             "Test Snublife", "Test Snubland"}) {
        deck.addCard(name, "main");
    }
    return deck.writeToString_Native().toStdString();
}

class UnlessPaysTest : public ::testing::Test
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
        for (const char *rel : {"a/abandon_attachments.txt", "c/crypt_lurker.txt"}) { // UNLESS-COSTS real cards
            QFile file(cardsFolder() + QStringLiteral("/") + QString::fromLatin1(rel));
            if (!cardsFolder().isEmpty() && file.open(QIODevice::ReadOnly)) {
                server.library.addScript(rel, QString::fromUtf8(file.readAll()));
            }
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
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value(tapped ? "1" : "0");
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

    /// @p player answers the pending prompt with option @p index.
    bool answer(Server_Player *player, int index)
    {
        if (!game->getPendingResolve()) {
            return false;
        }
        Command_PromptResponse response;
        response.set_prompt_id(game->getPendingResolve()->promptId);
        response.add_option(index);
        GameEventStorage ges;
        ResponseContainer rc2(0);
        return player->cmdPromptResponse(response, rc2, ges) == Response::RespOk;
    }

    Response::ResponseCode resolveCmd(Server_Player *player, Server_Card *card)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_ResolveCard::ext);
        cmd->set_card_id(card->getId());
        return send(player, command);
    }

    Response::ResponseCode
    stackArrowCmd(Server_Player *from, Server_Card *source, Server_Player *to, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(ZoneNames::STACK);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    Response::ResponseCode graveArrowCmd(Server_Player *from, Server_Card *source, Server_Card *target)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(ZoneNames::STACK);
        cmd->set_start_card_id(source->getId());
        cmd->set_target_player_id(from->getPlayerId());
        cmd->set_target_zone(ZoneNames::GRAVE);
        cmd->set_target_card_id(target->getId());
        return send(from, command);
    }

    static int countIn(Server_Player *player, const char *zoneName, const QString &name)
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += card->getName() == name ? 1 : 0;
        }
        return n;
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

    /// Answers the pending prompt as its responder: @p option for an UNLESS_PAY, else the first min options.
    void answer(int option = 0)
    {
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        Server_Player *responder = nullptr;
        for (Server_Player *player : players) {
            responder = player->getPlayerId() == pending->responderId ? player : responder;
        }
        ASSERT_NE(responder, nullptr);
        Command_PromptResponse response;
        response.set_prompt_id(pending->promptId);
        if (pending->spec.kind == PromptSpec::UnlessPay) {
            response.add_option(option);
        } else {
            for (int i = 0; i < qMax(1, pending->spec.min); ++i) {
                response.add_option(i);
            }
        }
        GameEventStorage ges;
        ResponseContainer rc2(0);
        ASSERT_EQ(responder->cmdPromptResponse(response, rc2, ges), Response::RespOk);
        ges.sendToGame(game);
    }

    /// Answers @p option to the UNLESS_PAY, then the first choices of any picks its payment asks.
    void payOrDecline(int option)
    {
        answer(option);
        for (int guard = 0; guard < 4 && game->getPendingResolve(); ++guard) {
            answer();
        }
    }

    Response::ResponseCode undo(Server_Player *player)
    {
        Command_UndoResolve cmd;
        GameEventStorage ges;
        ResponseContainer rc2(0);
        const Response::ResponseCode code = player->cmdUndoResolve(cmd, rc2, ges);
        ges.sendToGame(game);
        return code;
    }

    // Declines every UnlessPayer$ Player prompt, returning the responder ids in the order they were asked.
    QList<int> declineAll()
    {
        QList<int> order;
        while (game->getPendingResolve() != nullptr && order.size() <= 3) {
            const int id = game->getPendingResolve()->responderId;
            order.append(id);
            Server_Player *responder = nullptr;
            for (Server_Player *candidate : players) {
                if (candidate->getPlayerId() == id) {
                    responder = candidate;
                }
            }
            if (responder == nullptr || !answer(responder, 1)) {
                break;
            }
        }
        return order;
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

int lifeOf(Server_Player *player)
{
    return player->getCounters().value(0)->getCount();
}

TEST(UnlessSpecTest, ParsesWhatTheServerCanAsk)
{
    using rules::UnlessSpec;
    const auto parse = [](const char *text) { return UnlessSpec::parse(rules::ScriptAbility::parse(text)); };
    UnlessSpec spec = parse("DB$ Token | UnlessCost$ 2 | UnlessPayer$ TriggeredCardController");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.payer, UnlessSpec::Payer::Triggering);
    EXPECT_FALSE(spec.switched);
    spec = parse("DB$ GainLife | UnlessCost$ 1 W | UnlessSwitched$ True");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.payer, UnlessSpec::Payer::You);
    EXPECT_TRUE(spec.switched);
    EXPECT_FALSE(parse("DB$ GainLife").present);
    spec = parse("DB$ Counter | UnlessCost$ 2");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.payer, UnlessSpec::Payer::Targeted) << "a counterspell's payer is the countered spell's controller";
    EXPECT_EQ(parse("DB$ Counter | UnlessCost$ 2 | UnlessPayer$ You").payer, UnlessSpec::Payer::You);
    EXPECT_EQ(parse("DB$ Tap | UnlessCost$ 1 | UnlessPayer$ TargetedController").payer, UnlessSpec::Payer::Targeted);
    // UNLESS-COSTS: one literal life, damage, discard or sacrifice part is paid through its own effect link.
    spec = parse("DB$ GainLife | UnlessCost$ PayLife<2>");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_FALSE(spec.manaOnly());
    EXPECT_EQ(spec.paymentLink().param(QStringLiteral("LifeAmount")), QStringLiteral("2"));
    EXPECT_EQ(spec.partText(), QStringLiteral("2 life"));
    spec = parse("DB$ Counter | Defined$ TriggeredSpellAbility | UnlessCost$ Sac<1/Creature> | UnlessPayer$ You");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.paymentLink().param(QStringLiteral("SacValid")), QStringLiteral("Creature"));
    spec = parse("DB$ Draw | UnlessCost$ Discard<1/Card> | UnlessPayer$ You | UnlessSwitched$ True");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.paymentLink().param(QStringLiteral("Mode")), QStringLiteral("TgtChoose"));
    EXPECT_TRUE(parse("DB$ GainLife | UnlessCost$ 2").manaOnly());
    EXPECT_EQ(parse("DB$ GainLife | UnlessCost$ PayEnergy<X>").unsupported,
              QStringList{QStringLiteral("unless:cost:PayEnergy<X>")});
    // G9b: PayEnergy<N> and the source's own Sac<1/CARDNAME> are parts now; only the source's controller sacrifices it.
    EXPECT_TRUE(parse("DB$ GainLife | UnlessCost$ PayEnergy<2>").hasPart);
    EXPECT_TRUE(parse("DB$ GainLife | UnlessCost$ Sac<1/CARDNAME> | UnlessPayer$ You").isSupported());
    // t8-320: the trigger's own player controls the permanent the trigger is on, and the server pays the sacrifice
    // only while the source is on the payer's battlefield.
    EXPECT_TRUE(parse("DB$ GainLife | UnlessCost$ Sac<1/CARDNAME> | UnlessPayer$ TriggeredPlayer").isSupported());
    EXPECT_FALSE(parse("DB$ GainLife | UnlessCost$ Sac<1/CARDNAME> | UnlessPayer$ Player.Opponent").isSupported());
    EXPECT_FALSE(parse("DB$ GainLife | UnlessCost$ PayLife<X> | UnlessPayer$ You").isSupported());
    // t5b-cost-unless: one part plus mana is one whole cost too: the mana from the pool and the life through its link.
    spec = parse("DB$ GainLife | UnlessCost$ 1 PayLife<2> | UnlessPayer$ You");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_TRUE(spec.hasMana);
    EXPECT_EQ(spec.partText(), QStringLiteral("2 life"));
    // L1c: own-pick sacrifices are paid by a targeted payer or by every player in turn; `;` alternatives need each
    // kind.
    spec = parse("DB$ LoseLife | ValidTgts$ Opponent | UnlessCost$ Sac<1/Permanent.nonLand/nonland permanent> | "
                 "UnlessPayer$ Targeted");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.paymentLinks(2).first().param(QStringLiteral("Defined")), QStringLiteral("RepeatEachPlayer:2"));
    EXPECT_TRUE(parse("DB$ Sacrifice | UnlessCost$ Sac<2/Creature> | UnlessPayer$ Player | UnlessSwitched$ True")
                    .isSupported());
    spec = parse("DB$ Tap | UnlessCost$ Sac<1/Artifact;Creature/artifact or creature> | UnlessPayer$ You");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.paymentLink().param(QStringLiteral("SacValid")), QStringLiteral("Artifact,Creature"));
    EXPECT_FALSE(parse("DB$ Tap | UnlessCost$ Sac<1/Artifact;Bogus.nope> | UnlessPayer$ You").isSupported());
    EXPECT_FALSE(parse("DB$ Tap | UnlessCost$ Sac<1/CARDNAME> | UnlessPayer$ Player").isSupported())
        << "only the source's controller sacrifices it";
    EXPECT_TRUE(parse("DB$ Tap | UnlessCost$ Discard<1/Card> | UnlessPayer$ Player").isSupported());
    EXPECT_TRUE(parse("DB$ Counter | TargetType$ Spell | ValidTgts$ Card | UnlessCost$ Discard<1/Card>").isSupported())
        << "the countered spell's controller discards their own card";
    EXPECT_EQ(parse("DB$ GainLife | UnlessCost$ X").unsupported, QStringList{QStringLiteral("unless:cost:X")});
    // UNLESS-VARIABLE-MANA: with the face's SVars an X the evaluator reads is a variable amount.
    const QMap<QString, QString> svars{{"X", "Count$xPaid"}, {"Y", "Count$NoSuchCount"}};
    const auto withSvars = [&svars](const char *text) {
        return UnlessSpec::parse(rules::ScriptAbility::parse(text), &svars);
    };
    spec = withSvars("DB$ Counter | UnlessCost$ X");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_TRUE(spec.variable);
    EXPECT_EQ(spec.amountText, QStringLiteral("X"));
    EXPECT_FALSE(withSvars("DB$ GainLife | UnlessCost$ 2").variable);
    spec = withSvars("DB$ GainLife | UnlessCost$ Y");
    EXPECT_FALSE(spec.isSupported());
    ASSERT_EQ(spec.unsupported.size(), 1);
    EXPECT_TRUE(spec.unsupported.first().startsWith(QStringLiteral("unless:cost:Y:")))
        << spec.unsupported.first().toStdString();
    EXPECT_EQ(withSvars("DB$ GainLife | UnlessCost$ Z").unsupported, QStringList{QStringLiteral("unless:cost:Z")});
    EXPECT_EQ(parse("DB$ GainLife | UnlessCost$ 2 | UnlessPayer$ Targeted").payer, UnlessSpec::Payer::Targeted);
    EXPECT_TRUE(parse("DB$ GainLife | UnlessCost$ 2 | UnlessPayer$ Targeted").isSupported());
    EXPECT_EQ(parse("DB$ GainLife | UnlessCost$ 2 | UnlessPayer$ Player").payer, UnlessSpec::Payer::Any);
    EXPECT_TRUE(parse("DB$ GainLife | UnlessCost$ 2 | UnlessPayer$ Player").isSupported());
    EXPECT_TRUE(parse("DB$ GainLife | UnlessCost$ PayLife<3> | UnlessPayer$ Player").isSupported())
        << "the one who pays loses their own life";
    // L1a: the opponents are a Defined payer now (asked in turn order); a form the player resolver doesn't read isn't.
    EXPECT_EQ(parse("DB$ GainLife | UnlessCost$ 2 | UnlessPayer$ Player.Opponent").payer, UnlessSpec::Payer::Defined);
    EXPECT_EQ(parse("DB$ GainLife | UnlessCost$ 2 | UnlessPayer$ Nobody").unsupported,
              QStringList{QStringLiteral("unless:payer:Nobody")});
    EXPECT_TRUE(parse("DB$ GainLife | UnlessCost$ PayLife<3> | UnlessPayer$ Targeted").isSupported())
        << "the targeted player pays their own life";
    const rules::ScriptAbility stripped = UnlessSpec::stripped(
        rules::ScriptAbility::parse("DB$ GainLife | LifeAmount$ 2 | UnlessCost$ 2 | UnlessPayer$ You | SubAbility$ X"));
    EXPECT_FALSE(stripped.has(QStringLiteral("UnlessCost")));
    EXPECT_FALSE(stripped.has(QStringLiteral("UnlessPayer")));
    EXPECT_EQ(stripped.param(QStringLiteral("LifeAmount")), QStringLiteral("2"));
    EXPECT_EQ(stripped.param(QStringLiteral("SubAbility")), QStringLiteral("X"));
}

TEST(UnlessSpecTest, SupportCheckJudgesTheEffectWithoutIt)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ GainLife | LifeAmount$ 3 | UnlessCost$ 2 | UnlessPayer$ You")),
              QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ GainLife | LifeAmount$ 3 | UnlessCost$ PayEnergy<X>")),
              QStringList{QStringLiteral("unless:cost:PayEnergy<X>")});
    EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse("DB$ GainLife | LifeAmount$ X | UnlessCost$ 2"))
                    .contains(QStringLiteral("expr:GainLife.LifeAmount")));
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ Counter | UnlessCost$ 2 | TargetType$ Spell | ValidTgts$ Card")),
        QStringList{});
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse("DB$ Counter | UnlessCost$ 2 | Defined$ TriggeredSourceSA")),
              QStringList{QStringLiteral("unless:payer:TargetedController")})
        << "the payer is read from the link's own target only";
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ Counter | UnlessCost$ X | TargetType$ Spell | ValidTgts$ Card")),
        QStringList{QStringLiteral("unless:cost:X")});
}

TEST(UnlessSpecTest, SupportCheckReadsVariableAmountsFromTheFacesSvars)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    const QMap<QString, QString> svars{{"X", "Count$xPaid"}, {"Y", "Count$NoSuchCount"}};
    const rules::TriggerScope scope;
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ Counter | UnlessCost$ X | TargetType$ Spell | ValidTgts$ Card"),
                         false, &svars, scope, true),
        QStringList{});
    const QStringList vetoed =
        checkAbilityLink(ScriptAbility::parse("DB$ Counter | UnlessCost$ Y | TargetType$ Spell | ValidTgts$ Card"),
                         false, &svars, scope, true);
    ASSERT_EQ(vetoed.size(), 1);
    EXPECT_TRUE(vetoed.first().startsWith(QStringLiteral("unless:cost:Y:")));
}

TEST_F(UnlessPaysTest, VariableCounterUnlessDeclineCountersTheSpell)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *sink = place(players[0], "Test Sink", ZoneNames::STACK);
    ASSERT_EQ(stackArrowCmd(players[0], sink, players[1], victim), Response::RespOk);
    sink->setXPaid(3);
    ASSERT_EQ(resolveCmd(players[0], sink), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
    EXPECT_EQ(pending->responderId, players[1]->getPlayerId());
    EXPECT_TRUE(pending->spec.text.contains(QStringLiteral("{3}"))) << pending->spec.text.toStdString();
    Command_PromptResponse decline;
    decline.set_prompt_id(pending->promptId);
    decline.add_option(1);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    ASSERT_EQ(players[1]->cmdPromptResponse(decline, rc2, ges), Response::RespOk);
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Test Insight"), 1) << "declined: countered";
}

TEST_F(UnlessPaysTest, VariableCounterUnlessPayingSpendsXAndUndoReturnsIt)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *sink = place(players[0], "Test Sink", ZoneNames::STACK);
    ASSERT_EQ(stackArrowCmd(players[0], sink, players[1], victim), Response::RespOk);
    sink->setXPaid(3);
    const int green = ManaTapper::counterIdFor(players[1], QLatin1Char('G'));
    ASSERT_GE(green, 0);
    EXPECT_TRUE(players[1]->getCounters().value(green)->setCount(5));
    ASSERT_EQ(resolveCmd(players[0], sink), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_PromptResponse pay;
    pay.set_prompt_id(game->getPendingResolve()->promptId);
    pay.add_option(0);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    ASSERT_EQ(players[1]->cmdPromptResponse(pay, rc2, ges), Response::RespOk);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1) << "paid: not countered";
    EXPECT_EQ(players[1]->getCounters().value(green)->getCount(), 2) << "X = 3 mana taken";

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(players[1]->getCounters().value(green)->getCount(), 5);
}

TEST_F(UnlessPaysTest, VariableCounterUnlessWithAShortPoolAsksAgain)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *sink = place(players[0], "Test Sink", ZoneNames::STACK);
    ASSERT_EQ(stackArrowCmd(players[0], sink, players[1], victim), Response::RespOk);
    sink->setXPaid(3);
    const int green = ManaTapper::counterIdFor(players[1], QLatin1Char('G'));
    EXPECT_TRUE(players[1]->getCounters().value(green)->setCount(1));
    ASSERT_EQ(resolveCmd(players[0], sink), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_PromptResponse pay;
    pay.set_prompt_id(game->getPendingResolve()->promptId);
    pay.add_option(0);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    ASSERT_EQ(players[1]->cmdPromptResponse(pay, rc2, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the pool can't cover X: asked again";
    EXPECT_EQ(players[1]->getCounters().value(green)->getCount(), 1) << "nothing is taken";
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1);
    answer(1); // decline
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getCounters().value(green)->getCount(), 1);
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Test Insight"), 1) << "not paid: countered";
}

// #4238: an "unless pays {X}" variable cost with an empty pool and an untapped land asks, and the payer can tap it
// and pay (not declined from the empty pool).
TEST_F(UnlessPaysTest, VariableUnlessWithEmptyPoolAndUntappedLandIsAskedAndCanPay)
{
    startGame();
    Server_Card *forest = place(players[0], "Forest", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Tariff", ZoneNames::STACK);
    ASSERT_TRUE(forest && spell);
    spell->setXPaid(1);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "an untapped land can pay, so the payer is asked";
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains(QStringLiteral("{1}")))
        << game->getPendingResolve()->spec.text.toStdString();
    answer(0); // pay, with nothing floating
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the mana is not there: asked to tap first";
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains(QStringLiteral("Not enough mana")));
    GameCommand tap;
    auto *tapMana = tap.MutableExtension(Command_TapForMana::ext);
    tapMana->set_card_id(forest->getId());
    tapMana->set_ability_index(0);
    ASSERT_EQ(send(players[0], tap), Response::RespOk);
    answer(0); // pay again
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(forest->getTapped());
    EXPECT_EQ(players[0]->getCounters().value(ManaTapper::counterIdFor(players[0], QLatin1Char('G')))->getCount(), 0);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
}

TEST_F(UnlessPaysTest, VariableUnlessOfZeroAsksNothingAndCountsAsPaid)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *sink = place(players[0], "Test Sink", ZoneNames::STACK);
    ASSERT_EQ(stackArrowCmd(players[0], sink, players[1], victim), Response::RespOk);
    sink->setXPaid(0);
    ASSERT_EQ(resolveCmd(players[0], sink), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1) << "nothing owed: the spell is not countered";
}

TEST_F(UnlessPaysTest, VariableUnlessWithNoRecordedXStaysManual)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *sink = place(players[0], "Test Sink", ZoneNames::STACK);
    ASSERT_EQ(stackArrowCmd(players[0], sink, players[1], victim), Response::RespOk);
    ASSERT_NE(resolveCmd(players[0], sink), Response::RespOk) << "a manual cast charged no X";
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1);
}

TEST_F(UnlessPaysTest, VariableUnlessForTheCasterAsksTheCasterForX)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Tariff", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setXPaid(2);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->responderId, players[0]->getPlayerId());
    EXPECT_TRUE(pending->spec.text.contains(QStringLiteral("{2}")));
    Command_PromptResponse decline;
    decline.set_prompt_id(pending->promptId);
    decline.add_option(1);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    ASSERT_EQ(players[0]->cmdPromptResponse(decline, rc2, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life + 2);
}

TEST_F(UnlessPaysTest, CostPricedFromTheRememberedCardIsPlannedAfterTheLinkThatRemembersIt)
{
    // t8-321 (Flash): the remembered creature costs {3}{G}, so the caster owes {1}{G}; declining lets the effect
    // happen.
    startGame();
    Server_Card *bear = place(players[0], "Test Bigbear", ZoneNames::GRAVE);
    Server_Card *spell = place(players[0], "Test Flasher", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(graveArrowCmd(players[0], spell, bear), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    ASSERT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
    EXPECT_TRUE(pending->spec.text.contains(QStringLiteral("{1}{G}"))) << pending->spec.text.toStdString();
    EXPECT_EQ(lifeOf(players[0]), life) << "nothing happens before the answer";
    ASSERT_TRUE(answer(players[0], 1)); // decline
    EXPECT_EQ(lifeOf(players[0]), life + 2);
}

TEST_F(UnlessPaysTest, CostPricedFromAHandCardPutOntoTheBattlefieldSacrificesItWhenDeclined)
{
    // t8-321 (Flash): the creature put onto the battlefield from hand is the remembered card the sacrifice reads,
    // so declining the {1}{G} sacrifices it instead of refusing as "not on the battlefield".
    startGame();
    Server_Card *bear = place(players[0], "Test Bigbear", ZoneNames::HAND);
    Server_Card *spell = place(players[0], "Test Flashhand", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    for (int guard = 0;
         guard < 4 && game->getPendingResolve() && game->getPendingResolve()->spec.kind != PromptSpec::UnlessPay;
         ++guard) {
        ASSERT_TRUE(answer(players[0], 0));
    }
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    ASSERT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
    EXPECT_TRUE(pending->spec.text.contains(QStringLiteral("{1}{G}"))) << pending->spec.text.toStdString();
    ASSERT_TRUE(answer(players[0], 1)); // decline
    EXPECT_EQ(bear->getZone()->getName(), QString(ZoneNames::GRAVE));
}

TEST_F(UnlessPaysTest, CostPricedFromARememberedCardWithNoManaCostCountsAsDeclinedWithoutAsking)
{
    // CR 118.6: a card with no mana cost has no cost to pay, so the caster can't pay and the effect happens.
    startGame();
    Server_Card *bear = place(players[0], "Test Freebear", ZoneNames::GRAVE);
    Server_Card *spell = place(players[0], "Test Flasher", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(graveArrowCmd(players[0], spell, bear), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nothing is owed, so nothing is asked";
    EXPECT_EQ(lifeOf(players[0]), life + 2);
}

TEST_F(UnlessPaysTest, CostPricedFromARememberedCardWithAnEmptyManaCostCountsAsDeclinedWithoutAsking)
{
    // CR 118.6: a script with no `ManaCost:` line (a token, an animated land) has no mana cost, so it can't be paid
    // for.
    startGame();
    Server_Card *land = place(players[0], "Test Nocostbear", ZoneNames::GRAVE);
    Server_Card *spell = place(players[0], "Test Flasher", ZoneNames::STACK);
    ASSERT_NE(land, nullptr);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(graveArrowCmd(players[0], spell, land), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nothing is owed, so nothing is asked";
    EXPECT_EQ(lifeOf(players[0]), life + 2);
}

TEST_F(UnlessPaysTest, CostPricedFromARememberedCardAsksNothingWhenNoCardWasChosen)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Flasheropt", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int life = lifeOf(players[0]);
    resolveCmd(players[0], spell);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no card, so no cost to price";
    EXPECT_EQ(lifeOf(players[0]), life) << "nothing was owed: the payer has paid";
}

TEST_F(UnlessPaysTest, UnreadableVariableAmountStaysManual)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Pick", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int life = lifeOf(players[0]);
    ASSERT_NE(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(UnlessPaysTest, VariableCounterUnlessWithoutAutomationAsksNothing)
{
    startGame(false);
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *sink = place(players[0], "Test Sink", ZoneNames::STACK);
    ASSERT_EQ(stackArrowCmd(players[0], sink, players[1], victim), Response::RespOk);
    sink->setXPaid(3);
    resolveCmd(players[0], sink);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1);
}

TEST_F(UnlessPaysTest, OpponentDeclinesAndTheEffectHappens)
{
    startGame();
    place(players[0], "Test Tithe", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *offer = offers(players[0])[0];
    const int life = lifeOf(players[0]);

    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
    EXPECT_EQ(pending->responderId, players[1]->getPlayerId()) << "the drawing opponent answers, not the watcher";
    EXPECT_EQ(int(ServerInfo_Prompt::UNLESS_PAY), 7);
    EXPECT_EQ(lifeOf(players[0]), life) << "nothing happens before the answer";

    Command_PromptResponse wrong;
    wrong.set_prompt_id(pending->promptId);
    wrong.add_option(1);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdPromptResponse(wrong, rc2, ges), Response::RespFunctionNotAllowed)
        << "the caster can't answer for the payer";
    ASSERT_NE(game->getPendingResolve(), nullptr);

    Command_PromptResponse decline;
    decline.set_prompt_id(game->getPendingResolve()->promptId);
    decline.add_option(1);
    ASSERT_EQ(players[1]->cmdPromptResponse(decline, rc2, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life + 3);
}

TEST_F(UnlessPaysTest, PayingSpendsTheMana)
{
    startGame();
    place(players[0], "Test Tithe", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    Server_Card *offer = offers(players[0])[0];
    const int life = lifeOf(players[0]);
    const int green = ManaTapper::counterIdFor(players[1], QLatin1Char('G'));
    const int colorless = ManaTapper::counterIdFor(players[1], QLatin1Char('C'));
    ASSERT_GE(green, 0);
    ASSERT_GE(colorless, 0);
    EXPECT_TRUE(players[1]->getCounters().value(green)->setCount(2));
    EXPECT_TRUE(players[1]->getCounters().value(colorless)->setCount(1));

    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    Command_PromptResponse pay;
    pay.set_prompt_id(game->getPendingResolve()->promptId);
    pay.add_option(0);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    ASSERT_EQ(players[1]->cmdPromptResponse(pay, rc2, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
    EXPECT_EQ(players[1]->getCounters().value(colorless)->getCount(), 0) << "colourless goes first";
    EXPECT_EQ(players[1]->getCounters().value(green)->getCount(), 1);

    // One undo unit: the mana comes back.
    Command_UndoResolve undo;
    GameEventStorage undoGes;
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(players[1]->getCounters().value(colorless)->getCount(), 1);
    EXPECT_EQ(players[1]->getCounters().value(green)->getCount(), 2);
}

// Paying is only real when the mana is floating, but a short pool is not a dead end: the payer may tap mana and
// answer again, or decline.
TEST_F(UnlessPaysTest, PayingWithAnEmptyPoolAsksAgain)
{
    startGame();
    place(players[0], "Test Tithe", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    Server_Card *offer = offers(players[0])[0];
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    Command_PromptResponse pay;
    pay.set_prompt_id(game->getPendingResolve()->promptId);
    pay.add_option(0);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    ASSERT_EQ(players[1]->cmdPromptResponse(pay, rc2, ges), Response::RespOk);
    const PendingResolve *again = game->getPendingResolve();
    ASSERT_NE(again, nullptr) << "the question stays open so they may tap mana first";
    EXPECT_EQ(again->spec.kind, PromptSpec::UnlessPay);
    EXPECT_TRUE(again->spec.text.contains(QStringLiteral("Not enough mana"))) << again->spec.text.toStdString();
    EXPECT_EQ(lifeOf(players[0]), life) << "nothing was prevented without paying the mana";

    // Tapping the mana first and answering again does pay.
    const int green = ManaTapper::counterIdFor(players[1], QLatin1Char('G'));
    ASSERT_GE(green, 0);
    EXPECT_TRUE(players[1]->getCounters().value(green)->setCount(2));
    Command_PromptResponse payAgain;
    payAgain.set_prompt_id(again->promptId);
    payAgain.add_option(0);
    GameEventStorage ges2;
    ASSERT_EQ(players[1]->cmdPromptResponse(payAgain, rc2, ges2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getCounters().value(green)->getCount(), 0);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
}

// #2351: "pay" with an empty pool, then mana tapped, then "decline" on the re-ask: the payer is not charged, and the
// effect happens. The first "pay" is not re-judged against the mana tapped after it.
TEST_F(UnlessPaysTest, ShortThenTappedThenDeclinedIsNotCharged)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Tithe", ZoneNames::TABLE), nullptr);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *offer = offers(players[0])[0];
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    answer(0); // pay, with nothing floating
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const int green = ManaTapper::counterIdFor(players[1], QLatin1Char('G'));
    ASSERT_GE(green, 0);
    EXPECT_TRUE(players[1]->getCounters().value(green)->setCount(2));
    answer(1); // decline on the re-ask
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getCounters().value(green)->getCount(), 2) << "declined: the mana stays";
    EXPECT_EQ(lifeOf(players[0]), life + 3) << "declined: the effect happens";
}

// #2351: short, then mana tapped, then "pay" on the re-ask: the cost is taken once, not once per answer.
TEST_F(UnlessPaysTest, ShortThenTappedThenPaidIsChargedOnce)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Tithe", ZoneNames::TABLE), nullptr);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    Server_Card *offer = offers(players[0])[0];
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    answer(0);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(0); // still short: asked again
    ASSERT_NE(game->getPendingResolve(), nullptr) << "still nothing floating: asked again";
    const int green = ManaTapper::counterIdFor(players[1], QLatin1Char('G'));
    ASSERT_GE(green, 0);
    EXPECT_TRUE(players[1]->getCounters().value(green)->setCount(5));
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getCounters().value(green)->getCount(), 3) << "the 2 is taken once";
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
}

// #2351: two unless costs for the same payer, on a link and its sub-link. The re-ask answer on the first is not
// left over for the second: the second is still asked, and not paid on its own.
TEST_F(UnlessPaysTest, TwoUnlessCostsKeepTheirAnswersApart)
{
    startGame();
    const int colorless = ManaTapper::counterIdFor(players[0], QLatin1Char('C'));
    ASSERT_GE(colorless, 0);
    const int life = lifeOf(players[0]);

    // Short, tapped, paid on the re-ask; the second question is then asked and declined.
    Server_Card *spell = place(players[0], "Test Twice", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    answer(0);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(players[0]->getCounters().value(colorless)->setCount(2));
    answer(0);
    const PendingResolve *second = game->getPendingResolve();
    ASSERT_NE(second, nullptr) << "the sub-link's unless is still asked";
    EXPECT_EQ(second->spec.kind, PromptSpec::UnlessPay);
    EXPECT_FALSE(second->spec.text.contains(QStringLiteral("Not enough mana"))) << second->spec.text.toStdString();
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 2) << "nothing is spent before the resolve";
    answer(1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 1) << "only the first cost was paid";
    EXPECT_EQ(lifeOf(players[0]), life + 5) << "the first effect is prevented, the second happens";

    // Short, tapped, declined on the re-ask; the second question is then asked and paid.
    Server_Card *again = place(players[0], "Test Twice", ZoneNames::STACK);
    ASSERT_NE(again, nullptr);
    EXPECT_TRUE(players[0]->getCounters().value(colorless)->setCount(0));
    ASSERT_EQ(resolveCmd(players[0], again), Response::RespOk);
    answer(0);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(players[0]->getCounters().value(colorless)->setCount(1));
    answer(1);
    second = game->getPendingResolve();
    ASSERT_NE(second, nullptr) << "the sub-link's unless is still asked";
    EXPECT_FALSE(second->spec.text.contains(QStringLiteral("Not enough mana"))) << second->spec.text.toStdString();
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 0) << "the one mana paid the second cost";
    EXPECT_EQ(lifeOf(players[0]), life + 5 + 2) << "the first effect happens, the second is prevented";
}

// The generic part may be payable several ways: the server still picks one, rather than refusing a payer who has
// the mana.
TEST_F(UnlessPaysTest, PayingWithAnAmbiguousGenericTakesAMana)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Tax", ZoneNames::STACK);
    const int white = ManaTapper::counterIdFor(players[0], QLatin1Char('W'));
    const int blue = ManaTapper::counterIdFor(players[0], QLatin1Char('U'));
    const int green = ManaTapper::counterIdFor(players[0], QLatin1Char('G'));
    ASSERT_GE(white, 0);
    ASSERT_GE(blue, 0);
    ASSERT_GE(green, 0);
    EXPECT_TRUE(players[0]->getCounters().value(white)->setCount(1));
    EXPECT_TRUE(players[0]->getCounters().value(blue)->setCount(1));
    EXPECT_TRUE(players[0]->getCounters().value(green)->setCount(1));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    answer(0);
    EXPECT_EQ(players[0]->getCounters().value(white)->getCount(), 0);
    EXPECT_EQ(players[0]->getCounters().value(blue)->getCount(), 0) << "generic from what is left";
    EXPECT_EQ(players[0]->getCounters().value(green)->getCount(), 1);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
}

// A twobrid shard paid with its colour is one mana, though its mana value is two: the payment is not short.
TEST_F(UnlessPaysTest, PayingATwobridWithOneColourPays)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Brid", ZoneNames::STACK);
    const int white = ManaTapper::counterIdFor(players[0], QLatin1Char('W'));
    ASSERT_GE(white, 0);
    EXPECT_TRUE(players[0]->getCounters().value(white)->setCount(1));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    answer(0);
    EXPECT_EQ(players[0]->getCounters().value(white)->getCount(), 0);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
}

// #2351: a Phyrexian shard with its colour floating is paid with that colour, not quietly turned into a decline.
TEST_F(UnlessPaysTest, PayingAPhyrexianWithItsColourSpendsIt)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Phyx", ZoneNames::STACK);
    const int white = ManaTapper::counterIdFor(players[0], QLatin1Char('W'));
    ASSERT_GE(white, 0);
    EXPECT_TRUE(players[0]->getCounters().value(white)->setCount(1));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getCounters().value(white)->getCount(), 0);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen, and no life was taken";
}

// #2351: the server never pays the life for a Phyrexian shard. A "pay" without the colour floating is asked again,
// saying so, rather than quietly read as a decline; declining then lets the effect happen.
TEST_F(UnlessPaysTest, PayingAPhyrexianWithoutItsColourAsksAgain)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Phyx", ZoneNames::STACK);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(0);
    const PendingResolve *again = game->getPendingResolve();
    ASSERT_NE(again, nullptr) << "a pay the server can't take is asked again";
    EXPECT_EQ(again->spec.kind, PromptSpec::UnlessPay);
    EXPECT_TRUE(again->spec.text.contains(QStringLiteral("never pays life"))) << again->spec.text.toStdString();
    EXPECT_EQ(lifeOf(players[0]), life);
    answer(1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life + 2) << "declined: the effect happens";

    // Tapping the colour and paying on the re-ask does pay.
    Server_Card *second = place(players[0], "Test Phyx", ZoneNames::STACK);
    ASSERT_NE(second, nullptr);
    ASSERT_EQ(resolveCmd(players[0], second), Response::RespOk);
    answer(0);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const int white = ManaTapper::counterIdFor(players[0], QLatin1Char('W'));
    ASSERT_GE(white, 0);
    EXPECT_TRUE(players[0]->getCounters().value(white)->setCount(1));
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getCounters().value(white)->getCount(), 0);
    EXPECT_EQ(lifeOf(players[0]), life + 2) << "paid: the second one does not happen";
}

// #2351: a hybrid shard with both colours floating takes one of them.
TEST_F(UnlessPaysTest, PayingAHybridWithBothColoursSpendsOne)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Hyb", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int white = ManaTapper::counterIdFor(players[0], QLatin1Char('W'));
    const int blue = ManaTapper::counterIdFor(players[0], QLatin1Char('U'));
    ASSERT_GE(white, 0);
    ASSERT_GE(blue, 0);
    EXPECT_TRUE(players[0]->getCounters().value(white)->setCount(1));
    EXPECT_TRUE(players[0]->getCounters().value(blue)->setCount(1));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getCounters().value(white)->getCount() + players[0]->getCounters().value(blue)->getCount(), 1)
        << "one mana paid the shard";
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
}

// #2351: a hybrid shard doesn't take the mana a fixed shard of the same cost needs.
TEST_F(UnlessPaysTest, PayingAHybridLeavesTheFixedShardItsColour)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Hybw", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int white = ManaTapper::counterIdFor(players[0], QLatin1Char('W'));
    const int blue = ManaTapper::counterIdFor(players[0], QLatin1Char('U'));
    ASSERT_GE(white, 0);
    ASSERT_GE(blue, 0);
    EXPECT_TRUE(players[0]->getCounters().value(white)->setCount(1));
    EXPECT_TRUE(players[0]->getCounters().value(blue)->setCount(1));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "payable: not asked again";
    EXPECT_EQ(players[0]->getCounters().value(white)->getCount(), 0);
    EXPECT_EQ(players[0]->getCounters().value(blue)->getCount(), 0);
    EXPECT_EQ(lifeOf(players[0]), life);
}

// #2351: a hybrid shard with only its second colour floating is paid with that one.
TEST_F(UnlessPaysTest, PayingAHybridWithItsSecondColourSpendsIt)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Hyb", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int blue = ManaTapper::counterIdFor(players[0], QLatin1Char('U'));
    ASSERT_GE(blue, 0);
    EXPECT_TRUE(players[0]->getCounters().value(blue)->setCount(1));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getCounters().value(blue)->getCount(), 0);
    EXPECT_EQ(lifeOf(players[0]), life);
}

// #2351: with surplus mana the fixed W keeps its W, the hybrid takes the U, and the generic something else.
TEST_F(UnlessPaysTest, PayingAHybridWithSurplusLeavesTheFixedShardItsColour)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Hybwone", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    int ids[4] = {};
    const char letters[] = {'W', 'U', 'G', 'R'};
    for (int i = 0; i < 4; ++i) {
        ids[i] = ManaTapper::counterIdFor(players[0], QLatin1Char(letters[i]));
        ASSERT_GE(ids[i], 0);
        EXPECT_TRUE(players[0]->getCounters().value(ids[i])->setCount(1));
    }
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "payable: not asked again";
    EXPECT_EQ(players[0]->getCounters().value(ids[0])->getCount(), 0) << "W paid the W";
    EXPECT_EQ(players[0]->getCounters().value(ids[1])->getCount(), 0) << "U paid the W/U";
    EXPECT_EQ(players[0]->getCounters().value(ids[2])->getCount() + players[0]->getCounters().value(ids[3])->getCount(),
              1)
        << "one of G and R paid the 1";
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
}

// #2351: two hybrid shards: the first must not take the only mana the second can use.
TEST_F(UnlessPaysTest, PayingTwoHybridsDoesNotStrandEither)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Hybtwo", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    int ids[4] = {};
    const char letters[] = {'W', 'U', 'R', 'G'};
    for (int i = 0; i < 4; ++i) {
        ids[i] = ManaTapper::counterIdFor(players[0], QLatin1Char(letters[i]));
        ASSERT_GE(ids[i], 0);
        EXPECT_TRUE(players[0]->getCounters().value(ids[i])->setCount(1));
    }
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "payable: not asked again";
    EXPECT_EQ(players[0]->getCounters().value(ids[0])->getCount(), 0);
    EXPECT_EQ(players[0]->getCounters().value(ids[1])->getCount(), 0);
    EXPECT_EQ(players[0]->getCounters().value(ids[2])->getCount() + players[0]->getCounters().value(ids[3])->getCount(),
              1);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
}

// #2351: `1 W PayLife<2>` with W, U and G floating is payable, so the payer is asked rather than declined for them.
TEST_F(UnlessPaysTest, MixedCostWithEnoughManaIsAsked)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Mixed", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    for (const char letter : {'W', 'U', 'G'}) {
        const int id = ManaTapper::counterIdFor(players[0], QLatin1Char(letter));
        ASSERT_GE(id, 0);
        EXPECT_TRUE(players[0]->getCounters().value(id)->setCount(1));
    }
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "the payer can pay, so they are asked";
    EXPECT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
    answer(1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life + 2) << "declined: the effect happens";
}

// #4467: mana and a part with an empty pool and an untapped land: the payer is asked, can tap the land and pay.
TEST_F(UnlessPaysTest, MixedManaAndPartWithEmptyPoolAndUntappedLandIsAsked)
{
    startGame();
    Server_Card *forest = place(players[0], "Forest", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Mixedone", ZoneNames::STACK);
    ASSERT_TRUE(forest && spell);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "an untapped land can pay, so the payer is asked";
    EXPECT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
    EXPECT_EQ(pending->responderId, players[0]->getPlayerId());

    answer(0); // pay, with nothing floating
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the mana is not there: asked to tap first";
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains(QStringLiteral("Not enough mana")));
    GameCommand tap;
    auto *tapMana = tap.MutableExtension(Command_TapForMana::ext);
    tapMana->set_card_id(forest->getId());
    tapMana->set_ability_index(0);
    ASSERT_EQ(send(players[0], tap), Response::RespOk) << "they may tap the land while the question is open";
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life - 2) << "paid the mana and the 2 life; no effect";
}

// #4467: mana and a part with an empty pool and nothing that could produce mana: declined without asking.
TEST_F(UnlessPaysTest, MixedManaAndPartWithNoPossibleSourceIsDeclinedWithoutAsking)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    Server_Card *spell = place(players[0], "Test Mixedone", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "no untapped mana source and an empty pool: not asked";
    EXPECT_EQ(lifeOf(players[0]), life + 2) << "declined: the effect happens";
}

// #4467: a tapped Eldrazi Spawn can still be sacrificed for mana, so the payer is asked rather than declined.
TEST_F(UnlessPaysTest, MixedManaAndPartWithATappedSacrificeSourceIsAsked)
{
    startGame();
    Server_Card *spawn = place(players[0], "Test Spawn", ZoneNames::TABLE);
    ASSERT_NE(spawn, nullptr);
    ASSERT_EQ(tapCmd(players[0], spawn, true), Response::RespOk);
    Server_Card *spell = place(players[0], "Test Mixedone", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "a tapped sacrifice source can still make mana, so the payer is asked";
    EXPECT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
}

// #4467: asking whenever the hand is not empty keeps the question from revealing which card they hold.
TEST_F(UnlessPaysTest, MixedManaAndPartWithACardInHandIsAsked)
{
    startGame();
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::HAND), nullptr);
    Server_Card *spell = place(players[0], "Test Mixedone", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr) << "the hand is not empty, so they are asked rather than leaking the card";
    EXPECT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
}

// #2351: an unless cost re-asked, then a question that isn't an unless cost. The re-ask answer is not left over for
// that question, so it is asked and the resolve isn't refused.
TEST_F(UnlessPaysTest, ReaskAnswerIsNotLeftForALaterQuestion)
{
    startGame();
    const int colorless = ManaTapper::counterIdFor(players[0], QLatin1Char('C'));
    ASSERT_GE(colorless, 0);
    const int life = lifeOf(players[0]);
    for (const int option : {0, 1}) {
        Server_Card *spell = place(players[0], "Test Thencolor", ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        players[0]->getCounters().value(colorless)->setCount(0); // false when it is already 0
        ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
        answer(0); // pay, with nothing floating
        ASSERT_NE(game->getPendingResolve(), nullptr);
        EXPECT_TRUE(players[0]->getCounters().value(colorless)->setCount(1));
        answer(option); // pay or decline on the re-ask
        const PendingResolve *next = game->getPendingResolve();
        ASSERT_NE(next, nullptr) << "the colour is still asked";
        EXPECT_NE(next->spec.kind, PromptSpec::UnlessPay);
        answer();
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), option == 0 ? 0 : 1);
    }
    EXPECT_EQ(lifeOf(players[0]), life + 2) << "only the declined one gains life";
}

TEST_F(UnlessPaysTest, SwitchedHappensOnlyWhenPaid)
{
    startGame();
    place(players[0], "Test Toll", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    Server_Card *offer = offers(players[0])[0];
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    Command_PromptResponse decline;
    decline.set_prompt_id(game->getPendingResolve()->promptId);
    decline.add_option(1);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    ASSERT_EQ(players[1]->cmdPromptResponse(decline, rc2, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(UnlessPaysTest, CancelOrTimeoutLeavesTheTriggerOnTheStack)
{
    startGame();
    place(players[0], "Test Tithe", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    Server_Card *offer = offers(players[0])[0];
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offer), Response::RespOk);
    Command_PromptResponse cancel;
    cancel.set_prompt_id(game->getPendingResolve()->promptId);
    cancel.set_cancel(true);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    ASSERT_EQ(players[0]->cmdPromptResponse(cancel, rc2, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(offers(players[0]).size(), 1) << "still there for the players to settle";
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(UnlessPaysTest, AutomationOffAutomatesNothing)
{
    startGame(false);
    place(players[0], "Test Tithe", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    EXPECT_TRUE(offers(players[0]).isEmpty());
}

TEST_F(UnlessPaysTest, PayerIsTheCasterForYou)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Tax", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->responderId, players[0]->getPlayerId());
    EXPECT_EQ(pending->spec.options.size(), 2);
}

TEST_F(UnlessPaysTest, UnsupportedCostStaysManual)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Energy", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int life = lifeOf(players[0]);
    ASSERT_NE(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(UnlessPaysTest, CounterUnlessTheSpellsControllerDeclines)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *leak = place(players[0], "Test Leak", ZoneNames::STACK);
    ASSERT_NE(victim, nullptr);
    ASSERT_NE(leak, nullptr);
    ASSERT_EQ(stackArrowCmd(players[0], leak, players[1], victim), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], leak), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
    EXPECT_EQ(pending->responderId, players[1]->getPlayerId()) << "the countered spell's controller answers";
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1) << "nothing happens before the answer";

    Command_PromptResponse decline;
    decline.set_prompt_id(pending->promptId);
    decline.add_option(1);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    ASSERT_EQ(players[1]->cmdPromptResponse(decline, rc2, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 0);
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Test Insight"), 1) << "declined: countered";
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, "Test Leak"), 1);
}

TEST_F(UnlessPaysTest, SubLinkUnlessPayerIsTheParentsTargetController)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Parent", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    const int life = lifeOf(players[0]);
    const int green = ManaTapper::counterIdFor(players[1], QLatin1Char('G'));
    ASSERT_GE(green, 0);
    EXPECT_TRUE(players[1]->getCounters().value(green)->setCount(1));

    ASSERT_EQ(arrowCmd(players[0], spell, players[1], bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId())
        << "the parent's target controller answers";
    EXPECT_TRUE(answer(players[1], 1)); // decline
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life + 2) << "declined: the effect happens";
}

TEST_F(UnlessPaysTest, SubLinkUnlessSwitchedSkipsTheLinkWhenDeclined)
{
    startGame();
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = place(players[0], "Test Parentswap", ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(spell, nullptr);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(arrowCmd(players[0], spell, players[1], bear), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    EXPECT_TRUE(answer(players[1], 1)); // decline
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life) << "switched: declining skips the link";
}

TEST_F(UnlessPaysTest, SubLinkTargetedPayerIsTheTargetedPlayer)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Parentplayer", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int life = lifeOf(players[0]);
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_CreateArrow::ext);
    cmd->set_start_player_id(players[0]->getPlayerId());
    cmd->set_start_zone(ZoneNames::STACK);
    cmd->set_start_card_id(spell->getId());
    cmd->set_target_player_id(players[1]->getPlayerId());
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    EXPECT_TRUE(answer(players[1], 1)); // decline
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life + 2) << "declined: the effect happens";
}

TEST(UnlessSpecTest, TargetedPayerNeedsTheLinksOwnTarget)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    EXPECT_EQ(checkAbilityLink(ScriptAbility::parse(
                  "DB$ GainLife | LifeAmount$ 2 | UnlessCost$ 2 | UnlessPayer$ Targeted | ValidTgts$ Opponent")),
              QStringList{});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ GainLife | LifeAmount$ 2 | UnlessCost$ 2 | UnlessPayer$ Targeted")),
        QStringList{QStringLiteral("unless:payer:Targeted")});
    EXPECT_EQ(
        checkAbilityLink(ScriptAbility::parse("DB$ GainLife | LifeAmount$ 2 | UnlessCost$ 2 | UnlessPayer$ Player")),
        QStringList{});
}

TEST_F(UnlessPaysTest, AnyPlayerPayerFirstInTurnOrderPays)
{
    startGame();
    place(players[0], "Test Levy", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    const int life = lifeOf(players[0]);
    const int colorless = ManaTapper::counterIdFor(players[0], QLatin1Char('C'));
    EXPECT_TRUE(players[0]->getCounters().value(colorless)->setCount(1));
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId()) << "the active player is asked first";
    EXPECT_TRUE(answer(players[0], 0));
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nobody else is asked once someone pays";
    EXPECT_EQ(lifeOf(players[0]), life);
    EXPECT_EQ(players[0]->getCounters().value(colorless)->getCount(), 0);
}

TEST_F(UnlessPaysTest, AnyPlayerPayerDeclinesThenNextPaysAndUndoReturnsTheMana)
{
    startGame();
    place(players[0], "Test Levy", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    const int colorless = ManaTapper::counterIdFor(players[1], QLatin1Char('C'));
    EXPECT_TRUE(players[1]->getCounters().value(colorless)->setCount(1));
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    EXPECT_TRUE(answer(players[0], 1));
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId()) << "turn order: the next player";
    EXPECT_TRUE(answer(players[1], 0));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life) << "someone paid: the effect does not happen";
    EXPECT_EQ(players[1]->getCounters().value(colorless)->getCount(), 0);

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(players[1]->getCounters().value(colorless)->getCount(), 1);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(UnlessPaysTest, AnyPlayerPayerAllDeclineLetsTheEffectHappen)
{
    startGame();
    place(players[0], "Test Levy", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        ASSERT_NE(game->getPendingResolve(), nullptr) << i;
        EXPECT_EQ(game->getPendingResolve()->responderId, players[i]->getPlayerId());
        EXPECT_TRUE(answer(players[i], 1));
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life + 3);
}

// Levy on `owner`, offered by player 1 drawing; the offer is resolved after `setup` has changed the table.
#define LEVY_RESOLVE(owner, setup)                                                                                     \
    place(players[owner], "Test Levy", ZoneNames::TABLE);                                                              \
    ASSERT_EQ(drawCmd(players[(owner) == 1 ? 2 : 1], 1), Response::RespOk);                                            \
    ASSERT_EQ(offers(players[owner]).size(), 1);                                                                       \
    setup;                                                                                                             \
    ASSERT_EQ(resolveCmd(players[owner], offers(players[owner])[0]), Response::RespOk)

TEST_F(UnlessPaysTest, AnyPlayerPayerWrapsAroundFromANonZeroActivePlayer)
{
    startGame();
    LEVY_RESOLVE(0, game->setActivePlayer(players[1]->getPlayerId()));
    EXPECT_EQ(declineAll(),
              (QList<int>{players[1]->getPlayerId(), players[2]->getPlayerId(), players[0]->getPlayerId()}));
}

TEST_F(UnlessPaysTest, AnyPlayerPayerReversedTurnOrderAsksBackwards)
{
    startGame();
    LEVY_RESOLVE(0, (game->setActivePlayer(players[1]->getPlayerId()), game->reverseTurnOrder()));
    ASSERT_TRUE(game->isTurnOrderReversed());
    EXPECT_EQ(declineAll(),
              (QList<int>{players[1]->getPlayerId(), players[0]->getPlayerId(), players[2]->getPlayerId()}));
}

TEST_F(UnlessPaysTest, AnyPlayerPayerFollowsSeatOrderNotPlayerIds)
{
    startGame();
    LEVY_RESOLVE(0, game->reorderPlayerSeats({QStringLiteral("A"), QStringLiteral("C"), QStringLiteral("B")}));
    ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    EXPECT_EQ(declineAll(),
              (QList<int>{players[0]->getPlayerId(), players[2]->getPlayerId(), players[1]->getPlayerId()}));
}

TEST_F(UnlessPaysTest, AnyPlayerPayerSkipsAConcededActivePlayerToTheNextInSeatOrder)
{
    startGame();
    LEVY_RESOLVE(1, players[0]->setConceded(true));
    ASSERT_EQ(game->getActivePlayer(), players[0]->getPlayerId());
    EXPECT_EQ(declineAll(), (QList<int>{players[1]->getPlayerId(), players[2]->getPlayerId()}))
        << "the conceded active player is skipped and the next live seat is asked first";
}

TEST_F(UnlessPaysTest, AnyPlayerPayerConcededActivePlayerReversedStartsAtThePreviousSeat)
{
    startGame();
    LEVY_RESOLVE(1, (players[0]->setConceded(true), game->reverseTurnOrder()));
    EXPECT_EQ(declineAll(), (QList<int>{players[2]->getPlayerId(), players[1]->getPlayerId()}));
}

TEST_F(UnlessPaysTest, CounterUnlessPayerTargetedDeclines)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *snub = place(players[0], "Test Snub", ZoneNames::STACK);
    ASSERT_NE(victim, nullptr);
    ASSERT_NE(snub, nullptr);
    ASSERT_EQ(stackArrowCmd(players[0], snub, players[1], victim), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snub), Response::RespOk);
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    EXPECT_EQ(pending->spec.kind, PromptSpec::UnlessPay);
    EXPECT_EQ(pending->responderId, players[1]->getPlayerId()) << "the targeted spell's controller answers";
    answer(1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Test Insight"), 1) << "declined: countered";
}

TEST_F(UnlessPaysTest, CounterUnlessTargetedPayerSacrificesTheirOwnCardAndKeepsTheSpell)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *snub = place(players[0], "Test Snubsac", ZoneNames::STACK);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr); // the caster's own: never offered
    ASSERT_NE(place(players[1], "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_EQ(stackArrowCmd(players[0], snub, players[1], victim), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snub), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    payOrDecline(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1) << "paid: not countered";
    EXPECT_EQ(countIn(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE, "Test Bear"), 1);

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(countIn(players[1], ZoneNames::TABLE, "Test Bear"), 1) << "one undo unit";
}

TEST_F(UnlessPaysTest, CounterUnlessTargetedPayerDecliningSacrificesNothingAndCountersTheSpell)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *snub = place(players[0], "Test Snubsac", ZoneNames::STACK);
    ASSERT_NE(place(players[1], "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_EQ(stackArrowCmd(players[0], snub, players[1], victim), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snub), Response::RespOk);
    payOrDecline(1);
    EXPECT_EQ(countIn(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Test Insight"), 1) << "declined: countered";
}

TEST_F(UnlessPaysTest, CounterUnlessTargetedPayerTakesTheDamageAndKeepsTheSpell)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *snub = place(players[0], "Test Snubdmg", ZoneNames::STACK);
    const int life = lifeOf(players[1]);
    const int casterLife = lifeOf(players[0]);
    ASSERT_EQ(stackArrowCmd(players[0], snub, players[1], victim), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snub), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    payOrDecline(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1) << "paid: not countered";
    EXPECT_EQ(lifeOf(players[1]), life - 4);
    EXPECT_EQ(lifeOf(players[0]), casterLife);

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), life) << "one undo unit";
}

TEST_F(UnlessPaysTest, CounterUnlessTargetedPayerDecliningTheDamageCountersTheSpell)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *snub = place(players[0], "Test Snubdmg", ZoneNames::STACK);
    const int life = lifeOf(players[1]);
    ASSERT_EQ(stackArrowCmd(players[0], snub, players[1], victim), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snub), Response::RespOk);
    payOrDecline(1);
    EXPECT_EQ(lifeOf(players[1]), life);
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Test Insight"), 1) << "declined: countered";
}

TEST_F(UnlessPaysTest, CounterUnlessTargetedPayerTakesDamageEqualToACountedX)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *snub = place(players[0], "Test Snubdx", ZoneNames::STACK);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
    const int life = lifeOf(players[1]);
    ASSERT_EQ(stackArrowCmd(players[0], snub, players[1], victim), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snub), Response::RespOk);
    payOrDecline(0);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1) << "paid: not countered";
    EXPECT_EQ(lifeOf(players[1]), life - 3) << "X is the caster's three creatures";
}

TEST_F(UnlessPaysTest, CounterUnlessTargetedPayerWithNothingToSacrificeIsNotAsked)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *snub = place(players[0], "Test Snubsac", ZoneNames::STACK);
    ASSERT_EQ(stackArrowCmd(players[0], snub, players[1], victim), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snub), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Test Insight"), 1) << "they can't pay (rule 118.3): countered";
}

TEST_F(UnlessPaysTest, CounterUnlessPayingSpendsTheManaAndKeepsTheSpell)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *leak = place(players[0], "Test Leak", ZoneNames::STACK);
    ASSERT_EQ(stackArrowCmd(players[0], leak, players[1], victim), Response::RespOk);
    const int green = ManaTapper::counterIdFor(players[1], QLatin1Char('G'));
    ASSERT_GE(green, 0);
    EXPECT_TRUE(players[1]->getCounters().value(green)->setCount(4));

    ASSERT_EQ(resolveCmd(players[0], leak), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    Command_PromptResponse pay;
    pay.set_prompt_id(game->getPendingResolve()->promptId);
    pay.add_option(0);
    GameEventStorage ges;
    ResponseContainer rc2(0);
    ASSERT_EQ(players[1]->cmdPromptResponse(pay, rc2, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1) << "paid: not countered";
    EXPECT_EQ(players[1]->getCounters().value(green)->getCount(), 1);
    EXPECT_EQ(countIn(players[0], ZoneNames::GRAVE, "Test Leak"), 1) << "the counterspell still resolves";

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(players[1]->getCounters().value(green)->getCount(), 4) << "one undo unit: the mana comes back";
}

// #3621: a "pay" without the mana used to count as paid when the payer is the target's controller, so the spell was
// saved for free. It is asked again, and only mana that was taken saves the spell.
TEST_F(UnlessPaysTest, CounterUnlessPayingWithAnEmptyPoolAsksAgainAndThenTakesTheMana)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *leak = place(players[0], "Test Leak", ZoneNames::STACK);
    ASSERT_EQ(stackArrowCmd(players[0], leak, players[1], victim), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], leak), Response::RespOk);
    answer(0); // pay, with nothing floating
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the mana was not there: asked again";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    EXPECT_TRUE(game->getPendingResolve()->spec.text.contains(QStringLiteral("Not enough mana")))
        << game->getPendingResolve()->spec.text.toStdString();
    EXPECT_EQ(countIn(players[0], ZoneNames::STACK, "Test Leak"), 1) << "nothing has happened yet";

    const int green = ManaTapper::counterIdFor(players[1], QLatin1Char('G'));
    ASSERT_GE(green, 0);
    EXPECT_TRUE(players[1]->getCounters().value(green)->setCount(4));
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getCounters().value(green)->getCount(), 1) << "the 3 is taken once";
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1) << "paid: not countered";

    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getCounters().value(green)->getCount(), 4);
    EXPECT_EQ(countIn(players[0], ZoneNames::STACK, "Test Leak"), 1);
}

// #3621: mana and life are one cost: short of the mana, the life is not lost either.
TEST_F(UnlessPaysTest, CounterUnlessManaAndLifeTakesNeitherWhileTheManaIsMissing)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *snub = place(players[0], "Test Snublife", ZoneNames::STACK);
    ASSERT_EQ(stackArrowCmd(players[0], snub, players[1], victim), Response::RespOk);
    const int life = lifeOf(players[1]);
    ASSERT_EQ(resolveCmd(players[0], snub), Response::RespOk);
    answer(0); // pay, with nothing floating
    ASSERT_NE(game->getPendingResolve(), nullptr) << "asked again";
    answer(1); // decline
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[1]), life) << "no life for a cost that was not paid";
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Test Insight"), 1) << "countered";

    ASSERT_EQ(undo(players[0]), Response::RespOk);
    ASSERT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1);
    const int green = ManaTapper::counterIdFor(players[1], QLatin1Char('G'));
    EXPECT_TRUE(players[1]->getCounters().value(green)->setCount(1));
    ASSERT_EQ(resolveCmd(players[0], zone(players[0], ZoneNames::STACK)->getCards().first()), Response::RespOk);
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getCounters().value(green)->getCount(), 0);
    EXPECT_EQ(lifeOf(players[1]), life - 1);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1) << "paid: not countered";

    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getCounters().value(green)->getCount(), 1);
    EXPECT_EQ(lifeOf(players[1]), life);
}

// #3621: the mana is read before the sacrifice, so the land that made the mana can still be the one sacrificed.
TEST_F(UnlessPaysTest, CounterUnlessTheLandTappedForTheManaCanAlsoBeSacrificed)
{
    startGame();
    Server_Card *forest = place(players[1], "Forest", ZoneNames::TABLE);
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *snub = place(players[0], "Test Snubland", ZoneNames::STACK);
    ASSERT_NE(forest, nullptr);
    ASSERT_EQ(stackArrowCmd(players[0], snub, players[1], victim), Response::RespOk);
    ASSERT_EQ(resolveCmd(players[0], snub), Response::RespOk);
    answer(0); // pay, with nothing floating
    ASSERT_NE(game->getPendingResolve(), nullptr) << "asked again";
    EXPECT_EQ(countIn(players[1], ZoneNames::TABLE, "Forest"), 1) << "nothing is sacrificed without the mana";

    GameCommand tap;
    auto *tapMana = tap.MutableExtension(Command_TapForMana::ext);
    tapMana->set_card_id(forest->getId());
    tapMana->set_ability_index(0);
    ASSERT_EQ(send(players[1], tap), Response::RespOk) << "they may tap mana while the question is open";
    const int green = ManaTapper::counterIdFor(players[1], QLatin1Char('G'));
    ASSERT_EQ(players[1]->getCounters().value(green)->getCount(), 1);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    payOrDecline(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getCounters().value(green)->getCount(), 0) << "the mana is taken";
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Forest"), 1) << "and the same land is sacrificed";
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1) << "paid: not countered";

    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getCounters().value(green)->getCount(), 1) << "the tapped mana is back in the pool";
    EXPECT_EQ(countIn(players[1], ZoneNames::TABLE, "Forest"), 1);
    EXPECT_EQ(countIn(players[0], ZoneNames::STACK, "Test Snubland"), 1);
}

// Chain Lightning: without {R}{R} the targeted player gets no copy, however often they answer "pay".
TEST_F(UnlessPaysTest, CopyForTheTargetedPlayerHappensOnlyWhenTheManaIsTaken)
{
    startGame();
    Server_Card *chain = place(players[0], "Test Chain", ZoneNames::STACK);
    ASSERT_NE(chain, nullptr);
    GameCommand command;
    auto *arrow = command.MutableExtension(Command_CreateArrow::ext);
    arrow->set_start_player_id(players[0]->getPlayerId());
    arrow->set_start_zone(ZoneNames::STACK);
    arrow->set_start_card_id(chain->getId());
    arrow->set_target_player_id(players[1]->getPlayerId());
    ASSERT_EQ(send(players[0], command), Response::RespOk);
    const int life = lifeOf(players[1]);
    const int red = ManaTapper::counterIdFor(players[1], QLatin1Char('R'));
    ASSERT_GE(red, 0);

    ASSERT_EQ(resolveCmd(players[0], chain), Response::RespOk);
    answer(0); // pay, with nothing floating
    ASSERT_NE(game->getPendingResolve(), nullptr) << "asked again, not copied for free";
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Chain"), 0);
    answer(1); // decline
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Chain"), 0) << "declined: no copy";
    EXPECT_EQ(lifeOf(players[1]), life - 3) << "the damage happens either way";

    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), life);
    ASSERT_EQ(countIn(players[0], ZoneNames::STACK, "Test Chain"), 1);
    EXPECT_TRUE(players[1]->getCounters().value(red)->setCount(2));
    ASSERT_EQ(resolveCmd(players[0], zone(players[0], ZoneNames::STACK)->getCards().first()), Response::RespOk);
    answer(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getCounters().value(red)->getCount(), 0) << "{R}{R} is taken";
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Chain"), 1) << "paid: they get the copy";
    EXPECT_EQ(lifeOf(players[1]), life - 3);

    ASSERT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getCounters().value(red)->getCount(), 2) << "one undo takes it all back";
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Chain"), 0);
    EXPECT_EQ(lifeOf(players[1]), life);
}

TEST_F(UnlessPaysTest, CounterUnlessWithoutAutomationAsksNothing)
{
    startGame(false);
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *leak = place(players[0], "Test Leak", ZoneNames::STACK);
    ASSERT_EQ(stackArrowCmd(players[0], leak, players[1], victim), Response::RespOk);
    resolveCmd(players[0], leak);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1);
}

} // namespace

// UNLESS-COSTS: non-mana unless costs.

TEST_F(UnlessPaysTest, PayingLifeLosesItInsteadOfTheEffectAndUndoReturnsIt)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Hard", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    payOrDecline(0);
    EXPECT_EQ(lifeOf(players[0]), life - 2) << "paid 2 life (rule 119.4), no life gained";
    EXPECT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(UnlessPaysTest, DecliningALifeCostLetsTheEffectHappen)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Hard", ZoneNames::STACK);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    payOrDecline(1);
    EXPECT_EQ(lifeOf(players[0]), life + 2);
}

TEST_F(UnlessPaysTest, ALifeCostTheyCantPayAsksNothing)
{
    startGame();
    ASSERT_TRUE(players[0]->getCounters().value(0)->setCount(1));
    Server_Card *spell = place(players[0], "Test Hard", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "rule 118.3: 1 life can't pay 2";
    EXPECT_EQ(lifeOf(players[0]), 3) << "declined: the effect happens";
}

TEST_F(UnlessPaysTest, AbandonAttachmentsDiscardsThenDrawsTwo)
{
    if (cardsFolder().isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    ASSERT_EQ(drawCmd(players[0], 3), Response::RespOk);
    Server_Card *spell = place(players[0], "Abandon Attachments", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int grave = zone(players[0], ZoneNames::GRAVE)->getCards().size();
    ASSERT_GT(hand, 0);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    payOrDecline(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand - 1 + 2) << "discarded one, drew two";
    EXPECT_GE(zone(players[0], ZoneNames::GRAVE)->getCards().size(), grave + 1);
    EXPECT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
}

TEST_F(UnlessPaysTest, AbandonAttachmentsDeclinedDrawsNothing)
{
    if (cardsFolder().isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    ASSERT_EQ(drawCmd(players[0], 3), Response::RespOk);
    Server_Card *spell = place(players[0], "Abandon Attachments", ZoneNames::STACK);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    payOrDecline(1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
}

TEST_F(UnlessPaysTest, AbandonAttachmentsWithAnEmptyHandAsksNothing)
{
    if (cardsFolder().isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *spell = place(players[0], "Abandon Attachments", ZoneNames::STACK);
    ASSERT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().isEmpty());
    resolveCmd(players[0], spell);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().isEmpty()) << "can't discard: declined, no draw";
}

class CryptLurkerTest : public UnlessPaysTest
{
protected:
    /// Crypt Lurker enters (cast from hand onto the table) and its trigger resolves to "sacrifice a creature".
    void enterAndChooseSacrifice(bool withBear)
    {
        startGame();
        if (withBear) {
            ASSERT_NE(place(players[0], "Test Bear", ZoneNames::TABLE), nullptr);
        }
        Server_Card *lurker = place(players[0], "Crypt Lurker", ZoneNames::HAND);
        ASSERT_NE(lurker, nullptr);
        ASSERT_EQ(moveCmd(players[0], {lurker}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
        const QList<Server_Card *> trigger = offers(players[0]);
        ASSERT_EQ(trigger.size(), 1);
        ASSERT_EQ(resolveCmd(players[0], trigger[0]), Response::RespOk);
        for (int guard = 0;
             guard < 3 && game->getPendingResolve() && game->getPendingResolve()->spec.kind != PromptSpec::UnlessPay;
             ++guard) {
            answer(); // the optional trigger and the generic choice: the first option, "sacrifice a creature"
        }
        ASSERT_NE(game->getPendingResolve(), nullptr);
        ASSERT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    }

    int creaturesInPlay()
    {
        return countIn(players[0], ZoneNames::TABLE, "Test Bear") +
               countIn(players[0], ZoneNames::TABLE, "Crypt Lurker");
    }
};

TEST_F(CryptLurkerTest, PayingSacrificesACreatureThenDraws)
{
    if (cardsFolder().isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    enterAndChooseSacrifice(true);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    payOrDecline(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(creaturesInPlay(), 1) << "one creature was sacrificed";
    EXPECT_EQ(
        countIn(players[0], ZoneNames::GRAVE, "Test Bear") + countIn(players[0], ZoneNames::GRAVE, "Crypt Lurker"), 1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 1) << "then drew a card";
    EXPECT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(creaturesInPlay(), 2) << "undo returns the sacrificed creature";
}

TEST_F(CryptLurkerTest, DecliningSacrificesNothingAndDrawsNothing)
{
    if (cardsFolder().isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    enterAndChooseSacrifice(true);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    payOrDecline(1);
    EXPECT_EQ(creaturesInPlay(), 2);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
}

// S3a2: UnlessResolveSubs$ keeps or drops the SubAbility$ chain by the payer's answer.
TEST_F(UnlessPaysTest, ResolveSubsWhenNotPaidRunsTheSubsWhenDeclined)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Subsa", ZoneNames::STACK);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    answer(1);
    EXPECT_EQ(lifeOf(players[0]), life + 7) << "declined: the effect and the SubAbility$ happen";
}

TEST_F(UnlessPaysTest, ResolveSubsWhenNotPaidSkipsTheSubsWhenPaid)
{
    startGame();
    Server_Card *spell = place(players[0], "Test Subsa", ZoneNames::STACK);
    const int life = lifeOf(players[0]);
    const int white = ManaTapper::counterIdFor(players[0], QLatin1Char('W'));
    const int green = ManaTapper::counterIdFor(players[0], QLatin1Char('G'));
    EXPECT_TRUE(players[0]->getCounters().value(white)->setCount(1));
    EXPECT_TRUE(players[0]->getCounters().value(green)->setCount(1));
    ASSERT_EQ(resolveCmd(players[0], spell), Response::RespOk);
    answer(0);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: neither the effect nor the SubAbility$ happens";
}

TEST_F(UnlessPaysTest, ResolveSubsWhenPaidRunsTheSubsOnlyWhenPaid)
{
    startGame();
    Server_Card *paidSpell = place(players[0], "Test Subsb", ZoneNames::STACK);
    const int life = lifeOf(players[0]);
    const int white = ManaTapper::counterIdFor(players[0], QLatin1Char('W'));
    const int green = ManaTapper::counterIdFor(players[0], QLatin1Char('G'));
    EXPECT_TRUE(players[0]->getCounters().value(white)->setCount(1));
    EXPECT_TRUE(players[0]->getCounters().value(green)->setCount(1));
    ASSERT_EQ(resolveCmd(players[0], paidSpell), Response::RespOk);
    answer(0);
    EXPECT_EQ(lifeOf(players[0]), life + 5) << "paid: the effect is dropped but the SubAbility$ happens";

    Server_Card *declined = place(players[0], "Test Subsb", ZoneNames::STACK);
    ASSERT_EQ(resolveCmd(players[0], declined), Response::RespOk);
    answer(1);
    EXPECT_EQ(lifeOf(players[0]), life + 7) << "declined: the effect happens, the SubAbility$ does not";
}

TEST_F(UnlessPaysTest, ResolveSubsOnCounterWithTargetedPayerDeclinedRunsTheSubs)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *counter = place(players[0], "Test Subsc", ZoneNames::STACK);
    ASSERT_EQ(stackArrowCmd(players[0], counter, players[1], victim), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], counter), Response::RespOk);
    answer(1);
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Test Insight"), 1) << "declined: countered";
    EXPECT_EQ(lifeOf(players[0]), life + 4) << "declined: WhenNotPaid subs run";
}

TEST_F(UnlessPaysTest, ResolveSubsOnCounterWithTargetedPayerPaidSkipsTheSubsAndUndoRestores)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *counter = place(players[0], "Test Subsc", ZoneNames::STACK);
    ASSERT_EQ(stackArrowCmd(players[0], counter, players[1], victim), Response::RespOk);
    const int green = ManaTapper::counterIdFor(players[1], QLatin1Char('G'));
    EXPECT_TRUE(players[1]->getCounters().value(green)->setCount(4));
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], counter), Response::RespOk);
    answer(0);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1) << "paid: not countered";
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: WhenNotPaid subs are dropped";
    EXPECT_EQ(players[1]->getCounters().value(green)->getCount(), 1);

    Command_UndoResolve undo;
    GameEventStorage undoGes;
    ResponseContainer rc2(0);
    EXPECT_EQ(players[0]->cmdUndoResolve(undo, rc2, undoGes), Response::RespOk);
    EXPECT_EQ(players[1]->getCounters().value(green)->getCount(), 4);
    EXPECT_EQ(lifeOf(players[0]), life);
}

TEST_F(UnlessPaysTest, ResolveSubsWhenPaidOnCounterRunsTheSubsOnlyWhenPaid)
{
    startGame();
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *counter = place(players[0], "Test Subsd", ZoneNames::STACK);
    ASSERT_EQ(stackArrowCmd(players[0], counter, players[1], victim), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], counter), Response::RespOk);
    answer(1);
    EXPECT_EQ(countIn(players[1], ZoneNames::GRAVE, "Test Insight"), 1) << "declined: countered";
    EXPECT_EQ(lifeOf(players[0]), life) << "declined: WhenPaid subs are dropped";

    Server_Card *victim2 = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *counter2 = place(players[0], "Test Subsd", ZoneNames::STACK);
    ASSERT_EQ(stackArrowCmd(players[0], counter2, players[1], victim2), Response::RespOk);
    EXPECT_TRUE(players[1]->getCounters().value(ManaTapper::counterIdFor(players[1], QLatin1Char('G')))->setCount(3));
    ASSERT_EQ(resolveCmd(players[0], counter2), Response::RespOk);
    answer(0);
    EXPECT_EQ(lifeOf(players[0]), life + 4) << "paid: WhenPaid subs run";
}

// V3b: the remaining cost parts and payer spellings are read.
TEST(UnlessSpecTest, V3bReadsTheRemainingCostPartsAndPayers)
{
    using rules::UnlessSpec;
    const auto parse = [](const char *text) { return UnlessSpec::parse(rules::ScriptAbility::parse(text)); };
    // tapXType: the payer taps exactly N permanents of the type.
    UnlessSpec spec = parse("DB$ GainLife | UnlessCost$ tapXType<2/Creature> | UnlessPayer$ You");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    ASSERT_TRUE(spec.hasPart);
    EXPECT_EQ(spec.paymentLink().api, QStringLiteral("Tap"));
    EXPECT_EQ(spec.paymentLink().param(QStringLiteral("CardChoices")), QStringLiteral("Creature.YouCtrl"));
    EXPECT_EQ(spec.paymentLink().param(QStringLiteral("ChoiceExactly")), QStringLiteral("True"));
    EXPECT_EQ(spec.partText(), QStringLiteral("tap 2 Creature"));
    // #2768: another payer is read too, and the payment link names them. The server can't run that link yet (#2783).
    spec = parse("DB$ GainLife | UnlessCost$ tapXType<1/Creature> | UnlessPayer$ Opponent");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    EXPECT_EQ(spec.paymentLink().param(QStringLiteral("Defined")), QStringLiteral("Opponent"));
    // A counter on another permanent is picked by the caster, so another payer stays manual.
    EXPECT_FALSE(parse("DB$ GainLife | UnlessCost$ AddCounter<1/OIL/Bear/a bear you control> | UnlessPayer$ Opponent")
                     .isSupported());
    // Reveal: the named player shows N cards of the type from their hand.
    spec = parse("DB$ GainLife | UnlessCost$ Reveal<1/Bear> | UnlessPayer$ Opponent");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    EXPECT_EQ(spec.paymentLink().api, QStringLiteral("Reveal"));
    EXPECT_EQ(spec.paymentLink().param(QStringLiteral("RevealValid")), QStringLiteral("Bear"));
    EXPECT_EQ(spec.paymentLink().param(QStringLiteral("NumCards")), QStringLiteral("1"));
    EXPECT_EQ(spec.partText(), QStringLiteral("reveal 1 Bear"));
    // Lair is a land subtype the server reads, so a non-Lair land can be returned.
    EXPECT_TRUE(
        parse("DB$ GainLife | UnlessCost$ Return<1/Land.nonLair/non-Lair land> | UnlessPayer$ You").isSupported());
    // AddCounter with no third argument is the source; another permanent is chosen, then counted.
    spec = parse("DB$ GainLife | UnlessCost$ AddCounter<1/M1M1> | UnlessPayer$ You");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.paymentLink().api, QStringLiteral("PutCounter"));
    spec = parse("DB$ GainLife | UnlessCost$ AddCounter<1/OIL/Bear/a bear you control> | UnlessPayer$ You");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    const QList<rules::ScriptAbility> links = spec.paymentLinks();
    ASSERT_EQ(links.size(), 2);
    EXPECT_EQ(links[0].api, QStringLiteral("ChooseCard"));
    EXPECT_EQ(links[0].param(QStringLiteral("Choices")), QStringLiteral("Bear"));
    EXPECT_EQ(links[0].param(QStringLiteral("ControlledByPlayer")), QStringLiteral("Chooser"));
    EXPECT_EQ(links[1].api, QStringLiteral("PutCounter"));
    EXPECT_EQ(links[1].param(QStringLiteral("Defined")), QStringLiteral("Remembered"));
    // The triggering ability's controller is the source's controller.
    EXPECT_EQ(parse("DB$ GainLife | UnlessCost$ 2 | UnlessPayer$ TriggeredSourceController").payer,
              UnlessSpec::Payer::Defined);
    EXPECT_EQ(parse("DB$ GainLife | UnlessCost$ 2 | UnlessPayer$ TriggeredSourceSAController").payer,
              UnlessSpec::Payer::Defined);
    EXPECT_EQ(parse("DB$ GainLife | UnlessCost$ 2 | UnlessPayer$ TriggeredSourceSAController").payerText,
              QStringLiteral("TriggeredSourceController"));
    // X and ChosenNumber amounts are read from the face's SVars.
    const QMap<QString, QString> svars{{QStringLiteral("X"), QStringLiteral("Count$xPaid")},
                                       {QStringLiteral("Y"), QStringLiteral("Count$ChosenNumber")}};
    const auto withSvars = [&svars](const char *text) {
        return UnlessSpec::parse(rules::ScriptAbility::parse(text), &svars);
    };
    EXPECT_TRUE(withSvars("DB$ GainLife | UnlessCost$ PayEnergy<Y> | UnlessPayer$ You").isSupported());
    EXPECT_TRUE(withSvars("DB$ GainLife | UnlessCost$ Y | UnlessPayer$ You").isSupported());
}

TEST_F(UnlessPaysTest, RevealUnlessShowsACardAndSkipsTheEffect)
{
    startGame();
    place(players[0], "Test Revunless", ZoneNames::TABLE);
    place(players[0], "Test Bear", ZoneNames::HAND);
    place(players[0], "Test Bear", ZoneNames::HAND);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(0); // pay
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the reveal asks which card";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    answer();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
    EXPECT_EQ(countIn(players[0], ZoneNames::HAND, "Test Bear"), 2) << "revealing moves nothing";
}

TEST_F(UnlessPaysTest, DiscardUnlessDiscardsThePayersPickAndSkipsTheEffect)
{
    startGame();
    place(players[0], "Test Discunless", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 2), Response::RespOk); // two cards to choose from
    const int life = lifeOf(players[0]);
    const int hand = zone(players[1], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    answer(0); // pay
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the discard asks which card";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    answer();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand - 1);
}

TEST_F(UnlessPaysTest, CounterUnlessTargetedPayerDiscardsTheirOwnCardAndKeepsTheSpell)
{
    startGame();
    ASSERT_EQ(drawCmd(players[1], 2), Response::RespOk); // cards to discard
    Server_Card *victim = place(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *counter = place(players[0], "Test Snubdisc", ZoneNames::STACK);
    ASSERT_EQ(stackArrowCmd(players[0], counter, players[1], victim), Response::RespOk);
    const int hand = zone(players[1], ZoneNames::HAND)->getCards().size();
    ASSERT_EQ(resolveCmd(players[0], counter), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    answer(0); // pay
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the discard asks which card";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    answer();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countIn(players[1], ZoneNames::STACK, "Test Insight"), 1) << "paid: not countered";
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand - 1);
    EXPECT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand);
}

TEST_F(UnlessPaysTest, TapXTypeUnlessTapsThePickAndUndoUntaps)
{
    startGame();
    place(players[0], "Test Tapunless", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(0); // pay
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the tap asks which permanent";
    answer();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(lifeOf(players[0]), life);
    // One undo unit: the permanent untaps.
    EXPECT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());
    EXPECT_EQ(lifeOf(players[0]), life);
}

// #2783: the opponent whose creature entered may tap it, and only that creature is offered (Charismatic Conqueror).
TEST_F(UnlessPaysTest, AnOpponentPaysATapCostWithThePermanentThatEntered)
{
    startGame();
    place(players[0], "Test Tapentering", ZoneNames::TABLE);
    Server_Card *other = place(players[1], "Test Bear", ZoneNames::TABLE);
    const int life = lifeOf(players[0]);
    for (Server_Card *early : offers(players[0])) {
        ASSERT_EQ(moveCmd(players[0], {early}, ZoneNames::STACK, ZoneNames::GRAVE), Response::RespOk);
    }
    Server_Card *inHand = place(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    ASSERT_EQ(moveCmd(players[1], {inHand}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    Server_Card *entered = nullptr;
    for (Server_Card *card : zone(players[1], ZoneNames::TABLE)->getCards()) {
        entered = card->getName() == QLatin1String("Test Bear") && card != other ? card : entered;
    }
    ASSERT_NE(entered, nullptr);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    answer(0); // pay
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the tap asks which permanent";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 1);
    EXPECT_EQ(game->getPendingResolve()->spec.options.first().cardId, entered->getId());
    answer();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(entered->getTapped());
    EXPECT_FALSE(other->getTapped());
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
    EXPECT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_FALSE(entered->getTapped());
    // Declining taps nothing and lets the effect happen.
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    answer(1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(entered->getTapped());
    EXPECT_EQ(lifeOf(players[0]), life + 3);
}

// #2783: once the permanent has left it can't be tapped, so nobody is asked and the effect happens.
TEST_F(UnlessPaysTest, ATapCostOfAPermanentThatLeftIsNotAsked)
{
    startGame();
    place(players[0], "Test Tapentering", ZoneNames::TABLE);
    place(players[1], "Test Bear", ZoneNames::TABLE);
    const int life = lifeOf(players[0]);
    for (Server_Card *early : offers(players[0])) {
        ASSERT_EQ(moveCmd(players[0], {early}, ZoneNames::STACK, ZoneNames::GRAVE), Response::RespOk);
    }
    const QList<Server_Card *> before = zone(players[1], ZoneNames::TABLE)->getCards();
    Server_Card *inHand = place(players[1], "Test Bear", ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    ASSERT_EQ(moveCmd(players[1], {inHand}, ZoneNames::HAND, ZoneNames::TABLE), Response::RespOk);
    for (Server_Card *card : zone(players[1], ZoneNames::TABLE)->getCards()) {
        if (!before.contains(card)) {
            ASSERT_EQ(moveCmd(players[1], {card}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
            break;
        }
    }
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life + 3);
}

// #2783: a trigger's player is named by id in the payment, the only form Blight reads besides You and Opponent.
TEST_F(UnlessPaysTest, TheTriggersPlayerPaysABlightCost)
{
    startGame();
    place(players[0], "Test Blightunless", ZoneNames::TABLE);
    Server_Card *bear = place(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    payOrDecline(0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    const int minus = bear->counterIdForType(QStringLiteral("M1M1"));
    ASSERT_GE(minus, 0);
    EXPECT_EQ(bear->getCounter(minus), 1);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
}

// #2783: any opponent may tap a creature of theirs; the first who does pays for all (Reservoir Kraken).
TEST_F(UnlessPaysTest, AnyOpponentMayPayATapCostWithTheirOwnCreature)
{
    startGame();
    Server_Card *source = place(players[0], "Test Taptide", ZoneNames::TABLE);
    Server_Card *own = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *first = place(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = place(players[2], "Test Bear", ZoneNames::TABLE);
    const int life = lifeOf(players[0]);
    GameCommand combat;
    combat.MutableExtension(Command_SetActivePhase::ext)->set_phase(4);
    ASSERT_EQ(send(players[0], combat), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId());
    answer(1); // decline
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the next opponent is asked";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[2]->getPlayerId());
    answer(0); // pay
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the tap asks which creature";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[2]->getPlayerId());
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 1) << "only the payer's own creatures";
    answer();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(second->getTapped());
    EXPECT_FALSE(first->getTapped());
    EXPECT_FALSE(own->getTapped());
    EXPECT_TRUE(source->getTapped()) << "paid: the effect happens";
    EXPECT_EQ(lifeOf(players[0]), life + 4) << "and so does the rest of the chain";
    EXPECT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_FALSE(second->getTapped());
    EXPECT_FALSE(source->getTapped());
    EXPECT_EQ(lifeOf(players[0]), life);
    // Nobody pays: nothing happens.
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    answer(1);
    answer(1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_FALSE(source->getTapped());
    EXPECT_EQ(lifeOf(players[0]), life);
}

// #2783: paying a tap cost of two runs the effect after it, and the not-paid part stays away (Rent Is Due).
TEST_F(UnlessPaysTest, ATapCostOfTwoIsPaidBeforeTheEffect)
{
    startGame();
    place(players[0], "Test Taprent", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bear2 = place(players[0], "Test Bear", ZoneNames::TABLE);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameCommand combat;
    combat.MutableExtension(Command_SetActivePhase::ext)->set_phase(4);
    ASSERT_EQ(send(players[0], combat), Response::RespOk);
    ASSERT_EQ(offers(players[0]).size(), 1);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    answer(0); // pay
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the tap asks which permanents";
    EXPECT_EQ(game->getPendingResolve()->spec.min, 2);
    answer();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_TRUE(bear2->getTapped());
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 1);
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE, "Test Taprent"), 1);
}

TEST_F(UnlessPaysTest, ReturnNonLairLandUnlessReturnsItAndSkipsTheEffect)
{
    startGame();
    place(players[0], "Test Lairunless", ZoneNames::TABLE);
    place(players[0], "Forest", ZoneNames::TABLE);
    place(players[0], "Forest", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(0); // pay
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the return asks which land";
    answer();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
    EXPECT_EQ(countIn(players[0], ZoneNames::HAND, "Forest"), 1);
    EXPECT_EQ(countIn(players[0], ZoneNames::TABLE, "Forest"), 1);
}

TEST_F(UnlessPaysTest, AddCounterOnAnotherPermanentCountsItAndUndoRemovesIt)
{
    startGame();
    place(players[0], "Test Addother", ZoneNames::TABLE);
    Server_Card *bear = place(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *bear2 = place(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(drawCmd(players[1], 1), Response::RespOk);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], offers(players[0])[0]), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(0); // pay
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the choice asks which permanent";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    answer();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    const int oil = bear->counterIdForType(QStringLiteral("OIL"));
    ASSERT_GE(oil, 0);
    EXPECT_EQ(bear->getCounter(oil) + bear2->getCounter(oil), 1);
    EXPECT_EQ(lifeOf(players[0]), life + 3) << "switched: paying lets the effect happen";
    EXPECT_EQ(undo(players[0]), Response::RespOk);
    EXPECT_EQ(bear->getCounter(oil) + bear2->getCounter(oil), 0);
    EXPECT_EQ(lifeOf(players[0]), life);
}

// ---- #2092: trigger costs that sacrifice or return the trigger's own source -----------------------------------

class TriggerSourceUnlessTest : public UnlessPaysTest
{
protected:
    static constexpr int kDeclareAttackers = 5;
    static constexpr int kDeclareBlockers = 6;

    /// Puts @p name on @p who's battlefield and declares it against player @p defender.
    Server_Card *attack(Server_Player *who, const QString &name, int defender)
    {
        Server_Card *card = place(who, name, ZoneNames::TABLE);
        card->setPT(QStringLiteral("2/2"));
        Command_DeclareAttacker cmd;
        cmd.set_card_id(card->getId());
        cmd.set_defender_player_id(players[defender]->getPlayerId());
        cmd.set_defender_card_id(-1);
        GameEventStorage ges;
        EXPECT_EQ(who->cmdDeclareAttacker(cmd, rc, ges), Response::RespOk);
        return card;
    }

    /// Confirms the attackers, then the blockers of player 1.
    void toDamage()
    {
        Command_ConfirmCombat confirm;
        confirm.set_step(Command_ConfirmCombat::ATTACKERS);
        GameEventStorage ges;
        ASSERT_EQ(players[0]->cmdConfirmCombat(confirm, rc, ges), Response::RespOk);
        game->setActivePhase(kDeclareBlockers);
        Command_ConfirmCombat blocks;
        blocks.set_step(Command_ConfirmCombat::BLOCKERS);
        GameEventStorage g3;
        ASSERT_EQ(players[1]->cmdConfirmCombat(blocks, rc, g3), Response::RespOk);
    }

    Response::ResponseCode deal()
    {
        Command_DealCombatDamage cmd;
        GameEventStorage ges;
        const Response::ResponseCode response = players[0]->cmdDealCombatDamage(cmd, rc, ges);
        ges.sendToGame(game);
        return response;
    }

    /// Moves @p card from @p from's battlefield to @p to's: a control change, not a zone change.
    void giveControl(Server_Player *from, Server_Player *to, Server_Card *card)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(from->moveCard(ges, zone(from, ZoneNames::TABLE), {&move}, zone(to, ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
    }

    struct DamageOffer
    {
        Server_Card *attacker = nullptr;
        Server_Card *offer = nullptr;
    };

    /// Attacks with @p name for player 0, deals the combat damage and returns the attacker and its one trigger offer.
    DamageOffer damageTrigger(const QString &name)
    {
        startGame();
        game->setActivePhase(kDeclareAttackers);
        DamageOffer result;
        result.attacker = attack(players[0], name, 1);
        toDamage();
        EXPECT_EQ(deal(), Response::RespOk);
        const QList<Server_Card *> offered = offers(players[0]);
        EXPECT_EQ(offered.size(), 1);
        result.offer = offered.isEmpty() ? nullptr : offered.first();
        return result;
    }
};

TEST_F(TriggerSourceUnlessTest, SacrificingTheTriggerSourcePaysAndSkipsTheEffect)
{
    const DamageOffer trigger = damageTrigger("Test Sacker");
    ASSERT_NE(trigger.offer, nullptr);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], trigger.offer), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr) << "the source is there: the cost is offered";
    EXPECT_EQ(game->getPendingResolve()->responderId, players[0]->getPlayerId());
    answer(0); // pay: sacrifice the source
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(trigger.attacker->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
}

TEST_F(TriggerSourceUnlessTest, ATriggerSourceThatDiedIsNotOfferedAndTheEffectHappens)
{
    const DamageOffer trigger = damageTrigger("Test Sacker");
    ASSERT_NE(trigger.offer, nullptr);
    ASSERT_EQ(moveCmd(players[0], {trigger.attacker}, ZoneNames::TABLE, ZoneNames::GRAVE), Response::RespOk);
    place(players[0], "Test Bear", ZoneNames::TABLE); // another permanent the old count would have accepted
    const int life = lifeOf(players[0]);
    const int gaps = game->gapRecorder().total();
    ASSERT_EQ(resolveCmd(players[0], trigger.offer), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "nothing to sacrifice: not asked";
    EXPECT_EQ(lifeOf(players[0]), life + 3) << "declined: the effect happens";
    EXPECT_GT(game->gapRecorder().total(), gaps) << "why it was not offered is on record";
}

TEST_F(TriggerSourceUnlessTest, ATriggerSourceControlledByAnotherPlayerIsNotOfferedAndTheEffectHappens)
{
    const DamageOffer trigger = damageTrigger("Test Sacker");
    ASSERT_NE(trigger.offer, nullptr);
    giveControl(players[0], players[2], trigger.attacker);
    place(players[0], "Test Bear", ZoneNames::TABLE); // another permanent the old count would have accepted
    const int life = lifeOf(players[0]);
    const int gaps = game->gapRecorder().total();
    ASSERT_EQ(resolveCmd(players[0], trigger.offer), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "not their permanent: not asked";
    EXPECT_EQ(lifeOf(players[0]), life + 3) << "declined: the effect happens";
    EXPECT_EQ(countIn(players[2], ZoneNames::TABLE, "Test Sacker"), 1) << "the other controller keeps it";
    EXPECT_GT(game->gapRecorder().total(), gaps);
}

TEST_F(TriggerSourceUnlessTest, ReturningTheTriggerSourcePaysAndSkipsTheEffect)
{
    const DamageOffer trigger = damageTrigger("Test Returner");
    ASSERT_NE(trigger.offer, nullptr);
    const int life = lifeOf(players[0]);
    ASSERT_EQ(resolveCmd(players[0], trigger.offer), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answer(0); // pay: return the source to its owner's hand
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(countIn(players[0], ZoneNames::HAND, "Test Returner"), 1);
    EXPECT_EQ(lifeOf(players[0]), life) << "paid: the effect does not happen";
}
