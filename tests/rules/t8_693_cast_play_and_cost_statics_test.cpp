// t8-693: cast, play and cost statics. Scripts are copies of the card lines (no card-name logic in the code).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/land_play_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport support(const char *text)
{
    return checkSupport(CardScript::parse(QString::fromLatin1(text)).faces[0]);
}

QString reasons(const FaceSupport &s)
{
    return s.vetoReasons.join(QLatin1Char(';'));
}
} // namespace

TEST(T8693, ACantPlayLandNamingTheLandsOfASharedNameIsRead)
{
    const FaceSupport s =
        support("Name:A\nManaCost:1\nTypes:Enchantment\n"
                "S:Mode$ CantPlayLand | ValidCard$ Land.nonBasic+sharesNameWith NonToken | Description$ x\n");
    EXPECT_FALSE(s.vetoed) << reasons(s).toStdString();
}

TEST(T8693, TheForbidKeepsTheSelectorToJudgeThePlayedLand)
{
    const ScriptAbility line = ScriptAbility::parse(
        QStringLiteral("Mode$ CantPlayLand | ValidCard$ Land.nonBasic+sharesNameWith NonToken | Description$ x"));
    const LandPlayStatic spec = LandPlayStatic::parse(line);
    EXPECT_TRUE(spec.isSupported());
    EXPECT_TRUE(spec.forbids);
    EXPECT_TRUE(spec.filtered);
}

TEST(T8693, ASelectorThatReadsTheHostStaysManual)
{
    EXPECT_TRUE(support("Name:A\nManaCost:1\nTypes:Enchantment\n"
                        "S:Mode$ CantPlayLand | ValidCard$ Land.NamedCard\n")
                    .vetoed);
    EXPECT_TRUE(support("Name:A\nManaCost:1\nTypes:Enchantment\n"
                        "S:Mode$ CantPlayLand | ValidCard$ Land.nonBasic+Self\n")
                    .vetoed);
}

TEST(T8693, AnUnfilteredForbidIsNotFiltered)
{
    const LandPlayStatic spec = LandPlayStatic::parse(
        ScriptAbility::parse(QStringLiteral("Mode$ CantPlayLand | ValidCard$ Land | Player$ Opponent")));
    EXPECT_TRUE(spec.isSupported());
    EXPECT_FALSE(spec.filtered);
}

TEST(T8693, CastModesTheServerDoesNotRunStayManual)
{
    // Teamwork and Bestow casts from the graveyard have no server payment yet (the Unlock cost change is priced).
    EXPECT_TRUE(support("Name:A\nManaCost:2 B\nTypes:Creature Beast\nPT:6/6\nK:Flash\n"
                        "S:Mode$ Continuous | Affected$ Card.Self | MayPlay$ True | ValidSA$ Spell.Teamwork | "
                        "AffectedZone$ Graveyard | EffectZone$ Graveyard | Description$ x\n")
                    .vetoed);
    EXPECT_FALSE(
        support("Name:A\nManaCost:1\nTypes:Creature Human\nPT:1/1\n"
                "S:Mode$ ReduceCost | ValidSpell$ Static.Unlock | Activator$ You | Amount$ 1 | Description$ x\n")
            .vetoed);
}

TEST(T8693, GraveyardBlitzAndWarpPermissionsAreRead)
{
    EXPECT_FALSE(support("Name:A\nManaCost:2 B\nTypes:Creature Beast\nPT:6/6\nK:Blitz:2 R R Discard<1/Card>\n"
                         "S:Mode$ Continuous | Affected$ Card.Self | MayPlay$ True | ValidSA$ Spell.Blitz | "
                         "AffectedZone$ Graveyard | EffectZone$ Graveyard | Description$ x\n")
                     .vetoed);
    EXPECT_FALSE(support("Name:A\nManaCost:2 B\nTypes:Creature Beast\nPT:6/6\nK:Warp:1 R\n"
                         "S:Mode$ Continuous | Affected$ Card.Self | MayPlay$ True | ValidSA$ Spell.Warp | "
                         "AffectedZone$ Graveyard | EffectZone$ Graveyard | Description$ x\n")
                     .vetoed);
}
