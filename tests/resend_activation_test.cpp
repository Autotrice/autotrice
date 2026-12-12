#include "ratelimiter.h"
#include "resend_activation.h"

#include <gtest/gtest.h>

using namespace resendactivation;

namespace
{

/// A pretend user table: name -> (email, active).
struct FakeUsers
{
    struct Row
    {
        QString email;
        bool active;
    };
    QMap<QString, Row> rows;
    QStringList sent;

    Account account()
    {
        Account a;
        a.inactiveNamesForEmail = [this](const QString &email) {
            QStringList out;
            for (auto it = rows.cbegin(); it != rows.cend(); ++it) {
                if (!it->active && it->email.compare(email, Qt::CaseInsensitive) == 0) {
                    out.append(it.key());
                }
            }
            return out;
        };
        a.inactiveName = [this](const QString &name) {
            for (auto it = rows.cbegin(); it != rows.cend(); ++it) {
                if (!it->active && it.key().compare(name, Qt::CaseInsensitive) == 0) {
                    return it.key();
                }
            }
            return QString();
        };
        a.resend = [this](const QString &name) {
            sent.append(name);
            return true;
        };
        return a;
    }
};

class ResendActivationTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        users.rows = {{"Newbie", {"new@example.com", false}},
                      {"Veteran", {"vet@example.com", true}},
                      {"AltOne", {"shared@example.com", false}},
                      {"AltTwo", {"shared@example.com", false}}};
    }
    Result run(const QString &input, const QString &address = "10.0.0.1", qint64 now = 1000)
    {
        return handle(input, address, limiter, limits, users.account(), now);
    }
    FakeUsers users;
    RateLimiter limiter;
    Limits limits;
};

} // namespace

TEST_F(ResendActivationTest, InactiveAccountByNameGetsAnEmail)
{
    const Result r = run("newbie");
    EXPECT_EQ(r.outcome, Outcome::Answered);
    EXPECT_EQ(users.sent, QStringList{"Newbie"});
}

TEST_F(ResendActivationTest, InactiveAccountsByEmailEachGetOne)
{
    const Result r = run("Shared@Example.com");
    EXPECT_EQ(r.outcome, Outcome::Answered);
    EXPECT_EQ(users.sent, (QStringList{"AltOne", "AltTwo"}));
}

TEST_F(ResendActivationTest, ActivatedUnknownAndEmptyGetTheSameAnswerAndNoEmail)
{
    for (const QString &input : {QString("Veteran"), QString("vet@example.com"), QString("Nobody"),
                                 QString("nobody@example.com"), QString("  ")}) {
        RateLimiter fresh;
        const Result r = handle(input, "10.0.0.9", fresh, limits, users.account(), 1000);
        EXPECT_EQ(r.outcome, Outcome::Answered) << input.toStdString();
        EXPECT_TRUE(r.sentTo.isEmpty()) << input.toStdString();
    }
    EXPECT_TRUE(users.sent.isEmpty());
}

TEST_F(ResendActivationTest, AddressLimitIsReportedAndLiftsAfterTheWindow)
{
    for (int i = 0; i < limits.perAddress; ++i) {
        EXPECT_EQ(run("Nobody", "10.0.0.2", 1000 + i).outcome, Outcome::Answered);
    }
    EXPECT_EQ(run("Newbie", "10.0.0.2", 1010).outcome, Outcome::AddressLimited);
    EXPECT_TRUE(users.sent.isEmpty());
    EXPECT_EQ(run("Newbie", "10.0.0.2", 1000 + limits.windowSeconds + 5).outcome, Outcome::Answered);
    EXPECT_EQ(users.sent, QStringList{"Newbie"});
}

TEST_F(ResendActivationTest, AccountLimitIsSilentAcrossAddresses)
{
    for (int i = 0; i < limits.perAccount; ++i) {
        run("Newbie", QString("10.1.0.%1").arg(i));
    }
    const Result r = run("Newbie", "10.1.0.99");
    EXPECT_EQ(r.outcome, Outcome::Answered) << "a capped account answers like any other";
    EXPECT_TRUE(r.sentTo.isEmpty());
    EXPECT_EQ(users.sent.size(), limits.perAccount);
}

TEST_F(ResendActivationTest, OneEmailResendsForAtMostTheCap)
{
    limits.maxAccountsPerEmail = 1;
    run("shared@example.com");
    EXPECT_EQ(users.sent.size(), 1);
}

TEST(ResendActivationEmail, TellsAddressesFromNames)
{
    EXPECT_TRUE(looksLikeEmail("a@b.c"));
    EXPECT_FALSE(looksLikeEmail("Newbie"));
    EXPECT_FALSE(looksLikeEmail("@b.c"));
    EXPECT_FALSE(looksLikeEmail("a@"));
    EXPECT_FALSE(looksLikeEmail("a@b@c"));
}
