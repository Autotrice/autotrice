// S3a1: UnlessCost paid by other players (the target's controller, the defending player) and a life cost per counter.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>

using namespace rules;

namespace
{
FaceSupport check(const char *ability, const char *types = "Sorcery")
{
    const QString body = QString::fromLatin1(ability);
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:%1\n%2%3\n")
                             .arg(QString::fromLatin1(types),
                                  body.startsWith(QLatin1String("T:")) ? QString() : QStringLiteral("A:"), body);
    return checkSupport(CardScript::parse(text).faces[0]);
}

bool supported(const char *ability)
{
    const FaceSupport s = check(ability);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

UnlessSpec parse(const char *link)
{
    return UnlessSpec::parse(ScriptAbility::parse(QString::fromLatin1(link)));
}
} // namespace

TEST(UnlessPayerSpec, ThisTargetedControllerReadsTheTargetsController)
{
    const UnlessSpec spec = parse(
        "DB$ Counter | TargetType$ Spell | ValidTgts$ Card | UnlessCost$ 3 | UnlessPayer$ ThisTargetedController");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.payer, UnlessSpec::Payer::Targeted);
    EXPECT_TRUE(supported("SP$ Counter | TargetType$ Spell | ValidTgts$ Card | UnlessCost$ 2 | "
                          "UnlessPayer$ ThisTargetedController"));
}

TEST(UnlessPayerSpec, TargetedOrControllerNeedsATargetOnTheLink)
{
    EXPECT_TRUE(supported("SP$ DealDamage | ValidTgts$ Any | NumDmg$ 4 | UnlessCost$ 2 | "
                          "UnlessPayer$ TargetedOrController"));
    const FaceSupport noTarget = check("SP$ Draw | UnlessCost$ 2 | UnlessPayer$ TargetedOrController");
    ASSERT_EQ(noTarget.abilities.size(), 1);
    EXPECT_FALSE(noTarget.abilities[0].supported);
}

TEST(UnlessPayerSpec, DefendingPlayerIsTheAttackedPlayerOfAnAttackTrigger)
{
    const UnlessSpec spec = parse("DB$ Animate | UnlessCost$ Sac<1/Creature> | UnlessPayer$ DefendingPlayer");
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.payer, UnlessSpec::Payer::Defined);
    EXPECT_EQ(spec.payerText, QStringLiteral("TriggeredDefendingPlayer"));

    const FaceSupport attacks =
        check("T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigDraw | TriggerZones$ Battlefield\n"
              "SVar:TrigDraw:DB$ Draw | UnlessCost$ 2 | UnlessPayer$ DefendingPlayer",
              "Creature");
    ASSERT_EQ(attacks.abilities.size(), 1);
    EXPECT_TRUE(attacks.abilities[0].supported) << attacks.abilities[0].reasons.join(",").toStdString();
    // A spell has no attacked player.
    EXPECT_FALSE(supported("SP$ Draw | UnlessCost$ 2 | UnlessPayer$ DefendingPlayer"));
}

TEST(UnlessPayerSpec, LifeCostPerCounterIsOneLifePartOwedPerCounter)
{
    const UnlessSpec spec = parse("DB$ Sacrifice | Defined$ Self | UnlessCost$ PayLife<2> | UnlessPayer$ You | "
                                  "UnlessPerCounter$ AGE");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(",").toStdString();
    EXPECT_EQ(spec.perCounter, QStringLiteral("AGE"));
    EXPECT_TRUE(spec.hasPart);
    EXPECT_EQ(spec.part.amount, 2);
}

TEST(UnlessPayerSpec, OtherCostsPerCounterStayManual)
{
    // A per-counter cost repeats the whole cost, so every part whose payment link reads its amount scales
    // (t8-077: mana plus life, a sacrifice); a part that is not linear and someone else paying do not.
    EXPECT_TRUE(
        parse("DB$ Sacrifice | Defined$ Self | UnlessCost$ 1 PayLife<1> | UnlessPerCounter$ AGE").isSupported());
    EXPECT_TRUE(
        parse("DB$ Sacrifice | Defined$ Self | UnlessCost$ Sac<1/Creature> | UnlessPerCounter$ AGE").isSupported());
    EXPECT_FALSE(
        parse("DB$ Sacrifice | Defined$ Self | UnlessCost$ LifeTotalHalfUp | UnlessPerCounter$ AGE").isSupported());
    EXPECT_FALSE(parse("DB$ Sacrifice | Defined$ Self | UnlessCost$ PayLife<1> | UnlessPayer$ TriggeredPlayer | "
                       "UnlessPerCounter$ AGE")
                     .isSupported());
}

TEST(UnlessPayerSpec, TriggeredSourceControllersAreReadWhereTheTriggerRecordsOne)
{
    EXPECT_EQ(parse("DB$ Draw | UnlessCost$ 1 | UnlessPayer$ TriggeredSourceController").payer,
              UnlessSpec::Payer::Defined);
    // The triggering spell ability's controller is the controller of its source.
    EXPECT_EQ(parse("DB$ Draw | UnlessCost$ 1 | UnlessPayer$ TriggeredSourceSAController").payerText,
              QStringLiteral("TriggeredSourceController"));
    // The controller of a trigger's target is read from the trigger record (automated by #2118).
    const UnlessSpec target = parse("DB$ Draw | UnlessCost$ 1 | UnlessPayer$ TriggeredTargetController");
    EXPECT_TRUE(target.isSupported()) << target.unsupported.join(",").toStdString();
    EXPECT_EQ(target.payer, UnlessSpec::Payer::Defined);
    // The owner of a trigger's attacker is not a payer UnlessSpec reads.
    const UnlessSpec attackerOwner = parse("DB$ Draw | UnlessCost$ 1 | UnlessPayer$ TriggeredAttackerOwner");
    EXPECT_FALSE(attackerOwner.isSupported());
    EXPECT_EQ(attackerOwner.unsupported, QStringList{QStringLiteral("unless:payer:TriggeredAttackerOwner")});
}
