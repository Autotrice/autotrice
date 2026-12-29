/** @file repeat_each_test.cpp
 *  @brief Tests for REPEAT-EACH: a RepeatEach over players runs its sub-ability chain once per player with that
 *         player standing in for Player.IsRemembered / Remembered, and PlayerCountRemembered amounts read that player.
 *         Scripts are made-up cards in Forge syntax.
 *  @ingroup Tests
 */

#include "game/game_config.h"
#include "game/server_card.h"
#include "game/server_cardzone.h"
#include "game/server_counter.h"
#include "game/server_game.h"
#include "game/server_gap_recorder.h"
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
#include <libcockatrice/deck_list/deck_list.h>
#include <libcockatrice/protocol/pb/command_activate_ability.pb.h>
#include <libcockatrice/protocol/pb/command_create_arrow.pb.h>
#include <libcockatrice/protocol/pb/command_deck_select.pb.h>
#include <libcockatrice/protocol/pb/command_move_card.pb.h>
#include <libcockatrice/protocol/pb/command_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/command_prompt_response.pb.h>
#include <libcockatrice/protocol/pb/command_resolve_card.pb.h>
#include <libcockatrice/protocol/pb/command_undo_mana.pb.h>
#include <libcockatrice/protocol/pb/command_undo_resolve.pb.h>
#include <libcockatrice/protocol/pb/event_game_log_notice.pb.h>
#include <libcockatrice/protocol/pb/event_prompt_request.pb.h>
#include <libcockatrice/protocol/pb/game_commands.pb.h>
#include <libcockatrice/protocol/pb/game_event_container.pb.h>
#include <libcockatrice/protocol/pb/response.pb.h>
#include <libcockatrice/protocol/pb/response_pay_cost.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_prompt.pb.h>
#include <libcockatrice/protocol/pb/serverinfo_user.pb.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/utility/game_role_info.h>
#include <libcockatrice/utility/zone_names.h>

// The global `RNG_Abstract *rng` is defined once for every movecard test in movecard_rng.cpp.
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
    {"forest", "Name:Forest\nTypes:Basic Land Forest\n"},
    {"drain", "Name:Test Drain\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player.Opponent | "
              "RepeatSubAbility$ DBLose\nSVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 3\n"},
    {"all", "Name:Test All\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ "
            "DBLose | SubAbility$ DBYou\nSVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 2 | "
            "SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | Defined$ Remembered | NumCards$ 1\nSVar:DBYou:DB$ GainLife | "
            "Defined$ You | LifeAmount$ 1\n"},
    {"halve", "Name:Test Halve\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player | "
              "RepeatSubAbility$ DBDmg\nSVar:DBDmg:DB$ DealDamage | Defined$ Remembered | NumDmg$ "
              "HX\nSVar:HX:PlayerCountRemembered$LifeTotal/HalfDown\n"},
    {"mill",
     "Name:Test Mill\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player.Opponent | RepeatSubAbility$ "
     "DBMill\nSVar:DBMill:DB$ Mill | Defined$ Remembered | NumCards$ Y\nSVar:Y:PlayerCountRemembered$CardsInHand\n"},
    {"late",
     "Name:Test Late\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ "
     "DBDraw\nSVar:DBDraw:DB$ Draw | Defined$ Player.IsRemembered | NumCards$ 1 | SubAbility$ DBLose\nSVar:DBLose:DB$ "
     "LoseLife | Defined$ Player.IsRemembered | LifeAmount$ HX\nSVar:HX:PlayerCountRemembered$LifeTotal\n"},
    {"stale",
     "Name:Test Stale\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ "
     "DBOne\nSVar:DBOne:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 1 | SubAbility$ "
     "DBLose\nSVar:DBLose:DB$ "
     "LoseLife | Defined$ Player.IsRemembered | LifeAmount$ HX\nSVar:HX:PlayerCountRemembered$LifeTotal\n"},
    {"cards", "Name:Test Cards\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatCards$ Creature | "
              "RepeatSubAbility$ DBLose\nSVar:DBLose:DB$ LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 1\n"},
    {"bare", "Name:Test Bare\nManaCost:B\nTypes:Sorcery\nA:SP$ LoseLife | Defined$ RememberedPlayer | LifeAmount$ 1\n"},
    {"exiler", "Name:Test Exiler\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Battlefield | Destination$ "
               "Exile | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 3 | RememberLKI$ True | SubAbility$ "
               "DBEach\nSVar:DBEach:DB$ RepeatEach | DefinedCards$ DirectRemembered | Zone$ Exile | UseImprinted$ True "
               "| RepeatSubAbility$ DBHurt | SubAbility$ DBClean\nSVar:DBHurt:DB$ LoseLife | Defined$ "
               "ImprintedController | LifeAmount$ 3\nSVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"},
    {"bouncer", "Name:Test Bouncer\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Battlefield | Destination$ "
                "Hand | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 3 | SubAbility$ DBEach\nSVar:DBEach:DB$ "
                "RepeatEach | DefinedCards$ Targeted | RepeatSubAbility$ DBHurt\nSVar:DBHurt:DB$ LoseLife | Defined$ "
                "RememberedController | LifeAmount$ 2\n"},
    // Goldwardens' Gambit's shape: make tokens, remember them, then attach an Equipment to each made token.
    {"gambit",
     "Name:Test Gambit\nManaCost:B\nTypes:Sorcery\n"
     "A:SP$ Token | TokenScript$ r_2_2_rebel | TokenOwner$ You | RememberTokens$ True | TokenAmount$ 2 | "
     "SubAbility$ DBRepeat\n"
     "SVar:DBRepeat:DB$ RepeatEach | UseImprinted$ True | DefinedCards$ DirectRemembered | RepeatSubAbility$ DBAttach "
     "| SubAbility$ DBCleanup\n"
     "SVar:DBAttach:DB$ Attach | Choices$ Equipment.YouCtrl+!IsRemembered | Defined$ Imprinted | RememberAttached$ "
     "True | Optional$ True\n"
     "SVar:DBCleanup:DB$ Cleanup | ClearImprinted$ True | ClearRemembered$ True\n"},
    {"blade", "Name:Test Blade\nManaCost:1\nTypes:Artifact Equipment\nK:Equip:1\n"},
    // Luminate Primordial's shape: each targeted creature is exiled, then its controller gains life equal to the
    // power that target had before it left.
    {"luminate", "Name:Test Luminate\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Battlefield | "
                 "Destination$ Exile | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 2 | SubAbility$ DBEach\n"
                 "SVar:DBEach:DB$ RepeatEach | DefinedCards$ Targeted | RepeatSubAbility$ DBGain\n"
                 "SVar:DBGain:DB$ GainLife | Defined$ RememberedController | LifeAmount$ TgtPower\n"
                 "SVar:TgtPower:RememberedLKI$CardPower\n"},
    {"forgetful", "Name:Test Forgetful\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Battlefield | "
                  "Destination$ Hand | ValidTgts$ Creature | SubAbility$ DBEach\nSVar:DBEach:DB$ RepeatEach | "
                  "DefinedCards$ DirectRemembered | UseImprinted$ True | RepeatSubAbility$ DBHurt\nSVar:DBHurt:DB$ "
                  "LoseLife | Defined$ ImprintedController | LifeAmount$ 2\n"},
    {"relayer",
     "Name:Test Relayer\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Battlefield | "
     "Destination$ Hand | ValidTgts$ Creature | RememberLKI$ True | SubAbility$ DBSelf\nSVar:DBSelf:DB$ "
     "ChangeZone | Defined$ Remembered | Origin$ Hand | Destination$ Exile | RememberChanged$ True | "
     "SubAbility$ DBEach\nSVar:DBEach:DB$ RepeatEach | DefinedCards$ DirectRemembered | UseImprinted$ True "
     "| RepeatSubAbility$ DBHurt\nSVar:DBHurt:DB$ LoseLife | Defined$ ImprintedController | LifeAmount$ 2\n"},
    {"sweeper",
     "Name:Test Sweeper\nManaCost:B\nTypes:Sorcery\nA:SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | "
     "ValidTgts$ Creature | RememberLKI$ True | SubAbility$ DBAll\nSVar:DBAll:DB$ DestroyAll | ValidCards$ Land | "
     "RememberDestroyed$ True | SubAbility$ DBEach\nSVar:DBEach:DB$ RepeatEach | DefinedCards$ DirectRemembered | "
     "UseImprinted$ True | RepeatSubAbility$ DBHurt\nSVar:DBHurt:DB$ LoseLife | Defined$ ImprintedController | "
     "LifeAmount$ 2\n"},
    {"imprint",
     "Name:Test Imprint\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatCards$ Creature | UseImprinted$ True | "
     "RepeatSubAbility$ DBHurt\nSVar:DBHurt:DB$ LoseLife | Defined$ ImprintedController | LifeAmount$ 2\n"},
    {"bear", "Name:Test Bear\nManaCost:1 G\nTypes:Creature Bear\nPT:2/2\n"},
    {"leech", "Name:Test Leech\nManaCost:1 B\nTypes:Creature Leech\nPT:1/1\nK:Lifelink\n"},
    {"each", "Name:Test Each\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatCards$ Creature.YouCtrl | "
             "RepeatSubAbility$ DBLose\nSVar:DBLose:DB$ LoseLife | Defined$ RememberedController | LifeAmount$ 1\n"},
    {"ordered",
     "Name:Test Ordered\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatCards$ Creature | ChooseOrder$ True | "
     "RepeatSubAbility$ DBLose\nSVar:DBLose:DB$ LoseLife | Defined$ RememberedController | LifeAmount$ 1\n"},
    {"grave", "Name:Test Grave\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatCards$ Creature | Zone$ Graveyard "
              "| RepeatSubAbility$ DBLose\nSVar:DBLose:DB$ LoseLife | Defined$ RememberedController | LifeAmount$ 2\n"},
    {"selfie", "Name:Test Selfie\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | DefinedCards$ Self | RepeatSubAbility$ "
               "DBLose\nSVar:DBLose:DB$ LoseLife | Defined$ RememberedController | LifeAmount$ 4\n"},
    {"recall", "Name:Test Recall\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | DefinedCards$ Remembered | "
               "RepeatSubAbility$ DBLose\nSVar:DBLose:DB$ LoseLife | Defined$ RememberedController | LifeAmount$ 1\n"},
    {"nest", "Name:Test Nest\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ "
             "DBInner\nSVar:DBInner:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBLose\nSVar:DBLose:DB$ "
             "LoseLife | Defined$ Player.IsRemembered | LifeAmount$ 1\n"},
    {"power", "Name:Test Power\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatCards$ Creature | "
              "RepeatSubAbility$ DBHit\nSVar:DBHit:DB$ DealDamage | Defined$ RememberedController | DamageSource$ "
              "Remembered | NumDmg$ X\nSVar:X:Remembered$CardPower\n"},
    {"mv", "Name:Test Value\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ "
           "DBHit\nSVar:DBHit:DB$ DealDamage | Defined$ RememberedController | DamageSource$ Remembered | NumDmg$ "
           "X\nSVar:X:Remembered$CardManaCost\n"},
    {"both", "Name:Test Both\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatCards$ Creature | RepeatSubAbility$ "
             "DBPow\nSVar:DBPow:DB$ DealDamage | Defined$ RememberedController | DamageSource$ Remembered | NumDmg$ X "
             "| SubAbility$ DBMv\nSVar:DBMv:DB$ DealDamage | Defined$ RememberedController | DamageSource$ Remembered "
             "| NumDmg$ Y\nSVar:X:Remembered$CardPower\nSVar:Y:Remembered$CardManaCost\n"},
    {"razer", "Name:Test Razer\nManaCost:B\nTypes:Sorcery\nA:SP$ DestroyAll | ValidCards$ Creature | "
              "RememberDestroyed$ True | SubAbility$ DBEach\nSVar:DBEach:DB$ RepeatEach | DefinedCards$ "
              "DirectRemembered | UseImprinted$ True | RepeatSubAbility$ DBHurt | SubAbility$ DBClean | "
              "ChangeZoneTable$ True\nSVar:DBHurt:DB$ LoseLife | Defined$ ImprintedController | LifeAmount$ "
              "2\nSVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"},
    {"smite", "Name:Test Smite\nManaCost:B\nTypes:Sorcery\nA:SP$ Destroy | ValidTgts$ Creature | TargetMin$ 0 | "
              "TargetMax$ 3 | RememberDestroyed$ True | SubAbility$ DBEach\nSVar:DBEach:DB$ RepeatEach | "
              "DefinedCards$ DirectRemembered | UseImprinted$ True | RepeatSubAbility$ DBHurt\nSVar:DBHurt:DB$ "
              "LoseLife | Defined$ ImprintedController | LifeAmount$ 2\n"},
    {"pitch", "Name:Test Pitch\nManaCost:B\nTypes:Sorcery\nA:SP$ Discard | Defined$ You | Mode$ Hand | "
              "RememberDiscarded$ True | SubAbility$ DBEach\nSVar:DBEach:DB$ RepeatEach | DefinedCards$ Remembered "
              "| RepeatSubAbility$ DBHurt\nSVar:DBHurt:DB$ LoseLife | Defined$ RememberedController | LifeAmount$ 1\n"},
    {"golem", "Name:Test Golem\nManaCost:3\nTypes:Creature Golem\nPT:2/2\nK:Indestructible\n"},
    {"remember",
     "Name:Test Remember\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ "
     "DBDiscard\nSVar:DBDiscard:DB$ Discard | Defined$ Player.IsRemembered | Mode$ Hand | RememberDiscarded$ True\n"},
    // Dark Deal-like: each player discards their hand, then draws that many minus one.
    {"wheeldeal",
     "Name:Test Wheel Deal\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ "
     "DBDiscard\nSVar:DBDiscard:DB$ Discard | Defined$ Player.IsRemembered | Mode$ Hand | RememberDiscarded$ True | "
     "SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | Defined$ Player.IsRemembered | NumCards$ X | SubAbility$ DBClean\n"
     "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Remembered$Amount/Minus.1\n"},
    // t8-989 (Incendiary Command mode): the loop's own SubAbility$ is the same Draw, walked once more after the loop.
    {"cleanedloop",
     "Name:Test Cleaned Loop\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ "
     "DBDiscard | SubAbility$ DBDraw\nSVar:DBDiscard:DB$ Discard | Defined$ Player.IsRemembered | Mode$ Hand | "
     "RememberDiscarded$ True | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | NumCards$ X | Defined$ Player.IsRemembered "
     "| "
     "SubAbility$ DBClean\nSVar:DBClean:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Remembered$Amount\n"},
    // t8-990 (Incendiary Command): the discard-and-redraw loop heads a Charm mode, next to modes that remember nothing.
    {"charmloop",
     "Name:Test Charm Loop\nManaCost:B\nTypes:Sorcery\nA:SP$ Charm | Choices$ DBLoop,DBAll,DBBurn | CharmNum$ 2\n"
     "SVar:DBAll:DB$ DamageAll | ValidCards$ Creature | NumDmg$ 2\n"
     "SVar:DBBurn:DB$ LoseLife | Defined$ Opponent | LifeAmount$ 4\n"
     "SVar:DBLoop:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBDiscard | SubAbility$ "
     "DBDraw\nSVar:DBDiscard:DB$ Discard | Defined$ Player.IsRemembered | Mode$ Hand | RememberDiscarded$ True | "
     "SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | NumCards$ X | Defined$ Player.IsRemembered | SubAbility$ "
     "DBClean\nSVar:DBClean:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Remembered$Amount\n"},
    // The same Charm with a sibling mode that remembers what it discards: the loop may start on a stale set.
    {"charmdirty",
     "Name:Test Charm Dirty\nManaCost:B\nTypes:Sorcery\nA:SP$ Charm | Choices$ DBLoop,DBPitch | CharmNum$ 2\n"
     "SVar:DBPitch:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | RememberDiscarded$ True\n"
     "SVar:DBLoop:DB$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ DBDiscard | SubAbility$ "
     "DBDraw\nSVar:DBDiscard:DB$ Discard | Defined$ Player.IsRemembered | Mode$ Hand | RememberDiscarded$ True | "
     "SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | NumCards$ X | Defined$ Player.IsRemembered | SubAbility$ "
     "DBClean\nSVar:DBClean:DB$ Cleanup | ClearRemembered$ True\nSVar:X:Remembered$Amount\n"},
    // The same shape with no Cleanup: the trailing Draw reads players nobody cleared, so it stays manual.
    {"uncleanedloop",
     "Name:Test Uncleaned Loop\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player | "
     "RepeatSubAbility$ DBDiscard | SubAbility$ DBDraw\nSVar:DBDiscard:DB$ Discard | Defined$ Player.IsRemembered | "
     "Mode$ Hand | RememberDiscarded$ True | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | NumCards$ X | Defined$ "
     "Player.IsRemembered\nSVar:X:Remembered$Amount\n"},
    // Molten Psyche-like: each player's hand is exiled, then that many cards are drawn.
    {"windsofchange",
     "Name:Test Winds\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ "
     "DBShuffle\nSVar:DBShuffle:DB$ ChangeZoneAll | Defined$ Player.IsRemembered | Origin$ Hand | ChangeType$ Card | "
     "Destination$ Exile | RememberChanged$ True | SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | Defined$ "
     "Player.IsRemembered | NumCards$ X | SubAbility$ DBClean\nSVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"
     "SVar:X:Remembered$Amount\n"},
    // A remembered amount with no producer, and one with no Cleanup after it: both stay manual.
    {"nowheel",
     "Name:Test No Wheel\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ "
     "DBDraw\nSVar:DBDraw:DB$ Draw | Defined$ Player.IsRemembered | NumCards$ X\nSVar:X:Remembered$Amount\n"},
    {"leakywheel",
     "Name:Test Leaky Wheel\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ "
     "DBDiscard\nSVar:DBDiscard:DB$ Discard | Defined$ Player.IsRemembered | Mode$ Hand | RememberDiscarded$ True | "
     "SubAbility$ DBDraw\nSVar:DBDraw:DB$ Draw | Defined$ Player.IsRemembered | NumCards$ X\n"
     "SVar:X:Remembered$Amount\n"},
    // Biorhythm-like: each player's life becomes the number of creatures they control.
    {"equalizer",
     "Name:Test Equalizer\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ "
     "DBSet\nSVar:DBSet:DB$ SetLife | Defined$ Player.IsRemembered | LifeAmount$ X\n"
     "SVar:X:Count$Valid Creature.RememberedPlayerCtrl\n"},
    // Each opponent sacrifices a creature unless they pay 1 life for it.
    {"tariff",
     "Name:Test Tariff\nManaCost:B\nTypes:Sorcery\nA:SP$ RepeatEach | RepeatPlayers$ Player.Opponent | "
     "RepeatSubAbility$ DBSac\nSVar:DBSac:DB$ Sacrifice | Defined$ Player.IsRemembered | Amount$ 1 | SacValid$ "
     "Creature | UnlessCost$ PayLife<1> | UnlessPayer$ Player.IsRemembered\n"},
    // Sylvan Library-like: a payment is asked for each chosen card, once in the hand and once on the battlefield.
    {"handtoll",
     "Name:Test Hand Toll\nManaCost:B\nTypes:Sorcery\nA:SP$ ChooseCard | Defined$ You | ChoiceZone$ Hand | Choices$ "
     "Card.YouOwn | Amount$ 1 | Mandatory$ True | SubAbility$ DBEach\nSVar:DBEach:DB$ RepeatEach | RepeatCards$ "
     "Card.ChosenCard | Zone$ Hand | RepeatSubAbility$ DBLose | SubAbility$ DBClean\nSVar:DBLose:DB$ LoseLife | "
     "Defined$ You | LifeAmount$ 3 | UnlessCost$ PayLife<1> | UnlessPayer$ You\nSVar:DBClean:DB$ Cleanup | "
     "ClearChosenCard$ True\n"},
    {"fieldtoll",
     "Name:Test Field Toll\nManaCost:B\nTypes:Sorcery\nA:SP$ ChooseCard | Defined$ You | Choices$ Creature.YouCtrl | "
     "Amount$ 1 | Mandatory$ True | SubAbility$ DBEach\nSVar:DBEach:DB$ RepeatEach | DefinedCards$ ChosenCard | "
     "RepeatSubAbility$ DBLose | SubAbility$ DBClean\nSVar:DBLose:DB$ LoseLife | Defined$ You | LifeAmount$ 3 | "
     "UnlessCost$ PayLife<1> | UnlessPayer$ You\nSVar:DBClean:DB$ Cleanup | ClearChosenCard$ True\n"},
};

/// The real script of @p file ("r/rakdos_charm.txt"), or an empty string (FORGE_CARDSFOLDER unset).
QString realScript(const QString &file)
{
    const QString folder = QProcessEnvironment::systemEnvironment().value("FORGE_CARDSFOLDER");
    QFile f(folder + "/" + file);
    return !folder.isEmpty() && f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()) : QString();
}

const char *kRealScripts[][2] = {
    {"r/rakdos_charm.txt", "rakdos"},
    {"s/sylvan_library.txt", "sylvan"},
};

/// The question as the players who aren't asked get it.
Event_PromptRequest othersRequestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        if (item->getGameEvent().HasExtension(Event_PromptRequest::ext) &&
            item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return item->getGameEvent().GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

Event_PromptRequest requestOf(const GameEventStorage &ges)
{
    for (const auto *item : ges.getGameEventList()) {
        const GameEvent &event = item->getGameEvent();
        if (event.HasExtension(Event_PromptRequest::ext) &&
            !item->getRecipients().testFlag(GameEventStorageItem::SendToOthers)) {
            return event.GetExtension(Event_PromptRequest::ext);
        }
    }
    return {};
}

std::string makeDeck()
{
    DeckList deck;
    for (const char *name :
         {"Test Drain",       "Test All",         "Test Halve",        "Test Mill",           "Test Late",
          "Test Stale",       "Test Cards",       "Test Remember",     "Test Each",           "Test Ordered",
          "Test Grave",       "Test Selfie",      "Test Exiler",       "Test Bouncer",        "Test Forgetful",
          "Test Relayer",     "Test Luminate",    "Test Gambit",       "Test Sweeper",        "Test Imprint",
          "Test Recall",      "Test Nest",        "Test Power",        "Test Value",          "Test Both",
          "Test Leech",       "Rakdos Charm",     "Sylvan Library",    "Test Razer",          "Test Smite",
          "Test Pitch",       "Test Golem",       "Test Wheel Deal",   "Test Winds",          "Test Tariff",
          "Test No Wheel",    "Test Leaky Wheel", "Test Cleaned Loop", "Test Uncleaned Loop", "Test Charm Loop",
          "Test Charm Dirty", "Test Equalizer",   "Test Hand Toll",    "Test Field Toll"}) {
        deck.addCard(name, "main");
    }
    for (int i = 0; i < 4; ++i) {
        deck.addCard("Test Bear", "main");
    }
    for (int i = 0; i < 2; ++i) {
        deck.addCard("Test Blade", "main");
    }
    deck.addCard("Test Bare", "main");
    for (int i = 0; i < 40; ++i) {
        deck.addCard("Forest", "main");
    }
    return deck.writeToString_Native().toStdString();
}

class RepeatEachTest : public ::testing::Test
{
protected:
    LowestRng testRng;
    ScriptedServer server;
    Server_Room room{0, 0, "", "", "", "", false, "", {}, &server};
    ServerInfo_User users[2];
    QuietUserInterface *uis[2] = {};
    Server_Game *game = nullptr;
    Server_Player *players[2] = {};

    void SetUp() override
    {
        rng = &testRng;
        for (const auto &[path, text] : kScripts) {
            server.library.addScript(path, text);
        }
        server.library.addTokenScript("r_2_2_rebel", "Name:Rebel\nColors:red\nTypes:Creature Rebel\nPT:2/2\nOracle:\n");
        for (const auto &[file, name] : kRealScripts) {
            const QString text = realScript(file);
            if (!text.isEmpty()) {
                server.library.addScript(name, text);
            }
        }
        for (int i = 0; i < 2; ++i) {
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

    void startGame(bool commander = false, bool automate = true)
    {
        GameConfig config{.creatorInfo = users[0],
                          .gameId = 1,
                          .description = QString(),
                          .password = QString(),
                          .maxPlayers = 2,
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
        for (int i = 0; i < 2; ++i) {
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

    static void move(Server_Player *player, Server_Card *card, const char *from, const char *to)
    {
        CardToMove cardToMove;
        cardToMove.set_card_id(card->getId());
        GameEventStorage ges;
        ASSERT_EQ(player->moveCard(ges, zone(player, from), {&cardToMove}, zone(player, to), 0, 0), Response::RespOk);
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

    static Response::ResponseCode resolve(Server_Player *player, Server_Card *card, GameEventStorage &ges)
    {
        Command_ResolveCard cmd;
        cmd.set_card_id(card ? card->getId() : 12345);
        ResponseContainer rc(0);
        return player->cmdResolveCard(cmd, rc, ges);
    }

    static Response::ResponseCode undoResolve(Server_Player *player, GameEventStorage &ges)
    {
        Command_UndoResolve cmd;
        ResponseContainer rc(0);
        return player->cmdUndoResolve(cmd, rc, ges);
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

    static QString refusalOf(const GameEventStorage &ges)
    {
        for (const auto *item : ges.getGameEventList()) {
            const GameEvent &event = item->getGameEvent();
            if (event.HasExtension(Event_GameLogNotice::ext) &&
                event.GetExtension(Event_GameLogNotice::ext).notice_type() == Event_GameLogNotice::RESOLVE_REFUSED) {
                return QString::fromStdString(event.GetExtension(Event_GameLogNotice::ext).reason());
            }
        }
        return {};
    }

    static int handSize(Server_Player *player)
    {
        return zone(player, ZoneNames::HAND)->getCards().size();
    }
};

#define CAST(spell, name, p)                                                                                           \
    Server_Card *spell = put(p, name, ZoneNames::STACK);                                                               \
    ASSERT_NE(spell, nullptr)

TEST_F(RepeatEachTest, EachOpponentLosesLife)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Drain", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 37);
}

TEST_F(RepeatEachTest, EachPlayerRunsTheWholeChainThenTheTail)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test All", p);
    const int hand0 = handSize(players[0]);
    const int hand1 = handSize(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 - 2 + 1) << "the caster loses 2 in the loop and gains 1 from the tail";
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    EXPECT_EQ(handSize(players[0]), hand0 + 1) << "each player drew one";
    EXPECT_EQ(handSize(players[1]), hand1 + 1);
}

TEST_F(RepeatEachTest, AmountReadsTheIterationsPlayer)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Halve", p);
    setPool(players[1], "life", 11);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 - 20);
    EXPECT_EQ(players[1]->getLifeTotal(), 11 - 5);
}

TEST_F(RepeatEachTest, MillAmountIsThePlayersHandSize)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test Mill", p);
    const int hand = handSize(players[1]);
    const int library = zone(players[1], ZoneNames::DECK)->getCards().size();
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(int(zone(players[1], ZoneNames::DECK)->getCards().size()), library - hand);
}

TEST_F(RepeatEachTest, UndoPutsEverythingBack)
{
    startGame();
    Server_Player *p = players[0];
    CAST(spell, "Test All", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(RepeatEachTest, RememberDiscardedRunsForEachPlayer)
{
    startGame();
    Server_Player *p = players[0];
    put(players[0], "Forest", ZoneNames::HAND);
    put(players[1], "Forest", ZoneNames::HAND);
    CAST(spell, "Test Remember", p);
    const int hand0 = handSize(players[0]);
    const int hand1 = handSize(players[1]);
    ASSERT_GT(hand0, 0);
    ASSERT_GT(hand1, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), 0) << "each iteration discards its own player's hand";
    EXPECT_EQ(handSize(players[1]), 0);
}

/// A life total read after an earlier link of the same pass is still right when that link leaves life alone (#2672).
TEST_F(RepeatEachTest, ALifeTotalReadAfterADrawIsEachPlayersOwn)
{
    startGame();
    Server_Player *p = players[0];
    setPool(players[1], "life", 25);
    CAST(spell, "Test Late", p);
    const int hand0 = handSize(players[0]);
    const int hand1 = handSize(players[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 0);
    EXPECT_EQ(players[1]->getLifeTotal(), 0);
    EXPECT_EQ(handSize(players[0]), hand0 + 1);
    EXPECT_EQ(handSize(players[1]), hand1 + 1);
}

TEST_F(RepeatEachTest, UnsupportedShapesStayManual)
{
    startGame();
    for (const char *name : {"Test Stale", "Test Cards", "Test Bare"}) {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameEventStorage ges;
        EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk) << name;
        EXPECT_EQ(players[1]->getLifeTotal(), 40) << name;
    }
}

TEST_F(RepeatEachTest, AutomationOffAutomatesNothing)
{
    startGame(false, false);
    Server_Card *spell = put(players[0], "Test Drain", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    resolve(players[0], spell, ges);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

#define NEED_SCRIPTS()                                                                                                 \
    if (realScript("r/rakdos_charm.txt").isEmpty()) {                                                                  \
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";                                                                   \
    }

TEST_F(RepeatEachTest, RealCharmEachCreatureHurtsItsController)
{
    NEED_SCRIPTS();
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    CAST(spell, "Rakdos Charm", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    EXPECT_EQ(players[0]->getLifeTotal(), 40) << "nothing changes until the mode is picked";
    GameEventStorage done;
    // Modes without a legal target (no artifact here) are not offered, so find the damage mode by its label.
    int damageMode = -1;
    for (int i = 0; i < ask.prompt().options_size(); ++i) {
        if (QString::fromStdString(ask.prompt().options(i).label()).startsWith(QLatin1String("Each creature deals"))) {
            damageMode = i;
        }
    }
    ASSERT_GE(damageMode, 0);
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {unsigned(damageMode)}, done), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 38);
    EXPECT_EQ(players[1]->getLifeTotal(), 39);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(RepeatEachTest, RealCharmWithNoCreaturesDoesNothing)
{
    NEED_SCRIPTS();
    startGame();
    CAST(spell, "Rakdos Charm", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    GameEventStorage done;
    answer(players[0], requestOf(ges).prompt().prompt_id(), {2}, done);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(RepeatEachTest, RealCharmAppliesLifelinkOfACreature)
{
    NEED_SCRIPTS();
    startGame();
    put(players[1], "Test Bear");
    put(players[1], "Test Leech");
    CAST(spell, "Rakdos Charm", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    int damageMode = -1;
    for (int i = 0; i < ask.prompt().options_size(); ++i) {
        if (QString::fromStdString(ask.prompt().options(i).label()).startsWith(QLatin1String("Each creature deals"))) {
            damageMode = i;
        }
    }
    ASSERT_GE(damageMode, 0);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {unsigned(damageMode)}, done), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    // Each creature deals 1 to its controller; the Lifelink Leech gains that 1 back, the Bear still costs 1.
    EXPECT_EQ(players[1]->getLifeTotal(), 39);
}

TEST_F(RepeatEachTest, SelectorPicksTheCardsAndZoneIsRead)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    CAST(each, "Test Each", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], each, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 38) << "only the caster's creatures";
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    put(players[1], "Test Bear", ZoneNames::GRAVE);
    CAST(grave, "Test Grave", players[0]);
    GameEventStorage ges2;
    ASSERT_EQ(resolve(players[0], grave, ges2), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 38) << "Zone$ Graveyard repeats for the graveyard card, hitting its owner";
    EXPECT_EQ(players[0]->getLifeTotal(), 38);
}

TEST_F(RepeatEachTest, ChooseOrderAsksTheCasterToOrderTheCards)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    put(players[1], "Test Bear");
    CAST(spell, "Test Ordered", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::ORDER_CARDS);
    ASSERT_EQ(ask.prompt().options_size(), 3);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    GameEventStorage done;
    ASSERT_EQ(answer(players[0], ask.prompt().prompt_id(), {2, 1, 0}, done), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 39);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
}

TEST_F(RepeatEachTest, DefinedCardsSelfRunsOnceForTheSource)
{
    startGame();
    CAST(spell, "Test Selfie", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 36);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(RepeatEachTest, CardStateShapesStayManual)
{
    startGame();
    put(players[0], "Test Bear");
    for (const char *name : {"Test Recall", "Test Nest"}) {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameEventStorage ges;
        EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk) << name;
        EXPECT_EQ(players[0]->getLifeTotal(), 40) << name;
        EXPECT_EQ(players[1]->getLifeTotal(), 40) << name;
    }
}

TEST_F(RepeatEachTest, DamageReadsThePowerOfEachCard)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    put(players[1], "Test Bear");
    CAST(spell, "Test Power", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 38) << "a 2/2 deals its power to its controller";
    EXPECT_EQ(players[1]->getLifeTotal(), 36) << "once per creature";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(RepeatEachTest, ManaValueAmountHaltsWhenManaValueIsUnknown)
{
    startGame();
    // Manually typed card: types and power are known, its mana value is not.
    Server_Card *manual = put(players[1], "Test Bear");
    ASSERT_NE(manual, nullptr);
    manual->setManualTypes({QStringLiteral("Creature")});
    manual->setPT(QStringLiteral("2/2"));
    for (const char *name : {"Test Value", "Test Both"}) {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameEventStorage ges;
        EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk) << name;
        EXPECT_EQ(players[1]->getLifeTotal(), 40) << name;
    }
}

TEST_F(RepeatEachTest, ChainReadingPowerAndManaValueUsesBoth)
{
    startGame();
    put(players[1], "Test Bear");
    CAST(spell, "Test Both", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[1]->getLifeTotal(), 36) << "power 2 + mana value 2";
}

} // namespace

namespace
{
void aim(Server_Player *by, Server_Card *spell, Server_Player *owner, Server_Card *at)
{
    Command_CreateArrow arrow;
    arrow.set_start_player_id(by->getPlayerId());
    arrow.set_start_zone(ZoneNames::STACK);
    arrow.set_start_card_id(spell->getId());
    arrow.set_target_player_id(owner->getPlayerId());
    arrow.set_target_zone(ZoneNames::TABLE);
    arrow.set_target_card_id(at->getId());
    ResponseContainer rc(0);
    GameEventStorage ges;
    ASSERT_EQ(by->cmdCreateArrow(arrow, rc, ges), Response::RespOk);
}
} // namespace

TEST_F(RepeatEachTest, DirectRememberedUseImprintedHitsEachExiledCardsController)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *theirs = put(players[1], "Test Bear");
    CAST(spell, "Test Exiler", players[0]);
    aim(players[0], spell, players[0], mine);
    aim(players[0], spell, players[1], theirs);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 37);
    EXPECT_EQ(players[1]->getLifeTotal(), 37);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 1);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::EXILE)->getCards().size(), 0);
    EXPECT_EQ(zone(players[1], ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(RepeatEachTest, LuminateFramesEachTargetAsRememberedForItsLastKnownPower)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Player *opponent = players[1];
    Server_Card *bear = put(opponent, "Test Bear");
    Server_Card *leech = put(opponent, "Test Leech");
    CAST(spell, "Test Luminate", caster);
    aim(caster, spell, opponent, bear);
    aim(caster, spell, opponent, leech);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    EXPECT_EQ(opponent->getLifeTotal(), 43) << "the 2/2 and the 1/1 each gain life equal to their power";
    EXPECT_EQ(caster->getLifeTotal(), 40);
    EXPECT_EQ(zone(opponent, ZoneNames::TABLE)->getCards().size(), 0);
    EXPECT_EQ(zone(opponent, ZoneNames::EXILE)->getCards().size(), 2);
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(caster, undone), Response::RespOk);
    EXPECT_EQ(opponent->getLifeTotal(), 40);
    EXPECT_EQ(zone(opponent, ZoneNames::TABLE)->getCards().size(), 2);
    EXPECT_EQ(zone(opponent, ZoneNames::EXILE)->getCards().size(), 0);
}

TEST_F(RepeatEachTest, GambitTokensAreRememberedBeforeTheLoopSplices)
{
    startGame();
    Server_Player *caster = players[0];
    CAST(spell, "Test Gambit", caster);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    const QList<Server_Card *> table = zone(caster, ZoneNames::TABLE)->getCards();
    ASSERT_EQ(table.size(), 2) << "the token loop splices once the created tokens exist";
    EXPECT_TRUE(table.first()->getTokenScript() == QLatin1String("r_2_2_rebel"));
    GameEventStorage undone;
    ASSERT_EQ(undoResolve(caster, undone), Response::RespOk);
    EXPECT_TRUE(zone(caster, ZoneNames::TABLE)->getCards().isEmpty());
}

TEST_F(RepeatEachTest, GambitExcludesRememberedEquipmentAndAttachesDistinctEquipmentToEachToken)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Card *blade1 = put(caster, "Test Blade");
    Server_Card *blade2 = put(caster, "Test Blade");
    ASSERT_NE(blade1, nullptr);
    ASSERT_NE(blade2, nullptr);
    CAST(spell, "Test Gambit", caster);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    EXPECT_EQ(refusalOf(ges), QString()) << refusalOf(ges).toStdString();

    // Pass 1: accept Optional$ True, then pick the first Equipment (2 offered).
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::Confirm);
    GameEventStorage accept1;
    ASSERT_EQ(answer(caster, game->getPendingResolve()->promptId, {0}, accept1), Response::RespOk);
    EXPECT_EQ(refusalOf(accept1), QString()) << refusalOf(accept1).toStdString();
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::PickCards);
    ASSERT_EQ(game->getPendingResolve()->spec.options.size(), 2) << "both Equipment are unremembered on pass 1";
    GameEventStorage pick1;
    ASSERT_EQ(answer(caster, game->getPendingResolve()->promptId, {0}, pick1), Response::RespOk);
    EXPECT_EQ(refusalOf(pick1), QString()) << refusalOf(pick1).toStdString();

    // Pass 2: accept Optional$ True; the first Equipment is now remembered and excluded, leaving only the other.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage accept2;
    ASSERT_EQ(answer(caster, game->getPendingResolve()->promptId, {0}, accept2), Response::RespOk);
    EXPECT_EQ(refusalOf(accept2), QString()) << refusalOf(accept2).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "only one unremembered Equipment remains so it auto-attaches";

    Server_Card *firstHost = blade1->getParentCard();
    Server_Card *secondHost = blade2->getParentCard();
    ASSERT_NE(firstHost, nullptr);
    ASSERT_NE(secondHost, nullptr);
    EXPECT_NE(firstHost, secondHost) << "!IsRemembered prevents attaching the same Equipment to both tokens";
    EXPECT_EQ(firstHost->getTokenScript(), QLatin1String("r_2_2_rebel"));
    EXPECT_EQ(secondHost->getTokenScript(), QLatin1String("r_2_2_rebel"));

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(caster, undone), Response::RespOk);
    EXPECT_EQ(blade1->getParentCard(), nullptr);
    EXPECT_EQ(blade2->getParentCard(), nullptr);
    EXPECT_EQ(zone(caster, ZoneNames::TABLE)->getCards().size(), 2);
}

TEST_F(RepeatEachTest, GambitDecliningOptionalAttachLeavesEquipmentAvailableForSecondToken)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Card *blade = put(caster, "Test Blade");
    ASSERT_NE(blade, nullptr);
    CAST(spell, "Test Gambit", caster);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    EXPECT_EQ(refusalOf(ges), QString()) << refusalOf(ges).toStdString();

    // Pass 1: decline Optional$ True (option 1 = No).
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::Confirm);
    GameEventStorage decline1;
    ASSERT_EQ(answer(caster, game->getPendingResolve()->promptId, {1}, decline1), Response::RespOk);
    EXPECT_EQ(refusalOf(decline1), QString()) << refusalOf(decline1).toStdString();
    EXPECT_EQ(blade->getParentCard(), nullptr);

    // Pass 2: accept Optional$ True; the declined Equipment was not remembered, so it attaches to the second token.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    GameEventStorage accept2;
    ASSERT_EQ(answer(caster, game->getPendingResolve()->promptId, {0}, accept2), Response::RespOk);
    EXPECT_EQ(refusalOf(accept2), QString()) << refusalOf(accept2).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    ASSERT_NE(blade->getParentCard(), nullptr);
    EXPECT_EQ(blade->getParentCard()->getTokenScript(), QLatin1String("r_2_2_rebel"));

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(caster, undone), Response::RespOk);
    EXPECT_EQ(blade->getParentCard(), nullptr);
    EXPECT_EQ(zone(caster, ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(RepeatEachTest, GambitAcceptingSingleEquipmentSkipsPromptOnSecondToken)
{
    startGame();
    Server_Player *caster = players[0];
    Server_Card *blade = put(caster, "Test Blade");
    ASSERT_NE(blade, nullptr);
    CAST(spell, "Test Gambit", caster);
    GameEventStorage ges;
    ASSERT_EQ(resolve(caster, spell, ges), Response::RespOk);
    EXPECT_EQ(refusalOf(ges), QString()) << refusalOf(ges).toStdString();

    // Pass 1: accept Optional$ True; the sole unremembered Equipment attaches, then pass 2 has no legal choice.
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->spec.kind, PromptSpec::Confirm);
    GameEventStorage accept1;
    ASSERT_EQ(answer(caster, game->getPendingResolve()->promptId, {0}, accept1), Response::RespOk);
    EXPECT_EQ(refusalOf(accept1), QString()) << refusalOf(accept1).toStdString();
    EXPECT_EQ(game->getPendingResolve(), nullptr) << "!IsRemembered excludes the attached Equipment on pass 2";
    ASSERT_NE(blade->getParentCard(), nullptr);
    EXPECT_EQ(blade->getParentCard()->getTokenScript(), QLatin1String("r_2_2_rebel"));

    GameEventStorage undone;
    ASSERT_EQ(undoResolve(caster, undone), Response::RespOk);
    EXPECT_EQ(blade->getParentCard(), nullptr);
    EXPECT_EQ(zone(caster, ZoneNames::TABLE)->getCards().size(), 1);
}

TEST_F(RepeatEachTest, DirectRememberedWithNoTargetsDoesNothing)
{
    startGame();
    CAST(spell, "Test Exiler", players[0]);
    GameEventStorage ges;
    resolve(players[0], spell, ges); // whether a no-target spell is run or left to the caster, nobody loses life
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(RepeatEachTest, TargetedRunsOncePerTargetAndUndoesAsOne)
{
    startGame();
    Server_Card *a = put(players[0], "Test Bear");
    Server_Card *b = put(players[0], "Test Bear");
    Server_Card *c = put(players[1], "Test Bear");
    CAST(spell, "Test Bouncer", players[0]);
    aim(players[0], spell, players[0], a);
    aim(players[0], spell, players[0], b);
    aim(players[0], spell, players[1], c);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 36);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2);
}

TEST_F(RepeatEachTest, DirectRememberedNeedsAProducerThatRemembers)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    CAST(spell, "Test Forgetful", players[0]);
    aim(players[0], spell, players[0], bear);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1) << "a refusal changes nothing";
}

TEST_F(RepeatEachTest, DirectRememberedFromALaterRememberingLinkStaysManual)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    CAST(spell, "Test Relayer", players[0]);
    aim(players[0], spell, players[0], bear);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1) << "a refusal changes nothing";
}

TEST_F(RepeatEachTest, DirectRememberedAfterADestroyAllThatRemembersStaysManual)
{
    startGame();
    Server_Card *bear = put(players[0], "Test Bear");
    put(players[0], "Forest");
    CAST(spell, "Test Sweeper", players[0]);
    aim(players[0], spell, players[0], bear);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2) << "a refusal changes nothing";
}

TEST_F(RepeatEachTest, UseImprintedOverRepeatCardsHitsEachCardsController)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    CAST(spell, "Test Imprint", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 38);
    EXPECT_EQ(players[1]->getLifeTotal(), 38);
}

TEST_F(RepeatEachTest, DirectRememberedAfterADestroyAllHitsEachDestroyedCardsController)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    put(players[1], "Test Bear");
    Server_Card *golem = put(players[0], "Test Golem");
    CAST(spell, "Test Razer", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 38) << "one destroyed creature; the indestructible one gets no pass";
    EXPECT_EQ(players[1]->getLifeTotal(), 36) << "two destroyed creatures";
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards(), QList<Server_Card *>{golem});
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 0);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 2) << "the destroyed bear and the golem";
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 2);
}

TEST_F(RepeatEachTest, DirectRememberedAfterADestroyAllThatDestroysNothingDoesNothing)
{
    startGame();
    put(players[0], "Test Golem");
    CAST(spell, "Test Razer", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(RepeatEachTest, DirectRememberedAfterADestroyRepeatsOnlyForWhatWasDestroyed)
{
    startGame();
    Server_Card *mine = put(players[0], "Test Bear");
    Server_Card *golem = put(players[1], "Test Golem");
    Server_Card *theirs = put(players[1], "Test Bear");
    CAST(spell, "Test Smite", players[0]);
    aim(players[0], spell, players[0], mine);
    aim(players[0], spell, players[1], golem);
    aim(players[0], spell, players[1], theirs);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 38);
    EXPECT_EQ(players[1]->getLifeTotal(), 38) << "the golem survived, so only the bear's controller pays once";
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[0], ZoneNames::TABLE)->getCards().size(), 1);
    EXPECT_EQ(zone(players[1], ZoneNames::TABLE)->getCards().size(), 2);
}

TEST_F(RepeatEachTest, RememberedRepeatsOncePerDiscardedCardAndUndoesAsOne)
{
    startGame();
    for (int i = 0; i < 3; ++i) {
        put(players[0], "Test Bear", ZoneNames::HAND);
    }
    CAST(spell, "Test Pitch", players[0]);
    const int hand = handSize(players[0]);
    ASSERT_GT(hand, 0);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), 0);
    EXPECT_EQ(players[0]->getLifeTotal(), 40 - hand);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
}

namespace
{
/// Answers the pending resolve as its responder: @p option for an UNLESS_PAY, else the first min options.
void answerPending(Server_Game *game, Server_Player *const *players, int count, int option = 0)
{
    const PendingResolve *pending = game->getPendingResolve();
    ASSERT_NE(pending, nullptr);
    Server_Player *responder = nullptr;
    for (int i = 0; i < count; ++i) {
        if (players[i]->getPlayerId() == pending->responderId) {
            responder = players[i];
        }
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
    ResponseContainer rc(0);
    ASSERT_EQ(responder->cmdPromptResponse(response, rc, ges), Response::RespOk);
    ges.sendToGame(game);
}

/// Answers @p option to every pending question (an UNLESS_PAY, then the picks its payment asks).
void answerAll(Server_Game *game, Server_Player *const *players, int count, int option)
{
    bool first = true;
    for (int guard = 0; guard < 6 && game->getPendingResolve(); ++guard) {
        answerPending(game, players, count, first ? option : 0);
        first = false;
    }
}
} // namespace

TEST_F(RepeatEachTest, WheelDiscardsThenDrawsRememberedMinusOneAndUndoesAsOne)
{
    startGame();
    CAST(spell, "Test Wheel Deal", players[0]);
    for (int i = 0; i < 3; ++i) {
        put(players[0], "Forest", ZoneNames::HAND);
    }
    for (int i = 0; i < 2; ++i) {
        put(players[1], "Forest", ZoneNames::HAND);
    }
    int hand[2], library[2], grave[2];
    for (int i = 0; i < 2; ++i) {
        hand[i] = handSize(players[i]);
        library[i] = int(zone(players[i], ZoneNames::DECK)->getCards().size());
        grave[i] = int(zone(players[i], ZoneNames::GRAVE)->getCards().size());
    }
    ASSERT_GT(hand[0], hand[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    for (int i = 0; i < 2; ++i) {
        EXPECT_EQ(handSize(players[i]), hand[i] - 1) << i << " discards all, draws that many minus one";
        EXPECT_EQ(int(zone(players[i], ZoneNames::DECK)->getCards().size()), library[i] - (hand[i] - 1)) << i;
        EXPECT_EQ(int(zone(players[i], ZoneNames::GRAVE)->getCards().size()), grave[i] + hand[i] + (i == 0 ? 1 : 0))
            << i << "and the resolved spell itself";
    }
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    for (int i = 0; i < 2; ++i) {
        EXPECT_EQ(handSize(players[i]), hand[i]) << i;
        EXPECT_EQ(int(zone(players[i], ZoneNames::DECK)->getCards().size()), library[i]) << i;
        EXPECT_EQ(int(zone(players[i], ZoneNames::GRAVE)->getCards().size()), grave[i]) << i;
    }
}

TEST_F(RepeatEachTest, ExileHandThenDrawsRememberedAmountAndUndoesAsOne)
{
    startGame();
    CAST(spell, "Test Winds", players[0]);
    for (int i = 0; i < 3; ++i) {
        put(players[0], "Forest", ZoneNames::HAND);
    }
    put(players[1], "Forest", ZoneNames::HAND);
    int hand[2], library[2], exile[2];
    for (int i = 0; i < 2; ++i) {
        hand[i] = handSize(players[i]);
        library[i] = int(zone(players[i], ZoneNames::DECK)->getCards().size());
        exile[i] = int(zone(players[i], ZoneNames::EXILE)->getCards().size());
    }
    ASSERT_GT(hand[0], hand[1]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    for (int i = 0; i < 2; ++i) {
        EXPECT_EQ(handSize(players[i]), hand[i]) << i << "exiles the hand, draws as many";
        EXPECT_EQ(int(zone(players[i], ZoneNames::DECK)->getCards().size()), library[i] - hand[i]) << i;
        EXPECT_EQ(int(zone(players[i], ZoneNames::EXILE)->getCards().size()), exile[i] + hand[i]) << i;
    }
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    for (int i = 0; i < 2; ++i) {
        EXPECT_EQ(handSize(players[i]), hand[i]) << i;
        EXPECT_EQ(int(zone(players[i], ZoneNames::DECK)->getCards().size()), library[i]) << i;
        EXPECT_EQ(int(zone(players[i], ZoneNames::EXILE)->getCards().size()), exile[i]) << i;
    }
}

TEST_F(RepeatEachTest, SetLifeCountsEachIterationsCreaturesAndUndoesAsOne)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    CAST(spell, "Test Equalizer", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 2);
    EXPECT_EQ(players[1]->getLifeTotal(), 1);
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(players[0]->getLifeTotal(), 40);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
}

TEST_F(RepeatEachTest, ADrawAfterAClearedLoopIsANoOp)
{
    startGame();
    CAST(spell, "Test Cleaned Loop", players[0]);
    for (int i = 0; i < 3; ++i) {
        put(players[0], "Forest", ZoneNames::HAND);
    }
    for (int i = 0; i < 5; ++i) {
        put(players[1], "Forest", ZoneNames::HAND);
    }
    int hand[2], library[2];
    for (int i = 0; i < 2; ++i) {
        hand[i] = handSize(players[i]);
        library[i] = int(zone(players[i], ZoneNames::DECK)->getCards().size());
    }
    GameEventStorage ges;
    const Response::ResponseCode code = resolve(players[0], spell, ges);
    QStringList gaps;
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        gaps << gap.code + QStringLiteral(": ") + gap.detail;
    }
    ASSERT_EQ(code, Response::RespOk) << gaps.join(" | ").toStdString();
    for (int i = 0; i < 2; ++i) {
        EXPECT_EQ(handSize(players[i]), hand[i]) << i << " discards the hand and draws as many";
        EXPECT_EQ(int(zone(players[i], ZoneNames::DECK)->getCards().size()), library[i] - hand[i])
            << i << ": no extra draw after the loop";
    }
}

TEST_F(RepeatEachTest, CharmModeLoopRunsWithItsSiblingModeInPrintedOrder)
{
    startGame();
    put(players[0], "Test Bear");
    put(players[1], "Test Bear");
    for (int i = 0; i < 3; ++i) {
        put(players[0], "Forest", ZoneNames::HAND);
    }
    CAST(spell, "Test Charm Loop", players[0]);
    // Player 1 has no cards in hand: the loop draws nothing for them.
    for (Server_Card *card : zone(players[1], ZoneNames::HAND)->getCards()) {
        CardToMove move;
        move.set_card_id(card->getId());
        GameEventStorage ges;
        players[1]->moveCard(ges, zone(players[1], ZoneNames::HAND), {&move}, zone(players[1], ZoneNames::DECK), 0, 0);
    }
    const int hand0 = handSize(players[0]);
    const int library0 = int(zone(players[0], ZoneNames::DECK)->getCards().size());
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    const Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_MODE);
    ASSERT_GE(ask.prompt().options_size(), 3);
    GameEventStorage done;
    const Response::ResponseCode picked = answer(players[0], ask.prompt().prompt_id(), {0, 1}, done);
    QStringList gaps;
    for (const gaplog::GapRecord &gap : game->gapRecorder().snapshot().gaps) {
        gaps << gap.code + QStringLiteral(": ") + gap.detail;
    }
    ASSERT_EQ(picked, Response::RespOk) << gaps.join(" | ").toStdString();
    EXPECT_EQ(handSize(players[0]), hand0) << "discards the hand and draws as many";
    EXPECT_EQ(int(zone(players[0], ZoneNames::DECK)->getCards().size()), library0 - hand0);
    EXPECT_EQ(handSize(players[1]), 0) << "an empty hand draws nothing";
    for (int i = 0; i < 2; ++i) {
        for (Server_Card *card : zone(players[i], ZoneNames::TABLE)->getCards()) {
            EXPECT_EQ(card->getDamage(), 2);
        }
    }
    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(players[0], undoEvents), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand0);
    EXPECT_EQ(int(zone(players[0], ZoneNames::DECK)->getCards().size()), library0);
}

TEST_F(RepeatEachTest, CharmModeLoopStaysManualWhenASiblingModeRemembers)
{
    startGame();
    put(players[0], "Forest", ZoneNames::HAND);
    CAST(spell, "Test Charm Dirty", players[0]);
    const int hand = handSize(players[0]);
    GameEventStorage ges;
    const Response::ResponseCode code = resolve(players[0], spell, ges);
    if (code == Response::RespOk && requestOf(ges).prompt().kind() == ServerInfo_Prompt::PICK_MODE) {
        GameEventStorage done;
        EXPECT_NE(answer(players[0], requestOf(ges).prompt().prompt_id(), {0, 1}, done), Response::RespOk);
    }
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(RepeatEachTest, ADrawAfterAnUnclearedLoopStaysManual)
{
    startGame();
    put(players[0], "Forest", ZoneNames::HAND);
    const int hand = handSize(players[0]);
    Server_Card *spell = put(players[0], "Test Uncleaned Loop", ZoneNames::STACK);
    ASSERT_NE(spell, nullptr);
    GameEventStorage ges;
    EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk);
    EXPECT_EQ(handSize(players[0]), hand);
}

TEST_F(RepeatEachTest, RememberedAmountsWithoutAProducerOrCleanupStayManual)
{
    startGame();
    for (int i = 0; i < 2; ++i) {
        put(players[i], "Forest", ZoneNames::HAND);
    }
    int hand[2] = {handSize(players[0]), handSize(players[1])};
    for (const char *name : {"Test No Wheel", "Test Leaky Wheel"}) {
        Server_Card *spell = put(players[0], name, ZoneNames::STACK);
        ASSERT_NE(spell, nullptr);
        GameEventStorage ges;
        EXPECT_NE(resolve(players[0], spell, ges), Response::RespOk) << name;
        EXPECT_EQ(handSize(players[0]), hand[0]) << name;
        EXPECT_EQ(handSize(players[1]), hand[1]) << name;
    }
}

TEST_F(RepeatEachTest, UnlessPayerRememberedIsTheIterationPlayer)
{
    startGame();
    put(players[1], "Test Bear");
    CAST(spell, "Test Tariff", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    EXPECT_EQ(game->getPendingResolve()->responderId, players[1]->getPlayerId())
        << "the iteration's player pays, not the caster";
    answerAll(game, players, 2, 1); // decline: sacrifice
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getLifeTotal(), 40);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 1);
}

TEST_F(RepeatEachTest, UnlessPayerRememberedPaysAndKeepsTheCreature)
{
    startGame();
    put(players[1], "Test Bear");
    CAST(spell, "Test Tariff", players[0]);
    GameEventStorage ges;
    ASSERT_EQ(resolve(players[0], spell, ges), Response::RespOk);
    ASSERT_NE(game->getPendingResolve(), nullptr);
    answerAll(game, players, 2, 0); // pay 1 life
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(players[1]->getLifeTotal(), 39);
    EXPECT_EQ(zone(players[1], ZoneNames::GRAVE)->getCards().size(), 0);
}

TEST_F(RepeatEachTest, SylvanLibraryOrdersTheChosenCardsThenPaysOrPutsBack)
{
    NEED_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    put(p, "Sylvan Library");
    // One card in hand from before this turn, one drawn earlier this turn through the draw path.
    Server_Card *old = put(p, "Test Bear", ZoneNames::HAND);
    ASSERT_NE(old, nullptr);
    game->setActivePlayer(p->getPlayerId());
    game->setActivePhase(2); // draw step
    GameEventStorage earlyDraw;
    ASSERT_EQ(p->drawCards(earlyDraw, 1), Response::RespOk);
    const int handBefore = handSize(p);
    Server_CardZone *stack = zone(p, ZoneNames::STACK);
    ASSERT_EQ(stack->getCards().size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, stack->getCards().last(), ges), Response::RespOk);

    // "You may draw two additional cards": pay the draw.
    Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::UNLESS_PAY);
    GameEventStorage next;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, next), Response::RespOk);
    ask = requestOf(next);

    // Choose two of the three cards drawn this turn; the card from an earlier turn is not offered.
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    ASSERT_EQ(ask.prompt().options_size(), 3);
    for (int i = 0; i < ask.prompt().options_size(); ++i) {
        EXPECT_NE(ask.prompt().options(i).card_id(), old->getId());
    }
    const int firstId = ask.prompt().options(0).card_id();
    const int secondId = ask.prompt().options(1).card_id();
    GameEventStorage afterChoose;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0, 1}, afterChoose), Response::RespOk);
    ask = requestOf(afterChoose);

    // Order them: the second chosen card first.
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::ORDER_CARDS);
    for (const auto &option : ask.prompt().options()) {
        // the chosen cards are named where they will be: in the hand
        EXPECT_EQ(option.zone_name(), ZoneNames::HAND);
        EXPECT_TRUE(option.card_id() == firstId || option.card_id() == secondId);
        if (option.has_card()) {
            EXPECT_EQ(option.card().id(), option.card_id());
        }
    }
    GameEventStorage afterOrder;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {1, 0}, afterOrder), Response::RespOk);
    ask = requestOf(afterOrder);

    // Pay 4 life for the first of the order, decline for the second (it goes on top of the library).
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::UNLESS_PAY);
    GameEventStorage afterPay;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, afterPay), Response::RespOk);
    ask = requestOf(afterPay);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::UNLESS_PAY);
    GameEventStorage afterDecline;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {1}, afterDecline), Response::RespOk);

    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p->getLifeTotal(), 36);
    const QList<Server_Card *> library = zone(p, ZoneNames::DECK)->getCards();
    ASSERT_FALSE(library.isEmpty());
    EXPECT_EQ(library.first()->getId(), firstId) << "the declined card is on top of the library";
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCard(firstId), nullptr);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(secondId), nullptr);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(old->getId()), nullptr);
    EXPECT_EQ(handSize(p), handBefore + 2 - 1);

    GameEventStorage undoEvents;
    ASSERT_EQ(undoResolve(p, undoEvents), Response::RespOk);
    EXPECT_EQ(p->getLifeTotal(), 40);
    EXPECT_EQ(handSize(p), handBefore);
}

TEST_F(RepeatEachTest, SylvanLibraryCancelledAfterShowingTheDrawStillDraws)
{
    NEED_SCRIPTS();
    // Cancel at the pick (0 answers after the draw), order (1) and pay (2) questions in turn.
    for (int answered = 0; answered < 3; ++answered) {
        SCOPED_TRACE(answered);
        if (answered > 0) {
            TearDown();
            SetUp();
        }
        startGame();
        Server_Player *p = players[0];
        put(p, "Sylvan Library");
        // a card drawn earlier this turn, so there is a choice to ask
        game->setActivePlayer(p->getPlayerId());
        GameEventStorage earlyDraw;
        ASSERT_EQ(p->drawCards(earlyDraw, 1), Response::RespOk);
        game->setActivePhase(2); // draw step
        const int handBefore = handSize(p);
        const QList<Server_Card *> top = zone(p, ZoneNames::DECK)->getCards().mid(0, 2);
        const int topIds[] = {top.at(0)->getId(), top.at(1)->getId()};
        GameEventStorage ges;
        ASSERT_EQ(resolve(p, zone(p, ZoneNames::STACK)->getCards().last(), ges), Response::RespOk);
        Event_PromptRequest ask = requestOf(ges);
        GameEventStorage picking;
        ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, picking), Response::RespOk); // pay the draw
        ask = requestOf(picking);
        ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
        GameEventStorage ordering, paying;
        if (answered > 0) {
            ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {1, 2}, ordering), Response::RespOk);
            ask = requestOf(ordering);
            ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::ORDER_CARDS);
        }
        if (answered > 1) {
            ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0, 1}, paying), Response::RespOk);
            ask = requestOf(paying);
            ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::UNLESS_PAY);
            EXPECT_NE(ask.prompt().text().find("(for "), std::string::npos) << ask.prompt().text();
            // The card is in the hand, so only its holder reads which one it is.
            const std::string others = othersRequestOf(paying).prompt().text();
            EXPECT_FALSE(others.empty());
            EXPECT_EQ(others.find("(for "), std::string::npos) << others;
        }
        GameEventStorage cancelled;
        game->cancelPromptFor(p->getPlayerId(), cancelled);
        EXPECT_EQ(game->getPendingResolve(), nullptr);
        EXPECT_EQ(handSize(p), handBefore + 2);
        for (int id : topIds) {
            EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(id), nullptr);
        }
    }
}

TEST_F(RepeatEachTest, APaymentForAHiddenCardNamesItOnlyToItsHolder)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Bear", ZoneNames::HAND), nullptr);
    ASSERT_NE(put(p, "Forest", ZoneNames::HAND), nullptr); // a second card, so the choice is asked
    CAST(spell, "Test Hand Toll", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest pick = requestOf(ges);
    ASSERT_EQ(pick.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    unsigned bear = 0;
    while (int(bear) < pick.prompt().options_size() && pick.prompt().options(int(bear)).label() != "Test Bear") {
        ++bear;
    }
    ASSERT_LT(int(bear), pick.prompt().options_size());
    GameEventStorage paying;
    ASSERT_EQ(answer(p, pick.prompt().prompt_id(), {bear}, paying), Response::RespOk);
    ASSERT_EQ(requestOf(paying).prompt().kind(), ServerInfo_Prompt::UNLESS_PAY);
    EXPECT_NE(requestOf(paying).prompt().text().find("(for Test Bear)"), std::string::npos);
    const std::string others = othersRequestOf(paying).prompt().text();
    EXPECT_FALSE(others.empty());
    EXPECT_EQ(others.find("Test Bear"), std::string::npos) << others;
}

TEST_F(RepeatEachTest, APaymentForAPermanentNamesItToEveryone)
{
    startGame();
    Server_Player *p = players[0];
    ASSERT_NE(put(p, "Test Bear"), nullptr);
    ASSERT_NE(put(p, "Test Bear"), nullptr); // a second creature, so the choice is asked
    CAST(spell, "Test Field Toll", p);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, spell, ges), Response::RespOk);
    const Event_PromptRequest pick = requestOf(ges);
    ASSERT_EQ(pick.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    GameEventStorage paying;
    ASSERT_EQ(answer(p, pick.prompt().prompt_id(), {0}, paying), Response::RespOk);
    ASSERT_EQ(requestOf(paying).prompt().kind(), ServerInfo_Prompt::UNLESS_PAY);
    EXPECT_NE(othersRequestOf(paying).prompt().text().find("(for Test Bear)"), std::string::npos)
        << othersRequestOf(paying).prompt().text();
}

TEST_F(RepeatEachTest, SylvanLibraryAtLowLifeOffersOnlyThePaymentLeft)
{
    // The passes are asked up front: at 5 life, paying 4 for the first card leaves too little for the second, so the
    // second is not offered and goes back on top of the library.
    NEED_SCRIPTS();
    startGame();
    Server_Player *p = players[0];
    put(p, "Sylvan Library");
    GameEventStorage lifeEvents;
    p->changeLife(5 - p->getLifeTotal(), lifeEvents);
    game->setActivePlayer(p->getPlayerId());
    game->setActivePhase(2); // draw step
    GameEventStorage earlyDraw;
    ASSERT_EQ(p->drawCards(earlyDraw, 1), Response::RespOk);
    Server_CardZone *stack = zone(p, ZoneNames::STACK);
    ASSERT_EQ(stack->getCards().size(), 1);
    GameEventStorage ges;
    ASSERT_EQ(resolve(p, stack->getCards().last(), ges), Response::RespOk);

    Event_PromptRequest ask = requestOf(ges);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::UNLESS_PAY);
    GameEventStorage next;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, next), Response::RespOk);
    ask = requestOf(next);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::PICK_CARDS);
    const int firstId = ask.prompt().options(0).card_id();
    const int secondId = ask.prompt().options(1).card_id();
    GameEventStorage afterChoose;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0, 1}, afterChoose), Response::RespOk);
    ask = requestOf(afterChoose);
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::ORDER_CARDS);
    GameEventStorage afterOrder;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0, 1}, afterOrder), Response::RespOk);
    ask = requestOf(afterOrder);

    // Pay 4 life for the first; the second is not asked.
    ASSERT_EQ(ask.prompt().kind(), ServerInfo_Prompt::UNLESS_PAY);
    GameEventStorage afterPay;
    ASSERT_EQ(answer(p, ask.prompt().prompt_id(), {0}, afterPay), Response::RespOk);
    EXPECT_EQ(game->getPendingResolve(), nullptr);
    EXPECT_EQ(p->getLifeTotal(), 1);
    EXPECT_NE(zone(p, ZoneNames::HAND)->getCard(firstId), nullptr);
    EXPECT_EQ(zone(p, ZoneNames::HAND)->getCard(secondId), nullptr);
    const QList<Server_Card *> library = zone(p, ZoneNames::DECK)->getCards();
    ASSERT_FALSE(library.isEmpty());
    EXPECT_EQ(library.first()->getId(), secondId);
}
