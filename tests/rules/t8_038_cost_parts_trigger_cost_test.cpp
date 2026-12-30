// t8-038: the shared cost-part reader. `Mana<...>` is mana and joins the mana cost (a `\NumTimes` repeat is
// multiplied out only when its count is a literal); the kinds nothing pays yet stay manual with the trigger-cost
// reason instead of running free. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>

using namespace rules;

namespace
{
const char *kEnters = "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | "
                      "Execute$ TrigX | TriggerDescription$ x\n";
const char *kAttacks = "T:Mode$ Attacks | ValidCard$ Card.Self | Execute$ TrigX | TriggerDescription$ x\n";

QStringList reasonsOf(const char *trigger, const char *execute, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") +
                         QString::fromLatin1(trigger) + QStringLiteral("SVar:TrigX:") + QString::fromLatin1(execute) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const CardFace face = CardScript::parse(text).faces[0];
    return face.triggers.isEmpty() ? QStringList{QStringLiteral("(no trigger)")}
                                   : checkTriggerLine(face, face.triggers[0]);
}

bool triggerSupported(const char *trigger, const char *execute, const char *extra = "")
{
    return reasonsOf(trigger, execute, extra).isEmpty();
}

UnlessSpec specOf(const char *cost, const char *extra = "")
{
    QMap<QString, QString> svars = {{QStringLiteral("X"), QStringLiteral("Count$Valid Artifact.YouCtrl")},
                                    {QStringLiteral("NumTimes"), QStringLiteral("Count$Valid Artifact.YouCtrl")}};
    // The SVar lines of the script override the defaults, so a test can name a different count.
    for (const QString &line : QString::fromLatin1(extra).split(QLatin1Char('\n'), Qt::SkipEmptyParts)) {
        if (!line.startsWith(QLatin1String("SVar:"))) {
            continue;
        }
        const QString body = line.mid(5);
        const int colon = body.indexOf(QLatin1Char(':'));
        if (colon > 0) {
            svars.insert(body.left(colon), body.mid(colon + 1));
        }
    }
    const ScriptAbility link = UnlessSpec::fromTriggerCost(
        ScriptAbility::parse(QStringLiteral("AB$ Draw | Cost$ %1").arg(QString::fromLatin1(cost))));
    return UnlessSpec::parse(link, &svars);
}

/// A trigger whose cost stays manual: it names the whole cost, so the trigger never runs for free.
void expectManual(const char *trigger, const char *cost, const char *extra = "")
{
    const QByteArray execute =
        QByteArrayLiteral("AB$ Draw | NumCards$ 1 | Cost$ ") + QByteArray(cost) + QByteArray(extra);
    const QStringList reasons = reasonsOf(trigger, execute.constData());
    EXPECT_TRUE(reasons.join(QLatin1Char(' ')).contains(QStringLiteral("trigger-cost:") + QString::fromLatin1(cost)))
        << cost << " -> " << reasons.join(QLatin1Char(',')).toStdString();
    EXPECT_FALSE(specOf(cost, extra).isSupported()) << cost;
}
} // namespace

TEST(T8CostPartsTriggerCost, LiteralManaPartJoinsTheManaCost)
{
    // `Mana<1 G>` is the mana cost 1 G, paid from the pool like the same cost written `1 G`.
    const UnlessSpec spec = specOf("Mana<1 G>");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    EXPECT_FALSE(spec.hasPart);
    EXPECT_EQ(spec.cost.mana.manaValue(), 2);
    EXPECT_EQ(spec.cost.mana.coloredCount(QLatin1Char('G')), 1);
    EXPECT_TRUE(spec.paymentLinks().isEmpty());
    EXPECT_TRUE(triggerSupported(kEnters, "AB$ Draw | NumCards$ 1 | Cost$ Mana<1 G>"));
    EXPECT_TRUE(triggerSupported(kAttacks, "AB$ Draw | NumCards$ 1 | Cost$ Mana<2 R>"));
}

TEST(T8CostPartsTriggerCost, ManaPartWithALiteralRepeatIsMultiplied)
{
    // `Mana<1 G\NumTimes>` with NumTimes a literal 2 is 1 G twice.
    const UnlessSpec spec = specOf("Mana<1 G\\NumTimes>", "SVar:NumTimes:2\n");
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    EXPECT_EQ(spec.cost.mana.manaValue(), 4);
    EXPECT_EQ(spec.cost.mana.coloredCount(QLatin1Char('G')), 2);
    EXPECT_TRUE(triggerSupported(kEnters, "AB$ Draw | NumCards$ 1 | Cost$ Mana<1 G\\NumTimes>", "SVar:NumTimes:2\n"));
}

TEST(T8CostPartsTriggerCost, ManaPartRepeatFromAnSVarStaysManual)
{
    // A count the parse can't turn into a number needs the count at payment time, which the mana path does not read.
    expectManual(kEnters, "Mana<1 G\\NumTimes>", "SVar:NumTimes:Count$Valid Artifact.YouCtrl\n");
    expectManual(kEnters, "Mana<G\\NumTimes>", "SVar:NumTimes:Count$Valid Artifact.YouCtrl\n");
}

TEST(T8CostPartsTriggerCost, AnnouncedXThroughAManaPart)
{
    // `Mana<X R>` has the X shard the trigger's own `SVar:X:Count$xPaid` prices, like `Cost$ X R`.
    const UnlessSpec paid = specOf("Mana<X R>", "SVar:X:Count$xPaid\n");
    EXPECT_TRUE(paid.isSupported()) << paid.unsupported.join(',').toStdString();
    EXPECT_TRUE(paid.manaX);
    // An X read from elsewhere (the card's power) is not announced, so it stays manual.
    expectManual(kEnters, "Mana<X R>", "SVar:X:Count$CardPower\n");
}

TEST(T8CostPartsTriggerCost, ChoiceOfTwoPaymentsIsReadOnlyForTheTriggerCost)
{
    // t8-838: Forage is a choice between two payments; the server asks which when it pays a trigger's own cost.
    const UnlessSpec forage = specOf("Forage");
    EXPECT_TRUE(forage.isSupported()) << forage.unsupported.join(',').toStdString();
    EXPECT_EQ(forage.paymentLinks().size(), 1);
    // Beholding one card is one ChooseCard over the hand and the battlefield since #2543; beholding more stays manual.
    const UnlessSpec behold = specOf("Behold<1/Dragon>");
    EXPECT_TRUE(behold.isSupported()) << behold.unsupported.join(',').toStdString();
    EXPECT_EQ(behold.paymentLinks().size(), 1);
    expectManual(kEnters, "Behold<2/Dragon>");
}

TEST(T8CostPartsTriggerCost, CollectEvidenceTakesACountedAmount)
{
    // The amount is worked out when the cost is paid, like PayLife<X> (#4219), also after another supported part.
    const char *counted = "SVar:X:Count$Valid Artifact.YouCtrl\n";
    for (const char *cost : {"CollectEvidence<X>", "ExileAnyGrave<1/Card.TriggeredNewCard> CollectEvidence<X>"}) {
        const UnlessSpec spec = specOf(cost, counted);
        EXPECT_TRUE(spec.isSupported()) << cost << ": " << spec.unsupported.join(',').toStdString();
    }
    EXPECT_TRUE(triggerSupported(kEnters, "AB$ Draw | NumCards$ 1 | Cost$ CollectEvidence<X>", counted));
    // An X nothing defines stays manual.
    EXPECT_FALSE(triggerSupported(kEnters, "AB$ Draw | NumCards$ 1 | Cost$ CollectEvidence<X>"));
}

TEST(T8CostPartsTriggerCost, RememberedPicksStayManual)
{
    expectManual(kEnters, "Exile<X/Creature.IsRemembered/Tetravite>", "SVar:X:Count$Valid Artifact.YouCtrl\n");
    expectManual(kEnters, "ExiledMoveToGrave<1/Card.YouOwn/card>");
    // One supported part followed by an unread one is refused as a whole, naming the whole cost.
    expectManual(kEnters, "ExileAnyGrave<1/Card.TriggeredNewCard> ExiledMoveToGrave<1/Card.YouOwn/card>");
}

TEST(T8CostPartsTriggerCost, ACounterSelectorStaysManualAndTheTriggeredAttackerIsRead)
{
    expectManual(kAttacks, "RemoveAnyCounter<3/QUEST/Permanent/permanents>");
    // Saw, read since #3456; attached_by_trigger_test pays it. An unknown word beside it still refuses the cost.
    EXPECT_TRUE(triggerSupported(kAttacks, "AB$ Draw | Cost$ Sac<1/Permanent.Other+NotDefinedTriggeredAttacker/"
                                           "permanent other than the triggered attacker or CARDNAME>"));
    expectManual(kAttacks, "Sac<1/Permanent.Other+NotDefinedParentTarget/another permanent>");
}

TEST(T8CostPartsTriggerCost, DrawAmountFromTriggeredPlayersNeedsADamageTrigger)
{
    // Read since #3475 (Hordewing Skaab): the players the trigger's damage batch hit.
    const char *count = "SVar:X:TriggeredPlayersTargets$Amount\n";
    const char *execute = "AB$ Discard | Cost$ Draw<X/You> | Defined$ You | Mode$ TgtChoose | NumCards$ X";
    const char *damage = "T:Mode$ DamageAll | ValidSource$ Creature.Zombie+YouCtrl | ValidTarget$ Opponent | "
                         "CombatDamage$ True | TriggerZones$ Battlefield | Execute$ TrigX | OptionalDecider$ You | "
                         "TriggerDescription$ x\n";
    const UnlessSpec spec = specOf("Draw<X/You>", count);
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    EXPECT_TRUE(triggerSupported(damage, execute, count))
        << reasonsOf(damage, execute, count).join(QLatin1Char(',')).toStdString();
    // An enters trigger records no damaged players, so the same cost stays manual there.
    EXPECT_FALSE(triggerSupported(kEnters, execute, count));
}

TEST(T8CostPartsTriggerCost, TheFormsAlreadyPaidStillAre)
{
    // The shared table keeps every earlier form: a part paid through its payment link, and an SVar amount.
    const QList<QPair<QString, QString>> paid = {
        {QStringLiteral("Sac<1/Creature/creature>"), QString()},
        {QStringLiteral("Discard<1/Card>"), QString()},
        {QStringLiteral("PayLife<2>"), QString()},
        {QStringLiteral("Draw<1/You>"), QString()},
        {QStringLiteral("RemoveAnyCounter<1/Any/CARDNAME/this creature>"), QString()},
        {QStringLiteral("ExileAnyGrave<1/Card.TriggeredNewCard>"), QString()},
    };
    for (const auto &each : paid) {
        const QByteArray extra = each.second.toLatin1();
        const UnlessSpec spec = specOf(each.first.toLatin1().constData(), extra.constData());
        EXPECT_TRUE(spec.isSupported()) << each.first.toStdString() << " -> "
                                        << spec.unsupported.join(',').toStdString();
    }
}
