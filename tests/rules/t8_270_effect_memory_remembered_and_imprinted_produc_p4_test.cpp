/** @file t8_270_effect_memory_remembered_and_imprinted_produc_p4_test.cpp
 *  @brief T8-270 (part 4): effect memory - the Remembered forms ExchangeControl and
 *         SacrificeAll read, and the target an ImmediateTrigger carries into its reflexive chain.
 *         Made-up Forge scripts only.
 *  @ingroup Tests
 */

#include <QString>
#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/control_spec.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

/// Every blocking reason of the first face of @p text, the way the coverage dump collects them.
QStringList faceReasons(const QString &text)
{
    const rules::CardScript script = rules::CardScript::parse(text);
    if (script.faces.isEmpty()) {
        return {QStringLiteral("unparsed")};
    }
    const rules::FaceSupport support = rules::checkSupport(script.faces.first());
    QStringList reasons = support.vetoReasons;
    for (const rules::AbilitySupport &ability : support.abilities) {
        reasons += ability.reasons;
    }
    reasons.removeDuplicates();
    return reasons;
}

} // namespace

// EXCHANGE-CONTROL: two ChooseCard links remember the pair they chose, and ExchangeControl swaps
// them. `Defined$ Remembered` names that pair, which the handler resolves through the shared
// Defined reader (Juxtapose, Karona, False God Avatar).
TEST(T8_270Memory, ExchangeControlReadsTheRememberedPair)
{
    const rules::ControlSpec spec = rules::ControlSpec::parse(
        rules::ScriptAbility::parse(QStringLiteral("DB$ ExchangeControl | Defined$ Remembered")));
    EXPECT_FALSE(spec.reasons.contains(QStringLiteral("defined:Remembered")))
        << spec.reasons.join(QLatin1Char(',')).toStdString();

    const QStringList reasons = faceReasons(
        QStringLiteral("Name:Test Exchange Remembered\nManaCost:3 U\nTypes:Sorcery\n"
                       "A:SP$ ChooseCard | ValidTgts$ Player | Choices$ Creature | ControlledByPlayer$ Chooser "
                       "| Mandatory$ True | RememberChosen$ True | SubAbility$ DBChooseYou\n"
                       "SVar:DBChooseYou:DB$ ChooseCard | Choices$ Creature.YouCtrl | Mandatory$ True "
                       "| RememberChosen$ True | SubAbility$ DBExchangeCreature\n"
                       "SVar:DBExchangeCreature:DB$ ExchangeControl | Defined$ Remembered | SubAbility$ DBClean\n"
                       "SVar:DBClean:DB$ Cleanup | ClearRemembered$ True\n"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("defined:Remembered")))
        << reasons.join(QLatin1Char(',')).toStdString();
}

// REMEMBERED-PARTS: a DelayedTrigger carries the cards its RememberObjects$ names; its Execute chain
// reads them as the remembered set, and SacrificeAll takes the direct set (Dance of the Dead).
TEST(T8_270Memory, SacrificeAllReadsTheDelayedTriggersRememberedCards)
{
    const QStringList reasons = faceReasons(QStringLiteral(
        "Name:Test Delayed Sacrifice\nManaCost:1 B\nTypes:Enchantment Aura\n"
        "A:SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | Defined$ Enchanted "
        "| RememberChanged$ True | SubAbility$ DBAttach\n"
        "SVar:DBAttach:DB$ Attach | Defined$ Remembered | SubAbility$ DBDelay\n"
        "SVar:DBDelay:DB$ DelayedTrigger | Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Battlefield "
        "| Execute$ TrigSacrifice | RememberObjects$ RememberedLKI\n"
        "SVar:TrigSacrifice:DB$ SacrificeAll | Defined$ DirectRemembered\n"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("defined:SacrificeAll.DirectRemembered")))
        << reasons.join(QLatin1Char(',')).toStdString();
}

// A plain chain with no remembered producer keeps the refusal: DirectRemembered is not a memory of
// its own.
TEST(T8_270Memory, SacrificeAllDirectRememberedWithoutAProducerStaysManual)
{
    const QStringList reasons =
        faceReasons(QStringLiteral("Name:Test Lonely Direct Remembered\nManaCost:1 B\nTypes:Sorcery\n"
                                   "A:SP$ SacrificeAll | Defined$ DirectRemembered\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("defined:SacrificeAll.Remembered-without-producer")))
        << reasons.join(QLatin1Char(',')).toStdString();
}

// IMMEDIATE-TRIGGER-TARGET: RememberObjects$ Targeted carries the reflexive link's own target, so the
// target keys belong to the ability (Behemoth of Vault 0) and the Execute chain reads it.
TEST(T8_270Memory, ImmediateTriggerCarriesItsOwnTarget)
{
    EXPECT_EQ(faceReasons(QStringLiteral(
                  "Name:Test Reflex Target\nManaCost:6\nTypes:Artifact Creature Robot\nPT:6/6\n"
                  "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self "
                  "| Execute$ TrigImmediateTrig\n"
                  "SVar:TrigImmediateTrig:DB$ ImmediateTrigger | RememberObjects$ Targeted "
                  "| ValidTgts$ Permanent.nonLand | TgtPrompt$ Select target nonland permanent "
                  "| UnlessCost$ PayEnergy<X> | UnlessPayer$ You | UnlessSwitched$ True | Execute$ TrigDestroy\n"
                  "SVar:TrigDestroy:DB$ Destroy | Defined$ DelayTriggerRememberedLKI\n"
                  "SVar:X:Targeted$CardManaCost\n")),
              QStringList{});
}

// Without a carried target the target keys stay the reflexive link's own unread shape.
TEST(T8_270Memory, ImmediateTriggerTargetKeysNeedACarriedTarget)
{
    const QStringList reasons = faceReasons(
        QStringLiteral("Name:Test Reflex No Carry\nManaCost:6\nTypes:Artifact Creature Robot\nPT:6/6\n"
                       "T:Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Card.Self "
                       "| Execute$ TrigImmediateTrig\n"
                       "SVar:TrigImmediateTrig:DB$ ImmediateTrigger | RememberObjects$ TriggeredCardLKICopy "
                       "| ValidTgts$ Permanent.nonLand | Execute$ TrigDestroy\n"
                       "SVar:TrigDestroy:DB$ Destroy | Defined$ DelayTriggerRememberedLKI\n"));
    EXPECT_TRUE(reasons.contains(QStringLiteral("param:ImmediateTrigger.ValidTgts")))
        << reasons.join(QLatin1Char(',')).toStdString();
}
