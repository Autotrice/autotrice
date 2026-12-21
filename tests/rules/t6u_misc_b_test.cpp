/**
 * @file t6u_misc_b_test.cpp
 * @brief T6U-MISC-B: mixed families read from shared seams. A delayed trigger written in an SVar registers the
 *        trigger part of the line, and `AddType$ AllNonBasicLandType` is read as a grant the server expands.
 *        Made-up cards in Forge's script syntax.
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/mana_ability.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardFace faceWith(const QString &ability)
{
    return CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n") + ability).faces[0];
}

QStringList reasonsOf(const QString &ability)
{
    const FaceSupport support = checkSupport(faceWith(ability));
    QStringList out = support.vetoReasons;
    for (const AbilitySupport &line : support.abilities) {
        out += line.reasons;
    }
    return out;
}
} // namespace

TEST(T6uMiscB, DelayedTriggerWrittenOnAnAbilityLineIsSupported)
{
    // Doublecast: the trigger the DelayedTrigger makes is written on the A: line itself, and CardScript::parse
    // stores it as a synthetic SVar the offer path reads back.
    const QString ability = QStringLiteral(
        "A:SP$ DelayedTrigger | AILogic$ SpellCopy | Execute$ EffTrigCopy | ThisTurn$ True | Mode$ SpellCast | "
        "ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | SpellDescription$ Copy it.\n"
        "SVar:EffTrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | MayChooseTarget$ True");
    const QStringList reasons = reasonsOf(ability);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

TEST(T6uMiscB, DelayedTriggerInAnAbilitySVarIsSupported)
{
    // Mercurial Spelldancer: the DelayedTrigger is written inside SVar:TrigDelayTrig (an AB$ line), not on an A: line.
    const QString ability = QStringLiteral(
        "T:Mode$ DamageDone | ValidSource$ Card.Self | ValidTarget$ Player | Execute$ TrigDelayTrig\n"
        "SVar:TrigDelayTrig:AB$ DelayedTrigger | Cost$ SubCounter<2/OIL> | AILogic$ SpellCopy | Execute$ "
        "EffTrigCopy | ThisTurn$ True | Mode$ SpellCast | ValidCard$ Instant,Sorcery | ValidActivatingPlayer$ You | "
        "SpellDescription$ Copy it.\n"
        "SVar:EffTrigCopy:DB$ CopySpellAbility | Defined$ TriggeredSpellAbility | MayChooseTarget$ True");
    const QStringList reasons = reasonsOf(ability);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

TEST(T6uMiscB, DelayedTriggerInADbSVarIsSupported)
{
    // In Thrall to the Pit: the DelayedTrigger is a DB$ link of the spell's SubAbility chain. Its `Condition$ Kicked`
    // gates making the trigger and is not part of the trigger line.
    const QString ability = QStringLiteral(
        "A:SP$ GainControl | ValidTgts$ Creature | LoseControl$ EOT | SubAbility$ DelTrig\n"
        "SVar:DelTrig:DB$ DelayedTrigger | Mode$ Phase | Phase$ End of Turn | ValidPlayer$ Player | Condition$ "
        "Kicked | Execute$ TrigSac | RememberObjects$ Targeted\n"
        "SVar:TrigSac:DB$ SacrificeAll | Defined$ DelayTriggerRememberedLKI | Controller$ You");
    const QStringList reasons = reasonsOf(ability);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

TEST(T6uMiscB, CountOfGraveyardCardTypesIsRead)
{
    const QString ability =
        QStringLiteral("A:SP$ GainLife | LifeAmount$ X\nSVar:X:Count$ValidGraveyard Card.YouOwn$CardTypes");
    const QStringList reasons = reasonsOf(ability);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

TEST(T6uMiscB, PlusPrefixedSVarAmountIsRead)
{
    const QString ability = QStringLiteral("A:SP$ GainLife | LifeAmount$ +X\nSVar:X:Number$2");
    const QStringList reasons = reasonsOf(ability);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

TEST(T6uMiscB, AllNonBasicLandTypeIsRead)
{
    const TypeGrant grant = TypeGrant::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Land | AddType$ AllNonBasicLandType")));
    EXPECT_TRUE(grant.supported()) << grant.unsupported.join(',').toStdString();
    // The type list is the server's to expand (it has the library's land types); the grant says what to expand.
    EXPECT_TRUE(grant.allNonBasicLandTypes);
    const TypeGrant basic = TypeGrant::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ Continuous | Affected$ Land | AddType$ AllBasicLandType")));
    EXPECT_TRUE(basic.supported());
    EXPECT_TRUE(basic.types.contains(QStringLiteral("Island")));
    EXPECT_FALSE(basic.allNonBasicLandTypes);
}
