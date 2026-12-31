// Rebound keyword (CR 702.88): `K:Rebound` expands into an exile upkeep trigger; the server exiles the spell.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardScript parse(const char *keyword)
{
    return CardScript::parse(QStringLiteral("Name:Test\nManaCost:1 U\nTypes:Sorcery\nK:") +
                             QString::fromLatin1(keyword) + QStringLiteral("\nA:SP$ Draw | NumCards$ 1\n"));
}
} // namespace

TEST(ReboundSpecTest, BareKeywordExpandsToAnExileUpkeepTrigger)
{
    const CardScript script = parse("Rebound");
    const CardFace &face = script.faces[0];
    ASSERT_EQ(face.triggers.size(), 1);
    const ScriptAbility &trigger = face.triggers[0];
    EXPECT_EQ(trigger.api, QStringLiteral("Phase"));
    EXPECT_EQ(trigger.param(QStringLiteral("Phase")), QStringLiteral("Upkeep"));
    EXPECT_EQ(trigger.param(QStringLiteral("ValidPlayer")), QStringLiteral("You"));
    EXPECT_EQ(trigger.param(QStringLiteral("TriggerZones")), QStringLiteral("Exile"));
    EXPECT_TRUE(face.svars.value(rules::keywordSVar(u"ReboundCast")).contains(QStringLiteral("REBOUND")));
    EXPECT_TRUE(face.svars.value(rules::keywordSVar(u"ReboundPlay")).contains(QStringLiteral("WithoutManaCost$ True")));
}

TEST(ReboundSpecTest, BareKeywordIsSupportedEndToEnd)
{
    const CardScript script = parse("Rebound");
    const FaceSupport s = checkSupport(script.faces[0]);
    ASSERT_EQ(s.keywordLines.size(), 1);
    EXPECT_TRUE(s.keywordLines[0].recognised);
    EXPECT_TRUE(s.keywordLines[0].reasons.isEmpty());
    for (const AbilitySupport &ability : s.abilities) {
        EXPECT_TRUE(ability.supported) << ability.source.toStdString() << ": "
                                       << ability.reasons.join(",").toStdString();
    }
}

TEST(ReboundSpecTest, ParameterisedFormStaysManual)
{
    const CardScript script = parse("Rebound:1");
    EXPECT_TRUE(script.faces[0].triggers.isEmpty()) << "only the bare keyword is expanded";
    const FaceSupport s = checkSupport(script.faces[0]);
    ASSERT_EQ(s.keywordLines.size(), 1);
    EXPECT_TRUE(s.keywordLines[0].reasons.contains(QStringLiteral("keyword:Rebound.shape")));
}

TEST(ReboundSpecTest, NoKeywordNoTrigger)
{
    const CardScript script =
        CardScript::parse(QStringLiteral("Name:T\nManaCost:1\nTypes:Sorcery\nA:SP$ Draw | NumCards$ 1\n"));
    EXPECT_TRUE(script.faces[0].triggers.isEmpty());
}
