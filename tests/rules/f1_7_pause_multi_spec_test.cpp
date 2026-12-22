// F1-7 pause multi-pick & scry/surveil: Level 3 pause for several picks, scry/surveil, and trailing chain links
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 ? s.abilities[0].reasons : QStringList{QStringLiteral("bad-count")};
}

bool supported(const char *ability, const char *extra = "")
{
    return reasonsOf(ability, extra).isEmpty();
}
} // namespace

TEST(F17PauseMultiSpecTest, ScryAndSurveilAfterEarlierLinksAreSupported)
{
    // Serum Visions: Draw -> Scry
    EXPECT_TRUE(
        supported("Draw | Defined$ You | NumCards$ 1 | SubAbility$ DBScry", "SVar:DBScry:DB$ Scry | ScryNum$ 2\n"));
    // Mill -> Surveil
    EXPECT_TRUE(supported("Mill | Defined$ You | NumCards$ 2 | SubAbility$ DBSurveil",
                          "SVar:DBSurveil:DB$ Surveil | Amount$ 2\n"));
    // Taken by Nightmares: Exile -> conditional Scry
    EXPECT_TRUE(
        supported("ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | SubAbility$ DB",
                  "SVar:DB:DB$ Scry | ConditionPresent$ Enchantment.YouCtrl | ScryNum$ 2\n"));
    // Failed Fording: Bounce -> conditional Surveil
    EXPECT_TRUE(supported(
        "ChangeZone | ValidTgts$ Permanent.nonLand | Origin$ Battlefield | Destination$ Hand | SubAbility$ DB",
        "SVar:DB:DB$ Surveil | Amount$ 1 | ConditionPresent$ Desert.YouCtrl | ConditionCompare$ GE1\n"));
    // Intermediate Scry followed by trailing links
    EXPECT_TRUE(supported("Draw | NumCards$ 1 | SubAbility$ DBScry",
                          "SVar:DBScry:DB$ Scry | ScryNum$ 2 | SubAbility$ DBGain\n"
                          "SVar:DBGain:DB$ GainLife | LifeAmount$ 2\n"));
}

TEST(F17PauseMultiSpecTest, MultiPickAndMultiPlayerChainsAreSupported)
{
    // Smallpox: LoseLife -> multi-player Discard -> multi-player Sac Creature -> multi-player Sac Land
    EXPECT_TRUE(
        supported("LoseLife | Defined$ Player | LifeAmount$ 1 | SubAbility$ DBDiscard",
                  "SVar:DBDiscard:DB$ Discard | Mode$ TgtChoose | Defined$ Player | SubAbility$ DBSacCreature\n"
                  "SVar:DBSacCreature:DB$ Sacrifice | SacValid$ Creature | Defined$ Player | SubAbility$ DBSacLand\n"
                  "SVar:DBSacLand:DB$ Sacrifice | SacValid$ Land | Defined$ Player\n"));
    // Death Cloud: same with X = Count$xPaid
    EXPECT_TRUE(supported(
        "LoseLife | Defined$ Player | LifeAmount$ X | SubAbility$ DBDiscard",
        "SVar:DBDiscard:DB$ Discard | NumCards$ X | Mode$ TgtChoose | Defined$ Player | SubAbility$ DBSacCreature\n"
        "SVar:DBSacCreature:DB$ Sacrifice | Amount$ X | SacValid$ Creature | Defined$ Player | SubAbility$ DBSacLand\n"
        "SVar:DBSacLand:DB$ Sacrifice | Amount$ X | SacValid$ Land | Defined$ Player\n"
        "SVar:X:Count$xPaid\n"));
    // Stupor: Random discard -> chosen discard
    EXPECT_TRUE(supported("Discard | Defined$ Player.Opponent | NumCards$ 1 | Mode$ Random | SubAbility$ DBPick",
                          "SVar:DBPick:DB$ Discard | Defined$ Player.Opponent | NumCards$ 1 | Mode$ TgtChoose\n"));
    // Chained picks across players
    EXPECT_TRUE(supported("Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | SubAbility$ DBOpp",
                          "SVar:DBOpp:DB$ Discard | Defined$ Player.Opponent | NumCards$ 1 | Mode$ TgtChoose\n"));
    EXPECT_TRUE(supported("Token | TokenAmount$ 1 | TokenScript$ w_1_1 | TokenOwner$ You | SubAbility$ DBSac1",
                          "SVar:DBSac1:DB$ Sacrifice | SacValid$ Creature | Defined$ You | SubAbility$ DBSac2\n"
                          "SVar:DBSac2:DB$ Sacrifice | SacValid$ Land | Defined$ You\n"));
}

TEST(F17PauseMultiSpecTest, TrailingLinksAfterPausedPicksAreSupported)
{
    // Blightning: DealDamage -> Discard TargetedPlayer -> Discard TargetedController
    EXPECT_TRUE(
        supported("DealDamage | ValidTgts$ Player,Planeswalker | NumDmg$ 3 | SubAbility$ DBDiscard",
                  "SVar:DBDiscard:DB$ Discard | Defined$ TargetedPlayer | NumCards$ 2 | Mode$ TgtChoose | SubAbility$ "
                  "DBDiscard2\n"
                  "SVar:DBDiscard2:DB$ Discard | Defined$ TargetedController | NumCards$ 2 | Mode$ TgtChoose\n"));
    // Bounce -> Paused Discard -> GainLife
    EXPECT_TRUE(
        supported("ChangeZone | ValidTgts$ Permanent | Origin$ Battlefield | Destination$ Hand | SubAbility$ DB",
                  "SVar:DB:DB$ Discard | Defined$ TargetedOwner | NumCards$ 1 | Mode$ TgtChoose | SubAbility$ G\n"
                  "SVar:G:DB$ GainLife | LifeAmount$ 3\n"));
    // Compelling Deterrence: Bounce -> conditional Discard
    EXPECT_TRUE(supported(
        "ChangeZone | ValidTgts$ Permanent.nonLand | Origin$ Battlefield | Destination$ Hand | SubAbility$ DBDiscard",
        "SVar:DBDiscard:DB$ Discard | Defined$ TargetedOwner | NumCards$ 1 | Mode$ TgtChoose | ConditionPresent$ "
        "Zombie.YouCtrl | ConditionCompare$ GE1\n"));
    // Draw -> Discard -> GainLife
    EXPECT_TRUE(supported("Draw | NumCards$ 2 | SubAbility$ D",
                          "SVar:D:DB$ Discard | Defined$ You | NumCards$ 1 | Mode$ TgtChoose | SubAbility$ G\n"
                          "SVar:G:DB$ GainLife | LifeAmount$ 3\n"));
}

TEST(F17PauseMultiSpecTest, ManualShapesRemainRefused)
{
    // Optional / AnyNumber / RememberDiscarded after earlier hand change stay refused
    EXPECT_TRUE(reasonsOf("ChangeZone | Origin$ Battlefield | Destination$ Hand | Defined$ Self | SubAbility$ DB",
                          "SVar:DB:DB$ Discard | Defined$ You | Mode$ TgtChoose | AnyNumber$ True\n")
                    .contains(QStringLiteral("prompt:after-changezone")));
    EXPECT_TRUE(reasonsOf("ChangeZone | Origin$ Battlefield | Destination$ Hand | Defined$ Self | SubAbility$ DB",
                          "SVar:DB:DB$ Discard | Defined$ You | Mode$ TgtChoose | RememberDiscarded$ True\n")
                    .contains(QStringLiteral("prompt:after-changezone")));
    EXPECT_TRUE(reasonsOf("Token | TokenAmount$ 1 | TokenScript$ w_1_1 | SubAbility$ DB",
                          "SVar:DB:DB$ Sacrifice | SacValid$ Creature | Optional$ True\n")
                    .contains(QStringLiteral("prompt:after-token")));
    // Non-plain branch/choice before a pick remains manual: the server's pausableChain can't pause inside a mode.
    // #2199 made the support check accept this; that is the bug in #2443, so this expectation fails until it is fixed.
    EXPECT_TRUE(reasonsOf("Charm | CharmNum$ 1 | Choices$ T",
                          "SVar:T:DB$ Token | TokenAmount$ 1 | TokenScript$ w_1_1 | SubAbility$ S\n"
                          "SVar:S:DB$ Sacrifice | SacValid$ Creature\n")
                    .contains(QStringLiteral("prompt:after-token")));
    // A pick on a link after the choice stays manual too.
    EXPECT_TRUE(reasonsOf("Charm | CharmNum$ 1 | Choices$ T | SubAbility$ S",
                          "SVar:T:DB$ Token | TokenAmount$ 1 | TokenScript$ w_1_1\n"
                          "SVar:S:DB$ Sacrifice | SacValid$ Creature\n")
                    .contains(QStringLiteral("prompt:after-token")));
    // P1a: a gate on the target that moved off the battlefield is measured when the pause is planned, before the
    // earlier links run, so the target is as it was (CR 608.2h). That is supported whatever the selector reads, as long
    // as the earlier links can't change it first (the Destroy below may regenerate the creature: it stays, out of
    // combat).
    EXPECT_TRUE(supported("ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand | SubAbility$ DB",
                          "SVar:DB:DB$ Scry | ScryNum$ 2 | ConditionDefined$ Targeted | ConditionPresent$ "
                          "Card.tapped\n"));
    EXPECT_TRUE(
        supported("ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Exile | SubAbility$ DB",
                  "SVar:DB:DB$ Surveil | Amount$ 2 | ConditionDefined$ Targeted | ConditionPresent$ "
                  "Card.cmcLE3\n"));
    EXPECT_TRUE(reasonsOf("Destroy | ValidTgts$ Creature | SubAbility$ DB",
                          "SVar:DB:DB$ Scry | ScryNum$ 2 | ConditionDefined$ Targeted | ConditionPresent$ "
                          "Card.attacking\n")
                    .contains(QStringLiteral("condition:after-destroy")));
    // A second pause behind the moved target is a resume-segment link with no plan-time measure, so it would read the
    // bounced card in hand: it stays manual (the first pause above is still supported).
    EXPECT_TRUE(reasonsOf("ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand | SubAbility$ DB",
                          "SVar:DB:DB$ Scry | ScryNum$ 1 | ConditionDefined$ Targeted | ConditionPresent$ "
                          "Card.tapped | SubAbility$ DB2\n"
                          "SVar:DB2:DB$ Surveil | Amount$ 1 | ConditionDefined$ Targeted | ConditionPresent$ "
                          "Card.tapped\n")
                    .contains(QStringLiteral("condition:after-changezone")));
    // ConditionDefined$ Targeted on a pausing link after Draw/GainLife/LoseLife/Mill reads the target when the pause
    // is planned too (#2239 gave Mill write facts: library and graveyard only). A Destroy may change the tapped test
    // (a regenerated creature taps), so it stays manual.
    for (const char *earlier : {"Draw | Defined$ You | NumCards$ 1", "GainLife | Defined$ You | LifeAmount$ 1",
                                "LoseLife | Defined$ You | LifeAmount$ 1", "Mill | Defined$ You | NumCards$ 1",
                                "DestroyAll | ValidCards$ Artifact"}) {
        const bool destroysFirst = QString::fromLatin1(earlier).startsWith(QLatin1String("DestroyAll"));
        const QString first = QStringLiteral("TargetOnly | ValidTgts$ Creature | SubAbility$ DBMid");
        const QString extra = QStringLiteral("SVar:DBMid:DB$ %1 | SubAbility$ DBScry\n"
                                             "SVar:DBScry:DB$ Scry | ScryNum$ 1 | ConditionDefined$ Targeted | "
                                             "ConditionPresent$ Card.tapped\n")
                                  .arg(QString::fromLatin1(earlier));
        const QByteArray firstUtf8 = first.toUtf8();
        const QByteArray extraUtf8 = extra.toUtf8();
        EXPECT_EQ(supported(firstUtf8.constData(), extraUtf8.constData()), !destroysFirst) << earlier;
        if (destroysFirst) {
            EXPECT_TRUE(reasonsOf(firstUtf8.constData(), extraUtf8.constData())
                            .contains(QStringLiteral("condition:after-destroyall")));
        }
    }
}

TEST(F17PauseMultiSpecTest, PumpAndPutCounterBeforePausedTargetedConditionAreSupported)
{
    EXPECT_TRUE(supported("Pump | ValidTgts$ Creature | NumAtt$ +1 | NumDef$ +1 | SubAbility$ DBScry",
                          "SVar:DBScry:DB$ Scry | ScryNum$ 1 | ConditionDefined$ Targeted | "
                          "ConditionPresent$ Card.tapped\n"));
    EXPECT_TRUE(supported("PutCounter | ValidTgts$ Creature | CounterType$ P1P1 | CounterNum$ 1 | SubAbility$ DBScry",
                          "SVar:DBScry:DB$ Scry | ScryNum$ 1 | ConditionDefined$ Targeted | "
                          "ConditionPresent$ Card.tapped\n"));
}

TEST(F17PauseMultiSpecTest, PrePauseRememberChangedWithTrailingRememberedIsSupported)
{
    EXPECT_TRUE(
        supported("ChangeZone | ValidTgts$ Creature | Origin$ Graveyard | Destination$ Exile | RememberChanged$ True | "
                  "SubAbility$ DBScry",
                  "SVar:DBScry:DB$ Scry | ScryNum$ 1 | SubAbility$ DBRet\n"
                  "SVar:DBRet:DB$ ChangeZone | Defined$ Remembered | Origin$ Exile | Destination$ Battlefield\n"));
}
