// An Optional$ Scry or Surveil asks the caster, or each player or opponent in turn (#3168). Any other Defined$ is
// manual.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const char *line)
{
    return checkAbilityLink(ScriptAbility::parse(QString::fromUtf8(line)));
}

bool hasReason(const char *line, const QString &reason)
{
    return reasonsOf(line).contains(reason);
}

const QString scryReason = QStringLiteral("param:Scry.Optional");
const QString surveilReason = QStringLiteral("param:Surveil.Optional");
} // namespace

TEST(LibraryLookOptionalTest, ScryOfOthersIsAskedOfEachOnlyWhenTheServerCanNameThem)
{
    for (const char *who : {"Player", "Opponent", "Player.Opponent", "Player.Other"}) {
        const QByteArray withNum = QByteArray("DB$ Scry | ScryNum$ 1 | Defined$ ") + who + " | Optional$ True";
        const QByteArray without = QByteArray("DB$ Scry | Defined$ ") + who + " | Optional$ True";
        EXPECT_EQ(reasonsOf(withNum.constData()), QStringList{}) << who;
        EXPECT_EQ(reasonsOf(without.constData()), QStringList{}) << who;
    }
    EXPECT_TRUE(
        hasReason("DB$ Scry | ScryNum$ 1 | Defined$ Opponent.withMoreLandsThanYou | Optional$ True", scryReason));
    EXPECT_TRUE(hasReason("DB$ Scry | ScryNum$ 1 | Defined$ TriggeredPlayer | Optional$ True", scryReason));
    EXPECT_TRUE(hasReason("DB$ Scry | Defined$ TriggeredPlayer | Optional$ True", scryReason));
}

TEST(LibraryLookOptionalTest, ScryOfCasterStaysSupported)
{
    EXPECT_EQ(reasonsOf("DB$ Scry | ScryNum$ 2 | Defined$ You | Optional$ True"), QStringList{});
    EXPECT_EQ(reasonsOf("DB$ Scry | ScryNum$ 2 | Optional$ True"), QStringList{});
    EXPECT_EQ(reasonsOf("DB$ Scry | Optional$ True"), QStringList{});
    // A mandatory scry for everybody is not asked, so it is not refused here.
    EXPECT_FALSE(hasReason("DB$ Scry | ScryNum$ 1 | Defined$ Player", scryReason));
}

TEST(LibraryLookOptionalTest, SurveilOfOthersIsReadLikeScry)
{
    for (const char *who : {"Player", "Opponent", "Player.Opponent", "Player.Other"}) {
        const QByteArray line = QByteArray("DB$ Surveil | Amount$ 1 | Defined$ ") + who + " | Optional$ True";
        EXPECT_EQ(reasonsOf(line.constData()), QStringList{}) << who;
    }
    EXPECT_TRUE(
        hasReason("DB$ Surveil | Amount$ 1 | Defined$ Opponent.withMoreLandsThanYou | Optional$ True", surveilReason));
    EXPECT_TRUE(hasReason("DB$ Surveil | Amount$ 1 | Defined$ TriggeredPlayer | Optional$ True", surveilReason));
    EXPECT_EQ(reasonsOf("DB$ Surveil | Amount$ 1 | Defined$ You | Optional$ True"), QStringList{});
    EXPECT_EQ(reasonsOf("DB$ Surveil | Amount$ 1 | Optional$ True"), QStringList{});
    EXPECT_EQ(reasonsOf("DB$ Surveil | Amount$ 1 | Defined$ Player"), QStringList{});
}

TEST(LibraryLookOptionalTest, ATriggerThatLetsEachPlayerScryIsRead)
{
    const QString eager = QStringLiteral(
        "Name:Test Eager\nManaCost:2\nTypes:Artifact Creature Construct\nPT:2/2\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ DBScry\n"
        "SVar:DBScry:DB$ Scry | ScryNum$ 1 | Defined$ Player | Optional$ True\n");
    const FaceSupport s = checkSupport(CardScript::parse(eager).faces.value(0));
    ASSERT_FALSE(s.abilities.isEmpty());
    for (const AbilitySupport &a : s.abilities) {
        EXPECT_FALSE(a.reasons.contains(scryReason));
    }
}
