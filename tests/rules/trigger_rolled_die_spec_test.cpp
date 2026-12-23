// Mode$ RolledDie parsing and matching (triggers/rolled_die.cpp).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/trigger_mode.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{

TriggerSpec specOf(const QString &params)
{
    return TriggerSpec::parse(ScriptAbility::parse(params));
}

bool matchesRoll(const TriggerSpec &spec, int result, bool mine = true)
{
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(spec.event);
    TriggerContext context;
    context.subjectIsController = mine;
    context.rolledResult = result;
    return rule && rule->matches(spec, context);
}

} // namespace

TEST(RolledDieSpec, ParsesAnyRollByYou)
{
    const TriggerSpec spec =
        specOf(QStringLiteral("Mode$ RolledDie | ValidPlayer$ You | Execute$ X | TriggerZones$ Battlefield"));
    EXPECT_TRUE(spec.supported());
    EXPECT_EQ(spec.event, TriggerSpec::Event::RolledDie);
    EXPECT_TRUE(matchesRoll(spec, 4));
    EXPECT_FALSE(matchesRoll(spec, 4, false));
}

TEST(RolledDieSpec, ResultFilters)
{
    const TriggerSpec ge = specOf(QStringLiteral("Mode$ RolledDie | ValidResult$ GE4 | Execute$ X"));
    ASSERT_TRUE(ge.supported());
    EXPECT_FALSE(matchesRoll(ge, 3));
    EXPECT_TRUE(matchesRoll(ge, 4));
    const TriggerSpec list = specOf(QStringLiteral("Mode$ RolledDie | ValidResult$ 1,2 | Execute$ X"));
    ASSERT_TRUE(list.supported());
    EXPECT_TRUE(matchesRoll(list, 2));
    EXPECT_FALSE(matchesRoll(list, 3));
    const TriggerSpec le = specOf(QStringLiteral("Mode$ RolledDie | ValidResult$ LE3 | Execute$ X"));
    EXPECT_TRUE(matchesRoll(le, 3));
    EXPECT_FALSE(matchesRoll(le, 4));
}

TEST(RolledDieSpec, UnsetResultNeverSatisfiesFilters)
{
    const TriggerSpec le = specOf(QStringLiteral("Mode$ RolledDie | ValidResult$ LE3 | Execute$ X"));
    ASSERT_TRUE(le.supported());
    EXPECT_FALSE(matchesRoll(le, -1));
    const TriggerSpec lt = specOf(QStringLiteral("Mode$ RolledDie | ValidResult$ LT3 | Execute$ X"));
    EXPECT_FALSE(matchesRoll(lt, -1));
}

TEST(RolledDieSpec, UntrackedFormsStayManual)
{
    // automated by #2228: ValidResult$ Highest is the die's top face, judged from the event's result and sides.
    EXPECT_TRUE(specOf(QStringLiteral("Mode$ RolledDie | ValidResult$ Highest | Execute$ X")).supported());
    // Number$ N is automated: the server counts the dice each player rolled this turn (the Nth die).
    EXPECT_TRUE(specOf(QStringLiteral("Mode$ RolledDie | Number$ 3 | Execute$ X")).supported());
    // A number the server can't count stays manual.
    EXPECT_FALSE(specOf(QStringLiteral("Mode$ RolledDie | Number$ X | Execute$ X")).supported());
    EXPECT_FALSE(specOf(QStringLiteral("Mode$ RolledDie | ValidSides$ X | Execute$ X")).supported());
    // #2721 watches the hand; the ante zone has no watcher.
    EXPECT_TRUE(specOf(QStringLiteral("Mode$ RolledDie | TriggerZones$ Hand | Execute$ X")).supported());
    EXPECT_FALSE(specOf(QStringLiteral("Mode$ RolledDie | TriggerZones$ Ante | Execute$ X")).supported());
    EXPECT_FALSE(specOf(QStringLiteral("Mode$ RolledDieOnce | ValidPlayer$ Elf | Execute$ X")).supported());
    EXPECT_FALSE(specOf(QStringLiteral("Mode$ RolledDieOnce | ValidResult$ 6 | Execute$ X")).supported());
    // FlippedCoinOnce is automated by #1948 (batched per watcher like RolledDieOnce); an untracked result stays manual.
    EXPECT_TRUE(specOf(QStringLiteral("Mode$ FlippedCoinOnce | ValidPlayer$ You | Execute$ X")).supported());
    EXPECT_FALSE(specOf(QStringLiteral("Mode$ FlippedCoinOnce | ValidResult$ Heads | Execute$ X")).supported());
    EXPECT_FALSE(specOf(QStringLiteral("Mode$ FlippedCoin | ValidResult$ Heads | Execute$ X")).supported());
    EXPECT_FALSE(specOf(QStringLiteral("Mode$ RolledDie | RolledToVisitAttractions$ True | Execute$ X")).supported());
}

TEST(RolledDieSpec, ValidSidesNarrowsTheDie)
{
    const TriggerSpec spec = specOf(QStringLiteral("Mode$ RolledDie | ValidResult$ 6 | ValidSides$ 6 | Execute$ X"));
    ASSERT_TRUE(spec.supported());
    const TriggerEventRule *rule = TriggerModeRegistry::instance().ruleFor(spec.event);
    ASSERT_NE(rule, nullptr);
    TriggerContext context;
    context.rolledResult = 6;
    context.rolledSides = 6;
    EXPECT_TRUE(rule->matches(spec, context));
    context.rolledSides = 20;
    EXPECT_FALSE(rule->matches(spec, context));
}

TEST(RolledDieSpec, GraveyardWatcherAndNaturalResult)
{
    const TriggerSpec spec =
        specOf(QStringLiteral("Mode$ RolledDie | TriggerZones$ Graveyard | Natural$ True | ValidResult$ 20 | "
                              "ValidPlayer$ You | Execute$ X"));
    ASSERT_TRUE(spec.supported());
    EXPECT_TRUE(spec.watchZones.contains(QStringLiteral("grave")));
    EXPECT_TRUE(matchesRoll(spec, 20));
    EXPECT_FALSE(matchesRoll(spec, 19));
}

TEST(RolledDieOnceSpec, ParsesAndFiltersByPlayer)
{
    const TriggerSpec spec =
        specOf(QStringLiteral("Mode$ RolledDieOnce | TriggerZones$ Battlefield | ValidPlayer$ You | Execute$ X"));
    ASSERT_TRUE(spec.supported());
    EXPECT_EQ(spec.event, TriggerSpec::Event::RolledDieOnce);
    EXPECT_TRUE(matchesRoll(spec, 3));
    EXPECT_FALSE(matchesRoll(spec, 3, false));
    const TriggerSpec optional =
        specOf(QStringLiteral("Mode$ RolledDieOnce | ValidPlayer$ You | OptionalDecider$ You | Execute$ X"));
    EXPECT_TRUE(optional.supported());
}

TEST(FlippedCoinSpec, WinAndLoseFilters)
{
    const TriggerSpec win =
        specOf(QStringLiteral("Mode$ FlippedCoin | ValidPlayer$ You | ValidResult$ Win | Execute$ X"));
    ASSERT_TRUE(win.supported());
    EXPECT_EQ(win.event, TriggerSpec::Event::FlippedCoin);
    EXPECT_TRUE(matchesRoll(win, 1));
    EXPECT_FALSE(matchesRoll(win, 2));
    EXPECT_FALSE(matchesRoll(win, 0));
    EXPECT_FALSE(matchesRoll(win, 1, false));
    const TriggerSpec lose =
        specOf(QStringLiteral("Mode$ FlippedCoin | ValidPlayer$ You | ValidResult$ Lose | Execute$ X"));
    ASSERT_TRUE(lose.supported());
    EXPECT_TRUE(matchesRoll(lose, 2));
    EXPECT_FALSE(matchesRoll(lose, 1));
}

TEST(FlippedCoinSpec, AnyPlayerAnyFlip)
{
    const TriggerSpec spec =
        specOf(QStringLiteral("Mode$ FlippedCoin | ValidResult$ Win | TriggerZones$ Battlefield | Execute$ X"));
    ASSERT_TRUE(spec.supported());
    EXPECT_TRUE(matchesRoll(spec, 1, false));
    const TriggerSpec all = specOf(QStringLiteral("Mode$ FlippedCoin | Execute$ X"));
    ASSERT_TRUE(all.supported());
    EXPECT_TRUE(matchesRoll(all, 0));
    EXPECT_TRUE(matchesRoll(all, 2));
}
