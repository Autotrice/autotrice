/** @file continuous_effect_zone_test.cpp
 *  @brief EffectZone$ Battlefield on a Mode$ Continuous static is the default zone; other zones stay manual.
 *  @ingroup Tests
 */

#include <QStringList>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/control_spec.h>
#include <libcockatrice/rules/keyword_grant.h>
#include <libcockatrice/rules/play_permission_static.h>
#include <libcockatrice/rules/pt_static.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/statics/static_checks.h>

using namespace rules;

namespace
{

QStringList reasonsFor(const QString &line)
{
    CardFace face;
    QStringList reasons;
    statics::checkContinuous(face, ScriptAbility::parse(line), reasons);
    return reasons;
}

QStringList vetoOf(const QString &staticLine)
{
    const QString text =
        QStringLiteral("Name:Made Up\nManaCost:2 G\nTypes:Creature Test\nPT:1/1\nS:") + staticLine + "\n";
    return checkSupport(CardScript::parse(text).faces[0]).vetoReasons;
}

const QString kCosted = QStringLiteral("Mode$ Continuous | Affected$ Card.Self | CheckSVar$ X | SVarCompare$ GE3 | "
                                       "EffectZone$ Graveyard | AffectedZone$ Graveyard | AddKeyword$ Flashback:2 G\n"
                                       "SVar:X:Count$YourLifeTotal");

} // namespace

// R2b: a granted Flashback with its own plain-mana cost, from a host in the graveyard or on the battlefield.
TEST(ContinuousEffectZone, CostedFlashbackGrantIsRead)
{
    const PlayPermissionStatic spec = PlayPermissionStatic::parse(ScriptAbility::parse(QStringLiteral(
        "Mode$ Continuous | Affected$ Lesson.YouOwn | AffectedZone$ Graveyard | AddKeyword$ Flashback:1")));
    EXPECT_TRUE(spec.isSupported()) << spec.reasons.join(',').toStdString();
    EXPECT_TRUE(spec.flashback);
    EXPECT_TRUE(spec.exileAfter);
    EXPECT_EQ(spec.altCost, QStringLiteral("1"));
    EXPECT_EQ(spec.effectZone, QStringLiteral("Battlefield"));
}

TEST(ContinuousEffectZone, GraveyardHostedFlashbackGrantIsRead)
{
    const PlayPermissionStatic spec = PlayPermissionStatic::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ Card.Self | EffectZone$ Graveyard | AffectedZone$ Graveyard | "
                       "AddKeyword$ Flashback:2 G")));
    EXPECT_TRUE(spec.isSupported());
    EXPECT_EQ(spec.effectZone, QStringLiteral("Graveyard"));
    EXPECT_EQ(spec.altCost, QStringLiteral("2 G"));
}

TEST(ContinuousEffectZone, UnreadableFlashbackCostOrHostZoneStaysManual)
{
    for (const char *line :
         {"Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Graveyard | AddKeyword$ Flashback:X G",
          "Mode$ Continuous | Affected$ Card.Self | AffectedZone$ Graveyard | AddKeyword$ Flashback:Sac<1/Creature>",
          "Mode$ Continuous | Affected$ Card.Self | EffectZone$ Command | AffectedZone$ Graveyard | "
          "AddKeyword$ Flashback:1 R"}) {
        EXPECT_FALSE(PlayPermissionStatic::parse(ScriptAbility::parse(QString::fromLatin1(line))).isSupported())
            << line;
    }
}

TEST(ContinuousEffectZone, GatedCostedFlashbackPassesTheSupportCheck)
{
    const QStringList veto = vetoOf(kCosted);
    EXPECT_TRUE(veto.isEmpty()) << veto.join(',').toStdString();
}

TEST(ContinuousEffectZone, BattlefieldIsTheDefaultZone)
{
    const QStringList reasons =
        reasonsFor(QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1 | "
                                  "EffectZone$ Battlefield"));
    EXPECT_FALSE(reasons.contains(QStringLiteral("static-param:Continuous.EffectZone")))
        << reasons.join(',').toStdString();
}

TEST(ContinuousEffectZone, OtherZonesStayManual)
{
    const QStringList commandReasons =
        reasonsFor(QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1 | "
                                  "EffectZone$ Command"));
    EXPECT_FALSE(commandReasons.contains(QStringLiteral("static-param:Continuous.EffectZone")))
        << commandReasons.join(',').toStdString();
    const QStringList stackReasons =
        reasonsFor(QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1 | "
                                  "EffectZone$ Stack"));
    EXPECT_TRUE(stackReasons.contains(QStringLiteral("static-param:Continuous.EffectZone")));
}

TEST(ContinuousEffectZone, GoadIsRead)
{
    const QStringList reasons =
        reasonsFor(QStringLiteral("Mode$ Continuous | AffectedDefined$ Enchanted | Affected$ Creature | Goad$ True"));
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(',').toStdString();
}

TEST(ContinuousEffectZone, RuntimeParsersAcceptBattlefield)
{
    const ScriptAbility buff = ScriptAbility::parse(QStringLiteral(
        "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1 | EffectZone$ Battlefield"));
    const PtStatic pt = PtStatic::parse(buff);
    EXPECT_EQ(pt.kind, PtStatic::Additive);
    EXPECT_EQ(pt.power.constant, 1);
    EXPECT_TRUE(reasonsFor(QStringLiteral("Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | "
                                          "AddToughness$ 1 | EffectZone$ Battlefield"))
                    .isEmpty());
    const ScriptAbility command = ScriptAbility::parse(QStringLiteral(
        "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1 | EffectZone$ Command"));
    EXPECT_EQ(PtStatic::parse(command).kind, PtStatic::Additive);
    const ScriptAbility stack = ScriptAbility::parse(QStringLiteral(
        "Mode$ Continuous | Affected$ Creature.YouCtrl | AddPower$ 1 | AddToughness$ 1 | EffectZone$ Stack"));
    EXPECT_EQ(PtStatic::parse(stack).kind, PtStatic::Unsupported);
}

TEST(ContinuousEffectZone, GainControlStatic)
{
    const ControlSpec on = ControlSpec::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ Creature.Other | GainControl$ You | EffectZone$ Battlefield")));
    EXPECT_TRUE(on.isSupported()) << on.reasons.join(',').toStdString();
    const ControlSpec off = ControlSpec::parse(ScriptAbility::parse(
        QStringLiteral("Mode$ Continuous | Affected$ Creature.Other | GainControl$ You | EffectZone$ Graveyard")));
    EXPECT_FALSE(off.isSupported());
}

// R2b: a TypeCycling a battlefield static gives to cards in hand is read by the server's cycling check.
TEST(ContinuousEffectZone, TypeCyclingHandGrantIsRead)
{
    const char *line = "Mode$ Continuous | Affected$ Sliver | EffectZone$ Battlefield | AffectedZone$ Hand | "
                       "AddKeyword$ TypeCycling:Sliver:3";
    const ZoneKeywordGrant grant = ZoneKeywordGrant::parse(ScriptAbility::parse(QString::fromLatin1(line)));
    EXPECT_TRUE(grant.supported()) << grant.unsupported.join(',').toStdString();
    EXPECT_EQ(grant.keywords, QStringList({"TypeCycling:Sliver:3"}));
    EXPECT_TRUE(vetoOf(QString::fromLatin1(line)).isEmpty())
        << vetoOf(QString::fromLatin1(line)).join(',').toStdString();
}

TEST(ContinuousEffectZone, HandGrantsWithoutAReaderStayManual)
{
    for (const char *keyword : {"Embalm:3 W", "Madness:ManaCost", "TypeCycling:Basic"}) {
        const QString line =
            QStringLiteral("Mode$ Continuous | Affected$ Card.YouOwn | AffectedZone$ Hand | AddKeyword$ ") +
            QString::fromLatin1(keyword);
        const QStringList veto = vetoOf(line);
        EXPECT_TRUE(veto.contains(QStringLiteral("zone-keyword:") + QString::fromLatin1(keyword).section(':', 0, 0)))
            << keyword << ": " << veto.join(',').toStdString();
    }
}

TEST(ContinuousEffectZone, GraveyardActivatedGrantAndNameCopyStayManual)
{
    EXPECT_FALSE(vetoOf(QStringLiteral("Mode$ Continuous | EffectZone$ Graveyard | AffectedZone$ Graveyard | "
                                       "Affected$ Card.Self | Condition$ MaxSpeed | AddAbility$ ABDraw\n"
                                       "SVar:ABDraw:AB$ Draw | Cost$ 3 ExileFromGrave<1/CARDNAME> | "
                                       "ActivationZone$ Graveyard | NumCards$ 1"))
                     .isEmpty());
    // #2506 reads a graveyard static's AddHiddenKeyword$ into the graveyard cards' facts (Muscle Burst counts).
    EXPECT_TRUE(vetoOf(QStringLiteral("Mode$ Continuous | Affected$ Card.Self | EffectZone$ Graveyard | "
                                      "AffectedZone$ Graveyard | AddHiddenKeyword$ CARDNAME count as Muscle Burst."))
                    .isEmpty());
}
