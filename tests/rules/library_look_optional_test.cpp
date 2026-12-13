// An Optional$ Scry or Surveil whose Defined$ is not You is manual: the resolver asks the "may" of the caster alone.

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

TEST(LibraryLookOptionalTest, ScryOfOthersRefusedWithAndWithoutNumber)
{
    for (const char *who : {"Player", "Opponent"}) {
        const QByteArray withNum = QByteArray("DB$ Scry | ScryNum$ 1 | Defined$ ") + who + " | Optional$ True";
        const QByteArray without = QByteArray("DB$ Scry | Defined$ ") + who + " | Optional$ True";
        EXPECT_EQ(reasonsOf(withNum.constData()), QStringList{scryReason}) << who;
        EXPECT_EQ(reasonsOf(without.constData()), QStringList{scryReason}) << who;
    }
}

TEST(LibraryLookOptionalTest, ScryOfCasterStaysSupported)
{
    EXPECT_EQ(reasonsOf("DB$ Scry | ScryNum$ 2 | Defined$ You | Optional$ True"), QStringList{});
    EXPECT_EQ(reasonsOf("DB$ Scry | ScryNum$ 2 | Optional$ True"), QStringList{});
    EXPECT_EQ(reasonsOf("DB$ Scry | Optional$ True"), QStringList{});
    // A mandatory scry for everybody is not asked, so it is not refused here.
    EXPECT_FALSE(hasReason("DB$ Scry | ScryNum$ 1 | Defined$ Player", scryReason));
}

TEST(LibraryLookOptionalTest, SurveilOfOthersRefusedLikeScry)
{
    EXPECT_EQ(reasonsOf("DB$ Surveil | Amount$ 1 | Defined$ Player | Optional$ True"), QStringList{surveilReason});
    EXPECT_EQ(reasonsOf("DB$ Surveil | Amount$ 1 | Defined$ Opponent | Optional$ True"), QStringList{surveilReason});
    EXPECT_EQ(reasonsOf("DB$ Surveil | Amount$ 1 | Defined$ You | Optional$ True"), QStringList{});
    EXPECT_EQ(reasonsOf("DB$ Surveil | Amount$ 1 | Optional$ True"), QStringList{});
    EXPECT_EQ(reasonsOf("DB$ Surveil | Amount$ 1 | Defined$ Player"), QStringList{});
}

TEST(LibraryLookOptionalTest, SampleCardsAreManual)
{
    const QString eager = QStringLiteral(
        "Name:Test Eager\nManaCost:2\nTypes:Artifact Creature Construct\nPT:2/2\n"
        "T:Mode$ ChangesZone | Origin$ Any | Destination$ Battlefield | ValidCard$ Card.Self | Execute$ DBScry\n"
        "SVar:DBScry:DB$ Scry | ScryNum$ 1 | Defined$ Player | Optional$ True\n");
    const FaceSupport s = checkSupport(CardScript::parse(eager).faces.value(0));
    bool found = false;
    for (const AbilitySupport &a : s.abilities) {
        found = found || a.reasons.contains(scryReason);
    }
    EXPECT_TRUE(found);
}
