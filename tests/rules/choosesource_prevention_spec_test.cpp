/** @file choosesource_prevention_spec_test.cpp
 *  @brief CHOOSESOURCE-PREVENT: `PreventionEffect$ True | ReplaceWith$ <exile the Effect>` lines naming the chosen
 *         source are read into ReplacementSpec::prevention (chosenSource / nextOnly); until a server handler picks the
 *         source they stay unsupported as an Effect's line. Made-up scripts only.
 *  @ingroup Tests
 */

#include <gtest/gtest.h>
#include <libcockatrice/rules/replacement_spec.h>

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
    EXPECT_FALSE(spec.prevention.supported()); // no handler picks the source yet
    EXPECT_FALSE(spec.isApplied());
}

TEST(ChoosesourcePreventionSpec, ColorNarrowing)
{
    const ReplacementSpec spec = parse(line("Card.ChosenCardStrict+RedSource"), kBody);
    EXPECT_TRUE(spec.prevention.chosenSource);
    EXPECT_TRUE(spec.prevention.source.isSupported());
    EXPECT_FALSE(spec.prevention.supported());
}

TEST(ChoosesourcePreventionSpec, OtherBodyIsNotRead)
{
    const ReplacementSpec spec =
        parse(line("Card.ChosenCardStrict"), QStringLiteral("DB$ GainLife | LifeAmount$ 1"));
    EXPECT_FALSE(spec.prevention.chosenSource);
    EXPECT_FALSE(spec.prevention.nextOnly);
}

TEST(ChoosesourcePreventionSpec, OrdinarySourceIsNotChosen)
{
    const ReplacementSpec spec = parse(line("Creature.Red"), kBody);
    EXPECT_FALSE(spec.prevention.chosenSource);
    EXPECT_FALSE(spec.prevention.nextOnly);
}
