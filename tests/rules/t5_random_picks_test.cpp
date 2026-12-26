// RANDOM-PICKS: Random/AtRandom on the choice APIs (Charm, GenericChoice, ChoosePlayer, ChooseNumber): the server
// draws the answer itself instead of prompting. Scripts are made-up cards.

#include <QMap>
#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsOf(const QString &ability, const QMap<QString, QString> &svars = {})
{
    CardFace face;
    face.abilities.append(ScriptAbility::parse(ability));
    for (auto it = svars.begin(); it != svars.end(); ++it) {
        face.svars.insert(it.key(), it.value());
    }
    const FaceSupport support = checkSupport(face);
    return support.abilities.isEmpty() ? QStringList() : support.abilities.first().reasons;
}

bool supported(const QString &ability, const QMap<QString, QString> &svars = {})
{
    return reasonsOf(ability, svars).isEmpty();
}

std::string joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", ")).toStdString();
}

const QString kModeA = QStringLiteral("DB$ GainLife | LifeAmount$ 1");
const QString kModeB = QStringLiteral("DB$ GainLife | LifeAmount$ 2");
} // namespace

TEST(RandomPicks, CharmPicksItsModesAtRandom)
{
    const QMap<QString, QString> svars{{QStringLiteral("A"), kModeA}, {QStringLiteral("B"), kModeB}};
    EXPECT_TRUE(supported(QStringLiteral("SP$ Charm | Choices$ A,B | Random$ True"), svars))
        << joined(reasonsOf(QStringLiteral("SP$ Charm | Choices$ A,B | Random$ True"), svars));
    // CharmNum$ modes are drawn, one by one.
    EXPECT_TRUE(supported(QStringLiteral("SP$ Charm | Choices$ A,B | CharmNum$ 2 | Random$ True"), svars))
        << joined(reasonsOf(QStringLiteral("SP$ Charm | Choices$ A,B | CharmNum$ 2 | Random$ True"), svars));
}

TEST(RandomPicks, CharmComparesBeforePickingAtRandom)
{
    const QMap<QString, QString> svars{{QStringLiteral("A"), kModeA},
                                       {QStringLiteral("B"), kModeB},
                                       {QStringLiteral("Y"), QStringLiteral("Count$Kicked")}};
    EXPECT_TRUE(supported(QStringLiteral("SP$ Charm | Choices$ A,B | Random$ Compare | RandomCompareSVar$ Y | "
                                         "RandomCompare$ LT1"),
                          svars))
        << joined(reasonsOf(QStringLiteral("SP$ Charm | Choices$ A,B | Random$ Compare | RandomCompareSVar$ Y | "
                                           "RandomCompare$ LT1"),
                            svars));
}

TEST(RandomPicks, CharmRandomFormsItCannotReadStayManual)
{
    const QMap<QString, QString> svars{{QStringLiteral("A"), kModeA}, {QStringLiteral("B"), kModeB}};
    EXPECT_TRUE(reasonsOf(QStringLiteral("SP$ Charm | Choices$ A,B | Random$ False"), svars)
                    .contains(QStringLiteral("param:Charm.Random")));
    // Compare needs both the SVar and an operator.
    EXPECT_TRUE(reasonsOf(QStringLiteral("SP$ Charm | Choices$ A,B | Random$ Compare | RandomCompare$ LT1"), svars)
                    .contains(QStringLiteral("param:Charm.Random")));
    EXPECT_TRUE(reasonsOf(QStringLiteral("SP$ Charm | Choices$ A,B | Random$ Compare | RandomCompareSVar$ Y"), svars)
                    .contains(QStringLiteral("param:Charm.Random")));
}

TEST(RandomPicks, GenericChoicePicksOneBranchAtRandom)
{
    const QMap<QString, QString> svars{{QStringLiteral("A"), kModeA}, {QStringLiteral("B"), kModeB}};
    EXPECT_TRUE(supported(QStringLiteral("SP$ GenericChoice | Choices$ A,B | AtRandom$ True"), svars))
        << joined(reasonsOf(QStringLiteral("SP$ GenericChoice | Choices$ A,B | AtRandom$ True"), svars));
    // A named random logic (Urza's) is not read.
    EXPECT_TRUE(reasonsOf(QStringLiteral("SP$ GenericChoice | Choices$ A,B | AtRandom$ Urza"), svars)
                    .contains(QStringLiteral("param:GenericChoice.AtRandom")));
}

TEST(RandomPicks, ChoosePlayerPicksAPlayerAtRandom)
{
    EXPECT_TRUE(supported(QStringLiteral("SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | Random$ True")))
        << joined(reasonsOf(QStringLiteral("SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | "
                                           "Random$ True")));
    EXPECT_TRUE(reasonsOf(QStringLiteral("SP$ ChoosePlayer | Defined$ You | Choices$ Player.Opponent | Random$ False"))
                    .contains(QStringLiteral("param:ChoosePlayer.Random")));
}

TEST(RandomPicks, ChooseNumberDrawsFromItsRange)
{
    const QMap<QString, QString> svars{
        {QStringLiteral("DBX"), QStringLiteral("DB$ GainLife | LifeAmount$ Count$ChosenNumber")}};
    EXPECT_TRUE(supported(QStringLiteral("SP$ ChooseNumber | Min$ 2 | Max$ 4 | Random$ True | SubAbility$ DBX"), svars))
        << joined(reasonsOf(QStringLiteral("SP$ ChooseNumber | Min$ 2 | Max$ 4 | Random$ True | "
                                           "SubAbility$ DBX"),
                            svars));
    // No bounds: a random number from 0 up, the same free range the prompt offers.
    EXPECT_TRUE(supported(QStringLiteral("SP$ ChooseNumber | Random$ True | SubAbility$ DBX"), svars))
        << joined(reasonsOf(QStringLiteral("SP$ ChooseNumber | Random$ True | SubAbility$ DBX"), svars));
    EXPECT_TRUE(reasonsOf(QStringLiteral("SP$ ChooseNumber | Min$ 2 | Max$ 4 | Random$ False | SubAbility$ DBX"), svars)
                    .contains(QStringLiteral("param:ChooseNumber.Random")));
}

TEST(RandomPicks, SacrificePicksItsPermanentsAtRandom)
{
    EXPECT_TRUE(supported(QStringLiteral("SP$ Sacrifice | SacValid$ Creature | Amount$ 1 | Random$ True")))
        << joined(reasonsOf(QStringLiteral("SP$ Sacrifice | SacValid$ Creature | Amount$ 1 | Random$ True")));
    EXPECT_TRUE(reasonsOf(QStringLiteral("SP$ Sacrifice | SacValid$ Creature | Random$ False"))
                    .contains(QStringLiteral("param:Sacrifice.Random")));
}

TEST(RandomPicks, ZoneMoveRandomFormsStillManual)
{
    // #2763 reads a random pick out of a library, but not one with different names, which a player would shape.
    EXPECT_FALSE(
        reasonsOf(QStringLiteral("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | "
                                 "AtRandom$ True"))
            .contains(QStringLiteral("param:ChangeZone.AtRandom")));
    EXPECT_TRUE(
        reasonsOf(QStringLiteral("SP$ ChangeZone | Origin$ Library | Destination$ Hand | ChangeType$ Creature | "
                                 "ChangeNum$ 2 | AtRandom$ True | DifferentNames$ True"))
            .contains(QStringLiteral("param:ChangeZone.AtRandom")));
    // RandomOrder$ is read for the bottom of a library (#3754), not for a move to the top.
    EXPECT_FALSE(reasonsOf(QStringLiteral("SP$ ChangeZone | Defined$ Imprinted | Origin$ Library | "
                                          "Destination$ Library | LibraryPosition$ -1 | RandomOrder$ True"))
                     .contains(QStringLiteral("param:ChangeZone.RandomOrder")));
    EXPECT_TRUE(reasonsOf(QStringLiteral("SP$ ChangeZone | Defined$ Imprinted | Origin$ Library | "
                                         "Destination$ Library | LibraryPosition$ 0 | RandomOrder$ True"))
                    .contains(QStringLiteral("param:ChangeZone.RandomOrder")));
}
