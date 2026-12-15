// Dredge keyword: Dredge keyword
// Scripts are made-up cards.

#include <gtest/gtest.h>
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

namespace
{
KeywordSupport keywordOf(const char *kw)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:2 B\nTypes:Creature Imp\nPT:1/2\nK:") +
                         QString::fromLatin1(kw) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.keywordLines.value(0);
}
} // namespace

TEST(DredgekwSpecTest, IntegerDredgeIsRecognised)
{
    for (const char *kw : {"Dredge:1", "Dredge:3", "Dredge:6"}) {
        const KeywordSupport k = keywordOf(kw);
        EXPECT_TRUE(k.recognised) << kw;
        EXPECT_TRUE(k.parsed) << kw;
        EXPECT_EQ(k.family, QStringLiteral("Dredge")) << kw;
    }
}

TEST(DredgekwSpecTest, OddShapesStayManual)
{
    for (const char *kw : {"Dredge:X", "Dredge:0", "Dredge", "Dredge:3:Foo"}) {
        const KeywordSupport k = keywordOf(kw);
        EXPECT_FALSE(k.parsed) << kw;
        EXPECT_TRUE(k.reasons.contains(QStringLiteral("keyword:Dredge.shape"))) << kw;
    }
}
