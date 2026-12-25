// t8-721: a trigger cost `Mana<...\NumTimes>` with `Announce$ NumTimes` is paid N times, N announced by the payer and
// carried into the reflexive trigger. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effect_registry.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/unless_spec.h>

using namespace rules;

namespace
{
const char *kEnters = "T:Mode$ ChangesZone | ValidCard$ Card.Self | Origin$ Any | Destination$ Battlefield | "
                      "Execute$ TrigPay | TriggerDescription$ x\n";

QString scriptOf(const QString &cost, const QString &announce, const QString &extra = QString())
{
    return QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Test\nPT:1/1\n") + QString::fromLatin1(kEnters) +
           QStringLiteral("SVar:TrigPay:AB$ ImmediateTrigger | Cost$ %1 | %2 | ConditionCheckSVar$ NumTimes | "
                          "RememberSVarAmount$ NumTimes | Execute$ TrigPut\n"
                          "SVar:TrigPut:DB$ PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ X\n"
                          "SVar:X:Count$TriggerRememberAmount\n")
               .arg(cost, announce) +
           extra;
}

QStringList reasonsOf(const QString &text)
{
    const CardFace face = CardScript::parse(text).faces[0];
    return face.triggers.isEmpty() ? QStringList{QStringLiteral("(no trigger)")}
                                   : checkTriggerLine(face, face.triggers[0]);
}
} // namespace

TEST(T8CostNumTimes, AnnouncedRepeatOfAManaPartIsSupported)
{
    for (const QString &cost : {QStringLiteral("Mana<2 R\\NumTimes>"), QStringLiteral("Mana<1\\NumTimes>"),
                                QStringLiteral("Mana<G\\NumTimes>"), QStringLiteral("Mana<1 W\\NumTimes>")}) {
        const QStringList reasons = reasonsOf(scriptOf(cost, QStringLiteral("Announce$ NumTimes")));
        EXPECT_EQ(reasons.join(QLatin1Char(',')).toStdString(), std::string());
    }
    EXPECT_TRUE(
        reasonsOf(scriptOf(QStringLiteral("Mana<1\\NumTimes>"), QStringLiteral("Announce$ NumTimes | AnnounceMax$ 3")))
            .isEmpty());
}

TEST(T8CostNumTimes, TheSpecPaysTheUnitCostAndAsksForTheCount)
{
    QMap<QString, QString> svars{{QStringLiteral("NumTimes"), QStringLiteral("Count$xPaid")}};
    const UnlessSpec spec = UnlessSpec::parse(
        UnlessSpec::fromTriggerCost(ScriptAbility::parse(
            QStringLiteral("AB$ ImmediateTrigger | Cost$ Mana<2 R\\NumTimes> | Announce$ NumTimes | AnnounceMax$ 3"))),
        &svars);
    EXPECT_TRUE(spec.isSupported()) << spec.unsupported.join(',').toStdString();
    EXPECT_TRUE(spec.manaTimes);
    EXPECT_EQ(spec.timesMax, 3);
    EXPECT_EQ(spec.cost.mana.manaValue(), 3); // one payment; the server multiplies it by the announced count
}

TEST(T8CostNumTimes, WithoutAnAnnounceTheRepeatStaysManual)
{
    const QStringList reasons =
        reasonsOf(scriptOf(QStringLiteral("Mana<1\\NumTimes>"), QStringLiteral("Secondary$ True")));
    EXPECT_FALSE(reasons.isEmpty());
}

TEST(T8CostNumTimes, AnAnnounceThatNamesAnotherCountIsRefused)
{
    const QStringList reasons = reasonsOf(scriptOf(QStringLiteral("Mana<1\\NumTimes>"), QStringLiteral("Announce$ Y"),
                                                   QStringLiteral("SVar:Y:Count$xPaid\n")));
    EXPECT_FALSE(reasons.isEmpty());
}
