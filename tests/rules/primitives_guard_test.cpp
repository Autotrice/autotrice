// Source guard for the shared colour tables (#4656, #4722): the WUBRG words and letters are spelled out once, in
// rules_primitives.h. Every other copy calls wubrgNames(), wubrgLowerNames(), wubrgLetters() or their lookups.
#include "source_guard.h"

#include <gtest/gtest.h>

TEST(PrimitivesGuard, ColorTablesLiveInRulesPrimitives)
{
    const QRegularExpression table(QStringLiteral(
        "\"(?:White|white)\"[\\s\\S]{0,90}?\"(?:Blue|blue)\"[\\s\\S]{0,90}?\"(?:Black|black)\"|\"WUBRG\""));
    const QStringList skipped{QStringLiteral("rules_primitives.h")};
    EXPECT_EQ(sourceMatches(QStringLiteral("libcockatrice_rules/libcockatrice/rules"), table, skipped), QStringList());
    EXPECT_EQ(
        sourceMatches(QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game"), table, skipped),
        QStringList());
}
