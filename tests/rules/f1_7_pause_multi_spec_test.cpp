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
    // Non-plain branch/choice before a pick remains manual
    EXPECT_TRUE(reasonsOf("Charm | CharmNum$ 1 | Choices$ T",
                          "SVar:T:DB$ Token | TokenAmount$ 1 | TokenScript$ w_1_1 | SubAbility$ S\n"
                          "SVar:S:DB$ Sacrifice | SacValid$ Creature\n")
                    .contains(QStringLiteral("prompt:after-token")));
    // Condition checking a target that moved off the battlefield (CR 608.2h) stays manual
    EXPECT_TRUE(reasonsOf("ChangeZone | ValidTgts$ Creature | Origin$ Battlefield | Destination$ Hand | SubAbility$ DB",
                          "SVar:DB:DB$ Scry | ScryNum$ 2 | ConditionDefined$ Targeted | ConditionPresent$ "
                          "Card.tapped\n")
                    .contains(QStringLiteral("condition:after-changezone")));
}
