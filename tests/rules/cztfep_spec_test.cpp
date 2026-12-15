// ChangeZone TargetsForEachPlayer$: one target per player/opponent, each moved independently.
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

TEST(CztfepSpecTest, OpponentsBounceOneEach)
{
    EXPECT_TRUE(supported(
        "ChangeZone | Origin$ Battlefield | Destination$ Hand | ValidTgts$ Artifact.OppCtrl,Creature.OppCtrl | "
        "TargetMin$ 0 | TargetMax$ OneEach | TargetsForEachPlayer$ True | "
        "ValidTgtsDesc$ artifact or creature each opponent controls",
        "SVar:OneEach:PlayerCountOpponents$Amount"));
}

TEST(CztfepSpecTest, PlayersExileOneEach)
{
    EXPECT_TRUE(
        supported("ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Permanent.nonLand+nonSaga | "
                  "TargetMin$ 0 | TargetMax$ OneEach | TargetsForEachPlayer$ True",
                  "SVar:OneEach:PlayerCountPlayers$Amount"));
}

TEST(CztfepSpecTest, FalseFlagStaysManual)
{
    EXPECT_FALSE(supported("ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.OppCtrl | "
                           "TargetMax$ OneEach | TargetsForEachPlayer$ False",
                           "SVar:OneEach:PlayerCountOpponents$Amount"));
}

TEST(CztfepSpecTest, SubAbilityLinkExileOneEach)
{
    // The chain link a trigger's Execute$ points at reads the same form.
    EXPECT_TRUE(
        supported("Draw | NumCards$ 1 | SubAbility$ Exi",
                  "SVar:Exi:DB$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature.OppCtrl | "
                  "TargetMin$ 0 | TargetMax$ OneEach | TargetsForEachPlayer$ True\n"
                  "SVar:OneEach:PlayerCountOpponents$Amount"));
}
