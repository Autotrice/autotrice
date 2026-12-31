// t6u-counters: PutCounterAll's second counter set (CounterType2$/ValidCards2$/CounterNum2$). The first set still
// needs ValidCards$ and CounterType$; the second set puts another kind of counter on another (or the same) set of
// permanents. Scripts are made-up cards.

#include "test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
using rules_test::abilitySupport;

using rules_test::first_ability::supported;

QStringList reasons(const char *ability, const char *extra = "")
{
    return abilitySupport(ability, extra).reasons;
}
} // namespace

TEST(T6uCounters, PutCounterAllSecondSetIsSupported)
{
    // Ajani Steadfast: +1/+1 on each creature you control and a loyalty counter on each other planeswalker you control.
    EXPECT_TRUE(supported("PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | "
                          "ValidCards2$ Planeswalker.Other+YouCtrl | CounterType2$ LOYALTY"));
    // ValidCards2$ defaults to ValidCards$, and CounterNum2$ to one.
    EXPECT_TRUE(supported("PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | CounterType2$ OIL"));
    EXPECT_TRUE(supported("PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | CounterType2$ OIL | "
                          "CounterNum2$ 2"));
    // CounterNum2$ reads a computed amount like CounterNum$.
    EXPECT_TRUE(supported("PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | CounterType2$ OIL | "
                          "CounterNum2$ X",
                          "SVar:X:Count$Valid Creature.YouCtrl"));
}

TEST(T6uCounters, RemoveCounterAllCounterNumDefaultsToOne)
{
    // Corrosion: one rust counter off each permanent.
    EXPECT_TRUE(supported("RemoveCounterAll | ValidCards$ Permanent | CounterType$ RUST"))
        << reasons("RemoveCounterAll | ValidCards$ Permanent | CounterType$ RUST").join(", ").toStdString();
    EXPECT_TRUE(supported("RemoveCounterAll | ValidCards$ Permanent | CounterType$ RUST | CounterNum$ 2"));
    // An unreadable amount is still refused, and AllCounters$ True takes the whole kind.
    EXPECT_FALSE(supported("RemoveCounterAll | ValidCards$ Permanent | CounterType$ RUST | CounterNum$ All"));
    EXPECT_TRUE(supported("RemoveCounterAll | ValidCards$ Permanent | CounterType$ RUST | AllCounters$ True"));
    // Cards in exile are read since #3062; another zone is not.
    EXPECT_TRUE(supported("RemoveCounterAll | ValidCards$ Card.suspended | CounterType$ TIME | ValidZone$ Exile"));
    EXPECT_FALSE(supported("RemoveCounterAll | ValidCards$ Card | CounterType$ TIME | ValidZone$ Graveyard"));
}

TEST(T6uCounters, PutCounterAllSecondSetRefusesUnreadableForms)
{
    // A kind the server can't put is refused for the second set too.
    EXPECT_FALSE(supported("PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | CounterType2$ Any"));
    EXPECT_TRUE(reasons("PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | CounterType2$ Any")
                    .contains(QStringLiteral("counter:PutCounterAll.type")));
    // A second selector or amount without a second kind has nothing to put.
    EXPECT_FALSE(supported("PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | "
                           "ValidCards2$ Artifact.YouCtrl"));
    EXPECT_FALSE(supported("PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum2$ 2"));
    // The second selector is judged like the first (here an X stat test the group arm never binds).
    const QStringList first = reasons("PutCounterAll | ValidCards$ Creature.cmcEQX | CounterType$ P1P1");
    EXPECT_FALSE(first.isEmpty());
    EXPECT_TRUE(reasons("PutCounterAll | ValidCards$ Creature.YouCtrl | CounterType$ P1P1 | CounterType2$ OIL | "
                        "ValidCards2$ Creature.cmcEQX")
                    .contains(first.first()));
    // Exile is read since #3062; any other ValidZone$ selects a zone the counter arm does not walk.
    EXPECT_TRUE(supported("PutCounterAll | ValidCards$ Card | CounterType$ TIME | ValidZone$ Exile"));
    EXPECT_FALSE(supported("PutCounterAll | ValidCards$ Card | CounterType$ TIME | ValidZone$ Graveyard"));
    EXPECT_TRUE(reasons("PutCounterAll | ValidCards$ Card | CounterType$ TIME | ValidZone$ Graveyard")
                    .contains(QStringLiteral("param:PutCounterAll.ValidZone")));
}
