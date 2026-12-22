// t8-114: effect options, small single-effect pieces (2 of 5): ChooseCard's StartingWith$ and ChangeText's
// creature-type words. The scripts are made-up cards with the same shape as the Forge ones (Druid of Purification /
// Sadistic Shell Game for StartingWith$, New Blood / Artificial Evolution for ChangeTypeWord$).

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/choose_spec.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
/// Every reason the face's statics and abilities raise (the ability reasons are in FaceSupport::abilities).
QStringList reasonsOf(const QString &text)
{
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    QStringList out = support.vetoReasons;
    for (const AbilitySupport &ability : support.abilities) {
        out.append(ability.reasons);
    }
    return out;
}

QString spell(const QString &line)
{
    return QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:") + line + QLatin1Char('\n');
}

ChooseCardSpec chooseCard(const QString &line)
{
    return ChooseCardSpec::parse(ScriptAbility::parse(line));
}

/// The support check of one link, the way the coverage dump runs it.
QStringList linkReasons(const QString &line)
{
    return checkAbilityLink(ScriptAbility::parse(line));
}
} // namespace

// --- ChooseCard StartingWith -------------------------------------------------------------------

// Druid of Purification / Sadistic Shell Game: each player chooses in turn, and StartingWith$ names who goes
// first. The order is only a prompt order, so both words are read.
TEST(T8_114EffectOptions, ChooseCardStartingWithIsRead)
{
    const ChooseCardSpec opponent = chooseCard(
        QStringLiteral("SP$ ChooseCard | Defined$ Player | Choices$ Creature | StartingWith$ Opponent"));
    EXPECT_EQ(opponent.startingWith, "Opponent");
    EXPECT_TRUE(opponent.reasons.isEmpty()) << opponent.reasons.join(',').toStdString();
    EXPECT_EQ(chooseCard(QStringLiteral("SP$ ChooseCard | Defined$ Player | Choices$ Creature | StartingWith$ You"))
                  .startingWith,
              "You");
    const QStringList opponentReasons = linkReasons(
        QStringLiteral("SP$ ChooseCard | Defined$ Player | Choices$ Creature | StartingWith$ Opponent"));
    EXPECT_TRUE(opponentReasons.isEmpty()) << opponentReasons.join(',').toStdString();
    const QStringList youReasons =
        linkReasons(QStringLiteral("SP$ ChooseCard | Defined$ Player | Choices$ Creature | StartingWith$ You"));
    EXPECT_TRUE(youReasons.isEmpty()) << youReasons.join(',').toStdString();
}

// A word nobody reads is still refused with the same reason the key had before it was read at all.
TEST(T8_114EffectOptions, ChooseCardStartingWithAnUnknownWordStaysManual)
{
    const ChooseCardSpec spec =
        chooseCard(QStringLiteral("SP$ ChooseCard | Defined$ Player | Choices$ Creature | StartingWith$ Bogus"));
    EXPECT_TRUE(spec.startingWith.isEmpty());
    EXPECT_TRUE(spec.reasons.contains("param:ChooseCard.StartingWith")) << spec.reasons.join(',').toStdString();
    const QStringList unknown =
        linkReasons(QStringLiteral("SP$ ChooseCard | Defined$ Player | Choices$ Creature | StartingWith$ Bogus"));
    EXPECT_TRUE(unknown.contains("param:ChooseCard.StartingWith")) << unknown.join(',').toStdString();
}

// With no other player choosing there is no order to set: the caster is the only chooser.
TEST(T8_114EffectOptions, ChooseCardStartingWithNeedsAnotherChooser)
{
    const QStringList lone =
        linkReasons(QStringLiteral("SP$ ChooseCard | Choices$ Creature | StartingWith$ Opponent"));
    EXPECT_TRUE(lone.contains("param:ChooseCard.StartingWith")) << lone.join(',').toStdString();
}

// --- ChangeText creature-type words ------------------------------------------------------------

// New Blood / Artificial Evolution: one creature type is replaced by another, the first chosen by the caster.
TEST(T8_114EffectOptions, ChangeTextCreatureTypeWordsAreRead)
{
    for (const char *words : {"ChooseCreatureType Vampire", "ChooseCreatureType ChooseCreatureType"}) {
        const QString line = QStringLiteral("SP$ ChangeText | ValidTgts$ Creature | ChangeTypeWord$ %1")
                                 .arg(QLatin1String(words));
        const QStringList reasons = reasonsOf(spell(line));
        EXPECT_TRUE(reasons.isEmpty()) << words << ": " << reasons.join(',').toStdString();
    }
    // The basic land form that was read before stays read.
    const QStringList landReasons = reasonsOf(spell(QStringLiteral(
        "SP$ ChangeText | ValidTgts$ Creature | ChangeTypeWord$ ChooseBasicLandType ChooseBasicLandType")));
    EXPECT_TRUE(landReasons.isEmpty()) << landReasons.join(',').toStdString();
}

// A fixed first word would name the type to replace without asking, which the handler does not do.
TEST(T8_114EffectOptions, ChangeTextFixedFirstTypeWordStaysManual)
{
    const QStringList fixedFirst = reasonsOf(spell(
        QStringLiteral("SP$ ChangeText | ValidTgts$ Creature | ChangeTypeWord$ Vampire ChooseCreatureType")));
    EXPECT_TRUE(fixedFirst.contains("param:ChangeText.ChangeTypeWord")) << fixedFirst.join(',').toStdString();
    // One word is not a replacement.
    const QStringList oneWord =
        reasonsOf(spell(QStringLiteral("SP$ ChangeText | ValidTgts$ Creature | ChangeTypeWord$ Vampire")));
    EXPECT_TRUE(oneWord.contains("param:ChangeText.ChangeTypeWord")) << oneWord.join(',').toStdString();
}
