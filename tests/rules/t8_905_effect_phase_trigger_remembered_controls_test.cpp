// t8-905: an Effect's Phase trigger on the player who controls a remembered card
// (`Player.controlsCard.IsRemembered`, `Player.controlsCreature.IsRemembered_GE1`). Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>
#include <libcockatrice/rules/trigger_spec.h>

using namespace rules;

namespace
{
QStringList allReasons(const QString &text)
{
    const CardScript script = CardScript::parse(text);
    const FaceSupport s = checkSupport(script.faces[0]);
    QStringList out;
    for (const AbilitySupport &a : s.abilities) {
        out << a.reasons;
    }
    return out;
}

QString effectCard(const QString &trigger)
{
    return QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Orc\nPT:2/2\n"
                          "A:AB$ Effect | Cost$ T | ValidTgts$ Creature | Duration$ Permanent | ExileOnMoved$ "
                          "Battlefield | RememberObjects$ Targeted | Triggers$ Gone\n"
                          "SVar:Gone:") +
           trigger +
           QStringLiteral("\nSVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n");
}
} // namespace

TEST(T8905RememberedControlsTest, ControlsCardUntapStepIsSupported)
{
    EXPECT_EQ(
        allReasons(effectCard(QStringLiteral("Mode$ Phase | Phase$ Untap | ValidPlayer$ "
                                             "Player.controlsCard.IsRemembered | Execute$ Exile | Static$ True"))),
        QStringList{});
}

TEST(T8905RememberedControlsTest, ControlsCreatureBeginCombatIsSupported)
{
    EXPECT_EQ(allReasons(effectCard(QStringLiteral("Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ "
                                                   "Player.controlsCreature.IsRemembered_GE1 | Execute$ Exile | "
                                                   "Static$ True"))),
              QStringList{});
}

TEST(T8905RememberedControlsTest, ControlsCreatureReadsItsOwnFilter)
{
    const TriggerSpec spec = TriggerSpec::parse(ScriptAbility::parse(
        "Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ Player.controlsCreature.IsRemembered_GE1 | Execute$ X"));
    EXPECT_TRUE(spec.unsupported.isEmpty()) << spec.unsupported.join(", ").toStdString();
    EXPECT_EQ(spec.player, TriggerSpec::PlayerFilter::ControlsRememberedCreature);
}

TEST(T8905RememberedControlsTest, ControlsCardWithoutRememberedCardsStaysManual)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Orc\nPT:2/2\n"
                       "A:AB$ Effect | Cost$ T | Duration$ Permanent | Triggers$ Gone\n"
                       "SVar:Gone:Mode$ Phase | Phase$ Untap | ValidPlayer$ Player.controlsCard.IsRemembered | "
                       "Execute$ Exile | Static$ True\n"
                       "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile\n");
    EXPECT_FALSE(allReasons(text).isEmpty());
}

namespace
{
QString soloistLike(const QString &who)
{
    return QStringLiteral("Name:Test\nManaCost:3 R\nTypes:Creature Human\nPT:3/2\n"
                          "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Land.YouCtrl | "
                          "TriggerZones$ Battlefield | Execute$ TrigEffect\n"
                          "SVar:TrigEffect:DB$ Effect | ValidTgts$ Creature.OppCtrl | IsCurse$ True | RememberObjects$ "
                          "Targeted | Triggers$ MustAttackTrig | Duration$ Permanent | ExileOnMoved$ Battlefield\n"
                          "SVar:MustAttackTrig:Mode$ Phase | Phase$ BeginCombat | ValidPlayer$ ") +
           who +
           QStringLiteral(" | Execute$ TrigPump | Static$ True\n"
                          "SVar:TrigPump:DB$ Animate | Defined$ Remembered | staticAbilities$ MustAttack | "
                          "Duration$ UntilEndOfCombat | SubAbility$ ExileSelf\n"
                          "SVar:MustAttack:Mode$ MustAttack | ValidCreature$ Card.Self\n"
                          "SVar:ExileSelf:DB$ ChangeZone | Origin$ Command | Destination$ Exile | Defined$ Self\n");
}
} // namespace

TEST(T8905RememberedControlsTest, BehemothShapeIsSupported)
{
    EXPECT_EQ(allReasons(soloistLike(QStringLiteral("Player.controlsCreature.IsRemembered_GE1"))), QStringList{});
}

TEST(T8905RememberedControlsTest, PrintedPhaseTriggerOnControlsRememberedStaysManual)
{
    for (const char *who : {"Player.controlsCard.IsRemembered", "Player.controlsCreature.IsRemembered_GE1"}) {
        const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Creature Orc\nPT:2/2\n"
                                            "T:Mode$ Phase | Phase$ Upkeep | ValidPlayer$ ") +
                             QString::fromLatin1(who) +
                             QStringLiteral(" | TriggerZones$ Battlefield | Execute$ Exile\n"
                                            "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Battlefield | "
                                            "Destination$ Exile\n");
        EXPECT_FALSE(allReasons(text).isEmpty()) << who;
    }
}

TEST(T8905RememberedControlsTest, TelekinesisStaysManualOnActivatedThisGameGate)
{
    const QStringList reasons = allReasons(QStringLiteral(
        "Name:Test\nManaCost:U U\nTypes:Instant\n"
        "A:SP$ Tap | ValidTgts$ Creature | SubAbility$ DBPump\n"
        "SVar:DBPump:DB$ Effect | Triggers$ ExileEff | RememberObjects$ Targeted | ExileOnMoved$ Battlefield | "
        "Duration$ Permanent\n"
        "SVar:ExileEff:Mode$ Phase | Phase$ Untap | ValidPlayer$ Player.controlsCard.IsRemembered | Execute$ Exile | "
        "Static$ True\n"
        "SVar:Exile:DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile | ConditionCheckSVar$ "
        "Count$ActivatedThisGame\n"));
    EXPECT_FALSE(reasons.isEmpty());
}
