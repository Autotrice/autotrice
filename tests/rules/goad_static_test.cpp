/** @file goad_static_test.cpp
 *  @brief GOAD-STATIC: `Goad$ True` on a continuous static runs beside P/T and keywords; any other value, and any
 *         other unsupported key on the same line, keeps the card manual with its reason.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/goad_static.h>
#include <libcockatrice/rules/script_support.h>

namespace
{

QStringList reasonsOf(const QString &body)
{
    const rules::CardFace face =
        rules::CardScript::parse(
            QStringLiteral("Name:Test Aura\nManaCost:2\nTypes:Enchantment Aura\nK:Enchant:Creature\n") + body)
            .faces.value(0);
    return rules::checkSupport(face).vetoReasons;
}

TEST(GoadStaticTest, GoadBesidePtAndKeywordRuns)
{
    const QString base = QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | ");
    EXPECT_TRUE(reasonsOf(base + QStringLiteral("Goad$ True\n")).isEmpty());
    EXPECT_TRUE(reasonsOf(base + QStringLiteral("AddPower$ 1 | AddToughness$ 1 | Goad$ True\n")).isEmpty());
    EXPECT_TRUE(reasonsOf(base + QStringLiteral("AddKeyword$ Indestructible | Goad$ True\n")).isEmpty());
    EXPECT_TRUE(
        reasonsOf(base + QStringLiteral("AddPower$ 1 | AddToughness$ 1 | AddKeyword$ Deathtouch | Goad$ True\n"))
            .isEmpty());
    // Affected$ alone (all Tribbles), with a P/T bonus.
    EXPECT_TRUE(
        reasonsOf(QStringLiteral("S:Mode$ Continuous | Affected$ Tribble | AddPower$ 1 | Goad$ True\n")).isEmpty());
}

TEST(GoadStaticTest, OtherGoadValuesStayManual)
{
    const QString base = QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | ");
    EXPECT_TRUE(
        reasonsOf(base + QStringLiteral("Goad$ False\n")).contains(QStringLiteral("static-param:Continuous.Goad")));
    EXPECT_TRUE(reasonsOf(base + QStringLiteral("AddPower$ 1 | Goad$ Remembered\n"))
                    .contains(QStringLiteral("static-param:Continuous.Goad")));
}

TEST(GoadStaticTest, HiddenKeywordIsReadAndUnreadSelectorIsNot)
{
    const QString base = QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | ");
    // The combat reader knows this hidden keyword ("must be blocked if able"), so it runs beside Goad.
    EXPECT_TRUE(
        reasonsOf(base +
                  QStringLiteral("AddPower$ 3 | Goad$ True | AddHiddenKeyword$ CARDNAME must be blocked if able.\n"))
            .isEmpty());
    // A selector the server cannot read is not hidden by Goad.
    EXPECT_FALSE(
        reasonsOf(QStringLiteral("S:Mode$ Continuous | Affected$ Creature.powerLTY+OppCtrl | Goad$ True\n")).isEmpty());
}

TEST(GoadStaticTest, ParseReadsTheLine)
{
    const rules::GoadStatic goad = rules::GoadStatic::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | Goad$ True")));
    EXPECT_TRUE(goad.supported());
    const rules::GoadStatic none = rules::GoadStatic::parse(rules::ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | AddPower$ 1")));
    EXPECT_FALSE(none.present);
}

} // namespace
