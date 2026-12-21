// t5b-duration-tail: Durations: Clone, UntilUnattached, UntilHostLeavesPlay, UntilTargetedUntaps, next-turn forms;
// loseControl:*. After the coverage re-check only `duration:UntilEndOfCombatYourNextTurn` was still refused (Brazen
// Cannonade: an Effect that only grants a MayPlay permission), so that is the form read here. Scripts are made-up
// cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/effects/effect_static.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList effectReasons(const QString &link, const QMap<QString, QString> &svars = {})
{
    return EffectStaticSpec::parse(ScriptAbility::parse(link), svars).reasons;
}

/// The play permission Brazen Cannonade's Effect hosts: "you may play the exiled card".
const QString kPlay = QStringLiteral("Mode$ Continuous | MayPlay$ True | Affected$ Card.IsRemembered | AffectedZone$ "
                                     "Exile");
const QString kDuration = QStringLiteral(" | Duration$ UntilEndOfCombatYourNextTurn");
} // namespace

TEST(TrainT5bDurationTail, EndOfCombatOnYourNextTurnRunsAPlayPermission)
{
    // The one remaining reason of the slice: the permission lasts through the combat of the permitted player's
    // next turn, not to the end of the turn.
    const QStringList reasons =
        effectReasons(QStringLiteral("DB$ Effect | StaticAbilities$ Play | RememberObjects$ Remembered") + kDuration,
                      {{QStringLiteral("Play"), kPlay}});
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

TEST(TrainT5bDurationTail, TheDurationIsMarkedForTheServer)
{
    const EffectStaticSpec spec = EffectStaticSpec::parse(
        ScriptAbility::parse(QStringLiteral("DB$ Effect | StaticAbilities$ Play | RememberObjects$ Remembered") +
                             kDuration),
        {{QStringLiteral("Play"), kPlay}});
    EXPECT_TRUE(spec.untilEndOfCombatNextTurn);
    EXPECT_EQ(spec.mayPlay, QStringList{QStringLiteral("Play")});
}

TEST(TrainT5bDurationTail, AnOrdinaryStaticStaysManual)
{
    // Only a play permission can end at that combat; a stored static has no such lapse.
    const QStringList reasons = effectReasons(
        QStringLiteral("DB$ Effect | StaticAbilities$ S") + kDuration,
        {{QStringLiteral("S"), QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1")}});
    EXPECT_TRUE(reasons.contains(QStringLiteral("duration:UntilEndOfCombatYourNextTurn")))
        << reasons.join(',').toStdString();
}

TEST(TrainT5bDurationTail, ATriggerStaysManual)
{
    const QStringList reasons =
        effectReasons(QStringLiteral("DB$ Effect | Triggers$ Trig") + kDuration,
                      {{QStringLiteral("Trig"), QStringLiteral("Mode$ ChangesZone | Origin$ Any | Destination$ "
                                                               "Battlefield | ValidCard$ Card.Self | Execute$ Heal")},
                       {QStringLiteral("Heal"), QStringLiteral("DB$ GainLife | Defined$ You | LifeAmount$ 2")}});
    EXPECT_TRUE(reasons.contains(QStringLiteral("duration:UntilEndOfCombatYourNextTurn")))
        << reasons.join(',').toStdString();
}

TEST(TrainT5bDurationTail, APermissionSharingTheLinkWithAnotherStaticStaysManual)
{
    const QStringList reasons =
        effectReasons(QStringLiteral("DB$ Effect | StaticAbilities$ Play,Big") + kDuration,
                      {{QStringLiteral("Play"), kPlay},
                       {QStringLiteral("Big"), QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | "
                                                              "AddToughness$ 1")}});
    EXPECT_TRUE(reasons.contains(QStringLiteral("duration:UntilEndOfCombatYourNextTurn")))
        << reasons.join(',').toStdString();
}

TEST(TrainT5bDurationTail, TheOtherReadDurationsAreUnchanged)
{
    // UntilYourNextEndStep (the permission template) and the end-of-turn default still parse as before.
    const QString play = QStringLiteral("DB$ Effect | StaticAbilities$ Play | RememberObjects$ Remembered");
    EXPECT_TRUE(
        effectReasons(play + QStringLiteral(" | Duration$ UntilYourNextEndStep"), {{QStringLiteral("Play"), kPlay}})
            .isEmpty());
    EXPECT_TRUE(effectReasons(play + QStringLiteral(" | Duration$ UntilTheEndOfYourNextTurn"),
                              {{QStringLiteral("Play"), kPlay}})
                    .isEmpty());
    // An unknown duration is still refused under its own name.
    const QStringList unknown =
        effectReasons(play + QStringLiteral(" | Duration$ UntilAnimatedFaceup"), {{QStringLiteral("Play"), kPlay}});
    EXPECT_TRUE(unknown.contains(QStringLiteral("duration:UntilAnimatedFaceup"))) << unknown.join(',').toStdString();
}
