// Eternalize (CR 702.129a) is recognised and parsed by checkSupport once graveyardTokenCopyAbility writes it.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
KeywordSupport eternalizeSupport(const char *keywordLine)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:3 W W\nTypes:Creature Cat\nPT:2/3\n") +
                         QString::fromLatin1(keywordLine) + QLatin1Char('\n');
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    for (const KeywordSupport &k : s.keywordLines) {
        if (k.family == QLatin1String("Eternalize")) {
            return k;
        }
    }
    return {};
}
} // namespace

TEST(EternalizeKeywordSupportTest, PlainManaCostIsRecognisedAndParsed)
{
    const KeywordSupport k = eternalizeSupport("K:Eternalize:3 W W");
    EXPECT_TRUE(k.recognised);
    EXPECT_TRUE(k.parsed);
    EXPECT_TRUE(k.reasons.isEmpty());
}
