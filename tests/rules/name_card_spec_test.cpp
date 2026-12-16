// E6: NameCard from a fixed list: the support check, the shapes that stay manual, and the reader refusal.
// Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
bool supportedAb(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Artifact\nA:AB$ ") +
                         QString::fromLatin1(ability) + QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    return s.abilities.size() == 1 && s.abilities[0].supported;
}

ChooseSpec specOf(const char *link)
{
    return ChooseSpec::parse(ScriptAbility::parse(QStringLiteral("DB$ ") + QString::fromLatin1(link)));
}
} // namespace

TEST(NameCardSpecTest, AFixedListIsOfferedAsTheOptions)
{
    const ChooseSpec spec = specOf("NameCard | Defined$ You | ChooseFromList$ Alpha One,Beta Two, Gamma; Three");
    EXPECT_TRUE(spec.reasons.isEmpty());
    EXPECT_EQ(spec.kind, ChooseSpec::Name);
    EXPECT_EQ(spec.options, (QStringList{"Alpha One", "Beta Two", "Gamma; Three"}));
}

TEST(NameCardSpecTest, ANameFromAFixedListIsSupported)
{
    EXPECT_TRUE(supportedAb("NameCard | Cost$ T | Defined$ You | ChooseFromList$ Alpha One,Beta Two"));
    EXPECT_TRUE(supportedAb("NameCard | Cost$ T | ChooseFromList$ Alpha One,Beta Two | SubAbility$ DBL",
                            "SVar:DBL:DB$ GainLife | LifeAmount$ 1"));
}

TEST(NameCardSpecTest, OpenAndRandomShapesStayRefused)
{
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ You | ValidCards$ Card.nonLand"));
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ You"));
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ You | AtRandom$ True | ChooseFromList$ A,B"));
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ You | ChooseFromList$ A,B | ExcludeChosen$ True"));
    EXPECT_FALSE(
        supportedAb("NameCard | Cost$ T | Defined$ You | ValidCards$ Card | ChooseFromDefinedCards$ Remembered"));
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ Opponent | ChooseFromList$ A,B"));
}

TEST(NameCardSpecTest, AChainThatReadsTheNameStaysRefused)
{
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ You | ChooseFromList$ A,B | SubAbility$ DBR",
                             "SVar:DBR:DB$ Destroy | ValidTgts$ Card.NamedCard"));
    EXPECT_FALSE(supportedAb("NameCard | Cost$ T | Defined$ You | ChooseFromList$ A,B | SubAbility$ DBR",
                             "SVar:DBR:DB$ Draw | NumCards$ X\nSVar:X:Count$Valid Card.NamedCard"));
}

TEST(NameCardSpecTest, ASpellHasNowhereToKeepTheName)
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\n"
                                        "A:SP$ NameCard | Defined$ You | ChooseFromList$ A,B\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_FALSE(s.abilities[0].supported);
}
