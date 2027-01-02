/** @file rules_recompute_perf_test.cpp
 *  @brief Regression test and latency benchmark for large 4-player Commander boards.
 *         Ensures per-command rules recomputation stays fast (~sub-millisecond) as battlefield and graveyard counts
 *         grow, and read-only query commands skip full-board recomputation.
 *  @ingroup Tests
 */

#include "../support/sanitizer.h"
#include "game/effect_handler.h"
#include "game/effect_support_counter_mill.h"
#include "game/effect_support_draw.h"
#include "game/effect_support_replacement_gates.h"
#include "game/game_config.h"
#include "game/game_state_snapshot.h"
#include "game/server_buff_store.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_cast_restrictions.h"
#include "game/server_combat.h"
#include "game/server_combat_restrictions.h"
#include "game/server_counter.h"
#include "game/server_eval_cache.h"
#include "game/server_game.h"
#include "game/server_granted_abilities.h"
#include "game/server_keyword_statics.h"
#include "game/server_lost_abilities.h"
#include "game/server_mana.h"
#include "game/server_phasing.h"
#include "game/server_player.h"
#include "game/server_rules_support.h"
#include "game/server_turn_service.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <QHash>
#include <QList>
#include <QString>
#include <chrono>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/card_attributes.pb.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_attach_card.pb.h>
#include <libcockatrice/protocol/pb/command_confirm_combat.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deal_combat_damage.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_declare_attacker.pb.h>
#include <libcockatrice/protocol/pb/command_declare_blocker.pb.h>
#include <libcockatrice/protocol/pb/command_game_say.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_card_support.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_attr.pb.h>
#include <libcockatrice/protocol/pb/command_set_phase_stops.pb.h>
#include <libcockatrice/protocol/pb/command_tap_for_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_card_effects_changed.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_card_support.pb.h>
#include <libcockatrice/protocol/pb/response_combat_damage_plan.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_card_mana.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/board_overlay.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/valid_selector.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>
#include <memory>
#include <optional>
#include <tuple>

// RNG_Abstract *rng is provided by movecard_rng.cpp (see CMakeLists.txt).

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
    {"test_forest", "Name:Test Forest\nTypes:Basic Land Forest\n"},
    {"test_mana_elf", "Name:Test Mana Elf\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"
                      "A:AB$ Mana | Cost$ T | Produced$ G | SpellDescription$ Add {G}.\n"},
    {"test_gated_banner", "Name:Test Gated Banner\nManaCost:2 W\nTypes:Enchantment\n"
                          "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddType$ Soldier | "
                          "IsPresent$ Enchantment.YouCtrl | PresentCompare$ GE1\n"},
    {"test_self_namer", "Name:Test Self Namer\nManaCost:1 R\nTypes:Creature Goblin\nPT:1/1\n"
                        "S:Mode$ Continuous | AffectedDefined$ Self | Affected$ Creature | SetName$ Foo\n"},
    {"test_foo_lord", "Name:Test Foo Lord\nManaCost:1 U\nTypes:Enchantment\n"
                      "S:Mode$ Continuous | Affected$ Creature.namedFoo | AddKeyword$ Flying\n"},
    {"test_mana_crown", "Name:Test Mana Crown\nManaCost:1 G\nTypes:Enchantment\n"
                        "S:Mode$ Continuous | Affected$ Creature.hasManaAbility | AddType$ Druid\n"},
    {"test_totem", "Name:Test Totem\nManaCost:3\nTypes:Artifact\n"
                   "S:Mode$ CantBeActivated | ValidCard$ Creature | ValidSA$ Activated\n"},
    {"test_torment", "Name:Test Torment\nManaCost:2 B\nTypes:Enchantment\nS:Mode$ WitherDamage\n"},
    {"test_bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"test_flyer", "Name:Test Flyer\nManaCost:2 U\nTypes:Creature Bird\nPT:2/1\nK:Flying\n"},
    {"test_anthem", "Name:Test Anthem\nManaCost:1 W W\nTypes:Enchantment\n"
                    "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1\n"},
    {"test_haste_aura", "Name:Test Haste Banner\nManaCost:2 R\nTypes:Enchantment\n"
                        "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Haste\n"},
    {"test_watcher",
     "Name:Test Watcher\nManaCost:2 B\nTypes:Enchantment\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature | Execute$ TrigGain\n"
     "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"test_bolt", "Name:Test Bolt\nManaCost:R\nTypes:Instant\n"
                  "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 3\n"},
    {"test_suppressor",
     "Name:Test Suppressor\nManaCost:1 U\nTypes:Enchantment Aura\nK:Enchant:Creature\n"
     "S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | RemoveAllAbilities$ True\n"},
    {"test_vanilla_zero", "Name:Test Vanilla Zero\nManaCost:0\nTypes:Creature Spirit\nPT:0/0\n"},
    {"test_swamp_maker", "Name:Test Swamp Maker\nTypes:Legendary Land\n"
                         "S:Mode$ Continuous | Affected$ Land | AddType$ Swamp\n"},
    {"test_ooze_banner",
     "Name:Test Ooze Banner\nManaCost:3 G G\nTypes:Enchantment\n"
     "S:Mode$ Continuous | Affected$ Creature.YouCtrl | SetPower$ 6 | SetToughness$ 6 | AddType$ Ooze\n"},
    {"test_cost_reducer", "Name:Test Cost Reducer\nManaCost:3\nTypes:Artifact\n"
                          "S:Mode$ ReduceCost | ValidCard$ Card.White | Type$ Spell | Activator$ You | Amount$ 1\n"},
    {"test_x_spell", "Name:Test X Spell\nManaCost:X W W\nTypes:Instant\n"
                     "A:SP$ GainLife | Defined$ You | LifeAmount$ X\nSVar:X:Count$xPaid\n"},
    {"test_single_choice_lord", "Name:Test Single Choice Lord\nManaCost:2 G\nTypes:Enchantment\n"
                                "K:ETBReplacement:Other:ChooseCT\n"
                                "SVar:ChooseCT:DB$ ChooseType | Type$ Creature | ValidTypes$ Elf\n"
                                "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddType$ ChosenType\n"},
    {"test_elf_tapped_watcher",
     "Name:Test Elf Tapped Watcher\nManaCost:1 W\nTypes:Enchantment\n"
     "R:Event$ Moved | ValidCard$ Creature.Elf+YouCtrl | Destination$ Battlefield | ReplaceWith$ ETBTapped\n"
     "SVar:ETBTapped:DB$ Tap | Defined$ ReplacedCard | ETB$ True\n"},
    {"test_grave_trigger_grant",
     "Name:Test Grave Trigger Grant\nManaCost:2 B\nTypes:Creature Zombie\nPT:2/2\n"
     "S:Mode$ Continuous | EffectZone$ Graveyard | Affected$ Creature.YouCtrl | AddTrigger$ T | AddSVar$ A\n"
     "SVar:T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ A\n"
     "SVar:A:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    {"test_token_flood", "Name:Test Token Flood\nManaCost:6 W\nTypes:Sorcery\n"
                         "A:SP$ Token | TokenScript$ w_1_1_test | TokenAmount$ 50\n"},
    {"test_devotion_god",
     "Name:Test Devotion God\nManaCost:3 G W\nTypes:Legendary Enchantment Creature God\nPT:6/7\nK:Indestructible\n"
     "S:Mode$ Continuous | AffectedDefined$ Self | RemoveType$ Creature | CheckSVar$ X | SVarCompare$ LT7\n"
     "SVar:X:Count$DevotionDual.Green.White\n"},
    // A type grant whose Affected$ reads greatestPower (CR 613.1d, 613.4) needs the board's power extremes.
    {"test_mightiest_crown", "Name:Test Mightiest Crown\nManaCost:2 R\nTypes:Enchantment\n"
                             "S:Mode$ Continuous | Affected$ Creature.greatestPower | AddType$ Giant\n"},
    {"test_vampire", "Name:Test Vampire\nManaCost:2 B\nTypes:Creature Vampire\nPT:2/3\nK:Lifelink\n"},
    {"test_witherer", "Name:Test Witherer\nManaCost:1 B\nTypes:Creature Elemental\nPT:2/2\nK:Wither\n"},
    {"test_striker", "Name:Test Striker\nManaCost:1 W\nTypes:Creature Knight\nPT:2/2\nK:First Strike\n"},
    {"test_damage_watcher",
     "Name:Test Damage Watcher\nManaCost:2 R\nTypes:Enchantment\n"
     "T:Mode$ DamageDone | ValidSource$ Creature.YouCtrl | ValidTarget$ Creature,Player | CombatDamage$ True | "
     "TriggerZones$ Battlefield | Execute$ TrigGain\n"
     "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ TriggerCount$DamageAmount\n"},
    // Its own keyword hangs on a count over the board (Tom Bombadil).
    {"test_lore_keeper",
     "Name:Test Lore Keeper\nManaCost:2 G\nTypes:Creature Bard\nPT:2/2\n"
     "S:Mode$ Continuous | AffectedDefined$ Self | AddKeyword$ Indestructible | CheckSVar$ X | SVarCompare$ GE4\n"
     "SVar:X:Count$Valid Creature.YouCtrl\n"},
    {"test_keyword_lord", "Name:Test Keyword Lord\nManaCost:2 W W\nTypes:Creature Angel\nPT:3/4\nK:Flying\n"
                          "S:Mode$ Continuous | Affected$ Creature.YouCtrl+Other | AddKeyword$ Hexproof\n"},
    {"test_starfield", "Name:Test Starfield\nManaCost:4 W\nTypes:Enchantment\n"
                       "S:Mode$ Continuous | IsPresent$ Enchantment.YouCtrl | PresentCompare$ GE5 | "
                       "Affected$ Enchantment.YouCtrl+nonAura+Other | SetPower$ AffectedX | SetToughness$ AffectedX | "
                       "AddType$ Creature\n"
                       "SVar:AffectedX:Count$CardManaCost\n"},
    {"test_shockland", "Name:Test Shockland\nManaCost:no cost\nTypes:Land Island Swamp\n"
                       "R:Event$ Moved | ValidCard$ Card.Self | Destination$ Battlefield | ReplaceWith$ DBTap | "
                       "ReplacementResult$ Updated\n"
                       "SVar:DBTap:DB$ Tap | ETB$ True | Defined$ Self | UnlessCost$ PayLife<2> | UnlessPayer$ You\n"},
    {"test_etb_other_counter",
     "Name:Test Etb Other Counter\nManaCost:2 G\nTypes:Enchantment\n"
     "K:ETBReplacement:Other:AddP1:Mandatory:Battlefield:Creature.YouCtrl\n"
     "SVar:AddP1:DB$ PutCounter | Defined$ ReplacedCard | CounterType$ P1P1 | CounterNum$ 1 | ETB$ True\n"},
    {"test_remove_flying", "Name:Test Remove Flying\nManaCost:1 G\nTypes:Enchantment\n"
                           "S:Mode$ Continuous | Affected$ Creature | RemoveKeyword$ Flying\n"},
    {"test_avernus_chain",
     "Name:Test Avernus Chain\nManaCost:3 R\nTypes:Sorcery\n"
     "A:SP$ Token | TokenOwner$ Player | TokenAmount$ 10 | TokenScript$ w_1_1_test | SubAbility$ DBDmg\n"
     "SVar:DBDmg:DB$ DealDamage | Defined$ Player | NumDmg$ 3\n"},
    {"test_crescendo", "Name:Test Crescendo\nManaCost:X W W\nTypes:Instant\n"
                       "A:SP$ Token | TokenAmount$ X | TokenScript$ w_1_1_test | SubAbility$ DBPumpAll\n"
                       "SVar:DBPumpAll:DB$ PumpAll | ValidCards$ Creature.YouCtrl | KW$ Indestructible\n"
                       "SVar:X:Count$xPaid\n"},
    {"test_token_doubler",
     "Name:Test Token Doubler\nManaCost:3 W W\nTypes:Enchantment\n"
     "R:Event$ CreateToken | ActiveZones$ Battlefield | ValidToken$ Card.YouCtrl | ReplaceWith$ DoubleToken\n"
     "SVar:DoubleToken:DB$ ReplaceToken | Type$ Amount\n"},
    {"test_dies_watcher", "Name:Test Dies Watcher\nManaCost:1 B\nTypes:Creature Vampire\nPT:1/1\n"
                          "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature | "
                          "TriggerZones$ Battlefield | Execute$ TrigGain\n"
                          "SVar:TrigGain:DB$ GainLife | Defined$ You | LifeAmount$ 1\n"},
    // Made-up replacement carriers the server can't apply (a draw body and a move body, on a card or an Effect).
    {"test_draw_stopper", "Name:Test Draw Stopper\nManaCost:2 U\nTypes:Enchantment\n"
                          "R:Event$ Draw | ActiveZones$ Battlefield | ValidPlayer$ You | ReplaceWith$ Mystery\n"
                          "SVar:Mystery:DB$ Dig | DigNum$ 1\n"},
    {"test_ag2_marshal", "Name:Test Ag2 Marshal\nManaCost:1 R\nTypes:Enchantment\n"
                         "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ AgMust\n"
                         "SVar:AgMust:Mode$ MustAttack | ValidCreature$ Card.Self\n"},
    {"test_ag2_compel", "Name:Test Ag2 Compel\nManaCost:1 R\nTypes:Instant\n"
                        "A:SP$ Animate | ValidTgts$ Creature | staticAbilities$ AgMust\n"
                        "SVar:AgMust:Mode$ MustAttack | ValidCreature$ Card.Self\n"},
    {"test_move_stopper", "Name:Test Move Stopper\nManaCost:2 B\nTypes:Enchantment\n"
                          "R:Event$ Moved | ValidCard$ Creature | Destination$ Graveyard | ReplaceWith$ Mystery\n"
                          "SVar:Mystery:DB$ Dig | DigNum$ 1\n"},
    // Cryptolith Rite, and an Aura-shaped line that only its own permanent can meet
    {"test_ability_rite", "Name:Test Ability Rite\nManaCost:1 G\nTypes:Enchantment\n"
                          "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddAbility$ AnyMana\n"
                          "SVar:AnyMana:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 1\n"},
    {"test_self_pinger", "Name:Test Self Pinger\nManaCost:1 R\nTypes:Creature Goblin\nPT:1/1\n"
                         "S:Mode$ Continuous | Affected$ Card.Self | AddAbility$ Ping\n"
                         "SVar:Ping:AB$ DealDamage | Cost$ T | ValidTgts$ Any | NumDmg$ 1\n"},
    {"test_taint", "Name:Test Taint\nManaCost:2 B\nTypes:Enchantment\n"
                   "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidCard$ Land | ReplaceWith$ ProduceB\n"
                   "SVar:ProduceB:DB$ ReplaceMana | ReplaceMana$ B\n"},
    {"test_move_effect", "Name:Test Move Effect\nManaCost:1 U\nTypes:Sorcery\n"
                         "A:SP$ Effect | ReplacementEffects$ Odd | Duration$ EOT\n"
                         "SVar:Odd:Event$ Moved | ValidCard$ Card | Destination$ Graveyard | ReplaceWith$ Away\n"
                         "SVar:Away:DB$ ChangeZone | Origin$ All | Destination$ Exile | Defined$ ReplacedCard\n"},
    // A counter line the server applies and one it can't, about your creatures and +1/+1 counters.
    {"test_counter_scales", "Name:Test Counter Scales\nManaCost:G\nTypes:Enchantment\n"
                            "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ "
                            "Creature.YouCtrl+inZoneBattlefield | ValidCounterType$ P1P1 | ReplaceWith$ More\n"
                            "SVar:More:DB$ ReplaceCounter | ValidCounterType$ P1P1 | ChooseCounter$ True | Amount$ X\n"
                            "SVar:X:ReplaceCount$CounterNum/Plus.1\n"},
    {"test_counter_oddity", "Name:Test Counter Oddity\nManaCost:G\nTypes:Creature Elf\nPT:1/1\n"
                            "R:Event$ AddCounter | ActiveZones$ Battlefield | ValidCard$ "
                            "Creature.YouCtrl+inZoneBattlefield | ValidCounterType$ P1P1 | ReplaceWith$ Odd\n"
                            "SVar:Odd:DB$ Draw | NumCards$ 1\n"},
    // Humility, a card to cycle, and creatures whose own lines the turn change reads.
    {"test_humility", "Name:Test Humility\nManaCost:2 W W\nTypes:Enchantment\n"
                      "S:Mode$ Continuous | Affected$ Creature | SetPower$ 1 | SetToughness$ 1 | "
                      "RemoveAllAbilities$ True\n"},
    {"test_free_cycler", "Name:Test Free Cycler\nManaCost:3 G\nTypes:Creature Beast\nPT:3/3\nK:Cycling:0\n"},
    {"test_mana_keeper", "Name:Test Mana Keeper\nManaCost:2 G\nTypes:Creature Elemental\nPT:1/3\n"
                         "S:Mode$ UnspentMana | ValidPlayer$ You\n"},
    {"test_draw_skipper", "Name:Test Draw Skipper\nManaCost:2 B\nTypes:Creature Zombie\nPT:3/3\n"
                          "R:Event$ BeginPhase | ActiveZones$ Battlefield | ValidPlayer$ You | Phase$ Draw | "
                          "Skip$ True\n"},
    // The lines of Frostcliff Siege, a goader, and statics that grant a goad or name nothing.
    {"test_siege", "Name:Test Siege\nManaCost:1 U R\nTypes:Enchantment\n"
                   "S:Mode$ Continuous | AffectedDefined$ Self | Affected$ Card.ChosenModeTemur | "
                   "AddStaticAbility$ TemurStatic\n"
                   "SVar:TemurStatic:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | "
                   "AddKeyword$ Trample & Haste\n"},
    // Grantors that name only themselves, one that names other cards, and an enchantment that does nothing.
    {"test_relic", "Name:Test Relic\nManaCost:1 U R\nTypes:Enchantment\n"},
    {"test_mode_siege", "Name:Test Mode Siege\nManaCost:1 U R\nTypes:Enchantment\n"
                        "K:ETBReplacement:Other:PickMode\n"
                        "SVar:PickMode:DB$ GenericChoice | Choices$ Jeskai,Temur | Defined$ You | SetChosenMode$ True\n"
                        "SVar:Jeskai:DB$ Nothing | SpellDescription$ Jeskai\n"
                        "SVar:Temur:DB$ Nothing | SpellDescription$ Temur\n"
                        "S:Mode$ Continuous | AffectedDefined$ Self | Affected$ Card.ChosenModeJeskai | "
                        "AddStaticAbility$ JeskaiStatic\n"
                        "S:Mode$ Continuous | AffectedDefined$ Self | Affected$ Card.ChosenModeTemur | "
                        "AddStaticAbility$ TemurStatic\n"
                        "SVar:JeskaiStatic:Mode$ Continuous | Affected$ Creature.YouCtrl | AddKeyword$ Vigilance\n"
                        "SVar:TemurStatic:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | "
                        "AddKeyword$ Trample & Haste\n"},
    {"test_ward_siege", "Name:Test Ward Siege\nManaCost:1 W\nTypes:Enchantment\n"
                        "S:Mode$ Continuous | AffectedDefined$ Self | Affected$ Card.ChosenModeTemur | "
                        "AddReplacementEffect$ TappedLands\n"
                        "SVar:TappedLands:Event$ Moved | ValidCard$ Land.OppCtrl | Destination$ Battlefield | "
                        "ReplaceWith$ ETBTapped | ReplacementResult$ Updated | ActiveZones$ Battlefield\n"
                        "SVar:ETBTapped:DB$ Tap | ETB$ True | Defined$ ReplacedCard\n"},
    {"test_unsure_siege", "Name:Test Unsure Siege\nManaCost:1 W\nTypes:Enchantment\n"
                          "S:Mode$ Continuous | AffectedDefined$ Self | Affected$ Card.Paired | "
                          "AddStaticAbility$ Boost\n"
                          "SVar:Boost:Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1\n"},
    {"test_teacher", "Name:Test Teacher\nManaCost:2 G\nTypes:Enchantment\n"
                     "S:Mode$ Continuous | Affected$ Creature.YouCtrl | AddStaticAbility$ Lesson\n"
                     "SVar:Lesson:Mode$ Continuous | Affected$ Card.Self | AddPower$ 1\n"},
    {"test_goader", "Name:Test Goader\nManaCost:2 R\nTypes:Enchantment\n"
                    "S:Mode$ Continuous | Affected$ Creature.OppCtrl | Goad$ True\n"},
    {"test_goad_lender", "Name:Test Goad Lender\nManaCost:2 R\nTypes:Enchantment\n"
                         "S:Mode$ Continuous | Affected$ Card.Self | AddStaticAbility$ Urge\n"
                         "SVar:Urge:Mode$ Continuous | Affected$ Creature.OppCtrl | Goad$ True\n"},
    {"test_captain", "Name:Test Captain\nManaCost:2 W\nTypes:Creature Human\nPT:2/2\nK:Haste\n"
                     "S:Mode$ AttackVigilance | ValidCard$ Creature.YouCtrl+Other | IsPresent$ Card.Self+untapped\n"},
    // The lines of Mirari's Wake, Crypt Ghast, Mana Reflection, High Tide and Chromatic Lantern.
    {"test_wake", "Name:Test Wake\nManaCost:3 G W\nTypes:Enchantment\n"
                  "T:Mode$ TapsForMana | ValidCard$ Land | Activator$ You | Execute$ TrigMana | "
                  "TriggerZones$ Battlefield | Static$ True\n"
                  "SVar:TrigMana:DB$ ManaReflected | ColorOrType$ Type | ReflectProperty$ Produced | Defined$ You\n"},
    {"test_ghast", "Name:Test Ghast\nManaCost:3 B\nTypes:Creature Spirit\nPT:2/2\n"
                   "T:Mode$ TapsForMana | ValidCard$ Forest | Activator$ You | Execute$ TrigMana | "
                   "TriggerZones$ Battlefield | Static$ True\n"
                   "SVar:TrigMana:DB$ Mana | Produced$ B | Amount$ 1\n"},
    {"test_reflection", "Name:Test Reflection\nManaCost:4 G G\nTypes:Enchantment\n"
                        "R:Event$ ProduceMana | ActiveZones$ Battlefield | ValidActivator$ You | "
                        "ValidCard$ Permanent | ReplaceWith$ ProduceTwice\n"
                        "SVar:ProduceTwice:DB$ ReplaceMana | ReplaceAmount$ 2\n"},
    {"test_tide", "Name:Test Tide\nManaCost:U\nTypes:Instant\nA:SP$ Effect | Triggers$ ForestTrigger\n"
                  "SVar:ForestTrigger:Mode$ TapsForMana | ValidCard$ Forest | Execute$ TrigMana | Static$ True\n"
                  "SVar:TrigMana:DB$ Mana | Produced$ U | Amount$ 1 | Defined$ TriggeredActivator\n"},
    {"test_cmd_bonus",
     "Name:Test Cmd Bonus\nTypes:Vanguard\n"
     "T:Mode$ TapsForMana | ValidCard$ Forest | Activator$ You | TriggerZones$ Command | Execute$ TrigMana | "
     "Static$ True\n"
     "SVar:TrigMana:DB$ Mana | Produced$ W | Amount$ 1 | Defined$ TriggeredActivator\n"},
    {"test_lantern", "Name:Test Lantern\nManaCost:3\nTypes:Artifact\n"
                     "S:Mode$ Continuous | Affected$ Land.YouCtrl | AddAbility$ AnyMana\n"
                     "SVar:AnyMana:AB$ Mana | Cost$ T | Produced$ Any | Amount$ 1\n"
                     "A:AB$ Mana | Cost$ T | Produced$ Any\n"},
    // A second mana grant, of one colour.
    {"test_adept", "Name:Test Adept\nManaCost:1 G\nTypes:Creature Elf\nPT:1/1\n"
                   "S:Mode$ Continuous | Affected$ Land.YouCtrl | AddAbility$ WhiteMana\n"
                   "SVar:WhiteMana:AB$ Mana | Cost$ T | Produced$ W | Amount$ 1\n"},
    {"test_lost_lender", "Name:Test Lost Lender\nManaCost:2 R\nTypes:Enchantment\n"
                         "S:Mode$ Continuous | Affected$ Card.Self | AddStaticAbility$ Nowhere\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (int i = 0; i < 15; ++i) {
        deck.addCard("Test Forest", "main");
    }
    for (int i = 0; i < 16; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Flyer", "main");
    }
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Anthem", "main");
        deck.addCard("Test Haste Banner", "main");
        deck.addCard("Test Watcher", "main");
        deck.addCard("Test Bolt", "main");
        deck.addCard("Test Suppressor", "main");
    }
    deck.addCard("Test Vanilla Zero", "main");
    deck.addCard("Test Torment", "main");
    deck.addCard("Test Totem", "main");
    deck.addCard("Test Swamp Maker", "main");
    deck.addCard("Test Ooze Banner", "main");
    deck.addCard("Test Cost Reducer", "main");
    deck.addCard("Test X Spell", "main");
    deck.addCard("Test Single Choice Lord", "main");
    deck.addCard("Test Elf Tapped Watcher", "main");
    deck.addCard("Test Grave Trigger Grant", "main");
    deck.addCard("Test Token Flood", "main");
    for (int i = 0; i < 6; ++i) {
        deck.addCard("Test Devotion God", "main");
        deck.addCard("Test Keyword Lord", "main");
    }
    deck.addCard("Test Starfield", "main");
    deck.addCard("Test Shockland", "main");
    deck.addCard("Test Etb Other Counter", "main");
    deck.addCard("Test Remove Flying", "main");
    deck.addCard("Test Avernus Chain", "main");
    deck.addCard("Test Crescendo", "main");
    deck.addCard("Test Token Doubler", "main");
    deck.addCard("Test Dies Watcher", "main");
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Draw Stopper", "main");
        deck.addCard("Test Move Stopper", "main");
    }
    deck.addCard("Test Move Effect", "main");
    for (int i = 0; i < 10; ++i) {
        deck.addCard("Test Self Pinger", "main");
    }
    deck.addCard("Test Ability Rite", "main");
    deck.addCard("Test Taint", "main");
    deck.addCard("Test Ag2 Marshal", "main");
    deck.addCard("Test Ag2 Compel", "main");
    return deck.writeToString_Native().toStdString();
}

class RulesRecomputePerfTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[4];
    QuietUserInterface *uis[4] = {};
    Server_Game *game = nullptr;
    Server_Player *players[4] = {};
    ResponseContainer rc{0};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript(
            "w_1_1_test",
            "Name:Test Soldier Token\nColors:white\nTypes:Creature Soldier\nPT:1/1\nK:Vigilance\nOracle:\n");
        for (int i = 0; i < 4; ++i) {
            users[i].set_name(std::string(1, char('A' + i)));
            users[i].set_user_level(ServerInfo_User::IsRegistered);
            uis[i] = new QuietUserInterface(&server, users[i]);
        }
        startGame();
    }

    void TearDown() override
    {
        delete game;
        for (auto *ui : uis) {
            delete ui;
        }
        rng = nullptr;
    }

    void startGame()
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 4,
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
                          .commanderRules = true,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        for (auto *ui : uis) {
            game->addPlayer(ui, rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < 4; ++i) {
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

    Server_Card *putQuiet(Server_Player *player, const QString &name, const char *toZone = ZoneNames::TABLE)
    {
        Server_CardZone *deck = zone(player, ZoneNames::DECK);
        Server_CardZone *dest = zone(player, toZone);
        for (int i = 0; i < deck->getCards().size(); ++i) {
            if (deck->getCards()[i]->getName() == name) {
                const QList<Server_Card *> before = dest->getCards();
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&cardMove}, dest, 0, 0), Response::RespOk);
                for (Server_Card *card : dest->getCards()) {
                    if (!before.contains(card)) {
                        return card;
                    }
                }
            }
        }
        ADD_FAILURE() << "no " << name.toStdString() << " in library";
        return nullptr;
    }

    /// Makes a card that isn't in the deck (so the deck, and what the other tests draw, stays as it is) in the hand and
    /// moves it to @p toZone.
    Server_Card *makeCard(Server_Player *player, const QString &name, const char *toZone = ZoneNames::TABLE)
    {
        Server_CardZone *hand = zone(player, ZoneNames::HAND);
        auto *card = new Server_Card({name, QString()}, player->newCardId(), 0, 0);
        hand->insertCard(card, -1, 0);
        Server_CardZone *dest = zone(player, toZone);
        if (dest == hand) {
            return card;
        }
        const QList<Server_Card *> before = dest->getCards();
        CardToMove cardMove;
        cardMove.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(player->moveCard(ges, hand, {&cardMove}, dest, 0, 0), Response::RespOk);
        for (Server_Card *moved : dest->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        ADD_FAILURE() << name.toStdString() << " did not arrive";
        return nullptr;
    }

    double nextTurnMs(Server_Player *player)
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_NextTurn::ext);
        const auto start = std::chrono::steady_clock::now();
        EXPECT_EQ(send(player, cmd), Response::RespOk);
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    }

    double cycleMs(Server_Player *player, Server_Card *card)
    {
        GameCommand cmd;
        auto *cycle = cmd.MutableExtension(Command_ActivateAbility::ext);
        cycle->set_card_id(card->getId());
        cycle->set_zone(ZoneNames::HAND);
        cycle->set_cycle(true);
        const auto start = std::chrono::steady_clock::now();
        EXPECT_EQ(send(player, cmd), Response::RespOk);
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    }

    Response::ResponseCode send(Server_Player *player, const GameCommand &command)
    {
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    void
    populateLargeBoard(QList<Server_Card *> &landsOut, QList<Server_Card *> &flyersOut, Server_Card *&boltOnStackOut)
    {
        // 4 players x 20 permanents = 80 permanents on the battlefield, plus 4 x 10 = 40 cards in graveyards.
        for (int p = 0; p < 4; ++p) {
            for (int i = 0; i < 8; ++i) {
                Server_Card *land = putQuiet(players[p], QStringLiteral("Test Forest"));
                ASSERT_NE(land, nullptr);
                if (p == 0) {
                    landsOut.append(land);
                }
            }
            for (int i = 0; i < 5; ++i) {
                ASSERT_NE(putQuiet(players[p], QStringLiteral("Test Bear")), nullptr);
            }
            for (int i = 0; i < 4; ++i) {
                Server_Card *flyer = putQuiet(players[p], QStringLiteral("Test Flyer"));
                ASSERT_NE(flyer, nullptr);
                flyersOut.append(flyer);
            }
            ASSERT_NE(putQuiet(players[p], QStringLiteral("Test Anthem")), nullptr);
            ASSERT_NE(putQuiet(players[p], QStringLiteral("Test Haste Banner")), nullptr);
            ASSERT_NE(putQuiet(players[p], QStringLiteral("Test Watcher")), nullptr);

            for (int i = 0; i < 5; ++i) {
                ASSERT_NE(putQuiet(players[p], QStringLiteral("Test Bear"), ZoneNames::GRAVE), nullptr);
                ASSERT_NE(putQuiet(players[p], QStringLiteral("Test Forest"), ZoneNames::GRAVE), nullptr);
            }
        }
        boltOnStackOut = putQuiet(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
        ASSERT_NE(boltOnStackOut, nullptr);

        // Prime initial statics once.
        GameEventStorage ges;
        game->recomputeStatics(ges);
    }

    /// 800 permanents, half of them mana sources.
    void fillManaBoard()
    {
        // Put straight onto the battlefield: 800 moves would each recompute the board, and an established board has no
        // summoning-sick creatures.
        const QStringList names{QStringLiteral("Test Forest"), QStringLiteral("Test Mana Elf"),
                                QStringLiteral("Test Bear"), QStringLiteral("Test Bear")};
        for (int p = 0; p < 4; ++p) {
            Server_CardZone *table = zone(players[p], ZoneNames::TABLE);
            for (int i = 0; i < 200; ++i) {
                table->insertCard(new Server_Card({names[i % 4], QString()}, players[p]->newCardId(), 0, 0), i * 3, 0);
            }
        }
    }

    /// The fastest of five recomputes that change nothing.
    double quietRecomputeMs()
    {
        GameEventStorage settle;
        game->recomputeStatics(settle);
        double best = 0;
        for (int i = 0; i < 5; ++i) {
            GameEventStorage quiet;
            const auto start = std::chrono::steady_clock::now();
            game->recomputeStatics(quiet);
            const double ms =
                std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
            best = i == 0 ? ms : qMin(best, ms);
        }
        return best;
    }

    /// Resolves the spell @p name for the first player.
    void resolveSpell(const QString &name)
    {
        Server_Card *spell = makeCard(players[0], name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameCommand cmd;
        cmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }

    /// Moves @p card from @p from's battlefield to a zone of @p to.
    void moveFromTable(const Server_Card *card, Server_Player *from, Server_Player *to, const char *zoneName)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        EXPECT_EQ(from->moveCard(ges, zone(from, ZoneNames::TABLE), {&move}, zone(to, zoneName), 0, 0),
                  Response::RespOk);
    }

    /// The mana summaries of everything on the battlefield, asked in one scope, one line per card.
    QStringList manaSummaries(bool cacheEnabled)
    {
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);
        QStringList out;
        {
            const serverrules::BoardEvalScope scope(game, server.library);
            for (Server_Player *player : players) {
                const ManaTapper tapper(game, player, server.library);
                for (Server_Card *card : zone(player, ZoneNames::TABLE)->getCards()) {
                    ServerInfo_CardMana mana;
                    if (const auto summary = tapper.summary(card)) {
                        summary->fillProto(&mana);
                    }
                    out << card->getName() + QStringLiteral(": ") + QString::fromStdString(mana.ShortDebugString());
                }
            }
        }
        serverrules::setEvalCacheEnabledForTest(true);
        return out;
    }

    /// What the statics on the board make of @p card: P/T, keywords and whether it is goaded.
    QStringList stateOf(const Server_Card *card, bool cacheEnabled)
    {
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);
        {
            GameEventStorage ges;
            game->recomputeStatics(ges);
        }
        bool unknown = false;
        QStringList state = combatKeywordsOf(server.library, card, &unknown);
        state.sort();
        const rules::CardFacts facts = serverrules::factsOf(server.library, card, true);
        state.prepend(card->getPT());
        state.append(!facts.combat.goadedKnown ? QStringLiteral("goaded?")
                     : facts.combat.goaded     ? QStringLiteral("goaded")
                                               : QStringLiteral("not goaded"));
        if (unknown) {
            state.append(QStringLiteral("unknown keywords"));
        }
        serverrules::setEvalCacheEnabledForTest(true);
        return state;
    }

    /// A Test Siege on Temur and 49 other permanents.
    void populateSiegeBoard(Server_Card *&attackerOut)
    {
        for (int p = 0; p < 4; ++p) {
            for (int i = 0; i < 6; ++i) {
                ASSERT_NE(putQuiet(players[p], QStringLiteral("Test Forest")), nullptr);
                Server_Card *bear = putQuiet(players[p], QStringLiteral("Test Bear"));
                ASSERT_NE(bear, nullptr);
                if (p == 0) {
                    attackerOut = bear;
                }
            }
        }
        ASSERT_NE(putQuiet(players[1], QStringLiteral("Test Keyword Lord")), nullptr);
        Server_Card *siege = makeCard(players[0], QStringLiteral("Test Siege"));
        ASSERT_NE(siege, nullptr);
        siege->setChosenMode(QStringLiteral("Temur"));
    }

    /// @p attacker of player 0 attacks player 1.
    Response::ResponseCode declareAttack(const Server_Card *attacker)
    {
        GameCommand command;
        auto *declare = command.MutableExtension(Command_DeclareAttacker::ext);
        declare->set_card_id(attacker->getId());
        declare->set_defender_player_id(players[1]->getPlayerId());
        declare->set_defender_card_id(-1);
        return send(players[0], command);
    }

    Response::ResponseCode confirmAttackers()
    {
        GameCommand command;
        command.MutableExtension(Command_ConfirmCombat::ext)->set_step(Command_ConfirmCombat::ATTACKERS);
        return send(players[0], command);
    }

    void beginDeclareAttackers()
    {
        game->turn().setActivePlayer(players[0]->getPlayerId());
        game->turn().setActivePhase(combat::DECLARE_ATTACKERS_PHASE);
        ASSERT_EQ(game->turn().getActivePhase(), combat::DECLARE_ATTACKERS_PHASE);
    }

    /// @p attackers attack player B, the first of them each blocked by the creature at the same place in @p blockers;
    /// both are confirmed, so the damage can be dealt.
    void fightPairs(const QList<Server_Card *> &attackers, const QList<Server_Card *> &blockers)
    {
        factsBuiltByRecompute();
        ASSERT_NO_FATAL_FAILURE(beginDeclareAttackers());
        for (const Server_Card *attacker : attackers) {
            ASSERT_EQ(declareAttack(attacker), Response::RespOk);
        }
        ASSERT_EQ(confirmAttackers(), Response::RespOk);
        game->turn().setActivePhase(combat::DECLARE_BLOCKERS_PHASE);
        for (int i = 0; i < blockers.size(); ++i) {
            GameCommand cmd;
            auto *block = cmd.MutableExtension(Command_DeclareBlocker::ext);
            block->set_card_id(blockers[i]->getId());
            block->set_attacker_player_id(players[0]->getPlayerId());
            block->set_attacker_card_id(attackers[i]->getId());
            ASSERT_EQ(send(players[1], cmd), Response::RespOk);
        }
        GameCommand cmd;
        cmd.MutableExtension(Command_ConfirmCombat::ext)->set_step(Command_ConfirmCombat::BLOCKERS);
        ASSERT_EQ(send(players[1], cmd), Response::RespOk);
    }

    Response::ResponseCode dealCombatDamage(bool preview)
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_DealCombatDamage::ext)->set_preview(preview);
        return send(players[0], cmd);
    }

    /// A large board where every walk runs: type changers, an ability change and a RemoveAllAbilities aura.
    void populateWalkBoard(QList<Server_Card *> &flyers, Server_Card *&bolt)
    {
        QList<Server_Card *> lands;
        populateLargeBoard(lands, flyers, bolt);
        ASSERT_FALSE(flyers.isEmpty());
        ASSERT_NE(bolt, nullptr);
        ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Swamp Maker")), nullptr);
        ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Ooze Banner")), nullptr);
        ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Cost Reducer")), nullptr);
        Server_Card *suppressor = putQuiet(players[1], QStringLiteral("Test Suppressor"));
        ASSERT_NE(suppressor, nullptr);
        GameCommand cmd;
        auto *att = cmd.MutableExtension(Command_AttachCard::ext);
        att->set_start_zone(ZoneNames::TABLE);
        att->set_card_id(suppressor->getId());
        att->set_target_player_id(players[0]->getPlayerId());
        att->set_target_zone(ZoneNames::TABLE);
        att->set_target_card_id(flyers[0]->getId());
        ASSERT_EQ(send(players[1], cmd), Response::RespOk);
    }

    quint64 factsBuiltByRecompute()
    {
        const quint64 before = serverrules::factsBuiltCount();
        GameEventStorage ges;
        game->recomputeStatics(ges);
        return serverrules::factsBuiltCount() - before;
    }

    /// Cycles a card and passes the turn on a large board with a Humility.
    void measureTurnChangeWithAbilityRemoval(bool unsureTypes)
    {
        QList<Server_Card *> lands;
        QList<Server_Card *> flyers;
        Server_Card *bolt = nullptr;
        populateLargeBoard(lands, flyers, bolt);
        for (int i = 0; i < 2; ++i) {
            if (unsureTypes) {
                ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Devotion God")), nullptr);
            }
            ASSERT_NE(putQuiet(players[1], QStringLiteral("Test Keyword Lord")), nullptr);
        }
        if (unsureTypes) {
            ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Starfield")), nullptr);
        }
        ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Swamp Maker")), nullptr);
        // An empty stack: nothing holds the turn, and the server moves on to the main phase by itself.
        {
            CardToMove away;
            away.set_card_id(bolt->getId());
            GameEventStorage ges;
            ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::STACK), {&away},
                                           zone(players[0], ZoneNames::GRAVE), 0, 0),
                      Response::RespOk);
        }
        while (zone(players[0], ZoneNames::GRAVE)->getCards().size() < 60 &&
               zone(players[0], ZoneNames::DECK)->getCards().size() > 5) {
            CardToMove top;
            top.set_card_id(0);
            GameEventStorage ges;
            ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::DECK), {&top},
                                           zone(players[0], ZoneNames::GRAVE), 0, 0),
                      Response::RespOk);
        }
        const int buried = zone(players[0], ZoneNames::GRAVE)->getCards().size();
        ASSERT_GE(buried, 40);
        ASSERT_NE(makeCard(players[1], QStringLiteral("Test Humility")), nullptr);
        Server_Card *cycler = makeCard(players[0], QStringLiteral("Test Free Cycler"), ZoneNames::HAND);
        {
            GameEventStorage ges;
            game->recomputeStatics(ges);
        }
        // Without the removal there would be nothing to measure.
        ASSERT_EQ(abilityLossOf(game, server.library, flyers.last()).kind,
                  unsureTypes ? AbilityLossKind::Unknown : AbilityLossKind::Lost);
        if (!unsureTypes) {
            ASSERT_EQ(flyers.last()->getPT(), QStringLiteral("2/2")) << "1/1 from Humility, +1/+1 from its Test Anthem";
        }

        const int inHand = zone(players[0], ZoneNames::HAND)->getCards().size();
        const double cycled = cycleMs(players[0], cycler);
        EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), buried + 1);
        EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), inHand) << "one card cycled, one drawn";

        // The next player untaps a full board.
        for (Server_Card *card : zone(players[1], ZoneNames::TABLE)->getCards()) {
            card->setTapped(true);
        }
        ASSERT_EQ(game->turn().getActivePlayer(), players[0]->getPlayerId());
        double turn = nextTurnMs(players[0]);
        if (game->handSizeHeldPlayer() != -1) {
            // Over the hand limit: the turn goes on once the player keeps the hand.
            GameEventStorage ges;
            const auto start = std::chrono::steady_clock::now();
            ASSERT_TRUE(game->keepHandSize(players[0]->getPlayerId(), ges));
            turn += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        }
        EXPECT_EQ(game->turn().getActivePlayer(), players[1]->getPlayerId());
        std::cerr << "[PERF] TurnChangeAndCyclingLatencyWithAbilityRemoval" << (unsureTypes ? "AndUnsureTypes" : "")
                  << ": cycle=" << cycled << " ms (" << buried << " cards in the graveyard), nextTurn=" << turn
                  << " ms\n";
        // All four are under the goal of 500 ms: cycle 81 to 86 and turn 440 to 462 ms, or 120 to 125 and 476
        // to 494 ms with unsure types. The limits are more than twice that, so a machine half as fast still passes.
        if (kTimeAndSizeHold) {
            EXPECT_LT(cycled, unsureTypes ? 350.0 : 250.0);
            EXPECT_LT(turn, unsureTypes ? 1250.0 : 1150.0);
        }
    }
};

TEST_F(RulesRecomputePerfTest, LargeBoardCommandLatency)
{
    QList<Server_Card *> lands;
    QList<Server_Card *> flyers;
    Server_Card *bolt = nullptr;
    populateLargeBoard(lands, flyers, bolt);
    ASSERT_FALSE(lands.isEmpty());
    ASSERT_FALSE(flyers.isEmpty());

    double tapMs = 0.0;
    double supportMs = 0.0;
    double targetMs = 0.0;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 20; ++i) {
        {
            const auto t0 = std::chrono::steady_clock::now();
            GameCommand tapCmd;
            auto *attr = tapCmd.MutableExtension(Command_SetCardAttr::ext);
            attr->set_zone(ZoneNames::TABLE);
            attr->set_card_id(lands[i % lands.size()]->getId());
            attr->set_attribute(AttrTapped);
            attr->set_attr_value((i % 2 == 0) ? "1" : "0");
            ASSERT_EQ(send(players[0], tapCmd), Response::RespOk);
            tapMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        }
        {
            const auto t0 = std::chrono::steady_clock::now();
            GameCommand supportCmd;
            auto *q = supportCmd.MutableExtension(Command_QueryCardSupport::ext);
            q->set_card_name("Test Flyer");
            ASSERT_EQ(send(players[0], supportCmd), Response::RespOk);
            supportMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        }
        {
            const auto t0 = std::chrono::steady_clock::now();
            GameCommand targetCmd;
            auto *q = targetCmd.MutableExtension(Command_QueryValidTargets::ext);
            q->set_card_id(bolt->getId());
            q->set_zone(ZoneNames::STACK);
            ASSERT_EQ(send(players[0], targetCmd), Response::RespOk);
            const auto *re = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension());
            ASSERT_NE(re, nullptr);
            EXPECT_EQ(re->legal_cards_size(), 36); // 4 players x (5 Bears + 4 Flyers)
            targetMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        }
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    const double totalMs = std::chrono::duration<double, std::milli>(elapsed).count();
    std::cout << "[PERF] LargeBoardCommandLatency (60 commands on 80 permanents + 40 GY): " << totalMs << " ms total ("
              << (totalMs / 60.0) << " ms/cmd; tap=" << tapMs << " ms, support=" << supportMs
              << " ms, validTargets=" << targetMs << " ms)" << std::endl;

    EXPECT_EQ(flyers.first()->getPT(), QStringLiteral("3/2"));
    EXPECT_TRUE(flyers.first()->getHasteReported());
    if (kTimeAndSizeHold) {
        EXPECT_LT(totalMs, 5000.0); // Debug build margin vs ~103s pre-fix baseline
    }
}

TEST_F(RulesRecomputePerfTest, LargeBoardWithAbilityRemoval)
{
    QList<Server_Card *> lands;
    QList<Server_Card *> flyers;
    Server_Card *bolt = nullptr;
    populateLargeBoard(lands, flyers, bolt);

    Server_Card *suppressor = putQuiet(players[1], QStringLiteral("Test Suppressor"));
    ASSERT_NE(suppressor, nullptr);
    {
        GameCommand attachCmd;
        auto *att = attachCmd.MutableExtension(Command_AttachCard::ext);
        att->set_start_zone(ZoneNames::TABLE);
        att->set_card_id(suppressor->getId());
        att->set_target_player_id(players[0]->getPlayerId());
        att->set_target_zone(ZoneNames::TABLE);
        att->set_target_card_id(flyers[0]->getId());
        ASSERT_EQ(send(players[1], attachCmd), Response::RespOk);
    }

    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < 10; ++i) {
        GameCommand tapCmd;
        auto *attr = tapCmd.MutableExtension(Command_SetCardAttr::ext);
        attr->set_zone(ZoneNames::TABLE);
        attr->set_card_id(lands[i % lands.size()]->getId());
        attr->set_attribute(AttrTapped);
        attr->set_attr_value((i % 2 == 0) ? "1" : "0");
        ASSERT_EQ(send(players[0], tapCmd), Response::RespOk);
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    const double totalMs = std::chrono::duration<double, std::milli>(elapsed).count();
    std::cout << "[PERF] LargeBoardWithAbilityRemoval (10 commands on 81 permanents w/ RemoveAllAbilities): " << totalMs
              << " ms total (" << (totalMs / 10.0) << " ms/cmd)" << std::endl;

    // Enchanted flyer lost its haste grant (stamped before suppressor) while other player 0 flyers kept haste.
    EXPECT_FALSE(flyers[0]->getHasteReported());
    EXPECT_TRUE(flyers[1]->getHasteReported());
    EXPECT_EQ(flyers[0]->getPT(), QStringLiteral("3/2"));
    if (kTimeAndSizeHold) {
        EXPECT_LT(totalMs, 3000.0); // Debug build margin vs >180s pre-fix baseline
    }
}

TEST_F(RulesRecomputePerfTest, ReadOnlyCommandsSkipRecompute)
{
    Server_Card *bear = makeCard(players[0], QStringLiteral("Test Bear"));
    Server_Card *bolt = putQuiet(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(bolt, nullptr);

    // Put a 0/0 creature quietly so an SBA pass would move it to the graveyard if run.
    Server_Card *zero = putQuiet(players[0], QStringLiteral("Test Vanilla Zero"));
    ASSERT_NE(zero, nullptr);
    ASSERT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().contains(zero), true);

    {
        GameCommand cmd;
        cmd.MutableExtension(Command_QueryCardSupport::ext)->set_card_name("Test Bolt");
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
        const auto *re = dynamic_cast<const Response_CardSupport *>(rc.getResponseExtension());
        ASSERT_NE(re, nullptr);
        EXPECT_EQ(re->status(), Response_CardSupport::AUTOMATED);
    }
    {
        GameCommand cmd;
        auto *q = cmd.MutableExtension(Command_QueryValidTargets::ext);
        q->set_card_id(bolt->getId());
        q->set_zone(ZoneNames::STACK);
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
        const auto *re = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension());
        ASSERT_NE(re, nullptr);
        EXPECT_EQ(re->legal_cards_size(), 2); // Test Bear and Test Vanilla Zero
    }
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_SetPhaseStops::ext)->set_phase_mask(1u << 3);
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    {
        Server_Card *xSpell = putQuiet(players[0], QStringLiteral("Test X Spell"), ZoneNames::HAND);
        ASSERT_NE(xSpell, nullptr);
        GameCommand cmd;
        auto *pay = cmd.MutableExtension(Command_PayCost::ext);
        pay->set_card_id(xSpell->getId());
        pay->set_preview(true);
        pay->set_x(3);
        pay->set_zone(ZoneNames::HAND);
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }

    // Read-only / cosmetic commands (including PayCost preview) did not trigger SBAs.
    EXPECT_TRUE(zone(players[0], ZoneNames::TABLE)->getCards().contains(zero));

    // A state-mutating command still runs SBAs as expected.
    {
        GameCommand cmd;
        auto *attr = cmd.MutableExtension(Command_SetCardAttr::ext);
        attr->set_zone(ZoneNames::TABLE);
        attr->set_card_id(bear->getId());
        attr->set_attribute(AttrTapped);
        attr->set_attr_value("1");
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    EXPECT_FALSE(zone(players[0], ZoneNames::TABLE)->getCards().contains(zero));
}

TEST_F(RulesRecomputePerfTest, LargeBoardWithTypeChangersAndPayPreview)
{
    QList<Server_Card *> lands;
    QList<Server_Card *> flyers;
    Server_Card *bolt = nullptr;
    populateLargeBoard(lands, flyers, bolt);

    ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Swamp Maker")), nullptr);
    ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Ooze Banner")), nullptr);
    ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Cost Reducer")), nullptr);
    Server_Card *xSpell = putQuiet(players[0], QStringLiteral("Test X Spell"), ZoneNames::HAND);
    ASSERT_NE(xSpell, nullptr);

    QList<Server_Card *> handBears;
    for (int i = 0; i < 4; ++i) {
        Server_Card *b = putQuiet(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
        ASSERT_NE(b, nullptr);
        handBears.append(b);
    }

    double moveMs = 0.0;
    double payMs = 0.0;
    const auto start = std::chrono::steady_clock::now();
    for (int i = 0; i < handBears.size(); ++i) {
        {
            const auto t0 = std::chrono::steady_clock::now();
            GameCommand mvCmd;
            auto *mv = mvCmd.MutableExtension(Command_MoveCard::ext);
            mv->set_start_player_id(players[0]->getPlayerId());
            mv->set_start_zone(ZoneNames::HAND);
            mv->mutable_cards_to_move()->add_card()->set_card_id(handBears[i]->getId());
            mv->set_target_player_id(players[0]->getPlayerId());
            mv->set_target_zone(ZoneNames::TABLE);
            mv->set_x(-1);
            mv->set_y(0);
            ASSERT_EQ(send(players[0], mvCmd), Response::RespOk);
            moveMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        }
        {
            const auto t0 = std::chrono::steady_clock::now();
            GameCommand payCmd;
            auto *pay = payCmd.MutableExtension(Command_PayCost::ext);
            pay->set_card_id(xSpell->getId());
            pay->set_preview(true);
            pay->set_x(4);
            pay->set_understands_restriction_refusal(true);
            pay->set_zone(ZoneNames::HAND);
            ASSERT_EQ(send(players[0], payCmd), Response::RespOk);
            const auto *re = dynamic_cast<const Response_PayCost *>(rc.getResponseExtension());
            ASSERT_NE(re, nullptr);
            EXPECT_FALSE(re->paid());
            payMs += std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        }
    }
    const double totalMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    std::cout
        << "[PERF] LargeBoardWithTypeChangersAndPayPreview (4 moves + 4 previews on 87 perms w/ 2 type-changers): "
        << totalMs << " ms total (move=" << moveMs << " ms, payPreview=" << payMs << " ms)" << std::endl;

    // Layer 4 + Layer 7b + Layer 7c: Test Ooze Banner sets P0 creatures to base 6/6 Ooze, Test Anthem pumps to 7/7.
    EXPECT_EQ(flyers.first()->getPT(), QStringLiteral("7/7"));
    EXPECT_TRUE(serverrules::grantedTypesOf(server.library, lands.first()).contains(QStringLiteral("Swamp")));
    EXPECT_TRUE(serverrules::grantedTypesOf(server.library, flyers.first()).contains(QStringLiteral("Ooze")));
    if (kTimeAndSizeHold) {
        EXPECT_LT(totalMs, 4000.0); // Generous debug margin vs ~16s+ pre-fix
    }
}

TEST_F(RulesRecomputePerfTest, EvalCacheDifferentialEquivalence)
{
    struct ScenarioSnapshot
    {
        QList<int> responseCodes;
        int validTargetCount = -1;
        int payStatus = -1;
        bool payPaid = true;
        std::string payCost;
        std::string payBaseCost;
        int payShortfall = -1;
        int paySources = -1;
        int payAdjustments = -1;
        QStringList p0TableSummary;
        int stackTriggerOffers = 0;

        bool operator==(const ScenarioSnapshot &o) const = default;
    };

    auto runScenario = [&](bool cacheEnabled) -> ScenarioSnapshot {
        struct ResetGuard
        {
            ~ResetGuard()
            {
                serverrules::setEvalCacheEnabledForTest(true);
            }
        } guard;
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);

        TearDown();
        SetUp();

        ScenarioSnapshot snap;
        // Keep the differential board tiny (~10 permanents) so the uncached O(N^4) reference pass finishes in <100 ms
        // in CI while still exercising every layer (type-changers, anthem, haste, RemoveAllAbilities, watchers, cost
        // reduction, targeting, and graveyard cards).
        QList<Server_Card *> lands;
        QList<Server_Card *> flyers;
        lands.append(putQuiet(players[0], QStringLiteral("Test Forest")));
        flyers.append(putQuiet(players[0], QStringLiteral("Test Flyer")));
        EXPECT_NE(putQuiet(players[0], QStringLiteral("Test Anthem")), nullptr);
        EXPECT_NE(putQuiet(players[0], QStringLiteral("Test Haste Banner")), nullptr);
        EXPECT_NE(putQuiet(players[0], QStringLiteral("Test Watcher")), nullptr);
        EXPECT_NE(putQuiet(players[1], QStringLiteral("Test Bear")), nullptr);
        EXPECT_NE(putQuiet(players[1], QStringLiteral("Test Watcher")), nullptr);
        EXPECT_NE(putQuiet(players[0], QStringLiteral("Test Bear"), ZoneNames::GRAVE), nullptr);
        Server_Card *bolt = putQuiet(players[0], QStringLiteral("Test Bolt"), ZoneNames::STACK);
        EXPECT_NE(bolt, nullptr);
        {
            GameEventStorage ges;
            game->recomputeStatics(ges);
        }

        // Add Layer-4 type changers, cost reducer, suppressor, and X-spell.
        EXPECT_NE(putQuiet(players[0], QStringLiteral("Test Swamp Maker")), nullptr);
        EXPECT_NE(putQuiet(players[0], QStringLiteral("Test Ooze Banner")), nullptr);
        EXPECT_NE(putQuiet(players[0], QStringLiteral("Test Cost Reducer")), nullptr);
        Server_Card *suppressor = putQuiet(players[1], QStringLiteral("Test Suppressor"));
        Server_Card *xSpell = putQuiet(players[0], QStringLiteral("Test X Spell"), ZoneNames::HAND);
        Server_Card *handBear = putQuiet(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
        EXPECT_NE(suppressor, nullptr);
        EXPECT_NE(xSpell, nullptr);
        EXPECT_NE(handBear, nullptr);

        // 1. Attach RemoveAllAbilities suppressor to P0's first flyer.
        {
            GameCommand cmd;
            auto *att = cmd.MutableExtension(Command_AttachCard::ext);
            att->set_start_zone(ZoneNames::TABLE);
            att->set_card_id(suppressor->getId());
            att->set_target_player_id(players[0]->getPlayerId());
            att->set_target_zone(ZoneNames::TABLE);
            att->set_target_card_id(flyers[0]->getId());
            snap.responseCodes.append(int(send(players[1], cmd)));
        }
        // 2. Move a Bear onto the battlefield (runs EnterBatch + offerTriggers + recomputeStatics + SBAs).
        {
            GameCommand cmd;
            auto *mv = cmd.MutableExtension(Command_MoveCard::ext);
            mv->set_start_player_id(players[0]->getPlayerId());
            mv->set_start_zone(ZoneNames::HAND);
            mv->mutable_cards_to_move()->add_card()->set_card_id(handBear->getId());
            mv->set_target_player_id(players[0]->getPlayerId());
            mv->set_target_zone(ZoneNames::TABLE);
            mv->set_x(-1);
            mv->set_y(0);
            snap.responseCodes.append(int(send(players[0], cmd)));
        }
        // 3. Preview X=4 cost of Test X Spell from hand (with Test Cost Reducer reducing by {1}).
        {
            GameCommand cmd;
            auto *pay = cmd.MutableExtension(Command_PayCost::ext);
            pay->set_card_id(xSpell->getId());
            pay->set_preview(true);
            pay->set_x(4);
            pay->set_understands_restriction_refusal(true);
            pay->set_zone(ZoneNames::HAND);
            snap.responseCodes.append(int(send(players[0], cmd)));
            if (const auto *re = dynamic_cast<const Response_PayCost *>(rc.getResponseExtension())) {
                snap.payStatus = int(re->status());
                snap.payPaid = re->paid();
                snap.payCost = re->cost();
                snap.payBaseCost = re->base_cost();
                snap.payShortfall = re->shortfall();
                snap.paySources = re->sources_size();
                snap.payAdjustments = re->adjustments_size();
            }
        }
        // 4. Query valid targets for Test Bolt on stack.
        {
            GameCommand cmd;
            auto *q = cmd.MutableExtension(Command_QueryValidTargets::ext);
            q->set_card_id(bolt->getId());
            q->set_zone(ZoneNames::STACK);
            snap.responseCodes.append(int(send(players[0], cmd)));
            if (const auto *re = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension())) {
                snap.validTargetCount = re->legal_cards_size();
            }
        }
        // 5. Tap a land and verify post-tap recompute matches.
        {
            GameCommand cmd;
            auto *attr = cmd.MutableExtension(Command_SetCardAttr::ext);
            attr->set_zone(ZoneNames::TABLE);
            attr->set_card_id(lands[0]->getId());
            attr->set_attribute(AttrTapped);
            attr->set_attr_value("1");
            snap.responseCodes.append(int(send(players[0], cmd)));
        }

        // Capture full P0 table state (effective P/T, haste, granted types) + total trigger offers across all stacks.
        for (const Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
            QStringList granted = serverrules::grantedTypesOf(server.library, card);
            granted.sort();
            snap.p0TableSummary.append(QStringLiteral("%1|pt=%2|haste=%3|types=%4")
                                           .arg(card->getName(), card->getPT(),
                                                card->getHasteReported() ? QStringLiteral("1") : QStringLiteral("0"),
                                                granted.join(QLatin1Char(','))));
        }
        for (int p = 0; p < 4; ++p) {
            for (const Server_Card *c : zone(players[p], ZoneNames::STACK)->getCards()) {
                if (c->isOfferedTrigger()) {
                    ++snap.stackTriggerOffers;
                }
            }
        }
        return snap;
    };

    const ScenarioSnapshot cached = runScenario(true);
    const ScenarioSnapshot uncached = runScenario(false);

    EXPECT_EQ(cached.responseCodes, uncached.responseCodes);
    EXPECT_EQ(cached.validTargetCount, uncached.validTargetCount);
    EXPECT_EQ(cached.payStatus, uncached.payStatus);
    EXPECT_EQ(cached.payPaid, uncached.payPaid);
    EXPECT_EQ(cached.payCost, uncached.payCost);
    EXPECT_EQ(cached.payBaseCost, uncached.payBaseCost);
    EXPECT_EQ(cached.payShortfall, uncached.payShortfall);
    EXPECT_EQ(cached.paySources, uncached.paySources);
    EXPECT_EQ(cached.payAdjustments, uncached.payAdjustments);
    EXPECT_EQ(cached.stackTriggerOffers, uncached.stackTriggerOffers);
    EXPECT_EQ(cached.p0TableSummary, uncached.p0TableSummary);
    // Sanity checks on expected rules outcomes.
    EXPECT_EQ(cached.validTargetCount, 3); // P0 Flyer + P1 Bear + entering P0 handBear
    EXPECT_EQ(cached.payCost, "3 W W");    // X=4 reduced by {1} from Test Cost Reducer
    EXPECT_EQ(cached.payAdjustments, 1);
    EXPECT_EQ(cached.stackTriggerOffers, 2); // 2 Test Watchers (P0 + P1) triggered by handBear entering
}

TEST_F(RulesRecomputePerfTest, ApplyChoiceInvalidatesActiveEvalCache)
{
    Server_Card *lord = putQuiet(players[0], QStringLiteral("Test Single Choice Lord"));
    Server_Card *bear = makeCard(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(lord, nullptr);
    ASSERT_NE(bear, nullptr);

    // Prime BoardEvalCache before applyChoice runs inside the same scope (mirrors EnterBatch::run auto-resolving a
    // single-option ChooseType).
    serverrules::BoardEvalScope evalScope(game, server.library);
    EXPECT_FALSE(serverrules::grantedTypesOf(server.library, bear).contains(QStringLiteral("Elf")));

    GameEventStorage ges;
    QList<ResolveUndoStep> undoSteps;
    effecthandlers::applyChoice(lord, players[0], false, QStringLiteral("Elf"), ges, undoSteps);

    EXPECT_EQ(lord->getChosenType(), QStringLiteral("Elf"));
    EXPECT_TRUE(serverrules::grantedTypesOf(server.library, bear).contains(QStringLiteral("Elf")));
}

TEST_F(RulesRecomputePerfTest, EnterBatchSingleChoiceMatchesUncached)
{
    auto runBatch = [&](bool cacheEnabled) -> QPair<QString, bool> {
        struct ResetGuard
        {
            ~ResetGuard()
            {
                serverrules::setEvalCacheEnabledForTest(true);
            }
        } guard;
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);

        TearDown();
        SetUp();

        EXPECT_NE(putQuiet(players[0], QStringLiteral("Test Elf Tapped Watcher")), nullptr);
        Server_Card *lord = putQuiet(players[0], QStringLiteral("Test Single Choice Lord"), ZoneNames::HAND);
        Server_Card *bear = putQuiet(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
        EXPECT_NE(lord, nullptr);
        EXPECT_NE(bear, nullptr);

        GameCommand cmd;
        auto *mv = cmd.MutableExtension(Command_MoveCard::ext);
        mv->set_start_player_id(players[0]->getPlayerId());
        mv->set_start_zone(ZoneNames::HAND);
        mv->mutable_cards_to_move()->add_card()->set_card_id(lord->getId());
        mv->mutable_cards_to_move()->add_card()->set_card_id(bear->getId());
        mv->set_target_player_id(players[0]->getPlayerId());
        mv->set_target_zone(ZoneNames::TABLE);
        mv->set_x(-1);
        mv->set_y(0);
        EXPECT_EQ(send(players[0], cmd), Response::RespOk);

        const Server_Card *lordOnTable = nullptr;
        const Server_Card *bearOnTable = nullptr;
        for (const Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
            if (c->getName() == QLatin1String("Test Single Choice Lord")) {
                lordOnTable = c;
            } else if (c->getName() == QLatin1String("Test Bear")) {
                bearOnTable = c;
            }
        }
        EXPECT_NE(lordOnTable, nullptr);
        EXPECT_NE(bearOnTable, nullptr);
        return {lordOnTable ? lordOnTable->getChosenType() : QString(), bearOnTable ? bearOnTable->getTapped() : false};
    };

    const auto cached = runBatch(true);
    const auto uncached = runBatch(false);
    EXPECT_EQ(cached, uncached);
    EXPECT_EQ(cached.first, QStringLiteral("Elf"));
}

TEST_F(RulesRecomputePerfTest, OffBoardStaticIndexesTriggerGrantUnderEvalScope)
{
    Server_Card *graveGrant = putQuiet(players[0], QStringLiteral("Test Grave Trigger Grant"), ZoneNames::GRAVE);
    Server_Card *bear = makeCard(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(graveGrant, nullptr);
    ASSERT_NE(bear, nullptr);

    struct ResetGuard
    {
        ~ResetGuard()
        {
            serverrules::setEvalCacheEnabledForTest(true);
        }
    } guard;

    serverrules::setEvalCacheEnabledForTest(false);
    const GrantedTriggerSet uncached = grantedTriggersOf(game, server.library, bear);

    serverrules::setEvalCacheEnabledForTest(true);
    serverrules::BoardEvalScope evalScope(game, server.library);
    const GrantedTriggerSet cached = grantedTriggersOf(game, server.library, bear);

    EXPECT_EQ(uncached.lines.size(), 1);
    EXPECT_EQ(cached.lines.size(), uncached.lines.size());
}

TEST_F(RulesRecomputePerfTest, MassTokenCreationLatency)
{
    QList<Server_Card *> lands;
    QList<Server_Card *> flyers;
    Server_Card *bolt = nullptr;
    populateLargeBoard(lands, flyers, bolt);
    ASSERT_FALSE(lands.isEmpty());
    ASSERT_FALSE(flyers.isEmpty());

    // Add 2 Layer-4 type-changers + RemoveAllAbilities aura + cost reducer, matching a heavy late-game 4p board.
    ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Swamp Maker")), nullptr);
    ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Ooze Banner")), nullptr);
    ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Cost Reducer")), nullptr);
    Server_Card *suppressor = putQuiet(players[1], QStringLiteral("Test Suppressor"));
    ASSERT_NE(suppressor, nullptr);
    {
        GameCommand cmd;
        auto *att = cmd.MutableExtension(Command_AttachCard::ext);
        att->set_start_zone(ZoneNames::TABLE);
        att->set_card_id(suppressor->getId());
        att->set_target_player_id(players[0]->getPlayerId());
        att->set_target_zone(ZoneNames::TABLE);
        att->set_target_card_id(flyers[0]->getId());
        ASSERT_EQ(send(players[1], cmd), Response::RespOk);
    }

    Server_Card *flood = putQuiet(players[0], QStringLiteral("Test Token Flood"), ZoneNames::STACK);
    ASSERT_NE(flood, nullptr);

    const auto t0 = std::chrono::steady_clock::now();
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(flood->getId());
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    const auto t1 = std::chrono::steady_clock::now();

    // Follow-up tap & valid-targets commands with 50 tokens (+ ~135 total permanents & 200 stack triggers) on board.
    {
        GameCommand cmd;
        auto *attr = cmd.MutableExtension(Command_SetCardAttr::ext);
        attr->set_zone(ZoneNames::TABLE);
        attr->set_card_id(lands[0]->getId());
        attr->set_attribute(AttrTapped);
        attr->set_attr_value("1");
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    const auto t2 = std::chrono::steady_clock::now();
    {
        GameCommand cmd;
        auto *q = cmd.MutableExtension(Command_QueryValidTargets::ext);
        q->set_card_id(bolt->getId());
        q->set_zone(ZoneNames::STACK);
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    const auto t3 = std::chrono::steady_clock::now();

    int totalPerms = 0;
    int totalTriggers = 0;
    int totalMembers = 0;
    for (int p = 0; p < 4; ++p) {
        totalPerms += int(zone(players[p], ZoneNames::TABLE)->getCards().size());
        for (const Server_Card *c : zone(players[p], ZoneNames::STACK)->getCards()) {
            if (c->isOfferedTrigger()) {
                ++totalTriggers;
                totalMembers += c->getOfferCount();
            }
        }
    }

    const double floodMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    const double tapMs = std::chrono::duration<double, std::milli>(t2 - t1).count();
    const double targetsMs = std::chrono::duration<double, std::milli>(t3 - t2).count();
    std::cerr << "[PERF] MassTokenCreationLatency (50 tokens on " << totalPerms << " perms + " << totalTriggers
              << " grouped offers (" << totalMembers << " triggers)): resolve50=" << floodMs << " ms, postTap=" << tapMs
              << " ms, validTargets=" << targetsMs << " ms\n";
    EXPECT_GE(totalPerms, 130);
    // The server groups one watcher's offers into one token (the cap counts groups): one token per player's Test
    // Watcher, standing for every token that entered.
    EXPECT_EQ(totalTriggers, 4);
    EXPECT_GE(totalMembers, 25) << totalMembers;
    if (kTimeAndSizeHold) {
        EXPECT_LT(floodMs, 2000.0);
        EXPECT_LT(tapMs, 200.0);
        EXPECT_LT(targetsMs, 200.0);
    }
}

// combatKeywordsOf() keeps whether a WitherDamage static is in play for the whole scope.
TEST_F(RulesRecomputePerfTest, WitherDamageIsTheSameCachedAndUncached)
{
    struct ResetGuard
    {
        ~ResetGuard()
        {
            serverrules::setEvalCacheEnabledForTest(true);
        }
    } guard;
    Server_Card *bear = putQuiet(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    const auto withers = [&](bool cached) {
        serverrules::setEvalCacheEnabledForTest(cached);
        const serverrules::BoardEvalScope scope(game, server.library);
        const bool first = combatKeywordsOf(server.library, bear).contains(QStringLiteral("Wither"));
        EXPECT_EQ(combatKeywordsOf(server.library, bear).contains(QStringLiteral("Wither")), first);
        return first;
    };
    EXPECT_FALSE(withers(true));
    EXPECT_FALSE(withers(false));
    ASSERT_NE(putQuiet(players[1], QStringLiteral("Test Torment")), nullptr);
    EXPECT_TRUE(withers(true));
    EXPECT_TRUE(withers(false));
}

// An activation restriction is looked for on the permanents with a static, listed once per scope.
TEST_F(RulesRecomputePerfTest, ActivationRestrictionsAreTheSameCachedAndUncached)
{
    struct ResetGuard
    {
        ~ResetGuard()
        {
            serverrules::setEvalCacheEnabledForTest(true);
        }
    } guard;
    Server_Card *bear = putQuiet(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    const auto forbidden = [&](bool cached) {
        serverrules::setEvalCacheEnabledForTest(cached);
        const serverrules::BoardEvalScope scope(game, server.library);
        const auto ask = [&] {
            return serverrules::activationRefusal(game, server.library, players[0]->getPlayerId(), bear, nullptr, true);
        };
        const QString first = ask();
        EXPECT_EQ(ask(), first);
        return first;
    };
    EXPECT_TRUE(forbidden(true).isEmpty());
    EXPECT_TRUE(forbidden(false).isEmpty());
    ASSERT_NE(putQuiet(players[1], QStringLiteral("Test Totem")), nullptr);
    EXPECT_FALSE(forbidden(true).isEmpty());
    EXPECT_EQ(forbidden(false), forbidden(true));
}

// The mana summaries of 800 permanents, half of them mana sources: a recompute that changes nothing sends
// nothing and stays within the limit above.
TEST_F(RulesRecomputePerfTest, ManaSummariesOnAnEightHundredPermanentBoard)
{
    fillManaBoard();
    GameEventStorage settle;
    game->recomputeStatics(settle);
    GameEventStorage quiet;
    const auto start = std::chrono::steady_clock::now();
    game->recomputeStatics(quiet);
    const double quietMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    for (const auto *item : quiet.getGameEventList()) {
        EXPECT_FALSE(item->getGameEvent().HasExtension(Event_CardEffectsChanged::ext));
    }
    std::cerr << "[PERF] 800 permanents, 400 mana sources, quiet recompute: " << quietMs << " ms" << std::endl;
    if (kTimeAndSizeHold) {
        // 170 to 315 ms locally in an MSVC Debug build, and up to 460 ms seen on a loaded machine; the Release build CI
        // runs is several times faster. Without the walk's shared facts it took about 1.5 s in Debug, which still
        // fails.
        EXPECT_LT(quietMs, 600.0);
    }
}

// The same board with a permanent that adds mana to every tap of a land, and one that gives lands a five-colour
// ability: the board's bonus lines are collected once, not once per source and per colour.
TEST_F(RulesRecomputePerfTest, ManaSummariesWithATapBonusAndAManaGrant)
{
    fillManaBoard();
    const double plainMs = quietRecomputeMs();
    ASSERT_NE(makeCard(players[0], QStringLiteral("Test Lantern")), nullptr);
    const double lanternMs = quietRecomputeMs();
    ASSERT_NE(makeCard(players[0], QStringLiteral("Test Wake")), nullptr);
    const double bothMs = quietRecomputeMs();
    EXPECT_TRUE(manaSummaries(true).join(QLatin1Char('\n')).contains(QStringLiteral("amount: 2")));
    std::cerr << "[PERF] 800 permanents, quiet recompute: " << plainMs << " ms, with a mana grant " << lanternMs
              << " ms, with a tap bonus too " << bothMs << " ms" << std::endl;
    if (kTimeAndSizeHold) {
        EXPECT_LT(bothMs, 600.0);
    }
}

// Effects that have nothing to do with mana don't send every source through the bonuses and replacements.
TEST_F(RulesRecomputePerfTest, ManaSummariesWithUnrelatedEffects)
{
    fillManaBoard();
    const double plainMs = quietRecomputeMs();
    resolveSpell(QStringLiteral("Test Move Effect"));
    ASSERT_FALSE(serverrules::effectReplacementSources(game, server.library).isEmpty());
    const double effectMs = quietRecomputeMs();
    std::cerr << "[PERF] 800 permanents, quiet recompute: " << plainMs << " ms, with an unrelated Effect " << effectMs
              << " ms" << std::endl;
    if (kTimeAndSizeHold) {
        EXPECT_LT(effectMs, 600.0);
    }
}

// The kept bonus and ProduceMana lines give the answers a fresh walk gives, for each kind of holder, twice over,
// and after each holder phases out, turns face down or changes control.
TEST_F(RulesRecomputePerfTest, CachedAndUncachedManaSummariesAgree)
{
    for (int p = 0; p < 2; ++p) {
        for (const char *name : {"Test Forest", "Test Forest", "Test Mana Elf", "Test Bear"}) {
            ASSERT_NE(makeCard(players[p], QString::fromLatin1(name)), nullptr);
        }
    }
    QStringList last = manaSummaries(true);
    EXPECT_EQ(last, manaSummaries(false));
    const auto changedAndAgrees = [&](const char *what) {
        const QStringList now = manaSummaries(true);
        EXPECT_EQ(now, manaSummaries(false)) << what;
        EXPECT_NE(now, last) << what;
        last = now;
    };
    Server_Card *lantern = nullptr;
    for (const char *name : {"Test Wake", "Test Ghast", "Test Reflection", "Test Wake", "Test Lantern"}) {
        Server_Card *card = makeCard(players[0], QString::fromLatin1(name));
        ASSERT_NE(card, nullptr);
        changedAndAgrees(name);
        card->setFaceDown(true);
        changedAndAgrees("face down");
        card->setFaceDown(false);
        changedAndAgrees("face up");
        GameEventStorage ges;
        phasing::phaseOut(ges, card);
        changedAndAgrees("phased out");
        phasing::phaseIn(ges, card);
        changedAndAgrees("phased in");
        if (card->getName() == QLatin1String("Test Lantern")) {
            lantern = card;
        }
    }
    // Two different grants at once, then each of them leaves.
    Server_Card *adept = makeCard(players[0], QStringLiteral("Test Adept"));
    ASSERT_NE(adept, nullptr);
    changedAndAgrees("two grants");
    moveFromTable(lantern, players[0], players[1], ZoneNames::TABLE);
    changedAndAgrees("one grant under another player's control");
    moveFromTable(adept, players[0], players[0], ZoneNames::GRAVE);
    changedAndAgrees("the other grant gone");
    moveFromTable(lantern, players[1], players[0], ZoneNames::TABLE);
    changedAndAgrees("the first grant back");
    moveFromTable(lantern, players[0], players[0], ZoneNames::GRAVE);
    changedAndAgrees("no grant");
    resolveSpell(QStringLiteral("Test Tide"));
    changedAndAgrees("one Effect");
    resolveSpell(QStringLiteral("Test Tide"));
    changedAndAgrees("two Effects");
    resolveSpell(QStringLiteral("Test Move Effect"));
    EXPECT_EQ(manaSummaries(true), last);
    EXPECT_EQ(manaSummaries(false), last);
}

// One scope held over the changes never serves the lines of the board as it was.
TEST_F(RulesRecomputePerfTest, OneScopeSeesATapBonusComeAndGo)
{
    Server_Card *forest = makeCard(players[0], QStringLiteral("Test Forest"));
    ASSERT_NE(forest, nullptr);
    const serverrules::BoardEvalScope scope(game, server.library);
    const auto says = [&] {
        ServerInfo_CardMana mana;
        if (const auto summary = ManaTapper(game, players[0], server.library).summary(forest)) {
            summary->fillProto(&mana);
        }
        return mana.abilities_size() == 1 ? mana.abilities(0).produces() + std::to_string(mana.abilities(0).amount())
                                          : std::string();
    };
    EXPECT_EQ(says(), "G1");
    for (const char *name : {"Test Wake", "Test Reflection"}) {
        Server_Card *card = makeCard(players[0], QString::fromLatin1(name));
        ASSERT_NE(card, nullptr);
        EXPECT_EQ(says(), "G2") << name;
        card->setFaceDown(true);
        EXPECT_EQ(says(), "G1") << name << " face down";
        card->setFaceDown(false);
        EXPECT_EQ(says(), "G2") << name << " face up";
        GameEventStorage ges;
        phasing::phaseOut(ges, card);
        EXPECT_EQ(says(), "G1") << name << " phased out";
        phasing::phaseIn(ges, card);
        EXPECT_EQ(says(), "G2") << name << " phased in";
        const auto moveTo = [&](Server_Player *from, Server_Player *to, const char *zoneName) {
            CardToMove move;
            move.set_card_id(card->getId());
            EXPECT_EQ(from->moveCard(ges, zone(from, ZoneNames::TABLE), {&move}, zone(to, zoneName), 0, 0),
                      Response::RespOk);
        };
        moveTo(players[0], players[1], ZoneNames::TABLE);
        EXPECT_EQ(says(), "G1") << name << " under another player's control";
        moveTo(players[1], players[0], ZoneNames::TABLE);
        EXPECT_EQ(says(), "G2") << name << " back";
        moveTo(players[0], players[0], ZoneNames::GRAVE);
        EXPECT_EQ(says(), "G1") << name << " gone";
    }
    resolveSpell(QStringLiteral("Test Move Effect"));
    EXPECT_EQ(says(), "G1");
    resolveSpell(QStringLiteral("Test Tide"));
    EXPECT_EQ(says(), "UG1");
}

// Command-zone tap bonuses are cached in TapModifierLines; command-zone inserts, removes and clears drop it.
TEST_F(RulesRecomputePerfTest, OneScopeSeesACommandZoneBonusComeAndGo)
{
    Server_Card *forest = makeCard(players[0], QStringLiteral("Test Forest"));
    ASSERT_NE(forest, nullptr);
    const serverrules::BoardEvalScope scope(game, server.library);
    const auto says = [&] {
        ServerInfo_CardMana mana;
        if (const auto summary = ManaTapper(game, players[0], server.library).summary(forest)) {
            summary->fillProto(&mana);
        }
        return mana.abilities_size() == 1 ? mana.abilities(0).produces() + std::to_string(mana.abilities(0).amount())
                                          : std::string();
    };
    EXPECT_EQ(says(), "G1");
    Server_Card *cmd = makeCard(players[0], QStringLiteral("Test Cmd Bonus"), ZoneNames::COMMAND);
    ASSERT_NE(cmd, nullptr);
    EXPECT_EQ(says(), "WG1");
    {
        CardToMove move;
        move.set_card_id(cmd->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::COMMAND), {&move},
                                       zone(players[0], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }
    EXPECT_EQ(says(), "G1");
    {
        CardToMove move;
        move.set_card_id(cmd->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[0]->moveCard(ges, zone(players[0], ZoneNames::GRAVE), {&move},
                                       zone(players[0], ZoneNames::COMMAND), 0, 0),
                  Response::RespOk);
    }
    EXPECT_EQ(says(), "WG1");
    zone(players[0], ZoneNames::COMMAND)->clear();
    EXPECT_EQ(says(), "G1");
}

// Direct Server_Game EffectStatic mutations drop the active eval cache inside one BoardEvalScope.
TEST_F(RulesRecomputePerfTest, OneScopeSeesEffectStaticsAddedAndRemoved)
{
    Server_Card *forest = makeCard(players[0], QStringLiteral("Test Forest"));
    Server_Card *tide = makeCard(players[0], QStringLiteral("Test Tide"), ZoneNames::GRAVE);
    ASSERT_NE(forest, nullptr);
    ASSERT_NE(tide, nullptr);
    const serverrules::BoardEvalScope scope(game, server.library);
    const auto says = [&] {
        ServerInfo_CardMana mana;
        if (const auto summary = ManaTapper(game, players[0], server.library).summary(forest)) {
            summary->fillProto(&mana);
        }
        return mana.abilities_size() == 1 ? mana.abilities(0).produces() + std::to_string(mana.abilities(0).amount())
                                          : std::string();
    };
    EXPECT_EQ(says(), "G1");

    EffectStatic effect;
    effect.controllerId = players[0]->getPlayerId();
    effect.sourcePlayerId = players[0]->getPlayerId();
    effect.sourceCardId = tide->getId();
    effect.sourceCard = tide;
    effect.sourceObject = tide;
    effect.sourceRecorded = true;
    effect.triggers = {QStringLiteral("ForestTrigger")};

    const int firstId = game->addEffectStatic(effect);
    EXPECT_EQ(says(), "UG1");
    EffectStatic added = effect;
    added.id = firstId;
    game->removeEffectStatic(added);
    EXPECT_EQ(says(), "G1");

    const int secondId = game->addEffectStatic(effect);
    EXPECT_EQ(says(), "UG1");
    game->removeEffectStaticById(secondId);
    EXPECT_EQ(says(), "G1");
}

// One scope held over the changes never serves the granted mana abilities of the board as it was.
TEST_F(RulesRecomputePerfTest, OneScopeSeesAManaGrantComeAndGo)
{
    Server_Card *forest = makeCard(players[0], QStringLiteral("Test Forest"));
    ASSERT_NE(forest, nullptr);
    const serverrules::BoardEvalScope scope(game, server.library);
    const auto says = [&] {
        ServerInfo_CardMana mana;
        if (const auto summary = ManaTapper(game, players[0], server.library).summary(forest)) {
            summary->fillProto(&mana);
        }
        QStringList made;
        for (const auto &ability : mana.abilities()) {
            made << QString::fromStdString(ability.produces());
        }
        made.sort();
        return made.join(QLatin1Char(' ')).toStdString();
    };
    const auto comesAndGoes = [&](const char *name, const std::string &without, const std::string &with) {
        EXPECT_EQ(says(), without) << "before " << name;
        Server_Card *card = makeCard(players[0], QString::fromLatin1(name));
        ASSERT_NE(card, nullptr);
        EXPECT_EQ(says(), with) << name;
        card->setFaceDown(true);
        EXPECT_EQ(says(), without) << name << " face down";
        card->setFaceDown(false);
        EXPECT_EQ(says(), with) << name << " face up";
        GameEventStorage ges;
        phasing::phaseOut(ges, card);
        EXPECT_EQ(says(), without) << name << " phased out";
        phasing::phaseIn(ges, card);
        EXPECT_EQ(says(), with) << name << " phased in";
        moveFromTable(card, players[0], players[1], ZoneNames::TABLE);
        EXPECT_EQ(says(), without) << name << " under another player's control";
        moveFromTable(card, players[1], players[0], ZoneNames::TABLE);
        EXPECT_EQ(says(), with) << name << " back";
        moveFromTable(card, players[0], players[0], ZoneNames::GRAVE);
        EXPECT_EQ(says(), without) << name << " gone";
    };
    comesAndGoes("Test Lantern", "G", "G WUBRG");
    comesAndGoes("Test Adept", "G", "G W");
    ASSERT_NE(makeCard(players[0], QStringLiteral("Test Lantern")), nullptr);
    comesAndGoes("Test Adept", "G WUBRG", "G W WUBRG");
}

// Event_CardEffectsChanged: with many tokens, four devotion gods and keyword lords, a recompute that changes nothing
// sends nothing, a pump on every creature sends each changed card once, and both stay within the limits above.
TEST_F(RulesRecomputePerfTest, CardEffectsEventOnALargeBoard)
{
    QList<Server_Card *> lands;
    QList<Server_Card *> flyers;
    Server_Card *bolt = nullptr;
    populateLargeBoard(lands, flyers, bolt);
    for (int i = 0; i < 4; ++i) {
        ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Devotion God")), nullptr);
    }
    for (int i = 0; i < 2; ++i) {
        ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Keyword Lord")), nullptr);
    }
    Server_Card *flood = putQuiet(players[0], QStringLiteral("Test Token Flood"), ZoneNames::STACK);
    ASSERT_NE(flood, nullptr);
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(flood->getId());
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    const auto changedCards = [](const GameEventStorage &ges) {
        int cards = 0;
        for (const auto *item : ges.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_CardEffectsChanged::ext)) {
                cards += item->getGameEvent().GetExtension(Event_CardEffectsChanged::ext).cards_size();
            }
        }
        return cards;
    };
    const auto recompute = [&](GameEventStorage &ges) {
        const auto start = std::chrono::steady_clock::now();
        game->recomputeStatics(ges);
        return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    };
    {
        GameEventStorage settle;
        recompute(settle);
    }
    GameEventStorage quiet;
    const double quietMs = recompute(quiet);
    EXPECT_EQ(changedCards(quiet), 0);

    // A buff on each of the player's permanents: the summaries are read for all of them.
    const QList<Server_Card *> table = zone(players[0], ZoneNames::TABLE)->getCards();
    ASSERT_GE(table.size(), 50);
    QList<EndOfTurnBuff> buffs;
    for (const Server_Card *card : table) {
        EndOfTurnBuff buff;
        buff.targetPlayerId = players[0]->getPlayerId();
        buff.targetCardId = card->getId();
        buff.addKeywords = {QStringLiteral("Trample")};
        buff.sourceName = QStringLiteral("Test Overrun");
        buffs.append(buff);
    }
    effecthandlers::addBuffsRecordedByCaller(game, buffs);
    GameEventStorage pumped;
    const double pumpedMs = recompute(pumped);
    EXPECT_EQ(changedCards(pumped), table.size());
    GameEventStorage still;
    const double stillMs = recompute(still);
    EXPECT_EQ(changedCards(still), 0);
    std::cerr << "[PERF] CardEffectsEventOnALargeBoard (" << table.size()
              << " permanents of one player): quiet=" << quietMs << " ms, pumped=" << pumpedMs
              << " ms, still pumped=" << stillMs << " ms\n";
    if (kTimeAndSizeHold) {
        EXPECT_LT(quietMs, 200.0); // the limit of one tap on the board of MassTokenCreationLatency
        EXPECT_LT(pumpedMs, 200.0);
        EXPECT_LT(stillMs, 200.0);
    }
}

TEST_F(RulesRecomputePerfTest, ConditionalTypeGrantAndBoardViewCacheParity)
{
    struct ResetGuard
    {
        ~ResetGuard()
        {
            serverrules::setEvalCacheEnabledForTest(true);
        }
    } guard;

    // 2 copies of Test Devotion God (devotion to G/W = 4 < 7 -> NOT creatures) + 3 copies of Test Keyword Lord
    // (adds 6 W devotion? No, place Keyword Lords on player 1 first, then add devotion for player 0).
    Server_Card *god1 = putQuiet(players[0], QStringLiteral("Test Devotion God"));
    Server_Card *god2 = putQuiet(players[0], QStringLiteral("Test Devotion God"));
    Server_Card *bear = makeCard(players[0], QStringLiteral("Test Bear"));
    Server_Card *starfield = putQuiet(players[0], QStringLiteral("Test Starfield"));
    Server_Card *anthem = putQuiet(players[0], QStringLiteral("Test Anthem"));
    ASSERT_NE(god1, nullptr);
    ASSERT_NE(god2, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(starfield, nullptr);
    ASSERT_NE(anthem, nullptr);
    // Player 0 has 4 enchantments (god1, god2, starfield, anthem) and G/W devotion = 2 + 2 + 1 + 1 + 1 = 7?
    // Test Bear is 1G (+1 G), Test Starfield is 4W (+1 W), Test Anthem is 1W (+1 W) -> 2+2+1+1+1 = 7!
    // Check both below threshold (before adding extra devotion) and above threshold.
    Server_Card *lord1 = putQuiet(players[1], QStringLiteral("Test Keyword Lord"));
    Server_Card *lord2 = putQuiet(players[1], QStringLiteral("Test Keyword Lord"));
    Server_Card *p1Bear = putQuiet(players[1], QStringLiteral("Test Bear"));
    ASSERT_NE(lord1, nullptr);
    ASSERT_NE(lord2, nullptr);
    ASSERT_NE(p1Bear, nullptr);

    // Move bear to grave so P0 devotion to G/W is 6 (< 7) and enchantments = 4 (< 5).
    {
        GameEventStorage ges;
        serverrules::BoardEvalScope evalScope(game, server.library);
        game->recomputeStatics(ges);
    }

    auto snapshotFacts = [&](bool cacheEnabled) {
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);
        std::optional<serverrules::BoardEvalScope> scope;
        if (cacheEnabled) {
            scope.emplace(game, server.library);
        }
        QList<QPair<QStringList, QStringList>> out;
        for (const Server_Card *c : {god1, god2, bear, starfield, anthem, lord1, lord2, p1Bear}) {
            const rules::CardFacts f = serverrules::factsOf(server.library, c, true);
            const GrantedKeywords gk = grantedKeywordsOf(game, server.library, c);
            QStringList types = f.types;
            QStringList kws = gk.keywords;
            types.sort();
            kws.sort();
            out.append({types, kws});
        }
        return out;
    };

    // High devotion (7 >= 7): gods stay creatures; Starfield + Swamp Maker cached vs uncached parity holds.
    Server_Card *forest = putQuiet(players[0], QStringLiteral("Test Forest"));
    Server_Card *swampMaker = putQuiet(players[0], QStringLiteral("Test Swamp Maker"));
    ASSERT_NE(forest, nullptr);
    ASSERT_NE(swampMaker, nullptr);
    const auto highCached = snapshotFacts(true);
    const auto highUncached = snapshotFacts(false);
    EXPECT_EQ(highCached, highUncached);
    EXPECT_TRUE(highCached[0].first.contains(QStringLiteral("Creature")));
    EXPECT_TRUE(highCached[1].first.contains(QStringLiteral("Creature")));
    EXPECT_TRUE(highCached[7].second.contains(QStringLiteral("Hexproof")));

    // Verify Swamp Maker adds Swamp to Test Forest identically with and without cache.
    {
        serverrules::setEvalCacheEnabledForTest(false);
        const rules::CardFacts forestUncached = serverrules::factsOf(server.library, forest, true);
        serverrules::setEvalCacheEnabledForTest(true);
        serverrules::BoardEvalScope scope(game, server.library);
        const rules::CardFacts forestCached = serverrules::factsOf(server.library, forest, true);
        EXPECT_EQ(forestCached.types, forestUncached.types);
        EXPECT_TRUE(forestCached.types.contains(QStringLiteral("Swamp")));
    }

    // Add a 5th enchantment (Watcher = 1G) on player 0 and verify Starfield parity (cached == uncached).
    Server_Card *watcher = putQuiet(players[0], QStringLiteral("Test Watcher"));
    ASSERT_NE(watcher, nullptr);
    const auto starCached = snapshotFacts(true);
    const auto starUncached = snapshotFacts(false);
    EXPECT_EQ(starCached, starUncached);

    // Verify low devotion (< 7) on player 2: 2 copies of Test Devotion God alone = 4 G/W devotion (< 7 -> NOT
    // creatures).
    Server_Card *p2God1 = putQuiet(players[2], QStringLiteral("Test Devotion God"));
    Server_Card *p2God2 = putQuiet(players[2], QStringLiteral("Test Devotion God"));
    ASSERT_NE(p2God1, nullptr);
    ASSERT_NE(p2God2, nullptr);
    serverrules::setEvalCacheEnabledForTest(false);
    const rules::CardFacts p2God1Uncached = serverrules::factsOf(server.library, p2God1, true);
    const rules::CardFacts p2God2Uncached = serverrules::factsOf(server.library, p2God2, true);
    serverrules::setEvalCacheEnabledForTest(true);
    {
        serverrules::BoardEvalScope scope(game, server.library);
        const rules::CardFacts p2God1Cached = serverrules::factsOf(server.library, p2God1, true);
        const rules::CardFacts p2God2Cached = serverrules::factsOf(server.library, p2God2, true);
        EXPECT_EQ(p2God1Cached.types, p2God1Uncached.types);
        EXPECT_EQ(p2God2Cached.types, p2God2Uncached.types);
        EXPECT_FALSE(p2God1Cached.types.contains(QStringLiteral("Creature")));
        EXPECT_FALSE(p2God2Cached.types.contains(QStringLiteral("Creature")));
    }
}

// The ability facts (BoardEvalCache::abilityFacts, parsedAbilityChanges, manaTypeReplaced, anyAbilityChange): the same
// with and without the cache, whichever card is asked first, on a board with many lines that change abilities.
TEST_F(RulesRecomputePerfTest, AbilityFactsParityAndLatency)
{
    struct ResetGuard
    {
        ~ResetGuard()
        {
            serverrules::setEvalCacheEnabledForTest(true);
        }
    } guard;
    QList<Server_Card *> lands;
    QList<Server_Card *> flyers;
    Server_Card *bolt = nullptr;
    populateLargeBoard(lands, flyers, bolt);
    for (Server_Player *player : players) {
        for (int i = 0; i < 10; ++i) {
            ASSERT_NE(putQuiet(player, QStringLiteral("Test Self Pinger")), nullptr);
        }
    }
    ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Ability Rite")), nullptr);

    QList<Server_Card *> cards;
    for (Server_Player *player : players) {
        cards.append(zone(player, ZoneNames::TABLE)->getCards());
    }
    using Row = std::tuple<bool, bool, QStringList, bool, bool, bool, bool, bool, bool>;
    // Reads without a shared cache are slow, so they take a sample: every tenth card and the ones named below.
    QList<Server_Card *> sample = {flyers.first(), flyers.last(), lands.first()};
    for (qsizetype i = 0; i < cards.size(); i += 10) {
        sample.append(cards[i]);
    }
    const auto read = [&](const QList<Server_Card *> &from, bool backwards) {
        QHash<const Server_Card *, Row> rows;
        for (qsizetype i = 0; i < from.size(); ++i) {
            const Server_Card *card = from[backwards ? from.size() - 1 - i : i];
            const rules::CardFacts f = serverrules::factsOf(server.library, card, true);
            rows.insert(card, Row{f.hasManaAbility, f.manaFactsKnown, f.producedMana, f.producedManaKnown,
                                  f.hasActivatedAbility, f.hasTapAbility, f.hasNonTapActivatedAbility,
                                  f.activatedAbilitiesKnown, f.hasOtherActivatedAbility});
        }
        return rows;
    };
    const auto check = [&] {
        serverrules::setEvalCacheEnabledForTest(false);
        const auto uncached = read(sample, false);
        serverrules::setEvalCacheEnabledForTest(true);
        const auto unscopedStart = std::chrono::steady_clock::now();
        const auto unscoped = read(sample, false); // each read outside a scope
        const double unscopedMs =
            std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - unscopedStart).count();
        std::cout << "[PERF] ability facts of " << sample.size() << " permanents outside a scope: " << unscopedMs
                  << " ms\n";
        EXPECT_EQ(unscoped, uncached);
        EXPECT_LT(unscopedMs, 1000.0); // 2100 ms on CI while the type and keyword walks ran without a board index
        serverrules::BoardEvalScope scope(game, server.library);
        const auto start = std::chrono::steady_clock::now();
        const auto cached = read(cards, true);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
        std::cout << "[PERF] ability facts of " << cards.size() << " permanents: " << ms << " ms\n";
        for (const Server_Card *card : sample) {
            EXPECT_EQ(cached.value(card), uncached.value(card)) << card->getName().toStdString();
        }
        EXPECT_LT(ms, 500.0);
        return cached;
    };
    const auto before = check();
    EXPECT_TRUE(std::get<0>(before.value(flyers.first()))); // the Rite's ability
    EXPECT_FALSE(std::get<0>(before.value(flyers.last())));
    EXPECT_EQ(std::get<2>(before.value(lands.first())), QStringList{QStringLiteral("G")});

    ASSERT_NE(putQuiet(players[1], QStringLiteral("Test Taint")), nullptr);
    const auto tainted = check();
    EXPECT_TRUE(std::get<2>(tainted.value(lands.first())).isEmpty());
    EXPECT_FALSE(std::get<3>(tainted.value(lands.first())));
}

TEST_F(RulesRecomputePerfTest, ShocklandPromptSnapshotAndTurnLatency)
{
    QList<Server_Card *> lands;
    QList<Server_Card *> flyers;
    Server_Card *bolt = nullptr;
    populateLargeBoard(lands, flyers, bolt);
    ASSERT_FALSE(lands.isEmpty());

    // Add multiple conditional type-changers + keyword grantors (mimicking late-game Zur/Miku/Thassa boards).
    for (int i = 0; i < 4; ++i) {
        ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Devotion God")), nullptr);
        ASSERT_NE(putQuiet(players[1], QStringLiteral("Test Keyword Lord")), nullptr);
    }
    ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Starfield")), nullptr);
    ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Swamp Maker")), nullptr);

    Server_Card *shock = putQuiet(players[0], QStringLiteral("Test Shockland"), ZoneNames::HAND);
    ASSERT_NE(shock, nullptr);

    // 1. Play shockland from hand -> deferred EnterPromptQueue prompt + answer "pay".
    const auto t0 = std::chrono::steady_clock::now();
    {
        GameCommand cmd;
        auto *mv = cmd.MutableExtension(Command_MoveCard::ext);
        mv->set_start_player_id(players[0]->getPlayerId());
        mv->set_start_zone(ZoneNames::HAND);
        mv->mutable_cards_to_move()->add_card()->set_card_id(shock->getId());
        mv->set_target_player_id(players[0]->getPlayerId());
        mv->set_target_zone(ZoneNames::TABLE);
        mv->set_x(-1);
        mv->set_y(0);
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    const auto t1 = std::chrono::steady_clock::now();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const int promptId = game->getPendingResolve()->promptId;
    {
        GameCommand cmd;
        auto *pr = cmd.MutableExtension(Command_PromptResponse::ext);
        pr->set_prompt_id(promptId);
        pr->add_option(0); // "pay" (Pay 2 life)
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    const auto t2 = std::chrono::steady_clock::now();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[0]->getLifeTotal(), 38);

    // 2. Tap a land for mana (exercises payMillCost + grantedManaOf + BoardEvalScope).
    {
        GameCommand cmd;
        auto *tap = cmd.MutableExtension(Command_TapForMana::ext);
        tap->set_card_id(lands.first()->getId());
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    const auto t3 = std::chrono::steady_clock::now();

    // 3. Full game-state snapshot to all players (exercises sendGameStateToPlayers + createGameStateChangedEvent).
    game->sendGameStateToPlayers();
    const auto t4 = std::chrono::steady_clock::now();

    // 4. Advance turn (exercises beginPhaseAllowed, untapRestrictedCards, untapForOtherPlayerStatics).
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_NextTurn::ext);
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    const auto t5 = std::chrono::steady_clock::now();

    const double shockPlayMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
    const double shockAnswerMs = std::chrono::duration<double, std::milli>(t2 - t1).count();
    const double tapManaMs = std::chrono::duration<double, std::milli>(t3 - t2).count();
    const double snapshotMs = std::chrono::duration<double, std::milli>(t4 - t3).count();
    const double nextTurnMs = std::chrono::duration<double, std::milli>(t5 - t4).count();
    std::cerr << "[PERF] ShocklandPromptSnapshotAndTurnLatency: shockPlay=" << shockPlayMs
              << " ms, shockAnswer=" << shockAnswerMs << " ms, tapMana=" << tapManaMs << " ms, snapshot=" << snapshotMs
              << " ms, nextTurn=" << nextTurnMs << " ms\n";

    if (kTimeAndSizeHold) {
        EXPECT_LT(shockPlayMs, 500.0);
        EXPECT_LT(shockAnswerMs, 500.0);
        EXPECT_LT(tapManaMs, 500.0);
        EXPECT_LT(snapshotMs, 500.0);
        EXPECT_LT(nextTurnMs, 500.0);
    }
}

/// With Humility out, every read of a creature's abilities has to look for the removal first.
/// Two boards: one where Humility works, and one with permanents that are creatures only under a condition (a devotion
/// god, Starfield of Nyx). There the server can't tell what is a creature, so it leaves Humility to the players, but it
/// still looks for the removal each time.
TEST_F(RulesRecomputePerfTest, TurnChangeAndCyclingLatencyWithAbilityRemoval)
{
    measureTurnChangeWithAbilityRemoval(false);
}

TEST_F(RulesRecomputePerfTest, TurnChangeAndCyclingLatencyWithAbilityRemovalAndUnsureTypes)
{
    measureTurnChangeWithAbilityRemoval(true);
}

/// What these reads look for first is the card's own line; a creature that lost it still doesn't count.
TEST_F(RulesRecomputePerfTest, TurnChangeLinesOfACreatureEndWithItsAbilities)
{
    const int green = ManaTapper::counterIdFor(players[0], QLatin1Char('G'));
    Server_Counter *pool = players[0]->getCounters().value(green, nullptr);
    ASSERT_NE(pool, nullptr);
    ASSERT_NE(makeCard(players[0], QStringLiteral("Test Mana Keeper")), nullptr);
    ASSERT_NE(makeCard(players[1], QStringLiteral("Test Draw Skipper")), nullptr);
    const auto passStep = [&](int from) {
        game->turn().setActivePhase(from);
        EXPECT_TRUE(pool->setCount(2) || pool->getCount() == 2);
        game->turn().setActivePhase(from + 1);
        return pool->getCount();
    };
    const auto drawStepSkipped = [&](Server_Player *active) {
        game->turn().setActivePlayer(active->getPlayerId());
        game->turn().setActivePhase(1);
        game->turn().setActivePhase(2);
        return game->turn().getActivePhase() != 2;
    };
    EXPECT_EQ(passStep(3), 2) << "kept while the creature has its ability";
    EXPECT_TRUE(drawStepSkipped(players[1]));
    EXPECT_FALSE(drawStepSkipped(players[2]));

    ASSERT_NE(makeCard(players[2], QStringLiteral("Test Humility")), nullptr);
    game->turn().setActivePlayer(players[0]->getPlayerId());
    EXPECT_EQ(passStep(3), 0) << "Humility took the ability away";
    EXPECT_FALSE(drawStepSkipped(players[1]));
}

TEST_F(RulesRecomputePerfTest, EtbCountersRemoveKeywordAndDamageParity)
{
    struct ResetGuard
    {
        ~ResetGuard()
        {
            serverrules::setEvalCacheEnabledForTest(true);
        }
    } guard;

    // 1. Verify anyRemoveKeyword index fast-path vs present RemoveKeyword static parity.
    Server_Card *flyer = putQuiet(players[0], QStringLiteral("Test Flyer"));
    ASSERT_NE(flyer, nullptr);
    auto checkFlyerKw = [&](bool cacheEnabled) {
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);
        std::optional<serverrules::BoardEvalScope> scope;
        if (cacheEnabled) {
            scope.emplace(game, server.library);
        }
        bool unknown = false;
        QStringList kws = combatKeywordsOf(server.library, flyer, &unknown);
        kws.sort();
        return QPair<QStringList, bool>{kws, unknown};
    };
    const auto beforeCached = checkFlyerKw(true);
    const auto beforeUncached = checkFlyerKw(false);
    EXPECT_EQ(beforeCached, beforeUncached);
    EXPECT_TRUE(beforeCached.first.contains(QStringLiteral("Flying")));

    ASSERT_NE(putQuiet(players[1], QStringLiteral("Test Remove Flying")), nullptr);
    const auto afterCached = checkFlyerKw(true);
    const auto afterUncached = checkFlyerKw(false);
    EXPECT_EQ(afterCached, afterUncached);
    EXPECT_FALSE(afterCached.first.contains(QStringLiteral("Flying")));

    // 2. Verify etbOtherCounterCards index + nested BoardEvalScope invalidation parity on a multi-card ETB batch.
    auto runEtbBatch = [&](bool cacheEnabled) -> QList<int> {
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);
        TearDown();
        SetUp();

        EXPECT_NE(putQuiet(players[0], QStringLiteral("Test Etb Other Counter")), nullptr);
        Server_Card *b1 = putQuiet(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
        Server_Card *b2 = putQuiet(players[0], QStringLiteral("Test Bear"), ZoneNames::HAND);
        EXPECT_NE(b1, nullptr);
        EXPECT_NE(b2, nullptr);

        GameCommand cmd;
        auto *mv = cmd.MutableExtension(Command_MoveCard::ext);
        mv->set_start_player_id(players[0]->getPlayerId());
        mv->set_start_zone(ZoneNames::HAND);
        mv->mutable_cards_to_move()->add_card()->set_card_id(b1->getId());
        mv->mutable_cards_to_move()->add_card()->set_card_id(b2->getId());
        mv->set_target_player_id(players[0]->getPlayerId());
        mv->set_target_zone(ZoneNames::TABLE);
        mv->set_x(-1);
        mv->set_y(0);
        EXPECT_EQ(send(players[0], cmd), Response::RespOk);

        QList<int> counts;
        for (const Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
            if (c->getName() == QLatin1String("Test Bear")) {
                counts.append(c->getCounter(c->counterIdForType(QStringLiteral("+1/+1"))));
            }
        }
        std::sort(counts.begin(), counts.end());
        return counts;
    };
    const QList<int> etbCached = runEtbBatch(true);
    const QList<int> etbUncached = runEtbBatch(false);
    EXPECT_EQ(etbCached, (QList<int>{1, 1}));
    EXPECT_EQ(etbCached, etbUncached);
}

// A stolen permanent answers owner-based selectors the same with and without the eval cache.
TEST_F(RulesRecomputePerfTest, StolenPermanentOwnerParity)
{
    struct ResetGuard
    {
        ~ResetGuard()
        {
            serverrules::setEvalCacheEnabledForTest(true);
        }
    } guard;

    Server_Card *bear = putQuiet(players[1], QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    {
        CardToMove move;
        move.set_card_id(bear->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::TABLE), {&move},
                                       zone(players[0], ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
    }
    const auto count = [&](bool cacheEnabled) {
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);
        std::optional<serverrules::BoardEvalScope> scope;
        if (cacheEnabled) {
            scope.emplace(game, server.library);
        }
        const auto board = serverrules::buildBoardShared({players[0], players[1], players[2], players[3]},
                                                         server.library, players[0], nullptr, false);
        const rules::ValidSelector selector =
            rules::ValidSelector::parse(QStringLiteral("Permanent.YouDontOwn+YouCtrl"));
        int yes = 0;
        for (const rules::CardFacts &facts : board->battlefield) {
            yes += selector.matches(facts) == rules::Match::Yes ? 1 : 0;
        }
        return yes;
    };
    EXPECT_EQ(count(true), 1) << "the bear is controlled by player 0 but owned by player 1";
    EXPECT_EQ(count(false), 1);
}

TEST_F(RulesRecomputePerfTest, MultiPlayerTokenAndDamageLatency)
{
    QList<Server_Card *> lands;
    QList<Server_Card *> flyers;
    Server_Card *bolt = nullptr;
    populateLargeBoard(lands, flyers, bolt);

    for (int i = 0; i < 4; ++i) {
        ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Devotion God")), nullptr);
        ASSERT_NE(putQuiet(players[1], QStringLiteral("Test Keyword Lord")), nullptr);
    }
    ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Swamp Maker")), nullptr);

    Server_Card *chain = putQuiet(players[0], QStringLiteral("Test Avernus Chain"), ZoneNames::STACK);
    ASSERT_NE(chain, nullptr);

    const auto t0 = std::chrono::steady_clock::now();
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(chain->getId());
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    const auto t1 = std::chrono::steady_clock::now();

    const double ms = std::chrono::duration<double, std::milli>(t1 - t0).count();
    std::cerr << "[PERF] MultiPlayerTokenAndDamageLatency (40 tokens + 4-player damage on ~130 perms): " << ms
              << " ms\n";

    for (int p = 0; p < 4; ++p) {
        EXPECT_EQ(players[p]->getLifeTotal(), 37);
        int tokens = 0;
        for (const Server_Card *c : zone(players[p], ZoneNames::TABLE)->getCards()) {
            if (c->getTokenScript() == QLatin1String("w_1_1_test")) {
                ++tokens;
            }
        }
        EXPECT_EQ(tokens, 10);
    }
    // GitHub's machines vary: this resolve has taken up to 1,095 ms on a slow one. That must not fail a PR, so the
    // higher limit there only catches the resolve getting much slower.
    const double limitMs = qEnvironmentVariableIsSet("GITHUB_ACTIONS") ? 1500.0 : 500.0;
    if (kTimeAndSizeHold) {
        EXPECT_LT(ms, limitMs);
    }
}

namespace
{
/// What the two replacement readers say right now: the card blocking a move to the graveyard and the card refusing a
/// draw by @p drawer. Run inside a BoardEvalScope so the index (when the cache is on) is the one in play.
QStringList replacementReaders(Server_Game *game, const rules::CardScriptLibrary &library, Server_Player *drawer)
{
    serverrules::BoardEvalScope scope(game, library);
    QList<Server_Player *> live;
    for (Server_AbstractPlayer *each : game->getPlayers()) {
        if (auto *p = qobject_cast<Server_Player *>(each)) {
            live.append(p);
        }
    }
    const Server_Card *move =
        effectsupport::blockingReplacer(library, live, rules::ReplacementSpec::MoveEvent, nullptr,
                                        QStringLiteral("Battlefield"), QStringLiteral("Graveyard"));
    const effectsupport::DrawReplacementPlan plan =
        effectsupport::planDrawReplacement(game, library, drawer, 1, effectsupport::DrawCheckContext{});
    return {move ? move->getName() : QStringLiteral("-"),
            plan.refusedBy ? plan.refusedBy->getName() : QStringLiteral("-"), QString::number(plan.draws)};
}
} // namespace

// The replacement index only skips scans that find nothing, so cached and uncached readers agree for a
// replacement on the battlefield, in the command zone (which no reader looks at) and from an Effect.
TEST_F(RulesRecomputePerfTest, ReplacementIndexParity)
{
    enum class Where
    {
        Battlefield,
        Command,
        Effect
    };
    const auto run = [&](bool cacheEnabled, Where where, bool draw) {
        struct ResetGuard
        {
            ~ResetGuard()
            {
                serverrules::setEvalCacheEnabledForTest(true);
            }
        } guard;
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);
        TearDown();
        SetUp();
        const QString card = draw ? QStringLiteral("Test Draw Stopper") : QStringLiteral("Test Move Stopper");
        EXPECT_NE(makeCard(players[0], QStringLiteral("Test Bear")), nullptr);
        switch (where) {
            case Where::Battlefield:
                EXPECT_NE(putQuiet(players[0], card), nullptr);
                break;
            case Where::Command:
                EXPECT_NE(putQuiet(players[0], card, ZoneNames::COMMAND), nullptr);
                break;
            case Where::Effect: {
                Server_Card *spell = putQuiet(players[0], QStringLiteral("Test Move Effect"), ZoneNames::STACK);
                EXPECT_NE(spell, nullptr);
                GameCommand cmd;
                cmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
                EXPECT_EQ(send(players[0], cmd), Response::RespOk);
                break;
            }
        }
        return replacementReaders(game, server.library, players[0]);
    };
    QStringList refusing;
    for (const Where where : {Where::Battlefield, Where::Command, Where::Effect}) {
        for (const bool draw : {true, false}) {
            const QStringList cached = run(true, where, draw);
            const QStringList uncached = run(false, where, draw);
            EXPECT_EQ(cached, uncached) << int(where) << " draw=" << draw;
            if (cached.value(0) != QLatin1String("-") || cached.value(1) != QLatin1String("-")) {
                refusing.append(cached.join(QLatin1Char('|')));
            }
        }
    }
    // The battlefield cards (draw and move) and the Effect (both rounds) really do refuse, so the parity above is not
    // two empty answers.
    EXPECT_EQ(refusing.size(), 4) << refusing.join(QLatin1Char(';')).toStdString();
}

// Counters are answered the same with the replacement index and without it: the line that blocks them, or how
// many land.
TEST_F(RulesRecomputePerfTest, CounterLinesParity)
{
    const auto run = [&](bool cacheEnabled, const QStringList &board) {
        struct ResetGuard
        {
            ~ResetGuard()
            {
                serverrules::setEvalCacheEnabledForTest(true);
            }
        } guard;
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);
        TearDown();
        SetUp();
        Server_Card *mine = makeCard(players[0], QStringLiteral("Test Bear"));
        Server_Card *theirs = putQuiet(players[1], QStringLiteral("Test Bear"));
        for (const QString &name : board) {
            EXPECT_NE(makeCard(players[0], name), nullptr);
        }
        QStringList out;
        const QList<QPair<Server_Card *, Server_Player *>> bears = {{mine, players[0]}, {theirs, players[1]}};
        for (const auto &[bear, controller] : bears) {
            for (const char *type : {"P1P1", "CHARGE"}) {
                const QString kind = QString::fromLatin1(type);
                const Server_Card *blocker = effectsupport::counterBlocker(
                    server.library, serverrules::livePlayers(game),
                    effectsupport::CounterPlacement::onCard(bear, controller, kind, players[0]));
                out.append(blocker ? blocker->getName()
                                   : QString::number(effectsupport::replacedCounterCount(
                                         server.library, serverrules::livePlayers(game), bear, controller, kind, 1,
                                         players[0])));
            }
        }
        return out.join(QLatin1Char('|'));
    };
    const QString scales = QStringLiteral("Test Counter Scales");
    const QString oddity = QStringLiteral("Test Counter Oddity");
    const QString humility = QStringLiteral("Test Humility");
    const QList<QPair<QStringList, QString>> boards = {
        {{}, QStringLiteral("1|1|1|1")},
        {{scales}, QStringLiteral("2|1|1|1")},
        {{oddity}, QStringLiteral("Test Counter Oddity|1|1|1")},
        {{scales, oddity}, QStringLiteral("Test Counter Oddity|1|1|1")},
        {{scales, oddity, humility}, QStringLiteral("2|1|1|1")}, // the creature has lost its line
    };
    for (const auto &[board, expected] : boards) {
        EXPECT_EQ(run(true, board), expected) << board.join(QLatin1Char(',')).toStdString();
        EXPECT_EQ(run(false, board), expected) << board.join(QLatin1Char(',')).toStdString();
    }
}

// Combat statics granted by a Continuous `AddStaticAbility$` and by an Animate's `staticAbilities$` are read the
// same with the evaluation cache on and off.
TEST_F(RulesRecomputePerfTest, GrantedCombatStaticsParity)
{
    const auto run = [&](bool cacheEnabled, bool animated) {
        struct ResetGuard
        {
            ~ResetGuard()
            {
                serverrules::setEvalCacheEnabledForTest(true);
            }
        } guard;
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);
        TearDown();
        SetUp();
        Server_Card *home = makeCard(players[0], QStringLiteral("Test Bear"));
        Server_Card *other = makeCard(players[0], QStringLiteral("Test Bear"));
        EXPECT_NE(home, nullptr);
        home->setSummoningSick(false);
        other->setSummoningSick(false);
        if (animated) {
            Server_Card *spell = putQuiet(players[0], QStringLiteral("Test Ag2 Compel"), ZoneNames::STACK);
            EXPECT_NE(spell, nullptr);
            Command_CreateArrow arrow;
            arrow.set_start_player_id(0);
            arrow.set_start_zone(ZoneNames::STACK);
            arrow.set_start_card_id(spell->getId());
            arrow.set_target_player_id(0);
            arrow.set_target_zone(ZoneNames::TABLE);
            arrow.set_target_card_id(home->getId());
            GameCommand arrowCmd;
            *arrowCmd.MutableExtension(Command_CreateArrow::ext) = arrow;
            EXPECT_EQ(send(players[0], arrowCmd), Response::RespOk);
            GameCommand cmd;
            cmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
            EXPECT_EQ(send(players[0], cmd), Response::RespOk);
        } else {
            EXPECT_NE(putQuiet(players[0], QStringLiteral("Test Ag2 Marshal")), nullptr);
        }
        CombatAttack attack;
        attack.attackerPlayerId = 0;
        attack.attackerCardId = other->getId();
        attack.defenderPlayerId = 1;
        serverrules::BoardEvalScope scope(game, server.library);
        QStringList result;
        for (const CombatIssue &issue : combatRestrictionIssues(game, server.library, {attack}, false)) {
            result.append(QStringLiteral("%1:%2").arg(issue.cardId).arg(issue.reason));
        }
        return result;
    };
    for (const bool animated : {false, true}) {
        const QStringList cached = run(true, animated);
        const QStringList uncached = run(false, animated);
        EXPECT_EQ(cached, uncached) << "animated=" << animated;
        EXPECT_EQ(cached.size(), 1) << "the compelled creature that stayed home";
    }
}

// A replacement permanent entering and leaving inside one scope reads the same cached or not (the real enter and
// leave paths must drop the cache themselves; the test never invalidates by hand).
TEST_F(RulesRecomputePerfTest, ReplacementIndexParityAcrossEnterAndLeave)
{
    const auto run = [&](bool cacheEnabled) {
        struct ResetGuard
        {
            ~ResetGuard()
            {
                serverrules::setEvalCacheEnabledForTest(true);
            }
        } guard;
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);
        TearDown();
        SetUp();
        QStringList seen;
        serverrules::BoardEvalScope scope(game, server.library);
        const auto read = [&]() {
            const effectsupport::DrawReplacementPlan plan = effectsupport::planDrawReplacement(
                game, server.library, players[0], 1, effectsupport::DrawCheckContext{});
            seen.append(plan.refusedBy ? plan.refusedBy->getName() : QStringLiteral("-"));
        };
        read();
        // The real enter path: resolve the enchantment spell from the stack. No manual invalidation.
        Server_Card *stopper = putQuiet(players[0], QStringLiteral("Test Draw Stopper"), ZoneNames::STACK);
        EXPECT_NE(stopper, nullptr);
        GameCommand resolve;
        resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(stopper->getId());
        EXPECT_EQ(send(players[0], resolve), Response::RespOk);
        read();
        Server_CardZone *table = zone(players[0], ZoneNames::TABLE);
        Server_CardZone *grave = zone(players[0], ZoneNames::GRAVE);
        CardToMove move;
        move.set_card_id(stopper->getId());
        GameEventStorage ges;
        EXPECT_EQ(players[0]->moveCard(ges, table, {&move}, grave, 0, 0), Response::RespOk);
        read();
        return seen;
    };
    const QStringList cached = run(true);
    const QStringList uncached = run(false);
    EXPECT_EQ(cached, uncached);
    EXPECT_EQ(cached, (QStringList{QStringLiteral("-"), QStringLiteral("Test Draw Stopper"), QStringLiteral("-")}));
}

namespace
{
double readerLatencyMs(Server_Game *game, const rules::CardScriptLibrary &library, Server_Player *drawer, int reps)
{
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < reps; ++i) {
        replacementReaders(game, library, drawer);
    }
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
}
} // namespace

// On a large four-player board with no draw replacement the readers' scans are skipped; with a single
// replacement they still find it.
TEST_F(RulesRecomputePerfTest, ReplacementIndexLatency)
{
    QList<Server_Card *> lands;
    QList<Server_Card *> flyers;
    Server_Card *bolt = nullptr;
    populateLargeBoard(lands, flyers, bolt);
    for (int p = 0; p < 4; ++p) {
        for (int i = 0; i < 6; ++i) {
            ASSERT_NE(putQuiet(players[p], QStringLiteral("Test Keyword Lord")), nullptr);
        }
    }

    const double noneMs = readerLatencyMs(game, server.library, players[0], 20);
    EXPECT_EQ(replacementReaders(game, server.library, players[0]).value(1), QLatin1String("-"));
    ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Draw Stopper")), nullptr);
    const double oneMs = readerLatencyMs(game, server.library, players[0], 20);
    EXPECT_EQ(replacementReaders(game, server.library, players[0]).value(1), QLatin1String("Test Draw Stopper"));
    std::cerr << "[PERF] ReplacementIndexLatency (20 reads, ~150 perms): none " << noneMs << " ms, one " << oneMs
              << " ms\n";
    EXPECT_LT(noneMs, 500.0);
    EXPECT_LT(oneMs, 1000.0);
}

TEST_F(RulesRecomputePerfTest, BulkTokenRemovalAndUndoLatency)
{
    QList<Server_Card *> lands;
    QList<Server_Card *> flyers;
    Server_Card *bolt = nullptr;
    populateLargeBoard(lands, flyers, bolt);

    ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Token Doubler")), nullptr);
    ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Dies Watcher")), nullptr);
    ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Keyword Lord")), nullptr);

    Server_Card *crescendo = putQuiet(players[0], QStringLiteral("Test Crescendo"), ZoneNames::STACK);
    ASSERT_NE(crescendo, nullptr);
    crescendo->setXPaid(50);
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(crescendo->getId());
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }

    // Cast #2 from graveyard -> stack with X=50 -> 200 Citizen/Soldier tokens on a ~285-permanent board.
    {
        GameCommand cmd;
        auto *mv = cmd.MutableExtension(Command_MoveCard::ext);
        mv->set_start_player_id(players[0]->getPlayerId());
        mv->set_start_zone(ZoneNames::GRAVE);
        mv->mutable_cards_to_move()->add_card()->set_card_id(crescendo->getId());
        mv->set_target_player_id(players[0]->getPlayerId());
        mv->set_target_zone(ZoneNames::STACK);
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    Server_Card *crescendo2 = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->getName() == QLatin1String("Test Crescendo")) {
            crescendo2 = c;
            break;
        }
    }
    ASSERT_NE(crescendo2, nullptr);
    crescendo2->setXPaid(50);
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(crescendo2->getId());
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }

    // 1. UndoResolve removes 100 tokens in a single batched move (previously ~5.7s O(M*N^2)).
    const auto u0 = std::chrono::steady_clock::now();
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_UndoResolve::ext);
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    const double undoMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - u0).count();

    // Re-resolve Cast #2 back to 200 tokens.
    crescendo2 = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->getName() == QLatin1String("Test Crescendo")) {
            crescendo2 = c;
            break;
        }
    }
    ASSERT_NE(crescendo2, nullptr);
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(crescendo2->getId());
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }

    // Clear existing ETB trigger offers on P0's stack so the 50-offer cap does not block Dies triggers below.
    {
        Server_CardZone *stack = zone(players[0], ZoneNames::STACK);
        QList<Server_Card *> offers;
        for (Server_Card *c : stack->getCards()) {
            if (c->isOfferedTrigger()) {
                offers.append(c);
            }
        }
        if (!offers.isEmpty()) {
            GameEventStorage ges;
            QList<CardToMove> moves;
            QList<const CardToMove *> ptrs;
            moves.reserve(offers.size());
            for (Server_Card *o : offers) {
                CardToMove ctm;
                ctm.set_card_id(o->getId());
                moves.append(ctm);
            }
            for (const CardToMove &m : moves) {
                ptrs.append(&m);
            }
            players[0]->moveCard(ges, stack, ptrs, zone(players[0], ZoneNames::GRAVE), 0, 0, false);
        }
    }

    // 2. Bulk move 200 tokens TABLE -> GRAVE (previously ~11.7s+ O(M*N^2)) and verify Dies triggers still fire.
    int stackBefore = int(zone(players[0], ZoneNames::STACK)->getCards().size());
    const auto m0 = std::chrono::steady_clock::now();
    {
        GameCommand cmd;
        auto *mv = cmd.MutableExtension(Command_MoveCard::ext);
        mv->set_start_player_id(players[0]->getPlayerId());
        mv->set_start_zone(ZoneNames::TABLE);
        int added = 0;
        for (Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
            if (c->getDestroyOnZoneChange() && added < 200) {
                mv->mutable_cards_to_move()->add_card()->set_card_id(c->getId());
                ++added;
            }
        }
        ASSERT_EQ(added, 200);
        mv->set_target_player_id(players[0]->getPlayerId());
        mv->set_target_zone(ZoneNames::GRAVE);
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    const double wipeMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m0).count();
    std::cerr << "[PERF] BulkTokenRemovalAndUndoLatency (200 tokens on ~285 perms): undo100=" << undoMs
              << " ms, wipe200=" << wipeMs << " ms\n";

    // Dies watcher still triggered from pre-move LKI facts.
    EXPECT_GT(int(zone(players[0], ZoneNames::STACK)->getCards().size()), stackBefore);
    if (kTimeAndSizeHold) {
        EXPECT_LT(undoMs, 1000.0);
        EXPECT_LT(wipeMs, 1000.0);
    }
}

TEST_F(RulesRecomputePerfTest, CrescendoPumpAllRecastAndCapMessages)
{
    auto setWhiteMana = [&](int amount) {
        for (auto it = players[0]->getCounters().constBegin(); it != players[0]->getCounters().constEnd(); ++it) {
            if (players[0]->manaTypeForCounter(it.key()) == 0) {
                (void)it.value()->setCount(amount);
                return;
            }
        }
        FAIL() << "White mana counter not found";
    };

    // 1. Cast #1 with X=3 on an empty creature board: PumpAll must buff the 3 newly created tokens too.
    Server_Card *spell = putQuiet(players[0], QStringLiteral("Test Crescendo"), ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    setWhiteMana(5);
    {
        GameCommand cmd;
        auto *pc = cmd.MutableExtension(Command_PayCost::ext);
        pc->set_card_id(spell->getId());
        pc->set_x(3);
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
        const auto *re = dynamic_cast<const Response_PayCost *>(rc.getResponseExtension());
        ASSERT_NE(re, nullptr);
        EXPECT_TRUE(re->paid());
        EXPECT_EQ(re->issues_size(), 0);
    }
    // Paying a second time on the SAME stack instance must still warn "this spell was already paid for".
    setWhiteMana(5);
    {
        GameCommand cmd;
        auto *pc = cmd.MutableExtension(Command_PayCost::ext);
        pc->set_card_id(spell->getId());
        pc->set_preview(true);
        pc->set_x(3);
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
        const auto *re = dynamic_cast<const Response_PayCost *>(rc.getResponseExtension());
        ASSERT_NE(re, nullptr);
        bool sawAlreadyPaid = false;
        for (const std::string &iss : re->issues()) {
            if (iss.find("already paid for") != std::string::npos) {
                sawAlreadyPaid = true;
            }
        }
        EXPECT_TRUE(sawAlreadyPaid);
    }
    {
        GameCommand cmd;
        cmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(spell->getId());
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    int tokenCount = 0;
    for (const Server_Card *c : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (c->getTokenScript() == QLatin1String("w_1_1_test")) {
            ++tokenCount;
            EXPECT_TRUE(combatKeywordsOf(server.library, c).contains(QStringLiteral("Indestructible")));
        }
    }
    EXPECT_EQ(tokenCount, 3);
    EXPECT_EQ(game->buffs().getEotBuffs().size(), 3);

    // 2. Return from graveyard -> hand -> stack and PayCost again: must NOT warn "already paid for".
    {
        GameCommand cmd;
        auto *mv = cmd.MutableExtension(Command_MoveCard::ext);
        mv->set_start_player_id(players[0]->getPlayerId());
        mv->set_start_zone(ZoneNames::GRAVE);
        mv->mutable_cards_to_move()->add_card()->set_card_id(spell->getId());
        mv->set_target_player_id(players[0]->getPlayerId());
        mv->set_target_zone(ZoneNames::HAND);
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    Server_Card *inHand = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::HAND)->getCards()) {
        if (c->getName() == QLatin1String("Test Crescendo")) {
            inHand = c;
            break;
        }
    }
    ASSERT_NE(inHand, nullptr);
    {
        GameCommand cmd;
        auto *mv = cmd.MutableExtension(Command_MoveCard::ext);
        mv->set_start_player_id(players[0]->getPlayerId());
        mv->set_start_zone(ZoneNames::HAND);
        mv->mutable_cards_to_move()->add_card()->set_card_id(inHand->getId());
        mv->set_target_player_id(players[0]->getPlayerId());
        mv->set_target_zone(ZoneNames::STACK);
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    Server_Card *recast = nullptr;
    for (Server_Card *c : zone(players[0], ZoneNames::STACK)->getCards()) {
        if (c->getName() == QLatin1String("Test Crescendo")) {
            recast = c;
            break;
        }
    }
    ASSERT_NE(recast, nullptr);

    // 3. Resolving without PayCost (xPaid == -1) gives a clear Pay Cost refusal.
    {
        GameEventStorage ges;
        ResponseContainer localRc(0);
        GameCommand cmd;
        cmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(recast->getId());
        EXPECT_EQ(players[0]->processGameCommand(cmd, localRc, ges), Response::RespContextError);
        bool sawMissingX = false;
        for (const GameEventStorageItem *item : ges.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
                const auto &n = item->getGameEvent().GetExtension(Event_GameLogNotice::ext);
                if (n.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED &&
                    n.reason().find("Pay Cost") != std::string::npos) {
                    sawMissingX = true;
                }
            }
        }
        EXPECT_TRUE(sawMissingX);
    }

    // 4. PayCost on the recast spell (X=51 with doubler -> 102 > 100 cap): no "already paid for", clear cap refusal.
    ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Token Doubler")), nullptr);
    setWhiteMana(53);
    {
        GameCommand cmd;
        auto *pc = cmd.MutableExtension(Command_PayCost::ext);
        pc->set_card_id(recast->getId());
        pc->set_x(51);
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
        const auto *re = dynamic_cast<const Response_PayCost *>(rc.getResponseExtension());
        ASSERT_NE(re, nullptr);
        EXPECT_TRUE(re->paid());
        for (const std::string &iss : re->issues()) {
            EXPECT_EQ(iss.find("already paid for"), std::string::npos);
        }
    }
    {
        GameEventStorage ges;
        ResponseContainer localRc(0);
        GameCommand cmd;
        cmd.MutableExtension(Command_ResolveCard::ext)->set_card_id(recast->getId());
        EXPECT_EQ(players[0]->processGameCommand(cmd, localRc, ges), Response::RespContextError);
        bool sawCapWarning = false;
        for (const GameEventStorageItem *item : ges.getGameEventList()) {
            if (item->getGameEvent().HasExtension(Event_GameLogNotice::ext)) {
                const auto &n = item->getGameEvent().GetExtension(Event_GameLogNotice::ext);
                if (n.notice_type() == Event_GameLogNotice::RESOLVE_REFUSED &&
                    n.reason().find("100-token cap") != std::string::npos &&
                    n.reason().find("manually") != std::string::npos) {
                    sawCapWarning = true;
                }
            }
        }
        EXPECT_TRUE(sawCapWarning);
    }
}

// Frostcliff Siege's granted static, alone and beside a real goader and a real keyword remover.
TEST_F(RulesRecomputePerfTest, GrantedStaticBesideGoadAndKeywordRemoval)
{
    Server_Card *flyer = putQuiet(players[0], QStringLiteral("Test Flyer"));
    Server_Card *theirs = putQuiet(players[1], QStringLiteral("Test Flyer"));
    Server_Card *siege = makeCard(players[0], QStringLiteral("Test Siege"));
    ASSERT_TRUE(flyer && theirs && siege);
    const auto expectState = [&](const Server_Card *card, const QStringList &expected) {
        EXPECT_EQ(stateOf(card, true), expected) << stateOf(card, true).join(QLatin1Char('|')).toStdString();
        EXPECT_EQ(stateOf(card, false), expected) << stateOf(card, false).join(QLatin1Char('|')).toStdString();
    };
    // The facts one recompute builds when nothing is kept between reads.
    const auto uncachedFacts = [&] {
        serverrules::setEvalCacheEnabledForTest(false);
        const quint64 built = factsBuiltByRecompute();
        serverrules::setEvalCacheEnabledForTest(true);
        return built;
    };
    expectState(flyer, {"2/1", "Flying", "not goaded"}); // no mode chosen

    siege->setChosenMode(QStringLiteral("Temur"));
    expectState(flyer, {"3/1", "Flying", "Haste", "Trample", "not goaded"});
    expectState(theirs, {"2/1", "Flying", "not goaded"});
    EXPECT_FALSE(serverrules::boardStaticMayCarry(game, server.library, QStringLiteral("Goad")));
    EXPECT_FALSE(serverrules::boardStaticMayCarry(game, server.library, QStringLiteral("RemoveKeyword")));

    const quint64 siegeOnly = uncachedFacts();
    ASSERT_NE(makeCard(players[1], QStringLiteral("Test Goader")), nullptr);
    expectState(flyer, {"3/1", "Flying", "Haste", "Trample", "goaded"});
    expectState(theirs, {"2/1", "Flying", "not goaded"});

    const quint64 withGoader = uncachedFacts();
    ASSERT_NE(putQuiet(players[2], QStringLiteral("Test Remove Flying")), nullptr);
    expectState(flyer, {"3/1", "Haste", "Trample", "goaded"});
    expectState(theirs, {"2/1", "not goaded"});
    const quint64 withAll = uncachedFacts();
    // Measured: 94, 608 and 1350. Without a cache each further kind of read still costs a multiple; when the goad,
    // keyword and removal reads each worked out the Siege's grant this took over a minute.
    EXPECT_LT(withAll, 50000U);
    std::cerr << "[PERF] GrantedStaticBesideGoadAndKeywordRemoval: facts built without a cache: siege=" << siegeOnly
              << ", and goader=" << withGoader << ", and remover=" << withAll << "\n";
}

// A static that may grant a goad, or whose granted line can't be read, keeps the full read.
TEST_F(RulesRecomputePerfTest, GrantedGoadKeepsTheFullRead)
{
    const auto may = [&](const char *key) {
        const bool plain = serverrules::boardStaticMayCarry(game, server.library, QString::fromLatin1(key));
        const serverrules::BoardEvalScope scope(game, server.library);
        const bool scoped = serverrules::boardStaticMayCarry(game, server.library, QString::fromLatin1(key));
        EXPECT_EQ(plain, scoped) << key;
        return scoped;
    };
    EXPECT_FALSE(may("Goad"));
    ASSERT_NE(makeCard(players[1], QStringLiteral("Test Goad Lender")), nullptr);
    EXPECT_TRUE(may("Goad"));
    EXPECT_FALSE(may("RemoveKeyword"));
    ASSERT_NE(makeCard(players[1], QStringLiteral("Test Lost Lender")), nullptr);
    EXPECT_TRUE(may("RemoveKeyword"));

    Server_Card *flyer = putQuiet(players[0], QStringLiteral("Test Flyer"));
    ASSERT_NE(flyer, nullptr);
    EXPECT_EQ(stateOf(flyer, true), stateOf(flyer, false));
}

// The live server hung on a board like this one. The limits count facts worked out from scratch, not time: the
// unfixed walk needed about 2 * 50^3 = 250000 for one recompute.
TEST_F(RulesRecomputePerfTest, GrantedStaticStaysCheapOnABigBoard)
{
    constexpr quint64 kRecomputeLimit = 5000;
    constexpr quint64 kCommandLimit = 20000;
    Server_Card *attacker = nullptr;
    populateSiegeBoard(attacker);
    ASSERT_NE(attacker, nullptr);
    const quint64 recompute = factsBuiltByRecompute();
    EXPECT_GT(recompute, 0U);
    EXPECT_LT(recompute, kRecomputeLimit);
    EXPECT_EQ(attacker->getPT(), QStringLiteral("3/2"));

    ASSERT_NO_FATAL_FAILURE(beginDeclareAttackers());
    const quint64 before = serverrules::factsBuiltCount();
    ASSERT_EQ(declareAttack(attacker), Response::RespOk);
    const quint64 declared = serverrules::factsBuiltCount() - before;
    EXPECT_TRUE(attacker->getAttacking());
    EXPECT_LT(declared, kCommandLimit);

    // With a real goader and a real keyword remover the full reads run, but not once per card and receiver.
    ASSERT_NE(makeCard(players[1], QStringLiteral("Test Goader")), nullptr);
    ASSERT_NE(putQuiet(players[2], QStringLiteral("Test Remove Flying")), nullptr);
    const quint64 full = factsBuiltByRecompute();
    EXPECT_LT(full, kCommandLimit);
    std::cerr << "[PERF] GrantedStaticStaysCheapOnABigBoard: facts built: recompute=" << recompute
              << ", declare attacker=" << declared << ", recompute with goad and removal=" << full << "\n";
}

// Confirming the attack judges every attacker in one scope, so ten of them don't each read the board again.
TEST_F(RulesRecomputePerfTest, ConfirmingTenAttackersStaysCheapOnABigBoard)
{
    constexpr quint64 kCommandLimit = 20000;
    Server_Card *last = nullptr;
    populateSiegeBoard(last);
    ASSERT_NE(last, nullptr);
    for (int i = 0; i < 4; ++i) {
        ASSERT_NE(makeCard(players[0], QStringLiteral("Test Bear")), nullptr);
    }
    QList<Server_Card *> attackers;
    for (Server_Card *card : zone(players[0], ZoneNames::TABLE)->getCards()) {
        if (card->getName() == QLatin1String("Test Bear")) {
            attackers.append(card);
        }
    }
    ASSERT_EQ(attackers.size(), 10);
    factsBuiltByRecompute(); // the Siege's haste and trample reach the new ones
    ASSERT_NO_FATAL_FAILURE(beginDeclareAttackers());
    for (const Server_Card *attacker : std::as_const(attackers)) {
        ASSERT_EQ(declareAttack(attacker), Response::RespOk);
    }
    const quint64 before = serverrules::factsBuiltCount();
    ASSERT_EQ(confirmAttackers(), Response::RespOk);
    const quint64 confirmed = serverrules::factsBuiltCount() - before;
    for (const Server_Card *attacker : std::as_const(attackers)) {
        EXPECT_TRUE(attacker->getTapped());
    }
    EXPECT_LT(confirmed, kCommandLimit);
    std::cerr << "[PERF] ConfirmingTenAttackersStaysCheapOnABigBoard: facts built: confirm=" << confirmed << "\n";
}

// CR 508.1f: attackers tap together, so one that taps first doesn't switch off its static for the others.
TEST_F(RulesRecomputePerfTest, AttackersAreJudgedBeforeAnyOfThemTaps)
{
    Server_Card *captain = makeCard(players[0], QStringLiteral("Test Captain"));
    ASSERT_NE(makeCard(players[0], QStringLiteral("Test Haste Banner")), nullptr);
    Server_Card *bear = makeCard(players[0], QStringLiteral("Test Bear"));
    ASSERT_TRUE(captain && bear);
    factsBuiltByRecompute();
    ASSERT_NO_FATAL_FAILURE(beginDeclareAttackers());
    ASSERT_EQ(declareAttack(captain), Response::RespOk);
    ASSERT_EQ(declareAttack(bear), Response::RespOk);
    ASSERT_EQ(confirmAttackers(), Response::RespOk);
    EXPECT_TRUE(captain->getTapped());
    EXPECT_FALSE(bear->getTapped()) << "the Captain was untapped when both were declared";
}

// A Siege whose mode is not chosen gives nothing to anyone, so the combat damage step works out no more facts
// than with an enchantment that has no abilities in its place.
TEST_F(RulesRecomputePerfTest, SelfOnlyGrantorWithoutItsModeCostsNoFactsInCombatDamage)
{
    const auto damageFacts = [&](const char *enchantment) -> quint64 {
        Server_Card *attacker = putQuiet(players[0], QStringLiteral("Test Bear"));
        for (int p = 0; p < 4; ++p) {
            for (int i = 0; i < 8; ++i) {
                makeCard(players[p], QStringLiteral("Test Bear"));
            }
        }
        makeCard(players[0], QString::fromLatin1(enchantment));
        if (!attacker) {
            return 0;
        }
        beginDeclareAttackers();
        EXPECT_EQ(declareAttack(attacker), Response::RespOk);
        EXPECT_EQ(confirmAttackers(), Response::RespOk);
        game->turn().setActivePhase(combat::DECLARE_BLOCKERS_PHASE);
        GameCommand blocks;
        blocks.MutableExtension(Command_ConfirmCombat::ext)->set_step(Command_ConfirmCombat::BLOCKERS);
        EXPECT_EQ(send(players[1], blocks), Response::RespOk);
        GameCommand damage;
        damage.MutableExtension(Command_DealCombatDamage::ext)->set_preview(false);
        const int life = players[1]->getLifeTotal();
        const quint64 before = serverrules::factsBuiltCount();
        EXPECT_EQ(send(players[0], damage), Response::RespOk);
        const quint64 built = serverrules::factsBuiltCount() - before;
        EXPECT_EQ(players[1]->getLifeTotal(), life - 2);
        return built;
    };
    const quint64 plain = damageFacts("Test Relic");
    delete game;
    game = nullptr;
    ASSERT_NO_FATAL_FAILURE(startGame());
    const quint64 withSiege = damageFacts("Test Siege");
    std::cerr << "[PERF] SelfOnlyGrantorWithoutItsModeCostsNoFactsInCombatDamage: facts built: plain=" << plain
              << ", with the Siege=" << withSiege << "\n";
    EXPECT_GT(plain, 0U);
    EXPECT_LE(withSiege, plain);
}

// Which cards a grantor's selector is judged for, for both kinds of grant. Only the grantor itself can match a
// Self-only selector; every other selector is still judged for every receiver.
TEST_F(RulesRecomputePerfTest, OnlyASelectorThatNamesOtherCardsIsJudgedForEveryReceiver)
{
    for (int p = 0; p < 4; ++p) {
        ASSERT_NE(makeCard(players[p], QStringLiteral("Test Bear")), nullptr);
        ASSERT_NE(makeCard(players[p], QStringLiteral("Test Bear")), nullptr);
    }
    struct Read
    {
        QStringList receivers; ///< the names of the cards that got a line, `?` behind an uncertain one
        quint64 bearFacts = 0; ///< facts built while asking for the bears
        bool empty = false;
    };
    const auto readGrants = [&](bool replacements, bool cached) {
        serverrules::setEvalCacheEnabledForTest(cached);
        Read read;
        {
            const serverrules::BoardEvalScope scope(game, server.library);
            const StaticGrants grants(game, server.library, false, false, false, false, replacements);
            read.empty = grants.empty();
            for (Server_Player *player : players) {
                for (const Server_Card *receiver : zone(player, ZoneNames::TABLE)->getCards()) {
                    const quint64 before = serverrules::factsBuiltCount();
                    for (const GrantedStatic &line : grants.of(receiver)) {
                        read.receivers.append(receiver->getName() + (line.uncertain ? QStringLiteral("?") : QString()));
                    }
                    if (receiver->getName() == QLatin1String("Test Bear")) {
                        read.bearFacts += serverrules::factsBuiltCount() - before;
                    }
                }
            }
        }
        serverrules::setEvalCacheEnabledForTest(true);
        read.receivers.sort();
        return read;
    };
    const auto check = [&](bool replacements, const QStringList &receivers) {
        for (const bool cached : {true, false}) {
            const Read read = readGrants(replacements, cached);
            EXPECT_EQ(read.receivers, receivers) << read.receivers.join(QLatin1Char('|')).toStdString() << cached;
            EXPECT_EQ(read.bearFacts, 0U) << cached;
            EXPECT_EQ(read.empty, receivers.isEmpty()) << cached;
        }
    };
    Server_Card *siege = makeCard(players[0], QStringLiteral("Test Siege"));
    Server_Card *ward = makeCard(players[0], QStringLiteral("Test Ward Siege"));
    ASSERT_TRUE(siege && ward);
    for (const char *mode : {"", "Jeskai", "Temur", "Jeskai", ""}) {
        SCOPED_TRACE(mode);
        siege->setChosenMode(QString::fromLatin1(mode));
        ward->setChosenMode(QString::fromLatin1(mode));
        const bool temur = siege->getChosenMode() == QLatin1String("Temur");
        check(false, temur ? QStringList{"Test Siege"} : QStringList{});
        check(true, temur ? QStringList{"Test Ward Siege"} : QStringList{});
    }

    // A test the server can't answer stays a maybe.
    ASSERT_NE(makeCard(players[1], QStringLiteral("Test Unsure Siege")), nullptr);
    check(false, {"Test Unsure Siege?"});

    ASSERT_NE(makeCard(players[0], QStringLiteral("Test Teacher")), nullptr);
    for (const bool cached : {true, false}) {
        const Read read = readGrants(false, cached);
        EXPECT_EQ(read.receivers, (QStringList{"Test Bear", "Test Bear", "Test Unsure Siege?"})) << cached;
        EXPECT_GE(read.bearFacts, 8U) << cached;
    }
}

// The mode as the game sets it: open, chosen, taken back by undo, chosen again and changed.
TEST_F(RulesRecomputePerfTest, SelfOnlyGrantorFollowsItsModeCachedAndUncached)
{
    Server_Card *flyer = putQuiet(players[0], QStringLiteral("Test Flyer"));
    Server_Card *theirs = putQuiet(players[1], QStringLiteral("Test Flyer"));
    Server_Card *siege = makeCard(players[0], QStringLiteral("Test Mode Siege"), ZoneNames::STACK);
    ASSERT_TRUE(flyer && theirs && siege);
    const QStringList plain{"2/1", "Flying", "not goaded"};
    const QStringList temur{"3/1", "Flying", "Haste", "Trample", "not goaded"};
    const QStringList jeskai{"2/1", "Flying", "Vigilance", "not goaded"};
    const auto expectState = [&](const QStringList &expected) {
        for (const bool cached : {true, false}) {
            const QStringList state = stateOf(flyer, cached);
            EXPECT_EQ(state, expected) << state.join(QLatin1Char('|')).toStdString() << cached;
            EXPECT_EQ(stateOf(theirs, cached), plain) << cached;
        }
    };
    const auto choose = [&](const QString &mode) {
        GameCommand resolve;
        resolve.MutableExtension(Command_ResolveCard::ext)->set_card_id(siege->getId());
        ASSERT_EQ(send(players[0], resolve), Response::RespOk);
        const PendingResolve *pending = game->getPendingResolve();
        ASSERT_NE(pending, nullptr);
        GameCommand command;
        auto *answer = command.MutableExtension(Command_PromptResponse::ext);
        answer->set_prompt_id(pending->promptId);
        for (int i = 0; i < pending->spec.options.size(); ++i) {
            if (pending->spec.options[i].label == mode) {
                answer->add_option(i);
            }
        }
        ASSERT_EQ(answer->option_size(), 1);
        ASSERT_EQ(send(players[0], command), Response::RespOk);
        ASSERT_EQ(siege->getChosenMode(), mode);
    };
    expectState(plain);
    ASSERT_NO_FATAL_FAILURE(choose(QStringLiteral("Temur")));
    expectState(temur);
    GameCommand undo;
    undo.MutableExtension(Command_UndoResolve::ext);
    ASSERT_EQ(send(players[0], undo), Response::RespOk);
    ASSERT_TRUE(siege->getChosenMode().isEmpty());
    expectState(plain);
    ASSERT_NO_FATAL_FAILURE(choose(QStringLiteral("Jeskai")));
    expectState(jeskai);
    siege->setChosenMode(QStringLiteral("Temur"));
    expectState(temur);
    siege->setChosenMode(QString());
    expectState(plain);
}

// A live combat with 9 blocked attackers and 66 permanents took 12 s to preview and 25 s to deal, because each
// source, target and pair read the board again. The facts built for the damage don't grow with the pairs.
TEST_F(RulesRecomputePerfTest, CombatDamageReadsTheBoardOnceWhateverThePairs)
{
    struct Work
    {
        quint64 preview = 0;
        quint64 deal = 0;
    };
    const auto fight = [&](int pairs, bool statics) {
        TearDown();
        SetUp();
        for (int i = 0; i < 24; ++i) {
            makeCard(players[i % 2], QStringLiteral("Test Forest"));
            makeCard(players[2 + i % 2], QStringLiteral("Test Forest"));
        }
        if (statics) {
            makeCard(players[2], QStringLiteral("Test Lore Keeper"));
            makeCard(players[2], QStringLiteral("Test Devotion God"));
            makeCard(players[2], QStringLiteral("Test Swamp Maker"));
        }
        QList<Server_Card *> attackers;
        QList<Server_Card *> blockers;
        for (int i = 0; i < 10; ++i) {
            attackers.append(makeCard(players[0], QStringLiteral("Test Bear")));
            blockers.append(makeCard(players[1], QStringLiteral("Test Bear")));
        }
        fightPairs(attackers.first(pairs), blockers.first(pairs));
        Work work;
        quint64 before = serverrules::factsBuiltCount();
        EXPECT_EQ(dealCombatDamage(true), Response::RespOk);
        work.preview = serverrules::factsBuiltCount() - before;
        before = serverrules::factsBuiltCount();
        EXPECT_EQ(dealCombatDamage(false), Response::RespOk);
        work.deal = serverrules::factsBuiltCount() - before;
        EXPECT_EQ(zone(players[0], ZoneNames::GRAVE)->getCards().size(), pairs);
        EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), pairs);
        std::cerr << "[PERF] CombatDamageReadsTheBoardOnceWhateverThePairs: pairs=" << pairs
                  << (statics ? " with" : " without") << " board statics: facts built: preview=" << work.preview
                  << ", deal=" << work.deal << "\n";
        return work;
    };
    for (const bool statics : {false, true}) {
        const Work one = fight(1, statics);
        const Work five = fight(5, statics);
        const Work ten = fight(10, statics);
        EXPECT_GT(one.preview, 0U);
        EXPECT_LT(five.preview, one.preview + 50);
        EXPECT_LT(ten.preview, one.preview + 50);
        EXPECT_LT(five.deal, one.deal + 200);
        EXPECT_LT(ten.deal, one.deal + 200);
    }
}

// The same combat gives the same preview, damage, deaths and life with the board cache on and off, and dealing
// after a preview is the same as dealing at once.
TEST_F(RulesRecomputePerfTest, CombatDamageCacheParity)
{
    const auto fight = [&](bool cacheEnabled, bool previewFirst) {
        struct ResetGuard
        {
            ~ResetGuard()
            {
                serverrules::setEvalCacheEnabledForTest(true);
            }
        } guard;
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);
        TearDown();
        SetUp();
        makeCard(players[2], QStringLiteral("Test Devotion God"));
        makeCard(players[1], QStringLiteral("Test Swamp Maker"));
        QList<Server_Card *> attackers;
        QList<Server_Card *> blockers;
        // Player A has four creatures, so its Keeper is indestructible; player B has three, so its Keeper is not.
        for (const char *name : {"Test Lore Keeper", "Test Bear", "Test Flyer", "Test Keyword Lord"}) {
            attackers.append(makeCard(players[0], QString::fromLatin1(name)));
        }
        for (const char *name : {"Test Bear", "Test Lore Keeper", "Test Keyword Lord"}) {
            blockers.append(makeCard(players[1], QString::fromLatin1(name)));
        }
        fightPairs(attackers, blockers); // the last attacker is not blocked
        QStringList seen;
        if (previewFirst) {
            EXPECT_EQ(dealCombatDamage(true), Response::RespOk);
            const auto *plan = dynamic_cast<const Response_CombatDamagePlan *>(rc.getResponseExtension());
            EXPECT_NE(plan, nullptr);
            seen.append(plan ? QString::fromStdString(plan->ShortDebugString()) : QString());
        }
        EXPECT_EQ(dealCombatDamage(false), Response::RespOk);
        QStringList after;
        for (Server_Player *player : players) {
            for (const char *name : {ZoneNames::TABLE, ZoneNames::GRAVE}) {
                for (const Server_Card *card : zone(player, name)->getCards()) {
                    after.append(QStringLiteral("%1 %2 %3 damage=%4")
                                     .arg(player->getPlayerName(), QString::fromLatin1(name), card->getName())
                                     .arg(card->getDamage()));
                }
            }
            after.append(QStringLiteral("%1 life=%2").arg(player->getPlayerName()).arg(player->getLifeTotal()));
        }
        return std::pair{seen, after};
    };
    const auto cached = fight(true, true);
    const auto uncached = fight(false, true);
    EXPECT_EQ(cached.first, uncached.first);
    EXPECT_EQ(cached.second, uncached.second) << cached.second.join(QLatin1Char('\n')).toStdString() << "\n--\n"
                                              << uncached.second.join(QLatin1Char('\n')).toStdString();
    EXPECT_EQ(cached.second, fight(true, false).second);
    EXPECT_TRUE(cached.second.contains(QStringLiteral("A table Test Lore Keeper damage=2")));
    EXPECT_TRUE(cached.second.contains(QStringLiteral("B grave Test Lore Keeper damage=0")));
    EXPECT_TRUE(cached.second.contains(QStringLiteral("B life=37")));
}

// Shields, a shield counter, wither, lifelink, both damage steps and damage triggers in one combat. The hits
// after a used-up shield are judged again, and the trigger events are made after the last hit.
TEST_F(RulesRecomputePerfTest, CombatDamageShieldsKeywordsAndTriggersCacheParity)
{
    const auto tableState = [&] {
        QStringList state;
        for (Server_Player *player : players) {
            for (const char *name : {ZoneNames::TABLE, ZoneNames::GRAVE, ZoneNames::STACK}) {
                for (const Server_Card *card : zone(player, name)->getCards()) {
                    state.append(QStringLiteral("%1 %2 %3 %4 damage=%5 -1/-1=%6 shield=%7 %8")
                                     .arg(player->getPlayerName(), QString::fromLatin1(name), card->getName())
                                     .arg(card->getPT())
                                     .arg(card->getDamage())
                                     .arg(card->getCounter(card->counterIdForType(QStringLiteral("M1M1"))))
                                     .arg(card->getCounter(card->counterIdForType(QStringLiteral("shield"))))
                                     .arg(card->getAnnotation()));
                }
            }
            state.append(QStringLiteral("%1 life=%2").arg(player->getPlayerName()).arg(player->getLifeTotal()));
        }
        for (const EndOfTurnBuff &buff : game->buffs().getEotBuffs()) {
            state.append(QStringLiteral("%1 prevents %2").arg(buff.sourceName).arg(buff.preventAmount));
        }
        return state;
    };
    const auto fight = [&](bool cacheEnabled, bool previewFirst) {
        struct ResetGuard
        {
            ~ResetGuard()
            {
                serverrules::setEvalCacheEnabledForTest(true);
            }
        } guard;
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);
        TearDown();
        SetUp();
        makeCard(players[0], QStringLiteral("Test Damage Watcher"));
        QList<Server_Card *> attackers;
        QList<Server_Card *> blockers;
        for (const char *name : {"Test Bear", "Test Bear", "Test Vampire", "Test Witherer", "Test Striker",
                                 "Test Lore Keeper", "Test Vampire", "Test Bear"}) {
            attackers.append(makeCard(players[0], QString::fromLatin1(name)));
        }
        for (const char *name :
             {"Test Bear", "Test Bear", "Test Bear", "Test Keyword Lord", "Test Bear", "Test Striker"}) {
            blockers.append(makeCard(players[1], QString::fromLatin1(name)));
        }
        // The first blocker has a shield for 1, the second a shield counter, player B a shield for 3.
        blockers[1]->setCounterWithType(blockers[1]->counterIdForType(QStringLiteral("shield")),
                                        QStringLiteral("shield"), 1);
        EndOfTurnBuff onBear;
        onBear.targetPlayerId = players[1]->getPlayerId();
        onBear.targetCardId = blockers[0]->getId();
        onBear.preventAmount = 1;
        onBear.sourceName = QStringLiteral("Bear Ward");
        EndOfTurnBuff onPlayer = onBear;
        onPlayer.targetCardId = -1;
        onPlayer.preventAmount = 3;
        onPlayer.sourceName = QStringLiteral("Player Ward");
        fightPairs(attackers, blockers); // the last two attackers are not blocked
        effecthandlers::addBuffsRecordedByCaller(
            game, {onBear, onPlayer}); // after the turn has begun, which ends such shields
        QList<QStringList> seen;
        for (int step = 0; step < 2; ++step) {
            if (previewFirst) {
                EXPECT_EQ(dealCombatDamage(true), Response::RespOk);
                const auto *plan = dynamic_cast<const Response_CombatDamagePlan *>(rc.getResponseExtension());
                EXPECT_NE(plan, nullptr);
                seen.append({plan ? QString::fromStdString(plan->ShortDebugString()) : QString()});
            }
            EXPECT_EQ(dealCombatDamage(false), Response::RespOk);
            seen.append(tableState());
        }
        return seen;
    };
    const QList<QStringList> cached = fight(true, true);
    ASSERT_EQ(cached.size(), 4);
    const auto dump = [](const QStringList &state) { return state.join(QLatin1Char('\n')).toStdString(); };
    const auto has = [](const QStringList &state, const char *line) {
        return state.contains(QString::fromLatin1(line));
    };
    // First strike: only the Striker's victim is hit, and no shield is used.
    EXPECT_TRUE(has(cached[1], "Bear Ward prevents 1")) << dump(cached[1]);
    EXPECT_TRUE(has(cached[1], "Player Ward prevents 3")) << dump(cached[1]);
    EXPECT_TRUE(has(cached[1], "B table Test Bear 2/2 damage=0 -1/-1=0 shield=1 ")) << dump(cached[1]);
    EXPECT_TRUE(has(cached[1], "B grave Test Bear  damage=0 -1/-1=0 shield=0 ")) << dump(cached[1]);
    // Regular damage: each shield takes its part, wither gives counters, and lifelink counts only what was dealt.
    EXPECT_TRUE(has(cached[3], "B table Test Bear 2/2 damage=1 -1/-1=0 shield=0 ")) << dump(cached[3]);
    EXPECT_TRUE(has(cached[3], "B table Test Bear 2/2 damage=0 -1/-1=0 shield=0 ")) << dump(cached[3]);
    EXPECT_TRUE(has(cached[3], "B table Test Keyword Lord 1/2 damage=0 -1/-1=2 shield=0 ")) << dump(cached[3]);
    EXPECT_TRUE(has(cached[3], "A life=42")) << dump(cached[3]);
    EXPECT_TRUE(has(cached[3], "B life=39")) << dump(cached[3]);
    EXPECT_FALSE(cached[3].filter(QStringLiteral("stack Test Damage Watcher")).isEmpty()) << dump(cached[3]);
    EXPECT_EQ(cached, fight(false, true));
    EXPECT_EQ((QList<QStringList>{cached[1], cached[3]}), fight(true, false));
}

} // namespace

/// What a read inside a BoardEvalScope answers must not depend on whether the scope caches. With the cache off, a scope
/// that kept nothing at all would make greatestPower (which reads the board through the open scope) see no board: the
/// power extremes would stay unknown and Test Mightiest Crown's grant unjudged (CR 613.1d: the grant is a layer 4 type
/// change, judged from the battlefield as it is).
TEST_F(RulesRecomputePerfTest, GreatestPowerReadsTheSameBoardWithTheCacheOff)
{
    struct ResetGuard
    {
        ~ResetGuard()
        {
            serverrules::setEvalCacheEnabledForTest(true);
        }
    } guard;
    Server_Card *bear = makeCard(players[0], QStringLiteral("Test Bear"));            // 2/2: the greatest power
    Server_Card *watcher = makeCard(players[1], QStringLiteral("Test Dies Watcher")); // 1/1
    Server_Card *crown = makeCard(players[0], QStringLiteral("Test Mightiest Crown"));
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(watcher, nullptr);
    ASSERT_NE(crown, nullptr);

    struct Read
    {
        QStringList bearTypes;
        QStringList watcherTypes;
        bool extremesKnown = false;
        int greatest = 0;
        bool summaryKnown = false;
        bool operator==(const Read &) const = default;
    };
    auto read = [&](bool cacheEnabled) {
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);
        const serverrules::BoardEvalScope scope(game, server.library);
        Read out;
        const rules::CardFacts bearFacts = serverrules::factsOf(server.library, bear, true);
        out.bearTypes = bearFacts.types;
        out.bearTypes.sort();
        out.watcherTypes = serverrules::factsOf(server.library, watcher, false).types;
        out.watcherTypes.sort();
        out.extremesKnown = bearFacts.boardData().powerExtremes.allKnown;
        out.greatest = bearFacts.boardData().powerExtremes.allMax;
        out.summaryKnown = bearFacts.boardData().boardSummary.known;
        return out;
    };
    const Read cached = read(true);
    const Read uncached = read(false);
    EXPECT_TRUE(cached.extremesKnown);
    EXPECT_EQ(cached.greatest, 2);
    EXPECT_TRUE(cached.bearTypes.contains(QStringLiteral("Giant"))) << cached.bearTypes.join(' ').toStdString();
    EXPECT_FALSE(cached.watcherTypes.contains(QStringLiteral("Giant")));
    EXPECT_EQ(uncached.extremesKnown, cached.extremesKnown);
    EXPECT_EQ(uncached.greatest, cached.greatest);
    EXPECT_EQ(uncached.summaryKnown, cached.summaryKnown);
    EXPECT_EQ(uncached.bearTypes, cached.bearTypes) << uncached.bearTypes.join(' ').toStdString();
    EXPECT_EQ(uncached.watcherTypes, cached.watcherTypes);
}

/// The board greatestPower reads is built with the power extremes left out of its own cards' facts (so it
/// can't read itself). What was judged there (a type grant whose Affected$ is Creature.greatestPower, which can't be
/// decided without them) used to be kept in the scope's per-card caches and handed to the next plain read, so the
/// greatest creature lost its Giant type for the rest of the scope (CR 613.1d).
TEST_F(RulesRecomputePerfTest, TheGreatestPowerBoardDoesNotLeakIntoLaterReads)
{
    Server_Card *bear = makeCard(players[0], QStringLiteral("Test Bear"));
    Server_Card *watcher = makeCard(players[1], QStringLiteral("Test Dies Watcher"));
    Server_Card *crown = makeCard(players[0], QStringLiteral("Test Mightiest Crown"));
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(watcher, nullptr);
    ASSERT_NE(crown, nullptr);

    QStringList fresh;
    {
        const serverrules::BoardEvalScope scope(game, server.library);
        fresh = serverrules::factsOf(server.library, bear, true).types;
    }
    QStringList afterAnotherRead;
    {
        const serverrules::BoardEvalScope scope(game, server.library);
        // Reading any other card first builds the greatestPower board, which reads the bear with the extremes out.
        (void)serverrules::factsOf(server.library, crown, true);
        afterAnotherRead = serverrules::factsOf(server.library, bear, true).types;
    }
    fresh.sort();
    afterAnotherRead.sort();
    EXPECT_TRUE(fresh.contains(QStringLiteral("Giant"))) << fresh.join(' ').toStdString();
    EXPECT_EQ(afterAnotherRead, fresh) << afterAnotherRead.join(' ').toStdString();
}

/// The board greatestPower reads is built with the board comparisons left out of its cards' facts; a later
/// plain board of the same scope must not be served that one. The bear is still the creature with the greatest power
/// on the board it lists (CR 613.1d: the crown's type grant applies in layer 4).
TEST_F(RulesRecomputePerfTest, TheGreatestPowerBoardIsNotServedAsAPlainBoard)
{
    Server_Card *bear = makeCard(players[0], QStringLiteral("Test Bear"));
    Server_Card *watcher = makeCard(players[1], QStringLiteral("Test Dies Watcher"));
    Server_Card *crown = makeCard(players[0], QStringLiteral("Test Mightiest Crown"));
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(watcher, nullptr);
    ASSERT_NE(crown, nullptr);
    const QList<Server_Player *> live = serverrules::livePlayers(game);
    const bool typesMutable = serverrules::anyTypeChangingStatic(live, server.library);
    auto bearTypesOn = [](const rules::BoardView &board) {
        for (const rules::CardFacts &facts : board.battlefield) {
            if (facts.name == QLatin1String("Test Bear")) {
                QStringList types = facts.types;
                types.sort();
                return types;
            }
        }
        return QStringList{QStringLiteral("<missing>")};
    };

    QStringList fresh;
    {
        const serverrules::BoardEvalScope scope(game, server.library);
        fresh =
            bearTypesOn(*serverrules::buildBoardShared(live, server.library, nullptr, nullptr, typesMutable, false));
    }
    QStringList afterAnotherRead;
    {
        const serverrules::BoardEvalScope scope(game, server.library);
        (void)serverrules::factsOf(server.library, crown, true); // builds the greatestPower board
        afterAnotherRead =
            bearTypesOn(*serverrules::buildBoardShared(live, server.library, nullptr, nullptr, typesMutable, false));
    }
    EXPECT_TRUE(fresh.contains(QStringLiteral("Giant"))) << fresh.join(' ').toStdString();
    EXPECT_EQ(afterAnotherRead, fresh) << afterAnotherRead.join(' ').toStdString();
}

/// Putting a snapshot back (undo) changes the cards under an open BoardEvalScope; the facts the scope kept from
/// before must not be served after it. Here the bear's tapped status (CR 110.5) goes back to untapped.
TEST_F(RulesRecomputePerfTest, RestoringASnapshotDropsTheScopesFacts)
{
    Server_Card *bear = makeCard(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    ASSERT_FALSE(bear->getTapped());
    const gamestate::GameStateSnapshot untapped = gamestate::GameStateSnapshot::capture(game);
    bear->setTapped(true);
    const serverrules::BoardEvalScope scope(game, server.library);
    EXPECT_TRUE(serverrules::factsOf(server.library, bear, true).tapped);
    ASSERT_TRUE(untapped.restore(game));
    ASSERT_FALSE(bear->getTapped());
    EXPECT_FALSE(serverrules::factsOf(server.library, bear, true).tapped);
}

/// A resolve that names Remembered (or Sacrificed, Discarded, Exiled, a trigger's cards) plans under a
/// RefCardsScope, where the BoardView cache keeps no board. Fumigate (`X:Remembered$Amount`) judges every permanent;
/// greatestPower's board must still be read once for the scope, not once per card judged, with the cache on or off.
/// The answers are the ones a plain read gives (CR 613.1d: the crown's grant is judged from the battlefield as it is).
TEST_F(RulesRecomputePerfTest, AResolveNamingRememberedReadsTheGreatestPowerBoardOnce)
{
    struct ResetGuard
    {
        ~ResetGuard()
        {
            serverrules::setEvalCacheEnabledForTest(true);
        }
    } guard;
    Server_Card *bear = makeCard(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(makeCard(players[0], QStringLiteral("Test Mightiest Crown")), nullptr);
    for (int i = 0; i < 30; ++i) {
        ASSERT_NE(makeCard(players[1], QStringLiteral("Test Dies Watcher")), nullptr);
        ASSERT_NE(makeCard(players[i % 2], QStringLiteral("Test Dies Watcher"), ZoneNames::GRAVE), nullptr);
    }
    QList<Server_Card *> judged;
    for (int p = 0; p < 2; ++p) {
        judged.append(zone(players[p], ZoneNames::TABLE)->getCards());
    }
    ASSERT_GE(judged.size(), 32);

    struct Read
    {
        quint64 built = 0;
        QStringList bearTypes;
        bool extremesKnown = false;
        int greatest = 0;
    };
    auto judgeAll = [&](bool underRefs) {
        Read out;
        const serverrules::BoardEvalScope scope(game, server.library);
        const QList<Server_Card *> remembered;
        std::optional<serverrules::RefCardsScope> refs;
        if (underRefs) {
            refs.emplace(nullptr, false, nullptr, false, &remembered);
        }
        const quint64 before = serverrules::factsBuiltCount();
        for (const Server_Card *card : std::as_const(judged)) {
            (void)serverrules::factsOf(server.library, card, false);
        }
        const rules::CardFacts bearFacts = serverrules::factsOf(server.library, bear, true);
        out.built = serverrules::factsBuiltCount() - before;
        out.bearTypes = bearFacts.types;
        out.bearTypes.sort();
        out.extremesKnown = bearFacts.boardData().powerExtremes.allKnown;
        out.greatest = bearFacts.boardData().powerExtremes.allMax;
        return out;
    };
    for (const bool cacheEnabled : {true, false}) {
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);
        const Read plain = judgeAll(false);
        const Read underRefs = judgeAll(true);
        std::cerr << "[PERF] AResolveNamingRememberedReadsTheGreatestPowerBoardOnce: cache "
                  << (cacheEnabled ? "on" : "off") << ", facts built for " << judged.size()
                  << " cards: plain=" << plain.built << ", under RefCardsScope=" << underRefs.built << "\n";
        EXPECT_TRUE(plain.extremesKnown);
        EXPECT_TRUE(plain.bearTypes.contains(QStringLiteral("Giant"))) << plain.bearTypes.join(' ').toStdString();
        EXPECT_EQ(underRefs.extremesKnown, plain.extremesKnown);
        EXPECT_EQ(underRefs.greatest, plain.greatest);
        EXPECT_EQ(underRefs.bearTypes, plain.bearTypes) << underRefs.bearTypes.join(' ').toStdString();
        // The same reads as a plain resolve (one board of about 60 cards and one read per judged card), not a board
        // per judged card.
        EXPECT_LE(underRefs.built, plain.built + static_cast<quint64>(judged.size()))
            << "cache " << (cacheEnabled ? "on" : "off");
    }
}

// A type grant whose Affected$ reads a card's mana abilities (CR 605.1a) judges that selector inside a
// type-grant walk. With no static that changes abilities on the board, the printed ability is what the card has
// (CR 613.1f), with the cache on or off: the cache-off read used to call every such ability unknown.
TEST_F(RulesRecomputePerfTest, AbilityFactsInsideATypeGrantWalkAreTheSameWithTheCacheOff)
{
    struct ResetGuard
    {
        ~ResetGuard()
        {
            serverrules::setEvalCacheEnabledForTest(true);
        }
    } guard;
    Server_Card *elf = makeCard(players[0], QStringLiteral("Test Mana Elf"));
    Server_Card *bear = makeCard(players[0], QStringLiteral("Test Bear"));
    Server_Card *crown = makeCard(players[0], QStringLiteral("Test Mana Crown"));
    ASSERT_NE(elf, nullptr);
    ASSERT_NE(bear, nullptr);
    ASSERT_NE(crown, nullptr);

    auto typesOf = [&](bool cacheEnabled, const Server_Card *card) {
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);
        const serverrules::BoardEvalScope scope(game, server.library);
        const rules::CardFacts facts = serverrules::factsOf(server.library, card, true);
        QStringList types = facts.types;
        types.sort();
        return std::make_pair(facts.typesKnown, types);
    };
    const auto cachedElf = typesOf(true, elf);
    const auto uncachedElf = typesOf(false, elf);
    EXPECT_TRUE(cachedElf.first);
    EXPECT_TRUE(cachedElf.second.contains(QStringLiteral("Druid"))) << cachedElf.second.join(' ').toStdString();
    EXPECT_EQ(uncachedElf, cachedElf) << uncachedElf.second.join(' ').toStdString();
    const auto cachedBear = typesOf(true, bear);
    EXPECT_FALSE(cachedBear.second.contains(QStringLiteral("Druid")));
    EXPECT_EQ(typesOf(false, bear), cachedBear);
}

// A name static's Affected$ (CR 613.1c, layer 3) is matched with the name it sets left out, so a keyword grant
// that reads the name (CR 613.1f, layer 6) is judged then from the printed name. That answer is halfway: the cache
// must not keep it for the plain read that follows, which sees the name and the keyword the name brings.
TEST_F(RulesRecomputePerfTest, KeywordsJudgedWhileANameStaticIsMatchedAreNotKept)
{
    struct ResetGuard
    {
        ~ResetGuard()
        {
            serverrules::setEvalCacheEnabledForTest(true);
        }
    } guard;
    Server_Card *namer = makeCard(players[0], QStringLiteral("Test Self Namer"));
    Server_Card *lord = makeCard(players[0], QStringLiteral("Test Foo Lord"));
    ASSERT_NE(namer, nullptr);
    ASSERT_NE(lord, nullptr);

    auto read = [&](bool cacheEnabled) {
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);
        const serverrules::BoardEvalScope scope(game, server.library);
        const rules::CardFacts facts = serverrules::factsOf(server.library, namer, true);
        return std::make_tuple(facts.name, facts.keywordsKnown, facts.keywords.contains(QStringLiteral("Flying")));
    };
    const auto uncached = read(false);
    const auto cached = read(true);
    EXPECT_EQ(std::get<0>(uncached), QStringLiteral("Foo"));
    EXPECT_TRUE(std::get<2>(uncached)) << "the name Foo brings Flying";
    EXPECT_EQ(cached, uncached) << std::get<0>(cached).toStdString();
}

/// Under a RefCardsScope the BoardView cache keeps no board, so a static's gate (`IsPresent$`, CR 604.2) judged
/// for every card a resolve looks at built the whole board once per card. The board is now kept for that RefCardsScope,
/// as greatestPower's is: the resolve reads about what a plain one does, and gets the same answers (CR 613.1d: the
/// banner's grant applies while its gate holds).
TEST_F(RulesRecomputePerfTest, AResolveNamingRememberedReadsAGateBoardOnce)
{
    struct ResetGuard
    {
        ~ResetGuard()
        {
            serverrules::setEvalCacheEnabledForTest(true);
        }
    } guard;
    ASSERT_NE(makeCard(players[0], QStringLiteral("Test Gated Banner")), nullptr);
    for (int i = 0; i < 30; ++i) {
        ASSERT_NE(makeCard(players[0], QStringLiteral("Test Bear")), nullptr);
    }
    const QList<Server_Card *> judged = zone(players[0], ZoneNames::TABLE)->getCards();
    ASSERT_GE(judged.size(), 31);

    struct Read
    {
        quint64 boards = 0;
        int soldiers = 0;
    };
    auto judgeAll = [&](bool underRefs) {
        Read out;
        const serverrules::BoardEvalScope scope(game, server.library);
        const QList<Server_Card *> remembered;
        std::optional<serverrules::RefCardsScope> refs;
        if (underRefs) {
            refs.emplace(nullptr, false, nullptr, false, &remembered);
        }
        const quint64 before = serverrules::boardsBuiltCount();
        for (const Server_Card *card : std::as_const(judged)) {
            if (serverrules::factsOf(server.library, card, true).types.contains(QStringLiteral("Soldier"))) {
                ++out.soldiers;
            }
        }
        out.boards = serverrules::boardsBuiltCount() - before;
        return out;
    };
    for (const bool cacheEnabled : {true, false}) {
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);
        const Read plain = judgeAll(false);
        const Read underRefs = judgeAll(true);
        std::cerr << "[PERF] AResolveNamingRememberedReadsAGateBoardOnce: cache " << (cacheEnabled ? "on" : "off")
                  << ", boards built judging " << judged.size() << " cards: plain=" << plain.boards
                  << ", under RefCardsScope=" << underRefs.boards << "\n";
        EXPECT_EQ(plain.soldiers, 30);
        EXPECT_EQ(underRefs.soldiers, plain.soldiers);
        // With the cache on, the gate's board is read once for the RefCardsScope, as for a plain resolve, not once per
        // judged card. With it off nothing is kept, under RefCardsScope or not.
        if (cacheEnabled) {
            EXPECT_EQ(underRefs.boards, plain.boards);
            EXPECT_LT(underRefs.boards, static_cast<quint64>(judged.size()));
        }
    }
}

/// A RepeatEach pass sets the Remembered list to that pass's card, inside the same RefCardsScope, so every pass
/// has one Remembered card. A board kept for the scope must not be served to the next pass with the first card's
/// `rememberedRef` (CR 608.2c: each pass reads the objects it was given).
TEST_F(RulesRecomputePerfTest, ABoardKeptForARefCardsScopeFollowsItsRememberedCards)
{
    Server_Card *banner = makeCard(players[0], QStringLiteral("Test Gated Banner"));
    Server_Card *bear = makeCard(players[0], QStringLiteral("Test Bear"));
    ASSERT_NE(banner, nullptr);
    ASSERT_NE(bear, nullptr);
    const QList<Server_Player *> live = serverrules::livePlayers(game);
    const bool typesMutable = serverrules::anyTypeChangingStatic(live, server.library);
    auto rememberedNames = [&]() {
        const auto board = serverrules::buildBoardShared(live, server.library, nullptr, nullptr, typesMutable, false);
        EXPECT_FALSE(board->battlefield.isEmpty());
        return board->battlefield.isEmpty() ? QStringList{}
                                            : board->battlefield.first().coldData().rememberedRef.names.names;
    };
    const serverrules::BoardEvalScope scope(game, server.library);
    QList<Server_Card *> remembered{banner};
    const serverrules::RefCardsScope refs(nullptr, false, nullptr, false, &remembered);
    const QStringList firstPass = rememberedNames();
    remembered = {bear}; // the next pass, as RepeatEach binds it
    const QStringList secondPass = rememberedNames();
    EXPECT_EQ(firstPass, QStringList{QStringLiteral("Test Gated Banner")}) << firstPass.join(',').toStdString();
    EXPECT_EQ(secondPass, QStringList{QStringLiteral("Test Bear")}) << secondPass.join(',').toStdString();
}

// Keying every facts cache by the whole walk state made MassTokenCreationLatency build about twice the facts it
// did before. An answer that never looked at the keyword walk or the ability-change judging is now shared with the
// reads in them, which brings the count back. Keyed by the whole walk state this board builds about 2300 and 2100.
TEST_F(RulesRecomputePerfTest, WalkKeyedFactsCachesBuildNoMoreThanBefore)
{
    QList<Server_Card *> flyers;
    Server_Card *bolt = nullptr;
    ASSERT_NO_FATAL_FAILURE(populateWalkBoard(flyers, bolt));
    const quint64 recompute = factsBuiltByRecompute();
    const quint64 before = serverrules::factsBuiltCount();
    {
        GameCommand cmd;
        auto *q = cmd.MutableExtension(Command_QueryValidTargets::ext);
        q->set_card_id(bolt->getId());
        q->set_zone(ZoneNames::STACK);
        ASSERT_EQ(send(players[0], cmd), Response::RespOk);
    }
    const quint64 targets = serverrules::factsBuiltCount() - before;
    EXPECT_LE(recompute, 1000u);
    EXPECT_LE(targets, 800u);
}

// An answer shared between walk states goes with the cache like any other. Read under one open scope, on a board
// where every walk runs, then take away what the answers hang on: each read must follow the board.
TEST_F(RulesRecomputePerfTest, SharedWalkAnswersAreDroppedWhenTheBoardChanges)
{
    QList<Server_Card *> flyers;
    Server_Card *bolt = nullptr;
    ASSERT_NO_FATAL_FAILURE(populateWalkBoard(flyers, bolt));
    const auto tableCard = [this](int player, const QString &name) -> Server_Card * {
        for (Server_Card *card : players[player]->getZones().value(ZoneNames::TABLE)->getCards()) {
            if (card->getName() == name) {
                return card;
            }
        }
        return nullptr;
    };
    Server_Card *swampMaker = tableCard(0, QStringLiteral("Test Swamp Maker"));
    Server_Card *banner = tableCard(0, QStringLiteral("Test Ooze Banner"));
    Server_Card *suppressor = tableCard(1, QStringLiteral("Test Suppressor"));
    Server_Card *land = nullptr;
    for (Server_Card *card : players[0]->getZones().value(ZoneNames::TABLE)->getCards()) {
        if (card != swampMaker && serverrules::factsOf(server.library, card, true).types.contains("Land")) {
            land = card;
            break;
        }
    }
    ASSERT_TRUE(swampMaker && banner && suppressor && land);
    Server_Card *flyer = flyers[0];
    const auto toGraveyard = [this](int player, Server_Card *card) {
        GameCommand cmd;
        auto *mv = cmd.MutableExtension(Command_MoveCard::ext);
        mv->set_start_player_id(players[player]->getPlayerId());
        mv->set_start_zone(ZoneNames::TABLE);
        mv->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        mv->set_target_player_id(players[player]->getPlayerId());
        mv->set_target_zone(ZoneNames::GRAVE);
        ASSERT_EQ(send(players[player], cmd), Response::RespOk);
    };

    const serverrules::BoardEvalScope scope(game, server.library);
    const auto types = [this](Server_Card *card) { return serverrules::factsOf(server.library, card, true).types; };
    const auto lost = [this](Server_Card *card) { return abilityLossOf(game, server.library, card).kind; };
    EXPECT_TRUE(types(land).contains("Swamp"));
    EXPECT_TRUE(types(flyer).contains("Ooze"));
    EXPECT_EQ(lost(flyer), AbilityLossKind::Lost);
    EXPECT_FALSE(combatKeywordsOf(server.library, flyer).contains("Flying"));
    EXPECT_FALSE(grantedKeywordsOf(game, server.library, flyer).unknown);

    ASSERT_NO_FATAL_FAILURE(toGraveyard(1, suppressor));
    EXPECT_EQ(lost(flyer), AbilityLossKind::None);
    EXPECT_TRUE(combatKeywordsOf(server.library, flyer).contains("Flying"));
    ASSERT_NO_FATAL_FAILURE(toGraveyard(0, swampMaker));
    EXPECT_FALSE(types(land).contains("Swamp"));
    ASSERT_NO_FATAL_FAILURE(toGraveyard(0, banner));
    EXPECT_FALSE(types(flyer).contains("Ooze"));
}

TEST_F(RulesRecomputePerfTest, BoardOverlayParityAndBasePurity)
{
    struct ResetGuard
    {
        ~ResetGuard()
        {
            serverrules::setEvalCacheEnabledForTest(true);
        }
    } guard;

    ASSERT_NE(putQuiet(players[0], QStringLiteral("Test Bear")), nullptr);
    ASSERT_NE(putQuiet(players[1], QStringLiteral("Test Bear")), nullptr);
    Server_Card *graveBear = putQuiet(players[1], QStringLiteral("Test Bear"));
    ASSERT_NE(graveBear, nullptr);
    {
        CardToMove move;
        move.set_card_id(graveBear->getId());
        GameEventStorage ges;
        ASSERT_EQ(players[1]->moveCard(ges, zone(players[1], ZoneNames::TABLE), {&move},
                                       zone(players[1], ZoneNames::GRAVE), 0, 0),
                  Response::RespOk);
    }

    const rules::CountExpr defCount = rules::CountExpr::parse(QStringLiteral("Count$Valid Creature.DefenderCtrl"), {});
    const rules::CountExpr graveCount =
        rules::CountExpr::parse(QStringLiteral("Count$ValidGraveyard Creature.ChosenCtrl"), {});
    const rules::CountExpr lifeCount = rules::CountExpr::parse(QStringLiteral("Count$YourLifeTotal"), {});
    ASSERT_TRUE(defCount.isSupported() && graveCount.isSupported() && lifeCount.isSupported());

    struct Sample
    {
        std::optional<int> defender;
        std::optional<int> grave;
        std::optional<int> life;
    };
    const auto measure = [&](bool cacheEnabled) {
        serverrules::setEvalCacheEnabledForTest(cacheEnabled);
        std::optional<serverrules::BoardEvalScope> scope;
        if (cacheEnabled) {
            scope.emplace(game, server.library);
        }
        const QList<Server_Player *> live = {players[0], players[1], players[2], players[3]};
        const auto base = serverrules::buildBoardShared(live, server.library, players[0], nullptr, false);
        const auto baseLife = base->yourLife;
        const rules::CardFacts *const baseBfPtr = base->battlefield.constData();
        const rules::CardFacts *const baseGyPtr = base->oppGraveyards.constData();

        rules::BoardOverlay overlay(base);
        overlay.setDefenderPlayerId(players[1]->getPlayerId())
            .setChosenPlayer(players[1]->getPlayerId(), false, true)
            .setYourLife(11);
        const rules::BoardView materialized = overlay.materialize();
        EXPECT_EQ(materialized.battlefield.constData(), baseBfPtr);
        EXPECT_EQ(materialized.oppGraveyards.constData(), baseGyPtr);
        EXPECT_EQ(base->yourLife, baseLife);
        EXPECT_EQ(base->defenderPlayerId, std::nullopt);
        EXPECT_FALSE(base->chosenPlayerMarksGraveyards);
        return Sample{defCount.evaluate(overlay), graveCount.evaluate(overlay), lifeCount.evaluate(overlay)};
    };

    const Sample cached = measure(true);
    const Sample uncached = measure(false);
    EXPECT_EQ(cached.defender, 1);
    EXPECT_EQ(cached.grave, 1);
    EXPECT_EQ(cached.life, 11);
    EXPECT_EQ(cached.defender, uncached.defender);
    EXPECT_EQ(cached.grave, uncached.grave);
    EXPECT_EQ(cached.life, uncached.life);
}

// The sharing itself. An answer that looked at neither bit is found with either set; one that looked is found
// only in the walk state it was read in, and finding it counts as the same look.
TEST(WalkCacheTest, AnAnswerIsSharedOnlyAcrossTheBitsItNeverRead)
{
    serverrules::WalkCache<int> cache;
    cache.insert({nullptr, 0}, 7, 0);
    for (const int walk : {0, 2, 8, 10}) {
        ASSERT_TRUE(cache.find({nullptr, walk})) << walk;
    }
    EXPECT_FALSE(cache.find({nullptr, 4})) << "a type walk keeps its own answers";

    cache.insert({nullptr, 6}, 9, serverrules::kKeywordWalkBit);
    EXPECT_FALSE(cache.find({nullptr, 4}));
    const serverrules::WalkReads reads;
    const int *found = cache.find({nullptr, 14});
    ASSERT_TRUE(found);
    EXPECT_EQ(*found, 9);
    EXPECT_EQ(reads.bits(), serverrules::kKeywordWalkBit);
}

// A read under the guard that sets a bit finds it set whatever the caller's walk, so the caller doesn't inherit
// it.
TEST(WalkCacheTest, AReadBelowTheGuardThatSetsABitIsForgotten)
{
    const serverrules::WalkReads reads;
    {
        const serverrules::SettledWalkBit settled(serverrules::kKeywordWalkBit);
        serverrules::noteWalkRead(serverrules::kKeywordWalkBit | serverrules::kJudgingAbilityChangesBit);
    }
    EXPECT_EQ(reads.bits(), serverrules::kJudgingAbilityChangesBit);
}
