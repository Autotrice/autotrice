// Equip keyword cost forms: `K:Equip` lines whose third field is flavour text, not a creature selector, and
// the forms that stay refused. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/attach_spec.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
AttachSpec::Equip parse(const char *line)
{
    AttachSpec::Equip e;
    EXPECT_TRUE(AttachSpec::parseEquip(QString::fromLatin1(line), e)) << line;
    return e;
}

QStringList keywordReasons(const char *keyword)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact Equipment\nK:") + QString::fromLatin1(keyword) + '\n';
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out;
    for (const KeywordSupport &k : s.keywordLines) {
        out += k.reasons;
    }
    return out;
}
} // namespace

TEST(EquipformsSpecTest, FlavorFieldIsNotASelector)
{
    for (const char *line : {"Equip:6:Flavor Perseus's Bow", "Equip:3:Flavor Krishna", "Equip:2:Flavor Death Sickle",
                             "Equip:4:Flavor Lightbringer and Hero's Shield"}) {
        const AttachSpec::Equip e = parse(line);
        EXPECT_TRUE(e.valid.isEmpty()) << line;
        EXPECT_TRUE(e.selector.isSupported()) << line;
        EXPECT_TRUE(e.isSupported()) << line;
        EXPECT_TRUE(keywordReasons(line).isEmpty()) << line;
    }
    const AttachSpec::Equip e = parse("Equip:3:Flavor Abraxas");
    EXPECT_EQ(e.cost.mana.genericAmount(), 3);
    EXPECT_EQ(e.trailing.value(0), "Flavor Abraxas");
    EXPECT_EQ(AttachSpec::equipAsAbility(e).param("ValidTgts"), "Creature.YouCtrl");
}

TEST(EquipformsSpecTest, RealSelectorStillRead)
{
    const AttachSpec::Equip e = parse("Equip:3:Creature.YouCtrl+Legendary:legendary creature");
    EXPECT_EQ(e.valid, "Creature.YouCtrl+Legendary");
    EXPECT_EQ(e.description, "legendary creature");
    EXPECT_TRUE(e.isSupported());
}

TEST(EquipformsSpecTest, ReduceCostStaysRefused)
{
    const char *line = "Equip:3:::ReduceCost$ X:This ability costs {1} less to activate for each +1/+1 counter";
    EXPECT_TRUE(keywordReasons(line).contains("keyword:Equip.reducecost"));
}

TEST(EquipformsSpecTest, SacrificeCostIsAReadCostForm)
{
    // KW-COST-FORMS: a cost the cost reader knows (Sac, PayLife, Discard, ...) is a shape; the non-mana part is paid
    // by hand at the table.
    EXPECT_TRUE(keywordReasons("Equip:Sac<1/Creature>").isEmpty());
}
