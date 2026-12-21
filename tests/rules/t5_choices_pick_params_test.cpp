// t5a-choices-pick-params: the pick parameters a Choices$ effect may carry (ChoiceAmount, MinChoiceAmount,
// DividedAsYouChoose, ChoiceOptional, UpTo) and the counter forms that read them. Scripts are made-up cards.

#include <gtest/gtest.h>
#include <libcockatrice/rules/card_script.h>
#include <libcockatrice/rules/script_support.h>

using namespace rules;

namespace
{
QStringList reasonsFor(const char *ability, const char *extra = "")
{
    const QString text = QStringLiteral("Name:Test\nManaCost:1\nTypes:Sorcery\nA:SP$ ") + QString::fromLatin1(ability) +
                         QLatin1Char('\n') + QString::fromLatin1(extra);
    const FaceSupport support = checkSupport(CardScript::parse(text).faces[0]);
    return support.abilities.isEmpty() ? QStringList() : support.abilities.first().reasons;
}

bool supported(const char *ability, const char *extra = "")
{
    return reasonsFor(ability, extra).isEmpty();
}

std::string joined(const QStringList &reasons)
{
    return reasons.join(QStringLiteral(", ")).toStdString();
}
} // namespace

TEST(ChoicesPickParams, PutCounterPicksSeveralAndDistributes)
{
    const char *x = "SVar:X:Count$Valid Creature.YouCtrl\n";
    EXPECT_TRUE(supported("PutCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ X | "
                          "ChoiceAmount$ X | MinChoiceAmount$ 0 | DividedAsYouChoose$ X",
                          x))
        << joined(reasonsFor("PutCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ X | "
                             "ChoiceAmount$ X | MinChoiceAmount$ 0 | DividedAsYouChoose$ X",
                             x));
    // A fixed total, at least one counter per picked permanent.
    EXPECT_TRUE(supported("PutCounter | Choices$ Creature.tapped+OppCtrl | CounterType$ STUN | CounterNum$ 3 | "
                          "ChoiceAmount$ 3 | DividedAsYouChoose$ 3"))
        << joined(reasonsFor("PutCounter | Choices$ Creature.tapped+OppCtrl | CounterType$ STUN | CounterNum$ 3 | "
                             "ChoiceAmount$ 3 | DividedAsYouChoose$ 3"));
}

TEST(ChoicesPickParams, PutCounterPicksUpToAnAmount)
{
    // Each picked permanent gets CounterNum$ counters; MinChoiceAmount$ 0 allows an empty pick.
    EXPECT_TRUE(supported("PutCounter | Choices$ Soldier.YouCtrl | CounterType$ P1P1 | CounterNum$ 1 | "
                          "ChoiceAmount$ 2 | MinChoiceAmount$ 0"))
        << joined(reasonsFor("PutCounter | Choices$ Soldier.YouCtrl | CounterType$ P1P1 | CounterNum$ 1 | "
                             "ChoiceAmount$ 2 | MinChoiceAmount$ 0"));
    // ChoiceOptional$ True is a pick the controller may decline.
    EXPECT_TRUE(supported("PutCounter | Choices$ Creature.YouCtrl | ChoiceOptional$ True | CounterType$ P1P1 | "
                          "CounterNum$ 2"))
        << joined(reasonsFor("PutCounter | Choices$ Creature.YouCtrl | ChoiceOptional$ True | CounterType$ P1P1 | "
                             "CounterNum$ 2"));
}

TEST(ChoicesPickParams, PutCounterReadsThePickedSetAsChosenCard)
{
    // Haphazard Bombardment: Defined$ ChosenCard is the set the pick chose, not a second subject.
    EXPECT_TRUE(supported("PutCounter | Choices$ Permanent.YouDontCtrl+nonEnchantment | ChoiceAmount$ 4 | "
                          "Defined$ ChosenCard | CounterType$ AIM | CounterNum$ 1"))
        << joined(reasonsFor("PutCounter | Choices$ Permanent.YouDontCtrl+nonEnchantment | ChoiceAmount$ 4 | "
                             "Defined$ ChosenCard | CounterType$ AIM | CounterNum$ 1"));
    // Any other Defined$ beside Choices$ still needs its own subject.
    EXPECT_TRUE(reasonsFor("PutCounter | Choices$ Creature.YouCtrl | Defined$ Targeted | CounterType$ P1P1 | "
                           "CounterNum$ 1")
                    .contains(QStringLiteral("param:PutCounter.Choices-with-subject")));
}

TEST(ChoicesPickParams, PutCounterUpToAnAmount)
{
    // Clockwork Avian: up to X counters, never past the permanent's maximum of the kind.
    EXPECT_TRUE(supported("PutCounter | Cost$ X T | Defined$ Self | UpTo$ True | MaxFromEffect$ 4 | "
                          "CounterType$ P1P0 | CounterNum$ X",
                          "SVar:X:Count$xPaid\n"))
        << joined(reasonsFor("PutCounter | Cost$ X T | Defined$ Self | UpTo$ True | MaxFromEffect$ 4 | "
                             "CounterType$ P1P0 | CounterNum$ X",
                             "SVar:X:Count$xPaid\n"));
    EXPECT_TRUE(supported("PutCounter | Defined$ Self | UpTo$ True | CounterType$ SHOE | CounterNum$ 2"))
        << joined(reasonsFor("PutCounter | Defined$ Self | UpTo$ True | CounterType$ SHOE | CounterNum$ 2"));
    // Only True; and a maximum needs the up-to asked.
    EXPECT_TRUE(reasonsFor("PutCounter | Defined$ Self | UpTo$ False | CounterType$ P1P1 | CounterNum$ 2")
                    .contains(QStringLiteral("param:PutCounter.UpTo")));
    EXPECT_TRUE(reasonsFor("PutCounter | Defined$ Self | MaxFromEffect$ 4 | CounterType$ P1P1 | CounterNum$ 2")
                    .contains(QStringLiteral("param:PutCounter.MaxFromEffect")));
}

TEST(ChoicesPickParams, UnreadablePickAmountsStayManual)
{
    // An amount the server can't work out.
    EXPECT_TRUE(reasonsFor("PutCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1 | "
                           "ChoiceAmount$ Missing")
                    .contains(QStringLiteral("expr:PutCounter.ChoiceAmount")));
    EXPECT_TRUE(reasonsFor("PutCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1 | CounterNum$ 1 | "
                           "DividedAsYouChoose$ Missing")
                    .contains(QStringLiteral("expr:PutCounter.DividedAsYouChoose")));
    // The pick parameters need a Choices$ to pick from.
    EXPECT_TRUE(reasonsFor("PutCounter | Defined$ Self | CounterType$ P1P1 | CounterNum$ 1 | ChoiceAmount$ 2")
                    .contains(QStringLiteral("param:PutCounter.ChoiceAmount")));
    // A counter kind list can't be split by one total.
    EXPECT_TRUE(reasonsFor("PutCounter | Choices$ Creature.YouCtrl | CounterType$ P1P1,CHARGE | CounterNum$ 2 | "
                           "DividedAsYouChoose$ 2")
                    .contains(QStringLiteral("param:PutCounter.DividedAsYouChoose")));
    // UpTo$ is only read on a single subject.
    EXPECT_TRUE(reasonsFor("PutCounter | Choices$ Creature.YouCtrl | UpTo$ True | CounterType$ P1P1 | "
                           "CounterNum$ 2")
                    .contains(QStringLiteral("param:PutCounter.UpTo")));
}

TEST(ChoicesPickParams, RemoveCounterFormsKeepTheirVerdicts)
{
    // The pick family RemoveCounter already reads still stands.
    EXPECT_TRUE(supported("RemoveCounter | ValidTgts$ Creature | CounterType$ Any | CounterNum$ 5 | UpTo$ True"))
        << joined(reasonsFor("RemoveCounter | ValidTgts$ Creature | CounterType$ Any | CounterNum$ 5 | UpTo$ True"));
    // A Choices$ pool over several permanents is read too (t6-choices-pick-params).
    EXPECT_TRUE(supported("RemoveCounter | Choices$ Creature.YouCtrl+counters_GE1_P1P1 | ChoiceOptional$ True | "
                          "CounterType$ P1P1 | CounterNum$ Any"))
        << joined(reasonsFor("RemoveCounter | Choices$ Creature.YouCtrl+counters_GE1_P1P1 | ChoiceOptional$ True | "
                             "CounterType$ P1P1 | CounterNum$ Any"));
}
