// Ability lines below are copied from Forge scripts as test input; the cards are not copied.

#include <QFile>
#include <QtGlobal>
#include <gtest/gtest.h>
#include <iostream>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/zone_move_spec.h>

using namespace rules;

namespace
{
QStringList reasons(const char *text)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromLatin1(text)));
}
} // namespace

TEST(ZoneForgetTargets, AcceptedBesideRememberTargets)
{
    // Restoration Angel, Turn to Mist, Ruin Ghost.
    EXPECT_EQ(reasons("DB$ ChangeZone | ValidTgts$ Creature.nonAngel+YouCtrl | TgtPrompt$ Select target non-Angel "
                      "creature you control | Origin$ Battlefield | Destination$ Exile | RememberTargets$ True | "
                      "ForgetOtherTargets$ True | SubAbility$ RestorationReturn"),
              QStringList{});
    EXPECT_EQ(reasons("SP$ ChangeZone | Origin$ Battlefield | Destination$ Exile | ValidTgts$ Creature | "
                      "RememberTargets$ True | ForgetOtherTargets$ True | SubAbility$ DelTrig"),
              QStringList{});
    EXPECT_EQ(reasons("AB$ ChangeZone | Cost$ W T | TargetMin$ 1 | ValidTgts$ Land.YouCtrl | TgtPrompt$ x | "
                      "RememberTargets$ True | ForgetOtherTargets$ True | Origin$ Battlefield | Destination$ Exile | "
                      "SubAbility$ DBReturn"),
              QStringList{});
}

TEST(ZoneForgetTargets, RefusedAloneOrWithAnotherValue)
{
    const QStringList blocked{QStringLiteral("param:ChangeZone.ForgetOtherTargets")};
    EXPECT_EQ(reasons("DB$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
                      "ForgetOtherTargets$ True"),
              blocked);
    EXPECT_EQ(reasons("DB$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
                      "RememberTargets$ True | ForgetOtherTargets$ False"),
              blocked);
    EXPECT_EQ(reasons("DB$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | "
                      "RememberTargets$ False | ForgetOtherTargets$ True"),
              (QStringList{blocked.first(), QStringLiteral("param:ChangeZone.RememberTargets")}));
}

TEST(ZoneForgetTargets, SetsTheSameFlagAsForgetOtherRemembered)
{
    const auto spec = ZoneMoveSpec::parse(ScriptAbility::parse(
        "DB$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | RememberTargets$ True | "
        "ForgetOtherTargets$ True"));
    EXPECT_TRUE(spec.unsupported.isEmpty());
    EXPECT_TRUE(spec.forgetOtherRemembered);
    EXPECT_TRUE(spec.rememberTargets);
    // A False on one key must not undo a True on the other.
    const auto both = ZoneMoveSpec::parse(ScriptAbility::parse(
        "DB$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | RememberTargets$ True | "
        "ForgetOtherTargets$ False | ForgetOtherRemembered$ True"));
    EXPECT_TRUE(both.forgetOtherRemembered);
    const auto none = ZoneMoveSpec::parse(ScriptAbility::parse(
        "DB$ ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | RememberTargets$ True"));
    EXPECT_FALSE(none.forgetOtherRemembered);
}

// The real scripts, when the Forge card folder is available (FORGE_CARDSFOLDER): each face is checked and its
// verdict printed; the flicker link itself must give no reason.
TEST(ZoneForgetTargets, RealScripts)
{
    const QString folder = qEnvironmentVariable("FORGE_CARDSFOLDER");
    if (folder.isEmpty()) {
        GTEST_SKIP() << "FORGE_CARDSFOLDER not set";
    }
    for (const char *file : {"e/eldrazi_displacer", "f/felidar_guardian", "r/restoration_angel", "r/ruin_ghost",
                             "w/wispweaver_angel", "t/turn_to_mist"}) {
        QFile f(folder + "/" + QString::fromLatin1(file) + ".txt");
        ASSERT_TRUE(f.open(QIODevice::ReadOnly)) << file;
        const CardScript script = CardScript::parse(QString::fromUtf8(f.readAll()));
        ASSERT_FALSE(script.faces.isEmpty());
        const FaceSupport s = checkSupport(script.faces[0]);
        for (const AbilitySupport &a : s.abilities) {
            std::cout << file << ": " << (a.supported ? "supported" : "manual: ") << a.reasons.join(", ").toStdString()
                      << "\n";
            for (const QString &reason : a.reasons) {
                EXPECT_FALSE(reason.contains(QLatin1String("ForgetOtherTargets"))) << file;
            }
        }
    }
}
