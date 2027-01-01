// Source guard for the refusal flow (#4656, #4719). A refusal that one layer adds and another takes back by string
// is what hid which code owned a param, so a check now declares what it answers (CheckContext, settle()) instead.
#include "source_guard.h"

#include <gtest/gtest.h>

namespace
{
// Any list of refusal reasons (`reasons`, `linkReasons`, `unsupported`, `refusals`, `why`, `skippedWarnings`), and
// any call that takes entries back out of it. removeDuplicates() changes no answer, so it stays allowed.
const QString kList =
    QStringLiteral("\\b[A-Za-z]*(?:[Rr]easons|[Uu]nsupported[A-Za-z]*|[Rr]efusals|[Ww]hy|[Ww]arnings)(?:\\(\\))?");

QRegularExpression removal()
{
    return QRegularExpression(
        kList +
        QStringLiteral("(?:\\.|->)(?:remove(?!Duplicates)[A-Za-z]*|erase|take[A-Za-z]*|pop[A-Za-z_]*)\\s*\\(|"
                       "\\b(?:std::)?(?:erase|erase_if|remove|remove_if)\\s*\\(\\s*(?:[A-Za-z_]+(?:\\.|->))*") +
        kList + QStringLiteral("\\b"));
}
} // namespace

TEST(RefusalGuard, RulesNeverRemoveAReason)
{
    // CheckResult::settle() is the one declared way a reason is answered.
    EXPECT_EQ(sourceMatches(QStringLiteral("libcockatrice_rules/libcockatrice/rules"), removal(),
                            {QStringLiteral("refusal_reason.cpp")}),
              QStringList());
}

TEST(RefusalGuard, ServerNeverRemovesAReason)
{
    EXPECT_EQ(
        sourceMatches(QStringLiteral("libcockatrice_network/libcockatrice/network/server/remote/game"), removal()),
        QStringList());
}

TEST(RefusalGuard, MatchesEveryWayToEditAList)
{
    for (const char *edit : {"reasons.removeAll(x)", "out.reasons.removeOne(x)", "linkReasons.removeAt(0)",
                             "result.unsupported.removeIf(p)", "why.erase(it)", "reasons->takeLast()",
                             "std::erase_if(unsupported, p)", "erase(result.reasons, x)", "refusals.pop_back()"}) {
        EXPECT_TRUE(removal().match(QString::fromLatin1(edit)).hasMatch()) << edit;
    }
    EXPECT_FALSE(removal().match(QStringLiteral("reasons.removeDuplicates()")).hasMatch());
}
