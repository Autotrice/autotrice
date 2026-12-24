/** @file train_t8_620_choice_values_read_from_defined_objects_test.cpp
 *  @brief t8-620: choice values read from defined objects. Pins that the choose-number / choose-type / choose-colour
 *         chains and the `SetChosenNumber$` effects of the slice's cards raise no support reason. Made-up cards
 *         written in Forge's script syntax.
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
QStringList reasonsOf(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromUtf8(text));
    QStringList all;
    for (const rules::CardFace &face : script.faces) {
        const rules::FaceSupport support = rules::checkSupport(face);
        all += support.vetoReasons;
        for (const rules::AbilitySupport &ability : support.abilities) {
            all += ability.reasons;
        }
    }
    return all;
}

struct Case
{
    const char *name;
    const char *script;
};

const Case kSupported[] = {
    {"ChooseTypeThenGainControlAll",
     "Name:Test Peer\nManaCost:3 U\nTypes:Sorcery\n"
     "A:SP$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ Apply\n"
     "SVar:Apply:DB$ GainControl | AllValid$ Creature.ChosenType | NewController$ You | ConditionCheckSVar$ Mine | "
     "ConditionSVarCompare$ GTY\n"
     "SVar:Mine:Count$Valid Creature.ChosenType+YouCtrl\n"
     "SVar:Y:PlayerCountOther$HighestValid Creature.ChosenType+YouCtrl\n"},
    {"ChooseColorThenPreventDamageEffect",
     "Name:Test Strands\nManaCost:2 W\nTypes:Instant\n"
     "A:SP$ ChooseColor | Defined$ You | SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | ReplacementEffects$ RPrevent\n"
     "SVar:RPrevent:Event$ DamageDone | Prevent$ True | ActiveZones$ Command | ValidSource$ Card.ChosenColor\n"},
    {"SetChosenNumberReadByASpellCastTrigger",
     "Name:Test Immolator\nManaCost:3 R\nTypes:Creature Dragon\nPT:2/4\n"
     "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self | Execute$ Note\n"
     "SVar:Note:DB$ StoreSVar | ConditionCheckSVar$ X | SVar$ NotedPower | Type$ CountSVar | Expression$ X | "
     "SubAbility$ DBEffect\n"
     "SVar:NotedPower:Number$0\nSVar:X:Count$CardPower\n"
     "SVar:DBEffect:DB$ Effect | Boon$ True | Duration$ Permanent | Triggers$ Cast | SetChosenNumber$ NotedPower\n"
     "SVar:Cast:Mode$ SpellCast | ValidCard$ Creature | ValidActivatingPlayer$ You | TriggerZones$ Command | "
     "Execute$ Boost\n"
     "SVar:Boost:DB$ Pump | PumpZone$ Stack | Defined$ TriggeredCard | NumAtt$ +Count$ChosenNumber | "
     "Duration$ Perpetual\n"},
    {"SetChosenNumberReadBySelector",
     "Name:Test Bureaucrats\nManaCost:3 W\nTypes:Creature Human\nPT:1/4\n"
     "A:AB$ Effect | Cost$ X T | StaticAbilities$ NoCombat | SetChosenNumber$ X\n"
     "SVar:NoCombat:Mode$ Continuous | Affected$ Creature.cmcEQChosen | AddHiddenKeyword$ CARDNAME can't attack or "
     "block.\n"
     "SVar:X:Count$xPaid\n"},
    {"ExcessDamageStampedForANextSpellTrigger",
     "Name:Test Impact\nManaCost:1 R\nTypes:Sorcery\n"
     "A:SP$ DealDamage | ValidTgts$ Creature,Planeswalker | NumDmg$ 4 | ExcessSVar$ Excess | SubAbility$ DBEffect\n"
     "SVar:DBEffect:DB$ Effect | ConditionCheckSVar$ Excess | SetChosenNumber$ Excess | Triggers$ NextSpell | "
     "Duration$ Permanent\n"
     "SVar:NextSpell:Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | Execute$ Dmg | "
     "OneOff$ True\n"
     "SVar:Dmg:DB$ DealDamage | ValidTgts$ Creature.OppCtrl,Planeswalker.OppCtrl | NumDmg$ X\n"
     "SVar:X:Count$ChosenNumber\n"},
    {"ChooseAnyNumberPaidAsAnUnlessCost",
     "Name:Test Leak\nManaCost:1 U\nTypes:Enchantment Aura\nK:Enchant:Enchantment\n"
     "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ Player.EnchantedController | Execute$ Pay | "
     "TriggerZones$ Battlefield\n"
     "R:Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card.Self | ReplaceWith$ Repl | "
     "PreventionEffect$ True | Secondary$ True\n"
     "SVar:Repl:DB$ ReplaceDamage | Amount$ PaidAmount\n"
     "SVar:Pay:DB$ ChooseNumber | Defined$ EnchantedController | ChooseAnyNumber$ True | SubAbility$ Store\n"
     "SVar:Store:DB$ StoreSVar | SVar$ PaidAmount | Type$ CountSVar | Expression$ Y | UnlessCost$ Y | "
     "UnlessPayer$ EnchantedController | UnlessSwitched$ True | SubAbility$ Dmg\n"
     "SVar:Dmg:DB$ DealDamage | Defined$ EnchantedController | NumDmg$ 2 | SubAbility$ Reset\n"
     "SVar:Reset:DB$ StoreSVar | SVar$ PaidAmount | Type$ Number | Expression$ 0\n"
     "SVar:Y:Count$ChosenNumber\nSVar:PaidAmount:Number$0\n"},
    {"EachPlayerChoosesATypeThenDestroyAllOthers",
     "Name:Test Mercy\nManaCost:2 W\nTypes:Sorcery\n"
     "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ Pick | SubAbility$ Kill\n"
     "SVar:Pick:DB$ ChooseType | Defined$ Player.IsRemembered | Type$ Creature | SubAbility$ Note\n"
     "SVar:Note:DB$ Bookkeeping | RememberAll$ Creature.ChosenType\n"
     "SVar:Kill:DB$ DestroyAll | ValidCards$ Creature.!IsRemembered | NoRegen$ True | SubAbility$ Clean\n"
     "SVar:Clean:DB$ Cleanup | ClearRemembered$ True\n"},
    {"EachPlayerChoosesATypeThenReturnThoseFromGraveyards",
     "Name:Test Bidding\nManaCost:3 B B\nTypes:Sorcery\n"
     "A:SP$ RepeatEach | RepeatPlayers$ Player | RepeatSubAbility$ Pick | SubAbility$ Back\n"
     "SVar:Pick:DB$ ChooseType | Defined$ Player.IsRemembered | Type$ Creature | SubAbility$ Note\n"
     "SVar:Note:DB$ Bookkeeping | RememberAll$ Creature.ChosenType | RememberZone$ Graveyard\n"
     "SVar:Back:DB$ ChangeZoneAll | ChangeType$ Creature.IsRemembered | Origin$ Graveyard | Destination$ Battlefield | "
     "SubAbility$ Clean\n"
     "SVar:Clean:DB$ Cleanup | ClearRemembered$ True\n"},
    {"NameCardFromAListThenPlayACopy",
     "Name:Test Garth\nManaCost:W U B R G\nTypes:Legendary Creature Human Wizard\nPT:5/5\n"
     "A:AB$ NameCard | Cost$ T | Defined$ You | ChooseFromList$ Disenchant,Terror,Regrowth | ExcludeChosen$ True | "
     "SubAbility$ DBCast\n"
     "SVar:DBCast:DB$ Play | CopyFromChosenName$ True | Optional$ True | StackDescription$ None\n"},
};
} // namespace

TEST(T8620ChoiceValues, TheSliceCardsRaiseNoSupportReason)
{
    for (const Case &c : kSupported) {
        EXPECT_TRUE(reasonsOf(c.script).isEmpty()) << c.name << ": " << reasonsOf(c.script).join(", ").toStdString();
    }
}

TEST(T8620ChoiceValues, ASetChosenNumberNobodyReadsStaysManual)
{
    const QStringList reasons = reasonsOf("Name:Test Unread\nTypes:Sorcery\n"
                                          "A:SP$ Effect | SetChosenNumber$ X | StaticAbilities$ S\n"
                                          "SVar:S:Mode$ Foo | Amount$ Count$ChosenNumber\nSVar:X:Count$xPaid\n");
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:Effect.SetChosenNumber.reader")));
}

TEST(T8620ChoiceValues, AChosenTypeReadByAnUnknownLinkStaysManual)
{
    const QStringList reasons = reasonsOf("Name:Test Unknown\nTypes:Sorcery\n"
                                          "A:SP$ ChooseType | Defined$ You | Type$ Creature | SubAbility$ Next\n"
                                          "SVar:Next:DB$ Mill | Defined$ You | NumCards$ 2 | "
                                          "ChangeType$ Creature.ChosenType\n");
    EXPECT_FALSE(reasons.isEmpty());
}
