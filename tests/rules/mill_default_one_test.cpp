// MILL-DEFAULT-ONE: Forge mills one card when a Mill ability has no NumCards$. The parser writes that out.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

TEST(MillDefaultOne, AddedOnlyWhenMissing)
{
    for (const char *line :
         {"SP$ Mill | ValidTgts$ Player", "AB$ Mill | Cost$ T | Defined$ You", "DB$ Mill | Defined$ Opponent"}) {
        const ScriptAbility ability = ScriptAbility::parse(QString::fromLatin1(line));
        EXPECT_EQ(ability.param(QStringLiteral("NumCards")), QStringLiteral("1")) << line;
        int count = 0;
        for (const auto &pair : ability.params) {
            count += pair.first == QLatin1String("NumCards");
        }
        EXPECT_EQ(count, 1) << line;
    }
    EXPECT_EQ(ScriptAbility::parse("SP$ Mill | NumCards$ 3 | Defined$ You").param(QStringLiteral("NumCards")), "3");
    EXPECT_EQ(ScriptAbility::parse("DB$ Mill | NumCards$ X | Defined$ You").param(QStringLiteral("NumCards")), "X");
    EXPECT_FALSE(ScriptAbility::parse("DB$ Draw | Defined$ You").has(QStringLiteral("NumCards")));
}

TEST(MillDefaultOne, ReadsAsExactlyOneCard)
{
    // The resolver reads NumCards$ like an explicit "1": a plain integer.
    const ScriptAbility ability = ScriptAbility::parse("DB$ Mill | Defined$ You");
    bool ok = false;
    EXPECT_EQ(ability.param(QStringLiteral("NumCards")).toInt(&ok), 1);
    EXPECT_TRUE(ok);
    CardFace face;
    face.abilities.append(ScriptAbility::parse("SP$ Mill | Defined$ You"));
    EXPECT_TRUE(checkSupport(face).abilities[0].supported);
}

TEST(MillDefaultOne, ExplicitXKeepsItsOwnRefusal)
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse("SP$ Mill | NumCards$ X | Defined$ You"));
    const AbilitySupport s = checkSupport(face).abilities[0];
    EXPECT_FALSE(s.supported);
    EXPECT_EQ(s.reasons, QStringList{"expr:Mill.NumCards"});
}
