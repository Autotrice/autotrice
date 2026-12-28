#include "forgot_password.h"

#include <gtest/gtest.h>

using namespace forgotpassword;

TEST(ForgotPasswordPlan, ChallengeEnabledAlwaysAsksForTheEmail)
{
    EXPECT_EQ(planRequest(true, true, QStringLiteral("player@example.org")), RequestOutcome::ChallengeEmail);
    EXPECT_EQ(planRequest(true, true, QString()), RequestOutcome::ChallengeEmail);
    EXPECT_EQ(planRequest(true, false, QString()), RequestOutcome::ChallengeEmail);
}

TEST(ForgotPasswordPlan, UnknownUserIsRefusedWhenNoChallenge)
{
    EXPECT_EQ(planRequest(false, false, QString()), RequestOutcome::UnknownUser);
}

TEST(ForgotPasswordPlan, AccountWithoutEmailIsRefusedDistinctly)
{
    EXPECT_EQ(planRequest(false, true, QString()), RequestOutcome::NoEmail);
    EXPECT_EQ(planRequest(false, true, QStringLiteral("@")), RequestOutcome::NoEmail);
}

TEST(ForgotPasswordPlan, AccountWithEmailGetsAToken)
{
    EXPECT_EQ(planRequest(false, true, QStringLiteral("player@example.org")), RequestOutcome::IssueToken);
}

TEST(ForgotPasswordPlan, UsableEmailRequiresAParsableAddress)
{
    EXPECT_TRUE(hasUsableEmail(QStringLiteral("player@example.org")));
    EXPECT_FALSE(hasUsableEmail(QString()));
    EXPECT_FALSE(hasUsableEmail(QStringLiteral("@")));
    EXPECT_FALSE(hasUsableEmail(QStringLiteral("not an email")));
}
