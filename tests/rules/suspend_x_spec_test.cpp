// Suspend X: X chosen as the card is suspended.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CardScript parse(const char *keyword, const char *svar = "SVar:X:Count$xPaid\n")
{
    return CardScript::parse(QStringLiteral("Name:Test\nManaCost:X U\nTypes:Sorcery\nK:") +
                             QString::fromLatin1(keyword) + QLatin1Char('\n') + QString::fromLatin1(svar) +
                             QStringLiteral("A:SP$ Draw | NumCards$ 1\n"));
}

bool allSupported(const CardScript &script)
{
    const FaceSupport s = checkSupport(script.faces[0]);
    for (const auto &line : s.keywordLines) {
        if (!line.reasons.isEmpty()) {
            return false;
        }
    }
    for (const auto &a : s.abilities) {
        if (!a.supported) {
            return false;
        }
    }
    return !s.keywordLines.isEmpty();
}

const AbilitySupport *changeZone(const FaceSupport &support)
{
    for (const auto &a : support.abilities) {
        if (a.api == QLatin1String("ChangeZone")) {
            return &a;
        }
    }
    return nullptr;
}
} // namespace

TEST(SuspendXSpecTest, XExpandsToHandAbilityWithXCounters)
{
    const CardScript script = parse("Suspend:X:X 3 U");
    const CardFace &face = script.faces[0];
    ASSERT_EQ(face.abilities.size(), 2);
    const ScriptAbility &hand = face.abilities[1];
    EXPECT_EQ(hand.api, QStringLiteral("ChangeZone"));
    EXPECT_EQ(hand.param(QStringLiteral("Cost")), QStringLiteral("X 3 U"));
    EXPECT_EQ(hand.param(QStringLiteral("WithCountersAmount")), QStringLiteral("X"));
    EXPECT_EQ(hand.param(QStringLiteral("WithCountersType")), QStringLiteral("TIME"));
    EXPECT_EQ(face.triggers.size(), 2) << "upkeep removal and last-counter cast are unchanged";
    EXPECT_TRUE(allSupported(script));
}

TEST(SuspendXSpecTest, FixedNumberStillSupported)
{
    EXPECT_TRUE(allSupported(parse("Suspend:2:1 U", "")));
}

TEST(SuspendXSpecTest, UnsupportedXFormsStayManual)
{
    // X chosen but nothing says X is the paid amount.
    EXPECT_FALSE(allSupported(parse("Suspend:X:X 3 U", "")));
    EXPECT_FALSE(allSupported(parse("Suspend:X:X 3 U", "SVar:X:Count$Valid Land.YouCtrl\n")));
    // The cost has no X to pay.
    EXPECT_FALSE(allSupported(parse("Suspend:X:3 U")));
    // Other non-integer counts.
    EXPECT_FALSE(allSupported(parse("Suspend:Y:X 3 U")));
    EXPECT_FALSE(allSupported(parse("Suspend:0:U")));
    EXPECT_EQ(parse("Suspend:X:3 U").faces[0].abilities.size(), 1) << "refused forms are not expanded";
}

TEST(SuspendXSpecTest, ChangeZoneReasonsForXCounterAmount)
{
    // The expanded hand ability is judged by the ChangeZone check itself (zone.cpp), not only by the keyword line.
    const CardScript good = parse("Suspend:X:X 3 U");
    const FaceSupport ok = checkSupport(good.faces[0]);
    const AbilitySupport *hand = changeZone(ok);
    ASSERT_NE(hand, nullptr);
    EXPECT_TRUE(hand->supported);
    EXPECT_TRUE(hand->reasons.isEmpty());

    // The same shape written as an ability whose X is not the paid amount is refused with the WithCounters reason.
    const CardScript bad = CardScript::parse(QStringLiteral(
        "Name:Test\nManaCost:X U\nTypes:Sorcery\nSVar:X:Count$Valid Land.YouCtrl\n"
        "A:AB$ ChangeZone | Cost$ X 3 U | ActivationZone$ Hand | Origin$ Hand | Destination$ Exile | Defined$ Self | "
        "WithCountersType$ TIME | WithCountersAmount$ X\n"));
    const FaceSupport refused = checkSupport(bad.faces[0]);
    const AbilitySupport *bound = changeZone(refused);
    ASSERT_NE(bound, nullptr);
    EXPECT_FALSE(bound->supported);
    EXPECT_FALSE(bound->reasons.isEmpty());
}
