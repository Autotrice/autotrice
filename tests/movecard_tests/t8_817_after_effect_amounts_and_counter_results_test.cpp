/** @file t8_817_after_effect_amounts_and_counter_results_test.cpp
 *  @brief T8-817: cards whose later link reads what an earlier link did (damage, token, dig, charm).
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
const char *kChandra =
    "Name:Chandra, Fire of Kaladesh\n"
    "ManaCost:1 R R\n"
    "Types:Legendary Creature Human Shaman\n"
    "PT:2/2\n"
    "T:Mode$ SpellCast | ValidCard$ Card.Red | ValidActivatingPlayer$ You | TriggerZones$ Battlefield | Execute$ "
    "TrigUntap | TriggerDescription$ Whenever you cast a red spell, untap CARDNAME.\n"
    "SVar:TrigUntap:DB$ Untap | Defined$ Self\n"
    "A:AB$ DealDamage | Cost$ T | ValidTgts$ Player,Planeswalker | TgtPrompt$ Select target player or planeswalker | "
    "NumDmg$ 1 | SubAbility$ DBTransform | AILogic$ PingAfterAttack | SpellDescription$ CARDNAME deals 1 damage to "
    "target player or planeswalker. If NICKNAME has dealt 3 or more damage this turn, exile her, then return her to "
    "the battlefield transformed under her owner's control.\n"
    "SVar:DBTransform:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | RememberChanged$ True | SubAbility$ "
    "DBReturn | ConditionCheckSVar$ X | ConditionSVarCompare$ GE3 | StackDescription$ If CARDNAME has dealt 3 or more "
    "damage this turn, exile her, then return her to the battlefield transformed under her owner's control.\n"
    "SVar:DBReturn:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield | Transformed$ True "
    "| SubAbility$ DBCleanup | StackDescription$ None\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:X:Count$TotalDamageDoneByThisTurn\n";

const char *kInferno =
    "Name:Impossible Inferno\n"
    "ManaCost:4 R\n"
    "Types:Instant\n"
    "A:SP$ DealDamage | ValidTgts$ Creature | NumDmg$ 6 | SubAbility$ DBDig | SpellDescription$ CARDNAME deals 6 "
    "damage to target creature. Delirium — If there are four or more card types among cards in your graveyard, exile "
    "the top card of your library. You may play it until the end of your next turn.\n"
    "SVar:DBDig:DB$ Dig | Condition$ Delirium | Defined$ You | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
    "RememberChanged$ True | SubAbility$ DBEffect\n"
    "SVar:DBEffect:DB$ Effect | RememberObjects$ RememberedCard | StaticAbilities$ STPlay | SubAbility$ DBCleanup | "
    "ForgetOnMoved$ Exile | Duration$ UntilTheEndOfYourNextTurn\n"
    "SVar:STPlay:Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ Exile | Description$ "
    "You may play it until the end of your next turn.\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

const char *kIronMan =
    "Name:Iron Man, Titan of Innovation\n"
    "ManaCost:3 U R\n"
    "Types:Legendary Artifact Creature Human Hero\n"
    "PT:4/4\n"
    "K:Flying\n"
    "K:Haste\n"
    "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigToken | TriggerDescription$ Genius Industrialist — Whenever "
    "NICKNAME attacks, create a Treasure token, then you may sacrifice a noncreature artifact. If you do, search your "
    "library for an artifact card with mana value equal to 1 plus the sacrificed artifact's mana value, put it onto "
    "the battlefield tapped, then shuffle.\n"
    "SVar:TrigToken:DB$ Token | TokenScript$ c_a_treasure_sac | TokenOwner$ You | SubAbility$ DBSacrifice\n"
    "SVar:DBSacrifice:DB$ Sacrifice | SacValid$ Artifact.nonCreature | SacMessage$ noncreature artifact | Optional$ "
    "True | RememberSacrificed$ True | SubAbility$ DBChangeZone\n"
    "SVar:DBChangeZone:DB$ ChangeZone | ConditionDefined$ Remembered | ConditionPresent$ Card | Origin$ Library | "
    "Destination$ Battlefield | ChangeType$ Artifact.cmcEQX | ChangeTypeDesc$ artifact card with mana value equal to 1 "
    "plus the sacrificed artifact's mana value | ChangeNum$ 1 | Tapped$ True | AILogic$ SacAndUpgrade | SubAbility$ "
    "DBCleanup\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:X:Remembered$CardManaCost/Plus.1\n"
    "SVar:AIPreference:SacCost$Artifact\n";

const char *kSzat =
    "Name:Szat's Will\n"
    "ManaCost:4 B\n"
    "Types:Instant\n"
    "A:SP$ Charm | MinCharmNum$ 1 | CharmNum$ Count$Compare Y GE1.2.1 | Choices$ DBOppSac,DBExile | "
    "AdditionalDescription$ . If you control a commander as you cast this spell, you may choose both.\n"
    "SVar:DBOppSac:DB$ RepeatEach | RepeatPlayers$ Player.Opponent | RepeatSubAbility$ DBChooseCard | SubAbility$ "
    "DBSac | SpellDescription$ Each opponent sacrifices a creature they control with the greatest power.\n"
    "SVar:DBChooseCard:DB$ ChooseCard | Defined$ Player.IsRemembered | Choices$ "
    "Creature.greatestPowerControlledByRemembered | ChoiceTitle$ Choose a creature you control with the greatest power "
    "| Mandatory$ True | Reveal$ True | RememberChosen$ True\n"
    "SVar:DBSac:DB$ SacrificeAll | ValidCards$ Card.IsRemembered | SubAbility$ DBCleanup | StackDescription$ None\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True | ClearChosenCard$ True\n"
    "SVar:DBExile:DB$ ChangeZoneAll | ChangeType$ Card.OppCtrl | Origin$ Graveyard | Destination$ Exile | "
    "RememberChanged$ True | SubAbility$ DBToken | SpellDescription$ Exile all cards from all opponents' graveyards, "
    "then create X 0/1 black Thrull creature tokens, where X is the greatest power among creature cards exiled this "
    "way.\n"
    "SVar:DBToken:DB$ Token | TokenScript$ b_0_1_thrull | TokenAmount$ Z | SubAbility$ DBCleanup\n"
    "SVar:Y:Count$Valid Card.IsCommander+YouCtrl\n"
    "SVar:Z:Count$ValidExile Creature.IsRemembered$GreatestCardPower\n";

const char *kTriple =
    "Name:Triple Triad\n"
    "ManaCost:3 R R R\n"
    "Types:Enchantment\n"
    "T:Mode$ Phase | Phase$ Upkeep | TriggerZones$ Battlefield | ValidPlayer$ You | Execute$ TrigExile | "
    "TriggerDescription$ At the beginning of your upkeep, each player exiles the top card of their library. Until end "
    "of turn, you may play the card you own exiled this way and each other card exiled this way with lesser mana value "
    "than it without paying their mana costs.\n"
    "SVar:TrigExile:DB$ Dig | Defined$ Player | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | RememberChanged$ "
    "True | SubAbility$ DBEffect\n"
    "SVar:DBEffect:DB$ Effect | RememberObjects$ RememberedCard | StaticAbilities$ Play | SetChosenNumber$ "
    "Count$ValidExile Card.YouOwn+IsRemembered$CardManaCost | SubAbility$ DBCleanup | ForgetOnMoved$ Exile\n"
    "SVar:Play:Mode$ Continuous | MayPlay$ True | EffectZone$ Command | Affected$ "
    "Card.IsRemembered+YouOwn,Card.IsRemembered+cmcLTX | AffectedZone$ Exile | MayPlayWithoutManaCost$ True | "
    "Description$ Until end of turn, you may play the card you own exiled this way and each other card exiled this way "
    "with lesser mana value than it without paying their mana costs.\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
    "SVar:X:Count$ChosenNumber\n";

const char *kStensia =
    "Name:Stensia Uprising\n"
    "ManaCost:2 R R\n"
    "Types:Enchantment\n"
    "T:Mode$ Phase | Phase$ End of Turn | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigToken | "
    "TriggerDescription$ At the beginning of your end step, create a 1/1 red Human creature token. Then if you control "
    "exactly thirteen permanents, you may sacrifice CARDNAME. When you do, it deals 7 damage to any target.\n"
    "SVar:TrigToken:DB$ Token | TokenScript$ r_1_1_human | SubAbility$ DBSacrifice\n"
    "SVar:DBSacrifice:DB$ Sacrifice | ConditionPresent$ Permanent.YouCtrl | ConditionCompare$ EQ13 | SacValid$ Self | "
    "Optional$ True | RememberSacrificed$ True | SubAbility$ DBImmediateTrig\n"
    "SVar:DBImmediateTrig:DB$ ImmediateTrigger | ConditionDefined$ Remembered | ConditionPresent$ Card | Execute$ "
    "TrigDamage | SubAbility$ DBCleanup | TriggerDescription$ When you sacrifice CARDNAME, it deals 7 damage to any "
    "target.\n"
    "SVar:TrigDamage:DB$ DealDamage | ValidTgts$ Any | NumDmg$ 7\n"
    "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n";

QStringList reasonsOf(const char *script)
{
    QStringList all;
    for (const rules::CardFace &face : rules::CardScript::parse(QString::fromUtf8(script)).faces) {
        for (const auto &ability : rules::checkSupport(face).abilities) {
            all += ability.reasons;
        }
    }
    all.removeDuplicates();
    return all;
}
} // namespace

// Triple Triad: a Dig exiles each player's top card, then an Effect stamps the count of the cards it exiled. The Effect
// is the last link before the Cleanup, so the resolver's pausableChain runs it once the cards are in exile.
TEST(T8817AfterEffect, TripleTriadIsSupported)
{
    EXPECT_EQ(reasonsOf(kTriple).join(',').toStdString(), "");
}

// A non-plain link stays refused when something other than a Cleanup follows it (the resolver would not pause there).
TEST(T8817AfterEffect, ANonPlainCountingLinkWithALinkAfterItStaysManual)
{
    const char *script =
        "Name:Test Dig Effect\nManaCost:R\nTypes:Enchantment\n"
        "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ You | TriggerZones$ Battlefield | Execute$ TrigExile | "
        "TriggerDescription$ x\n"
        "SVar:TrigExile:DB$ Dig | Defined$ Player | DigNum$ 1 | ChangeNum$ All | DestinationZone$ Exile | "
        "RememberChanged$ True | SubAbility$ DBEffect\n"
        "SVar:DBEffect:DB$ Effect | RememberObjects$ RememberedCard | StaticAbilities$ Play | "
        "SetChosenNumber$ Count$ValidExile Card.YouOwn+IsRemembered$CardManaCost | SubAbility$ DBDraw\n"
        "SVar:DBDraw:DB$ Draw | NumCards$ 1 | SubAbility$ DBCleanup\n"
        "SVar:DBCleanup:DB$ Cleanup | ClearRemembered$ True\n"
        "SVar:Play:Mode$ Continuous | MayPlay$ True | EffectZone$ Command | Affected$ Card.IsRemembered+YouOwn | "
        "AffectedZone$ Exile | Description$ x\n";
    EXPECT_TRUE(reasonsOf(script).join(',').contains(QStringLiteral("amount:after-dig")))
        << reasonsOf(script).join(',').toStdString();
}

// The other cards of this slice stay refused with the reason they raise today.
TEST(T8817AfterEffect, TheRestStayManual)
{
    EXPECT_EQ(reasonsOf(kChandra).join(',').toStdString(), "condition:after-dealdamage");
    EXPECT_EQ(reasonsOf(kInferno).join(',').toStdString(), "condition:after-dealdamage");
    EXPECT_EQ(reasonsOf(kIronMan).join(',').toStdString(), "prompt:after-token");
    EXPECT_EQ(reasonsOf(kSzat).join(',').toStdString(), "amount:after-charm");
    EXPECT_EQ(reasonsOf(kStensia).join(',').toStdString(), "condition:after-token,prompt:after-token");
}
