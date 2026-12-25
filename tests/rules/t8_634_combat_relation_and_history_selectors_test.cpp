// t8-634: `Creature.dealtDamageToYouThisTurn` (Retaliate) is a readable valid filter answered from the turn history,
// and `IsGoaded` is readable for the attackers of an Attacks / AttackersDeclared trigger (Vengeful Ancestor) but still
// refused for AttackersDeclared (Kang) and
// refused for a trigger that judges an object that may have left the battlefield. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>
#include <libcockatrice/rules/valid_selector.h>

using namespace rules;

namespace
{
CardFacts creature()
{
    CardFacts f;
    f.typesKnown = true;
    f.types = {QStringLiteral("Creature")};
    return f;
}
} // namespace

TEST(T8_634Selectors, DealtDamageToYouIsSupportedAndAnswersFromTheFact)
{
    const ValidSelector selector = ValidSelector::parse("Creature.dealtDamageToYouThisTurn");
    EXPECT_TRUE(selector.isSupported());
    CardFacts f = creature();
    EXPECT_EQ(selector.matches(f), Match::Unknown); // the history was not read
    f.dealtDamageToYouKnown = true;
    EXPECT_EQ(selector.matches(f), Match::No);
    f.dealtDamageToYou = true;
    EXPECT_EQ(selector.matches(f), Match::Yes);
}

TEST(T8_634Selectors, RetaliateHasNoSelectorReason)
{
    const QStringList reasons =
        checkAbilityLink(ScriptAbility::parse("SP$ DestroyAll | ValidCards$ Creature.dealtDamageToYouThisTurn"), false);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(", ").toStdString();
}

TEST(T8_634Selectors, GoadedAttackerTriggersAreReadable)
{
    const auto spec = [](const char *params) {
        return TriggerSpec::parse(ScriptAbility::parse(QLatin1String(params)));
    };
    EXPECT_TRUE(spec("Mode$ Attacks | ValidCard$ Creature.IsGoaded | Execute$ X").unsupported.isEmpty());
    // AttackersDeclared (Kang, Suspicious Captain) stays manual: its matcher is not judged against the goad facts.
    EXPECT_EQ(spec("Mode$ AttackersDeclared | ValidAttackers$ Creature.IsGoaded | Execute$ X").unsupported,
              QStringList{QStringLiteral("valid:IsGoaded")});
    // A trigger on an object that may have left the battlefield keeps the reason: no fact reads a departed card.
    EXPECT_EQ(spec("Mode$ ChangesZone | Origin$ Battlefield | Destination$ Graveyard | ValidCard$ Creature.IsGoaded | "
                   "Execute$ X")
                  .unsupported,
              QStringList{QStringLiteral("valid:IsGoaded")});
}

TEST(T8_634Selectors, GoadedMatcherReadsTheFact)
{
    const ValidSelector selector = ValidSelector::parse("Creature.IsGoaded", false, false, true);
    CardFacts f = creature();
    EXPECT_EQ(selector.matches(f), Match::Unknown);
    f.combat.goadedKnown = true;
    EXPECT_EQ(selector.matches(f), Match::No);
    f.combat.goaded = true;
    EXPECT_EQ(selector.matches(f), Match::Yes);
}
