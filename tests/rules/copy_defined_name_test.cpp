// CopyPermanent `DefinedName$ <card name>`: a token copy of the named card.

#include <gtest/gtest.h>
#include <libcockatrice/rules/copy_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
CopySpec parseLine(const QString &abilityText)
{
    CopySpec spec;
    EXPECT_TRUE(CopySpec::parse(ScriptAbility::parse(abilityText), {}, spec)) << abilityText.toStdString();
    return spec;
}

QStringList reasonsOf(const QString &copyLine)
{
    const CardFace face = CardScript::parse("Name:Named Maker\nManaCost:1\nTypes:Artifact\nA:" + copyLine + "\n")
                              .faces.value(0);
    QStringList reasons;
    for (const AbilitySupport &a : checkSupport(face).abilities) {
        reasons += a.reasons;
    }
    return reasons;
}
} // namespace

TEST(CopyDefinedName, LiteralNameParses)
{
    const CopySpec s = parseLine("AB$ CopyPermanent | Cost$ T | DefinedName$ Test Artifact | TokenTapped$ True");
    EXPECT_EQ(s.definedName, "Test Artifact");
    EXPECT_TRUE(s.isSupported()) << s.unsupported.join(",").toStdString();
    EXPECT_TRUE(s.tapped);
}

TEST(CopyDefinedName, SupportedWithCountAndController)
{
    EXPECT_TRUE(reasonsOf("AB$ CopyPermanent | Cost$ T | DefinedName$ Test Sprite | NumCopies$ 10").isEmpty());
    EXPECT_TRUE(reasonsOf("AB$ CopyPermanent | Cost$ T | DefinedName$ Test Land | Controller$ Opponent").isEmpty());
}

TEST(CopyDefinedName, DefinedWordsStayManual)
{
    for (const char *word : {"Targeted", "TriggeredCard", "Remembered", "ChosenCard", "ValidLibrary Card.TopLibrary"}) {
        const CopySpec s = parseLine(QStringLiteral("AB$ CopyPermanent | Cost$ T | DefinedName$ %1").arg(word));
        EXPECT_FALSE(s.isSupported()) << word;
        EXPECT_TRUE(s.definedName.isEmpty()) << word;
    }
}

TEST(CopyDefinedName, ExceptionsAttackingAndDefinedStayManual)
{
    EXPECT_FALSE(reasonsOf("AB$ CopyPermanent | Cost$ T | DefinedName$ Test Land | AddTypes$ Creature").isEmpty());
    EXPECT_FALSE(reasonsOf("AB$ CopyPermanent | Cost$ T | DefinedName$ Test Land | TokenAttacking$ True").isEmpty());
    EXPECT_FALSE(
        reasonsOf("AB$ CopyPermanent | Cost$ T | DefinedName$ Test Land | PumpKeywords$ Haste | PumpDuration$ EOT")
            .isEmpty());
    EXPECT_FALSE(parseLine("AB$ CopyPermanent | Cost$ T | DefinedName$ Test Land | Defined$ Self").isSupported());
    EXPECT_FALSE(parseLine("AB$ CopyPermanent | Cost$ T | DefinedName$ Test Land | ValidTgts$ Creature").isSupported());
}
