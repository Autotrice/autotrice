// A4: targets:many for the player effects (Draw, GainLife, LoseLife, Mill) and Charm Pawprint$.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supported(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}
} // namespace

TEST(TargetsManySpecTest, EachTargetPlayerDrawsAndLifeAreSupported)
{
    EXPECT_TRUE(supported("Draw | ValidTgts$ Player | TargetMin$ 2 | TargetMax$ 2"));
    EXPECT_TRUE(supported("Draw | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ 2 | NumCards$ 2"));
    EXPECT_TRUE(supported("GainLife | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ 3 | LifeAmount$ 6"));
    EXPECT_TRUE(supported("LoseLife | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ 2 | LifeAmount$ 2"));
    EXPECT_TRUE(supported("Mill | ValidTgts$ Opponent | TargetMin$ 0 | TargetMax$ 2 | NumCards$ 3"));
}

TEST(TargetsManySpecTest, AnyNumberOfPlayersReadsTheAmountFromTheBoard)
{
    EXPECT_TRUE(supported("GainLife | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ MaxTgt | LifeAmount$ 6",
                          "SVar:MaxTgt:PlayerCountPlayers$Amount"));
}

TEST(TargetsManySpecTest, ManyTargetsStayRefusedWhenACardMayBeNamed)
{
    // `Any` also names a creature, planeswalker or battle: a player effect can't act on it.
    EXPECT_FALSE(supported("Draw | ValidTgts$ Any | TargetMin$ 0 | TargetMax$ 2"));
    EXPECT_FALSE(supported("Mill | ValidTgts$ Creature,Player | TargetMin$ 0 | TargetMax$ 2"));
}

TEST(TargetsManySpecTest, ImpossibleBoundsStayRefused)
{
    EXPECT_FALSE(supported("Draw | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ 0"));
    EXPECT_FALSE(supported("GainLife | ValidTgts$ Player | TargetMin$ 3 | TargetMax$ 2 | LifeAmount$ 1"));
}

TEST(TargetsManySpecTest, OtherPlayerEffectsKeepTheirAnswer)
{
    // Discard has read several target players since A4; Counter reads several arrows since S1b.
    EXPECT_TRUE(supported("Discard | ValidTgts$ Player | TargetMin$ 0 | TargetMax$ 2 | NumCards$ 1 | Mode$ TgtChoose"));
    EXPECT_TRUE(supported("Counter | TargetType$ Spell | ValidTgts$ Card | TargetMin$ 0 | TargetMax$ 2"));
}

namespace
{
const char *kModes = "SVar:DBLife:DB$ GainLife | Pawprint$ 1 | LifeAmount$ 2\n"
                     "SVar:DBDraw:DB$ Draw | Pawprint$ 2 | NumCards$ 1\n";
}

TEST(TargetsManySpecTest, CharmPawprintIsSupported)
{
    EXPECT_TRUE(supported("Charm | Choices$ DBLife,DBDraw | CharmNum$ 5 | MinCharmNum$ 0 | CanRepeatModes$ True | "
                          "Pawprint$ 5",
                          kModes));
}

TEST(TargetsManySpecTest, CharmPawprintNeedsAWeightOnEveryMode)
{
    EXPECT_FALSE(supported("Charm | Choices$ DBLife,DBNone | CharmNum$ 5 | Pawprint$ 5",
                           "SVar:DBLife:DB$ GainLife | Pawprint$ 1 | LifeAmount$ 2\n"
                           "SVar:DBNone:DB$ Draw | NumCards$ 1\n"));
    EXPECT_FALSE(supported("Charm | Choices$ DBLife,DBDraw | CharmNum$ 5 | Pawprint$ 0", kModes));
    EXPECT_FALSE(supported("Charm | Choices$ DBLife,DBDraw | CharmNum$ 5 | Pawprint$ X", kModes));
}

TEST(TargetsManySpecTest, PawprintOnOtherEffectsStaysRefused)
{
    EXPECT_FALSE(supported("Draw | NumCards$ 1 | Pawprint$ 1"));
    EXPECT_FALSE(supported("GenericChoice | Choices$ DBLife,DBDraw", kModes));
}

TEST(TargetsManySpecTest, ModeWithoutACharmBudgetKeepsItsPawprintRefusal)
{
    EXPECT_FALSE(supported("Charm | Choices$ DBLife,DBDraw | CharmNum$ 1", kModes));
}

TEST(TargetsManySpecTest, CounterTakesUpToNTargets)
{
    EXPECT_TRUE(supported("Counter | TargetType$ Spell | ValidTgts$ Card | TargetMin$ 0 | TargetMax$ 4"));
    EXPECT_TRUE(supported("Counter | TargetType$ Spell,Activated,Triggered | ValidTgts$ Card | TargetMin$ 0 | "
                          "TargetMax$ 4"));
    EXPECT_TRUE(supported("Counter | TargetType$ Spell | ValidTgts$ Card | TargetMin$ 0 | TargetMax$ X",
                          "SVar:X:Count$xPaid"));
    EXPECT_FALSE(supported("Counter | TargetType$ Spell | ValidTgts$ Card | TargetMin$ 3 | TargetMax$ 2"));
    EXPECT_FALSE(supported("Counter | TargetType$ Spell | ValidTgts$ Card | TargetMin$ 0 | TargetMax$ 0"));
}

TEST(TargetsManySpecTest, BecomeMonarchReadsAPlayerTarget)
{
    EXPECT_TRUE(supported("BecomeMonarch | ValidTgts$ Player"));
    EXPECT_TRUE(supported("BecomeMonarch | ValidTgts$ Opponent"));
    // a card target, or a term that may name one, is not a player
    EXPECT_FALSE(supported("BecomeMonarch | ValidTgts$ Creature"));
    EXPECT_FALSE(supported("BecomeMonarch | ValidTgts$ Any"));
    EXPECT_TRUE(supported("BecomeMonarch"));
}
