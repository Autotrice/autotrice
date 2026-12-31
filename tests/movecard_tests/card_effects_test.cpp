/** @file card_effects_test.cpp
 *  @brief Tests for Command_ResolveCard: the server running a spell's Forge script
 *         (docs/forge-rules.md, steps 3 and 5). Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/rewind_vote.h"
#include "game/server_arrow.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
#include "game/server_player.h"
#include "game/server_pt_statics.h"
#include "game/server_rules_support.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QFile>
#include <QList>
#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_concede.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_create_token.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_draw_cards.pb.h>
#include <libcockatrice/protocol/pb/command_flip_card.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_set_designation.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_delete_arrow.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_move_card.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/event_reveal_cards.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/event_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_player.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_zone.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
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
    void sendProtocolItem(const GameEventContainer &) override
    {
    }
    void sendProtocolItem(const RoomEvent &) override
    {
    }
};

/// A server with a card script library, as Servatrice has when game/forge_cardsfolder is set.
class ScriptedServer : public FakeServer
{
public:
    rules::CardScriptLibrary library;
    bool hasLibrary = true;
    const rules::CardScriptLibrary *getCardScriptLibrary() const override
    {
        return hasLibrary ? &library : nullptr;
    }
    int getPromptTimeoutSeconds() const override
    {
        return 3;
    }
};

const char *kScripts[][2] = {
    {"counterspell", "Name:Test Counterspell\nManaCost:U U\nTypes:Instant\n"
                     "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card\n"},
    {"negate", "Name:Test Negate\nManaCost:1 U\nTypes:Instant\n"
               "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card.nonCreature\n"},
    {"denial", "Name:Test Denial\nManaCost:1 U\nTypes:Instant\n"
               "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | Destination$ Exile\n"},
    {"lapse", "Name:Test Lapse\nManaCost:1 U\nTypes:Instant\n"
              "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card | Destination$ Library\n"},
    {"decay", "Name:Test Decay\nManaCost:B G\nTypes:Instant\n"
              "R:Event$ Counter | ValidCard$ Card.Self | ValidSA$ Spell | Layer$ CantHappen\n"
              "A:SP$ Destroy | ValidTgts$ Creature\n"},
    {"sequester", "Name:Test Sequester\nManaCost:1 U U\nTypes:Instant\n"
                  "A:SP$ Counter | TargetType$ Spell,Activated,Triggered | ValidTgts$ Card\n"},
    {"spelljack", "Name:Test Spelljack\nManaCost:1 U\nTypes:Instant\n"
                  "A:SP$ ChangeZone | Origin$ Stack | Destination$ Exile | TargetType$ Spell.OppCtrl | "
                  "TgtZone$ Stack | ValidTgts$ Card\n"},
    {"spellmine", "Name:Test Spellmine\nManaCost:1 U\nTypes:Instant\n"
                  "A:SP$ ChangeZone | Origin$ Stack | Destination$ Exile | TargetType$ Spell.YouCtrl | "
                  "TgtZone$ Stack | ValidTgts$ Card\n"},
    {"shellk", "Name:Test Shellk\nManaCost:2 U\nTypes:Instant\n"
               "A:SP$ ChangeZone | Origin$ Stack | Destination$ Exile | TargetValidTargeting$ You | "
               "ValidTgts$ Card.Instant,Card.Sorcery\n"},
    {"insight", "Name:Test Insight\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 2\n"},
    {"badfilter", "Name:Test Bad Filter\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ DestroyAll | ValidCards$ Creature.IsRemembered\n"},
    {"badtrigger", "Name:Test Bad Trigger\nManaCost:1\nTypes:Enchantment\n"
                   "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                   "ValidCard$ Creature.IsRemembered | Execute$ TrigDraw | TriggerZones$ Battlefield\n"
                   "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"bargain", "Name:Test Bargain\nManaCost:1 B\nTypes:Sorcery\n"
                "A:SP$ GainLife | LifeAmount$ 3 | SubAbility$ DBDrain\n"
                "SVar:DBDrain:DB$ LoseLife | Defined$ Player.Opponent | LifeAmount$ 2\n"},
    {"purge", "Name:Test Purge\nManaCost:2 W W\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature\n"},
    {"bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"golem", "Name:Test Golem\nManaCost:4\nTypes:Artifact Creature Golem\nPT:3/3\nK:Indestructible\n"},
    {"sword", "Name:Test Sword\nManaCost:2\nTypes:Artifact Equipment\n"},
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"smite", "Name:Test Smite\nManaCost:1 B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature\n"},
    {"banish", "Name:Test Banish\nManaCost:1 W\nTypes:Instant\n"
               "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.OppCtrl\n"},
    {"recall", "Name:Test Recall\nManaCost:U\nTypes:Instant\n"
               "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Permanent\n"},
    {"bury", "Name:Test Bury\nManaCost:2 U\nTypes:Instant\n"
             "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Library | LibraryPosition$ -1 | "
             "ValidTgts$ Creature\n"},
    {"tuck", "Name:Test Tuck\nManaCost:2 U\nTypes:Instant\n"
             "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Library | ValidTgts$ Creature\n"},
    {"jab", "Name:Test Jab\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Opponent | NumDmg$ 2\n"},
    {"wardbear", "Name:Test Ward Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Hexproof\n"},
    {"mantle",
     "Name:Test Mantle\nManaCost:2 W\nTypes:Enchantment\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player | Prevent$ True | PlayerTurn$ False\n"},
    {"churn", "Name:Test Churn\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Mill | ValidTgts$ Player | NumCards$ 2\n"},
    {"inspiration",
     "Name:Test Inspiration\nManaCost:3 U\nTypes:Instant\n"
     "A:SP$ Draw | NumCards$ 2 | ValidTgts$ Player | SpellDescription$ Target player draws two cards.\n"},
    {"halfmill", "Name:Test Half Mill\nManaCost:4 U U\nTypes:Instant\n"
                 "A:SP$ Mill | ValidTgts$ Opponent | NumCards$ X\nSVar:X:TargetedPlayer$CardsInLibrary/HalfUp\n"},
    {"grind", "Name:Test Grind\nManaCost:U\nTypes:Sorcery\nA:SP$ Mill | NumCards$ 3 | Defined$ You\n"},
    {"crown", "Name:Test Crown\nManaCost:2 W\nTypes:Sorcery\nA:SP$ BecomeMonarch | Defined$ You\n"},
    {"dare", "Name:Test Dare\nManaCost:2 B\nTypes:Sorcery\nA:SP$ TakeInitiative | Defined$ You\n"},
    {"rival", "Name:Test Rival\nManaCost:2 W\nTypes:Sorcery\nA:SP$ BecomeMonarch | Defined$ Player.Opponent\n"},
    {"chill", "Name:Test Chill\nManaCost:U\nTypes:Instant\nA:SP$ Tap | ValidTgts$ Creature\n"},
    {"thaw", "Name:Test Thaw\nManaCost:G\nTypes:Instant\nA:SP$ Untap | ValidTgts$ Creature\n"},
    {"boon", "Name:Test Boon\nManaCost:2 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 2 | Optional$ True\n"},
    {"pick", "Name:Test Pick\nManaCost:2 U\nTypes:Sorcery\n"
             "A:SP$ Charm | Choices$ DBDraw,DBGain\n"
             "SVar:DBDraw:DB$ Draw | NumCards$ 1 | SpellDescription$ Draw a card.\n"
             "SVar:DBGain:DB$ GainLife | LifeAmount$ 4 | SpellDescription$ Gain 4 life.\n"},
    {"twinmode", "Name:Test Twin Mode\nManaCost:2 U\nTypes:Sorcery\n"
                 "A:SP$ Charm | Choices$ DBDraw,DBGain | CharmNum$ 2\n"
                 "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"
                 "SVar:DBGain:DB$ GainLife | LifeAmount$ 4\n"},
    {"favor", "Name:Test Favor\nManaCost:W\nTypes:Sorcery\n"
              "A:SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ DBGive\n"
              "SVar:DBGive:DB$ GainLife | Defined$ ChosenPlayer | LifeAmount$ 5\n"},
    {"mindrot", "Name:Test Mind Rot\nManaCost:2 B\nTypes:Sorcery\n"
                "A:SP$ Discard | ValidTgts$ Player | NumCards$ 2 | Mode$ TgtChoose\n"},
    {"rummage", "Name:Test Rummage\nManaCost:1 R\nTypes:Sorcery\n"
                "A:SP$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | SubAbility$ DBDraw\n"
                "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"loot", "Name:Test Loot\nManaCost:1 U\nTypes:Sorcery\n"
             "A:SP$ Draw | NumCards$ 2 | SubAbility$ DBDiscard\n"
             "SVar:DBDiscard:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose\n"},
    {"sneer", "Name:Test Sneer\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ Discard | Defined$ Player.Opponent | NumCards$ 1 | Mode$ TgtChoose\n"},
    {"cull",
     "Name:Test Cull\nManaCost:B\nTypes:Sorcery\n"
     "A:SP$ Discard | Defined$ Player.Opponent | NumCards$ 1 | Mode$ TgtChoose | DiscardValid$ Card.Creature\n"},
    {"churner", "Name:Test Churner\nManaCost:B\nTypes:Sorcery\n"
                // #2413 made Mode$ RevealTgtChoose supported; NotRemembered still has no reader.
                "A:SP$ Discard | Defined$ You | NumCards$ 1 | Mode$ NotRemembered\n"},
    {"edict", "Name:Test Edict\nManaCost:1 B\nTypes:Sorcery\n"
              "A:SP$ Sacrifice | Defined$ Player.Opponent | SacValid$ Creature\n"},
    {"mandate", "Name:Test Mandate\nManaCost:2 B\nTypes:Sorcery\n"
                "A:SP$ Sacrifice | ValidTgts$ Player | SacValid$ Creature | Amount$ 2\n"},
    {"hollow", "Name:Test Hollow\nManaCost:W\nTypes:Sorcery\nA:SP$ Charm | Choices$ DBNowhere\n"},
    {"badfavor", "Name:Test Bad Favor\nManaCost:W\nTypes:Sorcery\n"
                 "A:SP$ GainLife | Defined$ ChosenPlayer | LifeAmount$ 5\n"},
    {"chime", "Name:Test Chime\nManaCost:2\nTypes:Artifact Creature Construct\nPT:1/1\n"
              "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
              "Execute$ TrigDraw | TriggerDescription$ When this enters, draw a card.\n"
              "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"twin", "Name:Test Twin\nManaCost:3\nTypes:Artifact Creature Construct\nPT:1/1\n"
             "T:Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDraw\n"
             "T:Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigLife\n"
             "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"
             "SVar:TrigLife:DB$ GainLife | LifeAmount$ 2\n"},
    {"reaper", "Name:Test Reaper\nManaCost:3 B\nTypes:Creature Zombie\nPT:3/2\n"
               "T:Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigKill\n"
               "SVar:TrigKill:DB$ Destroy | ValidTgts$ Creature.Other\n"},
    {"cobbler", "Name:Test Cobbler\nManaCost:2\nTypes:Creature Elf\nPT:1/1\n"
                "T:Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDig\n"
                "SVar:TrigDig:DB$ Dig | DigNum$ X\n"},
    {"shrouded",
     "Name:Test Shrouded\nManaCost:2\nTypes:Creature Elf\nPT:1/1\n"
     "T:Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDraw\n"
     "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidTarget$ Player | Prevent$ True | PlayerTurn$ False\n"},
    {"flamegale", "Name:Test Flame\nManaCost:R\nTypes:Instant\n"
                  "T:Mode$ ChangesZone | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDraw\n"
                  "SVar:TrigDraw:DB$ Draw | NumCards$ 1\nAlternateMode:Split\n\nALTERNATE\n\n"
                  "Name:Test Gale\nManaCost:U\nTypes:Instant\n"},
    {"banner", "Name:Test Banner\nManaCost:2 W\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    // Mirari's Wake's script (cockatrice-commander#1212): the anthem beside a TapsForMana mana trigger.
    {"wake", "Name:Test Wake\nManaCost:3 G W\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1 | "
             "Description$ Creatures you control get +1/+1.\n"
             "T:Mode$ TapsForMana | ValidCard$ Land | Activator$ You | Execute$ TrigMana | TriggerZones$ Battlefield | "
             "Static$ True | TriggerDescription$ Whenever you tap a land for mana, add one mana of any type that land "
             "produced.\n"
             "SVar:TrigMana:DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | Defined$ You\n"},
    {"captain", "Name:Test Captain\nManaCost:1 W\nTypes:Creature Human\nPT:2/2\n"
                "S:Mode$ Continuous | Affected$ Creature.Other+YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"blight", "Name:Test Blight\nManaCost:2 B\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.OppCtrl | AddPower$ -1 | AddToughness$ -1\n"},
    {"mask", "Name:Test Mask\nManaCost:1 U\nTypes:Enchantment\n"
             "S:Mode$ Continuous | Affected$ Creature | SetPower$ 1 | SetToughness$ 1 "
             "| Condition$ TestNeverSupported\n"},
    {"rally", "Name:Test Rally\nManaCost:2 R\nTypes:Creature Human\nPT:1/1\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ X\nSVar:X:Count$Valid Creature.YouCtrl\n"},
    {"shifter", "Name:Test Shifter\nManaCost:3\nTypes:Creature Shapeshifter\nPT:*/*\n"},
    {"blade", "Name:Test Blade\nManaCost:2\nTypes:Artifact Equipment\n"
              "S:Mode$ Continuous | Affected$ Creature.EquippedBy | AddPower$ 2\n"},
    {"elflord", "Name:Test Elf Lord\nManaCost:G G\nTypes:Creature Elf\nPT:1/1\n"
                "S:Mode$ Continuous | Affected$ Elf.Other+YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"warden", "Name:Test Warden\nManaCost:2 W\nTypes:Creature Human\nPT:1/1\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Vigilance\n"},
    {"mood",
     "Name:Test Mood\nManaCost:2 R\nTypes:Creature Elemental\nPT:*/*\n"
     "S:Mode$ Continuous | CharacteristicDefining$ True | Condition$ PlayerTurn | SetPower$ 4 | SetToughness$ 4\n"},
    {"uncounted", "Name:Test Uncounted\nManaCost:2 R\nTypes:Creature Elemental\nPT:*/*\n"
                  "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X\n"
                  "SVar:X:Count$ValidHand Card.OppCtrl\n"},
    {"swarm", "Name:Test Swarm\nManaCost:3 G\nTypes:Creature Swarm\nPT:*/*\n"
              "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X\n"
              "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"grower", "Name:Test Grower\nManaCost:1 B\nTypes:Creature Zombie\nPT:*/1+*\n"
               "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ Y\n"
               "SVar:X:Count$ValidGraveyard Card.YouOwn\nSVar:Y:SVar$X/Plus.1\n"},
    {"scholar", "Name:Test Scholar\nManaCost:2 U\nTypes:Creature Human Wizard\nPT:*/3\n"
                "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X\n"
                "SVar:X:Count$ValidHand Card.YouOwn\n"},
    {"tyrant", "Name:Test Tyrant\nManaCost:3 R\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ X\n"
               "SVar:X:Count$Valid Land.YouCtrl/Twice\n"},
    {"drain", "Name:Test Drain\nManaCost:3 B\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.OppCtrl | AddToughness$ -X\n"
              "SVar:X:Count$Valid Land.YouCtrl\n"},
    {"oddity", "Name:Test Oddity\nManaCost:2 G\nTypes:Enchantment\n"
               "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ X\n"
               "SVar:X:Count$NoSuchCountExpression\n"},
    {"sprawl", "Name:Test Sprawl\nManaCost:5\nTypes:Creature Elemental\nPT:*/*\n"
               "S:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X\n"
               "SVar:X:Count$Domain\n"},
    {"mire", "Name:Test Mire\nTypes:Land Swamp\n"},
    {"morpher", "Name:Test Morpher\nManaCost:1 G\nTypes:Creature Shapeshifter\nPT:1/1\nK:Changeling\n"},
    {"reshaper", "Name:Test Reshaper\nManaCost:2 U\nTypes:Enchantment\n"
                 "S:Mode$ Continuous | Affected$ Land.YouCtrl | AddType$ Creature\n"},
    {"pumper", "Name:Test Pumper\nManaCost:1 R\nTypes:Creature Beast\nPT:1/1\n"
               "S:Mode$ Continuous | AffectedDefined$ Self | AddPower$ X\nSVar:X:Count$Valid Creature.Other+YouCtrl\n"},
    {"ashen", "Name:Test Ashen\nManaCost:1 R\nTypes:Creature Elemental\nPT:1/1\n"
              "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Graveyard | ReplaceWith$ Exiled\n"
              "SVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"voidstone",
     "Name:Test Voidstone\nManaCost:2\nTypes:Enchantment\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card | Destination$ Graveyard | "
     "ReplaceWith$ Exiled\nSVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"oppvoid",
     "Name:Test Oppvoid\nManaCost:2\nTypes:Enchantment\n"
     "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card.OppOwn | Destination$ Graveyard | "
     "ReplaceWith$ Exiled\nSVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"anchor", "Name:Test Anchor\nManaCost:1\nTypes:Creature Spirit\nPT:1/1\n"
               "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Graveyard | ReplaceWith$ Exiled | Optional$ True\n"
               "SVar:Exiled:DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    {"limbo", "Name:Test Limbo\nManaCost:3 W\nTypes:Enchantment\n"
              "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Card | Destination$ Graveyard | "
              "ReplaceWith$ Elsewhere\n"},
    {"hush", "Name:Test Hush\nManaCost:2 U\nTypes:Enchantment\n"
             "R:Event$ Counter | ActiveZones$ Battlefield | ValidSA$ Spell | ReplaceWith$ Nothing\n"},
    {"shade", "Name:Test Shade\nManaCost:B\nTypes:Enchantment\n"
              "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Graveyard | ReplaceWith$ Elsewhere\n"},
    {"tide", "Name:Test Tide\nManaCost:2 U\nTypes:Enchantment\n"
             "R:Event$ Moved | ActiveZones$ Battlefield | ValidCard$ Creature.OppCtrl | Destination$ Battlefield | "
             "ReplaceWith$ ETBTapped\n"},
    {"dryad", "Name:Test Dryad Land\nTypes:Land Creature\nPT:1/1\n"
              "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ ETBTapped\n"},
    {"tapland", "Name:Test Tapland\nTypes:Land\n"
                "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplacementResult$ Updated | "
                "ReplaceWith$ ETBTapped | Description$ CARDNAME enters tapped.\n"
                "SVar:ETBTapped:DB$ Tap | Defined$ Self | ETB$ True\n"},
    {"mdfcland", "Name:Test Spellside\nManaCost:1 R\nTypes:Sorcery\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1\n"
                 "AlternateMode:Modal\n\nALTERNATE\n\nName:Test Landside\nTypes:Land\n"
                 "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplacementResult$ Updated | "
                 "ReplaceWith$ ETBTapped | Description$ CARDNAME enters tapped.\n"
                 "SVar:ETBTapped:DB$ Tap | Defined$ Self | ETB$ True\n"},
    {"tapchime", "Name:Test Tapchime\nTypes:Land\n"
                 "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplacementResult$ Updated | "
                 "ReplaceWith$ ETBTapped | Description$ CARDNAME enters tapped.\n"
                 "SVar:ETBTapped:DB$ Tap | Defined$ Self | ETB$ True\n"
                 "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | "
                 "Execute$ TrigDraw\nSVar:TrigDraw:DB$ Draw | NumCards$ 1\n"},
    {"checkland", "Name:Test Checkland\nTypes:Land\n"
                  "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplacementResult$ Updated | "
                  "ReplaceWith$ LandTapped\n"
                  "SVar:LandTapped:DB$ Tap | Defined$ Self | ETB$ True | ConditionPresent$ Land.YouCtrl | "
                  "ConditionCompare$ LT2\n"},
    {"islandcheck",
     "Name:Test Islandcheck\nTypes:Land\n"
     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplacementResult$ Updated | "
     "ReplaceWith$ LandTapped\n"
     "SVar:LandTapped:DB$ Tap | Defined$ Self | ETB$ True | ConditionPresent$ Island.YouCtrl,Swamp.YouCtrl | "
     "ConditionCompare$ EQ0\n"},
    {"fastland", "Name:Test Fastland\nTypes:Land\n"
                 "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplacementResult$ Updated | "
                 "ReplaceWith$ LandTapped\n"
                 "SVar:LandTapped:DB$ Tap | Defined$ Self | ETB$ True | ConditionPresent$ Land.YouCtrl | "
                 "ConditionCompare$ GT2\n"},
    {"crowdland", "Name:Test Crowdland\nTypes:Land\n"
                  "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplacementResult$ Updated | "
                  "ReplaceWith$ LandTapped\n"
                  "SVar:LandTapped:DB$ Tap | Defined$ Self | ETB$ True | ConditionCheckSVar$ ETBCheck | "
                  "ConditionSVarCompare$ LT2\n"
                  "SVar:ETBCheck:PlayerCountOpponents$Amount\n"},
    {"lifeland", "Name:Test Lifeland\nTypes:Land\n"
                 "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplacementResult$ Updated | "
                 "ReplaceWith$ LandTapped\n"
                 "SVar:LandTapped:DB$ Tap | Defined$ Self | ETB$ True | ConditionCheckSVar$ X | "
                 "ConditionSVarCompare$ GT13\n"
                 "SVar:X:PlayerCountPlayers$LowestLifeTotal\n"},
    {"shockland", "Name:Test Shockland\nTypes:Land\n"
                  "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplacementResult$ Updated | "
                  "ReplaceWith$ DBTap\n"
                  "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ PayLife<2> | UnlessPayer$ You | "
                  "StackDescription$ enters tapped.\n"},
    {"revealland",
     "Name:Test Revealland\nTypes:Land\n"
     "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplacementResult$ Updated | "
     "ReplaceWith$ DBTap\n"
     "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ Reveal<1/Island> | UnlessPayer$ You\n"},
    {"island", "Name:Island\nTypes:Basic Land Island\n"},
    {"sloth", "Name:Test Sloth\nManaCost:2\nTypes:Creature Sloth\nPT:3/3\n"
              "R:Event$ Untap | ValidCard$ Card.Self | ValidStepTurnToController$ You | Layer$ CantHappen | "
              "Description$ CARDNAME doesn't untap during your untap step.\n"},
    {"maybe", "Name:Test Maybe\nManaCost:B\nTypes:Instant\n"
              "A:SP$ Destroy | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 1\n"},
    {"maybetwo", "Name:Test Maybe Two\nManaCost:B\nTypes:Sorcery\n"
                 "A:SP$ Tap | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 1 | SubAbility$ DBCounter\n"
                 "SVar:DBCounter:DB$ PutCounter | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 1 | "
                 "CounterType$ P1P1 | CounterNum$ 1\n"},
    {"countermode", "Name:Test Counter Mode\nManaCost:U\nTypes:Instant\n"
                    "A:SP$ Charm | Choices$ DBCounter,DBGain\n"
                    "SVar:DBCounter:DB$ Counter | TargetType$ Spell | ValidTgts$ Card | SpellDescription$ Counter.\n"
                    "SVar:DBGain:DB$ GainLife | LifeAmount$ 4 | SpellDescription$ Gain 4 life.\n"},
    {"shroudbear", "Name:Test Shroud Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Shroud\n"},
    {"probear", "Name:Test Pro Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Protection from red\n"},
    {"warded", "Name:Test Warded Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\nK:Ward:2\n"},
    {"cheap", "Name:Test Cheap Smite\nManaCost:B\nTypes:Instant\nA:SP$ Destroy | ValidTgts$ Creature.Unreadable\n"},
    {"modal", "Name:Test Modal\nManaCost:1 R\nTypes:Instant\n"
              "A:SP$ Destroy | ValidTgts$ Creature\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1\n"},
    {"twice", "Name:Test Twice\nManaCost:1 R\nTypes:Instant\n"
              "A:SP$ Destroy | ValidTgts$ Creature | SubAbility$ DBTwo\n"
              "SVar:DBTwo:DB$ DealDamage | ValidTgts$ Player | NumDmg$ 1\n"},
    {"emberfrost", "Name:Test Ember\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Player | NumDmg$ 1\n"
                   "AlternateMode:Split\n\nALTERNATE\n\nName:Test Frost\nManaCost:U\nTypes:Instant\n"
                   "A:SP$ Draw | NumCards$ 1\n"},
    {"blast", "Name:Test Blast\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 3\n"},
    {"titan", "Name:Test Titan\nManaCost:5\nTypes:Creature Giant\nPT:4/4\n"},
    {"phoenix", "Name:Test Phoenix\nManaCost:1 R\nTypes:Creature Bird\nPT:1/1\nA:AB$ Regenerate | Cost$ R\n"},
    {"wisp", "Name:Test Wisp\nManaCost:2\nTypes:Creature Spirit\nPT:*/*\n"},
    {"walker", "Name:Test Walker\nManaCost:3 U\nTypes:Legendary Planeswalker Tester\nLoyalty:4\n"},
    {"growth", "Name:Test Growth\nManaCost:1 G\nTypes:Instant\n"
               "A:SP$ PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 2\n"},
    {"wither", "Name:Test Wither\nManaCost:1 B\nTypes:Instant\n"
               "A:SP$ RemoveCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 5\n"},
    {"oilrain", "Name:Test Oilrain\nManaCost:2 W\nTypes:Sorcery\n"
                "A:SP$ PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ OIL | CounterNum$ 1\n"},
    {"toxin", "Name:Test Toxin\nManaCost:B\nTypes:Sorcery\n"
              "A:SP$ PutCounter | Defined$ You | CounterType$ POISON | CounterNum$ 1\n"},
    {"siege", "Name:Test Siege\nManaCost:2 R\nTypes:Battle Siege\nDefense:5\n"},
    {"leech",
     "Name:Test Leech\nManaCost:R\nTypes:Instant\nK:Lifelink\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 3\n"},
    {"fang",
     "Name:Test Fang\nManaCost:R\nTypes:Instant\nK:Deathtouch\nA:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 1\n"},
    {"venom", "Name:Test Venom\nManaCost:1 B\nTypes:Enchantment\n"
              "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Deathtouch & Lifelink\n"},
    {"stinger",
     "Name:Test Stinger\nManaCost:1 R\nTypes:Creature Insect\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigSting | "
     "TriggerDescription$ When this enters, it deals 1 damage to target creature.\n"
     "SVar:TrigSting:DB$ DealDamage | ValidTgts$ Creature | NumDmg$ 1\n"},
    {"leechsweep", "Name:Test Leech Sweep\nManaCost:2 B\nTypes:Sorcery\nK:Lifelink\n"
                   "A:SP$ DamageAll | ValidCards$ Creature.OppCtrl | NumDmg$ 2\n"},
    {"lifewatcher", "Name:Test Life Watcher\nManaCost:1 W\nTypes:Enchantment\n"
                    "T:Mode$ LifeGained | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigCounter | "
                    "TriggerDescription$ Whenever you gain life, put a +1/+1 counter on CARDNAME.\n"
                    "SVar:TrigCounter:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1\n"},
    {"sweep", "Name:Test Sweep\nManaCost:2 R\nTypes:Sorcery\nA:SP$ DamageAll | ValidCards$ Creature | ValidPlayers$ "
              "Player | NumDmg$ 2\n"},
    {"scorch",
     "Name:Test Scorch\nManaCost:R\nTypes:Sorcery\nA:SP$ DamageAll | ValidCards$ Creature.OppCtrl | NumDmg$ 1\n"},
    {"pinch", "Name:Test Pinch\nManaCost:R\nTypes:Sorcery\nA:SP$ DealDamage | Defined$ Player.Opponent | NumDmg$ 2\n"},
    {"volley", "Name:Test Volley\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ X\n"
               "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"lash", "Name:Test Lash\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ X\n"
             "SVar:X:Count$Chroma.Red\n"},
    {"siphon", "Name:Test Siphon\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ X\n"
               "SVar:X:PlayerCountOpponents$Amount\n"},
    {"zap", "Name:Test Zap\nManaCost:R\nTypes:Instant\nA:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 1\n"},
    {"muster",
     "Name:Test Muster\nManaCost:2 W\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_1_1_test | TokenAmount$ 3\n"},
    {"pair", "Name:Test Pair\nManaCost:3\nTypes:Sorcery\n"
             "A:SP$ Token | TokenScript$ w_1_1_test, c_a_rock_test | TokenAmount$ 2 | TokenTapped$ True\n"},
    {"study", "Name:Test Study\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1 | SubAbility$ DBMake\n"
              "SVar:DBMake:DB$ Token | TokenScript$ w_1_1_test\n"},
    {"gift", "Name:Test Gift Spirit\nManaCost:1\nTypes:Sorcery\n"
             "A:SP$ Token | ValidTgts$ Opponent | TokenScript$ w_1_1_test | TokenOwner$ Targeted\n"},
    {"giftbare", "Name:Test Gift Bare\nManaCost:1\nTypes:Sorcery\n"
                 "A:SP$ Token | ValidTgts$ Player | TokenScript$ w_1_1_test\n"},
    {"giftopp", "Name:Test Gift Opp\nManaCost:1\nTypes:Sorcery\n"
                "A:SP$ Token | ValidTgts$ Opponent | TokenScript$ w_1_1_test | TokenOwner$ Opponent\n"},
    {"condlow",
     "Name:Test Cond Low\nManaCost:1\nTypes:Sorcery\n"
     "A:SP$ Token | TokenScript$ w_1_1_test | ConditionCheckSVar$ X | ConditionSVarCompare$ LE2\nSVar:X:Number$1\n"},
    {"condhigh",
     "Name:Test Cond High\nManaCost:1\nTypes:Sorcery\n"
     "A:SP$ Token | TokenScript$ w_1_1_test | ConditionCheckSVar$ X | ConditionSVarCompare$ LE2\nSVar:X:Number$5\n"},
    {"ghost", "Name:Test Ghost\nManaCost:1 U\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1 | SubAbility$ DBMake\n"
              "SVar:DBMake:DB$ Token | TokenScript$ no_such_script\n"},
    {"census", "Name:Test Census\nManaCost:2 W\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_1_1_test | TokenAmount$ X\n"
               "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"crescendo", "Name:Test Crescendo\nManaCost:X G W\nTypes:Instant\n"
                  "A:SP$ Token | TokenAmount$ X | TokenScript$ w_1_1_test | SubAbility$ DBPumpAll\n"
                  "SVar:DBPumpAll:DB$ PumpAll | ValidCards$ Creature.YouCtrl | KW$ Indestructible\n"
                  "SVar:X:Count$xPaid\n"},
    {"horde", "Name:Test Horde\nManaCost:9\nTypes:Sorcery\nA:SP$ Token | TokenScript$ w_1_1_test | TokenAmount$ 101\n"},
    {"opt", "Name:Test Opt\nManaCost:U\nTypes:Instant\n"
            "A:SP$ Scry | ScryNum$ X | SubAbility$ DBDraw\n"
            "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"drawscry", "Name:Test Draw Scry\nManaCost:U\nTypes:Sorcery\n"
                 "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBScry\n"
                 "SVar:DBScry:DB$ Scry | ScryNum$ X\n"},
    {"drawscrygain", "Name:Test Draw Scry Gain\nManaCost:1 U\nTypes:Sorcery\n"
                     "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBScry\n"
                     "SVar:DBScry:DB$ Scry | ScryNum$ X | SubAbility$ DBGain\n"
                     "SVar:DBGain:DB$ GainLife | LifeAmount$ 3\n"},
    {"drawtgttail", "Name:Test Draw Target Tail\nManaCost:1 U\nTypes:Sorcery\n"
                    "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBTail\n"
                    "SVar:DBTail:DB$ Frobnicate | ValidTgts$ Creature\n"},
    {"drawscrydesc", "Name:Test Draw Scry Desc\nManaCost:U\nTypes:Sorcery\n"
                     "A:SP$ Draw | NumCards$ 1 | SubAbility$ DBScry\n"
                     "SVar:DBScry:DB$ Scry | ScryNum$ X | SpellDescription$ Scry 2.\n"},
    {"scryoptdraw", "Name:Test Scry Opt Draw\nManaCost:U\nTypes:Sorcery\n"
                    "A:SP$ Scry | ScryNum$ X | SubAbility$ DBDraw\n"
                    "SVar:DBDraw:DB$ Draw | NumCards$ 1 | Optional$ True\n"},
    {"evendo", "Name:Test Evendo\nManaCost:no cost\nTypes:Land Planet\n"
               "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplacementResult$ Updated | "
               "ReplaceWith$ ETBTapped | Description$ This land enters tapped.\n"
               "SVar:ETBTapped:DB$ Tap | Defined$ Self | ETB$ True\n"
               "A:AB$ Mana | Cost$ T | Produced$ G | SpellDescription$ Add {G}.\n"
               "K:Station\n"
               "S:Mode$ Continuous | AffectedDefined$ Self | Station$ 12 | AddAbility$ EvendoMana\n"
               "SVar:EvendoMana:AB$ Mana | Cost$ G T | Produced$ G | Amount$ X\n"
               "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"reanimland",
     "Name:Test Reanimate Land\nManaCost:1 G\nTypes:Sorcery\n"
     "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | ValidTgts$ Land | TgtZone$ Graveyard\n"},
    {"plow", "Name:Test Plow\nManaCost:W\nTypes:Instant\n"
             "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature | SubAbility$ DBGain\n"
             "SVar:DBGain:DB$ GainLife | LifeAmount$ X\n"},
    {"rollick", "Name:Test Rollick\nManaCost:3 B\nTypes:Instant\n"
                "S:Mode$ AlternativeCost | ValidSA$ Spell.Self | Cost$ Discard<2/Random>\n"
                "A:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature\n"},
    {"scryonly", "Name:Test Scry Only\nManaCost:U\nTypes:Sorcery\n"
                 "A:SP$ Scry | ScryNum$ X | SubAbility$ DBCleanup\n"
                 "SVar:DBCleanup:DB$ Cleanup\n"},
    {"zapdraw", "Name:Test Zap Draw\nManaCost:1 R\nTypes:Instant\n"
                "A:SP$ DealDamage | ValidTgts$ Any | NumDmg$ 2 | SubAbility$ DBDraw\n"
                "SVar:DBDraw:DB$ Draw | NumCards$ 1\n"},
    {"plowshares",
     "Name:Test Plowshares\nManaCost:W\nTypes:Instant\n"
     "A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | SubAbility$ DBGain\n"
     "SVar:DBGain:DB$ GainLife | Defined$ TargetedController | LifeAmount$ X\n"
     "SVar:X:Targeted$CardPower\n"},
    {"offer",
     "Name:Test Offer\nManaCost:U\nTypes:Instant\n"
     "A:SP$ Counter | TargetType$ Spell | ValidTgts$ Card.nonCreature | SubAbility$ DBToken\n"
     "SVar:DBToken:DB$ Token | TokenAmount$ 2 | TokenScript$ c_a_rock_test | TokenOwner$ TargetedController\n"},
    {"giftrock", "Name:Test GiftRock\nManaCost:1 W\nTypes:Sorcery\n"
                 "A:SP$ Token | TokenAmount$ 1 | TokenScript$ c_a_rock_test | TokenOwner$ Opponent\n"},
    {"kinbearer",
     "Name:Test Kinbearer\nManaCost:2 G\nTypes:Creature Elf\nPT:2/2\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | Execute$ TrigRock\n"
     "SVar:TrigRock:DB$ Token | TokenAmount$ 1 | TokenScript$ c_a_rock_test | TokenOwner$ TriggeredCardController\n"},
    {"hulk", "Name:Test Hulk\nManaCost:5\nTypes:Creature Human\nPT:6/6\n"},
    {"elfling", "Name:Test Elfling\nManaCost:1 G\nTypes:Creature Elf\nPT:3/3\n"},
    {"brigand",
     "Name:Test Brigand\nManaCost:R\nTypes:Creature Goblin\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigDamage | "
     "TriggerDescription$ When this enters, it deals 1 damage to target opponent.\n"
     "SVar:TrigDamage:DB$ DealDamage | ValidTgts$ Opponent | NumDmg$ 1\n"},
    {"courage",
     "Name:Test Courage\nManaCost:1 R\nTypes:Enchantment\n"
     "T:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Player.Opponent | CombatDamage$ False | "
     "TriggerZones$ Battlefield | Execute$ TrigLife | TriggerDescription$ Whenever a source you control deals "
     "noncombat damage to an opponent, you gain 1 life.\n"
     "SVar:TrigLife:DB$ GainLife | LifeAmount$ 1\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Insight",
                             "Test Bargain",
                             "Test Purge",
                             "Test Bolt",
                             "Test Bear",
                             "Test Bear",
                             "Test Golem",
                             "Test Sword",
                             "Mystery Card",
                             "Test Smite",
                             "Test Banish",
                             "Test Recall",
                             "Test Bury",
                             "Test Tuck",
                             "Test Jab",
                             "Test Ward Bear",
                             "Test Mantle",
                             "Test Maybe",
                             "Test Shroud Bear",
                             "Test Pro Bear",
                             "Test Warded Bear",
                             "Test Cheap Smite",
                             "Test Modal",
                             "Test Twice",
                             "Test Ember // Test Frost",
                             "Test Churn",
                             "Test Half Mill",
                             "Test Grind",
                             "Test Crown",
                             "Test Dare",
                             "Test Rival",
                             "Test Chill",
                             "Test Thaw",
                             "Test Boon",
                             "Test Pick",
                             "Test Twin Mode",
                             "Test Favor",
                             "Test Bad Favor",
                             "Test Hollow",
                             "Test Blast",
                             "Test Titan",
                             "Test Phoenix",
                             "Test Wisp",
                             "Test Walker",
                             "Test Siege",
                             "Test Leech",
                             "Test Fang",
                             "Test Venom",
                             "Test Stinger",
                             "Test Leech Sweep",
                             "Test Life Watcher",
                             "Test Sweep",
                             "Test Scorch",
                             "Test Pinch",
                             "Test Zap",
                             "Test Bolt",
                             "Test Bolt",
                             "Test Bolt",
                             "Test Zap",
                             "Test Siege",
                             "Test Muster",
                             "Test Census",
                             "Test Crescendo",
                             "Test Pair",
                             "Test Study",
                             "Test Gift Spirit",
                             "Test Gift Bare",
                             "Test Gift Opp",
                             "Test Cond Low",
                             "Test Cond High",
                             "Test Ghost",
                             "Test Horde",
                             "Test Opt",
                             "Test Draw Scry",
                             "Test Draw Scry Gain",
                             "Test Draw Target Tail",
                             "Test Draw Scry Desc",
                             "Test Scry Opt Draw",
                             "Test Evendo",
                             "Test Reanimate Land",
                             "Test Plow",
                             "Test Rollick",
                             "Test Scry Only",
                             "Test Zap Draw",
                             "Test Chime",
                             "Test Chime",
                             "Test Twin",
                             "Test Reaper",
                             "Test Cobbler",
                             "Test Shrouded",
                             "Test Flame // Test Gale",
                             "Test Banner",
                             "Test Wake",
                             "Test Captain",
                             "Test Captain",
                             "Test Blight",
                             "Test Mask",
                             "Test Rally",
                             "Test Shifter",
                             "Test Blade",
                             "Test Elf Lord",
                             "Test Warden",
                             "Test Mood",
                             "Test Uncounted",
                             "Test Swarm",
                             "Test Grower",
                             "Test Scholar",
                             "Test Tyrant",
                             "Test Drain",
                             "Test Oddity",
                             "Test Sprawl",
                             "Test Mire",
                             "Test Morpher",
                             "Test Reshaper",
                             "Test Growth",
                             "Test Wither",
                             "Test Oilrain",
                             "Test Toxin",
                             "Test Pumper",
                             "Test Ashen",
                             "Test Voidstone",
                             "Test Oppvoid",
                             "Test Anchor",
                             "Test Limbo",
                             "Test Hush",
                             "Test Shade",
                             "Test Tide",
                             "Test Dryad Land",
                             "Test Tapland",
                             "Test Spellside",
                             "Test Tapchime",
                             "Test Checkland",
                             "Test Sloth",
                             "Test Islandcheck",
                             "Test Fastland",
                             "Test Crowdland",
                             "Test Lifeland",
                             "Test Shockland",
                             "Test Revealland",
                             "Island",
                             "Island",
                             "Island",
                             "Test Mind Rot",
                             "Test Rummage",
                             "Test Loot",
                             "Test Sneer",
                             "Test Cull",
                             "Test Churner",
                             "Test Edict",
                             "Test Mandate",
                             "Test Counterspell",
                             "Test Negate",
                             "Test Denial",
                             "Test Lapse",
                             "Test Decay",
                             "Test Sequester",
                             "Test Spelljack",
                             "Test Spellmine",
                             "Test Shellk",
                             "Test Volley",
                             "Test Lash",
                             "Test Siphon",
                             "Test Plowshares",
                             "Test Offer",
                             "Test GiftRock",
                             "Test Kinbearer",
                             "Test Hulk",
                             "Test Elfling",
                             "Test Brigand",
                             "Test Courage",
                             "Test Inspiration",
                             "Test Maybe Two",
                             "Test Counter Mode",
                             "Test Bad Filter",
                             "Test Bad Trigger"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

int arrowsDeleted(const GameEventStorage &ges)
{
    int n = 0;
    for (const auto *item : ges.getGameEventList()) {
        n += item->getGameEvent().HasExtension(Event_DeleteArrow::ext) ? 1 : 0;
    }
    return n;
}

QList<Event_GameLogNotice> noticesOf(const GameEventStorage &ges, Event_GameLogNotice::NoticeType type)
{
    QList<Event_GameLogNotice> result;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext) &&
            event.GetExtension(Event_GameLogNotice::ext).notice_type() == type) {
            result.append(event.GetExtension(Event_GameLogNotice::ext));
        }
    }
    return result;
}

QString refusalOf(const GameEventStorage &ges)
{
    const QList<Event_GameLogNotice> refused = noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED);
    return refused.isEmpty() ? QString() : QString::fromStdString(refused.first().reason());
}

Event_PromptRequest requestOf(const GameEventStorage &ges, bool toOthers = false)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToOthers) == toOthers) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

int closedCount(const GameEventStorage &ges, Event_PromptClosed::Reason reason)
{
    int n = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        n += event.HasExtension(Event_PromptClosed::ext) &&
                     event.GetExtension(Event_PromptClosed::ext).reason() == reason
                 ? 1
                 : 0;
    }
    return n;
}

class CardEffectsTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[3];
    QuietUserInterface *uis[3] = {};
    Server_Game *game = nullptr;
    Server_Player *players[3] = {};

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

    void startGame(bool automate = true, bool commander = false)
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
                          .commanderRules = commander,
                          .automateCardEffects = automate};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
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
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name, nullptr);
    }

    static int count(Server_Player *player, const char *zoneName, const QString &cardName = {})
    {
        int n = 0;
        for (const Server_Card *card : zone(player, zoneName)->getCards()) {
            n += cardName.isEmpty() || card->getName() == cardName ? 1 : 0;
        }
        return n;
    }

    /// Moves @p n cards from every library to its hand (hands start empty).
    void dealForests(int n)
    {
        for (Server_Player *player : players) {
            for (int i = 0; i < n; ++i) {
                CardToMove move;
                move.set_card_id(0); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(
                    player->moveCard(ges, zone(player, ZoneNames::DECK), {&move}, zone(player, ZoneNames::HAND), 0, 0),
                    Response::RespOk);
            }
        }
    }

    /// Moves the first card called @p name from wherever it is in hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        for (const char *from : {ZoneNames::HAND, ZoneNames::DECK}) {
            const QList<Server_Card *> cards = zone(player, from)->getCards();
            for (int i = 0; i < cards.size(); ++i) {
                Server_Card *card = cards[i];
                if (card->getName() == name) {
                    // Leaving a hidden zone gives the card a new id, so find it by what's new.
                    const QList<Server_Card *> before = zone(player, to)->getCards();
                    CardToMove move;
                    // A hidden zone (the library) addresses cards by position.
                    move.set_card_id(qstrcmp(from, ZoneNames::DECK) == 0 ? i : card->getId());
                    GameEventStorage ges;
                    EXPECT_EQ(player->moveCard(ges, zone(player, from), {&move}, zone(player, to), 0, 0),
                              Response::RespOk);
                    for (Server_Card *moved : zone(player, to)->getCards()) {
                        if (!before.contains(moved)) {
                            return moved;
                        }
                    }
                    ADD_FAILURE() << name.toStdString() << " did not arrive";
                    return nullptr;
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static int life(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    /// @p player draws an arrow from @p spell on a stack to @p target, a card or a player.
    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *spell, Server_ArrowTarget *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(spell->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(spell->getId());
        if (const auto *card = dynamic_cast<Server_Card *>(target)) {
            cmd.set_target_player_id(card->getZone()->getPlayer()->getPlayerId());
            cmd.set_target_zone(card->getZone()->getName().toStdString());
            cmd.set_target_card_id(card->getId());
        } else {
            cmd.set_target_player_id(dynamic_cast<Server_Player *>(target)->getPlayerId());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static void clearArrows(Server_Player *player)
    {
        const auto arrows = player->getArrows();
        for (Server_Arrow *a : arrows) {
            Command_DeleteArrow del;
            del.set_arrow_id(a->getId());
            ResponseContainer rc(0);
            GameEventStorage g;
            player->cmdDeleteArrow(del, rc, g);
        }
    }

    /// Moves @p card from @p from's battlefield to @p to's, which leaves "Owner: <from>" in its annotation.
    static void steal(Server_Player *from, Server_Card *card, Server_Player *to)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(from->moveCard(ges, zone(from, ZoneNames::TABLE), {&move}, zone(to, ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        resolveFromUnder(player, cmd.card_id(), ges);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    /// Asks for @p card's valid targets as @p player. @p out is filled when the command succeeds.
    static Response::ResponseCode
    query(Server_Player *player, const Server_Card *card, Response_ValidTargets &out, const char *zoneName = nullptr)
    {
        Command_QueryValidTargets cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        if (zoneName) {
            cmd.set_zone(zoneName);
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        const auto code = player->cmdQueryValidTargets(cmd, rc, ges);
        if (code == Response::RespOk) {
            const auto *re = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension());
            EXPECT_NE(re, nullptr);
            if (re) {
                out = *re;
            }
        }
        EXPECT_TRUE(ges.getGameEventList().isEmpty()) << "a query must not queue game events";
        return code;
    }

    static bool hasCard(const google::protobuf::RepeatedPtrField<Response_ValidTargets::CardRef> &refs,
                        const Server_Player *owner,
                        const Server_Card *card)
    {
        for (const auto &ref : refs) {
            if (ref.player_id() == owner->getPlayerId() && ref.card_id() == card->getId()) {
                return true;
            }
        }
        return false;
    }

    static bool hasPlayer(const Response_ValidTargets &r, const Server_Player *player)
    {
        for (int id : r.legal_player_ids()) {
            if (id == player->getPlayerId()) {
                return true;
            }
        }
        return false;
    }

    static Response::ResponseCode answer(Server_Player *player,
                                         unsigned promptId,
                                         std::initializer_list<unsigned> options,
                                         GameEventStorage &ges,
                                         bool cancel = false)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        cmd.set_cancel(cancel);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    /// Resolves @p spell and returns the id of the prompt it opened (0 if none opened).
    unsigned resolveToPrompt(Server_Player *player, Server_Card *spell)
    {
        GameEventStorage ges;
        EXPECT_EQ(resolve(player, spell, ges), Response::RespOk);
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
    }
};

TEST_F(CardEffectsTest, RefusedWhenTheGameDoesNotAutomate)
{
    startGame(false);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], put(players[0], "Test Insight", ZoneNames::STACK), ges),
              Response::RespFunctionNotAllowed);
}

TEST_F(CardEffectsTest, RefusedWithoutACardsfolder)
{
    server.hasLibrary = false;
    startGame();
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], put(players[0], "Test Insight", ZoneNames::STACK), ges),
              Response::RespFunctionNotAllowed);
}

TEST_F(CardEffectsTest, OnlyCardsOnYourOwnStackResolve)
{
    startGame();
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], put(players[0], "Test Insight", ZoneNames::HAND), ges), Response::RespNameNotFound);
    EXPECT_EQ(resolve(players[0], put(players[1], "Test Insight", ZoneNames::STACK), ges), Response::RespNameNotFound);
}

TEST_F(CardEffectsTest, DrawSpellDrawsAndGoesToTheGraveyard)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Insight", ZoneNames::STACK);
    const int hand = count(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand + 2);
    EXPECT_EQ(count(players[0], ZoneNames::STACK), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Insight"), 1);
    const auto resolved = noticesOf(ges, Event_GameLogNotice::CARD_RESOLVED);
    ASSERT_EQ(resolved.size(), 1);
    EXPECT_EQ(resolved.first().card_name(), "Test Insight");
}

TEST_F(CardEffectsTest, SubAbilityChainReachesEveryOpponent)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Bargain", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 43);
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_EQ(life(players[2]), 38);
}

TEST_F(CardEffectsTest, DestroyAllSparesIndestructibleAndNonCreatures)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Golem", ZoneNames::TABLE);
    put(players[2], "Forest", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 2);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Forest"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Purge"), 1);
}

TEST_F(CardEffectsTest, DestroyedStolenCreatureGoesToItsOwnersGraveyard)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    // B's bear moves onto A's battlefield, which leaves "Owner: B" in its annotation.
    CardToMove steal;
    steal.set_card_id(bear->getId());
    GameEventStorage stealGes;
    ASSERT_EQ(players[1]->moveCard(stealGes, zone(players[1], ZoneNames::TABLE), {&steal},
                                   zone(players[0], ZoneNames::TABLE), 0, 0),
              Response::RespOk);
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    ASSERT_TRUE(bear->getAnnotation().startsWith("Owner: B"));

    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_TRUE(bear->getAnnotation().isEmpty()); // back with its owner, so the owner line is gone
}

TEST_F(CardEffectsTest, UnknownOwnerRefusesAndChangesNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    bear->setAnnotation("Owner: Nobody Here");
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Purge"), 1);
}

TEST_F(CardEffectsTest, CardOfAPlayerWhoLeftRefusesAndChangesNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    bear->setAnnotation("Owner: B");
    players[1]->setConceded(true);
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Purge"), 1);
}

TEST_F(CardEffectsTest, StolenCreatureWithAnAttachmentRefusesAndChangesNothing)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[0], "Test Golem", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(golem, nullptr);
    bear->setAnnotation("Owner: B");
    golem->setParentCard(bear);
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Purge"), 1);
    golem->setParentCard(nullptr);
}

TEST_F(CardEffectsTest, UnknownCardOnTheBattlefieldRefusesAndChangesNothing)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Mystery Card", ZoneNames::TABLE); // no script, no P/T: can't tell if it's a creature
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Purge"), 1);
    const auto refused = noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED);
    ASSERT_EQ(refused.size(), 1);
    EXPECT_NE(QString::fromStdString(refused.first().reason()).indexOf("Mystery Card"), -1);
}

TEST_F(CardEffectsTest, TargetedSpellWithoutAnArrowIsRefused)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Bolt", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Bolt"), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).size(), 1);
    EXPECT_TRUE(refusalOf(ges).contains("draw an arrow")) << refusalOf(ges).toStdString();
    EXPECT_FALSE(refusalOf(ges).contains("no target")) << "only TargetMin$ 0 spells mention having no target";
}

TEST_F(CardEffectsTest, DestroyTargetFromArrow)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Smite"), 1);
    EXPECT_EQ(arrowsDeleted(ges), 1);
    EXPECT_TRUE(players[0]->getArrows().isEmpty());
}

TEST_F(CardEffectsTest, TwoArrowsAreRefused)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, other), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("one target")) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Smite"), 1);
}

TEST_F(CardEffectsTest, AnotherPlayersArrowIsNotATarget)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[1], spell, bear), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("draw an arrow")) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(CardEffectsTest, TargetThatDoesNotMatchIsRefused)
{
    startGame();
    Server_Card *forest = put(players[1], "Forest", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, forest), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("not a legal target")) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Forest"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Smite"), 1);
}

TEST_F(CardEffectsTest, TargetOfUnknownTypeIsRefused)
{
    startGame();
    Server_Card *mystery = put(players[1], "Mystery Card", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, mystery), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("can't tell")) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Mystery Card"), 1);
}

TEST_F(CardEffectsTest, OpponentsCreatureSpellAtYourOwnIsRefused)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Banish", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(CardEffectsTest, IndestructibleTargetSurvivesAndTheSpellResolves)
{
    startGame();
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Smite"), 1);
    EXPECT_EQ(arrowsDeleted(ges), 1);
}

TEST_F(CardEffectsTest, DestroyedStolenTargetGoesToItsOwnersGraveyard)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    steal(players[1], bear, players[0]);
    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(CardEffectsTest, StolenTargetReturnsToItsOwnersHand)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    steal(players[1], bear, players[0]);
    const int hand = count(players[1], ZoneNames::HAND, "Test Bear");
    Server_Card *spell = put(players[0], "Test Recall", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::HAND, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Bear"), hand + 1);
    EXPECT_TRUE(bear->getAnnotation().isEmpty()); // back with its owner, so the owner line is gone
}

TEST_F(CardEffectsTest, StolenTargetIsExiledToItsOwnersExile)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    steal(players[1], bear, players[2]);
    Server_Card *spell = put(players[0], "Test Banish", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[2], ZoneNames::EXILE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_TRUE(bear->getAnnotation().isEmpty());
}

TEST_F(CardEffectsTest, TargetGoesToTheBottomOrTopOfTheLibrary)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *bury = put(players[0], "Test Bury", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bury, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bury, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().last()->getName(), "Test Bear");

    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *tuck = put(players[0], "Test Tuck", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], tuck, golem), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], tuck, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().first()->getName(), "Test Golem");
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
}

TEST_F(CardEffectsTest, StolenAttachedTargetOrUnknownOwnerIsRefused)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[0], "Test Golem", ZoneNames::TABLE);
    bear->setAnnotation("Owner: B");
    golem->setParentCard(bear);
    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("attached")) << refusalOf(ges).toStdString();
    golem->setParentCard(nullptr);

    bear->setAnnotation("Owner: Nobody Here");
    GameEventStorage ges2;
    EXPECT_EQ(resolve(players[0], spell, ges2), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges2).contains("owner")) << refusalOf(ges2).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Smite"), 1);
}

TEST_F(CardEffectsTest, DamageToAPlayerLowersTheirLife)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 37);
    EXPECT_EQ(life(players[2]), 40);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bolt"), 1);
}

TEST_F(CardEffectsTest, DamageAmountCountsYourCreaturesWhenItResolves)
{
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Volley", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_EQ(life(players[0]), 40);
}

TEST_F(CardEffectsTest, DamageAmountCountsOpponentsWhenItResolves)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Siphon", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 38); // two opponents
}

TEST_F(CardEffectsTest, DamageAmountFromACostXStaysManual)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Lash", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(life(players[1]), 40); // X from a cost is not worked out
}

TEST_F(CardEffectsTest, LethalDamageToACreatureDestroysIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    // The damage event comes before the move, so the log reads in order.
    int damageAt = -1;
    int moveAt = -1;
    int i = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_SetCardAttr::ext) &&
            event.GetExtension(Event_SetCardAttr::ext).attribute() == AttrDamage) {
            damageAt = i;
        }
        if (event.HasExtension(Event_MoveCard::ext)) {
            moveAt = moveAt < 0 ? i : moveAt;
        }
        ++i;
    }
    EXPECT_GE(damageAt, 0);
    EXPECT_LT(damageAt, moveAt);
}

TEST_F(CardEffectsTest, NonLethalDamageIsMarkedAndAddsUp)
{
    startGame();
    Server_Card *titan = put(players[1], "Test Titan", ZoneNames::TABLE);
    Server_Card *first = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], first, titan), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], first, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(titan->getDamage(), 3);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Titan"), 1);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::LETHAL_DAMAGE).isEmpty());

    Server_Card *second = put(players[0], "Test Blast", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], second, titan), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], second, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Titan"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Titan"), 1);
}

TEST_F(CardEffectsTest, ToughnessComesFromTheDisplayedPT)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    bear->setPT("5/5");
    Server_Card *spell = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getDamage(), 3);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(CardEffectsTest, UnknownToughnessIsFlaggedNotDestroyed)
{
    startGame();
    Server_Card *wisp = put(players[1], "Test Wisp", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, wisp), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(wisp->getDamage(), 3);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Wisp"), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::LETHAL_DAMAGE).size(), 1);
}

TEST_F(CardEffectsTest, IndestructibleAndRegeneratingCreaturesKeepTheirDamageAndStay)
{
    startGame();
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *phoenix = put(players[1], "Test Phoenix", ZoneNames::TABLE);
    for (Server_Card *target : {golem, phoenix}) {
        Server_Card *spell = put(players[0], "Test Bolt", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], spell, target), Response::RespOk);
        GameEventStorage ges;
        ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
        EXPECT_EQ(target->getDamage(), 3);
        EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::LETHAL_DAMAGE).size(), 1);
    }
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Phoenix"), 1);
}

TEST_F(CardEffectsTest, FaceDownTargetIsATwoByTwo)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Titan", ZoneNames::TABLE);
    bear->setFaceDown(true);
    Server_Card *spell = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getDamage(), 1);
    Server_Card *second = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], second, bear), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], second, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Titan"), 1);
}

TEST_F(CardEffectsTest, TokenWithPTTakesDamageAndTokenWithoutRefuses)
{
    startGame();
    ResponseContainer rc(0);
    GameEventStorage setup;
    Command_CreateToken withPT;
    withPT.set_zone(ZoneNames::TABLE);
    withPT.set_card_name("Pebble");
    withPT.set_pt("1/1");
    withPT.set_destroy_on_zone_change(true);
    ASSERT_EQ(players[1]->cmdCreateToken(withPT, rc, setup), Response::RespOk);
    Command_CreateToken plain;
    plain.set_zone(ZoneNames::TABLE);
    plain.set_card_name("Trinket");
    plain.set_destroy_on_zone_change(true);
    ASSERT_EQ(players[1]->cmdCreateToken(plain, rc, setup), Response::RespOk);
    Server_Card *trinket = nullptr;
    for (Server_Card *c : zone(players[1], ZoneNames::TABLE)->getCards()) {
        trinket = c->getName() == "Trinket" ? c : trinket;
    }
    Server_Card *any = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], any, trinket), Response::RespOk);
    GameEventStorage refused;
    EXPECT_EQ(resolve(players[0], any, refused), Response::RespContextError);
    EXPECT_FALSE(refusalOf(refused).isEmpty());
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Trinket"), 1);
    ASSERT_TRUE(players[0]->deleteArrow(players[0]->getArrows().firstKey()));

    Server_Card *pebble = nullptr;
    for (Server_Card *c : zone(players[1], ZoneNames::TABLE)->getCards()) {
        pebble = c->getName() == "Pebble" ? c : pebble;
    }
    ASSERT_EQ(arrow(players[0], any, pebble), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], any, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Pebble"), 0);
}

TEST_F(CardEffectsTest, NonCreatureTargetOfDamageRefuses)
{
    startGame();
    Server_Card *sword = put(players[1], "Test Sword", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, sword), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(sword->getDamage(), 0);
}

TEST_F(CardEffectsTest, DamageToAStolenCreatureKillsItInTheOwnersGraveyard)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    steal(players[1], bear, players[2]);
    Server_Card *stolen = zone(players[2], ZoneNames::TABLE)->getCards().first();
    Server_Card *spell = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, stolen), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Bear"), 0);
}

TEST_F(CardEffectsTest, DamageToAStolenCreatureWithAttachmentsIsFlaggedAndResolves)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *sword = put(players[0], "Test Sword", ZoneNames::TABLE);
    bear->setAnnotation("Owner: B");
    sword->setParentCard(bear);
    Server_Card *spell = put(players[1], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[1], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getDamage(), 3);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::LETHAL_DAMAGE).size(), 1);
    sword->setParentCard(nullptr);
}

TEST_F(CardEffectsTest, DamageToAPlaneswalkerRemovesItsOneKindOfCounter)
{
    startGame();
    Server_Card *walker = put(players[1], "Test Walker", ZoneNames::TABLE);
    ASSERT_TRUE(walker->setCounter(5, 4));
    Server_Card *spell = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, walker), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(walker->getCounter(5), 1);
    EXPECT_EQ(walker->getDamage(), 0);
    // A second bolt takes the last loyalty; only a notice follows, the walker stays.
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, walker), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], bolt, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(walker->getCounter(5), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Walker"), 1);
    EXPECT_EQ(noticesOf(ges2, Event_GameLogNotice::LOYALTY_ZERO).size(), 1);
}

TEST_F(CardEffectsTest, PlaneswalkerAndBattleWithoutExactlyOneCounterKindRefuse)
{
    startGame();
    Server_Card *walker = put(players[1], "Test Walker", ZoneNames::TABLE);
    Server_Card *siege = put(players[1], "Test Siege", ZoneNames::TABLE);
    ASSERT_TRUE(siege->setCounter(1, 2));
    ASSERT_TRUE(siege->setCounter(2, 2));
    for (Server_Card *target : {walker, siege}) {
        Server_Card *spell = put(players[0], "Test Bolt", ZoneNames::STACK);
        ASSERT_EQ(arrow(players[0], spell, target), Response::RespOk);
        GameEventStorage ges;
        EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
        EXPECT_TRUE(refusalOf(ges).contains("counter")) << refusalOf(ges).toStdString();
        ASSERT_TRUE(players[0]->deleteArrow(players[0]->getArrows().firstKey()));
    }
    Server_Card *battle = put(players[1], "Test Siege", ZoneNames::TABLE);
    ASSERT_TRUE(battle->setCounter(3, 5));
    Server_Card *spell = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, battle), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(battle->getCounter(3), 2);
}

TEST_F(CardEffectsTest, DamageAllHitsEveryCreatureAndPlayer)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *titan = put(players[2], "Test Titan", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Sweep", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(titan->getDamage(), 2);
    for (Server_Player *p : players) {
        EXPECT_EQ(life(p), 38);
    }
    (void)bear;
}

TEST_F(CardEffectsTest, DamageAllWithOpponentsFilterSparesYourCreatures)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Titan", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Titan", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Scorch", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(mine->getDamage(), 0);
    EXPECT_EQ(theirs->getDamage(), 1);
}

TEST_F(CardEffectsTest, DamageAllRefusesAnUnknownPermanentAndChangesNothing)
{
    startGame();
    Server_Card *titan = put(players[1], "Test Titan", ZoneNames::TABLE);
    put(players[2], "Mystery Card", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Sweep", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("Mystery Card")) << refusalOf(ges).toStdString();
    EXPECT_EQ(titan->getDamage(), 0);
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(CardEffectsTest, UntargetedDamageHitsTheDefinedPlayers)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Pinch", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_EQ(life(players[2]), 38);
}

TEST_F(CardEffectsTest, LifelinkSpellGainsTheDamageItDealsAndUndoTakesItBack)
{
    startGame();
    Server_Card *titan = put(players[1], "Test Titan", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Leech", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, titan), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(titan->getDamage(), 3);
    EXPECT_EQ(life(players[0]), 43);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(titan->getDamage(), 0);
    EXPECT_EQ(life(players[0]), 40);
}

TEST_F(CardEffectsTest, DeathtouchSpellKillsACreatureAndUndoBringsItBack)
{
    startGame();
    Server_Card *titan = put(players[1], "Test Titan", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Fang", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, titan), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Titan"), 1);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Titan"), 1);
}

TEST_F(CardEffectsTest, DeathtouchSourceDealsLethalDamage)
{
    startGame();
    Server_Card *titan = put(players[1], "Test Titan", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Fang", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, titan), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Titan"), 0); // 1 deathtouch damage on a 4/4 (CR 702.2b)
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Titan"), 1);
}

// Test Mantle prevents damage to players only (CR 615.1), so a hit on a creature is none of its business.
TEST_F(CardEffectsTest, DamageReplacementRefusesOnlyTheDamageItIsAbout)
{
    startGame();
    put(players[2], "Test Mantle", ZoneNames::TABLE);
    Server_Card *titan = put(players[1], "Test Titan", ZoneNames::TABLE);
    Server_Card *atTitan = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], atTitan, titan), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], atTitan, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(titan->getDamage(), 3);

    Server_Card *atPlayer = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_NE(atPlayer, nullptr);
    ASSERT_EQ(arrow(players[0], atPlayer, players[1]), Response::RespOk);
    GameEventStorage ges2;
    EXPECT_EQ(resolve(players[0], atPlayer, ges2), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges2).contains("Test Mantle")) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(CardEffectsTest, UndoRemovesMarkedDamage)
{
    startGame();
    Server_Card *titan = put(players[1], "Test Titan", ZoneNames::TABLE);
    titan->setDamage(1);
    Server_Card *spell = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, titan), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(titan->getDamage(), 2);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(titan->getDamage(), 1);
}

TEST_F(CardEffectsTest, UndoBringsBackAKilledCreatureWithCountersAttachmentsAndEarlierDamage)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *sword = put(players[1], "Test Sword", ZoneNames::TABLE);
    ASSERT_TRUE(bear->setCounter(0, 3));
    bear->setDamage(1);
    ResponseContainer rc(0);
    GameEventStorage setup;
    Command_AttachCard attach;
    attach.set_start_zone(ZoneNames::TABLE);
    attach.set_card_id(sword->getId());
    attach.set_target_player_id(players[1]->getPlayerId());
    attach.set_target_zone(ZoneNames::TABLE);
    attach.set_target_card_id(bear->getId());
    ASSERT_EQ(players[1]->cmdAttachCard(attach, rc, setup), Response::RespOk);
    Server_Card *spell = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    ASSERT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    Server_Card *back = nullptr;
    for (Server_Card *c : zone(players[1], ZoneNames::TABLE)->getCards()) {
        back = c->getName() == "Test Bear" ? c : back;
    }
    EXPECT_EQ(back->getCounter(0), 3);
    EXPECT_EQ(back->getDamage(), 1);
    EXPECT_EQ(back->getAttachedCards().size(), 1);
}

TEST_F(CardEffectsTest, UndoRestoresPlaneswalkerLoyaltyAndRecreatesAKilledToken)
{
    startGame();
    Server_Card *walker = put(players[1], "Test Walker", ZoneNames::TABLE);
    ASSERT_TRUE(walker->setCounter(5, 4));
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, walker), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], bolt, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(walker->getCounter(5), 1);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(walker->getCounter(5), 4);

    ResponseContainer rc(0);
    GameEventStorage setup;
    Command_CreateToken token;
    token.set_zone(ZoneNames::TABLE);
    token.set_card_name("Pebble");
    token.set_pt("1/1");
    token.set_destroy_on_zone_change(true);
    ASSERT_EQ(players[1]->cmdCreateToken(token, rc, setup), Response::RespOk);
    Server_Card *pebble = nullptr;
    for (Server_Card *c : zone(players[1], ZoneNames::TABLE)->getCards()) {
        pebble = c->getName() == "Pebble" ? c : pebble;
    }
    Server_Card *zap = put(players[0], "Test Zap", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], zap, pebble), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], zap, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    ASSERT_EQ(count(players[1], ZoneNames::TABLE, "Pebble"), 0);
    GameEventStorage undoGes2;
    ASSERT_EQ(undoResolve(players[0], undoGes2), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Pebble"), 1);
}

TEST_F(CardEffectsTest, UndoAfterATurnChangeOrAManualMoveSucceedsWithoutTouchingTheCard)
{
    startGame();
    Server_Card *titan = put(players[1], "Test Titan", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, titan), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(titan->getDamage(), 3);
    game->setActivePlayer(1);
    ASSERT_EQ(titan->getDamage(), 0);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(titan->getDamage(), 0);

    Server_Card *second = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], second, titan), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], second, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    CardToMove move;
    move.set_card_id(titan->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(players[1]->moveCard(moveGes, zone(players[1], ZoneNames::TABLE), {&move},
                                   zone(players[1], ZoneNames::HAND), 0, 0),
              Response::RespOk);
    GameEventStorage undoGes2;
    EXPECT_EQ(undoResolve(players[0], undoGes2), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::HAND, "Test Titan"), 1);
}

TEST_F(CardEffectsTest, StateDumpCarriesMarkedDamage)
{
    startGame();
    Server_Card *titan = put(players[1], "Test Titan", ZoneNames::TABLE);
    titan->setDamage(2);
    ServerInfo_Player info;
    players[1]->getInfo(&info, players[0], true, false);
    int seen = -1;
    for (const auto &z : info.zone_list()) {
        for (const auto &c : z.card_list()) {
            seen = c.id() == titan->getId() && z.name() == ZoneNames::TABLE ? c.damage() : seen;
        }
    }
    EXPECT_EQ(seen, 2);
}

TEST_F(CardEffectsTest, ActivePlayerChangeClearsDamageOnlyWhenCardEffectsAreAutomated)
{
    startGame();
    Server_Card *titan = put(players[1], "Test Titan", ZoneNames::TABLE);
    titan->setDamage(2);
    game->setActivePlayer(2);
    EXPECT_EQ(titan->getDamage(), 0);
    delete game;
    game = nullptr;
    startGame(false);
    Server_Card *plain = put(players[1], "Test Titan", ZoneNames::TABLE);
    plain->setDamage(2);
    game->setActivePlayer(2);
    EXPECT_EQ(plain->getDamage(), 2);
}

TEST_F(CardEffectsTest, ManualDamageEditsClampAreOwnCardsOnlyAndClearOnZoneChange)
{
    startGame();
    Server_Card *titan = put(players[1], "Test Titan", ZoneNames::TABLE);
    GameEventStorage ges;
    players[1]->setCardAttrHelper(ges, 1, ZoneNames::TABLE, titan->getId(), AttrDamage, QStringLiteral("7"));
    EXPECT_EQ(titan->getDamage(), 7);
    players[1]->setCardAttrHelper(ges, 1, ZoneNames::TABLE, titan->getId(), AttrDamage, QStringLiteral("-4"));
    EXPECT_EQ(titan->getDamage(), 0);
    players[1]->setCardAttrHelper(ges, 1, ZoneNames::TABLE, titan->getId(), AttrDamage, QStringLiteral("junk"));
    EXPECT_EQ(titan->getDamage(), 0);

    Command_SetCardAttr cmd;
    cmd.set_zone(ZoneNames::TABLE);
    cmd.set_card_id(titan->getId());
    cmd.set_attribute(AttrDamage);
    cmd.set_attr_value("3");
    ResponseContainer rc(0);
    GameEventStorage other;
    players[0]->cmdSetCardAttr(cmd, rc, other); // player 0 has no such card on their own battlefield
    EXPECT_EQ(titan->getDamage(), 0);
    GameEventStorage own;
    EXPECT_EQ(players[1]->cmdSetCardAttr(cmd, rc, own), Response::RespOk);
    EXPECT_EQ(titan->getDamage(), 3);

    ServerInfo_Card info;
    titan->getInfo(&info);
    EXPECT_EQ(info.damage(), 3);

    CardToMove move;
    move.set_card_id(titan->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(players[1]->moveCard(moveGes, zone(players[1], ZoneNames::TABLE), {&move},
                                   zone(players[1], ZoneNames::HAND), 0, 0),
              Response::RespOk);
    Server_Card *inHand = zone(players[1], ZoneNames::HAND)->getCards().last();
    EXPECT_EQ(inHand->getDamage(), 0);
}

TEST_F(CardEffectsTest, OpponentOnlyDamageRefusesYouAndHitsOneOpponent)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Jab", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[0]), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("opponent")) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 40);

    ASSERT_TRUE(players[0]->deleteArrow(players[0]->getArrows().firstKey())); // the refused arrow stays
    ASSERT_EQ(arrow(players[0], spell, players[2]), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], spell, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 38);
}

TEST_F(CardEffectsTest, TargetOffTheBattlefieldIsRefused)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::GRAVE);
    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("not on the battlefield")) << refusalOf(ges).toStdString();
}

TEST_F(CardEffectsTest, HexproofStopsOpponentsButNotItsController)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Ward Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("Hexproof")) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Ward Bear"), 1);

    Server_Card *mine = put(players[2], "Test Ward Bear", ZoneNames::TABLE);
    Server_Card *own = put(players[2], "Test Smite", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[2], own, mine), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[2], own, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE, "Test Ward Bear"), 1);
}

TEST_F(CardEffectsTest, DamageReplacementOnTheBattlefieldRefusesDamage)
{
    startGame();
    put(players[2], "Test Mantle", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("Test Mantle")) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 40);
}

TEST_F(CardEffectsTest, UnsupportedMoveReplacementRefusesWipesAndTheSpellsOwnMove)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Limbo", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("Test Limbo")) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Purge"), 1);
}

TEST_F(CardEffectsTest, SelfDiesRedirectSendsTheCardToExileAndUndoBringsItBack)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Ashen", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Ashen"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Ashen"), 1);
    const auto notices = noticesOf(ges, Event_GameLogNotice::GRAVEYARD_REDIRECTED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 1);
    EXPECT_EQ(notices[0].zone_name(), ZoneNames::EXILE);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Ashen"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Ashen"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(CardEffectsTest, GlobalGraveyardRedirectExilesCreaturesAndTheSpell)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Voidstone", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Purge"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::EXILE, "Test Purge"), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::GRAVEYARD_REDIRECTED).size(), 2);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Purge"), 1);
}

TEST_F(CardEffectsTest, OpponentOnlyRedirectLeavesTheReplacersOwnCardsAlone)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Oppvoid", ZoneNames::TABLE);
    put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE, "Test Bear"), 1);
}

TEST_F(CardEffectsTest, TwoEqualRedirectsApplyOnce)
{
    // F2-2: both lines send the card to the same place, so there is nothing for the player to choose.
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Voidstone", ZoneNames::TABLE);
    put(players[2], "Test Voidstone", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
}

TEST_F(CardEffectsTest, OptionalRedirectKeepsTheRefusal)
{
    startGame();
    put(players[1], "Test Anchor", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Anchor"), 1);
}

TEST_F(CardEffectsTest, InertReplacementAndOtherCardsSelfReplacementDoNotBlock)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[2], "Test Hush", ZoneNames::TABLE);
    put(players[2], "Test Shade", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE, "Test Shade"), 1);
}

TEST_F(CardEffectsTest, EntersReplacementsDoNotBlockMovesOutOfPlay)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Dryad Land", ZoneNames::TABLE);
    put(players[2], "Test Tide", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Dryad Land"), 1);
}

TEST_F(CardEffectsTest, OptionalTargetWithoutAnArrowIsRefused)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Maybe", ZoneNames::STACK);
    GameEventStorage ges;
    // #2273: a TargetMin$ 0 link with no arrow is legal and resolves doing nothing (CR 601.2c, 608.2b).
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Maybe"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Maybe"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    // A link that needs its target is still refused without an arrow.
    Server_Card *smite = put(players[0], "Test Smite", ZoneNames::STACK);
    GameEventStorage smiteGes;
    EXPECT_EQ(resolve(players[0], smite, smiteGes), Response::RespContextError);
    EXPECT_TRUE(refusalOf(smiteGes).contains("draw an arrow")) << refusalOf(smiteGes).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Smite"), 1);
}

TEST_F(CardEffectsTest, OnlyRefusalsTheServerCausesAreGaps)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    const int before = game->gapRecorder().total();
    // Resolve pressed before the target is drawn: the player draws it and resolves again, so it is no gap.
    GameEventStorage noArrow;
    EXPECT_EQ(resolve(players[0], spell, noArrow), Response::RespContextError);
    EXPECT_TRUE(refusalOf(noArrow).contains("draw an arrow")) << refusalOf(noArrow).toStdString();
    EXPECT_EQ(game->gapRecorder().total(), before);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->gapRecorder().total(), before);
    // A card the server has no script for is one.
    Server_Card *mystery = put(players[0], "Mystery Card", ZoneNames::STACK);
    GameEventStorage noScript;
    EXPECT_EQ(resolve(players[0], mystery, noScript), Response::RespContextError);
    EXPECT_GT(game->gapRecorder().total(), before);
}

TEST_F(CardEffectsTest, UnknownValidSelectorRecordsCardAndSelectorText)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Bad Filter", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    bool found = false;
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        if (gap.code != QLatin1String("valid:unknown")) {
            continue;
        }
        found = true;
        EXPECT_EQ(gap.card, QStringLiteral("Test Bad Filter"));
        EXPECT_FALSE(gap.ability.isEmpty());
        EXPECT_TRUE(gap.detail.contains(QStringLiteral("Creature.IsRemembered"))) << gap.detail.toStdString();
    }
    EXPECT_TRUE(found) << "an unknown Valid selector should be recorded with its card and selector text";
}

// Every target is optional, so drawing none was legal: the refusal is the server's and stays in the gap log.
TEST_F(CardEffectsTest, RefusingSeveralOptionalTargetsIsAGap)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Maybe Two", ZoneNames::STACK);
    const int before = game->gapRecorder().total();
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("draw an arrow")) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->gapRecorder().total(), before + 1);
}

TEST_F(CardEffectsTest, ArrowDeletedByAPhaseChangeIsNoTarget)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    game->setActivePhase(game->getActivePhase() + 1);
    ASSERT_TRUE(players[0]->getArrows().isEmpty());
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("draw an arrow")) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(CardEffectsTest, UntargetedSpellIgnoresStrayArrows)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Insight", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int hand = count(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand + 2);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(CardEffectsTest, CardsWithoutAScriptAreRefused)
{
    startGame();
    Server_Card *spell = put(players[0], "Mystery Card", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(count(players[0], ZoneNames::STACK), 1);
}

TEST_F(CardEffectsTest, UndoDrawSpellRestoresLibraryOrderAndReturnsSpellToStack)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Insight", ZoneNames::STACK);
    const QList<Server_Card *> deckBefore = zone(players[0], ZoneNames::DECK)->getCards();
    ASSERT_GE(deckBefore.size(), 2);
    const QString top0 = deckBefore[0]->getName();
    const QString top1 = deckBefore[1]->getName();
    const int handBefore = count(players[0], ZoneNames::HAND);

    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], spell, resolveGes), Response::RespOk);
    ASSERT_EQ(count(players[0], ZoneNames::HAND), handBefore + 2);
    ASSERT_EQ(count(players[0], ZoneNames::STACK), 0);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Insight"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Insight"), 0);
    const QList<Server_Card *> deckAfter = zone(players[0], ZoneNames::DECK)->getCards();
    ASSERT_GE(deckAfter.size(), 2);
    EXPECT_EQ(deckAfter[0]->getName(), top0);
    EXPECT_EQ(deckAfter[1]->getName(), top1);
    const auto undone = noticesOf(undoGes, Event_GameLogNotice::RESOLVE_UNDONE);
    ASSERT_EQ(undone.size(), 1);
    EXPECT_EQ(undone.first().card_name(), "Test Insight");
}

TEST_F(CardEffectsTest, UndoSubAbilityLifeDrainRestoresAllPlayersLife)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Bargain", ZoneNames::STACK);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], spell, resolveGes), Response::RespOk);
    ASSERT_EQ(life(players[0]), 43);
    ASSERT_EQ(life(players[1]), 38);
    ASSERT_EQ(life(players[2]), 38);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(life(players[0]), 40);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(life(players[2]), 40);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Bargain"), 1);
}

TEST_F(CardEffectsTest, UndoDestroyAllRestoresPermanentsCoordsCountersTokensAndAttachments)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *sword = put(players[1], "Test Sword", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(sword, nullptr);

    ResponseContainer rc(0);
    GameEventStorage setupGes;
    // Tap the bear, give it +1/+1 counters, and attach the equipment to it.
    players[1]->setCardAttrHelper(setupGes, players[1]->getPlayerId(), ZoneNames::TABLE, bear->getId(), AttrTapped,
                                  QStringLiteral("1"));
    Command_SetCardCounter counterCmd;
    counterCmd.set_zone(ZoneNames::TABLE);
    counterCmd.set_card_id(bear->getId());
    counterCmd.set_counter_id(0);
    counterCmd.set_counter_value(3);
    ASSERT_EQ(players[1]->cmdSetCardCounter(counterCmd, rc, setupGes), Response::RespOk);

    Command_AttachCard attachCmd;
    attachCmd.set_start_zone(ZoneNames::TABLE);
    attachCmd.set_card_id(sword->getId());
    attachCmd.set_target_player_id(players[1]->getPlayerId());
    attachCmd.set_target_zone(ZoneNames::TABLE);
    attachCmd.set_target_card_id(bear->getId());
    ASSERT_EQ(players[1]->cmdAttachCard(attachCmd, rc, setupGes), Response::RespOk);

    // Also create a creature token that disappears on zone change.
    Command_CreateToken tokenCmd;
    tokenCmd.set_zone(ZoneNames::TABLE);
    tokenCmd.set_card_name("Soldier");
    tokenCmd.set_pt("1/1");
    tokenCmd.set_destroy_on_zone_change(true);
    tokenCmd.set_x(2);
    tokenCmd.set_y(1);
    ASSERT_EQ(players[1]->cmdCreateToken(tokenCmd, rc, setupGes), Response::RespOk);
    ASSERT_EQ(count(players[1], ZoneNames::TABLE, "Soldier"), 1);

    const int bearY = bear->getY();

    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], spell, resolveGes), Response::RespOk);
    ASSERT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    ASSERT_EQ(count(players[1], ZoneNames::TABLE, "Soldier"), 0);
    ASSERT_EQ(sword->getParentCard(), nullptr);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Purge"), 1);
    Server_Card *restoredBear = zone(players[1], ZoneNames::TABLE)->getCard(bear->getId());
    ASSERT_NE(restoredBear, nullptr);
    EXPECT_EQ(restoredBear->getY(), bearY);
    EXPECT_TRUE(restoredBear->getTapped());
    EXPECT_EQ(restoredBear->getCounter(0), 3);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Soldier"), 1);
    EXPECT_EQ(sword->getParentCard(), restoredBear);
}

TEST_F(CardEffectsTest, UndoRefusesAtomicallyWhenAffectedCardMoved)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Bargain", ZoneNames::STACK);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], spell, resolveGes), Response::RespOk);
    ASSERT_EQ(life(players[0]), 43);

    // Move the resolved spell from graveyard to exile before trying to undo.
    CardToMove exileMove;
    exileMove.set_card_id(spell->getId());
    GameEventStorage exileGes;
    ASSERT_EQ(players[0]->moveCard(exileGes, zone(players[0], ZoneNames::GRAVE), {&exileMove},
                                   zone(players[0], ZoneNames::EXILE), 0, 0),
              Response::RespOk);

    GameEventStorage undoGes;
    EXPECT_EQ(undoResolve(players[0], undoGes), Response::RespContextError);
    // Nothing changed: life totals stay at their post-resolve values.
    EXPECT_EQ(life(players[0]), 43);
    EXPECT_EQ(life(players[1]), 38);
    EXPECT_EQ(noticesOf(undoGes, Event_GameLogNotice::UNDO_RESOLVE_FAILED).size(), 1);
}

TEST_F(CardEffectsTest, OtherPlayersUndoOpensARewindVoteInsteadOfUndoing)
{
    startGame();
    GameEventStorage emptyGes;
    EXPECT_EQ(undoResolve(players[0], emptyGes), Response::RespContextError);
    EXPECT_EQ(noticesOf(emptyGes, Event_GameLogNotice::UNDO_RESOLVE_FAILED).size(), 1);

    Server_Card *spell = put(players[0], "Test Bargain", ZoneNames::STACK);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], spell, resolveGes), Response::RespOk);

    // #2131 (UNDO-S4): another player's undo of the caster's resolve asks the caster instead of being refused; it
    // opens a rewind request and changes nothing until the caster approves.
    GameEventStorage oppGes;
    EXPECT_EQ(undoResolve(players[1], oppGes), Response::RespOk);
    EXPECT_TRUE(rewindvote::isPending(game));
    EXPECT_EQ(noticesOf(oppGes, Event_GameLogNotice::RESOLVE_UNDONE).size(), 0);
    EXPECT_EQ(life(players[0]), 43);
}

TEST_F(CardEffectsTest, UndoDestroyedStolenTargetReturnsToControllersBattlefield)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    steal(players[1], bear, players[0]);
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);

    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], spell, resolveGes), Response::RespOk) << refusalOf(resolveGes).toStdString();
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    ASSERT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Smite"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    Server_Card *restoredBear = zone(players[0], ZoneNames::TABLE)->getCards().first();
    EXPECT_TRUE(restoredBear->getAnnotation().startsWith("Owner: B")) << restoredBear->getAnnotation().toStdString();
}

TEST_F(CardEffectsTest, UndoChangeZoneExileHandAndLibraryRestoresPermanents)
{
    startGame();
    // 1. Exile -> undo
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *banish = put(players[0], "Test Banish", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], banish, bear), Response::RespOk);
    GameEventStorage ges1;
    ASSERT_EQ(resolve(players[0], banish, ges1), Response::RespOk);
    ASSERT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    GameEventStorage undo1;
    ASSERT_EQ(undoResolve(players[0], undo1), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Banish"), 1);

    // 2. Bottom of library -> undo
    Server_Card *restoredBear = zone(players[1], ZoneNames::TABLE)->getCards().first();
    Server_Card *bury = put(players[0], "Test Bury", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bury, restoredBear), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], bury, ges2), Response::RespOk);
    ASSERT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    ASSERT_EQ(zone(players[1], ZoneNames::DECK)->getCards().last()->getName(), "Test Bear");
    GameEventStorage undo2;
    ASSERT_EQ(undoResolve(players[0], undo2), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Bury"), 1);

    // 3. Top of library -> undo
    Server_Card *restoredBear2 = zone(players[1], ZoneNames::TABLE)->getCards().first();
    Server_Card *tuck = put(players[0], "Test Tuck", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], tuck, restoredBear2), Response::RespOk);
    GameEventStorage ges3;
    ASSERT_EQ(resolve(players[0], tuck, ges3), Response::RespOk);
    ASSERT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    ASSERT_EQ(zone(players[1], ZoneNames::DECK)->getCards().first()->getName(), "Test Bear");
    GameEventStorage undo3;
    ASSERT_EQ(undoResolve(players[0], undo3), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Tuck"), 1);
}

TEST_F(CardEffectsTest, CounterspellCountersAnOpponentsSpellOnTheStack)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *counter = put(players[0], "Test Counterspell", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], counter, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], counter, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::STACK), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Insight"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Counterspell"), 1);
    const auto notices = noticesOf(ges, Event_GameLogNotice::SPELL_COUNTERED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices.first().card_name(), "Test Insight");
    EXPECT_EQ(notices.first().zone_name(), ZoneNames::GRAVE);
    EXPECT_EQ(arrowsDeleted(ges), 1);
}

TEST_F(CardEffectsTest, CounterspellRefusesItselfBattlefieldCardsAndMissingArrows)
{
    startGame();
    Server_Card *counter = put(players[0], "Test Counterspell", ZoneNames::STACK);
    GameEventStorage noArrow;
    ASSERT_EQ(resolve(players[0], counter, noArrow), Response::RespContextError);
    EXPECT_TRUE(refusalOf(noArrow).contains("draw an arrow")) << refusalOf(noArrow).toStdString();

    ASSERT_EQ(arrow(players[0], counter, counter), Response::RespOk);
    GameEventStorage self;
    ASSERT_EQ(resolve(players[0], counter, self), Response::RespContextError);
    EXPECT_TRUE(refusalOf(self).contains("can't counter itself")) << refusalOf(self).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Counterspell"), 1);

    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    clearArrows(players[0]);
    ASSERT_EQ(arrow(players[0], counter, bear), Response::RespOk);
    GameEventStorage table;
    ASSERT_EQ(resolve(players[0], counter, table), Response::RespContextError);
    EXPECT_TRUE(refusalOf(table).contains("not on the stack")) << refusalOf(table).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(CardEffectsTest, CounterspellRefusesASpellThatCantBeCountered)
{
    startGame();
    Server_Card *decay = put(players[1], "Test Decay", ZoneNames::STACK);
    Server_Card *counter = put(players[0], "Test Counterspell", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], counter, decay), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], counter, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("Test Decay can't be countered")) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::STACK, "Test Decay"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Counterspell"), 1);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::SPELL_COUNTERED).isEmpty());
}

TEST_F(CardEffectsTest, NegateOnlyCountersNoncreatureSpells)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::STACK);
    Server_Card *insight = put(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *negate = put(players[0], "Test Negate", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], negate, bear), Response::RespOk);
    GameEventStorage refused;
    ASSERT_EQ(resolve(players[0], negate, refused), Response::RespContextError);
    EXPECT_TRUE(refusalOf(refused).contains("not a legal target")) << refusalOf(refused).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::STACK, "Test Bear"), 1);

    clearArrows(players[0]);
    ASSERT_EQ(arrow(players[0], negate, insight), Response::RespOk);
    GameEventStorage ok;
    ASSERT_EQ(resolve(players[0], negate, ok), Response::RespOk) << refusalOf(ok).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Insight"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::STACK, "Test Bear"), 1);
}

TEST_F(CardEffectsTest, CounterspellCanCounterItsOwnControllersSpellAndTheMixedFormCountersSpells)
{
    startGame();
    Server_Card *own = put(players[0], "Test Insight", ZoneNames::STACK);
    Server_Card *counter = put(players[0], "Test Counterspell", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], counter, own), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], counter, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Insight"), 1);

    // TargetType$ Spell,Activated,Triggered (W21-7) also counters a spell: it goes to its owner's graveyard.
    Server_Card *victim = put(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *sequester = put(players[0], "Test Sequester", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], sequester, victim), Response::RespOk);
    GameEventStorage second;
    ASSERT_EQ(resolve(players[0], sequester, second), Response::RespOk) << refusalOf(second).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Insight"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::STACK, "Test Insight"), 0);
}

TEST_F(CardEffectsTest, CounterspellDestinationIsExileOrTheLibrary)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *denial = put(players[0], "Test Denial", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], denial, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], denial, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Insight"), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::SPELL_COUNTERED).first().zone_name(), ZoneNames::EXILE);

    Server_Card *second = put(players[1], "Test Bargain", ZoneNames::STACK);
    Server_Card *lapse = put(players[0], "Test Lapse", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], lapse, second), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], lapse, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().first()->getName(), "Test Bargain");
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::STACK, "Test Bargain"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Lapse"), 1);
}

TEST_F(CardEffectsTest, CounterspellValidTargetsListStackCardsWithTheirZone)
{
    startGame();
    Server_Card *insight = put(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *decay = put(players[1], "Test Decay", ZoneNames::STACK);
    Server_Card *bear = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *negate = put(players[0], "Test Negate", ZoneNames::STACK);
    Server_Card *beastSpell = put(players[2], "Test Bear", ZoneNames::STACK);
    Server_Card *counter = put(players[0], "Test Counterspell", ZoneNames::STACK);

    Response_ValidTargets all;
    ASSERT_EQ(query(players[0], counter, all), Response::RespOk);
    EXPECT_EQ(all.status(), Response_ValidTargets::OK);
    EXPECT_TRUE(hasCard(all.legal_cards(), players[1], insight));
    EXPECT_TRUE(hasCard(all.legal_cards(), players[2], beastSpell));
    EXPECT_TRUE(hasCard(all.legal_cards(), players[0], negate));
    EXPECT_FALSE(hasCard(all.legal_cards(), players[0], counter)) << "not itself";
    EXPECT_FALSE(hasCard(all.legal_cards(), players[1], decay)) << "can't be countered";
    EXPECT_FALSE(hasCard(all.legal_cards(), players[2], bear)) << "not a battlefield card";
    EXPECT_EQ(all.legal_player_ids_size(), 0);
    ASSERT_GT(all.legal_cards_size(), 0);
    for (const auto &ref : all.legal_cards()) {
        EXPECT_EQ(ref.zone(), "stack");
    }

    Response_ValidTargets noncreature;
    ASSERT_EQ(query(players[0], negate, noncreature), Response::RespOk);
    EXPECT_TRUE(hasCard(noncreature.legal_cards(), players[1], insight));
    EXPECT_FALSE(hasCard(noncreature.legal_cards(), players[2], beastSpell));
}

// ChangeZone off the stack offers only the spells its TargetType$ controller word (Spell.YouCtrl / Spell.OppCtrl)
// and TargetValidTargeting$ filter take: the offer is where a player picks, so the shared filters run there too.
TEST_F(CardEffectsTest, ChangeZoneStackTargetsReadTheControllerAndWhatTheSpellTargets)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bargain", ZoneNames::STACK);
    Server_Card *theirs = put(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *theirBolt = put(players[1], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[1], theirBolt, players[0]), Response::RespOk);
    Server_Card *theirBearSpell = put(players[2], "Test Bear", ZoneNames::STACK);

    // Spell.OppCtrl: only the opponents' spells.
    Server_Card *jack = put(players[0], "Test Spelljack", ZoneNames::STACK);
    Response_ValidTargets opp;
    ASSERT_EQ(query(players[0], jack, opp), Response::RespOk);
    EXPECT_EQ(opp.status(), Response_ValidTargets::OK);
    EXPECT_TRUE(hasCard(opp.legal_cards(), players[1], theirs));
    EXPECT_TRUE(hasCard(opp.legal_cards(), players[2], theirBearSpell));
    EXPECT_FALSE(hasCard(opp.legal_cards(), players[0], mine)) << "not the caster's own spell";

    // Spell.YouCtrl: only the caster's own spells.
    Server_Card *mineJack = put(players[0], "Test Spellmine", ZoneNames::STACK);
    Response_ValidTargets own;
    ASSERT_EQ(query(players[0], mineJack, own), Response::RespOk);
    EXPECT_TRUE(hasCard(own.legal_cards(), players[0], mine));
    EXPECT_FALSE(hasCard(own.legal_cards(), players[1], theirs));

    // TargetValidTargeting$ You: only an instant or sorcery spell that targets the caster.
    Server_Card *shell = put(players[0], "Test Shellk", ZoneNames::STACK);
    Response_ValidTargets shellOut;
    ASSERT_EQ(query(players[0], shell, shellOut), Response::RespOk);
    EXPECT_TRUE(hasCard(shellOut.legal_cards(), players[1], theirBolt));
    EXPECT_FALSE(hasCard(shellOut.legal_cards(), players[1], theirs)) << "it targets nothing";
    EXPECT_FALSE(hasCard(shellOut.legal_cards(), players[2], theirBearSpell)) << "not an instant or sorcery";
}

TEST_F(CardEffectsTest, UndoCounterspellPutsBothSpellsBackInTheirStackSlots)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *middle = put(players[2], "Test Bargain", ZoneNames::STACK);
    Server_Card *counter = put(players[0], "Test Counterspell", ZoneNames::STACK);
    const int victimSlot = game->globalStackIndexOf(1, victim->getId());
    const int middleSlot = game->globalStackIndexOf(2, middle->getId());
    const int counterSlot = game->globalStackIndexOf(0, counter->getId());
    ASSERT_LT(victimSlot, middleSlot);
    ASSERT_LT(middleSlot, counterSlot);
    ASSERT_EQ(arrow(players[0], counter, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], counter, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(count(players[1], ZoneNames::STACK), 0);

    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(noticesOf(undo, Event_GameLogNotice::RESOLVE_UNDONE).size(), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Insight"), 0);
    ASSERT_EQ(count(players[1], ZoneNames::STACK, "Test Insight"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Counterspell"), 1);
    const Server_Card *restored = zone(players[1], ZoneNames::STACK)->getCards().first();
    const Server_Card *restoredCounter = zone(players[0], ZoneNames::STACK)->getCards().first();
    EXPECT_EQ(game->globalStackIndexOf(1, restored->getId()), victimSlot);
    EXPECT_EQ(game->globalStackIndexOf(2, middle->getId()), middleSlot);
    EXPECT_EQ(game->globalStackIndexOf(0, restoredCounter->getId()), counterSlot);
}

TEST_F(CardEffectsTest, UndoCounterspellRefusesWhenTheCounteredCardMovedAgain)
{
    startGame();
    Server_Card *victim = put(players[1], "Test Insight", ZoneNames::STACK);
    Server_Card *counter = put(players[0], "Test Counterspell", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], counter, victim), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], counter, ges), Response::RespOk);
    Server_Card *inGrave = zone(players[1], ZoneNames::GRAVE)->getCards().first();
    CardToMove move;
    move.set_card_id(inGrave->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(players[1]->moveCard(moveGes, zone(players[1], ZoneNames::GRAVE), {&move},
                                   zone(players[1], ZoneNames::EXILE), 0, 0),
              Response::RespOk);
    GameEventStorage undo;
    EXPECT_EQ(undoResolve(players[0], undo), Response::RespContextError);
    EXPECT_EQ(noticesOf(undo, Event_GameLogNotice::UNDO_RESOLVE_FAILED).size(), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Counterspell"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Insight"), 1);
}

TEST_F(CardEffectsTest, UndoTargetedDamageRestoresLife)
{
    startGame();
    Server_Card *bolt = put(players[0], "Test Bolt", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], bolt, players[1]), Response::RespOk);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], bolt, resolveGes), Response::RespOk);
    ASSERT_EQ(life(players[1]), 37);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(life(players[1]), 40);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Bolt"), 1);
}

TEST_F(CardEffectsTest, MillTargetedPlayerMovesTheTopCardsToTheGraveyard)
{
    startGame();
    const QList<Server_Card *> deckBefore = zone(players[1], ZoneNames::DECK)->getCards();
    const QString top0 = deckBefore[0]->getName();
    const QString top1 = deckBefore[1]->getName();
    const int size = deckBefore.size();
    Server_Card *spell = put(players[0], "Test Churn", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::DECK), size - 2);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 2);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, top0) >= 1, true);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    const QList<Server_Card *> deckAfter = zone(players[1], ZoneNames::DECK)->getCards();
    ASSERT_EQ(deckAfter.size(), size);
    EXPECT_EQ(deckAfter[0]->getName(), top0);
    EXPECT_EQ(deckAfter[1]->getName(), top1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Churn"), 1);
}

TEST_F(CardEffectsTest, DrawTargetedPlayerDrawsAndUndoPutsTheCardsBack)
{
    startGame();
    const int handBefore = count(players[1], ZoneNames::HAND);
    const int deckBefore = count(players[1], ZoneNames::DECK);
    const int myHand = count(players[0], ZoneNames::HAND);
    Server_Card *spell = put(players[0], "Test Inspiration", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::HAND), handBefore + 2);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deckBefore - 2);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), myHand); // the caster draws nothing

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), handBefore);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), deckBefore);
}

TEST_F(CardEffectsTest, MillHalfTheTargetedPlayersLibraryRoundedUpAndUndo)
{
    // EXPR-AMOUNTS: TargetedPlayer$CardsInLibrary/HalfUp (Kitsune's Technique).
    startGame();
    const QList<Server_Card *> deckBefore = zone(players[1], ZoneNames::DECK)->getCards();
    const int size = deckBefore.size();
    ASSERT_GE(size, 3);
    const QString top0 = deckBefore[0]->getName();
    Server_Card *spell = put(players[0], "Test Half Mill", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), (size + 1) / 2);
    EXPECT_EQ(count(players[1], ZoneNames::DECK), size - (size + 1) / 2);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    ASSERT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), size);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards()[0]->getName(), top0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Half Mill"), 1);
}

TEST_F(CardEffectsTest, MillTakesTheTopCardsEvenWhenTheirIdsAreNotZero)
{
    startGame();
    // Put a Bear back on top of the library; it keeps its (non-zero) id, which is not its position.
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::HAND);
    CardToMove back;
    back.set_card_id(bear->getId());
    GameEventStorage setup;
    ASSERT_EQ(players[1]->moveCard(setup, zone(players[1], ZoneNames::HAND), {&back}, zone(players[1], ZoneNames::DECK),
                                   0, 0),
              Response::RespOk);
    const QList<Server_Card *> deckBefore = zone(players[1], ZoneNames::DECK)->getCards();
    ASSERT_NE(deckBefore[0]->getId(), 0);
    const QString top0 = deckBefore[0]->getName();
    const QString top1 = deckBefore[1]->getName();
    const int id0 = deckBefore[0]->getId();
    const int id1 = deckBefore[1]->getId();
    EXPECT_EQ(top0, "Test Bear");

    Server_Card *spell = put(players[0], "Test Churn", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const QList<Server_Card *> grave = zone(players[1], ZoneNames::GRAVE)->getCards();
    ASSERT_EQ(grave.size(), 2);
    QSet<int> ids{grave[0]->getId(), grave[1]->getId()};
    EXPECT_TRUE(ids.contains(id0));
    EXPECT_TRUE(ids.contains(id1));
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, top0) + count(players[1], ZoneNames::GRAVE, top1) >= 2 ||
                  top0 == top1,
              true);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), deckBefore.size() - 2);
}

TEST_F(CardEffectsTest, MillYourselfByDefinedAndUndoRefusedWhenAMilledCardMoved)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Grind", ZoneNames::STACK);
    const int size = count(players[0], ZoneNames::DECK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::DECK), size - 3);
    Server_Card *milled = zone(players[0], ZoneNames::GRAVE)->getCards().first();
    CardToMove move;
    move.set_card_id(milled->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(players[0]->moveCard(moveGes, zone(players[0], ZoneNames::GRAVE), {&move},
                                   zone(players[0], ZoneNames::EXILE), 0, 0),
              Response::RespOk);
    GameEventStorage undoGes;
    EXPECT_EQ(undoResolve(players[0], undoGes), Response::RespContextError);
    EXPECT_EQ(noticesOf(undoGes, Event_GameLogNotice::UNDO_RESOLVE_FAILED).size(), 1);
    EXPECT_EQ(count(players[0], ZoneNames::DECK), size - 3);
}

TEST_F(CardEffectsTest, MonarchAndInitiativeWorkWithoutCommanderRules)
{
    // #1711: both are ordinary designations (CR 724, CR 725), not Commander-only.
    startGame();
    Server_Card *crown = put(players[0], "Test Crown", ZoneNames::STACK);
    GameEventStorage crownGes;
    ASSERT_EQ(resolve(players[0], crown, crownGes), Response::RespOk) << refusalOf(crownGes).toStdString();
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), players[0]->getPlayerId());
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Crown"), 0);
    Server_Card *dare = put(players[1], "Test Dare", ZoneNames::STACK);
    GameEventStorage dareGes;
    ASSERT_EQ(resolve(players[1], dare, dareGes), Response::RespOk) << refusalOf(dareGes).toStdString();
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::INITIATIVE), players[1]->getPlayerId());
}

TEST_F(CardEffectsTest, BecomeMonarchTakesTheCrownAndUndoReturnsIt)
{
    startGame(true, true);
    GameEventStorage setup;
    game->setDesignationHolder(Command_SetDesignation::MONARCH, 1, setup);
    Server_Card *spell = put(players[0], "Test Crown", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), 0);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Crown"), 1);
}

TEST_F(CardEffectsTest, TakeInitiativeAndUndoRefusedWhenItMovedOn)
{
    startGame(true, true);
    Server_Card *spell = put(players[0], "Test Dare", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::INITIATIVE), 0);
    GameEventStorage steal;
    game->setDesignationHolder(Command_SetDesignation::INITIATIVE, 2, steal);
    GameEventStorage undoGes;
    EXPECT_EQ(undoResolve(players[0], undoGes), Response::RespContextError);
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::INITIATIVE), 2);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Dare"), 1);
}

TEST_F(CardEffectsTest, MonarchNamingSeveralPlayersIsRefused)
{
    startGame(true, true);
    Server_Card *spell = put(players[0], "Test Rival", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("exactly one player")) << refusalOf(ges).toStdString();
    EXPECT_EQ(game->getDesignationHolder(Command_SetDesignation::MONARCH), -1);
}

TEST_F(CardEffectsTest, TapAndUntapTheTargetAndUndoRestoresIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *chill = put(players[0], "Test Chill", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], chill, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], chill, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(bear->getTapped());
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_FALSE(bear->getTapped());

    // Untap a tapped creature, then undo taps it again; undo is refused if its state changed since.
    GameEventStorage tapGes;
    players[1]->setCardAttrHelper(tapGes, 1, ZoneNames::TABLE, bear->getId(), AttrTapped, QStringLiteral("1"));
    ASSERT_TRUE(bear->getTapped());
    Server_Card *thaw = put(players[0], "Test Thaw", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], thaw, bear), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], thaw, ges2), Response::RespOk) << refusalOf(ges2).toStdString();
    EXPECT_FALSE(bear->getTapped());
    players[1]->setCardAttrHelper(tapGes, 1, ZoneNames::TABLE, bear->getId(), AttrTapped, QStringLiteral("1"));
    GameEventStorage undoGes2;
    EXPECT_EQ(undoResolve(players[0], undoGes2), Response::RespContextError);
    EXPECT_TRUE(bear->getTapped());
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Thaw"), 1);
}

TEST_F(CardEffectsTest, PutCounterNamesTheCounterRaisesPTAndUndoRemovesIt)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *growth = put(players[0], "Test Growth", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], growth, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], growth, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const int id = bear->counterIdForType(QStringLiteral("+1/+1"));
    EXPECT_EQ(bear->getCounter(id), 2);
    EXPECT_EQ(bear->getCounterType(id), QStringLiteral("+1/+1"));
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(bear->getCounter(id), 0);
    EXPECT_TRUE(bear->getCounterTypes().isEmpty());
}

TEST_F(CardEffectsTest, RemoveCounterTakesWhatIsThereAndUndoRestoresTypeAndValue)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    const int id = bear->counterIdForType(QStringLiteral("+1/+1"));
    ASSERT_TRUE(bear->setCounterWithType(id, QStringLiteral("+1/+1"), 3));
    Server_Card *wither = put(players[0], "Test Wither", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], wither, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], wither, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getCounter(id), 0);
    EXPECT_TRUE(bear->getCounterTypes().isEmpty());
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(bear->getCounter(id), 3);
    EXPECT_EQ(bear->getCounterType(id), QStringLiteral("+1/+1"));
}

TEST_F(CardEffectsTest, PutCounterAllMarksEveryMatchingPermanentAndUndoClearsThem)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[0], "Test Golem", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *rally = put(players[0], "Test Oilrain", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], rally, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const int oil = mine->counterIdForType(QStringLiteral("oil"));
    EXPECT_EQ(mine->getCounter(oil), 1);
    EXPECT_EQ(golem->getCounter(oil), 1);
    EXPECT_TRUE(theirs->getCounters().isEmpty());
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_TRUE(mine->getCounters().isEmpty());
    EXPECT_TRUE(golem->getCounters().isEmpty());
}

TEST_F(CardEffectsTest, PlayerPoisonCounterIsPutByTheServer)
{
    startGame(true, true); // the poison counter is a commander-rules counter
    const int poisonId = players[0]->getPoisonCounterId();
    ASSERT_NE(poisonId, -1);
    Server_Card *toxin = put(players[0], "Test Toxin", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], toxin, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[0]->getCounters().value(poisonId)->getCount(), 1);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(players[0]->getCounters().value(poisonId)->getCount(), 0);
}

TEST_F(CardEffectsTest, PlayerPoisonCounterIsPutWithoutCommanderRules)
{
    startGame(); // #2282: poison counters exist in every format (CR 122.1f)
    const int poisonId = players[0]->getPoisonCounterId();
    ASSERT_NE(poisonId, -1);
    Server_Card *toxin = put(players[0], "Test Toxin", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], toxin, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[0]->getCounters().value(poisonId)->getCount(), 1);
}

TEST_F(CardEffectsTest, TapWithoutAnArrowIsRefused)
{
    startGame();
    Server_Card *chill = put(players[0], "Test Chill", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], chill, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("arrow")) << refusalOf(ges).toStdString();
}

class PromptTest : public CardEffectsTest
{
};

TEST_F(PromptTest, OptionalLinkAsksThenRunsOnYes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Boon", ZoneNames::STACK);
    const int hand = count(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    ASSERT_TRUE(full.has_prompt());
    EXPECT_EQ(full.prompt().kind(), ServerInfo_Prompt::CONFIRM);
    EXPECT_EQ(full.prompt().options_size(), 2);
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0); // others see no options
    // nothing changed yet
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Boon"), 1);
    EXPECT_FALSE(game->hasResolveHistory());

    GameEventStorage ges2;
    ASSERT_EQ(answer(players[0], full.prompt().prompt_id(), {0}, ges2), Response::RespOk);
    EXPECT_EQ(closedCount(ges2, Event_PromptClosed::ANSWERED), 1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand + 2);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Boon"), 1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    GameEventStorage ges3;
    ASSERT_EQ(undoResolve(players[0], ges3), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
}

TEST_F(PromptTest, OptionalDeclinedStillResolvesTheSpell)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Boon", ZoneNames::STACK);
    const int hand = count(players[0], ZoneNames::HAND);
    const unsigned id = resolveToPrompt(players[0], spell);
    ASSERT_NE(id, 0u);
    GameEventStorage ges;
    ASSERT_EQ(answer(players[0], id, {1}, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Boon"), 1);
}

TEST_F(PromptTest, CancelLeavesEverythingAsItWas)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Boon", ZoneNames::STACK);
    const int hand = count(players[0], ZoneNames::HAND);
    const unsigned id = resolveToPrompt(players[0], spell);
    GameEventStorage ges;
    ASSERT_EQ(answer(players[0], id, {}, ges, true), Response::RespOk);
    EXPECT_EQ(closedCount(ges, Event_PromptClosed::CANCELLED), 1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Boon"), 1);
}

TEST_F(PromptTest, BadAnswersAreRejectedAndChangeNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Boon", ZoneNames::STACK);
    const unsigned id = resolveToPrompt(players[0], spell);
    GameEventStorage ges;
    EXPECT_NE(answer(players[0], id + 1, {0}, ges), Response::RespOk); // wrong prompt id
    EXPECT_NE(answer(players[1], id, {0}, ges), Response::RespOk);     // not the responder
    EXPECT_NE(answer(players[0], id, {5}, ges), Response::RespOk);     // out of range
    EXPECT_NE(answer(players[0], id, {0, 1}, ges), Response::RespOk);  // max is one
    EXPECT_NE(answer(players[0], id, {}, ges), Response::RespOk);      // min is one
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Boon"), 1);
}

TEST_F(PromptTest, TimeoutRefusesWithoutChanges)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Boon", ZoneNames::STACK);
    const int hand = count(players[0], ZoneNames::HAND);
    ASSERT_NE(resolveToPrompt(players[0], spell), 0u);
    for (int i = 0; i < 5; ++i) {
        QMetaObject::invokeMethod(game, "pingClockTimeout", Qt::DirectConnection);
    }
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Boon"), 1);
}

TEST_F(PromptTest, StaleAnswerWhenTheSpellLeftTheStack)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Boon", ZoneNames::STACK);
    const unsigned id = resolveToPrompt(players[0], spell);
    // manual play is never blocked: move the spell by hand
    CardToMove move;
    move.set_card_id(spell->getId());
    GameEventStorage mv;
    ASSERT_EQ(
        players[0]->moveCard(mv, zone(players[0], ZoneNames::STACK), {&move}, zone(players[0], ZoneNames::GRAVE), 0, 0),
        Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(answer(players[0], id, {0}, ges), Response::RespOk);
    EXPECT_EQ(closedCount(ges, Event_PromptClosed::STALE), 1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(PromptTest, ConcedeCancelsThePrompt)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Boon", ZoneNames::STACK);
    ASSERT_NE(resolveToPrompt(players[0], spell), 0u);
    GameEventStorage ges;
    game->cancelPromptFor(players[0]->getPlayerId(), ges);
    EXPECT_EQ(closedCount(ges, Event_PromptClosed::CANCELLED), 1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(PromptTest, NewResolveSupersedesAndOthersAreRefused)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Boon", ZoneNames::STACK);
    Server_Card *other = put(players[1], "Test Insight", ZoneNames::STACK);
    const unsigned first = resolveToPrompt(players[0], spell);
    GameEventStorage refused;
    EXPECT_NE(resolve(players[1], other, refused), Response::RespOk);
    EXPECT_FALSE(refusalOf(refused).isEmpty());
    EXPECT_EQ(count(players[1], ZoneNames::STACK, "Test Insight"), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(closedCount(ges, Event_PromptClosed::SUPERSEDED), 1);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_NE(static_cast<unsigned>(game->getPendingResolve()->promptId), first);
}

TEST_F(PromptTest, FillPromptStripsOptionsForOthers)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Boon", ZoneNames::STACK);
    ASSERT_NE(resolveToPrompt(players[0], spell), 0u);
    ServerInfo_Prompt full, stripped;
    game->fillPrompt(&full, *game->getPendingResolve(), true);
    game->fillPrompt(&stripped, *game->getPendingResolve(), false);
    EXPECT_EQ(full.options_size(), 2);
    EXPECT_EQ(stripped.options_size(), 0);
    EXPECT_EQ(stripped.source_card_name(), "Test Boon");
}

TEST_F(PromptTest, CharmPicksOneModeAndRunsOnlyIt)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Pick", ZoneNames::STACK);
    const int hand = count(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    EXPECT_EQ(request.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    ASSERT_EQ(request.prompt().options_size(), 2);
    EXPECT_EQ(request.prompt().options(1).label(), "Gain 4 life.");
    GameEventStorage ges2;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {1}, ges2), Response::RespOk);
    EXPECT_EQ(life(players[0]), 44);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Pick"), 1);
}

// The server offers the targets of a mode chosen on resolve, but can't offer spells: that is a gap, not a missing
// arrow.
TEST_F(PromptTest, ChosenCounterModeWithoutAPickIsAGap)
{
    startGame();
    put(players[1], "Test Insight", ZoneNames::STACK);
    put(players[1], "Forest", ZoneNames::TABLE); // a mode is offered only when something on the battlefield fits it
    Server_Card *spell = put(players[0], "Test Counter Mode", ZoneNames::STACK);
    const unsigned id = resolveToPrompt(players[0], spell);
    ASSERT_NE(id, 0u);
    GameEventStorage ges;
    EXPECT_NE(answer(players[0], id, {0}, ges), Response::RespOk);
    EXPECT_TRUE(refusalOf(ges).contains("draw an arrow")) << refusalOf(ges).toStdString();
    int gaps = 0; // the closed question is recorded as well, under its own code
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        if (gap.code == QLatin1String("refused:resolve") && gap.card == QLatin1String("Test Counter Mode")) {
            gaps += gap.count;
        }
    }
    EXPECT_EQ(gaps, 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Counter Mode"), 1);
}

TEST_F(PromptTest, CharmNumTwoNeedsBothModes)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Twin Mode", ZoneNames::STACK);
    const int hand = count(players[0], ZoneNames::HAND);
    const unsigned id = resolveToPrompt(players[0], spell);
    GameEventStorage ges;
    EXPECT_NE(answer(players[0], id, {0}, ges), Response::RespOk); // min is two
    ASSERT_EQ(answer(players[0], id, {1, 0}, ges), Response::RespOk);
    EXPECT_EQ(life(players[0]), 44);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand + 1);
}

TEST_F(PromptTest, ChoosePlayerThenGainLifeForThem)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Favor", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    EXPECT_EQ(request.prompt().kind(), ServerInfo_Prompt::PICK_PLAYER);
    ASSERT_EQ(request.prompt().options_size(), 2); // opponents only
    const int chosen = request.prompt().options(1).player_id();
    GameEventStorage ges2;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {1}, ges2), Response::RespOk);
    for (int i = 0; i < 3; ++i) {
        EXPECT_EQ(life(players[i]), players[i]->getPlayerId() == chosen ? 45 : 40);
    }
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Favor"), 1);
}

TEST_F(PromptTest, ChosenPlayerWithoutChoosePlayerIsNotAutomated)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Bad Favor", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(refusalOf(ges).contains("ChosenPlayer"));
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(PromptTest, StaleAnswerOnReplanClosesAsStale)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Favor", ZoneNames::STACK);
    const unsigned id = resolveToPrompt(players[0], spell);
    ASSERT_NE(id, 0u);
    ResponseContainer rc(0);
    GameEventStorage cg;
    ASSERT_EQ(players[1]->cmdConcede(Command_Concede(), rc, cg), Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(answer(players[0], id, {0}, ges), Response::RespOk); // option 0 was the conceded player
    EXPECT_EQ(closedCount(ges, Event_PromptClosed::STALE), 1);
    EXPECT_EQ(closedCount(ges, Event_PromptClosed::ANSWERED), 0);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Favor"), 1);
}

TEST_F(PromptTest, CharmWithUnreadableModesIsRefusedWithoutAPrompt)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Hollow", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_FALSE(refusalOf(ges).isEmpty());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(PromptTest, TargetedDiscardAsksTheTargetInPrivate)
{
    startGame();
    dealForests(4);
    Server_Card *spell = put(players[0], "Test Mind Rot", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    const int hand = count(players[1], ZoneNames::HAND);
    const int grave = count(players[1], ZoneNames::GRAVE);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest full = requestOf(ges);
    ASSERT_TRUE(full.has_prompt());
    EXPECT_EQ(full.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(full.prompt().responder_player_id(), players[1]->getPlayerId());
    EXPECT_EQ(full.prompt().caster_player_id(), players[0]->getPlayerId());
    EXPECT_EQ(full.prompt().min(), 2u);
    EXPECT_EQ(full.prompt().max(), 2u);
    ASSERT_EQ(full.prompt().options_size(), hand);
    EXPECT_EQ(full.prompt().options(0).zone_name(), ZoneNames::HAND);
    EXPECT_EQ(full.prompt().options(0).player_id(), players[1]->getPlayerId());
    EXPECT_FALSE(full.prompt().options(0).card().name().empty());
    EXPECT_EQ(requestOf(ges, true).prompt().options_size(), 0); // the hand stays private
    // nothing changed yet
    EXPECT_EQ(count(players[1], ZoneNames::HAND), hand);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Mind Rot"), 1);
    const unsigned id = full.prompt().prompt_id();

    GameEventStorage g1, g2, g3, g4;
    EXPECT_EQ(answer(players[0], id, {0, 1}, g1), Response::RespFunctionNotAllowed);        // the caster isn't asked
    EXPECT_EQ(answer(players[1], id, {0}, g2), Response::RespContextError);                 // too few
    EXPECT_EQ(answer(players[1], id, {0, 0}, g3), Response::RespContextError);              // duplicate
    EXPECT_EQ(answer(players[1], id, {0, unsigned(hand)}, g4), Response::RespContextError); // out of range
    EXPECT_EQ(count(players[1], ZoneNames::HAND), hand);
    ASSERT_NE(game->getPendingResolve(), nullptr);

    const QString first = QString::fromStdString(full.prompt().options(0).card().name());
    GameEventStorage ges2;
    ASSERT_EQ(answer(players[1], id, {0, 1}, ges2), Response::RespOk);
    EXPECT_EQ(closedCount(ges2, Event_PromptClosed::ANSWERED), 1);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), hand - 2);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), grave + 2);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Mind Rot"), 1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_TRUE(game->hasResolveHistory());

    GameEventStorage ges3;
    ASSERT_EQ(undoResolve(players[0], ges3), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), hand);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE), grave);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Mind Rot"), 1);
}

TEST_F(PromptTest, CasterCanCancelAQuestionAnotherPlayerAnswers)
{
    startGame();
    dealForests(4);
    Server_Card *spell = put(players[0], "Test Mind Rot", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    const int hand = count(players[1], ZoneNames::HAND);
    const unsigned id = resolveToPrompt(players[0], spell);
    ASSERT_NE(id, 0u);
    GameEventStorage nope;
    EXPECT_EQ(answer(players[2], id, {}, nope, true), Response::RespFunctionNotAllowed);
    EXPECT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage ges;
    EXPECT_EQ(answer(players[0], id, {}, ges, true), Response::RespOk);
    EXPECT_EQ(closedCount(ges, Event_PromptClosed::CANCELLED), 1);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), hand);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Mind Rot"), 1);
}

TEST_F(PromptTest, ResponderLeavingCancelsTheQuestion)
{
    startGame();
    dealForests(4);
    Server_Card *spell = put(players[0], "Test Mind Rot", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    ASSERT_NE(resolveToPrompt(players[0], spell), 0u);
    GameEventStorage ges;
    game->cancelPromptFor(players[1]->getPlayerId(), ges);
    EXPECT_EQ(closedCount(ges, Event_PromptClosed::CANCELLED), 1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(PromptTest, StaleDiscardAnswerWhenTheCardLeftTheHand)
{
    startGame();
    dealForests(4);
    Server_Card *spell = put(players[0], "Test Mind Rot", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    const unsigned id = resolveToPrompt(players[0], spell);
    ASSERT_NE(id, 0u);
    const int hand = count(players[1], ZoneNames::HAND);
    // the first option leaves the hand by hand while the question is open
    Server_CardZone *handZone = zone(players[1], ZoneNames::HAND);
    CardToMove move;
    move.set_card_id(handZone->getCards().at(0)->getId());
    GameEventStorage mg;
    ASSERT_EQ(players[1]->moveCard(mg, handZone, {&move}, zone(players[1], ZoneNames::GRAVE), 0, 0), Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(answer(players[1], id, {0, 1}, ges), Response::RespOk);
    EXPECT_EQ(closedCount(ges, Event_PromptClosed::STALE), 1);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), hand - 1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(PromptTest, DiscardSelfThenDrawAsksTheCaster)
{
    startGame();
    dealForests(4);
    Server_Card *spell = put(players[0], "Test Rummage", ZoneNames::STACK);
    const int hand = count(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    EXPECT_EQ(request.prompt().responder_player_id(), players[0]->getPlayerId());
    EXPECT_EQ(request.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    GameEventStorage ges2;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {2}, ges2), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand); // discarded one, drew one
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 2);   // the spell and the discard
    GameEventStorage ges3;
    ASSERT_EQ(undoResolve(players[0], ges3), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 0);
}

TEST_F(PromptTest, DiscardWithAnEmptyHandAsksNothing)
{
    startGame();
    Server_CardZone *handZone = zone(players[1], ZoneNames::HAND);
    while (!handZone->getCards().isEmpty()) {
        CardToMove move;
        move.set_card_id(handZone->getCards().at(0)->getId());
        GameEventStorage mg;
        ASSERT_EQ(players[1]->moveCard(mg, handZone, {&move}, zone(players[1], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    Server_Card *spell = put(players[0], "Test Sneer", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Sneer"), 1);
}

TEST_F(PromptTest, EachOpponentDiscardsInSeatOrder)
{
    startGame();
    dealForests(4);
    Server_Card *spell = put(players[0], "Test Sneer", ZoneNames::STACK);
    const int hand1 = count(players[1], ZoneNames::HAND);
    const int hand2 = count(players[2], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest first = requestOf(ges);
    EXPECT_EQ(first.prompt().responder_player_id(), players[1]->getPlayerId());
    EXPECT_EQ(first.prompt().step(), 0u);
    GameEventStorage ges2;
    ASSERT_EQ(answer(players[1], first.prompt().prompt_id(), {0}, ges2), Response::RespOk);
    const Event_PromptRequest second = requestOf(ges2);
    ASSERT_TRUE(second.has_prompt());
    EXPECT_EQ(second.prompt().responder_player_id(), players[2]->getPlayerId());
    EXPECT_EQ(second.prompt().step(), 1u);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), hand1); // nothing happens until both answered
    GameEventStorage ges3;
    ASSERT_EQ(answer(players[2], second.prompt().prompt_id(), {0}, ges3), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), hand1 - 1);
    EXPECT_EQ(count(players[2], ZoneNames::HAND), hand2 - 1);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    GameEventStorage ges4;
    ASSERT_EQ(undoResolve(players[0], ges4), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::HAND), hand1);
    EXPECT_EQ(count(players[2], ZoneNames::HAND), hand2);
}

TEST_F(PromptTest, DiscardValidLimitsTheOptionsAndSkipsTheQuestionWithNoChoice)
{
    startGame();
    dealForests(4);
    // One creature in hand, the rest of the hand is whatever the shuffle dealt: keep exactly one Test Bear.
    Server_CardZone *handZone = zone(players[1], ZoneNames::HAND);
    for (const Server_Card *c : handZone->getCards()) {
        CardToMove move;
        move.set_card_id(c->getId());
        GameEventStorage mg;
        ASSERT_EQ(players[1]->moveCard(mg, handZone, {&move}, zone(players[1], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
        break;
    }
    // Put bears into hand: move two Test Bear from the library.
    for (int i = 0; i < 2; ++i) {
        Server_CardZone *deck = zone(players[1], ZoneNames::DECK);
        for (int k = 0; k < deck->getCards().size(); ++k) {
            if (deck->getCards().at(k)->getName() == QLatin1String("Test Bear")) {
                CardToMove move;
                move.set_card_id(k);
                GameEventStorage mg;
                ASSERT_EQ(players[1]->moveCard(mg, deck, {&move}, handZone, 0, 0), Response::RespOk);
                break;
            }
        }
    }
    int bears = 0;
    for (const Server_Card *c : handZone->getCards()) {
        bears += c->getName() == QLatin1String("Test Bear") ? 1 : 0;
    }
    ASSERT_GE(bears, 1);
    Server_Card *spell = put(players[0], "Test Cull", ZoneNames::STACK);
    const int hand = count(players[1], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    if (bears == 1) {
        EXPECT_EQ(game->getPendingResolve(), nullptr); // the only creature is discarded without asking
        EXPECT_EQ(count(players[1], ZoneNames::HAND), hand - 1);
    } else {
        ASSERT_NE(game->getPendingResolve(), nullptr);
        EXPECT_EQ(requestOf(ges).prompt().options_size(), bears);
    }
}

TEST_F(PromptTest, DrawThenDiscardAsksAboutTheHandAfterTheDraw)
{
    startGame();
    dealForests(4);
    Server_Card *spell = put(players[0], "Test Loot", ZoneNames::STACK);
    const int hand = count(players[0], ZoneNames::HAND);
    const int library = count(players[0], ZoneNames::DECK);
    Server_Card *topCard = zone(players[0], ZoneNames::DECK)->getCards().at(0);
    const int topId = topCard->getId();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_TRUE(request.has_prompt());
    EXPECT_EQ(request.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    ASSERT_EQ(request.prompt().options_size(), hand + 2); // the hand plus the two cards the draw will add
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);  // nothing has moved while the question is open
    EXPECT_EQ(count(players[0], ZoneNames::DECK), library);
    int pick = -1;
    for (int i = 0; i < request.prompt().options_size(); ++i) {
        pick = request.prompt().options(i).card_id() == topId ? i : pick;
    }
    ASSERT_GE(pick, 0); // a freshly drawn card can be the one discarded
    GameEventStorage ges2;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {unsigned(pick)}, ges2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_EQ(count(players[0], ZoneNames::DECK), library - 2);
    EXPECT_NE(zone(players[0], ZoneNames::GRAVE)->getCard(topId), nullptr);
    // One undo unit: the draw and the discard go back together.
    GameEventStorage ges3;
    ASSERT_EQ(undoResolve(players[0], ges3), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(count(players[0], ZoneNames::DECK), library);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 0);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().at(0)->getId(), topId);
}

TEST_F(PromptTest, CancellingAfterTheCardsAreRevealedStillDrawsThenLeavesTheRestManual)
{
    startGame();
    dealForests(4);
    Server_Card *spell = put(players[0], "Test Loot", ZoneNames::STACK);
    const int hand = count(players[0], ZoneNames::HAND);
    const int library = count(players[0], ZoneNames::DECK);
    const int topId = zone(players[0], ZoneNames::DECK)->getCards().at(0)->getId();
    const unsigned id = resolveToPrompt(players[0], spell);
    ASSERT_NE(id, 0u);
    GameEventStorage ges;
    ASSERT_EQ(answer(players[0], id, {}, ges, true), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand + 2); // the revealed cards were drawn
    EXPECT_EQ(count(players[0], ZoneNames::DECK), library - 2);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 0); // the discard is left to the players
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Loot"), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED).size(), 1);
    // The draw is an undo unit of its own; the spell is still on the stack afterwards.
    GameEventStorage undo;
    ASSERT_EQ(undoResolve(players[0], undo), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
    EXPECT_EQ(count(players[0], ZoneNames::DECK), library);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().at(0)->getId(), topId);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Loot"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE), 0);
}

TEST_F(PromptTest, DisconnectAfterTheCardsAreRevealedDrawsToo)
{
    startGame();
    dealForests(4);
    Server_Card *spell = put(players[0], "Test Loot", ZoneNames::STACK);
    const int hand = count(players[0], ZoneNames::HAND);
    ASSERT_NE(resolveToPrompt(players[0], spell), 0u);
    GameEventStorage ges;
    game->cancelPromptFor(players[0]->getPlayerId(), ges);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand + 2);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Loot"), 1);
}

TEST_F(PromptTest, StaleAnswerAfterTheCardsAreRevealedDrawsThenGoesManual)
{
    startGame();
    dealForests(4);
    Server_Card *spell = put(players[0], "Test Loot", ZoneNames::STACK);
    const int hand = count(players[0], ZoneNames::HAND);
    const unsigned id = resolveToPrompt(players[0], spell);
    ASSERT_NE(id, 0u);
    // The caster picks an option, but a card of the hand leaves first: the stored pick no longer fits.
    Server_Card *gone = zone(players[0], ZoneNames::HAND)->getCards().at(0);
    CardToMove move;
    move.set_card_id(gone->getId());
    GameEventStorage mg;
    ASSERT_EQ(
        players[0]->moveCard(mg, zone(players[0], ZoneNames::HAND), {&move}, zone(players[0], ZoneNames::GRAVE), 0, 0),
        Response::RespOk);
    GameEventStorage ges;
    answer(players[0], id, {0}, ges); // option 0 is the card that left
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand - 1 + 2);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Loot"), 1);
}

TEST_F(PromptTest, OtherDiscardModesStayManual)
{
    startGame();
    dealForests(4);
    Server_Card *spell = put(players[0], "Test Churner", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(PromptTest, EdictAsksEachOpponentWithAChoiceAndUndoRestoresThem)
{
    startGame();
    // Opponent B has two creatures (a choice), opponent C has one (no question).
    Server_Card *bearB1 = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *bearB2 = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *bearC = put(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_TRUE(bearB1 && bearB2 && bearC);
    Server_Card *spell = put(players[0], "Test Edict", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_TRUE(request.has_prompt());
    EXPECT_EQ(request.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(request.prompt().responder_player_id(), players[1]->getPlayerId());
    ASSERT_EQ(request.prompt().options_size(), 2);
    EXPECT_EQ(request.prompt().options(0).zone_name(), ZoneNames::TABLE);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 2); // nothing leaves until answered
    EXPECT_EQ(count(players[2], ZoneNames::TABLE), 1);
    // The golem is picked: indestructible doesn't stop a sacrifice.
    int golem = -1;
    for (int i = 0; i < request.prompt().options_size(); ++i) {
        golem = request.prompt().options(i).card_id() == bearB2->getId() ? i : golem;
    }
    ASSERT_GE(golem, 0);
    GameEventStorage ges2;
    ASSERT_EQ(answer(players[1], request.prompt().prompt_id(), {unsigned(golem)}, ges2), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Golem"), 1);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE, "Test Bear"), 1);
    GameEventStorage ges3;
    ASSERT_EQ(undoResolve(players[0], ges3), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 2);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Golem"), 0);
}

TEST_F(PromptTest, SacrificeStaleWhenTheChosenPermanentLeaves)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Edict", ZoneNames::STACK);
    const unsigned id = resolveToPrompt(players[0], spell);
    ASSERT_NE(id, 0u);
    CardToMove move;
    move.set_card_id(golem->getId());
    GameEventStorage mg;
    ASSERT_EQ(
        players[1]->moveCard(mg, zone(players[1], ZoneNames::TABLE), {&move}, zone(players[1], ZoneNames::GRAVE), 0, 0),
        Response::RespOk);
    GameEventStorage ges;
    EXPECT_NE(answer(players[1], id, {2}, ges), Response::RespOk); // the golem, which is gone
    EXPECT_EQ(closedCount(ges, Event_PromptClosed::STALE), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE), 2);
}

TEST_F(PromptTest, TargetedSacrificeTakesTwoFromTheTarget)
{
    startGame();
    for (const char *name : {"Test Bear", "Test Bear", "Test Golem"}) {
        put(players[2], name, ZoneNames::TABLE);
    }
    Server_Card *spell = put(players[0], "Test Mandate", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[2]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    EXPECT_EQ(request.prompt().responder_player_id(), players[2]->getPlayerId());
    EXPECT_EQ(request.prompt().min(), 2u);
    EXPECT_EQ(request.prompt().options_size(), 3);
    GameEventStorage ges2;
    EXPECT_EQ(answer(players[2], request.prompt().prompt_id(), {0}, ges2), Response::RespContextError);
    ASSERT_EQ(answer(players[2], request.prompt().prompt_id(), {0, 2}, ges2), Response::RespOk);
    EXPECT_EQ(count(players[2], ZoneNames::TABLE), 1);
    EXPECT_EQ(count(players[2], ZoneNames::GRAVE), 2);
}

TEST_F(PromptTest, SacrificeWithoutAValidChoiceDoesNothing)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Edict", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Edict"), 1);
}

class TokenEffectsTest : public CardEffectsTest
{
protected:
    void addTokens()
    {
        server.library.addTokenScript(
            "w_1_1_test",
            "Name:Test Soldier Token\nColors:white\nTypes:Creature Soldier\nPT:1/1\nK:Vigilance\nOracle:\n");
        server.library.addTokenScript("c_a_rock_test",
                                      "Name:Test Rock Token\nTypes:Artifact Rock\nOracle:A plain rock.\n");
    }

    Response::ResponseCode cast(const QString &name, GameEventStorage &ges, Server_Card **spellOut = nullptr)
    {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        if (spellOut) {
            *spellOut = spell;
        }
        return resolve(players[0], spell, ges);
    }

    static QList<Server_Card *> tokensOn(Server_Player *player, const QString &name)
    {
        QList<Server_Card *> result;
        for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                result.append(card);
            }
        }
        return result;
    }
};

TEST_F(TokenEffectsTest, CreatesTypedFaceUpTokensAndSpellGoesToGraveyard)
{
    addTokens();
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Muster", ges), Response::RespOk);
    const auto tokens = tokensOn(players[0], "Test Soldier Token");
    ASSERT_EQ(tokens.size(), 3);
    for (const Server_Card *token : tokens) {
        EXPECT_EQ(token->getColor(), "w");
        EXPECT_EQ(token->getPT(), "1/1");
        EXPECT_EQ(token->getAnnotation(), "Vigilance");
        EXPECT_FALSE(token->getFaceDown());
        EXPECT_FALSE(token->getTapped());
        EXPECT_TRUE(token->getDestroyOnZoneChange());
        EXPECT_EQ(token->getY(), 0); // creature grid row (TOKEN-PLACEMENT)
        EXPECT_EQ(token->getTokenScript(), "w_1_1_test");
    }
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Muster"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK), 0);
}

TEST_F(TokenEffectsTest, FixedSizeScriptTokenKeepsScriptPtAfterRecompute)
{
    addTokens();
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Muster", ges), Response::RespOk);
    const auto tokens = tokensOn(players[0], "Test Soldier Token");
    ASSERT_EQ(tokens.size(), 3);
    GameEventStorage recompute;
    recomputePtStatics(game, server.library, recompute);
    for (const Server_Card *token : tokens) {
        EXPECT_TRUE(token->getDestroyOnZoneChange());
        EXPECT_EQ(token->getPT(), "1/1");
    }
}

TEST_F(TokenEffectsTest, TargetedControllerGainsPowerLifeAndCreatesTokensWithUndo)
{
    addTokens();
    startGame();

    // Test Plowshares: exiles opponent's 2/2 creature, opponent gains 2 life, undo restores both.
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *plow = put(players[0], "Test Plowshares", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], plow, bear), Response::RespOk);
    const int p1LifeBefore = players[1]->getLifeTotal();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], plow, ges), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(players[1]->getLifeTotal(), p1LifeBefore + 2);
    GameEventStorage undo1;
    ASSERT_EQ(undoResolve(players[0], undo1), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(players[1]->getLifeTotal(), p1LifeBefore);

    // Test Offer: counters opponent's noncreature spell, gives opponent 2 rock tokens, undo restores spell & removes
    // tokens.
    Server_Card *bolt = put(players[1], "Test Bolt", ZoneNames::STACK);
    Server_Card *offer = put(players[0], "Test Offer", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], offer, bolt), Response::RespOk);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], offer, ges2), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::STACK, "Test Bolt"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bolt"), 1);
    EXPECT_EQ(tokensOn(players[1], "Test Rock Token").size(), 2);
    EXPECT_TRUE(tokensOn(players[0], "Test Rock Token").isEmpty());
    GameEventStorage undo2;
    ASSERT_EQ(undoResolve(players[0], undo2), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::STACK, "Test Bolt"), 1);
    EXPECT_TRUE(tokensOn(players[1], "Test Rock Token").isEmpty());
}

TEST_F(TokenEffectsTest, TokenAmountCountsYourCreaturesWhenItResolves)
{
    addTokens();
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Census", ges), Response::RespOk);
    EXPECT_EQ(tokensOn(players[0], "Test Soldier Token").size(), 2);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Census"), 1);
}

TEST_F(TokenEffectsTest, TokenAmountXIsTheXTheSpellWasCastWith)
{
    // #743 (Grand Crescendo): "create X tokens" with X from the mana paid, then a PumpAll over them.
    addTokens();
    startGame();
    Server_Card *spell = put(players[0], "Test Crescendo", ZoneNames::STACK);
    spell->setXPaid(3);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const auto tokens = tokensOn(players[0], "Test Soldier Token");
    EXPECT_EQ(tokens.size(), 3);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Crescendo"), 1);
}

TEST_F(TokenEffectsTest, ScriptListMakesEachAmountTappedInTheRightRows)
{
    addTokens();
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Pair", ges), Response::RespOk);
    const auto soldiers = tokensOn(players[0], "Test Soldier Token");
    const auto rocks = tokensOn(players[0], "Test Rock Token");
    ASSERT_EQ(soldiers.size(), 2);
    ASSERT_EQ(rocks.size(), 2);
    for (const Server_Card *token : soldiers + rocks) {
        EXPECT_TRUE(token->getTapped());
    }
    EXPECT_EQ(soldiers.first()->getY(), 0); // creatures: grid row 0
    EXPECT_EQ(rocks.first()->getY(), 1);    // noncreature, nonland: grid row 1
    EXPECT_TRUE(rocks.first()->getColor().isEmpty());
    EXPECT_EQ(rocks.first()->getAnnotation(), "A plain rock.");
}

TEST_F(TokenEffectsTest, DrawThenTokenChainWorks)
{
    addTokens();
    startGame();
    Server_Card *spell = put(players[0], "Test Study", ZoneNames::STACK);
    const int hand = count(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_EQ(tokensOn(players[0], "Test Soldier Token").size(), 1);
}

TEST_F(TokenEffectsTest, TargetedOwnerGivesTheTokenToTheTargetedPlayer)
{
    addTokens();
    startGame();
    Server_Card *spell = put(players[0], "Test Gift Spirit", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(tokensOn(players[1], "Test Soldier Token").size(), 1);
    EXPECT_EQ(tokensOn(players[0], "Test Soldier Token").size(), 0);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(tokensOn(players[1], "Test Soldier Token").size(), 0);
}

TEST_F(TokenEffectsTest, PlayerTargetWithNoTokenOwnerGivesTheTokenToTheTarget)
{
    // Rootcast Apprenticeship: "Target player creates a Squirrel."
    addTokens();
    startGame();
    Server_Card *spell = put(players[0], "Test Gift Bare", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(tokensOn(players[1], "Test Soldier Token").size(), 1);
    EXPECT_EQ(tokensOn(players[0], "Test Soldier Token").size(), 0);
}

TEST_F(TokenEffectsTest, OpponentTargetWithBareOpponentOwnerGivesTheTokenToTheTarget)
{
    // Questing Phelddagrif: "Target opponent creates a 1/1 Hippo."
    addTokens();
    startGame();
    Server_Card *spell = put(players[0], "Test Gift Opp", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(tokensOn(players[1], "Test Soldier Token").size(), 1);
    EXPECT_EQ(tokensOn(players[0], "Test Soldier Token").size(), 0);
}

TEST_F(TokenEffectsTest, ConditionedTokenRunsOnlyWhenTheConditionHolds)
{
    addTokens();
    startGame();
    GameEventStorage lowGes;
    ASSERT_EQ(cast("Test Cond Low", lowGes), Response::RespOk) << refusalOf(lowGes).toStdString();
    EXPECT_EQ(tokensOn(players[0], "Test Soldier Token").size(), 1);
    GameEventStorage highGes;
    ASSERT_EQ(cast("Test Cond High", highGes), Response::RespOk) << refusalOf(highGes).toStdString();
    EXPECT_EQ(tokensOn(players[0], "Test Soldier Token").size(), 1);
}

TEST_F(TokenEffectsTest, RefusalsChangeNothing)
{
    addTokens();
    startGame();
    Server_Card *ghost = put(players[0], "Test Ghost", ZoneNames::STACK);
    const int hand = count(players[0], ZoneNames::HAND);
    GameEventStorage ghostGes;
    EXPECT_EQ(resolve(players[0], ghost, ghostGes), Response::RespContextError);
    EXPECT_NE(refusalOf(ghostGes).indexOf("no token script 'no_such_script'"), -1);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Ghost"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand); // nothing drawn
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 0);

    GameEventStorage hordeGes;
    EXPECT_EQ(cast("Test Horde", hordeGes), Response::RespContextError);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Horde"), 1);
}

TEST_F(TokenEffectsTest, NoTokenScriptsRefuses)
{
    startGame(); // addTokens() never called
    GameEventStorage ges;
    EXPECT_EQ(cast("Test Muster", ges), Response::RespContextError);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Muster"), 1);
}

TEST_F(TokenEffectsTest, UndoRemovesTokensAndReturnsSpell)
{
    addTokens();
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Muster", ges), Response::RespOk);
    // Counters and tapping do not stop an undo.
    Server_Card *first = tokensOn(players[0], "Test Soldier Token").first();
    GameEventStorage setup;
    players[0]->setCardAttrHelper(setup, players[0]->getPlayerId(), ZoneNames::TABLE, first->getId(), AttrTapped,
                                  QStringLiteral("1"));
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(tokensOn(players[0], "Test Soldier Token").size(), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Muster"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Muster"), 0);
}

TEST_F(TokenEffectsTest, UndoRefusedWhenATokenIsGone)
{
    addTokens();
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Muster", ges), Response::RespOk);
    CardToMove move;
    move.set_card_id(tokensOn(players[0], "Test Soldier Token").first()->getId());
    GameEventStorage moveGes;
    ASSERT_EQ(players[0]->moveCard(moveGes, zone(players[0], ZoneNames::TABLE), {&move},
                                   zone(players[0], ZoneNames::GRAVE), 0, 0),
              Response::RespOk);
    GameEventStorage undoGes;
    EXPECT_EQ(undoResolve(players[0], undoGes), Response::RespContextError);
    EXPECT_EQ(tokensOn(players[0], "Test Soldier Token").size(), 2);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Muster"), 1);
    EXPECT_EQ(noticesOf(undoGes, Event_GameLogNotice::UNDO_RESOLVE_FAILED).size(), 1);
}

TEST_F(TokenEffectsTest, CreatedTokensAreTypedForDestroyAllAndUndoKeepsThemTyped)
{
    addTokens();
    startGame();
    GameEventStorage ges;
    ASSERT_EQ(cast("Test Muster", ges), Response::RespOk);
    Server_Card *purge = put(players[1], "Test Purge", ZoneNames::STACK);
    GameEventStorage purgeGes;
    ASSERT_EQ(resolve(players[1], purge, purgeGes), Response::RespOk);
    EXPECT_EQ(tokensOn(players[0], "Test Soldier Token").size(), 0);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[1], undoGes), Response::RespOk);
    const auto back = tokensOn(players[0], "Test Soldier Token");
    ASSERT_EQ(back.size(), 3);
    EXPECT_EQ(back.first()->getTokenScript(), "w_1_1_test");
}

TEST_F(TokenEffectsTest, TokenOwnerOpponentAndTriggeredCardControllerWithUndo)
{
    addTokens();
    startGame();

    // TokenOwner$ Opponent creates the token on the opponent's battlefield and undo removes it.
    GameEventStorage ges;
    ASSERT_EQ(cast("Test GiftRock", ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(tokensOn(players[0], "Test Rock Token").isEmpty());
    EXPECT_EQ(tokensOn(players[1], "Test Rock Token").size(), 1);
    GameEventStorage undoOpp;
    ASSERT_EQ(undoResolve(players[0], undoOpp), Response::RespOk);
    EXPECT_TRUE(tokensOn(players[1], "Test Rock Token").isEmpty());

    // TokenOwner$ TriggeredCardController creates the token for whichever player's creature entered.
    put(players[0], "Test Kinbearer", ZoneNames::TABLE);
    Server_Card *p1Bear = zone(players[1], ZoneNames::HAND)->getCards().isEmpty()
                              ? nullptr
                              : zone(players[1], ZoneNames::HAND)->getCards().first();
    for (Server_Card *c : zone(players[1], ZoneNames::HAND)->getCards()) {
        if (c->getName() == "Test Bear") {
            p1Bear = c;
            break;
        }
    }
    if (!p1Bear) {
        const auto deck = zone(players[1], ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size(); ++i) {
            if (deck[i]->getName() == "Test Bear") {
                CardToMove drawMove;
                drawMove.set_card_id(i);
                GameEventStorage drawGes;
                ASSERT_EQ(players[1]->moveCard(drawGes, zone(players[1], ZoneNames::DECK), {&drawMove},
                                               zone(players[1], ZoneNames::HAND), 0, 0),
                          Response::RespOk);
                p1Bear = zone(players[1], ZoneNames::HAND)->getCards().last();
                break;
            }
        }
    }
    ASSERT_NE(p1Bear, nullptr);
    GameCommand moveCmd;
    auto *mv = moveCmd.MutableExtension(Command_MoveCard::ext);
    mv->set_start_player_id(players[1]->getPlayerId());
    mv->set_start_zone(ZoneNames::HAND);
    mv->set_target_player_id(players[1]->getPlayerId());
    mv->set_target_zone(ZoneNames::TABLE);
    mv->set_x(0);
    mv->set_y(2);
    mv->mutable_cards_to_move()->add_card()->set_card_id(p1Bear->getId());
    ResponseContainer rc(0);
    GameEventStorage moveGes;
    resolveFromUnder(players[1], moveCmd, moveGes);
    ASSERT_EQ(players[1]->processGameCommand(moveCmd, rc, moveGes), Response::RespOk);

    Server_Card *triggerOffer = nullptr;
    for (Server_Card *s : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (s->isOfferedTrigger() && s->getName() == "Test Kinbearer") {
            triggerOffer = s;
            break;
        }
    }
    ASSERT_NE(triggerOffer, nullptr) << "entering creature should offer Test Kinbearer trigger";
    GameEventStorage trigGes;
    ASSERT_EQ(resolve(players[0], triggerOffer, trigGes), Response::RespOk) << refusalOf(trigGes).toStdString();
    EXPECT_TRUE(tokensOn(players[0], "Test Rock Token").isEmpty());
    EXPECT_EQ(tokensOn(players[1], "Test Rock Token").size(), 1);
    GameEventStorage undoTrig;
    ASSERT_EQ(undoResolve(players[0], undoTrig), Response::RespOk);
    EXPECT_TRUE(tokensOn(players[1], "Test Rock Token").isEmpty());
}

TEST_F(CardEffectsTest, PartialResolveRefusesWhenFirstLinkIsUnsupported)
{
    startGame();
    Server_Card *opt = put(players[0], "Test Opt", ZoneNames::STACK);
    const int handBefore = count(players[0], ZoneNames::HAND);

    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], opt, ges), Response::RespContextError);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Opt"), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).size(), 1);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED).isEmpty());
}

TEST_F(CardEffectsTest, PartialResolveRunsSupportedPrefixWarnsAndCanBeUndone)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Draw Scry", ZoneNames::STACK);
    const int handBefore = count(players[0], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore + 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Draw Scry"), 1);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::CARD_RESOLVED).isEmpty());
    const auto partial = noticesOf(ges, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
    ASSERT_EQ(partial.size(), 1);
    EXPECT_EQ(partial.first().card_name(), "Test Draw Scry");
    EXPECT_TRUE(QString::fromStdString(partial.first().reason()).contains("Scry")) << partial.first().reason();

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Draw Scry"), 1);
}

TEST_F(CardEffectsTest, PartialResolveStopsAtFirstUnsupportedLink)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Draw Scry Gain", ZoneNames::STACK);
    const int handBefore = count(players[0], ZoneNames::HAND);
    const int lifeBefore = players[0]->getLifeTotal();

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore + 1);
    EXPECT_EQ(players[0]->getLifeTotal(), lifeBefore); // GainLife after Scry must not run
    const auto partial = noticesOf(ges, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
    ASSERT_EQ(partial.size(), 1);
    const QString reason = QString::fromStdString(partial.first().reason());
    EXPECT_TRUE(reason.contains("Scry")) << reason.toStdString();
    EXPECT_TRUE(reason.contains("GainLife")) << reason.toStdString();
}

TEST_F(CardEffectsTest, PartialResolveRefusesWhenSkippedTailHasTargets)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Draw Target Tail", ZoneNames::STACK);
    const int handBefore = count(players[0], ZoneNames::HAND);

    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Draw Target Tail"), 1);
    EXPECT_TRUE(refusalOf(ges).contains("takes targets")) << refusalOf(ges).toStdString();
}

TEST_F(CardEffectsTest, PartialResolveUsesSpellDescriptionInWarning)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Draw Scry Desc", ZoneNames::STACK);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    const auto partial = noticesOf(ges, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
    ASSERT_EQ(partial.size(), 1);
    EXPECT_EQ(partial.first().reason(), "finish by hand: Scry 2.");
}

TEST_F(CardEffectsTest, PartialResolveDoesNotPromptAfterUnsupportedFirstLink)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Scry Opt Draw", ZoneNames::STACK);

    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Scry Opt Draw"), 1);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED).isEmpty());
}

TEST_F(CardEffectsTest, EvendoStyleLandEntersTappedThroughZoneChangeEffect)
{
    startGame();
    Server_Card *land = put(players[0], "Test Evendo", ZoneNames::GRAVE);
    Server_Card *reanim = put(players[0], "Test Reanimate Land", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], reanim, land), Response::RespOk);

    game->clearTriggerEvents(); // the moves that set the game up
    GameCommand command;        // the whole command: enters replacements apply when the resolve is done
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(reanim->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    resolveFromUnder(players[0], command, ges);
    ASSERT_EQ(players[0]->processGameCommand(command, rc, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Evendo"), 0);
    Server_Card *onTable = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (c->getName() == "Test Evendo") {
            onTable = c;
            break;
        }
    }
    ASSERT_NE(onTable, nullptr);
    EXPECT_TRUE(onTable->getTapped());
}

TEST_F(CardEffectsTest, PartialResolveTargetedSpellExilesWarnsAndStillChecksTarget)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *plow = put(players[0], "Test Plow", ZoneNames::STACK);

    // Without an arrow, the supported targeted link still refuses cleanly.
    GameEventStorage missingArrowGes;
    EXPECT_EQ(resolve(players[0], plow, missingArrowGes), Response::RespContextError);
    EXPECT_TRUE(refusalOf(missingArrowGes).contains("draw an arrow"));
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);

    // With a legal arrow, exile runs, dynamic GainLife is warned, and Undo restores the bear.
    ASSERT_EQ(arrow(players[0], plow, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], plow, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Plow"), 1);
    const auto partial = noticesOf(ges, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
    ASSERT_EQ(partial.size(), 1);
    EXPECT_TRUE(QString::fromStdString(partial.first().reason()).contains("GainLife")) << partial.first().reason();

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Plow"), 1);
}

TEST_F(CardEffectsTest, PartialResolveWithUnsupportedStaticRunsSupportedEffectAndWarns)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *rollick = put(players[0], "Test Rollick", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], rollick, bear), Response::RespOk);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], rollick, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::EXILE, "Test Bear"), 1);
    const auto partial = noticesOf(ges, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED);
    ASSERT_EQ(partial.size(), 1);
    EXPECT_TRUE(QString::fromStdString(partial.first().reason()).contains("AlternativeCost"))
        << partial.first().reason();
}

TEST_F(CardEffectsTest, PureUnsupportedSpellWithCleanupStillRefuses)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Scry Only", ZoneNames::STACK);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Scry Only"), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).size(), 1);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED).isEmpty());
}

TEST_F(CardEffectsTest, CreatureDamageAndFollowupDrawFullyResolves)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Zap Draw", ZoneNames::STACK);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    const int handBefore = count(players[0], ZoneNames::HAND);

    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::HAND), handBefore + 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::CARD_RESOLVED).size(), 1);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::CARD_PARTIALLY_RESOLVED).isEmpty());
}

/// Offered triggers (docs/forge-rules.md, build order step 7): a card entering by a hand move leaves a token
/// on its controller's stack. Moves go through processGameCommand, as they do from a client, because that is
/// where the offers are made.
class OfferedTriggersTest : public CardEffectsTest
{
protected:
    static Response::ResponseCode run(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        ResponseContainer rc(0);
        resolveFromUnder(player, command, ges);
        return player->processGameCommand(command, rc, ges);
    }

    /// Moves @p cards (all in @p from's @p fromZone) to @p to's @p toZone as a client's Command_MoveCard would.
    static Response::ResponseCode move(Server_Player *mover,
                                       Server_Player *from,
                                       const char *fromZone,
                                       const QList<Server_Card *> &cards,
                                       Server_Player *to,
                                       const char *toZone,
                                       GameEventStorage &ges,
                                       int faceDown = -1)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(fromZone);
        for (const Server_Card *card : cards) {
            CardToMove *item = cmd->mutable_cards_to_move()->add_card();
            item->set_card_id(card->getId());
            if (faceDown >= 0) {
                item->set_face_down(faceDown != 0);
            }
        }
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        return run(mover, command, ges);
    }

    static Response::ResponseCode moveOne(Server_Player *mover,
                                          Server_Card *card,
                                          const char *fromZone,
                                          const char *toZone,
                                          GameEventStorage &ges,
                                          int faceDown = -1)
    {
        return move(mover, mover, fromZone, {card}, mover, toZone, ges, faceDown);
    }

    /// The cards called @p name in @p player's hand, drawn from the library first until there are @p n.
    static QList<Server_Card *> handCards(Server_Player *player, const QString &name, int n = 1)
    {
        auto inHand = [&] {
            QList<Server_Card *> found;
            for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
                if (card->getName() == name) {
                    found.append(card);
                }
            }
            return found;
        };
        while (inHand().size() < n) {
            const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
            int index = -1;
            for (int i = 0; i < deck.size() && index < 0; ++i) {
                index = deck[i]->getName() == name ? i : -1;
            }
            if (index < 0) {
                ADD_FAILURE() << "no " << name.toStdString() << " to draw";
                break;
            }
            CardToMove pull;
            pull.set_card_id(index); // a hidden zone addresses cards by position
            GameEventStorage ges;
            EXPECT_EQ(
                player->moveCard(ges, zone(player, ZoneNames::DECK), {&pull}, zone(player, ZoneNames::HAND), 0, 0),
                Response::RespOk);
        }
        return inHand();
    }

    static Server_Card *inHand(Server_Player *player, const QString &name)
    {
        const QList<Server_Card *> found = handCards(player, name);
        return found.isEmpty() ? nullptr : found.first();
    }

    /// The offers on @p player's stack.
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

    static int offerCount(Server_Player *player)
    {
        return offers(player).size();
    }

    /// G1a: triggers the offers on @p player's stack stand for (identical ones from one move share a token).
    static int memberCount(Server_Player *player)
    {
        int members = 0;
        for (const Server_Card *offer : offers(player)) {
            members += offer->getOfferCount();
        }
        return members;
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }

    /// Enters a hand card onto the battlefield by a move and returns the offers on the stack afterward.
    QList<Server_Card *> enter(const QString &name, GameEventStorage &ges, int faceDown = -1)
    {
        Server_Card *card = inHand(players[0], name);
        EXPECT_NE(card, nullptr);
        if (!card) {
            return {};
        }
        EXPECT_EQ(moveOne(players[0], card, ZoneNames::HAND, ZoneNames::TABLE, ges, faceDown), Response::RespOk);
        return offers(players[0]);
    }
};

TEST_F(OfferedTriggersTest, HandToBattlefieldOffersOneTokenAndRunsNothing)
{
    startGame();
    handCards(players[0], "Test Chime");
    const int handBefore = handSize(players[0]);
    GameEventStorage ges;
    const QList<Server_Card *> tokens = enter("Test Chime", ges);
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_EQ(tokens[0]->getName(), "Test Chime");
    EXPECT_TRUE(tokens[0]->getDestroyOnZoneChange());
    EXPECT_EQ(tokens[0]->getOfferedTrigger(), 0);
    ASSERT_NE(tokens[0]->getOfferedTriggerSource(), nullptr);
    EXPECT_EQ(tokens[0]->getOfferedTriggerSource()->getZone(), zone(players[0], ZoneNames::TABLE));
    EXPECT_EQ(handSize(players[0]), handBefore - 1) << "the offer did not draw";
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Chime"), 1);

    const auto notices = noticesOf(ges, Event_GameLogNotice::TRIGGER_OFFERED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].card_id(), tokens[0]->getId());
    EXPECT_EQ(notices[0].card_name(), "Test Chime");
}

/// Replacement S1: a card's own "enters tapped" and "doesn't untap" apply when it is moved onto the battlefield by
/// hand.
TEST_F(OfferedTriggersTest, TaplandEntersTappedOnAManualMove)
{
    startGame();
    GameEventStorage ges;
    enter("Test Tapland", ges);
    Server_Card *land = zone(players[0], ZoneNames::TABLE)->getCards().last();
    ASSERT_EQ(land->getName(), "Test Tapland");
    EXPECT_TRUE(land->getTapped());
    const auto notices = noticesOf(ges, Event_GameLogNotice::ENTERED_TAPPED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].card_id(), land->getId());
    EXPECT_EQ(notices[0].card_name(), "Test Tapland");
}

/// Webatrice #110: the back face of a double-faced land enters tapped when it is played as that face by hand.
TEST_F(OfferedTriggersTest, BackFaceLandEntersTappedWhenPlayedAsThatFace)
{
    startGame();
    Server_Card *card = inHand(players[0], "Test Spellside");
    ASSERT_NE(card, nullptr);
    GameEventStorage ges;
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_MoveCard::ext);
    cmd->set_start_player_id(players[0]->getPlayerId());
    cmd->set_start_zone(ZoneNames::HAND);
    CardToMove *item = cmd->mutable_cards_to_move()->add_card();
    item->set_card_id(card->getId());
    item->set_active_face("Test Landside");
    cmd->set_target_player_id(players[0]->getPlayerId());
    cmd->set_target_zone(ZoneNames::TABLE);
    cmd->set_x(0);
    cmd->set_y(0);
    ASSERT_EQ(run(players[0], command, ges), Response::RespOk);
    EXPECT_EQ(card->getActiveFace(), "Test Landside");
    EXPECT_TRUE(card->getTapped());
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::ENTERED_TAPPED).size(), 1);
}

/// PERM-RESOLVE: Resolve on a permanent spell puts it onto the battlefield as Play does, one undo unit.
TEST_F(OfferedTriggersTest, ResolveOnAPermanentSpellPutsItOnTheBattlefield)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    const int stackSlot = int(zone(players[0], ZoneNames::STACK)->getCards().indexOf(bear));
    GameEventStorage ges;
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(bear->getId());
    ASSERT_EQ(run(players[0], command, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::CARD_RESOLVED).size(), 1);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED).isEmpty());

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    ASSERT_EQ(count(players[0], ZoneNames::STACK, "Test Bear"), 1);
    EXPECT_EQ(int(zone(players[0], ZoneNames::STACK)
                      ->getCards()
                      .indexOf(zone(players[0], ZoneNames::STACK)->getCards().last())),
              stackSlot);
}

TEST_F(OfferedTriggersTest, ResolvedPermanentSpellEntersTapped)
{
    startGame();
    Server_Card *land = put(players[0], "Test Tapland", ZoneNames::STACK);
    GameEventStorage ges;
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(land->getId());
    ASSERT_EQ(run(players[0], command, ges), Response::RespOk);
    Server_Card *onTable = zone(players[0], ZoneNames::TABLE)->getCards().last();
    ASSERT_EQ(onTable->getName(), "Test Tapland");
    EXPECT_TRUE(onTable->getTapped());
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::ENTERED_TAPPED).size(), 1);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Tapland"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Tapland"), 1);
}

TEST_F(OfferedTriggersTest, ResolvedPermanentSpellOffersItsEntersTriggerAndUndoWithdrawsIt)
{
    startGame();
    Server_Card *chime = put(players[0], "Test Chime", ZoneNames::STACK);
    GameEventStorage ges;
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(chime->getId());
    ASSERT_EQ(run(players[0], command, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Chime"), 1);
    ASSERT_EQ(offers(players[0]).size(), 1);
    EXPECT_EQ(offers(players[0]).first()->getName(), "Test Chime");

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(offers(players[0]).size(), 0);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Chime"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Chime"), 1);
}

TEST_F(OfferedTriggersTest, ResolveOnAPermanentSpellWithAutomationOffStaysRefused)
{
    startGame(false);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::STACK);
    GameEventStorage ges;
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(bear->getId());
    EXPECT_EQ(run(players[0], command, ges), Response::RespFunctionNotAllowed);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Bear"), 1);
}

TEST_F(OfferedTriggersTest, PlainLandStaysUntapped)
{
    startGame();
    GameEventStorage ges;
    enter("Test Mire", ges);
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().last()->getTapped());
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::ENTERED_TAPPED).isEmpty());
}

TEST_F(OfferedTriggersTest, RevealLandPromptsRevealOrEntersTapped)
{
    startGame();
    ResponseContainer rc(0);
    Server_Card *island = inHand(players[0], "Island");
    ASSERT_NE(island, nullptr);
    // Only the matching hand card is offered, plus "Enter tapped".
    GameEventStorage ges;
    enter("Test Revealland", ges);
    Server_Card *land = zone(players[0], ZoneNames::TABLE)->getCards().last();
    ASSERT_EQ(land->getName(), "Test Revealland");
    EXPECT_FALSE(land->getTapped()) << "waiting on the reveal prompt";
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(game->getPendingResolve()->enterTapUnlessReveal);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    const QList<PromptOption> options = game->getPendingResolve()->spec.options;
    ASSERT_GE(options.size(), 2);
    for (int i = 0; i + 1 < options.size(); ++i) {
        EXPECT_TRUE(options[i].label.endsWith("Island")) << options[i].label.toStdString();
    }
    EXPECT_EQ(options.last().key, "decline");
    {
        Command_PromptResponse resp;
        resp.set_prompt_id(game->getPendingResolve()->promptId);
        resp.add_option(0);
        GameEventStorage ansGes;
        ASSERT_EQ(players[0]->cmdPromptResponse(resp, rc, ansGes), Response::RespOk);
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        EXPECT_FALSE(land->getTapped());
        bool revealed = false;
        for (const auto *item : ansGes.getGameEventList()) {
            revealed = revealed || item->getGameEvent().HasExtension(Event_RevealCards::ext);
        }
        EXPECT_TRUE(revealed);
    }

    // Re-enter and decline: enters tapped.
    {
        CardToMove m;
        m.set_card_id(land->getId());
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&m}, zone(players[0], ZoneNames::HAND),
                                       0, 0),
                  Response::RespOk);
    }
    GameEventStorage ges2;
    enter("Test Revealland", ges2);
    land = zone(players[0], ZoneNames::TABLE)->getCards().last();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    {
        Command_PromptResponse resp;
        resp.set_prompt_id(game->getPendingResolve()->promptId);
        resp.add_option(game->getPendingResolve()->spec.options.size() - 1);
        GameEventStorage ansGes;
        ASSERT_EQ(players[0]->cmdPromptResponse(resp, rc, ansGes), Response::RespOk);
        EXPECT_TRUE(land->getTapped());
        EXPECT_EQ(noticesOf(ansGes, Event_GameLogNotice::ENTERED_TAPPED).size(), 1);
    }

    // No Island in hand: enters tapped without a prompt.
    {
        CardToMove m;
        m.set_card_id(land->getId());
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&m}, zone(players[0], ZoneNames::HAND),
                                       0, 0),
                  Response::RespOk);
    }
    for (Server_Card *card : zone(players[0], ZoneNames::HAND)->getCards()) {
        if (card->getName() == "Island") {
            GameEventStorage moveGes;
            ASSERT_EQ(moveOne(players[0], card, ZoneNames::HAND, ZoneNames::GRAVE, moveGes), Response::RespOk);
        }
    }
    GameEventStorage ges3;
    enter("Test Revealland", ges3);
    land = zone(players[0], ZoneNames::TABLE)->getCards().last();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(land->getTapped());
    EXPECT_EQ(noticesOf(ges3, Event_GameLogNotice::ENTERED_TAPPED).size(), 1);
}

TEST_F(OfferedTriggersTest, RevealLandDoesNothingWithAutomationOff)
{
    startGame(false);
    inHand(players[0], "Island");
    GameEventStorage ges;
    enter("Test Revealland", ges);
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().last()->getTapped());
    EXPECT_EQ(game->getPendingResolve(), nullptr);
}

TEST_F(OfferedTriggersTest, ConditionalPresentLandsEvaluatePreEtbBoard)
{
    startGame();
    GameEventStorage ges;
    // Checkland (Island/Swamp): with 0 Islands or Swamps it enters tapped; after an Island enters, a second enters
    // untapped.
    enter("Test Islandcheck", ges);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().last()->getTapped());

    // Slowland (`Land.YouCtrl | LT2`): 1 other land on table (< 2) -> enters tapped.
    enter("Test Checkland", ges);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().last()->getTapped());

    // Fastland (`Land.YouCtrl | GT2`): 2 other lands on table (not > 2) -> enters untapped.
    enter("Test Fastland", ges);
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().last()->getTapped());

    // Add a 4th land (Island) -> now 3 other lands before Island, and afterwards checkland sees Island.
    enter("Island", ges);
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().last()->getTapped());
}

TEST_F(OfferedTriggersTest, CrowdlandAndLowestLifeLandsEvaluatePlayers)
{
    startGame();
    GameEventStorage ges;
    // 3-player game = 2 opponents: Crowdland (LT2) enters untapped.
    enter("Test Crowdland", ges);
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().last()->getTapped());

    // Lowest life is 40 (> 13): Lifeland (GT13) enters tapped.
    enter("Test Lifeland", ges);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().last()->getTapped());

    // Drop an opponent's life to 13 and have player 2 concede -> 1 opponent left and lowest life 13.
    players[1]->changeLife(-27, ges);
    players[2]->setConceded(true);

    // Move Crowdland and Lifeland back and re-enter them to verify flipped outcomes.
    Server_Card *crowd = nullptr;
    Server_Card *lifeLand = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (c->getName() == QLatin1String("Test Crowdland")) {
            crowd = c;
        } else if (c->getName() == QLatin1String("Test Lifeland")) {
            lifeLand = c;
        }
    }
    ASSERT_NE(crowd, nullptr);
    ASSERT_NE(lifeLand, nullptr);
    {
        CardToMove m;
        m.set_card_id(crowd->getId());
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&m}, zone(players[0], ZoneNames::HAND),
                                       0, 0),
                  Response::RespOk);
    }
    {
        CardToMove m;
        m.set_card_id(lifeLand->getId());
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&m}, zone(players[0], ZoneNames::HAND),
                                       0, 0),
                  Response::RespOk);
    }
    GameEventStorage ges2;
    enter("Test Crowdland", ges2);
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().last()->getTapped()) << "only 1 live opponent left";
    enter("Test Lifeland", ges2);
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().last()->getTapped()) << "lowest life is 13";
}

TEST_F(OfferedTriggersTest, ShocklandPromptsUnlessPayLifeAndSupportsPayDeclineUndoAndLowLife)
{
    startGame();
    ResponseContainer rc(0);
    GameEventStorage ges;
    enter("Test Shockland", ges);
    Server_Card *shock = zone(players[0], ZoneNames::TABLE)->getCards().last();
    ASSERT_EQ(shock->getName(), "Test Shockland");
    EXPECT_FALSE(shock->getTapped()) << "waiting on UNLESS_PAY prompt";
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::UnlessPay);
    const int promptId = game->getPendingResolve()->promptId;

    // Answer "pay" (option 0): deducts 2 life, stays untapped, and Undo Resolve refunds the 2 life.
    {
        Command_PromptResponse resp;
        resp.set_prompt_id(promptId);
        resp.add_option(0);
        GameEventStorage ansGes;
        ASSERT_EQ(players[0]->cmdPromptResponse(resp, rc, ansGes), Response::RespOk);
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        EXPECT_FALSE(shock->getTapped());
        EXPECT_EQ(players[0]->getLifeTotal(), 38);
    }
    {
        Command_UndoResolve undo;
        GameEventStorage undoGes;
        ASSERT_EQ(players[0]->cmdUndoResolve(undo, rc, undoGes), Response::RespOk);
        EXPECT_EQ(players[0]->getLifeTotal(), 40);
    }

    // Bounce back to hand and re-enter: answer "decline" (option 1) -> enters tapped, life unchanged.
    {
        CardToMove m;
        m.set_card_id(shock->getId());
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&m}, zone(players[0], ZoneNames::HAND),
                                       0, 0),
                  Response::RespOk);
    }
    GameEventStorage ges2;
    enter("Test Shockland", ges2);
    shock = zone(players[0], ZoneNames::TABLE)->getCards().last();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    {
        Command_PromptResponse resp;
        resp.set_prompt_id(game->getPendingResolve()->promptId);
        resp.add_option(1);
        GameEventStorage ansGes;
        ASSERT_EQ(players[0]->cmdPromptResponse(resp, rc, ansGes), Response::RespOk);
        EXPECT_TRUE(shock->getTapped());
        EXPECT_EQ(players[0]->getLifeTotal(), 40);
        EXPECT_EQ(noticesOf(ansGes, Event_GameLogNotice::ENTERED_TAPPED).size(), 1);
    }

    // At 1 life (< 2), cannot pay 2 life: enters tapped immediately without opening a prompt.
    players[0]->changeLife(-39, ges);
    ASSERT_EQ(players[0]->getLifeTotal(), 1);
    {
        CardToMove m;
        m.set_card_id(shock->getId());
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::TABLE), {&m}, zone(players[0], ZoneNames::HAND),
                                       0, 0),
                  Response::RespOk);
    }
    GameEventStorage ges3;
    enter("Test Shockland", ges3);
    shock = zone(players[0], ZoneNames::TABLE)->getCards().last();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_TRUE(shock->getTapped());
    EXPECT_EQ(noticesOf(ges3, Event_GameLogNotice::ENTERED_TAPPED).size(), 1);
}

TEST_F(OfferedTriggersTest, NoReplacementWithoutTheFlag)
{
    startGame(false);
    GameEventStorage ges;
    enter("Test Tapland", ges);
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().last()->getTapped());
}

TEST_F(OfferedTriggersTest, EntersTappedHappensBeforeTheTriggerIsOffered)
{
    startGame();
    GameEventStorage ges;
    const QList<Server_Card *> tokens = enter("Test Tapchime", ges);
    ASSERT_EQ(tokens.size(), 1);
    ASSERT_NE(tokens[0]->getOfferedTriggerSource(), nullptr);
    EXPECT_TRUE(tokens[0]->getOfferedTriggerSource()->getTapped());
    int tappedAt = -1, offeredAt = -1, i = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_GameLogNotice::ext)) {
            const auto type = event.GetExtension(Event_GameLogNotice::ext).notice_type();
            tappedAt = type == Event_GameLogNotice::ENTERED_TAPPED ? i : tappedAt;
            offeredAt = type == Event_GameLogNotice::TRIGGER_OFFERED ? i : offeredAt;
        }
        ++i;
    }
    EXPECT_GE(tappedAt, 0);
    EXPECT_GT(offeredAt, tappedAt);
}

TEST_F(OfferedTriggersTest, DoesntUntapIsSetWhenTheCardEnters)
{
    startGame();
    GameEventStorage ges;
    enter("Test Sloth", ges);
    Server_Card *sloth = zone(players[0], ZoneNames::TABLE)->getCards().last();
    ASSERT_EQ(sloth->getName(), "Test Sloth");
    EXPECT_TRUE(sloth->getDoesntUntap());
    EXPECT_FALSE(sloth->getTapped());
}

TEST_F(OfferedTriggersTest, StackAndGraveyardEntriesOfferToo)
{
    startGame();
    Server_Card *fromStack = put(players[0], "Test Chime", ZoneNames::STACK);
    GameEventStorage ges;
    ASSERT_EQ(moveOne(players[0], fromStack, ZoneNames::STACK, ZoneNames::TABLE, ges), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 1);

    Server_Card *fromGrave = put(players[0], "Test Chime", ZoneNames::GRAVE);
    GameEventStorage ges2;
    ASSERT_EQ(moveOne(players[0], fromGrave, ZoneNames::GRAVE, ZoneNames::TABLE, ges2), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 2);
}

TEST_F(OfferedTriggersTest, ResolvingDrawsDestroysTheTokenAndSaysResolved)
{
    startGame();
    GameEventStorage ges;
    const QList<Server_Card *> tokens = enter("Test Chime", ges);
    ASSERT_EQ(tokens.size(), 1);
    const int handBefore = handSize(players[0]);

    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], tokens[0], resolveGes), Response::RespOk) << refusalOf(resolveGes).toStdString();
    EXPECT_EQ(handSize(players[0]), handBefore + 1);
    EXPECT_EQ(offerCount(players[0]), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Chime"), 0) << "the token does not reach the graveyard";
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Chime"), 1);
    EXPECT_EQ(noticesOf(resolveGes, Event_GameLogNotice::CARD_RESOLVED).size(), 1);
}

TEST_F(OfferedTriggersTest, TargetedTriggerWithNoArrowAsksAndCancelDeclinesIt)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    const QList<Server_Card *> tokens = enter("Test Reaper", ges);
    ASSERT_EQ(tokens.size(), 1);
    GameEventStorage noArrow;
    ASSERT_EQ(resolve(players[0], tokens[0], noArrow), Response::RespOk);
    EXPECT_EQ(requestOf(noArrow).prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1) << "nothing happens before the answer";
    EXPECT_EQ(offerCount(players[0]), 1);
    Command_PromptResponse cancel;
    cancel.set_prompt_id(requestOf(noArrow).prompt().prompt_id());
    cancel.set_cancel(true);
    GameEventStorage cancelled;
    ResponseContainer crc(0);
    ASSERT_EQ(players[0]->cmdPromptResponse(cancel, crc, cancelled), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0) << "cancelling declines the trigger";
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(OfferedTriggersTest, TriggeredAbilityReadsGrantedKeywordsOfItsSourcePermanent)
{
    startGame();
    put(players[0], "Test Venom", ZoneNames::TABLE);
    Server_Card *titan = put(players[1], "Test Titan", ZoneNames::TABLE);
    handCards(players[0], "Test Stinger");
    GameEventStorage enterGes;
    const QList<Server_Card *> tokens = enter("Test Stinger", enterGes);
    ASSERT_EQ(tokens.size(), 1);
    ASSERT_EQ(arrow(players[0], tokens[0], titan), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], tokens[0], ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 41) << "the Stinger's granted Lifelink gained 1 life";
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Titan"), 1)
        << "the Stinger's granted Deathtouch made 1 damage lethal";
}

TEST_F(OfferedTriggersTest, TriggeredAbilityWhoseSourceLeftKeepsItsGrantedKeywords)
{
    startGame();
    put(players[0], "Test Venom", ZoneNames::TABLE);
    Server_Card *titan = put(players[1], "Test Titan", ZoneNames::TABLE);
    handCards(players[0], "Test Stinger");
    GameEventStorage enterGes;
    const QList<Server_Card *> tokens = enter("Test Stinger", enterGes);
    ASSERT_EQ(tokens.size(), 1);
    Server_Card *stinger = tokens[0]->getOfferedTriggerSource();
    ASSERT_NE(stinger, nullptr);
    ASSERT_EQ(arrow(players[0], tokens[0], titan), Response::RespOk);
    // Destroy the trigger's source while the trigger is still on the stack.
    GameEventStorage killGes;
    ASSERT_EQ(moveOne(players[0], stinger, ZoneNames::TABLE, ZoneNames::GRAVE, killGes), Response::RespOk);
    ASSERT_EQ(count(players[0], ZoneNames::GRAVE, "Test Stinger"), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], tokens[0], ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 41) << "the departed Stinger still had the Venom's granted Lifelink";
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Titan"), 1)
        << "the departed Stinger's granted Deathtouch made 1 damage lethal";
}

TEST_F(OfferedTriggersTest, DamageDoneEventFromATriggerWhoseSourceLeftNamesTheDepartedCard)
{
    startGame();
    put(players[0], "Test Courage", ZoneNames::TABLE);
    handCards(players[0], "Test Brigand");
    GameEventStorage enterGes;
    const QList<Server_Card *> tokens = enter("Test Brigand", enterGes);
    ASSERT_EQ(tokens.size(), 1);
    Server_Card *brigand = tokens[0]->getOfferedTriggerSource();
    ASSERT_NE(brigand, nullptr);
    ASSERT_EQ(arrow(players[0], tokens[0], players[1]), Response::RespOk);
    // Destroy the trigger's source while the trigger is still on the stack.
    GameEventStorage killGes;
    ASSERT_EQ(moveOne(players[0], brigand, ZoneNames::TABLE, ZoneNames::GRAVE, killGes), Response::RespOk);
    ASSERT_EQ(count(players[0], ZoneNames::GRAVE, "Test Brigand"), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], tokens[0], ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[1]), 39);
    const QList<Server_Card *> damageOffers = offers(players[0]);
    ASSERT_EQ(damageOffers.size(), 1) << "the departed Brigand is still the source of the damage event";
    EXPECT_EQ(damageOffers[0]->getName(), "Test Courage");
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], damageOffers[0], resolveGes), Response::RespOk)
        << refusalOf(resolveGes).toStdString();
    EXPECT_EQ(life(players[0]), 41) << "the Courage trigger resolved for the departed Brigand's damage";
}

TEST_F(OfferedTriggersTest, LifelinkDamageAllGainsLifeOnceForTheDamageEvent)
{
    startGame();
    put(players[0], "Test Life Watcher", ZoneNames::TABLE);
    for (const char *name : {"Test Bear", "Test Bear", "Test Golem", "Test Titan"}) {
        ASSERT_NE(put(players[1], name, ZoneNames::TABLE), nullptr);
    }
    Server_Card *spell = put(players[0], "Test Leech Sweep", ZoneNames::STACK);
    GameEventStorage ges;
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    ASSERT_EQ(run(players[0], command, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(life(players[0]), 48) << "4 creatures took 2 damage with Lifelink";
    int offered = 0;
    for (const Server_Card *offer : offers(players[0])) {
        offered += offer->getOfferCount();
    }
    EXPECT_EQ(offered, 1) << "one life gain event offers one LifeGained trigger, not one per creature";
}

TEST_F(OfferedTriggersTest, TargetedTriggerNeedsAnArrowFromTheToken)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    const QList<Server_Card *> tokens = enter("Test Reaper", ges);
    ASSERT_EQ(tokens.size(), 1);

    // The source itself is not a legal target of Creature.Other.
    Server_Card *source = tokens[0]->getOfferedTriggerSource();
    ASSERT_EQ(arrow(players[0], tokens[0], source), Response::RespOk);
    GameEventStorage atSource;
    EXPECT_EQ(resolve(players[0], tokens[0], atSource), Response::RespContextError);
    EXPECT_TRUE(refusalOf(atSource).contains("not a legal target")) << refusalOf(atSource).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Reaper"), 1);

    // Drawing a new arrow replaces nothing, so clear the old one first.
    for (Server_Arrow *a : players[0]->getArrows().values()) {
        players[0]->deleteArrow(a->getId());
    }
    ASSERT_EQ(arrow(players[0], tokens[0], bear), Response::RespOk);
    GameEventStorage ok;
    ASSERT_EQ(resolve(players[0], tokens[0], ok), Response::RespOk) << refusalOf(ok).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Reaper"), 1);
    EXPECT_EQ(offerCount(players[0]), 0);
}

TEST_F(OfferedTriggersTest, MovingTheTokenAnywhereDestroysItAndRunsNothing)
{
    startGame();
    // Moving an offer token away (grave, hand, exile) declines it and runs nothing.
    // Playing a single offer token onto the battlefield resolves it instead (AERID-LIVE, webatrice #120) without
    // creating a permanent.
    for (const char *to : {ZoneNames::TABLE, ZoneNames::GRAVE, ZoneNames::HAND, ZoneNames::EXILE}) {
        GameEventStorage ges;
        const QList<Server_Card *> tokens = enter("Test Chime", ges);
        ASSERT_EQ(tokens.size(), 1) << to;
        const int handBefore = handSize(players[0]);
        const int tableBefore = count(players[0], ZoneNames::TABLE);
        GameEventStorage moveGes;
        ASSERT_EQ(moveOne(players[0], tokens[0], ZoneNames::STACK, to, moveGes), Response::RespOk) << to;
        EXPECT_EQ(offerCount(players[0]), 0) << to;
        EXPECT_EQ(count(players[0], ZoneNames::STACK), 0) << to;
        EXPECT_EQ(count(players[0], ZoneNames::TABLE), tableBefore) << "no permanent appeared: " << to;
        const bool playedToTable = qstrcmp(to, ZoneNames::TABLE) == 0;
        EXPECT_EQ(handSize(players[0]), playedToTable ? handBefore + 1 : handBefore)
            << (playedToTable ? "resolved: " : "nothing ran: ") << to;
        EXPECT_TRUE(noticesOf(moveGes, Event_GameLogNotice::TRIGGER_OFFERED).isEmpty()) << to;
        // Take the chime off the battlefield so the next round enters it again.
        Server_Card *chime = zone(players[0], ZoneNames::TABLE)->getCards().last();
        CardToMove away;
        away.set_card_id(chime->getId());
        GameEventStorage awayGes;
        players[0]->moveCard(awayGes, zone(players[0], ZoneNames::TABLE), {&away}, zone(players[0], ZoneNames::HAND), 0,
                             0);
    }
}

TEST_F(OfferedTriggersTest, NoOfferWithoutTheFlag)
{
    startGame(false);
    GameEventStorage ges;
    EXPECT_TRUE(enter("Test Chime", ges).isEmpty());
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::TRIGGER_OFFERED).isEmpty());
}

TEST_F(OfferedTriggersTest, NoOfferWithoutACardsfolder)
{
    startGame();
    server.hasLibrary = false;
    GameEventStorage ges;
    EXPECT_TRUE(enter("Test Chime", ges).isEmpty());
}

TEST_F(OfferedTriggersTest, NoOfferForFaceDownEntriesOrALaterFlip)
{
    startGame();
    GameEventStorage ges;
    EXPECT_TRUE(enter("Test Chime", ges, 1).isEmpty());

    Server_Card *down = zone(players[0], ZoneNames::TABLE)->getCards().last();
    ASSERT_TRUE(down->getFaceDown());
    GameCommand command;
    auto *flip = command.MutableExtension(Command_FlipCard::ext);
    flip->set_zone(ZoneNames::TABLE);
    flip->set_card_id(down->getId());
    flip->set_face_down(false);
    GameEventStorage flipGes;
    ASSERT_EQ(run(players[0], command, flipGes), Response::RespOk);
    EXPECT_FALSE(down->getFaceDown());
    EXPECT_EQ(offerCount(players[0]), 0);
}

TEST_F(OfferedTriggersTest, NoOfferForTokensOrTableToTableMoves)
{
    startGame();
    // A token that moves from the stack to the battlefield.
    Command_CreateToken create;
    create.set_zone(ZoneNames::STACK);
    create.set_card_name("Test Chime");
    create.set_destroy_on_zone_change(true);
    ResponseContainer rc(0);
    GameEventStorage createGes;
    ASSERT_EQ(players[0]->cmdCreateToken(create, rc, createGes), Response::RespOk);
    Server_Card *token = zone(players[0], ZoneNames::STACK)->getCards().last();
    GameEventStorage ges;
    ASSERT_EQ(moveOne(players[0], token, ZoneNames::STACK, ZoneNames::TABLE, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Chime"), 1);
    EXPECT_EQ(offerCount(players[0]), 0);

    // A permanent already on the battlefield, moved from your battlefield to another player's and back.
    Server_Card *chime = put(players[0], "Test Chime", ZoneNames::TABLE);
    ASSERT_NE(chime, nullptr);
    GameEventStorage ges2;
    ASSERT_EQ(moveOne(players[0], chime, ZoneNames::TABLE, ZoneNames::TABLE, ges2), Response::RespOk);
    GameEventStorage ges3;
    ASSERT_EQ(move(players[0], players[0], ZoneNames::TABLE, {chime}, players[1], ZoneNames::TABLE, ges3),
              Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0);
    EXPECT_EQ(offerCount(players[1]), 0);
}

TEST_F(OfferedTriggersTest, NoOfferWhenACardIsPutOnAnotherPlayersBattlefield)
{
    startGame();
    Server_Card *chime = inHand(players[0], "Test Chime");
    GameEventStorage ges;
    ASSERT_EQ(move(players[0], players[0], ZoneNames::HAND, {chime}, players[1], ZoneNames::TABLE, ges),
              Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Chime"), 1);
    EXPECT_EQ(offerCount(players[0]), 0);
    EXPECT_EQ(offerCount(players[1]), 0);
}

TEST_F(OfferedTriggersTest, NoOfferForUnscriptedUnsupportedVetoedOrSplitCards)
{
    startGame();
    for (const char *name : {"Mystery Card", "Test Cobbler", "Test Shrouded", "Test Flame // Test Gale", "Test Bear"}) {
        GameEventStorage ges;
        EXPECT_TRUE(enter(name, ges).isEmpty()) << name;
        EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::TRIGGER_OFFERED).isEmpty()) << name;
    }
}

TEST_F(OfferedTriggersTest, TwoTriggersOnOneCardAndTwoCardsInOneMoveGetAnOfferEach)
{
    startGame();
    GameEventStorage ges;
    const QList<Server_Card *> twin = enter("Test Twin", ges);
    ASSERT_EQ(twin.size(), 2);
    EXPECT_EQ(twin[0]->getOfferedTrigger(), 0);
    EXPECT_EQ(twin[1]->getOfferedTrigger(), 1);
    EXPECT_EQ(twin[0]->getOfferedTriggerSource(), twin[1]->getOfferedTriggerSource());
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::TRIGGER_OFFERED).size(), 2);

    // The second one is a GainLife, resolved on its own.
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], twin[1], resolveGes), Response::RespOk) << refusalOf(resolveGes).toStdString();
    EXPECT_EQ(life(players[0]), 42);
    EXPECT_EQ(offerCount(players[0]), 1);

    // Two chimes in one move.
    const QList<Server_Card *> chimes = handCards(players[0], "Test Chime", 2);
    ASSERT_EQ(chimes.size(), 2);
    GameEventStorage ges2;
    ASSERT_EQ(move(players[0], players[0], ZoneNames::HAND, chimes, players[0], ZoneNames::TABLE, ges2),
              Response::RespOk);
    // G1a: the two chimes' identical triggers share one offer token that stands for both (one member per resolve).
    ASSERT_EQ(offerCount(players[0]), 2) << "the twin's leftover, and one grouped token for the chimes";
    EXPECT_EQ(memberCount(players[0]), 3) << "one left from the twin, one per chime";
    const auto notices = noticesOf(ges2, Event_GameLogNotice::TRIGGER_OFFERED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 2) << "the notice carries the group's size";
}

TEST_F(OfferedTriggersTest, ResolvesAndUndosThatMoveCardsNeverOffer)
{
    startGame();
    Server_Card *chime = put(players[0], "Test Chime", ZoneNames::TABLE);
    ASSERT_NE(chime, nullptr);
    Server_Card *purge = put(players[0], "Test Purge", ZoneNames::STACK);

    GameCommand resolveCmd;
    resolveCmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(purge->getId());
    GameEventStorage resolveGes;
    ASSERT_EQ(run(players[0], resolveCmd, resolveGes), Response::RespOk) << refusalOf(resolveGes).toStdString();
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Test Chime"), 0);

    GameCommand undoCmd;
    undoCmd.MutableExtension(Command_UndoResolve::ext);
    GameEventStorage undoGes;
    ASSERT_EQ(run(players[0], undoCmd, undoGes), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Chime"), 1);
    EXPECT_EQ(offerCount(players[0]), 0);
    EXPECT_TRUE(noticesOf(undoGes, Event_GameLogNotice::TRIGGER_OFFERED).isEmpty());
}

TEST_F(OfferedTriggersTest, UndoingAResolvedTriggerBringsTheTokenBack)
{
    startGame();
    GameEventStorage ges;
    const QList<Server_Card *> tokens = enter("Test Chime", ges);
    ASSERT_EQ(tokens.size(), 1);
    const int handBefore = handSize(players[0]);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], tokens[0], resolveGes), Response::RespOk);
    ASSERT_EQ(handSize(players[0]), handBefore + 1);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), handBefore);
    const QList<Server_Card *> back = offers(players[0]);
    ASSERT_EQ(back.size(), 1);
    EXPECT_EQ(back[0]->getOfferedTrigger(), 0);
    ASSERT_NE(back[0]->getOfferedTriggerSource(), nullptr);
    EXPECT_EQ(back[0]->getOfferedTriggerSource()->getName(), "Test Chime");

    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], back[0], again), Response::RespOk) << refusalOf(again).toStdString();
    EXPECT_EQ(handSize(players[0]), handBefore + 1);
}

TEST_F(OfferedTriggersTest, TokenIsNotCountedByAWipeAndSurvivesTheSourceLeaving)
{
    startGame();
    GameEventStorage ges;
    const QList<Server_Card *> tokens = enter("Test Chime", ges);
    ASSERT_EQ(tokens.size(), 1);

    // A wipe destroys the source but never sees the token on the stack.
    Server_Card *purge = put(players[1], "Test Purge", ZoneNames::STACK);
    GameEventStorage purgeGes;
    ASSERT_EQ(resolve(players[1], purge, purgeGes), Response::RespOk) << refusalOf(purgeGes).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Chime"), 0);
    EXPECT_EQ(offerCount(players[0]), 1);
    ASSERT_NE(tokens[0]->getOfferedTriggerSource(), nullptr);
    EXPECT_EQ(tokens[0]->getOfferedTriggerSource()->getZone(), zone(players[0], ZoneNames::GRAVE));
    EXPECT_EQ(offerCount(players[1]), 0);

    const int handBefore = handSize(players[0]);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], tokens[0], resolveGes), Response::RespOk) << refusalOf(resolveGes).toStdString();
    EXPECT_EQ(handSize(players[0]), handBefore + 1) << "the trigger resolves without its source";
}

/// A creature with thirty dies triggers, to run into the flood caps.
static std::string swarmlingScript()
{
    std::string text = "Name:Test Swarmling\nManaCost:B\nTypes:Creature Insect\nPT:1/1\n";
    for (int i = 0; i < 30; ++i) {
        text += "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | "
                "Execute$ TrigDraw\n";
    }
    return text + "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n";
}

/// Self dies triggers (trigger-types slice 1). Has its own scripts and deck so the shared fixture stays as it was.
class DiesTriggersTest : public OfferedTriggersTest
{
protected:
    std::string swarmling = swarmlingScript();

    void SetUp() override
    {
        OfferedTriggersTest::SetUp();
        server.library.addScript("dirge",
                                 "Name:Test Dirge\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\n"
                                 "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                                 "ValidCard$ Card.Self | Execute$ TrigDraw | TriggerDescription$ When this dies, "
                                 "draw a card.\nSVar:TrigDraw:DB$ Draw | NumCards$ 1\n");
        server.library.addScript("swarmling", QString::fromStdString(swarmling));
        // Leaves-the-battlefield triggers (Destination$ Any, or a list of zones).
        server.library.addScript("leaver",
                                 "Name:Test Leaver\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\n"
                                 "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | "
                                 "ValidCard$ Card.Self | Execute$ TrigDraw | TriggerDescription$ When this leaves "
                                 "the battlefield, draw a card.\nSVar:TrigDraw:DB$ Draw | NumCards$ 1\n");
        server.library.addScript("exiler",
                                 "Name:Test Exiler\nManaCost:1 B\nTypes:Creature Zombie\nPT:1/1\n"
                                 "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Exile,Hand | "
                                 "ValidCard$ Card.Self | Execute$ TrigDraw | TriggerDescription$ When this is "
                                 "exiled or returned, draw a card.\nSVar:TrigDraw:DB$ Draw | NumCards$ 1\n");
        server.library.addScript("sentry",
                                 "Name:Test Sentry\nManaCost:B\nTypes:Creature Vampire\nPT:0/1\n"
                                 "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Any | "
                                 "ValidCard$ Creature.Other+YouCtrl | TriggerZones$ Battlefield | Execute$ TrigDraw | "
                                 "TriggerDescription$ Whenever another creature you control leaves, draw.\n"
                                 "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n");
        // Watchers (trigger-types slice 2).
        server.library.addScript("artist",
                                 "Name:Test Artist\nManaCost:B\nTypes:Creature Vampire\nPT:0/1\n"
                                 "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | "
                                 "ValidCard$ Creature.Other | TriggerZones$ Battlefield | Execute$ TrigDraw | "
                                 "TriggerDescription$ Whenever another creature dies, draw a card.\n"
                                 "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n");
        server.library.addScript("herald", "Name:Test Herald\nManaCost:W\nTypes:Creature Human\nPT:1/1\n"
                                           "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | "
                                           "ValidCard$ Creature.Other+YouCtrl | TriggerZones$ Battlefield | "
                                           "Execute$ TrigDraw\nSVar:TrigDraw:DB$ Draw | NumCards$ 1\n");
    }

    /// Like startGame, with two Test Dirge and two Test Swarmling added to the shared deck.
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
        ResponseContainer rc(0);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        DeckList deck;
        deck.loadFromString_Native(QString::fromStdString(makeDeck()));
        for (const char *name : {"Test Dirge", "Test Dirge", "Test Swarmling", "Test Swarmling", "Test Artist",
                                 "Test Artist", "Test Herald", "Test Leaver", "Test Leaver", "Test Leaver",
                                 "Test Leaver", "Test Exiler", "Test Exiler", "Test Sentry"}) {
            deck.addCard(name, "main");
        }
        const std::string deckText = deck.writeToString_Native().toStdString();
        for (int i = 0; i < 3; ++i) {
            players[i] = qobject_cast<Server_Player *>(all.value(i));
            ASSERT_NE(players[i], nullptr);
            Command_DeckSelect cmd;
            cmd.set_deck(deckText);
            GameEventStorage ges;
            ASSERT_EQ(players[i]->cmdDeckSelect(cmd, rc, ges), Response::RespOk);
            players[i]->setReadyStart(true);
        }
        QMetaObject::invokeMethod(game, "doStartGameIfReady", Qt::DirectConnection, Q_ARG(bool, false));
        ASSERT_TRUE(game->getGameStarted());
        keepAllOpeningHands(game);
    }

    /// Puts a Test Dirge on @p player's battlefield; it was not moved there by a gated command, so no offer yet.
    Server_Card *dirgeOnTable(Server_Player *player)
    {
        Server_Card *card = put(player, "Test Dirge", ZoneNames::TABLE);
        EXPECT_NE(card, nullptr);
        return card;
    }
};

TEST_F(DiesTriggersTest, ManualMoveToTheGraveyardOffersOnTheControllersStack)
{
    startGame();
    Server_Card *dirge = dirgeOnTable(players[0]);
    const int handBefore = handSize(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(moveOne(players[0], dirge, ZoneNames::TABLE, ZoneNames::GRAVE, ges), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_EQ(tokens[0]->getName(), "Test Dirge");
    EXPECT_EQ(tokens[0]->getOfferedTrigger(), 0);
    EXPECT_EQ(tokens[0]->getOfferedTriggerSource(), dirge) << "the offer records the card that left the battlefield";
    EXPECT_EQ(dirge->getZone()->getName(), QString(ZoneNames::GRAVE));
    EXPECT_EQ(handSize(players[0]), handBefore) << "the offer did not draw";
    const auto notices = noticesOf(ges, Event_GameLogNotice::TRIGGER_OFFERED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].card_id(), tokens[0]->getId());
    EXPECT_EQ(offerCount(players[1]), 0);

    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], tokens[0], resolveGes), Response::RespOk) << refusalOf(resolveGes).toStdString();
    EXPECT_EQ(handSize(players[0]), handBefore + 1);
    EXPECT_EQ(offerCount(players[0]), 0);
}

TEST_F(DiesTriggersTest, LeavingToAnyZoneOffersAnAnyDestinationTrigger)
{
    startGame();
    for (const char *to : {ZoneNames::GRAVE, ZoneNames::EXILE, ZoneNames::HAND}) {
        Server_Card *card = put(players[0], "Test Leaver", ZoneNames::TABLE);
        ASSERT_NE(card, nullptr);
        const int before = offerCount(players[0]);
        GameEventStorage ges;
        ASSERT_EQ(moveOne(players[0], card, ZoneNames::TABLE, to, ges), Response::RespOk) << to;
        EXPECT_EQ(offerCount(players[0]) - before, 1) << to;
    }
    // Table to table (a control change) is not leaving by this move.
    Server_Card *card = put(players[0], "Test Leaver", ZoneNames::TABLE);
    const int before = offerCount(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(moveOne(players[0], card, ZoneNames::TABLE, ZoneNames::TABLE, ges), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), before);
}

TEST_F(DiesTriggersTest, ADestinationListOffersOnlyForTheNamedZones)
{
    startGame();
    for (const auto &[to, expected] :
         {std::pair<const char *, int>{ZoneNames::EXILE, 1}, {ZoneNames::HAND, 1}, {ZoneNames::GRAVE, 0}}) {
        Server_Card *card = put(players[0], "Test Exiler", ZoneNames::TABLE);
        ASSERT_NE(card, nullptr);
        const int before = offerCount(players[0]);
        GameEventStorage ges;
        ASSERT_EQ(moveOne(players[0], card, ZoneNames::TABLE, to, ges), Response::RespOk) << to;
        EXPECT_EQ(offerCount(players[0]) - before, expected) << to;
    }
}

TEST_F(DiesTriggersTest, ALeavingTriggerSeesTheCardAsItWasAndWatchersSeeOthersLeave)
{
    startGame();
    Server_Card *sentry = put(players[0], "Test Sentry", ZoneNames::TABLE);
    ASSERT_NE(sentry, nullptr);
    Server_Card *dirge = dirgeOnTable(players[0]); // a creature you control, no leave trigger of its own
    GameEventStorage ges;
    ASSERT_EQ(moveOne(players[0], dirge, ZoneNames::TABLE, ZoneNames::EXILE, ges), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_EQ(tokens[0]->getName(), "Test Sentry");
    EXPECT_EQ(tokens[0]->getOfferedTriggerSource(), sentry);
    // An opponent's creature leaving is not "you control".
    Server_Card *theirs = dirgeOnTable(players[1]);
    GameEventStorage ges2;
    ASSERT_EQ(moveOne(players[1], theirs, ZoneNames::TABLE, ZoneNames::HAND, ges2), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 1);
}

TEST_F(DiesTriggersTest, AnAnyDestinationTriggerNeedsAutomationOn)
{
    startGame(false);
    Server_Card *card = put(players[0], "Test Leaver", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(moveOne(players[0], card, ZoneNames::TABLE, ZoneNames::EXILE, ges), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0);
}

TEST_F(DiesTriggersTest, ACardOnAnotherPlayersBattlefieldOffersToItsCurrentController)
{
    startGame();
    Server_Card *dirge = dirgeOnTable(players[0]);
    steal(players[0], dirge, players[1]);
    ASSERT_EQ(offerCount(players[1]), 0) << "changing battlefields is not entering by its own move";
    Server_Card *stolen = zone(players[1], ZoneNames::TABLE)->getCards().last();
    GameEventStorage ges;
    ASSERT_EQ(moveOne(players[1], stolen, ZoneNames::TABLE, ZoneNames::GRAVE, ges), Response::RespOk);
    EXPECT_EQ(offerCount(players[1]), 1);
    EXPECT_EQ(offerCount(players[0]), 0);
}

TEST_F(DiesTriggersTest, OtherDestinationsAndFaceDownCardsOfferNothing)
{
    startGame();
    for (const char *to : {ZoneNames::EXILE, ZoneNames::HAND}) {
        Server_Card *dirge = dirgeOnTable(players[0]);
        GameEventStorage ges;
        ASSERT_EQ(moveOne(players[0], dirge, ZoneNames::TABLE, to, ges), Response::RespOk) << to;
        EXPECT_EQ(offerCount(players[0]), 0) << to;
    }
    // Table to table is not dying either.
    Server_Card *dirge = dirgeOnTable(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(moveOne(players[0], dirge, ZoneNames::TABLE, ZoneNames::TABLE, ges), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0);

    // Face-down permanents have no self triggers.
    Server_Card *down = dirge;
    GameCommand flip;
    auto *flipCmd = flip.MutableExtension(Command_FlipCard::ext);
    flipCmd->set_zone(ZoneNames::TABLE);
    flipCmd->set_card_id(down->getId());
    flipCmd->set_face_down(true);
    GameEventStorage flipGes;
    ASSERT_EQ(run(players[0], flip, flipGes), Response::RespOk);
    ASSERT_TRUE(down->getFaceDown());
    GameEventStorage ges2;
    ASSERT_EQ(moveOne(players[0], down, ZoneNames::TABLE, ZoneNames::GRAVE, ges2), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0);
}

TEST_F(DiesTriggersTest, NoOfferWithoutTheFlagOrForUnscriptedCards)
{
    startGame(false);
    Server_Card *dirge = dirgeOnTable(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(moveOne(players[0], dirge, ZoneNames::TABLE, ZoneNames::GRAVE, ges), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0);
    EXPECT_TRUE(noticesOf(ges, Event_GameLogNotice::TRIGGER_OFFERED).isEmpty());
}

TEST_F(DiesTriggersTest, NoOfferForUnscriptedOrTriggerlessCards)
{
    startGame();
    for (const char *name : {"Mystery Card", "Test Bear"}) {
        Server_Card *card = put(players[0], name, ZoneNames::TABLE);
        ASSERT_NE(card, nullptr) << name;
        GameEventStorage ges;
        ASSERT_EQ(moveOne(players[0], card, ZoneNames::TABLE, ZoneNames::GRAVE, ges), Response::RespOk) << name;
        EXPECT_EQ(offerCount(players[0]), 0) << name;
    }
}

TEST_F(DiesTriggersTest, ATokenWithAScriptedNameOffersAndAnUnscriptedOneDoesNot)
{
    startGame();
    for (const char *name : {"Test Dirge", "Goblin"}) {
        const int offersBefore = offerCount(players[0]);
        Command_CreateToken create;
        create.set_zone(ZoneNames::TABLE);
        create.set_card_name(name);
        create.set_pt("1/1");
        create.set_destroy_on_zone_change(true);
        ResponseContainer rc(0);
        GameEventStorage createGes;
        ASSERT_EQ(players[0]->cmdCreateToken(create, rc, createGes), Response::RespOk);
        Server_Card *token = zone(players[0], ZoneNames::TABLE)->getCards().last();
        ASSERT_EQ(token->getName(), name);
        GameEventStorage ges;
        ASSERT_EQ(moveOne(players[0], token, ZoneNames::TABLE, ZoneNames::GRAVE, ges), Response::RespOk);
        EXPECT_EQ(count(players[0], ZoneNames::GRAVE, name), 0) << "a token ceases to exist";
        EXPECT_EQ(offerCount(players[0]) - offersBefore, qstrcmp(name, "Test Dirge") == 0 ? 1 : 0) << name;
    }
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), resolveGes), Response::RespOk)
        << refusalOf(resolveGes).toStdString();
}

TEST_F(DiesTriggersTest, SimultaneousDeathsOfferOnceEachAndOnlyForThoseWithTriggers)
{
    startGame();
    const QList<Server_Card *> dirges = handCards(players[0], "Test Dirge", 2);
    ASSERT_EQ(dirges.size(), 2);
    GameEventStorage enterGes;
    ASSERT_EQ(move(players[0], players[0], ZoneNames::HAND, dirges, players[0], ZoneNames::TABLE, enterGes),
              Response::RespOk);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    for (Server_Card *offer : offers(players[0])) {
        GameEventStorage away;
        ASSERT_EQ(moveOne(players[0], offer, ZoneNames::STACK, ZoneNames::HAND, away), Response::RespOk);
    }
    ASSERT_EQ(offerCount(players[0]), 0);

    QList<Server_Card *> all = zone(players[0], ZoneNames::TABLE)->getCards();
    GameEventStorage ges;
    ASSERT_EQ(move(players[0], players[0], ZoneNames::TABLE, all, players[0], ZoneNames::GRAVE, ges), Response::RespOk);
    // G1a: the two dirges' identical dies triggers share one token with two members; the bear adds none.
    const QList<Server_Card *> now = offers(players[0]);
    ASSERT_EQ(now.size(), 1);
    EXPECT_EQ(now[0]->getOfferCount(), 2);
    const auto notices = noticesOf(ges, Event_GameLogNotice::TRIGGER_OFFERED);
    ASSERT_EQ(notices.size(), 1);
    EXPECT_EQ(notices[0].value(), 2);
}

TEST_F(DiesTriggersTest, AResolverDestroyDoesNotOfferYet)
{
    startGame();
    dirgeOnTable(players[0]);
    Server_Card *purge = put(players[1], "Test Purge", ZoneNames::STACK);
    GameEventStorage purgeGes;
    ASSERT_EQ(resolve(players[1], purge, purgeGes), Response::RespOk) << refusalOf(purgeGes).toStdString();
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Dirge"), 1);
    EXPECT_EQ(offerCount(players[0]), 0);
}

TEST_F(DiesTriggersTest, UndoingAResolvedDiesOfferBringsTheTokenBackWithNoSource)
{
    startGame();
    Server_Card *dirge = dirgeOnTable(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(moveOne(players[0], dirge, ZoneNames::TABLE, ZoneNames::GRAVE, ges), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1);
    const int handBefore = handSize(players[0]);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], tokens[0], resolveGes), Response::RespOk) << refusalOf(resolveGes).toStdString();
    ASSERT_EQ(handSize(players[0]), handBefore + 1);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), handBefore);
    const QList<Server_Card *> back = offers(players[0]);
    ASSERT_EQ(back.size(), 1);
    EXPECT_EQ(back[0]->getOfferedTrigger(), 0);
    EXPECT_EQ(back[0]->getOfferedTriggerSource(), dirge) << "undo keeps the recorded trigger source";
    EXPECT_TRUE(noticesOf(undoGes, Event_GameLogNotice::TRIGGER_OFFERED).isEmpty()) << "undo never offers";

    GameEventStorage again;
    ASSERT_EQ(resolve(players[0], back[0], again), Response::RespOk) << refusalOf(again).toStdString();
    EXPECT_EQ(handSize(players[0]), handBefore + 1);
}

TEST_F(DiesTriggersTest, FloodCapsLimitOffersPerCommandAndPerPlayerAndSaySo)
{
    startGame();
    QList<Server_Card *> swarmlings = handCards(players[0], "Test Swarmling", 2);
    ASSERT_EQ(swarmlings.size(), 2);
    GameEventStorage enterGes;
    ASSERT_EQ(move(players[0], players[0], ZoneNames::HAND, swarmlings, players[0], ZoneNames::TABLE, enterGes),
              Response::RespOk);
    EXPECT_TRUE(noticesOf(enterGes, Event_GameLogNotice::TRIGGER_FLOOD_CAPPED).isEmpty());

    GameEventStorage first;
    ASSERT_EQ(moveOne(players[0], swarmlings[0], ZoneNames::TABLE, ZoneNames::GRAVE, first), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 25) << "25 per command";
    EXPECT_EQ(noticesOf(first, Event_GameLogNotice::TRIGGER_OFFERED).size(), 25);
    const auto capped = noticesOf(first, Event_GameLogNotice::TRIGGER_FLOOD_CAPPED);
    ASSERT_EQ(capped.size(), 1) << "once per command";
    EXPECT_EQ(capped[0].value(), 5);
    EXPECT_EQ(capped[0].reason(), "5 additional triggers omitted; resolve manually");

    GameEventStorage second;
    ASSERT_EQ(moveOne(players[0], swarmlings[1], ZoneNames::TABLE, ZoneNames::GRAVE, second), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 50);

    // 50 pending: nothing more is offered, but the card still moves.
    Server_Card *dirge = dirgeOnTable(players[0]);
    GameEventStorage third;
    ASSERT_EQ(moveOne(players[0], dirge, ZoneNames::TABLE, ZoneNames::GRAVE, third), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 50);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Dirge"), 1);
    const auto cappedAgain = noticesOf(third, Event_GameLogNotice::TRIGGER_FLOOD_CAPPED);
    ASSERT_EQ(cappedAgain.size(), 1);
    EXPECT_EQ(cappedAgain[0].value(), 1);

    // Resolving one makes room again.
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), resolveGes), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 49);
}

/// Watchers for entering and dying permanents (trigger-types slice 2).
class WatcherTriggersTest : public DiesTriggersTest
{
protected:
    /// The player ids the TRIGGER_OFFERED notices of @p ges went to, in creation order.
    static QList<int> offerOrder(const GameEventStorage &ges)
    {
        QList<int> ids;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::TRIGGER_OFFERED) {
                ids.append(event.player_id());
            }
        }
        return ids;
    }

    /// Moves a Test Bear from @p player's hand to their battlefield through a gated command.
    Response::ResponseCode castBear(Server_Player *player, GameEventStorage &ges)
    {
        const QList<Server_Card *> bears = handCards(player, "Test Bear");
        EXPECT_EQ(bears.size() >= 1, true);
        return moveOne(player, bears.first(), ZoneNames::HAND, ZoneNames::TABLE, ges);
    }
};

TEST_F(WatcherTriggersTest, AnotherCreatureYouControlEnteringOffersTheWatchersTrigger)
{
    startGame();
    Server_Card *herald = put(players[0], "Test Herald", ZoneNames::TABLE);
    ASSERT_NE(herald, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(castBear(players[0], ges), Response::RespOk);
    const QList<Server_Card *> tokens = offers(players[0]);
    ASSERT_EQ(tokens.size(), 1);
    EXPECT_EQ(tokens[0]->getName(), "Test Herald");
    EXPECT_EQ(tokens[0]->getOfferedTriggerSource(), herald);
    EXPECT_EQ(offerCount(players[1]), 0);
    EXPECT_EQ(noticesOf(ges, Event_GameLogNotice::TRIGGER_OFFERED).size(), 1);

    const int handBefore = handSize(players[0]);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], tokens[0], resolveGes), Response::RespOk) << refusalOf(resolveGes).toStdString();
    EXPECT_EQ(handSize(players[0]), handBefore + 1);
}

TEST_F(WatcherTriggersTest, TheWatcherDoesNotSeeItselfOrAnOpponentsCreature)
{
    startGame();
    put(players[0], "Test Herald", ZoneNames::TABLE);
    // The watcher entering is not "another creature".
    GameEventStorage selfGes;
    ASSERT_EQ(moveOne(players[1], inHand(players[1], "Test Herald"), ZoneNames::HAND, ZoneNames::TABLE, selfGes),
              Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0);
    // An opponent's creature is not YouCtrl for the first watcher; the second player's own Herald does see it.
    GameEventStorage oppGes;
    ASSERT_EQ(castBear(players[1], oppGes), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0) << "YouCtrl";
    EXPECT_EQ(offerCount(players[1]), 1);
}

TEST_F(WatcherTriggersTest, AWatcherSeesAnotherCreatureDieOnAnyBattlefield)
{
    startGame();
    Server_Card *artist = put(players[0], "Test Artist", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(moveOne(players[0], mine, ZoneNames::TABLE, ZoneNames::GRAVE, ges), Response::RespOk);
    ASSERT_EQ(offerCount(players[0]), 1);
    EXPECT_EQ(offers(players[0]).first()->getOfferedTriggerSource(), artist);
    EXPECT_NE(offers(players[0]).first()->getAnnotation().indexOf("Whenever another creature dies"), -1);
    EXPECT_NE(offers(players[0]).first()->getAnnotation().indexOf("Resolve to run it"), -1);

    GameEventStorage theirGes;
    ASSERT_EQ(moveOne(players[1], theirs, ZoneNames::TABLE, ZoneNames::GRAVE, theirGes), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 2);
    EXPECT_EQ(offerCount(players[1]), 0);

    // The watcher dying is not another creature, and a watcher in a graveyard watches nothing.
    GameEventStorage selfGes;
    ASSERT_EQ(moveOne(players[0], artist, ZoneNames::TABLE, ZoneNames::GRAVE, selfGes), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 2);
    Server_Card *another = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage lateGes;
    ASSERT_EQ(moveOne(players[0], another, ZoneNames::TABLE, ZoneNames::GRAVE, lateGes), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 2);
}

TEST_F(WatcherTriggersTest, NonCreaturesTokensWithoutPtAndOtherDestinationsOfferNothing)
{
    startGame();
    put(players[0], "Test Artist", ZoneNames::TABLE);
    // A non-creature permanent dying does not satisfy Creature.
    Server_Card *sword = put(players[0], "Test Sword", ZoneNames::TABLE);
    GameEventStorage swordGes;
    ASSERT_EQ(moveOne(players[0], sword, ZoneNames::TABLE, ZoneNames::GRAVE, swordGes), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0);
    // Exile and hand are not dying.
    for (const char *to : {ZoneNames::EXILE, ZoneNames::HAND}) {
        Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
        GameEventStorage ges;
        ASSERT_EQ(moveOne(players[0], bear, ZoneNames::TABLE, to, ges), Response::RespOk) << to;
        EXPECT_EQ(offerCount(players[0]), 0) << to;
    }
    // An unscripted token is a creature only with P/T; without it the type is unknown and nothing is offered.
    for (const char *pt : {"", "1/1"}) {
        Command_CreateToken create;
        create.set_zone(ZoneNames::TABLE);
        create.set_card_name("Goblin");
        create.set_pt(pt);
        create.set_destroy_on_zone_change(true);
        ResponseContainer rc(0);
        GameEventStorage createGes;
        ASSERT_EQ(players[0]->cmdCreateToken(create, rc, createGes), Response::RespOk);
        Server_Card *token = zone(players[0], ZoneNames::TABLE)->getCards().last();
        GameEventStorage ges;
        const int before = offerCount(players[0]);
        ASSERT_EQ(moveOne(players[0], token, ZoneNames::TABLE, ZoneNames::GRAVE, ges), Response::RespOk);
        EXPECT_EQ(offerCount(players[0]) - before, qstrlen(pt) == 0 ? 0 : 1) << "pt '" << pt << "'";
    }
}

TEST_F(WatcherTriggersTest, WatchersThatLeaveInTheSameMoveStillSeeTheOthersDie)
{
    startGame();
    Server_Card *a = put(players[0], "Test Artist", ZoneNames::TABLE);
    Server_Card *b = put(players[0], "Test Artist", ZoneNames::TABLE);
    put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(a, b);
    const QList<Server_Card *> all = zone(players[0], ZoneNames::TABLE)->getCards();
    GameEventStorage ges;
    ASSERT_EQ(move(players[0], players[0], ZoneNames::TABLE, all, players[0], ZoneNames::GRAVE, ges), Response::RespOk);
    // Each Artist sees the Bear and the other Artist; neither sees itself.
    EXPECT_EQ(memberCount(players[0]), 4) << "G1a: the identical triggers share a token";
    for (const Server_Card *offer : offers(players[0])) {
        const Server_Card *source = offer->getOfferedTriggerSource();
        EXPECT_NE(source, nullptr) << "the offer records the watcher it came from";
        EXPECT_TRUE(source == a || source == b) << "one of the two leavers";
        EXPECT_EQ(source ? source->getZone()->getName() : QString(), QString(ZoneNames::GRAVE));
    }
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], offers(players[0]).first(), resolveGes), Response::RespOk)
        << refusalOf(resolveGes).toStdString();
}

TEST_F(WatcherTriggersTest, OffersAreCreatedInTurnOrderFromTheActivePlayer)
{
    startGame();
    put(players[0], "Test Artist", ZoneNames::TABLE);
    put(players[1], "Test Artist", ZoneNames::TABLE);
    for (int active : {0, 1}) {
        game->setActivePlayer(active);
        Server_Card *bear = put(players[2], "Test Bear", ZoneNames::TABLE);
        GameEventStorage ges;
        ASSERT_EQ(moveOne(players[2], bear, ZoneNames::TABLE, ZoneNames::GRAVE, ges), Response::RespOk);
        const QList<int> order = offerOrder(ges);
        ASSERT_EQ(order.size(), 2);
        EXPECT_EQ(order[0], players[active]->getPlayerId()) << "active player " << active;
        EXPECT_EQ(order[1], players[1 - active]->getPlayerId());
    }
}

TEST_F(WatcherTriggersTest, NoOfferWithoutTheFlag)
{
    startGame(false);
    put(players[0], "Test Artist", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    GameEventStorage ges;
    ASSERT_EQ(moveOne(players[0], bear, ZoneNames::TABLE, ZoneNames::GRAVE, ges), Response::RespOk);
    EXPECT_EQ(offerCount(players[0]), 0);
}

TEST_F(WatcherTriggersTest, WatcherOffersCountAgainstTheFloodCaps)
{
    startGame();
    QList<Server_Card *> swarmlings = handCards(players[0], "Test Swarmling", 2);
    ASSERT_EQ(swarmlings.size(), 2);
    // Two Artists see one Bear die: well under the caps. Then fill the stack to the per-player cap by hand.
    put(players[0], "Test Artist", ZoneNames::TABLE);
    GameEventStorage enterGes;
    ASSERT_EQ(move(players[0], players[0], ZoneNames::HAND, swarmlings, players[0], ZoneNames::TABLE, enterGes),
              Response::RespOk);
    GameEventStorage first;
    ASSERT_EQ(moveOne(players[0], swarmlings[0], ZoneNames::TABLE, ZoneNames::GRAVE, first), Response::RespOk);
    // 30 self triggers + 1 Artist trigger, capped at 25 per command.
    EXPECT_EQ(offerCount(players[0]), 25);
    EXPECT_EQ(noticesOf(first, Event_GameLogNotice::TRIGGER_FLOOD_CAPPED).size(), 1);
}

/// Automated P/T (docs/forge-rules.md, build order step 6). Commands go through processGameCommand, as
/// they do from a client, so the recompute after each command runs.
class PtStaticsTest : public CardEffectsTest
{
protected:
    struct PtEvent
    {
        int playerId;
        int cardId;
        QString value;
    };

    ResponseContainer rc{0};

    Response::ResponseCode send(Server_Player *player, const GameCommand &command, GameEventStorage &ges)
    {
        resolveFromUnder(player, command, ges);
        return player->processGameCommand(command, rc, ges);
    }

    static QList<PtEvent> ptEvents(const GameEventStorage &ges)
    {
        QList<PtEvent> result;
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_SetCardAttr::ext) &&
                event.GetExtension(Event_SetCardAttr::ext).attribute() == AttrPT) {
                const auto &attr = event.GetExtension(Event_SetCardAttr::ext);
                result.append({event.player_id(), attr.card_id(), QString::fromStdString(attr.attr_value())});
            }
        }
        return result;
    }

    /// A command that changes nothing, to run the recompute.
    void poke(Server_Player *player, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(99999);
        cmd->set_attribute(AttrTapped);
        cmd->set_attr_value("1");
        send(player, command, ges);
    }
    void poke(Server_Player *player)
    {
        GameEventStorage ges;
        poke(player, ges);
    }

    /// Moves a card between zones with a client's Command_MoveCard.
    Server_Card *move(Server_Player *from,
                      Server_Card *card,
                      Server_Player *to,
                      const char *toZone,
                      GameEventStorage &ges,
                      const QString &pt = {},
                      bool faceDown = false)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(from->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(to->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        CardToMove *entry = cmd->mutable_cards_to_move()->add_card();
        entry->set_card_id(card->getId());
        if (!pt.isEmpty()) {
            entry->set_pt(pt.toStdString());
        }
        if (faceDown) {
            entry->set_face_down(true);
        }
        const QList<Server_Card *> before = zone(to, toZone)->getCards();
        EXPECT_EQ(send(from, command, ges), Response::RespOk);
        for (Server_Card *moved : zone(to, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Plays a card from @p player's hand (fetching it from the library if needed) onto their battlefield.
    Server_Card *enter(Server_Player *player,
                       const QString &name,
                       GameEventStorage &ges,
                       const QString &pt = {},
                       bool faceDown = false)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        if (!inHand) {
            inHand = put(player, name, ZoneNames::HAND);
        }
        return inHand ? move(player, inHand, player, ZoneNames::TABLE, ges, pt, faceDown) : nullptr;
    }
    Server_Card *enter(Server_Player *player, const QString &name, const QString &pt = {})
    {
        GameEventStorage ges;
        return enter(player, name, ges, pt);
    }

    void leave(Server_Player *player, Server_Card *card, const char *toZone = ZoneNames::GRAVE)
    {
        GameEventStorage ges;
        move(player, card, player, toZone, ges);
    }

    Response::ResponseCode
    setPT(Server_Player *player, const Server_Card *card, const QString &value, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardAttr::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_attribute(AttrPT);
        cmd->set_attr_value(value.toStdString());
        return send(player, command, ges);
    }
    Response::ResponseCode setPT(Server_Player *player, const Server_Card *card, const QString &value)
    {
        GameEventStorage ges;
        return setPT(player, card, value, ges);
    }

    static QString pt(const Server_Card *card)
    {
        return card->getPT();
    }
};

TEST_F(PtStaticsTest, UnknownValidTriggerFilterNamesTheTriggerCard)
{
    startGame();
    EXPECT_NE(enter(players[0], "Test Bad Trigger"), nullptr);
    EXPECT_NE(enter(players[0], "Test Bear"), nullptr);
    bool found = false;
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        if (gap.code != QLatin1String("valid:unknown")) {
            continue;
        }
        found = true;
        EXPECT_EQ(gap.card, QStringLiteral("Test Bad Trigger"));
        EXPECT_FALSE(gap.ability.isEmpty());
        EXPECT_TRUE(gap.detail.contains(QStringLiteral("Creature.IsRemembered"))) << gap.detail.toStdString();
    }
    EXPECT_TRUE(found) << "the trigger's unknown ValidCard filter should name the card and filter text";
}

TEST_F(PtStaticsTest, CreatureEntersUnderAnAnthemWithOneEvent)
{
    startGame();
    enter(players[0], "Test Banner");
    GameEventStorage ges;
    Server_Card *bear = enter(players[0], "Test Bear", ges);
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(pt(bear), "3/3");
    const QList<PtEvent> events = ptEvents(ges);
    ASSERT_EQ(events.size(), 1);
    EXPECT_EQ(events[0].playerId, players[0]->getPlayerId());
    EXPECT_EQ(events[0].cardId, bear->getId());
    EXPECT_EQ(events[0].value, "3/3");
}

// cockatrice-commander#1212: Mirari's Wake's +1/+1 applies to creatures already there and ones that enter later.
TEST_F(PtStaticsTest, MirarisWakeAnthemAppliesBesideItsManaTrigger)
{
    startGame();
    Server_Card *before = enter(players[0], "Test Bear");
    ASSERT_NE(before, nullptr);
    Server_Card *wake = enter(players[0], "Test Wake");
    ASSERT_NE(wake, nullptr);
    EXPECT_EQ(pt(before), "3/3");
    Server_Card *after = enter(players[0], "Test Bear");
    ASSERT_NE(after, nullptr);
    EXPECT_EQ(pt(after), "3/3");
}

// The same, with Mirari's Wake cast: from the hand to the stack, then resolved onto the battlefield.
TEST_F(PtStaticsTest, MirarisWakeAnthemAppliesWhenCastAndResolved)
{
    startGame();
    Server_Card *bear = enter(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    Server_Card *inHand = put(players[0], "Test Wake", ZoneNames::HAND);
    ASSERT_NE(inHand, nullptr);
    GameEventStorage cast;
    Server_Card *onStack = move(players[0], inHand, players[0], ZoneNames::STACK, cast);
    ASSERT_NE(onStack, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], onStack, ges), Response::RespOk);
    EXPECT_EQ(onStack->getZone() ? onStack->getZone()->getName() : QString(), QString(ZoneNames::TABLE));
    EXPECT_EQ(pt(bear), "3/3");
    bool sent = false;
    for (const PtEvent &event : ptEvents(ges)) {
        sent = sent || (event.cardId == bear->getId() && event.value == "3/3");
    }
    EXPECT_TRUE(sent) << "clients are told the new P/T";
}

TEST_F(PtStaticsTest, LeavingAnthemRestoresBase)
{
    startGame();
    Server_Card *banner = enter(players[0], "Test Banner");
    Server_Card *bear = enter(players[0], "Test Bear");
    ASSERT_EQ(pt(bear), "3/3");
    GameEventStorage ges;
    move(players[0], banner, players[0], ZoneNames::GRAVE, ges);
    EXPECT_EQ(pt(bear), "2/2");
    EXPECT_EQ(ptEvents(ges).size(), 1);
}

TEST_F(PtStaticsTest, CharacteristicDefiningStaticOnlyTouchesItsOwnCard)
{
    startGame();
    enter(players[0], "Test Banner");
    Server_Card *mood = enter(players[0], "Test Mood");
    Server_Card *bear = enter(players[0], "Test Bear");
    ASSERT_NE(mood, nullptr);
    EXPECT_EQ(pt(bear), "3/3");
    EXPECT_EQ(pt(mood), "5/5"); // 4/4 from its own CDA (PlayerTurn) + 1/1 from Test Banner
}

TEST_F(PtStaticsTest, VariableAnthemFollowsItsCount)
{
    startGame();
    Server_Card *bear = enter(players[0], "Test Bear");
    enter(players[0], "Test Tyrant");
    EXPECT_EQ(pt(bear), "2/2");
    enter(players[0], "Forest");
    EXPECT_EQ(pt(bear), "4/2");
    Server_Card *second = enter(players[0], "Forest");
    EXPECT_EQ(pt(bear), "6/2");
    leave(players[0], second);
    EXPECT_EQ(pt(bear), "4/2");
}

TEST_F(PtStaticsTest, NegativeVariableAnthemLowersOpposingCreatures)
{
    startGame();
    Server_Card *theirs = enter(players[1], "Test Bear");
    Server_Card *mine = enter(players[0], "Test Bear");
    enter(players[0], "Test Drain");
    EXPECT_EQ(pt(theirs), "2/2");
    enter(players[0], "Forest");
    EXPECT_EQ(pt(theirs), "2/1"); // two lands would reach 0 toughness, and the server would then move it
    EXPECT_EQ(pt(mine), "2/2");
}

TEST_F(PtStaticsTest, AnAnthemWhoseCountIsUnknownLeavesOnlyWhatItMatchesManual)
{
    startGame();
    Server_Card *bear = enter(players[0], "Test Bear");
    enter(players[0], "Test Tyrant");
    enter(players[0], "Forest");
    ASSERT_EQ(pt(bear), "4/2");
    enter(players[0], "Mystery Card"); // might be a land, so Land.YouCtrl is unknown
    EXPECT_EQ(pt(bear), "4/2");        // a computed number stays until the server can work it out again
    Server_Card *theirs = enter(players[1], "Test Bear");
    EXPECT_EQ(pt(theirs), "2/2");
}

TEST_F(PtStaticsTest, CdaCreatureCountsItselfAndGrowsAndShrinks)
{
    startGame();
    GameEventStorage ges;
    Server_Card *swarm = enter(players[0], "Test Swarm", ges);
    ASSERT_NE(swarm, nullptr);
    EXPECT_EQ(pt(swarm), "1/1");
    ASSERT_EQ(ptEvents(ges).size(), 1);
    Server_Card *bear = enter(players[0], "Test Bear");
    EXPECT_EQ(pt(swarm), "2/2");
    EXPECT_EQ(pt(bear), "2/2");
    leave(players[0], bear);
    EXPECT_EQ(pt(swarm), "1/1");
}

TEST_F(PtStaticsTest, CdaBaseTakesAnthemBonusesAndIgnoresOpposingCreatures)
{
    startGame();
    Server_Card *swarm = enter(players[0], "Test Swarm");
    enter(players[1], "Test Bear");
    EXPECT_EQ(pt(swarm), "1/1");
    enter(players[0], "Test Banner");
    EXPECT_EQ(pt(swarm), "2/2");
    Server_Card *bear = enter(players[0], "Test Bear");
    EXPECT_EQ(pt(swarm), "3/3");
    EXPECT_EQ(pt(bear), "3/3");
}

TEST_F(PtStaticsTest, CdaCardOnTheTableDoesNotStopOtherCardsBeingComputed)
{
    startGame();
    enter(players[0], "Test Swarm");
    enter(players[0], "Test Banner");
    Server_Card *bear = enter(players[0], "Test Bear");
    EXPECT_EQ(pt(bear), "3/3");
}

TEST_F(PtStaticsTest, CdaCountsTheGraveyardAndKeepsItsOwnPlusOne)
{
    startGame();
    Server_Card *grower = enter(players[0], "Test Grower");
    EXPECT_EQ(pt(grower), "0/1");
    Server_Card *bear = enter(players[0], "Test Bear");
    leave(players[0], bear);
    EXPECT_EQ(pt(grower), "1/2");
    enter(players[1], "Test Bear");
    EXPECT_EQ(pt(grower), "1/2");
}

TEST_F(PtStaticsTest, CdaCountsTheHandAndFollowsDraws)
{
    startGame();
    Server_Card *scholar = enter(players[0], "Test Scholar");
    ASSERT_NE(scholar, nullptr);
    EXPECT_EQ(pt(scholar), QStringLiteral("%1/3").arg(count(players[0], ZoneNames::HAND)));
    const int before = count(players[0], ZoneNames::HAND);
    GameCommand draw;
    draw.MutableExtension(Command_DrawCards::ext)->set_number(2);
    GameEventStorage ges;
    ASSERT_EQ(send(players[0], draw, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), before + 2);
    EXPECT_EQ(pt(scholar), QStringLiteral("%1/3").arg(before + 2));
}

TEST_F(PtStaticsTest, DrawingWithNothingToUpdateSendsNoPtEvents)
{
    startGame();
    enter(players[0], "Test Swarm");
    enter(players[0], "Test Bear");
    GameCommand draw;
    draw.MutableExtension(Command_DrawCards::ext)->set_number(1);
    GameEventStorage ges;
    ASSERT_EQ(send(players[0], draw, ges), Response::RespOk);
    EXPECT_TRUE(ptEvents(ges).isEmpty());
    GameEventStorage pokeGes;
    poke(players[0], pokeGes);
    EXPECT_TRUE(ptEvents(pokeGes).isEmpty());
}

TEST_F(PtStaticsTest, UnscriptedCardUnderTheSameControllerMakesACdaCardManual)
{
    startGame();
    Server_Card *swarm = enter(players[0], "Test Swarm");
    ASSERT_EQ(pt(swarm), "1/1");
    Server_Card *mystery = enter(players[0], "Mystery Card");
    EXPECT_EQ(pt(swarm), "*/*") << "shows the printed P/T, not a stale number";
    leave(players[0], mystery);
    EXPECT_EQ(pt(swarm), "1/1");
}

TEST_F(PtStaticsTest, AnOpponentsUnscriptedCardDoesNotMakeACdaCardManual)
{
    startGame();
    Server_Card *swarm = enter(players[0], "Test Swarm");
    enter(players[1], "Mystery Card");
    EXPECT_EQ(pt(swarm), "1/1");
}

TEST_F(PtStaticsTest, FaceDownCreatureCountsAsACreatureForACdaCard)
{
    startGame();
    Server_Card *swarm = enter(players[0], "Test Swarm");
    GameEventStorage ges;
    Server_Card *down = enter(players[0], "Test Bear", ges, {}, true);
    ASSERT_NE(down, nullptr);
    EXPECT_EQ(pt(swarm), "2/2") << "CR 708.2: the face-down Bear is a creature, so Test Swarm counts two";
}

// #1212: a hand edit on a card that counts something is kept on top of the count, which still follows the board.
TEST_F(PtStaticsTest, ManualPtOnACdaCardAddsOnTopUntilCleared)
{
    startGame();
    Server_Card *swarm = enter(players[0], "Test Swarm");
    ASSERT_EQ(setPT(players[0], swarm, "9/9"), Response::RespOk); // +8/+8 over the 1/1 shown
    enter(players[0], "Test Bear");
    EXPECT_EQ(pt(swarm), "10/10");
    setPT(players[0], swarm, "");
    EXPECT_EQ(pt(swarm), "2/2");
}

TEST_F(PtStaticsTest, FaceDownCdaCardIsATwoByTwo)
{
    startGame();
    GameEventStorage ges;
    Server_Card *swarm = enter(players[0], "Test Swarm", ges, {}, true);
    ASSERT_NE(swarm, nullptr);
    EXPECT_EQ(pt(swarm), "2/2") << "KW-MORPH: a face-down permanent is a 2/2 (CR 708.2a); its CDA is not read";
}

TEST_F(PtStaticsTest, CdaCardInAnotherZoneGetsNoEvent)
{
    startGame();
    Server_Card *swarm = put(players[0], "Test Swarm", ZoneNames::HAND);
    ASSERT_NE(swarm, nullptr);
    GameEventStorage ges;
    enter(players[0], "Test Bear", ges);
    for (const PtEvent &event : ptEvents(ges)) {
        EXPECT_NE(event.cardId, swarm->getId());
    }
    Server_Card *onTable = enter(players[0], "Test Swarm");
    GameEventStorage leaveGes;
    move(players[0], onTable, players[0], ZoneNames::GRAVE, leaveGes);
    EXPECT_TRUE(ptEvents(leaveGes).isEmpty());
}

TEST_F(PtStaticsTest, DomainCountsDistinctBasicLandTypes)
{
    startGame();
    Server_Card *sprawl = enter(players[0], "Test Sprawl");
    EXPECT_EQ(pt(sprawl), "0/0");
    enter(players[0], "Forest");
    EXPECT_EQ(pt(sprawl), "1/1");
    enter(players[0], "Forest");
    EXPECT_EQ(pt(sprawl), "1/1");
    enter(players[0], "Test Mire");
    EXPECT_EQ(pt(sprawl), "2/2");
}

TEST_F(PtStaticsTest, CdaWithAnUnsupportedCountShowsItsPrintedPt)
{
    startGame();
    Server_Card *uncounted = enter(players[0], "Test Uncounted");
    ASSERT_NE(uncounted, nullptr);
    EXPECT_EQ(pt(uncounted), "");
}

TEST_F(PtStaticsTest, CommandThatChangesNothingSendsNoPtEvents)
{
    startGame();
    enter(players[0], "Test Banner");
    enter(players[0], "Test Bear");
    GameEventStorage ges;
    poke(players[0], ges);
    EXPECT_TRUE(ptEvents(ges).isEmpty());
}

TEST_F(PtStaticsTest, OpposingCreaturesIgnoreYouCtrlButTakeOppCtrl)
{
    startGame();
    enter(players[0], "Test Banner");
    Server_Card *theirs = enter(players[1], "Test Bear");
    EXPECT_EQ(pt(theirs), "2/2");
    enter(players[0], "Test Blight");
    EXPECT_EQ(pt(theirs), "1/1");
}

TEST_F(PtStaticsTest, OtherExcludesTheSource)
{
    startGame();
    Server_Card *captain = enter(players[0], "Test Captain");
    EXPECT_EQ(pt(captain), "2/2");
    Server_Card *bear = enter(players[0], "Test Bear");
    EXPECT_EQ(pt(bear), "3/3");
    EXPECT_EQ(pt(captain), "2/2");
    Server_Card *second = enter(players[0], "Test Captain");
    EXPECT_EQ(pt(captain), "3/3");
    EXPECT_EQ(pt(second), "3/3");
    EXPECT_EQ(pt(bear), "4/4");
}

TEST_F(PtStaticsTest, SeveralStaticsStack)
{
    startGame();
    enter(players[0], "Test Banner");
    enter(players[0], "Test Captain");
    Server_Card *bear = enter(players[0], "Test Bear");
    EXPECT_EQ(pt(bear), "4/4");
}

// #1212: a P/T edit by hand is kept as a change on top of the automated P/T, so an anthem still counts.
TEST_F(PtStaticsTest, ManualEditAddsOnTopAndAnthemsStillApply)
{
    startGame();
    Server_Card *bear = enter(players[0], "Test Bear");
    ASSERT_EQ(setPT(players[0], bear, "7/7"), Response::RespOk);
    EXPECT_EQ(pt(bear), "7/7");
    EXPECT_FALSE(bear->getPtOverride());
    EXPECT_EQ(bear->getManualPowerDelta(), 5);
    Server_Card *banner = enter(players[0], "Test Banner");
    EXPECT_EQ(pt(bear), "8/8");
    leave(players[0], banner);
    EXPECT_EQ(pt(bear), "7/7");
}

// #1212: an edit made while an anthem is already in force counts from what the player saw, anthem included.
TEST_F(PtStaticsTest, ManualEditUnderAnAnthemCountsFromWhatWasShown)
{
    startGame();
    Server_Card *banner = enter(players[0], "Test Banner");
    Server_Card *bear = enter(players[0], "Test Bear");
    ASSERT_EQ(pt(bear), "3/3");
    ASSERT_EQ(setPT(players[0], bear, "4/3"), Response::RespOk); // +1/+0 by hand
    EXPECT_EQ(pt(bear), "4/3");
    ASSERT_EQ(setPT(players[0], bear, "5/3"), Response::RespOk); // another +1/+0
    EXPECT_EQ(pt(bear), "5/3");
    leave(players[0], banner);
    EXPECT_EQ(pt(bear), "4/2");
}

// A number typed where no number was showing can't be counted from: it locks, and drops any earlier adjustment.
TEST_F(PtStaticsTest, ALockedEditDropsAnEarlierAdjustment)
{
    startGame();
    Server_Card *bear = enter(players[0], "Test Bear");
    ASSERT_EQ(setPT(players[0], bear, "3/3"), Response::RespOk);
    ASSERT_TRUE(bear->hasManualPtDelta());
    ASSERT_EQ(setPT(players[0], bear, "*/2"), Response::RespOk);
    EXPECT_TRUE(bear->getPtOverride());
    EXPECT_FALSE(bear->hasManualPtDelta());
    EXPECT_EQ(pt(bear), "*/2");
    ASSERT_EQ(setPT(players[0], bear, "4/4"), Response::RespOk); // over "*/2": nothing to count from
    EXPECT_TRUE(bear->getPtOverride());
    EXPECT_FALSE(bear->hasManualPtDelta());
    EXPECT_EQ(pt(bear), "4/4") << "locked: no stale +1/+1 on top";
    ASSERT_EQ(setPT(players[0], bear, ""), Response::RespOk);
    EXPECT_EQ(pt(bear), "2/2") << "cleared: no old +1/+1 comes back";
}

// #1212: while the server can't work a counting card out, an adjusted card keeps the number the player sees.
TEST_F(PtStaticsTest, AnAdjustedCdaCardKeepsItsNumberWhileUncertain)
{
    startGame();
    Server_Card *swarm = enter(players[0], "Test Swarm");
    ASSERT_EQ(setPT(players[0], swarm, "5/5"), Response::RespOk);
    ASSERT_TRUE(swarm->hasManualPtDelta());
    enter(players[0], "Mystery Card"); // unscripted, under the same controller: the count is unknown
    EXPECT_EQ(pt(swarm), "5/5");
}

// A P/T that isn't plain numbers can't be added on top: it stays the player's number until cleared, as before.
TEST_F(PtStaticsTest, ANonNumericManualPtStillSticks)
{
    startGame();
    Server_Card *bear = enter(players[0], "Test Bear");
    ASSERT_EQ(setPT(players[0], bear, "*/2"), Response::RespOk);
    EXPECT_TRUE(bear->getPtOverride());
    enter(players[0], "Test Banner");
    EXPECT_EQ(pt(bear), "*/2");
}

TEST_F(PtStaticsTest, EmptyPTClearsTheOverride)
{
    startGame();
    enter(players[0], "Test Banner");
    Server_Card *bear = enter(players[0], "Test Bear");
    setPT(players[0], bear, "7/7");
    ASSERT_EQ(pt(bear), "7/7");
    GameEventStorage ges;
    setPT(players[0], bear, "", ges);
    EXPECT_EQ(pt(bear), "3/3");
    EXPECT_FALSE(bear->getPtOverride());
}

TEST_F(PtStaticsTest, SettingTheBaseValueClearsTheOverride)
{
    startGame();
    enter(players[0], "Test Banner");
    Server_Card *bear = enter(players[0], "Test Bear");
    setPT(players[0], bear, "7/7");
    setPT(players[0], bear, "2/2");
    EXPECT_FALSE(bear->getPtOverride());
    EXPECT_EQ(pt(bear), "3/3");
}

TEST_F(PtStaticsTest, LeavingAndReenteringClearsTheOverride)
{
    startGame();
    Server_Card *bear = enter(players[0], "Test Bear");
    setPT(players[0], bear, "7/7");
    leave(players[0], bear);
    Server_Card *again = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::GRAVE)->getCards()) {
        again = card;
    }
    ASSERT_NE(again, nullptr);
    GameEventStorage ges;
    again = move(players[0], again, players[0], ZoneNames::TABLE, ges);
    ASSERT_NE(again, nullptr);
    EXPECT_FALSE(again->getPtOverride());
    EXPECT_EQ(pt(again), "2/2");
}

TEST_F(PtStaticsTest, TokenTakesItsBaseFromTheClient)
{
    startGame();
    Server_Card *banner = enter(players[0], "Test Banner");
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_CreateToken::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_name("Test Token");
    cmd->set_pt("1/1");
    cmd->set_x(0);
    cmd->set_y(0);
    GameEventStorage ges;
    ASSERT_EQ(send(players[0], command, ges), Response::RespOk);
    Server_Card *token = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        token = card->getName() == "Test Token" ? card : token;
    }
    ASSERT_NE(token, nullptr);
    EXPECT_EQ(pt(token), "2/2");
    leave(players[0], banner);
    EXPECT_EQ(pt(token), "1/1");
}

TEST_F(PtStaticsTest, NonIntegerTokenAndScriptBasesAreLeftAlone)
{
    startGame();
    enter(players[0], "Test Banner");
    Server_Card *shifter = enter(players[0], "Test Shifter");
    Server_Card *mystery = enter(players[0], "Mystery Card", "*/*");
    EXPECT_EQ(pt(shifter), "");
    EXPECT_EQ(pt(mystery), "*/*");
}

TEST_F(PtStaticsTest, CardWithoutAScriptUsesTheClientsBase)
{
    startGame();
    enter(players[0], "Test Banner");
    Server_Card *mystery = enter(players[0], "Mystery Card", "2/2");
    ASSERT_NE(mystery, nullptr);
    EXPECT_EQ(pt(mystery), "3/3");
}

TEST_F(PtStaticsTest, UnknownTypesStayManualWhenTheSelectorNeedsThem)
{
    startGame();
    enter(players[0], "Test Elf Lord");
    Server_Card *mystery = enter(players[0], "Mystery Card", "2/2");
    ASSERT_NE(mystery, nullptr);
    EXPECT_EQ(pt(mystery), "2/2");
}

TEST_F(PtStaticsTest, FaceDownCardIsATwoByTwoAndGetsStaticBonuses)
{
    startGame();
    GameEventStorage ges;
    Server_Card *banner = enter(players[0], "Test Banner", ges, {}, true);
    Server_Card *bear = enter(players[0], "Test Bear");
    ASSERT_NE(banner, nullptr);
    EXPECT_EQ(pt(bear), "2/2") << "a face-down Banner gives nothing";

    GameCommand flip;
    auto *cmd = flip.MutableExtension(Command_FlipCard::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_id(banner->getId());
    cmd->set_face_down(false);
    GameEventStorage flipGes;
    ASSERT_EQ(send(players[0], flip, flipGes), Response::RespOk);
    EXPECT_EQ(pt(bear), "3/3");

    GameCommand down;
    auto *cmd2 = down.MutableExtension(Command_FlipCard::ext);
    cmd2->set_zone(ZoneNames::TABLE);
    cmd2->set_card_id(bear->getId());
    cmd2->set_face_down(true);
    GameEventStorage downGes;
    ASSERT_EQ(send(players[0], down, downGes), Response::RespOk);
    EXPECT_EQ(pt(bear), "3/3") << "KW-MORPH: a face-down 2/2 still gets the Banner's +1/+1";
    leave(players[0], banner);
    EXPECT_EQ(pt(bear), "2/2") << "KW-MORPH: a face-down permanent is a 2/2 (CR 708.2a)";
}

TEST_F(PtStaticsTest, AnUnsupportedPTStaticLeavesCreaturesItMightAffectManual)
{
    startGame();
    Server_Card *mask = enter(players[0], "Test Mask");
    Server_Card *bear = enter(players[0], "Test Bear", "2/2");
    enter(players[0], "Test Banner");
    EXPECT_EQ(pt(bear), "2/2") << "the server leaves it as the client set it";
    leave(players[0], mask);
    EXPECT_EQ(pt(bear), "3/3");
}

TEST_F(PtStaticsTest, UnsupportedStaticTaintsOnlyItsControllersCreatures)
{
    startGame();
    enter(players[0], "Test Oddity");
    Server_Card *mine = enter(players[0], "Test Bear", "2/2");
    enter(players[0], "Test Banner");
    enter(players[1], "Test Banner");
    Server_Card *theirs = enter(players[1], "Test Bear");
    EXPECT_EQ(pt(mine), "2/2");
    EXPECT_EQ(pt(theirs), "3/3");
}

TEST_F(PtStaticsTest, EquipmentBuffsOnlyTheEquippedCreature)
{
    startGame();
    Server_Card *blade = enter(players[0], "Test Blade");
    Server_Card *bear = enter(players[0], "Test Bear");
    Server_Card *other = enter(players[0], "Test Bear");
    EXPECT_EQ(pt(bear), "2/2");
    blade->setParentCard(bear);
    poke(players[0]);
    EXPECT_EQ(pt(bear), "4/2");
    EXPECT_EQ(pt(other), "2/2");
    blade->setParentCard(nullptr);
    poke(players[0]);
    EXPECT_EQ(pt(bear), "2/2");
}

TEST_F(PtStaticsTest, StolenCreatureSwitchesAnthems)
{
    startGame();
    enter(players[0], "Test Banner");
    Server_Card *bear = enter(players[0], "Test Bear");
    ASSERT_EQ(pt(bear), "3/3");
    GameEventStorage ges;
    Server_Card *stolen = move(players[0], bear, players[1], ZoneNames::TABLE, ges);
    ASSERT_NE(stolen, nullptr);
    EXPECT_EQ(pt(stolen), "2/2");
    bool sawNewId = false;
    for (const PtEvent &event : ptEvents(ges)) {
        sawNewId = sawNewId || (event.playerId == players[1]->getPlayerId() && event.cardId == stolen->getId() &&
                                event.value == "2/2");
    }
    EXPECT_TRUE(sawNewId);
    enter(players[1], "Test Banner");
    EXPECT_EQ(pt(stolen), "3/3");
}

TEST_F(PtStaticsTest, ConcededPlayersStaticsStopApplying)
{
    startGame();
    Server_Card *theirs = enter(players[1], "Test Bear");
    enter(players[0], "Test Blight");
    ASSERT_EQ(pt(theirs), "1/1");
    GameCommand command;
    command.MutableExtension(Command_Concede::ext);
    GameEventStorage ges;
    ASSERT_EQ(send(players[0], command, ges), Response::RespOk);
    EXPECT_EQ(pt(theirs), "2/2");
}

TEST_F(PtStaticsTest, NothingIsAutomatedWhenTheGameDoesNot)
{
    startGame(false);
    GameEventStorage ges;
    enter(players[0], "Test Banner", ges);
    Server_Card *bear = enter(players[0], "Test Bear", ges, "2/2");
    EXPECT_EQ(pt(bear), "2/2");
    EXPECT_EQ(ptEvents(ges).size(), 1) << "only the move's own P/T";
    GameEventStorage editGes;
    ASSERT_EQ(setPT(players[0], bear, "5/5", editGes), Response::RespOk);
    EXPECT_EQ(pt(bear), "5/5");
    EXPECT_EQ(ptEvents(editGes).size(), 1);
    EXPECT_FALSE(bear->getPtOverride());
}

TEST_F(PtStaticsTest, ResolvingADestroyAllLeavesNoStaleEvents)
{
    startGame();
    enter(players[0], "Test Banner");
    Server_Card *golem = enter(players[0], "Test Golem");
    enter(players[0], "Test Bear");
    ASSERT_EQ(pt(golem), "4/4");
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    GameCommand command;
    command.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
    GameEventStorage ges;
    ASSERT_EQ(send(players[0], command, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Golem"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(pt(golem), "4/4");
    EXPECT_TRUE(ptEvents(ges).isEmpty());
}

TEST_F(PtStaticsTest, StaticsWithoutPTTaintNothing)
{
    startGame();
    enter(players[0], "Test Warden");
    Server_Card *bear = enter(players[0], "Test Bear");
    EXPECT_EQ(pt(bear), "2/2");
    GameEventStorage ges;
    poke(players[0], ges);
    EXPECT_TRUE(ptEvents(ges).isEmpty());
}

TEST_F(PtStaticsTest, ScriptBaseAppliesWithoutAClientPT)
{
    startGame();
    GameEventStorage ges;
    Server_Card *bear = enter(players[0], "Test Bear", ges);
    EXPECT_EQ(pt(bear), "2/2");
    EXPECT_EQ(ptEvents(ges).size(), 1);
}

TEST_F(PtStaticsTest, BlankedTokenGoesBackToBaseUnderAnAnthem)
{
    startGame();
    enter(players[0], "Test Banner");
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_CreateToken::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_name("Test Token");
    cmd->set_pt("1/1");
    GameEventStorage ges;
    ASSERT_EQ(send(players[0], command, ges), Response::RespOk);
    Server_Card *token = nullptr;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        token = card->getName() == "Test Token" ? card : token;
    }
    ASSERT_NE(token, nullptr);
    ASSERT_EQ(setPT(players[0], token, "5/5"), Response::RespOk);
    ASSERT_EQ(pt(token), "5/5");
    ASSERT_EQ(setPT(players[0], token, ""), Response::RespOk);
    EXPECT_EQ(pt(token), "2/2");
}

TEST_F(PtStaticsTest, ManualCardWithBlankPTShowsItsBase)
{
    startGame();
    enter(players[0], "Test Mask");
    Server_Card *bear = enter(players[0], "Test Bear");
    ASSERT_NE(bear, nullptr);
    EXPECT_EQ(pt(bear), "2/2");
}

TEST_F(PtStaticsTest, FaceDownEditIsNotAnOverrideAndFlipUpClearsOne)
{
    startGame();
    GameEventStorage ges;
    Server_Card *bear = enter(players[0], "Test Bear", ges, {}, true);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(setPT(players[0], bear, "7/7"), Response::RespOk);
    EXPECT_FALSE(bear->getPtOverride());

    bear->setPtOverride(true);
    GameCommand flip;
    auto *cmd = flip.MutableExtension(Command_FlipCard::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_id(bear->getId());
    cmd->set_face_down(false);
    GameEventStorage flipGes;
    ASSERT_EQ(send(players[0], flip, flipGes), Response::RespOk);
    EXPECT_FALSE(bear->getPtOverride());
    EXPECT_EQ(pt(bear), "2/2");
}

/// Undoing a resolve brings creatures back; their P/T must not pick up the anthem a second time.
TEST_F(PtStaticsTest, UndoResolveKeepsBasePTAndManualEdit)
{
    startGame();
    enter(players[0], "Test Banner");
    // No script, so the P/T the client sent is its base.
    Server_Card *plain = enter(players[0], "Mystery Card", "2/2");
    Server_Card *edited = enter(players[0], "Test Bear");
    ASSERT_NE(plain, nullptr);
    ASSERT_EQ(pt(plain), "3/3");
    ASSERT_EQ(plain->getBasePT(), "2/2");
    ASSERT_EQ(setPT(players[0], edited, "7/7"), Response::RespOk);
    ASSERT_EQ(edited->getManualPowerDelta(), 4); // 7/7 typed over the 3/3 shown

    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], spell, resolveGes), Response::RespOk);
    ASSERT_EQ(count(players[0], ZoneNames::TABLE, "Mystery Card"), 0);

    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    poke(players[0]);

    for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == "Mystery Card") {
            EXPECT_EQ(card->getBasePT(), "2/2");
            EXPECT_FALSE(card->getPtOverride());
            EXPECT_EQ(pt(card), "3/3"); // not 4/4: the anthem is not part of the base
        } else if (card->getName() == "Test Bear") {
            EXPECT_EQ(card->getManualPowerDelta(), 4); // the edit comes back with the card
            EXPECT_EQ(pt(card), "7/7");
        }
    }
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Mystery Card"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
}

TEST_F(CardEffectsTest, QueryListsOnlyOpposingCreaturesForAnOppCtrlSpell)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *land = put(players[1], "Forest", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Banish", ZoneNames::STACK);
    Response_ValidTargets r;
    ASSERT_EQ(query(players[0], spell, r), Response::RespOk);
    EXPECT_EQ(r.status(), Response_ValidTargets::OK);
    EXPECT_TRUE(hasCard(r.legal_cards(), players[1], theirs));
    EXPECT_FALSE(hasCard(r.legal_cards(), players[0], mine));
    EXPECT_FALSE(hasCard(r.legal_cards(), players[1], land));
    EXPECT_EQ(r.legal_cards_size(), 1);
    EXPECT_EQ(r.legal_player_ids_size(), 0);
    EXPECT_EQ(count(players[0], ZoneNames::STACK, "Test Banish"), 1);
}

TEST_F(CardEffectsTest, QueryForAnyListsLivePlayersAndCreatures)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *land = put(players[1], "Forest", ZoneNames::TABLE);
    players[2]->setConceded(true);
    Server_Card *spell = put(players[0], "Test Bolt", ZoneNames::STACK);
    Response_ValidTargets r;
    ASSERT_EQ(query(players[0], spell, r), Response::RespOk);
    EXPECT_TRUE(hasPlayer(r, players[0]));
    EXPECT_TRUE(hasPlayer(r, players[1]));
    EXPECT_FALSE(hasPlayer(r, players[2]));
    EXPECT_TRUE(hasCard(r.legal_cards(), players[0], mine));
    EXPECT_TRUE(hasCard(r.legal_cards(), players[1], theirs));
    EXPECT_FALSE(hasCard(r.legal_cards(), players[1], land)); // Any means creature, planeswalker or battle
}

TEST_F(CardEffectsTest, QueryForAnOpponentSpellOmitsTheCaster)
{
    startGame();
    Server_Card *spell = put(players[0], "Test Jab", ZoneNames::STACK);
    Response_ValidTargets r;
    ASSERT_EQ(query(players[0], spell, r), Response::RespOk);
    EXPECT_FALSE(hasPlayer(r, players[0]));
    EXPECT_TRUE(hasPlayer(r, players[1]));
    EXPECT_TRUE(hasPlayer(r, players[2]));
    EXPECT_EQ(r.legal_cards_size(), 0);
}

TEST_F(CardEffectsTest, QueryAppliesShroudHexproofProtectionAndWard)
{
    startGame();
    Server_Card *shroud = put(players[1], "Test Shroud Bear", ZoneNames::TABLE);
    Server_Card *hexproof = put(players[1], "Test Ward Bear", ZoneNames::TABLE);
    Server_Card *protection = put(players[1], "Test Pro Bear", ZoneNames::TABLE);
    Server_Card *ward = put(players[1], "Test Warded Bear", ZoneNames::TABLE);
    Server_Card *ownHexproof = put(players[0], "Test Ward Bear", ZoneNames::TABLE);
    Server_Card *ownShroud = put(players[0], "Test Shroud Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    Response_ValidTargets r;
    ASSERT_EQ(query(players[0], spell, r), Response::RespOk);
    for (const Server_Card *c : {shroud, hexproof}) {
        EXPECT_FALSE(hasCard(r.legal_cards(), players[1], c));
        EXPECT_FALSE(hasCard(r.unknown_cards(), players[1], c));
    }
    EXPECT_TRUE(hasCard(r.legal_cards(), players[0], ownHexproof));
    EXPECT_FALSE(hasCard(r.legal_cards(), players[0], ownShroud));
    EXPECT_FALSE(hasCard(r.unknown_cards(), players[0], ownShroud));
    // KW-PROTECTION: protection from red doesn't stop a black spell, so the bear is a legal target.
    EXPECT_TRUE(hasCard(r.legal_cards(), players[1], protection));
    EXPECT_FALSE(hasCard(r.unknown_cards(), players[1], protection));
    // Ward is a trigger, not a restriction: the target is legal and the Ward offer follows (target_keywords_test).
    EXPECT_TRUE(hasCard(r.legal_cards(), players[1], ward));
}

TEST_F(CardEffectsTest, QueryLeavesScriptlessTokensUnknown)
{
    startGame();
    Command_CreateToken token;
    token.set_zone(ZoneNames::TABLE);
    token.set_card_name("Made Up Token");
    ResponseContainer rc(0);
    GameEventStorage tokenEvents;
    ASSERT_EQ(players[1]->cmdCreateToken(token, rc, tokenEvents), Response::RespOk);
    const Server_Card *tokenCard = zone(players[1], ZoneNames::TABLE)->getCards().last();
    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    Response_ValidTargets r;
    ASSERT_EQ(query(players[0], spell, r), Response::RespOk);
    EXPECT_TRUE(hasCard(r.unknown_cards(), players[1], tokenCard));
    EXPECT_FALSE(hasCard(r.legal_cards(), players[1], tokenCard));
}

TEST_F(CardEffectsTest, QueryTreatsAFaceDownHexproofCardLikeAnyFaceDownCard)
{
    startGame();
    Server_Card *plain = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *hexproof = put(players[1], "Test Ward Bear", ZoneNames::TABLE);
    for (Server_Card *card : {plain, hexproof}) {
        CardToMove move;
        move.set_card_id(card->getId());
        move.set_face_down(true);
        GameEventStorage ges;
        ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::TABLE), {&move},
                                       zone(players[1], ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
    }
    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    Response_ValidTargets r;
    ASSERT_EQ(query(players[0], spell, r), Response::RespOk);
    int faceDown = 0;
    for (const Server_Card *card : zone(players[1], ZoneNames::TABLE)->getCards()) {
        if (card->getFaceDown()) {
            ++faceDown;
            EXPECT_TRUE(hasCard(r.legal_cards(), players[1], card));
        }
    }
    EXPECT_EQ(faceDown, 2);
}

TEST_F(CardEffectsTest, QueryAcceptsAHandSpellButOnlyYourOwn)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *inHand = put(players[0], "Test Smite", ZoneNames::HAND);
    Response_ValidTargets r;
    EXPECT_EQ(query(players[0], inHand, r), Response::RespNameNotFound) << "the default zone is the stack";
    ASSERT_EQ(query(players[0], inHand, r, ZoneNames::HAND), Response::RespOk);
    EXPECT_TRUE(hasCard(r.legal_cards(), players[1], theirs));
    EXPECT_EQ(query(players[0], inHand, r, ZoneNames::TABLE), Response::RespInvalidData);

    Server_Card *theirSpell = put(players[1], "Test Smite", ZoneNames::STACK);
    EXPECT_EQ(query(players[0], theirSpell, r), Response::RespNameNotFound);
    Server_Card *theirHand = put(players[1], "Test Bolt", ZoneNames::HAND);
    EXPECT_EQ(query(players[0], theirHand, r, ZoneNames::HAND), Response::RespNameNotFound);
}

TEST_F(CardEffectsTest, QueryNeedsAnAutomatedGameWithScripts)
{
    startGame(false);
    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    Response_ValidTargets r;
    EXPECT_EQ(query(players[0], spell, r), Response::RespFunctionNotAllowed);
}

TEST_F(CardEffectsTest, QueryReportsWhyThereAreNoTargets)
{
    startGame();
    Response_ValidTargets r;
    ASSERT_EQ(query(players[0], put(players[0], "Mystery Card", ZoneNames::STACK), r), Response::RespOk);
    EXPECT_EQ(r.status(), Response_ValidTargets::NO_SCRIPT);
    EXPECT_FALSE(r.reason().empty());
    ASSERT_EQ(query(players[0], put(players[0], "Test Purge", ZoneNames::STACK), r), Response::RespOk);
    EXPECT_EQ(r.status(), Response_ValidTargets::NO_TARGETS);
    EXPECT_EQ(r.legal_cards_size(), 0);
}

TEST_F(CardEffectsTest, QueryReportsUnsupportedTargets)
{
    startGame();
    put(players[1], "Test Bear", ZoneNames::TABLE);
    for (const char *name : {"Test Cheap Smite", "Test Modal", "Test Ember // Test Frost"}) {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr) << name;
        Response_ValidTargets r;
        ASSERT_EQ(query(players[0], spell, r), Response::RespOk) << name;
        EXPECT_EQ(r.status(), Response_ValidTargets::UNSUPPORTED) << name << ": " << r.reason();
        EXPECT_FALSE(r.reason().empty());
        EXPECT_EQ(r.legal_cards_size(), 0);
    }
}

TEST_F(CardEffectsTest, QueryDoesNotChangeWhatResolveRefuses)
{
    startGame();
    Server_Card *theirs = put(players[1], "Test Ward Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Smite", ZoneNames::STACK);
    Response_ValidTargets r;
    ASSERT_EQ(query(players[0], spell, r), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, theirs), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], spell, ges), Response::RespContextError);
    EXPECT_TRUE(refusalOf(ges).contains("Hexproof")) << refusalOf(ges).toStdString();
}

TEST_F(PtStaticsTest, ChangelingGetsATribalAnthem)
{
    startGame();
    enter(players[0], "Test Elf Lord");
    Server_Card *morpher = enter(players[0], "Test Morpher");
    EXPECT_EQ(pt(morpher), "2/2");
}

TEST_F(PtStaticsTest, SelfPumpCountsOtherCreatures)
{
    startGame();
    Server_Card *pumper = enter(players[0], "Test Pumper");
    EXPECT_EQ(pt(pumper), "1/1");
    Server_Card *bear = enter(players[0], "Test Bear");
    EXPECT_EQ(pt(pumper), "2/1");
    EXPECT_EQ(pt(bear), "2/2");
    enter(players[1], "Test Bear");
    EXPECT_EQ(pt(pumper), "2/1");
}

TEST_F(PtStaticsTest, ATypeChangingStaticSendsTypeDependentCardsToManual)
{
    startGame();
    Server_Card *swarm = enter(players[0], "Test Swarm");
    ASSERT_EQ(pt(swarm), "1/1");
    enter(players[0], "Test Reshaper");
    EXPECT_EQ(pt(swarm), "*/*"); // the count can't be trusted, so the printed value comes back
}

TEST_F(PtStaticsTest, ACdaCardMadeManualByAnUnknownAnthemShowsItsPrintedPt)
{
    startGame();
    Server_Card *swarm = enter(players[0], "Test Swarm");
    ASSERT_EQ(pt(swarm), "1/1");
    enter(players[0], "Test Oddity"); // an anthem the server can't evaluate
    EXPECT_EQ(pt(swarm), "*/*");
}

class NamedCountersTest : public PtStaticsTest
{
protected:
    Response::ResponseCode
    setNamed(Server_Player *player, const Server_Card *card, const char *type, int value, GameEventStorage &ges)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
        cmd->set_zone(ZoneNames::TABLE);
        cmd->set_card_id(card->getId());
        cmd->set_counter_id(0); // ignored when a type is given
        cmd->set_counter_type(type);
        cmd->set_counter_value(value);
        return send(player, command, ges);
    }
    Response::ResponseCode setNamed(Server_Player *player, const Server_Card *card, const char *type, int value)
    {
        GameEventStorage ges;
        return setNamed(player, card, type, value, ges);
    }
};

TEST_F(NamedCountersTest, PlusAndMinusCountersMoveProgrammedPT)
{
    startGame();
    Server_Card *bear = enter(players[0], "Test Bear");
    ASSERT_EQ(pt(bear), "2/2");
    ASSERT_EQ(setNamed(players[0], bear, "+1/+1", 2), Response::RespOk);
    EXPECT_EQ(pt(bear), "4/4");
    ASSERT_EQ(setNamed(players[0], bear, "-1/-1", 1), Response::RespOk);
    EXPECT_EQ(pt(bear), "3/3");
    EXPECT_EQ(bear->getCounter(101), 0); // CR 704.5q: one pair annihilated
    ASSERT_EQ(setNamed(players[0], bear, "+1/+1", 0), Response::RespOk);
    EXPECT_EQ(pt(bear), "2/2");
    ASSERT_EQ(setNamed(players[0], bear, "-1/-1", 1), Response::RespOk);
    EXPECT_EQ(pt(bear), "1/1");
    ASSERT_EQ(setNamed(players[0], bear, "-1/-1", 0), Response::RespOk);
    EXPECT_EQ(pt(bear), "2/2");
}

TEST_F(NamedCountersTest, CountersStackWithAnAnthem)
{
    startGame();
    enter(players[0], "Test Banner");
    Server_Card *bear = enter(players[0], "Test Bear");
    ASSERT_EQ(pt(bear), "3/3");
    ASSERT_EQ(setNamed(players[0], bear, "p1p1", 1), Response::RespOk); // Forge's name
    EXPECT_EQ(pt(bear), "4/4");
    EXPECT_EQ(bear->getCounter(100), 1);
}

TEST_F(NamedCountersTest, UnnamedCountersDoNotTouchPT)
{
    startGame();
    Server_Card *bear = enter(players[0], "Test Bear");
    GameEventStorage ges;
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_id(bear->getId());
    cmd->set_counter_id(1);
    cmd->set_counter_value(4);
    ASSERT_EQ(send(players[0], command, ges), Response::RespOk);
    EXPECT_EQ(bear->getCounter(1), 4);
    EXPECT_TRUE(bear->getCounterType(1).isEmpty());
    EXPECT_EQ(pt(bear), "2/2");
    EXPECT_TRUE(ptEvents(ges).isEmpty());
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_SetCardCounter::ext)) {
            EXPECT_FALSE(event.GetExtension(Event_SetCardCounter::ext).has_counter_type());
        }
    }
}

TEST_F(NamedCountersTest, EventAndCardInfoCarryTheType)
{
    startGame();
    Server_Card *walker = enter(players[0], "Test Bear");
    GameEventStorage ges;
    ASSERT_EQ(setNamed(players[0], walker, "loyalty", 3, ges), Response::RespOk);
    bool seen = false;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_SetCardCounter::ext)) {
            const auto &e = event.GetExtension(Event_SetCardCounter::ext);
            EXPECT_EQ(e.counter_id(), 102);
            EXPECT_EQ(e.counter_value(), 3);
            EXPECT_EQ(e.counter_type(), "loyalty");
            seen = true;
        }
    }
    EXPECT_TRUE(seen);
    // What a reconnecting client is sent.
    ServerInfo_Card info;
    walker->getInfo(&info);
    ASSERT_EQ(info.counter_list_size(), 1);
    EXPECT_EQ(info.counter_list(0).id(), 102);
    EXPECT_EQ(info.counter_list(0).counter_type(), "loyalty");
    // Planeswalker with a second named counter keeps both apart.
    ASSERT_EQ(setNamed(players[0], walker, "shield", 1), Response::RespOk);
    EXPECT_EQ(walker->getCounter(102), 3);
    EXPECT_EQ(walker->getCounter(106), 1);
}

TEST_F(NamedCountersTest, CustomTypesGetStableIdsAboveTwoHundred)
{
    startGame();
    Server_Card *bear = enter(players[0], "Test Bear");
    ASSERT_EQ(setNamed(players[0], bear, "Brick", 2), Response::RespOk);
    ASSERT_EQ(setNamed(players[0], bear, "Gold", 1), Response::RespOk);
    const int brick = bear->counterIdForType("brick");
    const int gold = bear->counterIdForType("gold");
    EXPECT_GE(brick, 200);
    EXPECT_GE(gold, 200);
    EXPECT_NE(brick, gold);
    EXPECT_EQ(bear->getCounter(brick), 2);
    EXPECT_EQ(bear->getCounterType(brick), "brick");
    ASSERT_EQ(setNamed(players[0], bear, "brick", 5), Response::RespOk);
    EXPECT_EQ(bear->getCounter(brick), 5);
    EXPECT_EQ(pt(bear), "2/2");
}

TEST_F(NamedCountersTest, UndoResolveRestoresNamedCounters)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(setNamed(players[1], bear, "+1/+1", 2), Response::RespOk);
    ASSERT_EQ(setNamed(players[1], bear, "Brick", 3), Response::RespOk);
    const int brick = bear->counterIdForType("brick");
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], spell, resolveGes), Response::RespOk);
    ASSERT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    Server_Card *restored = zone(players[1], ZoneNames::TABLE)->getCard(bear->getId());
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(restored->getCounter(100), 2);
    EXPECT_EQ(restored->getCounterType(100), "+1/+1");
    EXPECT_EQ(restored->getCounter(brick), 3);
    EXPECT_EQ(restored->getCounterType(brick), "brick");
    EXPECT_EQ(restored->getPT(), "4/4");
}

TEST_F(NamedCountersTest, LeavingTheBattlefieldClearsNamedCounters)
{
    startGame();
    Server_Card *bear = enter(players[0], "Test Bear");
    ASSERT_EQ(setNamed(players[0], bear, "Brick", 3), Response::RespOk);
    leave(players[0], bear);
    for (Server_Card *card : zone(players[0], ZoneNames::GRAVE)->getCards()) {
        EXPECT_TRUE(card->getCounters().isEmpty());
        EXPECT_TRUE(card->getCounterTypes().isEmpty());
    }
}

TEST_F(NamedCountersTest, PlainCanonicalIdsAreNamedAndChangePT)
{
    startGame();
    Server_Card *bear = enter(players[0], "Test Bear");
    GameEventStorage ges;
    GameCommand command;
    auto *cmd = command.MutableExtension(Command_SetCardCounter::ext);
    cmd->set_zone(ZoneNames::TABLE);
    cmd->set_card_id(bear->getId());
    cmd->set_counter_id(100);
    cmd->set_counter_value(3);
    ASSERT_EQ(send(players[0], command, ges), Response::RespOk);
    EXPECT_EQ(bear->getCounter(100), 3);
    EXPECT_EQ(bear->getCounterType(100), QStringLiteral("+1/+1"));
    EXPECT_EQ(pt(bear), "5/5");
    cmd->set_counter_id(101);
    ASSERT_EQ(send(players[0], command, ges), Response::RespOk);
    EXPECT_EQ(pt(bear), "2/2");
}

TEST_F(NamedCountersTest, UndoKeepsDynamicCounterIdsStable)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(bear, nullptr);
    ASSERT_EQ(setNamed(players[1], bear, "Brick", 2), Response::RespOk);
    ASSERT_EQ(setNamed(players[1], bear, "Gold", 4), Response::RespOk);
    const int gold = bear->counterIdForType("gold");
    ASSERT_GE(gold, 200);
    ASSERT_EQ(setNamed(players[1], bear, "Brick", 0), Response::RespOk); // frees the lower id
    ASSERT_EQ(bear->counterIdForType("gold"), gold);
    Server_Card *spell = put(players[0], "Test Purge", ZoneNames::STACK);
    GameEventStorage resolveGes;
    ASSERT_EQ(resolve(players[0], spell, resolveGes), Response::RespOk);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    Server_Card *restored = zone(players[1], ZoneNames::TABLE)->getCard(bear->getId());
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(restored->getCounter(gold), 4);
    EXPECT_EQ(restored->getCounterType(gold), "gold");
    EXPECT_EQ(restored->getCounters().size(), 1);
}

/// VALAKUT-PROMPT: Valakut Awakening (sorcery-like front // land back), read from the Forge-syntax scripts, cast from
/// hand.
class ValakutTest : public PromptTest
{
protected:
    /// Registers the real script under the name of a scriptless deck card ("Mystery Card"), so the deck stays
    /// unchanged.
    bool loadValakut()
    {
        const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
        QFile f(folder + "/v/valakut_awakening_valakut_stoneforge.txt");
        if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
            return false;
        }
        QString text = QString::fromUtf8(f.readAll());
        text.replace("Name:Valakut Awakening", "Name:Mystery Card");
        server.library.addScript("v/valakut.txt", text);
        return true;
    }
};

TEST_F(ValakutTest, PutsPickedCardsOnTheBottomThenDrawsOneMore)
{
    if (!loadValakut()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    dealForests(3);
    Server_Card *spell = put(players[0], "Mystery Card", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = count(players[0], ZoneNames::HAND);
    const int deck = count(players[0], ZoneNames::DECK);
    ASSERT_EQ(hand, 3);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(refusalOf(ges), QString());
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_TRUE(request.has_prompt()) << "no prompt; spell zone: " << spell->getZone()->getName().toStdString();
    EXPECT_EQ(request.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    EXPECT_EQ(request.prompt().options_size(), 3);
    EXPECT_EQ(request.prompt().max(), 3);
    GameEventStorage ges2;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {0, 1}, ges2), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand - 2 + 3); // two to the bottom, then 2 + 1 draws
    EXPECT_EQ(count(players[0], ZoneNames::DECK), deck + 2 - 3);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Mystery Card"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 0);
}

TEST_F(ValakutTest, PickingNothingDrawsOne)
{
    if (!loadValakut()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    dealForests(3);
    Server_Card *spell = put(players[0], "Mystery Card", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = count(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_TRUE(request.has_prompt());
    GameEventStorage ges2;
    ASSERT_EQ(answer(players[0], request.prompt().prompt_id(), {}, ges2), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand + 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Mystery Card"), 1);
}

TEST_F(ValakutTest, ALandFaceOnTheStackStillResolvesTheCastFront)
{
    if (!loadValakut()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    dealForests(3);
    Server_Card *spell = put(players[0], "Mystery Card", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    spell->setActiveFace("Valakut Stoneforge"); // a land is never cast: the spell on the stack is the front face
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_TRUE(requestOf(ges).has_prompt());
    EXPECT_EQ(count(players[0], ZoneNames::TABLE), 0);
}

/// DESTROYALL-COLOR: real Forge mass-destroy scripts with colour selectors, registered under the deck's scriptless
/// "Mystery Card". Test Bear is green (mana cost 1 G); Test Golem is colourless and indestructible.
class ColorMassTest : public CardEffectsTest
{
protected:
    bool loadReal(const QString &file, const QString &name)
    {
        const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
        QFile f(folder + "/" + file);
        if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
            return false;
        }
        QString text = QString::fromUtf8(f.readAll());
        text.replace("Name:" + name, "Name:Mystery Card");
        server.library.addScript("c/color_mass.txt", text);
        return true;
    }
};

TEST_F(ColorMassTest, PositiveColorSelectorDestroysOnlyThatColourAndUndoRestores)
{
    if (!loadReal("p/perish.txt", "Perish")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Mystery Card", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 0);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 1);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 0);
}

TEST_F(ColorMassTest, ColourOfAnotherColourSpared)
{
    if (!loadReal("c/cleanse.txt", "Cleanse")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Mystery Card", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::TABLE, "Test Bear"), 1);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Mystery Card"), 1);
}

TEST_F(ColorMassTest, NonColorSelectorDestroysEverythingElse)
{
    if (!loadReal("m/mass_calcify.txt", "Mass Calcify")) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    put(players[0], "Test Bear", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Mystery Card", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::GRAVE, "Test Bear"), 1);
    EXPECT_EQ(count(players[1], ZoneNames::GRAVE, "Test Bear"), 1);
}

/// EXPR-GREATEST-POWER: the real script of a charm whose draw mode counts the greatest power among non-Human creatures
/// you control, registered under the name of a scriptless deck card.
TEST_F(PromptTest, RealGreatestPowerNonHumanCharmDrawsThatMany)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    QFile f(folder + "/r/return_of_the_wildspeaker.txt");
    if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    QString text = QString::fromUtf8(f.readAll());
    text.replace("Name:Return of the Wildspeaker", "Name:Mystery Card");
    server.library.addScript("r/real_wildspeaker.txt", text);
    startGame();
    // The client sets a permanent's P/T when it enters, so do the same here.
    put(players[0], "Test Hulk", ZoneNames::TABLE)->setPT("6/6"); // Human: excluded
    put(players[0], "Test Elfling", ZoneNames::TABLE)->setPT("3/3");
    put(players[0], "Test Bear", ZoneNames::TABLE)->setPT("2/2");
    put(players[1], "Test Titan", ZoneNames::TABLE)->setPT("4/4"); // the opponent's does not count
    Server_Card *spell = put(players[0], "Mystery Card", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    const int hand = count(players[0], ZoneNames::HAND);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(refusalOf(ges), QString());
    const Event_PromptRequest request = requestOf(ges);
    ASSERT_TRUE(request.has_prompt());
    EXPECT_EQ(request.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    GameEventStorage ges2;
    const Response::ResponseCode answered = answer(players[0], request.prompt().prompt_id(), {0}, ges2);
    EXPECT_EQ(refusalOf(ges2), QString());
    ASSERT_EQ(answered, Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand + 3);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(count(players[0], ZoneNames::HAND), hand);
}

TEST_F(CardEffectsTest, ManualTokenTypesResolveDisambiguatedCustomAndCollisionCases)
{
    server.library.addTokenScript(
        "w_1_1_soldier", "Name:Soldier Token\nManaCost:no cost\nColors:white\nTypes:Creature Soldier\nPT:1/1\n");
    server.library.addTokenScript(
        "w_1_1_e_soldier",
        "Name:Soldier Token\nManaCost:no cost\nColors:white\nTypes:Enchantment Creature Soldier\nPT:1/1\n");
    server.library.addTokenScript("c_a_blood_draw", "Name:Blood Token\nManaCost:no cost\nTypes:Artifact Blood\n");
    server.library.addScript(
        "flesh_blood", "Name:Test Sorcery Alpha\nManaCost:3 B G\nTypes:Sorcery\nAlternateMode:Split\n\nALTERNATE\n\n"
                       "Name:Blood\nManaCost:R G\nTypes:Sorcery\n");
    server.library.addScript("llanowar_elves",
                             "Name:Test Creature Bravo\nManaCost:G\nTypes:Creature Elf Druid\nPT:1/1\n");
    server.library.addTokenScript(
        "g_1_1_elf_druid_llanowar",
        "Name:Test Creature Bravo\nManaCost:no cost\nColors:green\nTypes:Creature Elf Druid\nPT:1/1\n");
    startGame();

    auto createManual = [&](const QString &name, const QString &color, const QString &pt, const QString &types,
                            bool faceDown = false) -> Server_Card * {
        Command_CreateToken cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_name(name.toStdString());
        if (!color.isEmpty()) {
            cmd.set_color(color.toStdString());
        }
        if (!pt.isEmpty()) {
            cmd.set_pt(pt.toStdString());
        }
        cmd.set_destroy_on_zone_change(true);
        cmd.set_face_down(faceDown);
        if (!types.isEmpty()) {
            cmd.set_types(types.toStdString());
        }
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(players[0]->cmdCreateToken(cmd, rc, ges), Response::RespOk);
        return zone(players[0], ZoneNames::TABLE)->getCards().last();
    };

    // 1. Ambiguous 1/1 white Soldier without explicit types stays unknown; with types resolves cleanly
    Server_Card *ambigSoldier = createManual("Soldier", "w", "1/1", "");
    EXPECT_TRUE(ambigSoldier->getTokenScript().isEmpty());
    EXPECT_TRUE(ambigSoldier->getManualTypes().isEmpty());
    EXPECT_FALSE(serverrules::factsOf(server.library, ambigSoldier, true).typesKnown);

    Server_Card *enchSoldier =
        createManual("Soldier", "w", "1/1", QString::fromUtf8("Token Enchantment Creature \u2014 Soldier"));
    EXPECT_EQ(enchSoldier->getTokenScript(), "w_1_1_e_soldier");
    const rules::CardFacts enchFacts = serverrules::factsOf(server.library, enchSoldier, true);
    EXPECT_TRUE(enchFacts.typesKnown);
    EXPECT_EQ(enchFacts.types, (QStringList{"Enchantment", "Creature", "Soldier"}));

    // 2. Custom unscripted token carries explicit types, colorlessness, and cmc 0
    Server_Card *widget = createManual("Widget", "", "", "Artifact Contraption");
    EXPECT_EQ(widget->getManualTypes(), (QStringList{"Artifact", "Contraption"}));
    const rules::CardFacts widgetFacts = serverrules::factsOf(server.library, widget, true);
    EXPECT_TRUE(widgetFacts.typesKnown);
    EXPECT_EQ(widgetFacts.types, (QStringList{"Artifact", "Contraption"}));
    EXPECT_TRUE(widgetFacts.colorsKnown);
    EXPECT_TRUE(widgetFacts.colors.isEmpty());
    EXPECT_TRUE(widgetFacts.cmcKnown);
    EXPECT_EQ(widgetFacts.cmc, 0);

    // 3. Collision guard: manual "Blood" matches Blood token script rather than split sorcery half "Flesh // Blood"
    Server_Card *blood = createManual("Blood", "", "", "");
    EXPECT_EQ(blood->getTokenScript(), "c_a_blood_draw");
    const rules::CardFacts bloodFacts = serverrules::factsOf(server.library, blood, true);
    EXPECT_TRUE(bloodFacts.typesKnown);
    EXPECT_EQ(bloodFacts.types, (QStringList{"Artifact", "Blood"}));

    // 4. Real permanent clone keeps cardsfolder face rather than overriding with token script
    Server_Card *elfClone = createManual("Test Creature Bravo", "g", "1/1", "");
    EXPECT_TRUE(elfClone->getTokenScript().isEmpty());
    EXPECT_TRUE(elfClone->getManualTypes().isEmpty());
    const rules::CardFacts elfFacts = serverrules::factsOf(server.library, elfClone, true);
    EXPECT_TRUE(elfFacts.typesKnown);
    EXPECT_EQ(elfFacts.types, (QStringList{"Creature", "Elf", "Druid"}));

    // 5. Face-down manual token ignores types and stays a face-down 2/2 colorless Creature
    Server_Card *faceDownToken =
        createManual("Soldier", "w", "1/1", QString::fromUtf8("Artifact Creature \u2014 Soldier"), true);
    EXPECT_TRUE(faceDownToken->getTokenScript().isEmpty());
    EXPECT_TRUE(faceDownToken->getManualTypes().isEmpty());
    const rules::CardFacts downFacts = serverrules::factsOf(server.library, faceDownToken, true);
    EXPECT_TRUE(downFacts.typesKnown);
    EXPECT_EQ(downFacts.types, (QStringList{"Creature"}));
    EXPECT_TRUE(downFacts.colors.isEmpty());
}

/// PUTCOUNTER-NUM: the real Ruinous Intrusion script (exile an artifact, then put X +1/+1 counters on a creature you
/// control, X the exiled permanent's mana value) under the deck's scriptless "Mystery Card". Test Golem costs 4.
class PutCounterNumTest : public CardEffectsTest
{
protected:
    bool loadReal()
    {
        const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
        QFile f(folder + "/r/ruinous_intrusion.txt");
        if (folder.isEmpty() || !f.open(QIODevice::ReadOnly)) {
            return false;
        }
        QString text = QString::fromUtf8(f.readAll());
        text.replace("Name:Ruinous Intrusion", "Name:Mystery Card");
        server.library.addScript("r/putcounter_num.txt", text);
        return true;
    }
    static int plusCounters(const Server_Card *card)
    {
        const int id = card->counterIdForType(QStringLiteral("+1/+1"));
        return id < 0 ? 0 : card->getCounter(id);
    }
};

TEST_F(PutCounterNumTest, CountersEqualTheExiledPermanentsManaValueAndUndoRestores)
{
    if (!loadReal()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame();
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Mystery Card", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 0);
    Server_Card *counted = zone(players[0], ZoneNames::TABLE)->getCard(bear->getId());
    ASSERT_NE(counted, nullptr);
    EXPECT_EQ(plusCounters(counted), 4);
    GameEventStorage undoGes;
    ASSERT_EQ(undoResolve(players[0], undoGes), Response::RespOk);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 1);
    Server_Card *restored = zone(players[0], ZoneNames::TABLE)->getCard(bear->getId());
    ASSERT_NE(restored, nullptr);
    EXPECT_EQ(plusCounters(restored), 0);
}

TEST_F(PutCounterNumTest, AutomationOffLeavesTheSpellManual)
{
    if (!loadReal()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    startGame(false);
    Server_Card *golem = put(players[1], "Test Golem", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Mystery Card", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    ASSERT_EQ(arrow(players[0], spell, golem), Response::RespOk);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(count(players[1], ZoneNames::TABLE, "Test Golem"), 1);
    EXPECT_EQ(plusCounters(zone(players[0], ZoneNames::TABLE)->getCard(bear->getId())), 0);
}

} // namespace
