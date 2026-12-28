// t8-302 part 3: Mode$ LifeLostAll ValidAmountEach$ <compare>. Each player's loss is its own event the watcher judges,
// so the compare reads that loss exactly as LifeAmount$ does. LifeGained Spell/ValidSource, Sacrificed WhileKeyword,
// Phase UpcomingTurn and ManaAdded ValidSA need engine facts that do not exist yet and stay refused.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

QStringList faceReasons(const QString &lines)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Enchantment\n") + lines;
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList reasons;
    for (const AbilitySupport &ability : support.abilities) {
        reasons.append(ability.reasons);
    }
    reasons.append(support.vetoReasons);
    reasons.removeDuplicates();
    return reasons;
}

QString lostAll(const QString &extra)
{
    return QStringLiteral("T:Mode$ LifeLostAll | ValidPlayer$ Opponent | %1 | TriggerZones$ Battlefield | "
                          "Execute$ TrigDraw\nSVar:TrigDraw:DB$ Draw | NumCards$ 1\n")
        .arg(extra);
}

} // namespace

TEST(T8302LifeLostAll, ValidAmountEachLiteralCompareIsRead)
{
    const QStringList reasons = faceReasons(lostAll(QStringLiteral("ValidAmountEach$ EQ1")));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(QLatin1Char(',')).toStdString();
}

TEST(T8302LifeLostAll, ValidAmountEachIsStoredAsTheLifeAmountCompare)
{
    const CardScript script = CardScript::parse(QStringLiteral("Name:T\nManaCost:1\nTypes:Enchantment\n") +
                                                lostAll(QStringLiteral("ValidAmountEach$ GE3")));
    const TriggerSpec spec = TriggerSpec::parse(script.faces[0].triggers.first());
    EXPECT_TRUE(spec.hasLifeAmount);
    EXPECT_TRUE(spec.lifeAmount.test(3, spec.lifeAmount.value));
    EXPECT_FALSE(spec.lifeAmount.test(2, spec.lifeAmount.value));
}

TEST(T8302LifeLostAll, SVarOperandAndPlainLifeLostStayRefused)
{
    EXPECT_FALSE(faceReasons(lostAll(QStringLiteral("ValidAmountEach$ EQX"))).isEmpty());
    const QString plain = QStringLiteral("T:Mode$ LifeLost | ValidPlayer$ Opponent | ValidAmountEach$ EQ1 | "
                                         "TriggerZones$ Battlefield | Execute$ TrigDraw\n"
                                         "SVar:TrigDraw:DB$ Draw | NumCards$ 1\n");
    EXPECT_FALSE(faceReasons(plain).isEmpty());
}

TEST(T8302StillManual, UnbackedKeysStayRefused)
{
    EXPECT_FALSE(
        faceReasons(QStringLiteral("T:Mode$ Sacrificed | ValidCard$ Card.Self | WhileKeyword$ Spell.withEmerge | "
                                   "Execute$ TrigDraw\nSVar:TrigDraw:DB$ Draw | NumCards$ 1\n"))
            .isEmpty());
    EXPECT_FALSE(faceReasons(QStringLiteral("T:Mode$ LifeGained | ValidPlayer$ You | Spell$ True | "
                                            "Execute$ TrigDraw\nSVar:TrigDraw:DB$ Draw | NumCards$ 1\n"))
                     .isEmpty());
}
