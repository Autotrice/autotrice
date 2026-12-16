// A6: Live power and toughness on animated permanents: A6: Live power and toughness on animated permanents
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/animate_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

// A made-up land that animates itself with a live count (a staticAbilities$ SetPower$ X line).
const char *kLive =
    "Animate | Defined$ Self | Types$ Creature | staticAbilities$ St\n"
    "SVar:St:Mode$ Continuous | AffectedDefined$ Self | EffectZone$ Battlefield | SetPower$ X | SetToughness$ X\n"
    "SVar:X:Count$Valid Land.YouCtrl\n";

AnimateSpec parseLive(const QString &lines)
{
    const CardScript script = CardScript::parse(QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + lines);
    return AnimateSpec::parse(ScriptAbility::parse(QStringLiteral("SP$ ") + lines.section('\n', 0, 0)),
                              script.faces[0].svars);
}

TEST(LiveAnimatePtSpecTest, LiveCountOnTheStaticIsKeptAsAnExpressionAndSupported)
{
    const QString text = QString::fromLatin1(kLive);
    const char *line = kLive;
    EXPECT_TRUE(supported(line));
    const AnimateSpec spec = parseLive(text);
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_TRUE(spec.livePower);
    EXPECT_TRUE(spec.liveToughness);
    EXPECT_FALSE(spec.livePtCda);
    EXPECT_TRUE(spec.powerExpr.isSupported());
}

TEST(LiveAnimatePtSpecTest, AnimateLinesOwnCountStaysWorkedOutOnce)
{
    const AnimateSpec spec = parseLive(
        QStringLiteral("Animate | Defined$ Self | Power$ X | Toughness$ X\nSVar:X:Count$Valid Land.YouCtrl\n"));
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_FALSE(spec.livePower);
    EXPECT_FALSE(spec.liveToughness);
}

TEST(LiveAnimatePtSpecTest, CharacteristicDefiningLineWithoutAffectedIsLiveAndLayer7a)
{
    const char *line =
        "Animate | ValidTgts$ Land | Types$ Creature | Duration$ Permanent | staticAbilities$ St\n"
        "SVar:St:Mode$ Continuous | EffectZone$ All | CharacteristicDefining$ True | SetPower$ X | SetToughness$ X\n"
        "SVar:X:Count$Valid Land.YouCtrl\n";
    EXPECT_TRUE(supported(line));
    const AnimateSpec spec = parseLive(QString::fromLatin1(line));
    EXPECT_TRUE(spec.livePtCda);
    EXPECT_TRUE(spec.livePower && spec.liveToughness);
}

TEST(LiveAnimatePtSpecTest, OtherFormsStayManual)
{
    // a characteristic-defining line sets both sides
    EXPECT_FALSE(supported("Animate | Defined$ Self | staticAbilities$ St\n",
                           "SVar:St:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ X\n"
                           "SVar:X:Count$Valid Land.YouCtrl\n"));
    // a plain number is not a count
    EXPECT_FALSE(
        supported("Animate | Defined$ Self | staticAbilities$ St\n",
                  "SVar:St:Mode$ Continuous | CharacteristicDefining$ True | SetPower$ 2 | SetToughness$ 2\n"));
    // a count that reads the target has no target to read when the static is re-evaluated
    EXPECT_FALSE(supported("Animate | ValidTgts$ Creature | staticAbilities$ St\n",
                           "SVar:St:Mode$ Continuous | AffectedDefined$ Self | SetPower$ X | SetToughness$ X\n"
                           "SVar:X:Targeted$CardManaCost\n"));
    // a static that affects other permanents stays manual
    EXPECT_FALSE(supported("Animate | Defined$ Self | staticAbilities$ St\n",
                           "SVar:St:Mode$ Continuous | Affected$ Creature.Other | SetPower$ X | SetToughness$ X\n"
                           "SVar:X:Count$Valid Land.YouCtrl\n"));
}
