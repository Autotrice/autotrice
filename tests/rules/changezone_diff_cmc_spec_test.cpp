// W23-5 ChangeZone TargetsWithDifferentCMC: Distinct mana value target enforcement on targeted ChangeZone
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 ? s.abilities[0].reasons : QStringList{QStringLiteral("missing")};
}

bool supported(const char *ability, const char *extra = "")
{
    return reasonsOf(ability, extra).isEmpty();
}
} // namespace

TEST(ChangezoneDiffCmcSpecTest, TargetedShapesWithTrueAreSupported)
{
    // Agadeem's Awakening shape: 0..Y with cmcLEX
    EXPECT_TRUE(supported("ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 0 | TargetMax$ Y | "
                          "ValidTgts$ Creature.YouOwn+cmcLEX | TargetsWithDifferentCMC$ True",
                          "SVar:X:Count$xPaid\nSVar:Y:Count$ValidGraveyard Creature.YouOwn\n"));
    // Long Rest shape: X..X with Card.YouOwn
    EXPECT_TRUE(supported("ChangeZone | Origin$ Graveyard | Destination$ Hand | TargetMin$ X | TargetMax$ X | "
                          "TargetsWithDifferentCMC$ True | ValidTgts$ Card.YouOwn | RememberChanged$ True",
                          "SVar:X:Count$xPaid\n"));
    // Fixed multi-target range
    EXPECT_TRUE(supported("ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 0 | TargetMax$ 3 | "
                          "TargetsWithDifferentCMC$ True | ValidTgts$ Creature.YouOwn"));
}

TEST(ChangezoneDiffCmcSpecTest, InvalidValuesAndNonTargetedShapesRefuse)
{
    EXPECT_TRUE(reasonsOf("ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 0 | TargetMax$ 3 | "
                          "TargetsWithDifferentCMC$ False | ValidTgts$ Creature.YouOwn")
                    .contains(QStringLiteral("param:ChangeZone.TargetsWithDifferentCMC")));
    EXPECT_TRUE(reasonsOf("ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 0 | TargetMax$ 3 | "
                          "TargetsWithDifferentCMC$ Maybe | ValidTgts$ Creature.YouOwn")
                    .contains(QStringLiteral("param:ChangeZone.TargetsWithDifferentCMC")));
    // Non-targeted / player-targeted / ChangeZoneAll / other APIs stay manual
    EXPECT_TRUE(reasonsOf("ChangeZone | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature | "
                          "TargetsWithDifferentCMC$ True")
                    .contains(QStringLiteral("param:ChangeZone.TargetsWithDifferentCMC")));
    EXPECT_TRUE(reasonsOf("ChangeZone | Origin$ Graveyard | Destination$ Battlefield | Defined$ Self | "
                          "TargetsWithDifferentCMC$ True")
                    .contains(QStringLiteral("param:ChangeZone.TargetsWithDifferentCMC")));
    EXPECT_TRUE(reasonsOf("ChangeZone | Origin$ Hand | Destination$ Exile | ValidTgts$ Player | "
                          "TargetsWithDifferentCMC$ True")
                    .contains(QStringLiteral("param:ChangeZone.TargetsWithDifferentCMC")));
    EXPECT_TRUE(reasonsOf("ChangeZoneAll | Origin$ Graveyard | Destination$ Hand | ChangeType$ Creature | "
                          "TargetsWithDifferentCMC$ True")
                    .contains(QStringLiteral("param:ChangeZoneAll.TargetsWithDifferentCMC")));
    EXPECT_TRUE(reasonsOf("Destroy | ValidTgts$ Creature | TargetMax$ 2 | TargetsWithDifferentCMC$ True")
                    .contains(QStringLiteral("param:Destroy.TargetsWithDifferentCMC")));
}

TEST(ChangezoneDiffCmcSpecTest, ZoneMoveSpecParsesTargetsWithDifferentCmc)
{
    const ZoneMoveSpec ok = ZoneMoveSpec::parse(ScriptAbility::parse(
        "SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 0 | TargetMax$ 3 | "
        "TargetsWithDifferentCMC$ True | ValidTgts$ Creature.YouOwn"));
    EXPECT_TRUE(ok.targetsWithDifferentCmc);
    EXPECT_TRUE(ok.unsupported.isEmpty());

    const ZoneMoveSpec bad = ZoneMoveSpec::parse(ScriptAbility::parse(
        "SP$ ChangeZone | Origin$ Graveyard | Destination$ Battlefield | TargetMin$ 0 | TargetMax$ 3 | "
        "TargetsWithDifferentCMC$ Bogus | ValidTgts$ Creature.YouOwn"));
    EXPECT_FALSE(bad.targetsWithDifferentCmc);
    EXPECT_TRUE(bad.unsupported.contains(QStringLiteral("zone-param:TargetsWithDifferentCMC")));
}
