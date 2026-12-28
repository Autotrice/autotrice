// t8-769: a Play whose card is picked at random from named cards (AnySupportedCard$ Names:...) is supported.
// A type pool (Jhoira's `AnySupportedCard$ Instant`) stays manual.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
FaceSupport planeswalker(const QString &ability)
{
    return checkSupport(CardScript::parse(QStringLiteral("Name:T\nManaCost:1 R R\nTypes:Legendary Planeswalker Tibalt\n"
                                                         "Loyalty:4\nA:AB$ Play | Cost$ AddCounter<1/LOYALTY> | "
                                                         "Planeswalker$ True | ") +
                                          ability + QLatin1Char('\n'))
                            .faces[0]);
}
} // namespace

TEST(T8769PlaySource, NamedRandomCopyIsSupported)
{
    const FaceSupport s = planeswalker(QStringLiteral("AnySupportedCard$ Names:Ignorant Bliss,Crack the Earth | "
                                                      "RandomCopied$ True | CopyCard$ True | WithoutManaCost$ True"));
    ASSERT_EQ(s.abilities.size(), 1);
    EXPECT_TRUE(s.abilities[0].supported) << s.abilities[0].reasons.join(',').toStdString();
}

TEST(T8769PlaySource, TypePoolAndPaidCopiesStayManual)
{
    EXPECT_FALSE(planeswalker(QStringLiteral("AnySupportedCard$ Instant | RandomCopied$ True | CopyCard$ True | "
                                             "WithoutManaCost$ True"))
                     .abilities[0]
                     .supported);
    EXPECT_FALSE(planeswalker(QStringLiteral("AnySupportedCard$ Names:A,B | RandomCopied$ True | CopyCard$ True"))
                     .abilities[0]
                     .supported);
    // a chosen subset (RandomNum / ChoiceNum) is not read
    EXPECT_FALSE(planeswalker(QStringLiteral("AnySupportedCard$ Names:A,B | RandomCopied$ True | RandomNum$ 2 | "
                                             "ChoiceNum$ 1 | CopyCard$ True | WithoutManaCost$ True"))
                     .abilities[0]
                     .supported);
}
