#include <gtest/gtest.h>
#include <libcockatrice/rules/replacement_spec.h>

using namespace rules;

namespace
{
ReplacementSpec parse(const QString &line, const QString &body = {})
{
    CardFace face;
    face.replacements.append(ScriptAbility::parse(line));
    if (!body.isEmpty()) {
        face.svars.insert("DBReplace", body);
    }
    return ReplacementSpec::parse(face, face.replacements[0]);
}

CardFacts coloredSource(const QString &color)
{
    CardFacts facts;
    facts.typesKnown = true;
    facts.colorsKnown = true;
    facts.types = QStringList{"Creature"};
    facts.colors = QStringList{color};
    return facts;
}
} // namespace

TEST(DamageColorSource, PreventAmountFromAColouredSource)
{
    for (const QString &color :
         {QString("White"), QString("Blue"), QString("Black"), QString("Red"), QString("Green")}) {
        const ReplacementSpec spec =
            parse("Event$ DamageDone | ActiveZones$ Battlefield | ValidSource$ Card." + color +
                      "Source | ValidTarget$ You | ReplaceWith$ DBReplace | PreventionEffect$ True",
                  "DB$ ReplaceDamage | Amount$ 2");
        ASSERT_EQ(spec.kind, ReplacementSpec::DamageAmountLine) << color.toStdString();
        EXPECT_EQ(spec.damageAmount().amount, 2);
        EXPECT_EQ(spec.damageAmount().filter.source.matches(coloredSource(color)), Match::Yes);
        EXPECT_EQ(spec.damageAmount().filter.source.matches(coloredSource(color == "Red" ? "Blue" : "Red")), Match::No);
    }
}

TEST(DamageColorSource, ColourSourceKeepsTheOtherProperties)
{
    const ReplacementSpec spec = parse("Event$ DamageDone | Prevent$ True | ValidSource$ Card.RedSource+YouCtrl");
    ASSERT_EQ(spec.kind, ReplacementSpec::DamagePrevention);
    CardFacts facts = coloredSource("Red");
    facts.youControl = false;
    EXPECT_EQ(spec.prevention().source.matches(facts), Match::No);
}
