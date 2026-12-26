// A Continuous line that adds P/T, a keyword, a type and a colour (Angelic Armaments), or adds one keyword and
// removes another (Sky Tether), is read by the keyword, removal, type and colour readers together.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList vetoOf(const char *types, const char *staticLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2\nTypes:") + QString::fromLatin1(types) +
                         QStringLiteral("\nS:") + QString::fromLatin1(staticLine) + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}
} // namespace

TEST(T8176ContinuousColorOrKeywordTest, EquipmentGrantingPtKeywordTypeAndColorIsRead)
{
    const auto veto = vetoOf("Artifact Equipment",
                             "Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | AddPower$ 2 | "
                             "AddToughness$ 2 | AddKeyword$ Flying | AddType$ Angel | AddColor$ White");
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

TEST(T8176ContinuousColorOrKeywordTest, AuraAddingAndRemovingKeywordIsRead)
{
    const auto veto = vetoOf("Enchantment Aura", "Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | "
                                                 "AddKeyword$ Defender | RemoveKeyword$ Flying");
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

TEST(T8176ContinuousColorOrKeywordTest, UnreadKeywordAndColorStayManual)
{
    EXPECT_FALSE(vetoOf("Enchantment Aura", "Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | "
                                            "AddKeyword$ Hideaway:4 | RemoveKeyword$ Flying")
                     .isEmpty());
    EXPECT_FALSE(vetoOf("Artifact Equipment", "Mode$ Continuous | AffectedDefined$ Equipped | Affected$ Creature | "
                                              "AddKeyword$ Flying | AddColor$ Purple")
                     .isEmpty());
}
