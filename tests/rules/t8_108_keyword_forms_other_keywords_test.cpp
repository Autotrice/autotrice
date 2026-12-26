// Keyword forms: other keywords (MustBeBlockedBy a Dalek, Read ahead granted to Sagas). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &line)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Human\nPT:2/2\n") + line + QLatin1Char('\n');
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}
} // namespace

TEST(T8108Keywords, MustBeBlockedByADalekIsRead)
{
    EXPECT_TRUE(reasonsOf(QStringLiteral("S:Mode$ Continuous | AffectedDefined$ Self | Affected$ Creature.attacking | "
                                         "AddKeyword$ First Strike & MustBeBlockedBy Creature.Dalek"))
                    .isEmpty());
}

// Read since #3598: a Saga asks for its chapter when a static grants it.
TEST(T8108Keywords, GrantedReadAheadIsRead)
{
    EXPECT_TRUE(
        reasonsOf(QStringLiteral("S:Mode$ Continuous | Affected$ Saga.YouCtrl | AddKeyword$ Read ahead")).isEmpty());
}
