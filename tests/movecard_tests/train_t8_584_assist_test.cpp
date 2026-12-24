/** @file train_t8_584_assist_test.cpp
 *  @brief Assist (CR 702.132): the keyword line is recognised by the support check (not an unknown keyword), but stays
 *         manual: CostPayer has no second payer, so the caster would be charged full price. A made-up card in Forge
 *         syntax; a malformed line is not recognised.
 *  @ingroup Tests
 */

#include <QString>
#include <gtest/gtest.h>
#include <libcockatrice/rng/rng_abstract.h>
#include <libcockatrice/rules/card_script_library.h>
#include <libcockatrice/rules/script_support.h>

RNG_Abstract *rng = nullptr; // referenced by the server_remote library

namespace
{
rules::FaceSupport supportFor(const char *text)
{
    const rules::CardScript script = rules::CardScript::parse(QString::fromLatin1(text));
    EXPECT_FALSE(script.faces.isEmpty());
    return rules::checkSupport(script.faces[0]);
}
} // namespace

TEST(AssistKeyword, RecognisedButStillManual)
{
    const rules::FaceSupport support = supportFor("Name:Test Huddle\n"
                                                  "ManaCost:2 U\n"
                                                  "Types:Sorcery\n"
                                                  "K:Assist\n"
                                                  "A:SP$ Draw | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 2\n"
                                                  "Oracle:Assist\\nTwo target players each draw a card.\n");
    ASSERT_EQ(support.keywordLines.size(), 1);
    const rules::KeywordSupport &line = support.keywordLines[0];
    EXPECT_TRUE(line.recognised);
    EXPECT_FALSE(line.parsed) << "no second payer exists, so auto-pay must stay refused";
    ASSERT_EQ(line.reasons.size(), 1);
    EXPECT_EQ(line.reasons[0], QStringLiteral("keyword:Assist.payment"));
}

TEST(AssistKeyword, ParameterisedLineIsAShapeProblem)
{
    const rules::FaceSupport support = supportFor("Name:Test Huddle\n"
                                                  "ManaCost:2 U\n"
                                                  "Types:Sorcery\n"
                                                  "K:Assist:3\n"
                                                  "A:SP$ Draw | Defined$ You\n"
                                                  "Oracle:x\n");
    ASSERT_EQ(support.keywordLines.size(), 1);
    EXPECT_TRUE(support.keywordLines[0].recognised);
    EXPECT_TRUE(support.keywordLines[0].reasons.contains(QStringLiteral("keyword:Assist.shape")));
}
