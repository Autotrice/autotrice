// D4: named SVars in stat comparisons (`cmcLEFoo`) and `Player.lifeEQX` as the highest life total.
// Scripts are made-up cards.

#include "test_helpers.h"

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/player_spec.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
using rules_test::supported;

const char *kHandPick = "ChangeZone | Origin$ Hand | Destination$ Battlefield | Hidden$ True | ChangeNum$ 1 | "
                        "ChangeType$ Creature.cmcLEFoo";
const char *kFoo = "SVar:Foo:Count$ValidBattlefield Land.YouCtrl";
} // namespace

TEST(ValuesInComparisonsSpecTest, NamedSVarInAHandPickIsSupportedWhenTheSVarIsReadable)
{
    EXPECT_TRUE(supported(kHandPick, kFoo));
    EXPECT_FALSE(supported(kHandPick)); // no SVar Foo: stays manual
    EXPECT_FALSE(supported(kHandPick, "SVar:Foo:Bogus$Nothing"));
}

TEST(ValuesInComparisonsSpecTest, NamedSVarInADestroyAllIsSupportedWhenTheSVarIsReadable)
{
    EXPECT_TRUE(supported("DestroyAll | ValidCards$ Creature.cmcLEFoo", kFoo));
    EXPECT_FALSE(supported("DestroyAll | ValidCards$ Creature.cmcLEFoo"));
    EXPECT_FALSE(supported("DestroyAll | ValidCards$ Creature.cmcLEFoo", "SVar:Foo:Bogus$Nothing"));
    // X keeps working as before.
    EXPECT_TRUE(supported("DestroyAll | ValidCards$ Creature.cmcLEX", "SVar:X:Count$ValidBattlefield Land.YouCtrl"));
}

TEST(ValuesInComparisonsSpecTest, ParsedSelectorNamesItsSVar)
{
    const ValidSelector named = ValidSelector::parse("Creature.cmcLEFoo", {.allowX = true, .allowNamedVar = true});
    EXPECT_TRUE(named.isSupported());
    EXPECT_EQ(named.xVar, QStringLiteral("Foo"));
    // A caller that does not evaluate named SVars keeps refusing them.
    EXPECT_FALSE(ValidSelector::parse("Creature.cmcLEFoo", {.allowX = true}).isSupported());
    EXPECT_FALSE(ValidSelector::parse("Creature.cmcLEFoo").isSupported());
}

TEST(ValuesInComparisonsSpecTest, LifeEqualsXNamesTheHighestLifeTotal)
{
    EXPECT_EQ(PlayerSpec::parse("Player.lifeEQX").kind, PlayerSpec::Kind::HighestLife);
    const char *wins = "WinsGame | Defined$ Player.lifeEQX";
    EXPECT_TRUE(supported(wins, "SVar:X:PlayerCountPlayers$HighestLifeTotal"));
    EXPECT_FALSE(supported(wins));                               // X unknown
    EXPECT_FALSE(supported(wins, "SVar:X:Count$YourLifeTotal")); // a different X: not the highest life total
    // Only WinsGame resolves it; other APIs keep refusing the form.
    EXPECT_FALSE(
        supported("LoseLife | Defined$ Player.lifeEQX | LifeAmount$ 1", "SVar:X:PlayerCountPlayers$HighestLifeTotal"));
}
