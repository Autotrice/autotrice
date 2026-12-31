// Source guard for the refusal flow (#4656, #4719). A refusal that one layer adds and another takes back by string
// is what hid which code owned a param, so a check now declares what it answers (CheckContext, settle()) instead.
#include "source_guard.h"

#include <gtest/gtest.h>

TEST(RefusalGuard, RulesNeverRemoveAReason)
{
    const QRegularExpression removal(QStringLiteral("[A-Za-z]*[Rr]easons\\.remove(All|At|If)"));
    EXPECT_EQ(sourceMatches(QStringLiteral("libcockatrice_rules/libcockatrice/rules"), removal), QStringList());
}

TEST(RefusalGuard, ServerNeverRemovesAnUnsupportedReason)
{
    const QRegularExpression removal(QStringLiteral("unsupported\\.removeAll"));
    EXPECT_EQ(sourceMatches(QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game"), removal),
              QStringList());
}
