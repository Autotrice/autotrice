// t8-754: ChangeSpeed (Mode$ Increase|Decrease on a player) and the speed comparisons that gate it.
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasons(const QString &text)
{
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const auto &a : s.abilities) {
        out += a.reasons;
    }
    return out;
}
const QString kHarrier = QStringLiteral(
    "Name:Test\nManaCost:4 U\nTypes:Artifact Creature Robot\nPT:4/4\n"
    "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ TrigChangeZone\n"
    "SVar:TrigChangeZone:DB$ ChangeZone | ValidTgts$ Creature.OppCtrl | Origin$ Battlefield | Destination$ Hand | "
    "SubAbility$ DecreaseSpeed\n"
    "SVar:DecreaseSpeed:DB$ ChangeSpeed | Mode$ Decrease | Defined$ TargetedController | "
    "ConditionCheckSVar$ TargetedController$Speed | "
    "ConditionSVarCompare$ GTPlayerCountDefinedNonTargetedController$HighestSpeed\n");
} // namespace

TEST(T8_754Speed, SpikeshellHarrierIsSupported)
{
    const QStringList r = reasons(kHarrier);
    EXPECT_TRUE(r.isEmpty()) << r.join(", ").toStdString();
}

TEST(T8_754Speed, UnknownModeStaysManual)
{
    QString text = kHarrier;
    text.replace(QStringLiteral("Mode$ Decrease"), QStringLiteral("Mode$ Sideways"));
    EXPECT_FALSE(reasons(text).isEmpty());
}

TEST(T8_754Speed, PlayerGatesAndIncreaseAreSupported)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Instant\nA:SP$ ChangeSpeed | Mode$ Increase | Defined$ You\n");
    const QStringList r = reasons(text);
    EXPECT_TRUE(r.isEmpty()) << r.join(QLatin1Char(' ')).toStdString();
}

// The handler resolves only Defined$ players and never reads a chosen target, so a targeted form stays manual.
TEST(T8_754Speed, TargetedFormStaysManual)
{
    const QString text = QStringLiteral(
        "Name:Test\nManaCost:1\nTypes:Instant\nA:SP$ ChangeSpeed | Mode$ Increase | ValidTgts$ Player\n");
    EXPECT_FALSE(reasons(text).isEmpty());
}
