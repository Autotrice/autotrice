/** @file defined_resolver_test.cpp
 *  @brief Tests for the shared Defined$ reader (DEFINED-S1): Pump, Destroy and ChangeZone on Self, Targeted, Enchanted,
 *         Valid selectors and Remembered, the forms that stay manual, and undo. Scripts are made-up cards.
 *  @ingroup Tests
 */

#include "game/defined_resolver.h"
#include "game/effect_handler.h"
#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_combat.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_player.h"
#include "server_abstractuserinterface.h"
#include "server_response_containers.h"
#include "server_room.h"
#include "server_test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_next_turn.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_query_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_set_active_phase.pb.h>
#include <libcockatrice/protocol/pb/command_set_card_counter.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_closed.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/response_valid_targets.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>

// RNG_Abstract *rng = nullptr; comes from the shared movecard_rng.cpp (grouped test), so it is not redefined here.
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/defined_spec.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/repeat_each.h>
#include <libcockatrice/rules/script_support.h>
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
    {"selfpump", "Name:Test Self Pumper\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                 "A:AB$ Pump | Cost$ 0 | Defined$ Self | NumAtt$ 2 | NumDef$ 2 | KW$ Trample\n"},
    {"lord", "Name:Test Lord\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
             "A:AB$ Pump | Cost$ 0 | Defined$ Valid Creature.YouCtrl | NumAtt$ 1\n"},
    {"aura", "Name:Test Pump Aura\nManaCost:G\nTypes:Enchantment Aura\n"
             "A:AB$ Pump | Cost$ 0 | Defined$ Enchanted | NumAtt$ 1 | NumDef$ 1\n"},
    {"bouncer", "Name:Test Self Bouncer\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"
                "A:AB$ ChangeZone | Cost$ 0 | Defined$ Self | Origin$ Battlefield | Destination$ Hand\n"},
    {"grave", "Name:Test Self Grave\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"
              "A:AB$ ChangeZone | Cost$ 0 | Defined$ Self | Origin$ Graveyard | Destination$ Hand\n"},
    {"gravereturn", "Name:Test Grave Returner\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"
                    "A:AB$ ChangeZone | Cost$ 0 | Origin$ Graveyard | Destination$ Hand | "
                    "Defined$ ValidGraveyard Creature.YouOwn\n"},
    // A zone-scoped Valid form: every matching card of that zone moves.
    {"handmover", "Name:Test Hand Mover\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"
                  "A:AB$ ChangeZone | Cost$ 0 | Origin$ Hand | Destination$ Exile | "
                  "Defined$ ValidHand Card.YouOwn\n"},
    // A plain `Valid <selector>` names battlefield permanents, for the moves and counter effects that act on them.
    {"validmover", "Name:Test Valid Mover\nManaCost:G\nTypes:Artifact\n"
                   "A:AB$ ChangeZone | Cost$ 0 | Defined$ Valid Creature.YouCtrl | Origin$ Battlefield | "
                   "Destination$ Hand\n"},
    {"validcounter", "Name:Test Valid Counter\nManaCost:G\nTypes:Artifact\n"
                     "A:AB$ PutCounter | Cost$ 0 | Defined$ Valid Creature.YouCtrl | CounterType$ P1P1 | "
                     "CounterNum$ 1\n"},
    // `blockedBySource` reads the combat the source is in.
    {"blockcounter", "Name:Test Block Counter\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"
                     "A:AB$ PutCounter | Cost$ 0 | Defined$ Valid Creature.blockedBySource | CounterType$ P1P1 | "
                     "CounterNum$ 1\n"},
    // Zone-scoped forms move cards out of their zone.
    {"exilemover", "Name:Test Exile Mover\nManaCost:G\nTypes:Artifact\n"
                   "A:AB$ ChangeZone | Cost$ 0 | Defined$ ValidExile Card.YouOwn | Origin$ Exile | "
                   "Destination$ Graveyard\n"},
    {"librarymover", "Name:Test Library Mover\nManaCost:G\nTypes:Artifact\n"
                     "A:AB$ ChangeZone | Cost$ 0 | Defined$ ValidLibrary Elk.YouOwn | Origin$ Library | "
                     "Destination$ Hand\n"},
    {"librarygem", "Name:Test Library Gem\nManaCost:G\nTypes:Creature Elk\nPT:1/1\n"},
    // The chosen card, read through a plain Valid.
    {"validchooser", "Name:Test Valid Chooser\nManaCost:1 G\nTypes:Artifact\n"
                     "A:AB$ TargetOnly | Cost$ 0 | ValidTgts$ Creature | SubAbility$ DBPick\n"
                     "SVar:DBPick:DB$ ChooseCard | DefinedCards$ ParentTarget | Mandatory$ True | Amount$ 1 | "
                     "SubAbility$ DBMove\n"
                     "SVar:DBMove:DB$ ChangeZone | Defined$ Valid Card.ChosenCard | Origin$ Battlefield | "
                     "Destination$ Hand\n"},
    // A combined value with two graveyard parts.
    {"combmover", "Name:Test Combined Mover\nManaCost:G\nTypes:Artifact\n"
                  "A:AB$ ChangeZone | Cost$ 0 | Origin$ Graveyard | Destination$ Hand | "
                  "Defined$ ValidGraveyard Creature.YouOwn & ValidGraveyard Creature.OppCtrl\n"},
    {"validbear", "Name:Test Valid Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // OWNED-BY: a ValidGraveyard picker reads the card's owner against the players the resolve names.
    {"ownreturn", "Name:Test Own Returner\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"
                  "A:AB$ ChangeZone | Cost$ 0 | Origin$ Graveyard | Destination$ Hand | "
                  "Defined$ ValidGraveyard Creature.OwnedBy You\n"},
    {"oppreturn", "Name:Test Opp Returner\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"
                  "A:AB$ ChangeZone | Cost$ 0 | Origin$ Graveyard | Destination$ Hand | "
                  "Defined$ ValidGraveyard Creature.OwnedBy Player.Opponent\n"},
    {"notownreturn", "Name:Test Not Own Returner\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"
                     "A:AB$ ChangeZone | Cost$ 0 | Origin$ Graveyard | Destination$ Hand | "
                     "Defined$ ValidGraveyard Creature.!OwnedBy You\n"},
    {"chosenreturn", "Name:Test Chosen Own Returner\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"
                     "A:AB$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | SubAbility$ DBRet\n"
                     "SVar:DBRet:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | "
                     "Defined$ ValidGraveyard Creature.OwnedBy Player.Chosen\n"},
    {"ownwatch", "Name:Test Own Watcher\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
                 "A:AB$ DealDamage | Cost$ 0 | ValidTgts$ Player | NumDmg$ 1\n"
                 "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | Execute$ DBRet\n"
                 "SVar:DBRet:DB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | "
                 "Defined$ ValidGraveyard Creature.OwnedBy TriggeredPlayer\n"},
    // Q7a: a negated selector across zones.
    {"colorreturn", "Name:Test Color Returner\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"
                    "A:AB$ ChangeZone | Cost$ 0 | Origin$ Graveyard | Destination$ Hand | "
                    "Defined$ ValidGraveyard Creature.!White\n"},
    {"whitebear", "Name:Test White Bear\nManaCost:W\nTypes:Creature Bear\nPT:2/2\n"},
    {"implicit", "Name:Test Implicit Bouncer\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"
                 "A:AB$ ChangeZone | Cost$ 0 | Origin$ Battlefield | Destination$ Hand\n"},
    {"suicide", "Name:Test Self Destroyer\nManaCost:G\nTypes:Creature Bear\nPT:1/1\n"
                "A:AB$ Destroy | Cost$ 0 | Defined$ Self\n"},
    {"chain", "Name:Test Chainer\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
              "A:AB$ Pump | Cost$ 0 | ValidTgts$ Creature | NumAtt$ 3 | SubAbility$ DBBounce\n"
              "SVar:DBBounce:DB$ ChangeZone | Defined$ Targeted | Origin$ Battlefield | Destination$ Hand\n"},
    {"remember", "Name:Test Rememberer\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                 "A:AB$ ChangeZone | Cost$ 0 | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand | "
                 "RememberChanged$ True | SubAbility$ DBPump\n"
                 "SVar:DBPump:DB$ Pump | Defined$ Remembered | NumAtt$ 1\n"},
    {"trig", "Name:Test Trigger Pumper\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
             "A:AB$ Pump | Cost$ 0 | Defined$ TriggeredCard | NumAtt$ 1\n"},
    {"fightwatch", "Name:Test Fight Watcher\nManaCost:2\nTypes:Creature Knight\nPT:3/3\n"
                   "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.OppCtrl | "
                   "TriggerZones$ Battlefield | Execute$ TrigFight\n"
                   "SVar:TrigFight:DB$ Fight | Defined$ Self & TriggeredCard\n"},
    {"stealwatch", "Name:Test Steal Watcher\nManaCost:2\nTypes:Creature Rogue\nPT:1/1\n"
                   "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.OppCtrl | "
                   "TriggerZones$ Battlefield | Execute$ TrigSteal\n"
                   "SVar:TrigSteal:DB$ GainControl | Defined$ TriggeredCard & TriggeredCard\n"},
    {"turnwatch",
     "Name:Test Turn Watcher\nManaCost:2\nTypes:Creature Human\nPT:1/1\n"
     "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Creature.OppCtrl | "
     "TriggerZones$ Battlefield | Execute$ TrigTurn\n"
     "SVar:TrigTurn:DB$ SetState | Defined$ TriggeredCard & Self | Mode$ Transform\n"
     "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Turned Watcher\nTypes:Creature Werewolf\nPT:3/3\n"},
    {"villager", "Name:Test Villager\nManaCost:1 G\nTypes:Creature Human\nPT:1/1\n"
                 "AlternateMode:DoubleFaced\n\nALTERNATE\n\nName:Test Wolf\nTypes:Creature Werewolf\nPT:3/3\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    // Q7b: `Player.OpponentOf <player>` names every opponent of that player; `Player.LostLifeThisTurn` the players
    // who lost life this turn (the turn history).
    {"oppdraw", "Name:Test Opp Drawer\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                "A:AB$ Draw | Cost$ 0 | Defined$ Player.OpponentOf You | NumCards$ 1\n"},
    {"lostdraw", "Name:Test Lost Drawer\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                 "A:AB$ LoseLife | Cost$ 0 | Defined$ You | LifeAmount$ 2 | SubAbility$ DBDraw\n"
                 "SVar:DBDraw:DB$ Draw | Defined$ Player.LostLifeThisTurn | NumCards$ 1\n"},
    {"lifeloser", "Name:Test Life Loser\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                  "A:AB$ LoseLife | Cost$ 0 | Defined$ You | LifeAmount$ 2\n"},
    // H10a: `Defined$ Targeted` / `ParentTarget` naming the player an earlier link targeted.
    {"playerdraw", "Name:Test Player Drawer\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                   "A:AB$ GainLife | Cost$ 0 | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ DBDraw\n"
                   "SVar:DBDraw:DB$ Draw | Defined$ Targeted | NumCards$ 2\n"},
    {"parentdrain", "Name:Test Parent Drainer\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                    "A:AB$ GainLife | Cost$ 0 | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ DBLose\n"
                    "SVar:DBLose:DB$ LoseLife | Defined$ ParentTarget | LifeAmount$ 3\n"},
    {"parentdraw", "Name:Test Parent Drawer\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                   "A:AB$ GainLife | Cost$ 0 | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ DBDraw\n"
                   "SVar:DBDraw:DB$ Draw | Defined$ ParentTarget | NumCards$ 2\n"},
    {"parentbolt", "Name:Test Parent Bolt\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                   "A:AB$ GainLife | Cost$ 0 | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ DBHit\n"
                   "SVar:DBHit:DB$ DealDamage | Defined$ ParentTarget | NumDmg$ 3\n"},
    // H10b DRAW-UPTO: each drawer picks how many of the cards to draw.
    {"uptome", "Name:Test Upto Drawer\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
               "A:AB$ Draw | Cost$ 0 | Defined$ You | NumCards$ 3 | Upto$ True | AILogic$ OptionalDraw\n"},
    {"uptoopp", "Name:Test Upto Opp Drawer\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                "A:AB$ Draw | Cost$ 0 | Defined$ Player.Other | NumCards$ 2 | Upto$ True\n"},
    {"cardparent", "Name:Test Card Parent Drainer\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                   "A:AB$ Pump | Cost$ 0 | ValidTgts$ Creature | NumAtt$ 1 | SubAbility$ DBLose\n"
                   "SVar:DBLose:DB$ LoseLife | Defined$ ParentTarget | LifeAmount$ 3\n"},
    {"tmill", "Name:Test Targeted Miller\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
              "A:AB$ GainLife | Cost$ 0 | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ DB\n"
              "SVar:DB:DB$ Mill | Defined$ ParentTarget | NumCards$ 2\n"},
    {"tpoison", "Name:Test Targeted Poisoner\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                "A:AB$ GainLife | Cost$ 0 | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ DB\n"
                "SVar:DB:DB$ Poison | Defined$ Targeted | Num$ 2\n"},
    {"tlose", "Name:Test Targeted Loser\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
              "A:AB$ GainLife | Cost$ 0 | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ DB\n"
              "SVar:DB:DB$ LosesGame | Defined$ Targeted\n"},
    {"tclue", "Name:Test Targeted Investigator\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
              "A:AB$ GainLife | Cost$ 0 | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ DB\n"
              "SVar:DB:DB$ Investigate | Defined$ ParentTarget | Num$ 1\n"},
    {"tseek", "Name:Test Targeted Seeker\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
              "A:AB$ GainLife | Cost$ 0 | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ DB\n"
              "SVar:DB:DB$ Seek | Defined$ Targeted | Num$ 1 | Type$ Creature\n"},
    {"tshuffle", "Name:Test Targeted Shuffler\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                 "A:AB$ GainLife | Cost$ 0 | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ DB\n"
                 "SVar:DB:DB$ Shuffle | Defined$ ParentTarget\n"},
    {"tskip", "Name:Test Targeted Skipper\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
              "A:AB$ GainLife | Cost$ 0 | ValidTgts$ Player | LifeAmount$ 1 | SubAbility$ DB\n"
              "SVar:DB:DB$ SkipTurn | Defined$ Targeted | NumTurns$ 1\n"},
    {"tctlmill", "Name:Test Controller Miller\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                 "A:AB$ Pump | Cost$ 0 | ValidTgts$ Creature | NumAtt$ 1 | SubAbility$ DB\n"
                 "SVar:DB:DB$ Mill | Defined$ TargetedController | NumCards$ 2\n"},
    {"tcardclue", "Name:Test Card Investigator\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                  "A:AB$ Pump | Cost$ 0 | ValidTgts$ Creature | NumAtt$ 1 | SubAbility$ DB\n"
                  "SVar:DB:DB$ Investigate | Defined$ ParentTarget | Num$ 1\n"},
    {"tcardmill", "Name:Test Card Miller\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                  "A:AB$ Pump | Cost$ 0 | ValidTgts$ Creature | NumAtt$ 1 | SubAbility$ DB\n"
                  "SVar:DB:DB$ Mill | Defined$ ParentTarget | NumCards$ 2\n"},
    // Q7d: the cross-API Defined$ forms.
    {"rock", "Name:Test Rock\nManaCost:1\nTypes:Artifact\n"},
    {"thispump", "Name:Test This Pumper\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                 "A:AB$ Pump | Cost$ 0 | ValidTgts$ Creature | NumAtt$ 1 | SubAbility$ DB\n"
                 "SVar:DB:DB$ Pump | Defined$ ThisTargetedCard | NumAtt$ 2\n"},
    {"parentpump", "Name:Test Parent Pumper\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                   "A:AB$ Pump | Cost$ 0 | ValidTgts$ Creature | NumAtt$ 1 | SubAbility$ DB\n"
                   "SVar:DB:DB$ Pump | Defined$ ParentTarget | NumAtt$ 2\n"},
    // T5a target interplay: a filtered target list keeps only the matching target cards. The pump has no target of
    // its own, so it reads the earlier link's target through Defined$.
    {"filterpump", "Name:Test Filter Pumper\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                   "A:AB$ TargetOnly | Cost$ 0 | ValidTgts$ Creature | SubAbility$ DB\n"
                   "SVar:DB:DB$ Pump | Defined$ Targeted.Creature | NumAtt$ 2\n"},
    {"rockfilterpump", "Name:Test Rock Filter Pumper\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                       "A:AB$ TargetOnly | Cost$ 0 | ValidTgts$ Creature | SubAbility$ DB\n"
                       "SVar:DB:DB$ Pump | Defined$ Targeted.Artifact | NumAtt$ 2\n"},
    {"parentfilterpump", "Name:Test Parent Filter Pumper\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                         "A:AB$ TargetOnly | Cost$ 0 | ValidTgts$ Creature | SubAbility$ DB\n"
                         "SVar:DB:DB$ Pump | Defined$ ParentTarget.Creature | NumAtt$ 2\n"},
    {"effectsourcepump", "Name:Test Effect Source Pumper\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"
                         "A:AB$ Pump | Cost$ 0 | Defined$ EffectSource | NumAtt$ 1\n"},
    {"chosenbolt", "Name:Test Chosen Bolt\nManaCost:1 R\nTypes:Sorcery\n"
                   "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBPick\n"
                   "SVar:DBPick:DB$ ChooseCard | DefinedCards$ ParentTarget | Mandatory$ True | Amount$ 1 | "
                   "SubAbility$ DBHit\n"
                   "SVar:DBHit:DB$ DealDamage | Defined$ ChosenCard | NumDmg$ 2\n"},
    {"chosensac", "Name:Test Chosen Sacrificer\nManaCost:1 B\nTypes:Sorcery\n"
                  "A:SP$ TargetOnly | ValidTgts$ Creature | SubAbility$ DBPick\n"
                  "SVar:DBPick:DB$ ChooseCard | DefinedCards$ ParentTarget | Mandatory$ True | Amount$ 1 | "
                  "SubAbility$ DBSac\n"
                  "SVar:DBSac:DB$ SacrificeAll | Defined$ ChosenCard\n"},
    // PLAYER-PROPERTY-GAME (#2526): the player property filters #2511 added, exercised in a game.
    {"crown", "Name:Test Crown\nManaCost:3\nTypes:Artifact\n"
              "A:AB$ GainControl | Cost$ 0 | Defined$ Self | ValidTgts$ Player.!CardOwner\n"},
    {"surveillance", "Name:Test Surveillance\nManaCost:B\nTypes:Enchantment Aura Curse\nK:Enchant:Player\n"
                     "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.EnchantedBy | TriggerZones$ Battlefield | "
                     "Execute$ TrigPing\nSVar:TrigPing:DB$ DealDamage | ValidTgts$ Player.!EnchantedBy | NumDmg$ 1\n"},
    {"hex", "Name:Test Hex\nManaCost:B\nTypes:Enchantment Aura Curse\nK:Enchant:Player\n"
            "A:AB$ ChoosePlayer | Cost$ 0 | Defined$ You | Choices$ Player.Opponent+!EnchantedBy | SubAbility$ DBDraw\n"
            "SVar:DBDraw:DB$ Draw | Defined$ ChosenPlayer | NumCards$ 1\n"},
    {"seasinger", "Name:Test Seasinger\nManaCost:1 U\nTypes:Creature Merfolk\nPT:1/1\n"
                  "A:AB$ GainControl | Cost$ 0 | Defined$ Targeted | "
                  "ValidTgts$ Creature.ControllerControlsIsland | NewController$ You\n"},
    {"island", "Name:Test Island\nTypes:Basic Land Island\n"},
};

std::string makeDeck()
{
    DeckList deck;
    for (const char *name : {"Test Self Pumper",
                             "Test Lord",
                             "Test Pump Aura",
                             "Test Self Bouncer",
                             "Test Self Grave",
                             "Test Grave Returner",
                             "Test Hand Mover",
                             "Test Valid Mover",
                             "Test Self Destroyer",
                             "Test Implicit Bouncer",
                             "Test Chainer",
                             "Test Rememberer",
                             "Test Trigger Pumper",
                             "Test Fight Watcher",
                             "Test Steal Watcher",
                             "Test Turn Watcher",
                             "Test Villager",
                             "Test Player Drawer",
                             "Test Parent Drawer",
                             "Test Parent Bolt",
                             "Test Parent Drainer",
                             "Test Card Parent Drainer",
                             "Test Upto Drawer",
                             "Test Upto Opp Drawer",
                             "Test Targeted Miller",
                             "Test Targeted Poisoner",
                             "Test Targeted Loser",
                             "Test Targeted Investigator",
                             "Test Targeted Seeker",
                             "Test Targeted Shuffler",
                             "Test Targeted Skipper",
                             "Test Controller Miller",
                             "Test Card Investigator",
                             "Test Card Miller",
                             "Test Color Returner",
                             "Test White Bear",
                             "Test Opp Drawer",
                             "Test Lost Drawer",
                             "Test Life Loser",
                             "Test Own Returner",
                             "Test Opp Returner",
                             "Test Not Own Returner",
                             "Test Chosen Own Returner",
                             "Test Own Watcher",
                             "Test Crown",
                             "Test Surveillance",
                             "Test Hex",
                             "Test Seasinger",
                             "Test Island"}) {
        deck.addCard(name, "main");
    }
    for (const char *name :
         {"Test Rock", "Test This Pumper", "Test Parent Pumper", "Test Effect Source Pumper", "Test Chosen Bolt",
          "Test Chosen Sacrificer", "Test Filter Pumper", "Test Rock Filter Pumper", "Test Parent Filter Pumper",
          "Test Valid Counter", "Test Block Counter", "Test Exile Mover", "Test Library Mover", "Test Library Gem",
          "Test Valid Chooser", "Test Combined Mover", "Test Valid Bear"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Test Bear", "main");
    }
    return deck.writeToString_Native().toStdString();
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

class DefinedResolverTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[4];
    QuietUserInterface *uis[4] = {};
    Server_Game *game = nullptr;
    Server_Player *players[4] = {};
    bool commanderRules = false; ///< Poison needs the poison counter a Commander game makes

    void SetUp() override
    {
        rng = &testRng;
        server.library.addTokenScript("c_a_clue_draw", "Name:Clue Token\nManaCost:no cost\nTypes:Artifact Clue\n"
                                                       "Oracle:{2}, Sacrifice this artifact: Draw a card.\n");
        for (const auto &script : kScripts) {
            server.library.addScript(script[0], script[1]);
        }
        for (int i = 0; i < 4; ++i) {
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

    void startGame(int playerCount = 3)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = playerCount,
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
                          .commanderRules = commanderRules,
                          .automateCardEffects = true};
        game = new Server_Game(config, &room);
        ResponseContainer rc(0);
        for (int i = 0; i < playerCount; ++i) {
            game->addPlayer(uis[i], rc, GameRoleInfo{}, false);
        }
        const auto all = game->getPlayers();
        for (int i = 0; i < playerCount; ++i) {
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

    /// Moves the first card called @p name from the library to the stack, so only bears are left near the top.
    static Server_Card *cast(Server_Player *player, const QString &name)
    {
        Server_CardZone *deck = player->getZones().value(ZoneNames::DECK);
        Server_CardZone *stack = player->getZones().value(ZoneNames::STACK);
        const QList<Server_Card *> cards = deck->getCards();
        for (int i = 0; i < cards.size(); ++i) {
            if (cards[i]->getName() == name) {
                CardToMove move;
                move.set_card_id(i); // the library addresses cards by position
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, deck, {&move}, stack, 0, 0), Response::RespOk);
                return stack->getCards().last();
            }
        }
        ADD_FAILURE() << "no " << name.toStdString();
        return nullptr;
    }

    static QList<int> ids(const Server_CardZone *zone)
    {
        QList<int> result;
        for (const Server_Card *card : zone->getCards()) {
            result.append(card->getId());
        }
        return result;
    }

    static QList<int> library(Server_Player *player)
    {
        return ids(player->getZones().value(ZoneNames::DECK));
    }

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        GameCommand command;
        command.MutableExtension(Command_ResolveCard::ext)->set_card_id(card->getId());
        ResponseContainer rc(0);
        return player->processGameCommand(command, rc, ges);
    }

    static Response::ResponseCode
    answer(Server_Player *player, unsigned promptId, std::initializer_list<unsigned> options, GameEventStorage &ges)
    {
        Command_PromptResponse cmd;
        cmd.set_prompt_id(promptId);
        for (unsigned o : options) {
            cmd.add_option(o);
        }
        ResponseContainer rc(0);
        return player->cmdPromptResponse(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_UndoResolve::ext);
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->processGameCommand(command, rc, ges);
    }

    static Server_CardZone *zone(Server_Player *player, const char *name)
    {
        return player->getZones().value(name);
    }

    /// Moves a card with a client's Command_MoveCard, so the server recomputes afterwards.
    static Server_Card *move(Server_Player *player, Server_Card *card, const char *toZone)
    {
        GameCommand command;
        auto *cmd = command.MutableExtension(Command_MoveCard::ext);
        cmd->set_start_player_id(player->getPlayerId());
        cmd->set_start_zone(card->getZone()->getName().toStdString());
        cmd->set_target_player_id(player->getPlayerId());
        cmd->set_target_zone(toZone);
        cmd->set_x(0);
        cmd->set_y(0);
        cmd->mutable_cards_to_move()->add_card()->set_card_id(card->getId());
        const QList<Server_Card *> before = zone(player, toZone)->getCards();
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
        for (Server_Card *moved : zone(player, toZone)->getCards()) {
            if (!before.contains(moved)) {
                return moved;
            }
        }
        return nullptr;
    }

    /// Takes the first card called @p name from hand or library to @p to.
    static Server_Card *put(Server_Player *player, const QString &name, const char *to)
    {
        Server_Card *inHand = nullptr;
        for (Server_Card *card : zone(player, ZoneNames::HAND)->getCards()) {
            if (card->getName() == name) {
                inHand = card;
                break;
            }
        }
        const QList<Server_Card *> deck = zone(player, ZoneNames::DECK)->getCards();
        for (int i = 0; i < deck.size() && !inHand; ++i) {
            if (deck[i]->getName() == name) {
                const QList<Server_Card *> before = zone(player, ZoneNames::HAND)->getCards();
                CardToMove cardMove;
                cardMove.set_card_id(i);
                GameEventStorage ges;
                EXPECT_EQ(player->moveCard(ges, zone(player, ZoneNames::DECK), {&cardMove},
                                           zone(player, ZoneNames::HAND), 0, 0),
                          Response::RespOk);
                for (Server_Card *moved : zone(player, ZoneNames::HAND)->getCards()) {
                    if (!before.contains(moved)) {
                        inHand = moved;
                    }
                }
            }
        }
        if (!inHand) {
            ADD_FAILURE() << "no " << name.toStdString();
            return nullptr;
        }
        return move(player, inHand, to);
    }

    static void setCounter(Server_Player *controller, Server_Card *card, const char *type, int value)
    {
        Command_SetCardCounter cmd;
        cmd.set_zone(ZoneNames::TABLE);
        cmd.set_card_id(card->getId());
        cmd.set_counter_type(type);
        cmd.set_counter_value(value);
        ResponseContainer rc(0);
        GameEventStorage ges;
        ASSERT_EQ(controller->cmdSetCardCounter(cmd, rc, ges), Response::RespOk);
    }

    static int countOf(const Server_Card *card, const char *type)
    {
        return card->getCounter(card->counterIdForType(QString::fromLatin1(type)));
    }

    static Response::ResponseCode arrow(Server_Player *player, const Server_Card *from, const Server_Card *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getZone()->getPlayer()->getPlayerId());
        cmd.set_target_zone(target->getZone()->getName().toStdString());
        cmd.set_target_card_id(target->getId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    static Response::ResponseCode arrowAtPlayer(Server_Player *player, const Server_Card *from, Server_Player *target)
    {
        Command_CreateArrow cmd;
        cmd.set_start_player_id(from->getZone()->getPlayer()->getPlayerId());
        cmd.set_start_zone(ZoneNames::STACK);
        cmd.set_start_card_id(from->getId());
        cmd.set_target_player_id(target->getPlayerId());
        ResponseContainer rc(0);
        GameEventStorage ges;
        return player->cmdCreateArrow(cmd, rc, ges);
    }

    /// Asks for @p card's valid targets as @p player; @p out is filled when the command succeeds.
    static Response::ResponseCode query(Server_Player *player, const Server_Card *card, Response_ValidTargets &out)
    {
        Command_QueryValidTargets cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        GameEventStorage ges;
        const auto code = player->cmdQueryValidTargets(cmd, rc, ges);
        if (code == Response::RespOk) {
            if (const auto *re = dynamic_cast<const Response_ValidTargets *>(rc.getResponseExtension())) {
                out = *re;
            }
        }
        return code;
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

    /// Moves @p card from @p from's battlefield to @p to's, which leaves "Owner: <from>" in its annotation.
    static void steal(Server_Player *from, Server_Card *card, Server_Player *to)
    {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(from->moveCard(ges, zone(from, ZoneNames::TABLE), {&move}, zone(to, ZoneNames::TABLE), 0, 0),
                  Response::RespOk);
    }

    void phase(Server_Player *player, int newPhase)
    {
        GameCommand command;
        command.MutableExtension(Command_SetActivePhase::ext)->set_phase(newPhase);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    void nextTurn(Server_Player *player)
    {
        GameCommand command;
        command.MutableExtension(Command_NextTurn::ext);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->processGameCommand(command, rc, ges), Response::RespOk);
    }

    /// The first offered trigger (not an activated ability) on @p player's stack.
    static Server_Card *offeredTrigger(Server_Player *player)
    {
        for (Server_Card *card : zone(player, ZoneNames::STACK)->getCards()) {
            if (card->isOfferedTrigger() && !card->isOfferedAbility()) {
                return card;
            }
        }
        return nullptr;
    }

    static int lifeOf(Server_Player *player)
    {
        return player->getCounters().value(Server_Player::LIFE_COUNTER_ID)->getCount();
    }

    static QString refusalOf(const GameEventStorage &ges)
    {
        const QList<Event_GameLogNotice> refused = noticesOf(ges, Event_GameLogNotice::RESOLVE_REFUSED);
        return refused.isEmpty() ? QString() : QString::fromStdString(refused.first().reason());
    }

    /// Activates ability @p index of @p card; the ability token is the new top of the caster's stack.
    static Server_Card *activate(Server_Player *player, Server_Card *card, int index)
    {
        Command_ActivateAbility cmd;
        cmd.set_card_id(card->getId());
        cmd.set_ability_index(index);
        ResponseContainer rc(0);
        GameEventStorage ges;
        EXPECT_EQ(player->cmdActivateAbility(cmd, rc, ges), Response::RespOk);
        return zone(player, ZoneNames::STACK)->getCards().last();
    }

    unsigned pendingId() const
    {
        return game->getPendingResolve() ? game->getPendingResolve()->promptId : 0;
    }
};

bool inZone(Server_Player *player, const char *zoneName, const QString &name)
{
    for (const Server_Card *card : player->getZones().value(zoneName)->getCards()) {
        if (card->getName() == name) {
            return true;
        }
    }
    return false;
}

TEST(DefinedSpecSupport, TheFormsTheResolverReadsAreSupportedAndTheRestNameTheirForm)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    auto reasons = [](const char *line) { return checkAbilityLink(ScriptAbility::parse(line)); };
    for (const char *form : {"Self", "Targeted", "ParentTarget", "Enchanted", "Equipped", "Remembered"}) {
        EXPECT_TRUE(
            reasons(QStringLiteral("DB$ Pump | Defined$ %1 | NumAtt$ 1").arg(form).toUtf8().constData()).isEmpty())
            << form;
        EXPECT_TRUE(reasons(QStringLiteral("DB$ Destroy | Defined$ %1").arg(form).toUtf8().constData()).isEmpty())
            << form;
    }
    EXPECT_TRUE(reasons("DB$ Pump | Defined$ Valid Creature.YouCtrl | NumAtt$ 1").isEmpty());
    EXPECT_TRUE(reasons("DB$ ChangeZone | Defined$ Self | Origin$ Battlefield | Destination$ Exile").isEmpty());
    EXPECT_TRUE(reasons("DB$ ChangeZone | Defined$ Enchanted | Origin$ Battlefield | Destination$ Hand").isEmpty());
    EXPECT_TRUE(reasons("DB$ ChangeZone | Defined$ Self | Origin$ Graveyard | Destination$ Battlefield").isEmpty());
    // Forms that need a trigger's subject, a choice or another resolve stay manual and the reason names the form.
    // TriggeredCard is read only where the trigger's event hands the card over (no scope here: refused).
    EXPECT_TRUE(reasons("DB$ Pump | Defined$ TriggeredCard | NumAtt$ 1").contains("defined:Pump.TriggeredCard"));
    rules::TriggerScope entered;
    entered.hasTriggeredCard = true;
    for (const char *line :
         {"DB$ Pump | Defined$ TriggeredCard | NumAtt$ 1", "DB$ Fight | Defined$ Self & TriggeredCardLKICopy",
          "DB$ GainControl | Defined$ TriggeredCard", "DB$ SetState | Defined$ TriggeredCard | Mode$ Transform"}) {
        EXPECT_TRUE(checkAbilityLink(ScriptAbility::parse(line), false, nullptr, entered, false).isEmpty()) << line;
        EXPECT_FALSE(reasons(line).isEmpty()) << line;
    }
    EXPECT_TRUE(reasons("DB$ Fight | Defined$ Self & Targeted").contains("defined:Fight.Self & Targeted") == false);
    EXPECT_TRUE(reasons("DB$ GainControl | Defined$ Valid Creature & Self")
                    .contains("defined:GainControl.Valid Creature & Self"));
    EXPECT_TRUE(reasons("DB$ Pump | Defined$ Self & Valid Creature.YouCtrl | NumAtt$ 1").isEmpty());
    // ChosenCard and Imprinted read chosen/imprinted state (CHOSEN-STATE), so they are supported now.
    EXPECT_TRUE(reasons("DB$ Pump | Defined$ Self & ChosenCard | NumAtt$ 1").isEmpty());
    EXPECT_TRUE(reasons("DB$ Pump | Defined$ TriggeredAttackerLKICopy | NumAtt$ 1")
                    .contains("defined:Pump.TriggeredAttackerLKICopy"));
    EXPECT_TRUE(reasons("DB$ Pump | Defined$ You | NumAtt$ 1").contains("defined:Pump.You"));
    EXPECT_TRUE(reasons("DB$ Pump | Defined$ Valid Creature.Bogus$ | NumAtt$ 1").size() > 0);
    EXPECT_TRUE(reasons("DB$ Destroy | Defined$ ChosenCard").isEmpty());
    EXPECT_TRUE(reasons("DB$ ChangeZone | Defined$ Imprinted | Origin$ Battlefield | Destination$ Hand").isEmpty());
    // SUSPEND-PREREQ (#434): the source card moves from the hand too.
    EXPECT_TRUE(reasons("DB$ ChangeZone | Defined$ Self | Origin$ Hand | Destination$ Battlefield").isEmpty());
    // ChangeZone now reads `Valid <selector>`: the resolver scans the zone the move works on.
    EXPECT_TRUE(
        reasons("DB$ ChangeZone | Defined$ Valid Creature | Origin$ Battlefield | Destination$ Hand").isEmpty());
    EXPECT_FALSE(reasons("DB$ Pump | Defined$ Self | ValidTgts$ Creature | NumAtt$ 1").isEmpty());
    // Neither reason of the old refusal remains for a Defined$ link.
    for (const QString &reason : reasons("DB$ Pump | Defined$ Self | NumAtt$ 1")) {
        EXPECT_FALSE(reason == QLatin1String("targets:none") || reason == QLatin1String("param:Pump.Defined"));
    }
}

TEST(DefinedSpecSupport, AChangeZoneWithoutADefinedReadsAsSelf)
{
    using rules::checkAbilityLink;
    using rules::ScriptAbility;
    auto reasons = [](const char *line) { return checkAbilityLink(ScriptAbility::parse(line)); };
    EXPECT_EQ(
        ScriptAbility::parse("AB$ ChangeZone | Cost$ 0 | Origin$ Battlefield | Destination$ Hand").param("Defined"),
        QStringLiteral("Self"));
    EXPECT_TRUE(reasons("AB$ ChangeZone | Cost$ 0 | Origin$ Battlefield | Destination$ Hand").isEmpty());
    EXPECT_TRUE(reasons("AB$ ChangeZone | Cost$ 0 | Origin$ Graveyard | Destination$ Battlefield").isEmpty());
    // Targeted, searching, picking and other-origin forms are left as they were.
    EXPECT_FALSE(ScriptAbility::parse("AB$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand")
                     .has("Defined"));
    EXPECT_FALSE(ScriptAbility::parse(
                     "AB$ ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature | Hidden$ True")
                     .has("Defined"));
    EXPECT_FALSE(ScriptAbility::parse("AB$ ChangeZone | Origin$ Stack | Destination$ Exile").has("Defined"));
    EXPECT_FALSE(
        ScriptAbility::parse("AB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True")
            .has("Defined"));
    // A Destroy with neither ValidTgts$ nor Defined$ acts on its own permanent (A1), so it no longer lacks a target.
    EXPECT_FALSE(reasons("AB$ Destroy | Cost$ 0").contains("targets:none"));
}

TEST(DefinedSpecSupport, ChainsNeedTheirProducers)
{
    auto reasonsFor = [](const char *script) {
        rules::CardScriptLibrary library;
        library.addScript("x", script);
        const auto lookup = library.find(QStringLiteral("Test Spell"));
        QStringList reasons;
        if (!lookup) {
            return QStringList{QStringLiteral("no script")};
        }
        const rules::FaceSupport support = rules::checkSupport(lookup.script->faces[lookup.face]);
        reasons = support.vetoReasons;
        for (const rules::AbilitySupport &a : support.abilities) {
            reasons += a.reasons;
        }
        return reasons;
    };
    const QString head = QStringLiteral("Name:Test Spell\nManaCost:G\nTypes:Instant\n");
    auto check = [&](const QString &ability) { return reasonsFor((head + ability).toUtf8().constData()); };
    EXPECT_TRUE(
        check("A:SP$ Pump | ValidTgts$ Creature | NumAtt$ 1 | SubAbility$ B\nSVar:B:DB$ Destroy | Defined$ Targeted\n")
            .isEmpty());
    EXPECT_TRUE(check("A:SP$ Pump | Defined$ Targeted | NumAtt$ 1\n").contains("defined:Pump.Targeted-without-target"));
    EXPECT_TRUE(
        check("A:SP$ Pump | Defined$ Remembered | NumAtt$ 1\n").contains("defined:Pump.Remembered-without-producer"));
    EXPECT_TRUE(check("A:SP$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
                      "RememberChanged$ True | "
                      "SubAbility$ B\nSVar:B:DB$ Pump | Defined$ Remembered | NumAtt$ 1\n")
                    .isEmpty());
}

TEST_F(DefinedResolverTest, SelfPumpBuffsTheSourceAndUndoRemovesIt)
{
    startGame();
    Server_Card *pumper = put(players[0], "Test Self Pumper", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], pumper, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(pumper->getPT(), "4/4");
    EXPECT_EQ(game->eotKeywordsOf(players[0]->getPlayerId(), pumper->getId()), QStringList{"Trample"});
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(pumper->getPT(), "2/2");
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

TEST_F(DefinedResolverTest, ValidSelectorPumpsEveryMatchingPermanentOfTheCaster)
{
    startGame();
    Server_Card *lord = put(players[0], "Test Lord", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], lord, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(lord->getPT(), "3/2");
    EXPECT_EQ(mine->getPT(), "3/2");
    EXPECT_EQ(theirs->getPT(), "2/2");
}

TEST_F(DefinedResolverTest, EnchantedPumpsTheHostAndRefusesWhenUnattached)
{
    startGame();
    Server_Card *aura = put(players[0], "Test Pump Aura", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    {
        Server_Card *token = activate(players[0], aura, 0);
        GameEventStorage ges;
        EXPECT_EQ(resolve(players[0], token, ges), Response::RespContextError); // attached to nothing
        EXPECT_EQ(bear->getPT(), "2/2");
        // The harness activates outside a command, so that change lands in the first command's undo entry. Ask
        // again: a refused resolve with nothing else pending must record no undo entry.
        const int entryBefore = game->nextUndoEntryId();
        GameEventStorage againGes;
        EXPECT_EQ(resolve(players[0], token, againGes), Response::RespContextError);
        // #2131 keeps every command in the undo history (the manual plays above included), so an undo here is no
        // longer refused. Pin instead that the refused resolve recorded nothing to undo and left the ability.
        EXPECT_EQ(game->nextUndoEntryId(), entryBefore);
        EXPECT_TRUE(zone(players[0], ZoneNames::STACK)->getCards().contains(token));
    }
    aura->setParentCard(bear);
    Server_Card *token = activate(players[0], aura, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getPT(), "3/3");
}

TEST_F(DefinedResolverTest, SelfChangeZoneMovesTheSourceAndUndoBringsItBack)
{
    startGame();
    Server_Card *bouncer = put(players[0], "Test Self Bouncer", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], bouncer, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(inZone(players[0], ZoneNames::HAND, "Test Self Bouncer"));
    EXPECT_FALSE(inZone(players[0], ZoneNames::TABLE, "Test Self Bouncer"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, "Test Self Bouncer"));
}

TEST_F(DefinedResolverTest, ChangeZoneWithoutDefinedMovesTheSourceAndUndoBringsItBack)
{
    startGame();
    Server_Card *bouncer = put(players[0], "Test Implicit Bouncer", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], bouncer, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(inZone(players[0], ZoneNames::HAND, "Test Implicit Bouncer"));
    EXPECT_FALSE(inZone(players[0], ZoneNames::TABLE, "Test Implicit Bouncer"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, "Test Implicit Bouncer"));
}

TEST_F(DefinedResolverTest, SelfChangeZoneFromTheGraveyardNeedsTheCardThere)
{
    startGame();
    Server_Card *card = put(players[0], "Test Self Grave", ZoneNames::TABLE);
    {
        Server_Card *token = activate(players[0], card, 0);
        GameEventStorage ges;
        EXPECT_EQ(resolve(players[0], token, ges), Response::RespContextError); // still on the battlefield
        EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, "Test Self Grave"));
    }
    Server_Card *inGrave = move(players[0], card, ZoneNames::GRAVE);
    ASSERT_NE(inGrave, nullptr);
}

TEST_F(DefinedResolverTest, ValidGraveyardReturnsEveryMatchingCardAndUndoPutsThemBack)
{
    startGame();
    Server_Card *returner = put(players[0], "Test Grave Returner", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(move(players[0], mine, ZoneNames::GRAVE), nullptr);
    ASSERT_NE(move(players[1], theirs, ZoneNames::GRAVE), nullptr);
    Server_Card *token = activate(players[0], returner, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(inZone(players[0], ZoneNames::HAND, "Test Bear"));
    EXPECT_FALSE(inZone(players[0], ZoneNames::GRAVE, "Test Bear"));
    EXPECT_TRUE(inZone(players[1], ZoneNames::GRAVE, "Test Bear")); // not YouOwn
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Bear"));
    EXPECT_FALSE(inZone(players[0], ZoneNames::HAND, "Test Bear"));
}

// A zone-scoped Valid form reads the zone it names: every matching card of the caster's hand moves, and undo puts
// them back.
TEST_F(DefinedResolverTest, ValidHandChangeZoneMovesTheCastersHandAndUndoPutsItBack)
{
    startGame();
    Server_Card *mover = put(players[0], "Test Hand Mover", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(mine = move(players[0], mine, ZoneNames::HAND), nullptr);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(theirs = move(players[1], theirs, ZoneNames::HAND), nullptr);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    Server_Card *token = activate(players[0], mover, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(zone(players[0], ZoneNames::HAND)->getCards().isEmpty());
    EXPECT_TRUE(inZone(players[1], ZoneNames::HAND, "Test Bear")); // not YouOwn
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

// A plain `Valid <selector>` always names battlefield permanents: the move takes the matching permanent, not a card
// in the zone the move works from, and undo puts it back.
TEST_F(DefinedResolverTest, ValidChangeZoneMovesTheMatchingBattlefieldPermanentAndUndoPutsItBack)
{
    startGame();
    Server_Card *mover = put(players[0], "Test Valid Mover", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Valid Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Valid Bear", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], mover, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(inZone(players[0], ZoneNames::HAND, "Test Valid Bear"));
    EXPECT_TRUE(inZone(players[1], ZoneNames::TABLE, "Test Valid Bear")); // not YouCtrl
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, "Test Valid Bear"));
}

// PutCounter reads the same plain `Valid` set.
TEST_F(DefinedResolverTest, ValidPutCounterCountersEveryMatchingPermanentAndUndo)
{
    startGame();
    Server_Card *counter = put(players[0], "Test Valid Counter", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Valid Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Valid Bear", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], counter, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(mine, "P1P1"), 1);
    EXPECT_EQ(countOf(theirs, "P1P1"), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(countOf(mine, "P1P1"), 0);
}

// COMBAT-SELECTOR-PROPS through a plain `Valid`: blockedBySource names the creature the source blocked.
TEST_F(DefinedResolverTest, ValidBlockedBySourceCountersTheBlockedAttackerOnly)
{
    startGame();
    Server_Card *blocker = put(players[1], "Test Block Counter", ZoneNames::TABLE);
    Server_Card *attacker = put(players[0], "Test Valid Bear", ZoneNames::TABLE);
    Server_Card *other = put(players[0], "Test Bear", ZoneNames::TABLE);
    CombatAttack attack;
    attack.attackerPlayerId = players[0]->getPlayerId();
    attack.attackerCardId = attacker->getId();
    attack.defenderPlayerId = players[1]->getPlayerId();
    attack.blockers.append(qMakePair(players[1]->getPlayerId(), blocker->getId()));
    attack.blocked = true;
    game->getCombat().setAttack(attack);
    game->getCombat().setBlockersConfirmed(true);
    Server_Card *token = activate(players[1], blocker, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[1], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(countOf(attacker, "P1P1"), 1);
    EXPECT_EQ(countOf(other, "P1P1"), 0);
}

// ValidExile reads the exile zone and moves out of it; a card in another player's exile stays.
TEST_F(DefinedResolverTest, ValidExileChangeZoneMovesTheCastersExiledCardAndUndoPutsItBack)
{
    startGame();
    Server_Card *mover = put(players[0], "Test Exile Mover", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Valid Bear", ZoneNames::EXILE);
    Server_Card *theirs = put(players[1], "Test Valid Bear", ZoneNames::EXILE);
    Server_Card *token = activate(players[0], mover, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Valid Bear"));
    EXPECT_TRUE(inZone(players[1], ZoneNames::EXILE, "Test Valid Bear")); // not YouOwn
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(inZone(players[0], ZoneNames::EXILE, "Test Valid Bear"));
}

// ValidLibrary reads the caster's library and moves a card out of it.
TEST_F(DefinedResolverTest, ValidLibraryChangeZoneMovesTheCastersLibraryCardAndUndoPutsItBack)
{
    startGame();
    Server_Card *mover = put(players[0], "Test Library Mover", ZoneNames::TABLE);
    const int deckBefore = zone(players[0], ZoneNames::DECK)->getCards().size();
    Server_Card *token = activate(players[0], mover, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore - 1);
    EXPECT_TRUE(inZone(players[0], ZoneNames::HAND, "Test Library Gem"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), deckBefore);
}

// The chosen-card fact is filled for the plain `Valid` scan.
TEST_F(DefinedResolverTest, ValidIsChosenCardMovesTheChosenCard)
{
    startGame();
    Server_Card *chooser = put(players[0], "Test Valid Chooser", ZoneNames::TABLE);
    Server_Card *bear = put(players[0], "Test Valid Bear", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], chooser, 0);
    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    GameEventStorage ask;
    ASSERT_EQ(resolve(players[0], token, ask), Response::RespOk) << refusalOf(ask).toStdString();
    if (game->getPendingResolve()) {
        GameEventStorage done;
        ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, done), Response::RespOk)
            << refusalOf(done).toStdString();
    }
    EXPECT_TRUE(inZone(players[0], ZoneNames::HAND, "Test Valid Bear"));
    EXPECT_FALSE(inZone(players[0], ZoneNames::TABLE, "Test Valid Bear"));
}

// The chosen-card and imprinted-card facts are filled for each scanned card, in whichever zone the form names.
TEST_F(DefinedResolverTest, ValidSelectorsReadTheChosenAndImprintedFacts)
{
    startGame();
    Server_Card *chosen = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *imprinted = put(players[0], "Test Rock", ZoneNames::TABLE);
    ASSERT_TRUE(chosen && imprinted);
    ASSERT_NE(chosen = move(players[0], chosen, ZoneNames::HAND), nullptr);
    ASSERT_NE(imprinted = move(players[0], imprinted, ZoneNames::EXILE), nullptr);
    RememberedCards remembered;
    remembered.chosen = {chosen};
    remembered.chosenProduced = true;
    remembered.imprinted = {imprinted};
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.players = {players[0], players[1], players[2]};
    ctx.remembered = &remembered;
    QList<EffectTarget> out;
    ASSERT_TRUE(
        definedresolver::resolveCards(rules::DefinedSpec::parse("ValidHand Card.ChosenCard"), ctx, ZoneNames::HAND, out)
            .isEmpty());
    ASSERT_EQ(out.size(), 1);
    EXPECT_EQ(out.first().card, chosen);
    out.clear();
    ASSERT_TRUE(definedresolver::resolveCards(rules::DefinedSpec::parse("ValidExile Card.IsImprinted"), ctx,
                                              ZoneNames::EXILE, out)
                    .isEmpty());
    ASSERT_EQ(out.size(), 1);
    EXPECT_EQ(out.first().card, imprinted);
}

// A combined value whose parts are both ValidGraveyard reads each graveyard and moves every match.
TEST_F(DefinedResolverTest, CombinedValidGraveyardMovesBothPlayersCardsAndUndoPutsThemBack)
{
    startGame();
    Server_Card *mover = put(players[0], "Test Combined Mover", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Valid Bear", ZoneNames::GRAVE);
    Server_Card *theirs = put(players[1], "Test Valid Bear", ZoneNames::GRAVE);
    Server_Card *token = activate(players[0], mover, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(inZone(players[0], ZoneNames::HAND, "Test Valid Bear"));
    EXPECT_TRUE(inZone(players[1], ZoneNames::HAND, "Test Valid Bear"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Valid Bear"));
    EXPECT_TRUE(inZone(players[1], ZoneNames::GRAVE, "Test Valid Bear"));
}

// Q7a: a negated selector across zones: only the non-white card in the graveyard is returned, and undo puts it back.
TEST_F(DefinedResolverTest, ValidGraveyardNegatedColorReturnsOnlyTheNonWhiteCardAndUndoPutsItBack)
{
    startGame();
    Server_Card *returner = put(players[0], "Test Color Returner", ZoneNames::TABLE);
    Server_Card *white = put(players[0], "Test White Bear", ZoneNames::TABLE);
    Server_Card *green = put(players[0], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(move(players[0], white, ZoneNames::GRAVE), nullptr);
    ASSERT_NE(move(players[0], green, ZoneNames::GRAVE), nullptr);
    Server_Card *token = activate(players[0], returner, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(inZone(players[0], ZoneNames::HAND, "Test Bear"));
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test White Bear"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Bear"));
    EXPECT_FALSE(inZone(players[0], ZoneNames::HAND, "Test Bear"));
}

// OWNED-BY: the graveyard picker reads the card's owner. `OwnedBy You` takes only the caster's card, and undo puts it
// back.
TEST_F(DefinedResolverTest, ValidGraveyardOwnedByYouTakesOnlyYourCardAndUndoPutsItBack)
{
    startGame();
    Server_Card *returner = put(players[0], "Test Own Returner", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(move(players[0], mine, ZoneNames::GRAVE), nullptr);
    ASSERT_NE(move(players[1], theirs, ZoneNames::GRAVE), nullptr);
    Server_Card *token = activate(players[0], returner, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(inZone(players[0], ZoneNames::HAND, "Test Bear"));
    EXPECT_TRUE(inZone(players[1], ZoneNames::GRAVE, "Test Bear"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Bear"));
    EXPECT_FALSE(inZone(players[0], ZoneNames::HAND, "Test Bear"));
}

// OWNED-BY: `OwnedBy Player.Opponent` takes only the other players' cards.
TEST_F(DefinedResolverTest, ValidGraveyardOwnedByOpponentTakesTheOtherPlayersCard)
{
    startGame();
    Server_Card *returner = put(players[0], "Test Opp Returner", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(move(players[0], mine, ZoneNames::GRAVE), nullptr);
    ASSERT_NE(move(players[1], theirs, ZoneNames::GRAVE), nullptr);
    Server_Card *token = activate(players[0], returner, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(inZone(players[1], ZoneNames::HAND, "Test Bear"));
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Bear"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(inZone(players[1], ZoneNames::GRAVE, "Test Bear"));
}

// OWNED-BY: the negated form takes every card whose owner is not the caster, and an unknown owner would stay
// Unknown (a refusal), never a silent no-match.
TEST_F(DefinedResolverTest, ValidGraveyardNegatedOwnedByTakesTheOtherPlayersCard)
{
    startGame();
    Server_Card *returner = put(players[0], "Test Not Own Returner", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(move(players[0], mine, ZoneNames::GRAVE), nullptr);
    ASSERT_NE(move(players[1], theirs, ZoneNames::GRAVE), nullptr);
    Server_Card *token = activate(players[0], returner, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(inZone(players[1], ZoneNames::HAND, "Test Bear"));
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Bear"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(inZone(players[1], ZoneNames::GRAVE, "Test Bear"));
}

// OWNED-BY: `OwnedBy Player.Chosen` reads the player an earlier ChoosePlayer picked.
TEST_F(DefinedResolverTest, ValidGraveyardOwnedByChosenPlayerReadsTheChoiceAndUndoPutsItBack)
{
    startGame();
    Server_Card *returner = put(players[0], "Test Chosen Own Returner", ZoneNames::TABLE);
    Server_Card *one = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *two = put(players[2], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(move(players[1], one, ZoneNames::GRAVE), nullptr);
    ASSERT_NE(move(players[2], two, ZoneNames::GRAVE), nullptr);
    Server_Card *token = activate(players[0], returner, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const auto &prompt = game->getPendingResolve()->spec;
    int pick = -1;
    for (int i = 0; i < prompt.options.size(); ++i) {
        if (prompt.options[i].playerId == players[1]->getPlayerId()) {
            pick = i;
        }
    }
    ASSERT_GE(pick, 0);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {unsigned(pick)}, done), Response::RespOk);
    EXPECT_TRUE(inZone(players[1], ZoneNames::HAND, "Test Bear"));
    EXPECT_TRUE(inZone(players[2], ZoneNames::GRAVE, "Test Bear"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(inZone(players[1], ZoneNames::GRAVE, "Test Bear"));
}

TEST_F(DefinedResolverTest, SelfDestroyDestroysTheSource)
{
    startGame();
    Server_Card *card = put(players[0], "Test Self Destroyer", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], card, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(inZone(players[0], ZoneNames::GRAVE, "Test Self Destroyer"));
    EXPECT_FALSE(inZone(players[0], ZoneNames::TABLE, "Test Self Destroyer"));
}

TEST_F(DefinedResolverTest, TargetedReadsTheTargetOfTheEarlierLink)
{
    startGame();
    Server_Card *chainer = put(players[0], "Test Chainer", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], chainer, 0);
    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(inZone(players[1], ZoneNames::HAND, "Test Bear"));
    EXPECT_FALSE(inZone(players[1], ZoneNames::TABLE, "Test Bear"));
}

TEST_F(DefinedResolverTest, ACardThatLeavesInAnEarlierLinkIsNotPumpedAfterwards)
{
    startGame();
    Server_Card *rememberer = put(players[0], "Test Rememberer", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], rememberer, 0);
    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], token, ges), Response::RespContextError); // refused as a whole
    EXPECT_TRUE(inZone(players[1], ZoneNames::TABLE, "Test Bear"));
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

// H10a: `Defined$ Targeted` on Draw reads the player an earlier link targeted; undo gives the cards back.
TEST_F(DefinedResolverTest, DrawTargetedDrawsForTheEarlierPlayerTargetAndUndoRestores)
{
    startGame();
    Server_Card *drawer = put(players[0], "Test Player Drawer", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], drawer, 0);
    ASSERT_EQ(arrowAtPlayer(players[0], token, players[1]), Response::RespOk);
    const int handBefore = zone(players[1], ZoneNames::HAND)->getCards().size();
    const int ownHand = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int lifeBefore = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handBefore + 2);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), ownHand);
    EXPECT_EQ(lifeOf(players[1]), lifeBefore + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handBefore);
    EXPECT_EQ(lifeOf(players[1]), lifeBefore);
}

// Q7b: `Defined$ Player.OpponentOf You` names every opponent, never the caster.
TEST_F(DefinedResolverTest, OpponentOfYouDrawsForEveryOpponentAndUndoRestores)
{
    startGame();
    Server_Card *drawer = put(players[0], "Test Opp Drawer", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], drawer, 0);
    const int ownHand = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int handOne = zone(players[1], ZoneNames::HAND)->getCards().size();
    const int handTwo = zone(players[2], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), ownHand);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handOne + 1);
    EXPECT_EQ(zone(players[2], ZoneNames::HAND)->getCards().size(), handTwo + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), handOne);
    EXPECT_EQ(zone(players[2], ZoneNames::HAND)->getCards().size(), handTwo);
}

// Q7b: `Defined$ Player.LostLifeThisTurn` reads the turn history an earlier resolve's life loss updated.
TEST_F(DefinedResolverTest, LostLifeThisTurnDrawsForTheCasterAndUndoRestores)
{
    startGame();
    // The history notes a life loss when its command finishes, so lose life in an earlier resolve.
    Server_Card *loser = put(players[0], "Test Life Loser", ZoneNames::TABLE);
    Server_Card *loserToken = activate(players[0], loser, 0);
    GameEventStorage first;
    ASSERT_EQ(resolve(players[0], loserToken, first), Response::RespOk);
    Server_Card *drawer = put(players[0], "Test Lost Drawer", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], drawer, 0);
    const int lifeBefore = lifeOf(players[0]);
    const int handBefore = zone(players[0], ZoneNames::HAND)->getCards().size();
    const int otherHand = zone(players[1], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(lifeOf(players[0]), lifeBefore - 2);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore + 1);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), otherHand);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(lifeOf(players[0]), lifeBefore);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), handBefore);
}

// H10a: `Defined$ ParentTarget` is the parent link's target player.
TEST_F(DefinedResolverTest, ParentTargetLosesLifeForThePlayerTheParentTargetedAndUndoRestores)
{
    startGame();
    Server_Card *drainer = put(players[0], "Test Parent Drainer", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], drainer, 0);
    ASSERT_EQ(arrowAtPlayer(players[0], token, players[1]), Response::RespOk);
    const int before = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(lifeOf(players[1]), before + 1 - 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before);
}

// H10a: DealDamage `ParentTarget` hurts the parent's target player.
TEST_F(DefinedResolverTest, ParentTargetDamagesThePlayerTheParentTargetedAndUndoRestores)
{
    startGame();
    Server_Card *bolt = put(players[0], "Test Parent Bolt", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], bolt, 0);
    ASSERT_EQ(arrowAtPlayer(players[0], token, players[1]), Response::RespOk);
    const int before = lifeOf(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(lifeOf(players[1]), before + 1 - 3);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before);
}

TEST_F(DefinedResolverTest, ParentTargetDrawsForThePlayerTheParentTargeted)
{
    startGame();
    Server_Card *drawer = put(players[0], "Test Parent Drawer", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], drawer, 0);
    ASSERT_EQ(arrowAtPlayer(players[0], token, players[2]), Response::RespOk);
    const int before = zone(players[2], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(zone(players[2], ZoneNames::HAND)->getCards().size(), before + 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[2], ZoneNames::HAND)->getCards().size(), before);
}

// A parent that targeted a card names no player: the resolve refuses as a whole and changes nothing.
TEST_F(DefinedResolverTest, ParentTargetNamingACardRefusesAndChangesNothing)
{
    startGame();
    Server_Card *drainer = put(players[0], "Test Card Parent Drainer", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], drainer, 0);
    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    const int before = lifeOf(players[1]);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], token, ges), Response::RespOk);
    EXPECT_EQ(lifeOf(players[1]), before);
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

// DR2c: player-valued Targeted / ParentTarget / TargetedController on the shared player APIs.
TEST_F(DefinedResolverTest, ParentTargetMillsThePlayerTheParentTargetedAndUndoRestores)
{
    startGame();
    Server_Card *src = put(players[0], "Test Targeted Miller", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], src, 0);
    ASSERT_EQ(arrowAtPlayer(players[0], token, players[1]), Response::RespOk);
    const int library = zone(players[1], ZoneNames::DECK)->getCards().size();
    const int mine = zone(players[0], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), library - 2);
    EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), mine);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), library);
}

TEST_F(DefinedResolverTest, TargetedControllerMillsTheControllerOfTheTargetedCard)
{
    startGame();
    Server_Card *src = put(players[0], "Test Controller Miller", ZoneNames::TABLE);
    Server_Card *bear = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], src, 0);
    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    const int library = zone(players[2], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(zone(players[2], ZoneNames::DECK)->getCards().size(), library - 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[2], ZoneNames::DECK)->getCards().size(), library);
}

TEST_F(DefinedResolverTest, TargetedPoisonsThePlayerTheParentTargetedAndUndoRestores)
{
    commanderRules = true;
    startGame();
    Server_Card *src = put(players[0], "Test Targeted Poisoner", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], src, 0);
    ASSERT_EQ(arrowAtPlayer(players[0], token, players[1]), Response::RespOk);
    const int id = players[1]->getPoisonCounterId();
    ASSERT_NE(id, -1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(players[1]->getCounters().value(id)->getCount(), 2);
    EXPECT_EQ(players[0]->getCounters().value(players[0]->getPoisonCounterId())->getCount(), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(players[1]->getCounters().value(id)->getCount(), 0);
}

// DR2e: LosesGame names the player an earlier link targeted; only that player is asked to concede.
TEST_F(DefinedResolverTest, TargetedLosesGameAsksOnlyThePlayerTheParentTargeted)
{
    startGame();
    Server_Card *src = put(players[0], "Test Targeted Loser", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], src, 0);
    ASSERT_EQ(arrowAtPlayer(players[0], token, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    int asked = 0;
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext)) {
            ++asked;
            EXPECT_EQ(event.GetExtension(Event_PromptRequest::ext).prompt().responder_player_id(),
                      players[1]->getPlayerId());
        }
    }
    EXPECT_GE(asked, 1);
    EXPECT_FALSE(players[1]->getConceded());
}

static int cluesOf(Server_Player *player)
{
    int n = 0;
    for (const Server_Card *card : player->getZones().value(ZoneNames::TABLE)->getCards()) {
        n += card->getTokenScript() == QLatin1String("c_a_clue_draw") ? 1 : 0;
    }
    return n;
}

TEST_F(DefinedResolverTest, ParentTargetInvestigatesForThePlayerTheParentTargetedAndUndoRestores)
{
    startGame();
    Server_Card *src = put(players[0], "Test Targeted Investigator", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], src, 0);
    ASSERT_EQ(arrowAtPlayer(players[0], token, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(cluesOf(players[1]), 1);
    EXPECT_EQ(cluesOf(players[0]), 0);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(cluesOf(players[1]), 0);
}

TEST_F(DefinedResolverTest, TargetedSeeksFromThePlayerTheParentTargetedAndUndoRestores)
{
    startGame();
    Server_Card *src = put(players[0], "Test Targeted Seeker", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], src, 0);
    ASSERT_EQ(arrowAtPlayer(players[0], token, players[1]), Response::RespOk);
    const int hand = zone(players[1], ZoneNames::HAND)->getCards().size();
    const int library = zone(players[1], ZoneNames::DECK)->getCards().size();
    const int myHand = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand + 1);
    EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), library - 1);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), myHand);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand);
}

TEST_F(DefinedResolverTest, ParentTargetShufflesThePlayerTheParentTargeted)
{
    startGame();
    Server_Card *src = put(players[0], "Test Targeted Shuffler", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], src, 0);
    ASSERT_EQ(arrowAtPlayer(players[0], token, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    // The shuffle keeps the order it replaced (#1830), so the resolve holding it can be undone.
    EXPECT_EQ(undoResolve(players[0]), Response::RespOk);
}

TEST_F(DefinedResolverTest, TargetedSkipsTheTurnOfThePlayerTheParentTargeted)
{
    startGame();
    Server_Card *src = put(players[0], "Test Targeted Skipper", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], src, 0);
    ASSERT_EQ(arrowAtPlayer(players[0], token, players[1]), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
}

// A parent that targeted a card names no player for a player form: each refuses and changes nothing.
TEST_F(DefinedResolverTest, PlayerFormsOnACardParentRefuseAndChangeNothing)
{
    startGame();
    for (const char *name : {"Test Card Miller", "Test Card Investigator"}) {
        Server_Card *src = put(players[0], name, ZoneNames::TABLE);
        Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
        Server_Card *token = activate(players[0], src, 0);
        ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
        const int library = zone(players[1], ZoneNames::DECK)->getCards().size();
        const int mine = zone(players[0], ZoneNames::DECK)->getCards().size();
        GameEventStorage ges;
        EXPECT_NE(resolve(players[0], token, ges), Response::RespOk) << name;
        EXPECT_EQ(zone(players[1], ZoneNames::DECK)->getCards().size(), library) << name;
        EXPECT_EQ(zone(players[0], ZoneNames::DECK)->getCards().size(), mine) << name;
        EXPECT_EQ(cluesOf(players[0]) + cluesOf(players[1]), 0) << name;
    }
}

/// The triggers the watcher @p player controls have offered, on its stack.
static QList<Server_Card *> offersOf(Server_Player *player)
{
    QList<Server_Card *> result;
    for (Server_Card *card : player->getZones().value(ZoneNames::STACK)->getCards()) {
        if (card->isOfferedTrigger()) {
            result.append(card);
        }
    }
    return result;
}

// OWNED-BY: `OwnedBy TriggeredPlayer` reads the offered trigger's event player.
TEST_F(DefinedResolverTest, ValidGraveyardOwnedByTriggeredPlayerReadsTheTrigger)
{
    startGame();
    Server_Card *watcher = put(players[0], "Test Own Watcher", ZoneNames::TABLE);
    Server_Card *mine = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *theirs = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(move(players[0], mine, ZoneNames::GRAVE), nullptr);
    ASSERT_NE(move(players[1], theirs, ZoneNames::GRAVE), nullptr);
    Server_Card *damage = activate(players[0], watcher, 0);
    ASSERT_EQ(arrowAtPlayer(players[0], damage, players[1]), Response::RespOk);
    {
        GameEventStorage hit;
        ASSERT_EQ(resolve(players[0], damage, hit), Response::RespOk) << refusalOf(hit).toStdString();
    }
    ASSERT_EQ(offersOf(players[0]).size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offersOf(players[0]).first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(inZone(players[0], ZoneNames::HAND, "Test Bear"));
    EXPECT_TRUE(inZone(players[1], ZoneNames::GRAVE, "Test Bear"));
}

TEST_F(DefinedResolverTest, FightReadsSelfAndTheTriggeringPermanentAndUndoRestoresBoth)
{
    startGame();
    Server_Card *watcher = put(players[0], "Test Fight Watcher", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(offersOf(players[0]).size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offersOf(players[0]).first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(inZone(players[1], ZoneNames::GRAVE, "Test Bear")); // 3 damage to a 2/2
    EXPECT_EQ(watcher->getDamage(), 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(inZone(players[1], ZoneNames::TABLE, "Test Bear"));
    EXPECT_EQ(watcher->getDamage(), 0);
}

TEST_F(DefinedResolverTest, GainControlTakesTheTriggeringPermanentOnceForADuplicatedForm)
{
    startGame();
    put(players[0], "Test Steal Watcher", ZoneNames::TABLE);
    put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(offersOf(players[0]).size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offersOf(players[0]).first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_TRUE(inZone(players[0], ZoneNames::TABLE, "Test Bear"));
    EXPECT_FALSE(inZone(players[1], ZoneNames::TABLE, "Test Bear"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(inZone(players[1], ZoneNames::TABLE, "Test Bear"));
}

TEST_F(DefinedResolverTest, SetStateTurnsTheTriggeringPermanentAndSelfOver)
{
    startGame();
    Server_Card *watcher = put(players[0], "Test Turn Watcher", ZoneNames::TABLE);
    Server_Card *villager = put(players[1], "Test Villager", ZoneNames::TABLE);
    ASSERT_EQ(offersOf(players[0]).size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], offersOf(players[0]).first(), ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(watcher->getActiveFace(), "Test Turned Watcher");
    EXPECT_EQ(villager->getActiveFace(), "Test Wolf");
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(watcher->getActiveFace(), QString());
    EXPECT_EQ(villager->getActiveFace(), QString());
}

TEST_F(DefinedResolverTest, ATriggeringPermanentThatLeftRefusesTheResolve)
{
    startGame();
    put(players[0], "Test Fight Watcher", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_EQ(offersOf(players[0]).size(), 1);
    move(players[1], bear, ZoneNames::HAND);
    GameEventStorage ges;
    EXPECT_EQ(resolve(players[0], offersOf(players[0]).first(), ges), Response::RespContextError);
    EXPECT_TRUE(inZone(players[1], ZoneNames::HAND, "Test Bear"));
}

TEST_F(DefinedResolverTest, AFormTheServerCannotReadChangesNothing)
{
    startGame();
    Server_Card *card = put(players[0], "Test Trigger Pumper", ZoneNames::TABLE);
    Command_ActivateAbility cmd;
    cmd.set_card_id(card->getId());
    cmd.set_ability_index(0);
    ResponseContainer rc(0);
    GameEventStorage ges;
    // an ability the server cannot read stays manual: no ability token is put on the stack
    players[0]->cmdActivateAbility(cmd, rc, ges);
    EXPECT_EQ(card->getPT(), "2/2");
    EXPECT_TRUE(game->getEotBuffs().isEmpty());
}

} // namespace

// PLAYER-SUBJECTS S1: definedresolver::resolvePlayers on a three-player game.
namespace
{
QList<int> idsOf(const QList<Server_Player *> &list)
{
    QList<int> result;
    for (const Server_Player *p : list) {
        result.append(p->getPlayerId());
    }
    return result;
}
} // namespace

TEST_F(DefinedResolverTest, ResolvePlayersNamesYouEachAndEveryOpponent)
{
    startGame();
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[1];
    ctx.players = {players[0], players[1], players[2]};
    auto run = [&](const char *form) {
        QList<Server_Player *> out;
        EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse(form), ctx, out).isEmpty()) << form;
        return idsOf(out);
    };
    EXPECT_EQ(run("You"), QList<int>{players[1]->getPlayerId()});
    EXPECT_EQ(run("Player").size(), 3);
    EXPECT_EQ(run("Opponent"), (QList<int>{players[0]->getPlayerId(), players[2]->getPlayerId()}));
    EXPECT_EQ(run("Player.Opponent"), run("Opponent"));
}

TEST_F(DefinedResolverTest, ResolvePlayersReadsTheNextOpponentToYourLeftAndTheNonTargetedController)
{
    startGame();
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[1];
    ctx.players = {players[0], players[1], players[2]};
    QList<Server_Player *> out;
    // The turn order passes to the left: the seat after the caster's in player id order.
    EXPECT_TRUE(
        definedresolver::resolvePlayers(rules::PlayerSpec::parse("NextOpponentToYourLeft"), ctx, out).isEmpty());
    EXPECT_EQ(out, (QList<Server_Player *>{players[2]}));
    // Every player but the target's controller (Fractured Identity).
    out.clear();
    ctx.targetedController = players[0];
    EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse("NonTargetedController"), ctx, out).isEmpty());
    EXPECT_EQ(idsOf(out), (QList<int>{players[1]->getPlayerId(), players[2]->getPlayerId()}));
    // A targeted player is its own controller.
    out.clear();
    ctx.targetPlayer = players[2];
    EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse("NonTargetedController"), ctx, out).isEmpty());
    EXPECT_EQ(idsOf(out), (QList<int>{players[0]->getPlayerId(), players[1]->getPlayerId()}));
    // No target at all: a refusal, never a silent no-op.
    ctx.targetPlayer = nullptr;
    ctx.targetedController = nullptr;
    out.clear();
    EXPECT_FALSE(
        definedresolver::resolvePlayers(rules::PlayerSpec::parse("NonTargetedController"), ctx, out).isEmpty());
    EXPECT_TRUE(out.isEmpty());
}

TEST_F(DefinedResolverTest, ResolvePlayersReadsChosenTargetedControllerAndRememberedPlayers)
{
    startGame();
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.players = {players[0], players[1], players[2]};
    QList<Server_Player *> out;
    EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse("ChosenPlayer"), ctx, out).isEmpty());
    EXPECT_TRUE(out.isEmpty()) << "no player chosen yet";
    ctx.chosenPlayer = players[2];
    ctx.targetedController = players[1];
    EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse("ChosenPlayer"), ctx, out).isEmpty());
    EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse("TargetedController"), ctx, out).isEmpty());
    const QString remembered = QStringLiteral("%1:%2").arg(rules::kRememberedPlayer).arg(players[2]->getPlayerId());
    EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse(remembered), ctx, out).isEmpty());
    EXPECT_EQ(idsOf(out),
              (QList<int>{players[2]->getPlayerId(), players[1]->getPlayerId(), players[2]->getPlayerId()}));
}

TEST_F(DefinedResolverTest, ResolvePlayersReadsTargetedOwnerFromTheContext)
{
    startGame();
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.players = {players[0], players[1], players[2]};
    ctx.targetedOwner = players[2];
    QList<Server_Player *> out;
    EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse("TargetedOwner"), ctx, out).isEmpty());
    EXPECT_EQ(out, (QList<Server_Player *>{players[2]}));
}

// R6a: OriginalHostController is the controller of the card a granted ability was printed on, else of the
// ability's own source. Nobody to name is a refusal, never a silent no-op.
TEST_F(DefinedResolverTest, ResolvePlayersReadsTheOriginalHostController)
{
    startGame();
    Server_Card *grantor = put(players[2], "Test Bear", ZoneNames::TABLE);
    Server_Card *token = put(players[1], "Test Bear", ZoneNames::STACK);
    token->setOriginalHost(grantor);
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[1];
    ctx.players = {players[0], players[1], players[2]};
    ctx.spell = token;
    QList<Server_Player *> out;
    EXPECT_TRUE(
        definedresolver::resolvePlayers(rules::PlayerSpec::parse("OriginalHostController"), ctx, out).isEmpty());
    EXPECT_EQ(out, (QList<Server_Player *>{players[2]}));
    // No grantor: the permanent the ability was activated from is read instead.
    out.clear();
    token->setOriginalHost(nullptr);
    ctx.sourcePermanent = grantor;
    EXPECT_TRUE(
        definedresolver::resolvePlayers(rules::PlayerSpec::parse("OriginalHostController"), ctx, out).isEmpty());
    EXPECT_EQ(out, (QList<Server_Player *>{players[2]}));
    // Neither: refused, and nothing named.
    out.clear();
    ctx.sourcePermanent = nullptr;
    EXPECT_FALSE(
        definedresolver::resolvePlayers(rules::PlayerSpec::parse("OriginalHostController"), ctx, out).isEmpty());
    EXPECT_TRUE(out.isEmpty());
}

TEST_F(DefinedResolverTest, ResolvePlayersReadsTheActivePlayerAndRefusesAnUnknownForm)
{
    startGame();
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.players = {players[0], players[1], players[2]};
    game->setActivePlayer(players[1]->getPlayerId());
    for (const char *form : {"Player.Active", "Player.ActivePlayer"}) {
        QList<Server_Player *> out;
        EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse(form), ctx, out).isEmpty()) << form;
        EXPECT_EQ(out, (QList<Server_Player *>{players[1]})) << form;
    }
    for (const char *form : {"TargetedOwnerX", "Targeted & You", "Teammate", "Player.Bogus"}) {
        QList<Server_Player *> out;
        const QString reason = definedresolver::resolvePlayers(rules::PlayerSpec::parse(form), ctx, out);
        EXPECT_TRUE(reason.contains(QString(form))) << form;
        EXPECT_TRUE(out.isEmpty()) << form;
    }
}

TEST_F(DefinedResolverTest, ResolvePlayersNamesTheActivePlayer)
{
    // #2511: Player.Active is the player whose turn it is.
    startGame();
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.players = {players[0], players[1], players[2]};
    for (int active = 0; active < 3; ++active) {
        game->setActivePlayer(players[active]->getPlayerId());
        QList<Server_Player *> out;
        EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse("Player.Active"), ctx, out).isEmpty());
        EXPECT_EQ(out, (QList<Server_Player *>{players[active]})) << active;
    }
}

// PLAYER-SUBJECTS S2: each Triggered* player name reads its own record field.
TEST_F(DefinedResolverTest, ResolvePlayersReadsEachTriggeredNameFromItsOwnRecordField)
{
    startGame();
    Server_Card *offer = put(players[0], "Test Bear", ZoneNames::TABLE);
    TriggerEventRecord record;
    record.player = players[0]->getPlayerId();
    record.activator = players[1]->getPlayerId();
    record.cardController = players[2]->getPlayerId();
    record.owner = players[1]->getPlayerId();
    record.defendingPlayer = players[2]->getPlayerId();
    record.attackerController = players[0]->getPlayerId();
    record.damagedPlayer = players[1]->getPlayerId();
    offer->setOfferedEvent(record);
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.spell = offer;
    ctx.players = {players[0], players[1], players[2]};
    auto run = [&](const char *form) {
        QList<Server_Player *> out;
        EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse(form), ctx, out).isEmpty()) << form;
        return idsOf(out);
    };
    EXPECT_EQ(run("TriggeredPlayer"), QList<int>{players[0]->getPlayerId()});
    EXPECT_EQ(run("TriggeredActivator"), QList<int>{players[1]->getPlayerId()});
    EXPECT_EQ(run("TriggeredCardController"), QList<int>{players[2]->getPlayerId()});
    EXPECT_EQ(run("TriggeredCardOwner"), QList<int>{players[1]->getPlayerId()});
    EXPECT_EQ(run("TriggeredDefendingPlayer"), QList<int>{players[2]->getPlayerId()});
    EXPECT_EQ(run("TriggeredAttackerController"), QList<int>{players[0]->getPlayerId()});
    EXPECT_EQ(run("TriggeredTarget"), QList<int>{players[1]->getPlayerId()});
    // A mode that leaves a field unset names nobody (never "every opponent").
    offer->setOfferedEvent(TriggerEventRecord());
    EXPECT_TRUE(run("TriggeredActivator").isEmpty());
    EXPECT_TRUE(run("TriggeredTarget").isEmpty());
}

// T5-DEFPLAYER-TRIGGERED: the grouped player words and the target controller, read from the same record.
TEST_F(DefinedResolverTest, ResolvePlayersReadsTheGroupedTriggeredNames)
{
    startGame();
    Server_Card *offer = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *victim = put(players[1], "Test Bear", ZoneNames::TABLE);
    TriggerEventRecord record;
    record.cardController = players[1]->getPlayerId();
    record.owner = players[1]->getPlayerId();
    record.defendingPlayer = players[2]->getPlayerId();
    record.attackerController = players[0]->getPlayerId();
    record.attacker = offer;
    record.attackerZoneChanges = offer->getZoneChanges();
    record.damagedPlayer = -1;
    record.damagedCard = victim;
    record.damagedCardZoneChanges = victim->getZoneChanges();
    offer->setOfferedEvent(record);
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.spell = offer;
    ctx.players = {players[0], players[1], players[2]};
    auto run = [&](const char *form) {
        QList<Server_Player *> out;
        EXPECT_TRUE(definedresolver::resolvePlayers(rules::PlayerSpec::parse(form), ctx, out).isEmpty()) << form;
        return idsOf(out);
    };
    // The controller of the damaged permanent, not of the damage's source.
    EXPECT_EQ(run("TriggeredTargetController"), QList<int>{players[1]->getPlayerId()});
    // Every opponent of the triggering card's controller, and every player but it.
    const QList<int> notTheController{players[0]->getPlayerId(), players[2]->getPlayerId()};
    EXPECT_EQ(run("TriggeredCardOpponent"), notTheController);
    EXPECT_EQ(run("NonTriggeredCardController"), notTheController);
    EXPECT_EQ(run("NonTriggeredCardOwner"), notTheController);
    // The owner of the attacking creature, the defender, and both parts of `A & You`.
    EXPECT_EQ(run("TriggeredAttackerOwner"), QList<int>{players[0]->getPlayerId()});
    EXPECT_EQ(run("TriggeredDefender"), QList<int>{players[2]->getPlayerId()});
    EXPECT_EQ(run("You & TriggeredDefender"), (QList<int>{players[0]->getPlayerId(), players[2]->getPlayerId()}));
}

TEST(DefinedSpecSupport, TriggeredPlayerNamesAreGatedByTheFieldsTheModeFills)
{
    using rules::TriggerSpec;
    auto ok = [](const char *form, TriggerSpec::Event event) {
        const QString line = QStringLiteral("DB$ DealDamage | Defined$ %1 | NumDmg$ 1").arg(form);
        return rules::checkAbilityLink(rules::ScriptAbility::parse(line), false, nullptr, rules::triggerScopeFor(event),
                                       false)
            .isEmpty();
    };
    EXPECT_TRUE(ok("TriggeredActivator", TriggerSpec::Event::SpellCast));
    EXPECT_TRUE(ok("TriggeredActivator", TriggerSpec::Event::TapsForMana));
    EXPECT_FALSE(ok("TriggeredActivator", TriggerSpec::Event::Attacks));
    EXPECT_TRUE(ok("TriggeredDefendingPlayer", TriggerSpec::Event::Attacks));
    EXPECT_FALSE(ok("TriggeredDefendingPlayer", TriggerSpec::Event::Blocks));
    EXPECT_TRUE(ok("TriggeredAttackerController", TriggerSpec::Event::Blocks));
    EXPECT_FALSE(ok("TriggeredAttackerController", TriggerSpec::Event::Drawn));
    EXPECT_TRUE(ok("TriggeredTarget", TriggerSpec::Event::DamageDone));
    EXPECT_FALSE(ok("TriggeredTarget", TriggerSpec::Event::Drawn));
    EXPECT_TRUE(ok("TriggeredPlayer", TriggerSpec::Event::Drawn));
    EXPECT_FALSE(ok("TriggeredPlayer", TriggerSpec::Event::SpellCast));
    EXPECT_TRUE(ok("TriggeredPlayer", TriggerSpec::Event::Phase));
    EXPECT_FALSE(ok("TriggeredActivator", TriggerSpec::Event::Phase));
}

// DISCARD-TRIGGERED: as a player, TriggeredTarget names only a damaged player, so a trigger whose ValidTarget$ also
// takes permanents (or names none) stays manual for a player-only API (LoseLife). DealDamage can also name the damaged
// permanent. DamageDealtOnce (one offer for everything a source hit) stays manual for both.
TEST(DefinedSpecSupport, TriggeredTargetNeedsAPlayerOnlyDamageTarget)
{
    auto okFor = [](const char *effect, const char *trigger) {
        const auto scope = rules::triggerScopeFor(rules::ScriptAbility::parse(QString::fromLatin1(trigger)));
        const auto link = rules::ScriptAbility::parse(QString::fromLatin1(effect));
        return rules::checkAbilityLink(link, false, nullptr, scope, false).isEmpty();
    };
    auto ok = [&okFor](const char *trigger) {
        return okFor("DB$ LoseLife | Defined$ TriggeredTarget | LifeAmount$ 1", trigger);
    };
    auto damageOk = [&okFor](const char *trigger) {
        return okFor("DB$ DealDamage | Defined$ TriggeredTarget | NumDmg$ 1", trigger);
    };
    EXPECT_TRUE(ok("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | Execute$ T"));
    EXPECT_TRUE(ok("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Opponent | Execute$ T"));
    EXPECT_TRUE(ok("Mode$ DamageDoneOnce | ValidSource$ Card.Self | ValidTarget$ Player | Execute$ T"));
    EXPECT_FALSE(ok("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player,Permanent | Execute$ T"));
    EXPECT_FALSE(ok("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Creature | Execute$ T"));
    EXPECT_FALSE(ok("Mode$ DamageDone | ValidSource$ Card.Self | Execute$ T"));
    EXPECT_FALSE(ok("Mode$ DamageDealtOnce | ValidSource$ Card.Self | ValidTarget$ Player | Execute$ T"));
    EXPECT_TRUE(damageOk("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | Execute$ T"));
    EXPECT_TRUE(damageOk("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player,Permanent | Execute$ T"));
    EXPECT_TRUE(damageOk("Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Creature | Execute$ T"));
    EXPECT_TRUE(damageOk("Mode$ DamageDone | ValidSource$ Card.Self | Execute$ T"));
    EXPECT_FALSE(damageOk("Mode$ DamageDealtOnce | ValidSource$ Card.Self | ValidTarget$ Player | Execute$ T"));
}

// H10b DRAW-UPTO: the drawer picks 0..NumCards; the pick is the draw, and one undo puts the cards back.
TEST_F(DefinedResolverTest, DrawUptoDrawsTheNumberTheDrawerPicksAndUndoRestores)
{
    startGame();
    Server_Card *drawer = put(players[0], "Test Upto Drawer", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], drawer, 0);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    const QList<int> libraryBefore = library(players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.options.size(), 4); // 0 .. 3
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {2}, done), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand + 2);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
    EXPECT_EQ(library(players[0]), libraryBefore);
}

TEST_F(DefinedResolverTest, DrawUptoZeroDrawsNothing)
{
    startGame();
    Server_Card *drawer = put(players[0], "Test Upto Drawer", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], drawer, 0);
    const int hand = zone(players[0], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, done), Response::RespOk);
    EXPECT_EQ(zone(players[0], ZoneNames::HAND)->getCards().size(), hand);
}

// Each other player is asked in turn, and answers for their own draw.
TEST_F(DefinedResolverTest, DrawUptoAsksEachOtherPlayerForTheirOwnDraw)
{
    startGame();
    Server_Card *drawer = put(players[0], "Test Upto Opp Drawer", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], drawer, 0);
    const int hand1 = zone(players[1], ZoneNames::HAND)->getCards().size();
    const int hand2 = zone(players[2], ZoneNames::HAND)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.responderId, players[1]->getPlayerId());
    GameEventStorage first;
    ASSERT_EQ(answer(players[1], game->getPendingResolve()->promptId, {2}, first), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.responderId, players[2]->getPlayerId());
    GameEventStorage second;
    ASSERT_EQ(answer(players[2], game->getPendingResolve()->promptId, {1}, second), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand1 + 2);
    EXPECT_EQ(zone(players[2], ZoneNames::HAND)->getCards().size(), hand2 + 1);
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), hand1);
    EXPECT_EQ(zone(players[2], ZoneNames::HAND)->getCards().size(), hand2);
}

// Q7d: the cross-API Defined$ sweep. The parser unifies the aliases and keeps ParentTarget's parent semantics.
TEST(DefinedSpecSweep, ParseUnifiesTheAliasesAndKeepsParentTargetDistinct)
{
    using rules::DefinedSpec;
    EXPECT_EQ(DefinedSpec::parse("ThisTargetedCard").kind, DefinedSpec::Targeted);
    EXPECT_EQ(DefinedSpec::parse("ParentTarget").kind, DefinedSpec::Targeted);
    EXPECT_TRUE(DefinedSpec::parse("ParentTarget").usesParentTarget());
    EXPECT_FALSE(DefinedSpec::parse("Targeted").usesParentTarget());
    EXPECT_EQ(DefinedSpec::parse("EffectSource").kind, DefinedSpec::Self);
    EXPECT_TRUE(DefinedSpec::parse("EffectSource").effectSource);
    EXPECT_FALSE(DefinedSpec::parse("Self").effectSource);
    EXPECT_EQ(DefinedSpec::parse("RememberedCard").kind, DefinedSpec::Remembered);
    const DefinedSpec filtered = DefinedSpec::parse("Remembered.Creature");
    EXPECT_EQ(filtered.kind, DefinedSpec::Remembered);
    EXPECT_EQ(filtered.selector.source, QStringLiteral("Creature"));
    EXPECT_TRUE(filtered.isSupported());
    EXPECT_EQ(DefinedSpec::parse("Sacrificed").kind, DefinedSpec::Sacrificed);
    EXPECT_EQ(DefinedSpec::parse("TriggeredCards").kind, DefinedSpec::TriggeredCards);
    EXPECT_TRUE(DefinedSpec::parse("TriggeredCards").usesTriggeredCards());
}

// ParentTarget names the parent link's target; ThisTargetedCard names this link's own.
TEST_F(DefinedResolverTest, ParentTargetReadsTheParentsTargetAndThisTargetedCardTheLinksOwn)
{
    startGame();
    Server_Card *parentCard = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *ownCard = put(players[2], "Test Bear", ZoneNames::TABLE);
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.players = {players[0], players[1], players[2]};
    ctx.targets = {{nullptr, ownCard, players[2]}};
    ctx.parentTargets = {{nullptr, parentCard, players[1]}};
    auto run = [&](const char *form) {
        QList<EffectTarget> out;
        EXPECT_TRUE(
            definedresolver::resolveCards(rules::DefinedSpec::parse(form), ctx, ZoneNames::TABLE, out).isEmpty())
            << form;
        return out;
    };
    const QList<EffectTarget> parent = run("ParentTarget");
    ASSERT_EQ(parent.size(), 1);
    EXPECT_EQ(parent.first().card, parentCard);
    const QList<EffectTarget> own = run("Targeted");
    ASSERT_EQ(own.size(), 1);
    EXPECT_EQ(own.first().card, ownCard);
    const QList<EffectTarget> thisCard = run("ThisTargetedCard");
    ASSERT_EQ(thisCard.size(), 1);
    EXPECT_EQ(thisCard.first().card, ownCard);
}

TEST_F(DefinedResolverTest, EffectSourceNamesTheSourceAndRefusesWithoutOne)
{
    startGame();
    Server_Card *source = put(players[0], "Test Bear", ZoneNames::TABLE);
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.players = {players[0], players[1], players[2]};
    ctx.sourcePermanent = source;
    QList<EffectTarget> out;
    ASSERT_TRUE(
        definedresolver::resolveCards(rules::DefinedSpec::parse("EffectSource"), ctx, ZoneNames::TABLE, out).isEmpty());
    ASSERT_EQ(out.size(), 1);
    EXPECT_EQ(out.first().card, source);
    ctx.sourcePermanent = nullptr;
    out.clear();
    EXPECT_FALSE(
        definedresolver::resolveCards(rules::DefinedSpec::parse("EffectSource"), ctx, ZoneNames::TABLE, out).isEmpty());
    EXPECT_TRUE(out.isEmpty());
}

// t8-390: `OriginalHost.inZoneBattlefield` names the host while it is on the battlefield, and nothing once it left.
TEST_F(DefinedResolverTest, OriginalHostInZoneBattlefieldIsEmptyOnceTheHostLeft)
{
    startGame();
    Server_Card *host = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *token = put(players[0], "Test Bear", ZoneNames::STACK);
    token->setOriginalHost(host);
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.players = {players[0], players[1], players[2]};
    ctx.spell = token;
    const rules::DefinedSpec spec = rules::DefinedSpec::parse("OriginalHost.inZoneBattlefield");
    QList<EffectTarget> out;
    ASSERT_TRUE(definedresolver::resolveCards(spec, ctx, ZoneNames::TABLE, out).isEmpty());
    ASSERT_EQ(out.size(), 1);
    EXPECT_EQ(out.first().card, host);

    // The host moves to the graveyard: the filter now fails, so nothing is named and nothing is refused.
    Server_Card *gone = put(players[0], "Test Bear", ZoneNames::GRAVE);
    token->setOriginalHost(gone);
    out.clear();
    EXPECT_TRUE(definedresolver::resolveCards(spec, ctx, ZoneNames::TABLE, out).isEmpty());
    EXPECT_TRUE(out.isEmpty());
}

TEST_F(DefinedResolverTest, AFilteredRememberedKeepsOnlyTheMatchingCards)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *rock = put(players[0], "Test Rock", ZoneNames::TABLE);
    RememberedCards remembered;
    remembered.produced = true;
    remembered.cards = {bear, rock};
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.players = {players[0], players[1], players[2]};
    ctx.remembered = &remembered;
    QList<EffectTarget> out;
    ASSERT_TRUE(
        definedresolver::resolveCards(rules::DefinedSpec::parse("Remembered.Creature"), ctx, ZoneNames::TABLE, out)
            .isEmpty());
    ASSERT_EQ(out.size(), 1);
    EXPECT_EQ(out.first().card, bear);
    out.clear();
    ASSERT_TRUE(
        definedresolver::resolveCards(rules::DefinedSpec::parse("Remembered"), ctx, ZoneNames::TABLE, out).isEmpty());
    EXPECT_EQ(out.size(), 2);
}

TEST_F(DefinedResolverTest, SacrificedReadsTheRememberedOrPaidSacrifice)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear", ZoneNames::TABLE);
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.players = {players[0], players[1], players[2]};
    QList<EffectTarget> out;
    EXPECT_FALSE(
        definedresolver::resolveCards(rules::DefinedSpec::parse("Sacrificed"), ctx, ZoneNames::TABLE, out).isEmpty());
    EXPECT_TRUE(out.isEmpty());
    RememberedCards remembered;
    remembered.produced = true;
    remembered.cards = {bear};
    ctx.remembered = &remembered;
    ASSERT_TRUE(
        definedresolver::resolveCards(rules::DefinedSpec::parse("Sacrificed"), ctx, ZoneNames::TABLE, out).isEmpty());
    ASSERT_EQ(out.size(), 1);
    EXPECT_EQ(out.first().card, bear);
    // A cost's sacrificed objects come first, as the same object.
    out.clear();
    ctx.remembered = nullptr;
    Server_Card *offer = put(players[0], "Test Bear", ZoneNames::STACK);
    offer->setPaidCards(std::nullopt, std::nullopt, {recordObject(bear)});
    ctx.spell = offer;
    ASSERT_TRUE(
        definedresolver::resolveCards(rules::DefinedSpec::parse("Sacrificed"), ctx, ZoneNames::TABLE, out).isEmpty());
    ASSERT_EQ(out.size(), 1);
    EXPECT_EQ(out.first().card, bear);
}

TEST_F(DefinedResolverTest, TriggeredCardsReadsTheBatchOfTheOffer)
{
    startGame();
    Server_Card *first = put(players[0], "Test Bear", ZoneNames::TABLE);
    Server_Card *second = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *offer = put(players[0], "Test Bear", ZoneNames::STACK);
    TriggerEventRecord record;
    record.batch.append(first);
    record.batchZoneChanges.append(first->getZoneChanges());
    record.batch.append(second);
    record.batchZoneChanges.append(second->getZoneChanges());
    offer->setOfferedEvent(record);
    EffectPlanContext ctx;
    ctx.game = game;
    ctx.caster = players[0];
    ctx.library = &server.library;
    ctx.players = {players[0], players[1], players[2]};
    ctx.spell = offer;
    QList<EffectTarget> out;
    // A spell on the stack has no event to read.
    EXPECT_FALSE(definedresolver::resolveCards(rules::DefinedSpec::parse("TriggeredCards"), ctx, ZoneNames::TABLE, out)
                     .isEmpty());
    EXPECT_TRUE(out.isEmpty());
    offer->setOfferedTrigger(0, first);
    ASSERT_TRUE(definedresolver::resolveCards(rules::DefinedSpec::parse("TriggeredCards"), ctx, ZoneNames::TABLE, out)
                    .isEmpty());
    ASSERT_EQ(out.size(), 2);
    EXPECT_EQ(out[0].card, first);
    EXPECT_EQ(out[1].card, second);
}

TEST_F(DefinedResolverTest, EffectSourcePumpsTheSource)
{
    startGame();
    Server_Card *pumper = put(players[0], "Test Effect Source Pumper", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], pumper, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(pumper->getPT(), "3/2");
}

TEST_F(DefinedResolverTest, ThisTargetedCardPumpsTheEarlierTarget)
{
    startGame();
    Server_Card *pumper = put(players[0], "Test This Pumper", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], pumper, 0);
    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getPT(), "5/2");
}

TEST_F(DefinedResolverTest, ParentTargetPumpsTheEarlierTarget)
{
    startGame();
    Server_Card *pumper = put(players[0], "Test Parent Pumper", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], pumper, 0);
    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getPT(), "5/2");
}

// T5a target interplay: `Targeted.<selector>` / `ParentTarget.<selector>` keep only the matching target cards.
TEST_F(DefinedResolverTest, FilteredTargetsKeepOnlyTheMatchingCards)
{
    startGame();
    Server_Card *pumper = put(players[0], "Test Filter Pumper", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *token = activate(players[0], pumper, 0);
    ASSERT_EQ(arrow(players[0], token, bear), Response::RespOk);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    EXPECT_EQ(bear->getPT(), "4/2");

    Server_Card *rockPumper = put(players[0], "Test Rock Filter Pumper", ZoneNames::TABLE);
    Server_Card *other = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *rockToken = activate(players[0], rockPumper, 0);
    ASSERT_EQ(arrow(players[0], rockToken, other), Response::RespOk);
    GameEventStorage filtered;
    ASSERT_EQ(resolve(players[0], rockToken, filtered), Response::RespOk) << refusalOf(filtered).toStdString();
    EXPECT_EQ(other->getPT(), "2/2") << "the artifact filter drops the bear";

    Server_Card *parentPumper = put(players[0], "Test Parent Filter Pumper", ZoneNames::TABLE);
    Server_Card *third = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *parentToken = activate(players[0], parentPumper, 0);
    ASSERT_EQ(arrow(players[0], parentToken, third), Response::RespOk);
    GameEventStorage parent;
    ASSERT_EQ(resolve(players[0], parentToken, parent), Response::RespOk) << refusalOf(parent).toStdString();
    EXPECT_EQ(third->getPT(), "4/2") << "the filtered ParentTarget keeps the matching parent target";
}

TEST_F(DefinedResolverTest, DealDamageReadsTheChosenCardAndUndoRestores)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Chosen Bolt", ZoneNames::STACK);
    ASSERT_TRUE(bear && spell);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ask;
    ASSERT_EQ(resolve(players[0], spell, ask), Response::RespOk) << refusalOf(ask).toStdString();
    if (game->getPendingResolve()) {
        GameEventStorage done;
        ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, done), Response::RespOk)
            << refusalOf(done).toStdString();
    }
    EXPECT_TRUE(inZone(players[1], ZoneNames::GRAVE, "Test Bear"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(inZone(players[1], ZoneNames::TABLE, "Test Bear"));
}

TEST_F(DefinedResolverTest, SacrificeAllReadsTheChosenCardAndUndoRestores)
{
    startGame();
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    Server_Card *spell = put(players[0], "Test Chosen Sacrificer", ZoneNames::STACK);
    ASSERT_TRUE(bear && spell);
    ASSERT_EQ(arrow(players[0], spell, bear), Response::RespOk);
    GameEventStorage ask;
    ASSERT_EQ(resolve(players[0], spell, ask), Response::RespOk) << refusalOf(ask).toStdString();
    if (game->getPendingResolve()) {
        GameEventStorage done;
        ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {0}, done), Response::RespOk)
            << refusalOf(done).toStdString();
    }
    EXPECT_TRUE(inZone(players[1], ZoneNames::GRAVE, "Test Bear"));
    ASSERT_EQ(undoResolve(players[0]), Response::RespOk);
    EXPECT_TRUE(inZone(players[1], ZoneNames::TABLE, "Test Bear"));
}

// PLAYER-PROPERTY-GAME (#2526): `Player.!CardOwner` on a stolen permanent's activated ability excludes the owner,
// not the player who controls (and activated) it.
TEST_F(DefinedResolverTest, PlayerTargetNotCardOwnerExcludesTheOwnerNotTheController)
{
    startGame();
    Server_Card *crown = put(players[0], "Test Crown", ZoneNames::TABLE);
    ASSERT_NE(crown, nullptr);
    steal(players[0], crown, players[1]); // B controls it; "Owner: A" is left in its annotation
    ASSERT_TRUE(crown->getAnnotation().startsWith("Owner: A"));
    Server_Card *token = activate(players[1], crown, 0);
    ASSERT_NE(token, nullptr);
    Response_ValidTargets r;
    ASSERT_EQ(query(players[1], token, r), Response::RespOk);
    ASSERT_EQ(r.status(), Response_ValidTargets::OK) << r.reason();
    EXPECT_FALSE(hasPlayer(r, players[0])) << "the owner is not a legal target";
    EXPECT_TRUE(hasPlayer(r, players[1])) << "the controller, who is not the owner, is";
    EXPECT_TRUE(hasPlayer(r, players[2]));
    EXPECT_EQ(r.legal_player_ids_size(), 2);
}

// PLAYER-PROPERTY-GAME (#2526): `Player.!EnchantedBy` excludes only the player the source Aura enchants, even when
// another player's Aura enchants someone else.
TEST_F(DefinedResolverTest, PlayerTargetNotEnchantedByExcludesOnlyTheSourceCursesPlayer)
{
    startGame(4);
    Server_Card *mine = put(players[0], "Test Surveillance", ZoneNames::TABLE);
    Server_Card *theirs = put(players[3], "Test Surveillance", ZoneNames::TABLE);
    ASSERT_NE(mine, nullptr);
    ASSERT_NE(theirs, nullptr);
    mine->setEnchantedPlayerId(players[1]->getPlayerId());   // A's Curse enchants B
    theirs->setEnchantedPlayerId(players[2]->getPlayerId()); // D's Curse enchants C
    nextTurn(players[0]);                                    // B's turn
    phase(players[1], 1);                                    // B's upkeep
    Server_Card *trigger = offeredTrigger(players[0]);
    ASSERT_NE(trigger, nullptr);
    Response_ValidTargets r;
    ASSERT_EQ(query(players[0], trigger, r), Response::RespOk);
    ASSERT_EQ(r.status(), Response_ValidTargets::OK) << r.reason();
    EXPECT_FALSE(hasPlayer(r, players[1])) << "the player this Aura enchants is excluded";
    EXPECT_TRUE(hasPlayer(r, players[2])) << "another Aura enchanting C does not exclude C";
    EXPECT_TRUE(hasPlayer(r, players[0]));
    EXPECT_TRUE(hasPlayer(r, players[3]));
}

// PLAYER-PROPERTY-GAME (#2526): the negated `EnchantedPlayer` branch of resolvePlayers: a ChoosePlayer list of
// `Player.Opponent+!EnchantedBy` never offers the player the source Aura enchants.
TEST_F(DefinedResolverTest, ChoosePlayerNeverOffersTheEnchantedPlayer)
{
    startGame(4);
    Server_Card *hex = put(players[0], "Test Hex", ZoneNames::TABLE);
    ASSERT_NE(hex, nullptr);
    hex->setEnchantedPlayerId(players[1]->getPlayerId());
    Server_Card *token = activate(players[0], hex, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], token, ges), Response::RespOk) << refusalOf(ges).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    const auto &prompt = game->getPendingResolve()->spec;
    ASSERT_EQ(prompt.options.size(), 2) << "the caster's opponents but the enchanted player";
    int pick = -1;
    for (int i = 0; i < prompt.options.size(); ++i) {
        EXPECT_NE(prompt.options[i].playerId, players[1]->getPlayerId()) << "the enchanted player is never offered";
        if (prompt.options[i].playerId == players[2]->getPlayerId()) {
            pick = i;
        }
    }
    ASSERT_GE(pick, 0);
    const int drawnBefore = zone(players[2], ZoneNames::HAND)->getCards().size();
    const int enchantedBefore = zone(players[1], ZoneNames::HAND)->getCards().size();
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], game->getPendingResolve()->promptId, {unsigned(pick)}, done), Response::RespOk);
    EXPECT_EQ(zone(players[2], ZoneNames::HAND)->getCards().size(), drawnBefore + 1);
    EXPECT_EQ(zone(players[1], ZoneNames::HAND)->getCards().size(), enchantedBefore);
}

// PLAYER-PROPERTY-GAME (#2526): `Creature.ControllerControlsIsland` reads controllerPermanentCounts; a controller
// with no Island is a No, never an Unknown.
TEST_F(DefinedResolverTest, CreatureTargetControllerControlsIslandIsNoWithoutAnIsland)
{
    startGame();
    Server_Card *seasinger = put(players[0], "Test Seasinger", ZoneNames::TABLE);
    Server_Card *bear = put(players[1], "Test Bear", ZoneNames::TABLE);
    ASSERT_NE(seasinger, nullptr);
    ASSERT_NE(bear, nullptr);
    Server_Card *token = activate(players[0], seasinger, 0);
    ASSERT_NE(token, nullptr);
    Response_ValidTargets none;
    ASSERT_EQ(query(players[0], token, none), Response::RespOk);
    ASSERT_EQ(none.status(), Response_ValidTargets::OK) << none.reason();
    EXPECT_FALSE(hasCard(none.legal_cards(), players[1], bear));
    EXPECT_FALSE(hasCard(none.unknown_cards(), players[1], bear)) << "no Island is a No, not Unknown";
    ASSERT_NE(put(players[1], "Test Island", ZoneNames::TABLE), nullptr);
    Response_ValidTargets withIsland;
    ASSERT_EQ(query(players[0], token, withIsland), Response::RespOk);
    ASSERT_EQ(withIsland.status(), Response_ValidTargets::OK) << withIsland.reason();
    EXPECT_TRUE(hasCard(withIsland.legal_cards(), players[1], bear));
}
