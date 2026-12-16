/** @file choosesource_prevention_spec_test.cpp
 *  @brief CHOOSESOURCE-PREVENT: `PreventionEffect$ True | ReplaceWith$ <exile the Effect>` lines naming the chosen
 *         source are read into ReplacementSpec::prevention (chosenSource / nextOnly). A plain line (target You, no
 * narrowing) is supported: the server keeps it as a once-only shield tied to the ChooseSource pick. A narrowed source
 * or another target stays manual. Made-up scripts only.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/replacement_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
ReplacementSpec parse(const QString &line, const QString &body)
{
    CardFace face;
    face.replacements.append(ScriptAbility::parse(line));
    face.svars.insert("Body", body);
    return ReplacementSpec::parse(face, face.replacements[0]);
}

const QString kBody = QStringLiteral("DB$ ChangeZone | Defined$ Self | Origin$ Command | Destination$ Exile");

QString line(const QString &source, const QString &target = QStringLiteral("You"))
{
    return QStringLiteral("Event$ DamageDone | ValidSource$ ") + source + QStringLiteral(" | ValidTarget$ ") + target +
           QStringLiteral(" | ReplaceWith$ Body | PreventionEffect$ True | Description$ x");
}
} // namespace

TEST(ChoosesourcePreventionSpec, ChosenSourceNextOnly)
{
    const ReplacementSpec spec = parse(line("Card.ChosenCardStrict,Emblem.ChosenCard"), kBody);
    EXPECT_TRUE(spec.prevention.present);
    EXPECT_TRUE(spec.prevention.chosenSource);
    EXPECT_TRUE(spec.prevention.nextOnly);
    EXPECT_TRUE(spec.prevention.targetYou);
    EXPECT_FALSE(spec.prevention.anySource);
    EXPECT_TRUE(spec.prevention.supported()); // the server keeps it as a once-only shield on the chosen source
}

TEST(ChoosesourcePreventionSpec, ColorNarrowing)
{
    // The narrowing is judged by the server when the shield is made (the choice is restricted, CR 609.7).
    const ReplacementSpec spec = parse(line("Card.ChosenCardStrict+RedSource"), kBody);
    EXPECT_TRUE(spec.prevention.chosenSource);
    EXPECT_TRUE(spec.prevention.source.isSupported());
    EXPECT_TRUE(spec.prevention.narrowsSource);
    EXPECT_TRUE(spec.prevention.supported());
}

TEST(ChoosesourcePreventionSpec, TypeAndColorWordsAndNonStrictChosenCard)
{
    for (const char *source :
         {"Card.ChosenCardStrict+Artifact", "Card.ChosenCardStrict+Land", "Card.ChosenCard+ChosenColorSource",
          "Card.ChosenCard+BlueSource", "Card.ChosenCardStrict+BlackSource,Card.ChosenCardStrict+RedSource",
          "Card.ChosenCardStrict+withShadow"}) {
        const ReplacementSpec spec = parse(line(QString::fromLatin1(source)), kBody);
        EXPECT_TRUE(spec.prevention.supported()) << source;
        EXPECT_TRUE(spec.prevention.narrowsSource) << source;
    }
}

TEST(ChoosesourcePreventionSpec, UnreadNarrowingStaysManual)
{
    EXPECT_FALSE(parse(line("Card.ChosenCardStrict+SharesColorWith Remembered"), kBody).prevention.supported());
    EXPECT_FALSE(parse(line("Emblem.ChosenCard+Red"), kBody).prevention.supported());
}

TEST(ChoosesourcePreventionSpec, PlainPreventAllThisTurn)
{
    // `Prevent$ True` with no body: every damage event from the chosen source, not just the next one.
    const QString plain = QStringLiteral(
        "Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | ValidTarget$ You | Prevent$ True");
    const ReplacementSpec spec = parse(plain, QString());
    EXPECT_TRUE(spec.prevention.chosenSource);
    EXPECT_FALSE(spec.prevention.nextOnly);
    EXPECT_TRUE(spec.prevention.supported());
    // No ValidTarget$: the shield would have to be keyed on the source alone, which the server does not do yet.
    const QString anyTarget =
        QStringLiteral("Event$ DamageDone | ValidSource$ Card.ChosenCardStrict,Emblem.ChosenCard | Prevent$ True");
    EXPECT_FALSE(parse(anyTarget, QString()).prevention.supported());
}

TEST(ChoosesourcePreventionSpec, OtherTargetStaysManual)
{
    const ReplacementSpec spec = parse(line("Card.ChosenCardStrict", "Player"), kBody);
    EXPECT_TRUE(spec.prevention.chosenSource);
    EXPECT_FALSE(spec.prevention.supported());
}

TEST(ChoosesourcePreventionSpec, OtherBodyIsNotRead)
{
    const ReplacementSpec spec = parse(line("Card.ChosenCardStrict"), QStringLiteral("DB$ GainLife | LifeAmount$ 1"));
    EXPECT_FALSE(spec.prevention.chosenSource);
    EXPECT_FALSE(spec.prevention.nextOnly);
}

TEST(ChoosesourcePreventionSpec, OrdinarySourceIsNotChosen)
{
    const ReplacementSpec spec = parse(line("Creature.Red"), kBody);
    EXPECT_FALSE(spec.prevention.chosenSource);
    EXPECT_FALSE(spec.prevention.nextOnly);
}

namespace
{
QStringList chooseReasons(const QString &choices)
{
    const QString text =
        QStringLiteral("Name:Test\nManaCost:W\nTypes:Enchantment\nA:AB$ ChooseSource | Cost$ 1 | Choices$ ") + choices +
        QStringLiteral(" | SubAbility$ DBEffect\nSVar:DBEffect:DB$ Effect | Name$ x\n");
    const FaceSupport s = checkSupport(CardScript::parse(text).faces[0]);
    QStringList all;
    for (const AbilitySupport &a : s.abilities) {
        all.append(a.reasons);
    }
    return all;
}
} // namespace

TEST(ChoosesourcePreventionSpec, ChoicesReadColourTypeAndChosenColorWords)
{
    for (const char *choices : {"Card,Emblem", "Card.RedSource", "Card.RedSource,Card.BlackSource", "Land", "Artifact",
                                "Card.Artifact", "Card.ChosenColorSource", "Card.YouCtrl,Emblem.YouCtrl"}) {
        EXPECT_FALSE(chooseReasons(QString::fromLatin1(choices)).contains(QStringLiteral("choosesource:choices")))
            << choices;
    }
    EXPECT_TRUE(chooseReasons(QStringLiteral("Card.SharesColorWith ActivationColor"))
                    .contains(QStringLiteral("choosesource:choices")));
    EXPECT_TRUE(chooseReasons(QStringLiteral("Player")).contains(QStringLiteral("choosesource:choices")));
}
