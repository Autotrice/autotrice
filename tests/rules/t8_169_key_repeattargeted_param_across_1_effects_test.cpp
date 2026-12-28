// t8-169: `RepeatEach | RepeatTargeted$ ...` and the target keys (ValidTgts / TgtPrompt / TargetMin / TargetMax) on a
// RepeatEach link. The link picks its target cards, then the body runs once per target, exactly like a TargetOnly link
// followed by `RepeatEach | DefinedCards$ Targeted`. Loops over targeted players stay manual.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/flow_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{

CardFace faceOf(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    return CardScript::parse(text).faces[0];
}

QStringList reasonsOf(const char *ability, const char *extra = "")
{
    return checkSupport(faceOf(ability, extra)).abilities[0].reasons;
}

const char *kPump = "SVar:DBPump:DB$ Pump | Defined$ Remembered | NumAtt$ 1\n";

} // namespace

TEST(RepeatTargeted, TrueFlagWithCardTargetsIsSupported)
{
    const QStringList reasons =
        reasonsOf("SP$ RepeatEach | ValidTgts$ Creature.YouCtrl | TargetMin$ 0 | TargetMax$ 2 | RepeatTargeted$ True | "
                  "RepeatSubAbility$ DBPump",
                  kPump);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(RepeatTargeted, TargetedFlagIsTheSameLoop)
{
    const QStringList reasons =
        reasonsOf("SP$ RepeatEach | ValidTgts$ Creature | TargetMin$ 0 | TargetMax$ 3 | RepeatTargeted$ Targeted | "
                  "RepeatSubAbility$ DBPump",
                  kPump);
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(RepeatTargeted, TheLinkSplitsIntoATargetLinkAndALoopOverTheTargets)
{
    const CardFace face = faceOf(
        "SP$ RepeatEach | ValidTgts$ Creature | TgtPrompt$ Pick | TargetMin$ 0 | TargetMax$ 2 | RepeatTargeted$ True | "
        "RepeatSubAbility$ DBPump | SubAbility$ DBAfter | SpellDescription$ Hi",
        "SVar:DBPump:DB$ Pump | Defined$ Remembered | NumAtt$ 1\nSVar:DBAfter:DB$ Draw | NumCards$ 1\n");
    ASSERT_EQ(face.abilities.size(), 1);
    const ScriptAbility head = face.abilities[0];
    EXPECT_EQ(head.kind, QStringLiteral("SP"));
    EXPECT_EQ(head.api, QStringLiteral("TargetOnly"));
    EXPECT_EQ(head.param(QStringLiteral("ValidTgts")), QStringLiteral("Creature"));
    EXPECT_EQ(head.param(QStringLiteral("TgtPrompt")), QStringLiteral("Pick"));
    EXPECT_EQ(head.param(QStringLiteral("TargetMax")), QStringLiteral("2"));
    EXPECT_EQ(head.param(QStringLiteral("SpellDescription")), QStringLiteral("Hi"));
    EXPECT_FALSE(head.has(QStringLiteral("RepeatTargeted")));
    EXPECT_FALSE(head.has(QStringLiteral("RepeatSubAbility")));
    const ScriptAbility each = ScriptAbility::parse(face.svars.value(head.param(QStringLiteral("SubAbility"))));
    EXPECT_EQ(each.api, QStringLiteral("RepeatEach"));
    EXPECT_EQ(each.param(QStringLiteral("DefinedCards")), QStringLiteral("Targeted"));
    EXPECT_EQ(each.param(QStringLiteral("RepeatSubAbility")), QStringLiteral("DBPump"));
    EXPECT_EQ(each.param(QStringLiteral("SubAbility")), QStringLiteral("DBAfter"));
    EXPECT_FALSE(each.has(QStringLiteral("ValidTgts")));
}

TEST(RepeatTargeted, SmokeSpiritsAidTargetKeysOnTheLoop)
{
    // Smoke Spirits' Aid, as Forge writes it: DefinedCards$ Targeted with the targets on the RepeatEach itself.
    const QStringList reasons = reasonsOf(
        "SP$ RepeatEach | ChangeZoneTable$ True | DefinedCards$ Targeted | RepeatSubAbility$ DBToken | ValidTgts$ "
        "Creature | TgtPrompt$ Select up to X target creatures | TargetMin$ 0 | TargetMax$ X",
        "SVar:DBToken:DB$ Token | TokenScript$ smoke_blessing | AttachedTo$ Remembered\nSVar:X:Count$xPaid\n");
    EXPECT_TRUE(reasons.isEmpty()) << reasons.join(",").toStdString();
}

TEST(RepeatTargeted, TargetedPlayerLoopsStayManual)
{
    // Will of the Abzan: TargetedPlayer iterates players and stays refused. (Kaboom! and Soulfire Eruption, whose
    // targets are players, planeswalkers and creatures in one list, are read as one pass per chosen target: t8-1033.)
    EXPECT_TRUE(reasonsOf("SP$ RepeatEach | ValidTgts$ Player,Planeswalker | TargetMin$ 0 | TargetMax$ 2 | "
                          "RepeatTargeted$ Targeted | RepeatSubAbility$ DBPump",
                          kPump)
                    .isEmpty());
    EXPECT_TRUE(reasonsOf("SP$ RepeatEach | ValidTgts$ Any | TargetMin$ 0 | TargetMax$ 2 | RepeatTargeted$ True | "
                          "RepeatSubAbility$ DBPump",
                          kPump)
                    .isEmpty());
    EXPECT_FALSE(reasonsOf("SP$ RepeatEach | ValidTgts$ Opponent | TargetMin$ 0 | TargetMax$ 2 | RepeatTargeted$ "
                           "TargetedPlayer | RepeatSubAbility$ DBPump",
                           kPump)
                     .isEmpty());
}

TEST(RepeatTargeted, ALoopOverRepeatPlayersKeepsItsTargetKeysRefused)
{
    // The target keys only make sense with a loop over the targets.
    EXPECT_FALSE(
        reasonsOf("SP$ RepeatEach | ValidTgts$ Creature | RepeatPlayers$ Player | RepeatSubAbility$ DBPump", kPump)
            .isEmpty());
}

TEST(RepeatTargeted, FlowSpecReadsTheFlagAsDefinedTargeted)
{
    const CardFace face = faceOf("DB$ RepeatEach | RepeatTargeted$ True | RepeatSubAbility$ DBPump", kPump);
    FlowSpec out;
    ASSERT_TRUE(FlowSpec::parse(
        face, ScriptAbility::parse(QStringLiteral("DB$ RepeatEach | RepeatTargeted$ True | RepeatSubAbility$ DBPump")),
        out));
    EXPECT_EQ(out.repeatDefined, QStringLiteral("Targeted"));
    FlowSpec players;
    FlowSpec::parse(face,
                    ScriptAbility::parse(
                        QStringLiteral("DB$ RepeatEach | RepeatTargeted$ TargetedPlayer | RepeatSubAbility$ DBPump")),
                    players);
    EXPECT_FALSE(players.reasons.isEmpty());
}
